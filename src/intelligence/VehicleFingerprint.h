/*
 * VehicleFingerprint.h — Real Vehicle Identification via CAN Bus Analysis
 * ThuleTech HackTools v4.0
 *
 * Strategy:
 *  1) Passive: Listen for CAN IDs to build traffic fingerprint
 *  2) Active: Probe ECU addresses with UDS TesterPresent
 *  3) Identify: Match observed ID patterns to GM platform database
 *  4) Enrich: Read DIDs (F190=VIN, F187=PartNumber, F197=SystemName)
 *
 * GM Platform matching:
 *  - Global Alpha (Camaro, ATS, CTS): BCM 0x244, EBCM 0x243
 *  - Global B (Silverado, Tahoe): TCM 0x7E1, BCM 0x244, IPC 0x3C7
 *  - P2XX (Equinox, Terrain): HVAC 0x350-0x360 pattern
 *  - Epsilon II (Malibu, Regal): BCM 0x244, typical 0x100-0x1FF density
 *  - Gamma (Sonic, Trax): Smaller ID space, fewer ECUs
 */
#ifndef VEHICLE_FINGERPRINT_H
#define VEHICLE_FINGERPRINT_H

#include <Arduino.h>
#include <vector>
#include <algorithm>
#include "drivers/CAN_Driver.h"
#include "drivers/SWCAN_Driver.h"
#include "intelligence/CANDatabase.h"

// ── Structures ──────────────────────────────────────────────────────────────

struct DetectedECU {
    uint32_t diag_id;    // UDS TX address (e.g. 0x7E0)
    uint32_t arb_id;     // UDS RX address (e.g. 0x7E8)
    String   name;       // Human-readable name (from DID F197 or heuristic)
    uint8_t  services;   // Bitmask of supported UDS services found
};

// GM platform signatures — patterns of expected CAN IDs
struct PlatformSignature {
    const char* make;
    const char* model;
    const char* platform;
    uint32_t    requiredIDs[6];   // Must-have CAN IDs (0 = unused slot)
    uint8_t     requiredCount;
    uint32_t    optionalIDs[4];   // Bonus confidence IDs
    uint8_t     optionalCount;
    uint8_t     minECUs;          // Minimum ECU count expected
};

// ── Known platforms ──────────────────────────────────────────────────────
static const PlatformSignature KNOWN_PLATFORMS[] = {
    // Global B — Full-size trucks/SUVs (Silverado, Tahoe, Suburban, Sierra)
    {"GM", "Silverado/Tahoe", "Global B",
     {0x7E0, 0x7E1, 0x244, 0x3C7, 0x640, 0}, 5,
     {0x241, 0x24A, 0x740, 0x7E2}, 4, 4},

    // Global Alpha — RWD performance (Camaro, ATS, CT4, CT5)
    {"GM", "Camaro/ATS", "Global Alpha",
     {0x7E0, 0x244, 0x243, 0, 0, 0}, 3,
     {0x241, 0x640, 0x7E1, 0}, 3, 3},

    // P2XX — Compact/mid crossovers (Equinox, Terrain)
    {"GM", "Equinox/Terrain", "P2XX",
     {0x7E0, 0x244, 0x350, 0, 0, 0}, 3,
     {0x241, 0x7E1, 0, 0}, 2, 2},

    // Epsilon II — Mid-size sedans (Malibu, Regal, LaCrosse)
    {"GM", "Malibu/Regal", "Epsilon II",
     {0x7E0, 0x244, 0x7E1, 0, 0, 0}, 3,
     {0x241, 0x640, 0, 0}, 2, 2},

    // Gamma II — Subcompact (Sonic, Trax, Spark)
    {"GM", "Sonic/Trax", "Gamma II",
     {0x7E0, 0x244, 0, 0, 0, 0}, 2,
     {0x241, 0x7E1, 0, 0}, 2, 1},

    // D2XX — Compact (Cruze, Volt)
    {"GM", "Cruze/Volt", "D2XX",
     {0x7E0, 0x244, 0x7E1, 0, 0, 0}, 3,
     {0x241, 0x350, 0, 0}, 2, 2},

    // Lambda/C1XX — Large crossovers (Traverse, Acadia, Enclave)
    {"GM", "Traverse/Acadia", "C1XX",
     {0x7E0, 0x7E1, 0x244, 0x640, 0, 0}, 4,
     {0x241, 0x24A, 0x7E2, 0}, 3, 3},
    
    // Suzuki Global C (Vitara, S-Cross)
    {"Suzuki", "Vitara/S-Cross", "Global C",
     {0x7E0, 0x7E1, 0x7E2, 0x7E4, 0, 0}, 4,
     {0x181, 0x38D, 0, 0}, 2, 4},

    // Generic GM fallback
    {"GM", "Unknown", "Generic",
     {0x7E0, 0, 0, 0, 0, 0}, 1,
     {0x244, 0x7E1, 0, 0}, 2, 1},
     
    // Generic Suzuki fallback
    {"Suzuki", "Unknown", "Generic",
     {0x7E0, 0, 0, 0, 0, 0}, 1,
     {0x7E1, 0x7E2, 0, 0}, 2, 1},
};
static const uint8_t KNOWN_PLATFORM_COUNT = sizeof(KNOWN_PLATFORMS) / sizeof(KNOWN_PLATFORMS[0]);

// ── Well-known module names by diagnostic address ────────────────────────
struct KnownECUAddr {
    uint32_t addr;
    const char* name;
};

static const KnownECUAddr KNOWN_ECU_NAMES[] = {
    {0x7E0, "ECM (Engine)"},
    {0x7E1, "TCM (Trans)"},
    {0x7E2, "HPCM (Hybrid)"},
    {0x241, "BCM (Body)"},
    {0x243, "EBCM (ABS)"},
    {0x244, "BCM2 (Body2)"},
    {0x24A, "SRS (Airbag)"},
    {0x350, "HVAC"},
    {0x3C7, "IPC (Cluster)"},
    {0x640, "Radio/IOS"},
    {0x740, "PDM (Power)"},
    {0x750, "PSCM (Steering)"},
};
static const uint8_t KNOWN_ECU_NAME_COUNT = sizeof(KNOWN_ECU_NAMES) / sizeof(KNOWN_ECU_NAMES[0]);


class VehicleFingerprint {
public:
    VehicleFingerprint(CANDriver *can) : can_(can), swcan_(nullptr) {}

    void setSWCAN(SWCANDriver* swcan) { swcan_ = swcan; }

    // ── Main scan: passive listen + pattern match ────────────────────────────
    bool scan(uint32_t timeoutMs) {
        if (!can_ || !can_->isInitialized()) return false;

        observedIDs_.clear();
        idCounts_.clear();
        swcanObservedIDs_.clear();
        make_ = "";
        model_ = "";
        platform_ = "";
        confidence_ = 0;

        bool hasSWCAN = swcan_ && swcan_->isInitialized();
        Serial.printf("[FP] Escaneando %dms... (CAN-HS%s)\n",
                      timeoutMs, hasSWCAN ? " + SWCAN" : " only");

        // Phase 1: Passive capture — ambos buses
        uint32_t start = millis();
        uint32_t swcanRxCount = 0;
        while (millis() - start < timeoutMs) {
            uint32_t id;
            uint8_t data[8], len;
            if (can_->readMessage(id, data, len)) {
                addObservedID(id);
            }
            if (hasSWCAN && swcan_->readMessage(id, data, len)) {
                addObservedID(id);  // Contribuyen al fingerprint
                // Tracking separado de IDs SWCAN
                if (std::find(swcanObservedIDs_.begin(), swcanObservedIDs_.end(), id) == swcanObservedIDs_.end()) {
                    swcanObservedIDs_.push_back(id);
                }
                swcanRxCount++;
            }
            yield(); // Let RTOS breathe
        }

        Serial.printf("[FP] Capturados %d IDs unicos (CAN-HS)", (int)observedIDs_.size());
        if (hasSWCAN) {
            Serial.printf(" + %d SWCAN IDs (%lu frames)", (int)swcanObservedIDs_.size(), swcanRxCount);
        }
        Serial.println();

        if (observedIDs_.empty()) return false;

        // Phase 2: Match against platform signatures
        matchPlatform();

        return confidence_ > 0;
    }

    // ── ECU scan via UDS TesterPresent ───────────────────────────────────────
    uint8_t scanECUs() { return scanECUs(0x7E0, 0x7EF); }

    uint8_t scanECUs(uint32_t start, uint32_t end) {
        if (!can_ || !can_->isInitialized()) return 0;
        detectedECUs_.clear();

        // Rango estándar OBD (0x7E0-0x7EF) — relativamente seguro
        probeECURange(start, end);

        // FIX v5.3 SEGURIDAD VEHÍCULO: Direcciones GM-específicas SOLO con confirmación.
        // Histórico de fallas:
        //   - 0x241 (ABS/EBCM): TesterPresent genera DTC "Unexpected Diag Request"
        //   - 0x244 (Airbag/SDM): SDM puede inhibir heartbeat → DTC "Lost Comm SDM"
        //     en BCM y ABS → TODOS los testigos de seguridad encendidos
        //   - 0x24A (SRS): similar al SDM
        //   - 0x640 (BCM): BCM puede registrar sesión inválida → DTC pending
        // Sin gmScanEnabled_, estas direcciones NO se sondean.
        if (gmScanEnabled_) {
            static const uint32_t gmAddrs[] = {
                0x241, 0x243, 0x244, 0x24A, 0x350, 0x3C7, 0x640, 0x740, 0x750
            };
            for (uint8_t i = 0; i < sizeof(gmAddrs)/sizeof(gmAddrs[0]); i++) {
                if (gmAddrs[i] < start || gmAddrs[i] > end) { // avoid duplicates
                    probeECUAddr(gmAddrs[i]);
                }
            }
        }

        // FIX v5.3: Cerrar sesiones en todos los ECUs detectados
        closeAllSessions();

        Serial.printf("[FP] %d ECUs detectadas\n", (int)detectedECUs_.size());
        return detectedECUs_.size();
    }

    // ── Getters ──────────────────────────────────────────────────────────────
    String getMake()      const { return make_; }
    String getModel()     const { return model_; }
    String getPlatform()  const { return platform_; }
    uint8_t getConfidence() const { return confidence_; }
    uint8_t getDetectedECUCount() const { return detectedECUs_.size(); }

    std::vector<uint32_t>& getObservedIDs() { return observedIDs_; }
    std::vector<DetectedECU>& getDetectedECUs() { return detectedECUs_; }

    // FIX v5.3 SEGURIDAD VEHÍCULO: Activar scan GM-específico SOLO con confirmación.
    // Direcciones 0x241(ABS/EBCM), 0x244(Airbag/SDM), 0x24A(SRS), 0x640(BCM)
    // son módulos de seguridad — sondear sin confirmación puede generar DTCs.
    void enableGMScan(bool en) { gmScanEnabled_ = en; }

private:
    CANDriver *can_;
    SWCANDriver *swcan_;

    // Results
    std::vector<uint32_t>  observedIDs_;
    std::vector<uint16_t>  idCounts_;     // parallel to observedIDs_
    std::vector<uint32_t>  swcanObservedIDs_;  // IDs capturados solo en SWCAN
    std::vector<DetectedECU> detectedECUs_;

    String  make_     = "";
    String  model_    = "";
    String  platform_ = "";
    uint8_t confidence_ = 0;
    VehicleBrand detectedBrand_ = BRAND_UNKNOWN;
    // FIX v5.3: flag para activar scan de direcciones GM-específicas
    // false por defecto — solo true con confirmación explícita del usuario
    bool    gmScanEnabled_ = false;

    // ── Add observed ID (sorted, with counting) ─────────────────────────────
    void addObservedID(uint32_t id) {
        // Binary search for existing
        auto it = std::lower_bound(observedIDs_.begin(), observedIDs_.end(), id);
        size_t idx = it - observedIDs_.begin();

        if (it != observedIDs_.end() && *it == id) {
            // Already seen — increment count
            if (idx < idCounts_.size() && idCounts_[idx] < 65535)
                idCounts_[idx]++;
        } else {
            // New ID — insert sorted
            observedIDs_.insert(it, id);
            idCounts_.insert(idCounts_.begin() + idx, 1);
        }
    }

    // ── Check if an ID was observed ─────────────────────────────────────────
    bool hasID(uint32_t id) const {
        return std::binary_search(observedIDs_.begin(), observedIDs_.end(), id);
    }

    // ── Match against multi-brand platform signatures (CANDatabase) ────────
    void matchPlatform() {
        // ★ Primero intentar con CANDatabase multi-marca
        if (!observedIDs_.empty()) {
            CANDatabase::BrandScore bs = CANDatabase::identifyBrand(
                observedIDs_.data(), observedIDs_.size(), 0);
            if (bs.score >= 40) {
                make_ = CANDatabase::brandName((VehicleBrand)bs.brand);
                platform_ = bs.bestPlatform;
                // Buscar modelos en la firma de plataforma
                for (uint8_t p = 0; p < PLATFORM_SIG_COUNT; p++) {
                    if (PLATFORM_SIGNATURES[p].brand == bs.brand &&
                        strcmp(PLATFORM_SIGNATURES[p].platform, bs.bestPlatform) == 0) {
                        model_ = PLATFORM_SIGNATURES[p].models;
                        break;
                    }
                }
                confidence_ = bs.score;
                if (observedIDs_.size() > 50) confidence_ = min((uint8_t)95, (uint8_t)(confidence_ + 10));
                if (observedIDs_.size() > 100) confidence_ = min((uint8_t)95, (uint8_t)(confidence_ + 5));
                detectedBrand_ = (VehicleBrand)bs.brand;
                Serial.printf("[FP] CANDatabase Match: %s — %s (%s) — %d%%\n",
                    make_.c_str(), model_.c_str(), platform_.c_str(), confidence_);
                return;
            }
        }

        // ★ Fallback: Legacy GM platform matching
        int bestScore = 0;
        int bestIdx = -1;

        for (uint8_t p = 0; p < KNOWN_PLATFORM_COUNT; p++) {
            const PlatformSignature& sig = KNOWN_PLATFORMS[p];

            // Count required ID matches
            uint8_t reqHits = 0;
            for (uint8_t i = 0; i < sig.requiredCount; i++) {
                if (sig.requiredIDs[i] != 0 && hasID(sig.requiredIDs[i]))
                    reqHits++;
            }

            // Must match ALL required IDs
            if (reqHits < sig.requiredCount) continue;

            // Count optional bonus matches
            uint8_t optHits = 0;
            for (uint8_t i = 0; i < sig.optionalCount; i++) {
                if (sig.optionalIDs[i] != 0 && hasID(sig.optionalIDs[i]))
                    optHits++;
            }

            // Score: required matches * 10 + optional * 3 + ECU bonus
            int score = reqHits * 10 + optHits * 3;

            // Bonus for number of ECUs matching
            if (detectedECUs_.size() >= sig.minECUs)
                score += 5;

            if (score > bestScore) {
                bestScore = score;
                bestIdx = p;
            }
        }

        if (bestIdx >= 0) {
            const PlatformSignature& best = KNOWN_PLATFORMS[bestIdx];
            make_     = best.make;
            model_    = best.model;
            platform_ = best.platform;

            // Confidence: based on how many IDs matched and total IDs seen
            // Max confidence = 95% (never 100 — can't be absolutely sure)
            uint8_t totalPossible = best.requiredCount + best.optionalCount;
            uint8_t totalHits = 0;
            for (uint8_t i = 0; i < best.requiredCount; i++)
                if (best.requiredIDs[i] && hasID(best.requiredIDs[i])) totalHits++;
            for (uint8_t i = 0; i < best.optionalCount; i++)
                if (best.optionalIDs[i] && hasID(best.optionalIDs[i])) totalHits++;

            confidence_ = (uint8_t)min(95, (int)(totalHits * 95 / max(1, (int)totalPossible)));

            // Boost if we saw lots of unique IDs (richer traffic = more confident)
            if (observedIDs_.size() > 50) confidence_ = min(95, confidence_ + 10);
            if (observedIDs_.size() > 100) confidence_ = min(95, confidence_ + 5);

            Serial.printf("[FP] Match: %s %s (%s) — %d%%\n",
                          make_.c_str(), model_.c_str(), platform_.c_str(), confidence_);
        } else {
            // No match — still mark as GM if 0x7E0 responds or is seen
            if (hasID(0x7E0) || hasID(0x7E8)) {
                make_ = "GM";
                model_ = "Unknown";
                platform_ = "Unknown";
                confidence_ = 15;
            }
        }
    }

    // ── FIX v5.3: Cerrar sesión diagnóstica — DefaultSession (ISO 14229) ────────
    // Enviar DiagnosticSessionControl(0x10 0x01) para retornar ECU a sesión por
    // defecto. Idempotente: seguro incluso si el ECU ya está en default session.
    void sendReturnToDefault(uint32_t addr) {
        uint8_t req[] = {0x02, 0x10, 0x01, 0, 0, 0, 0, 0};
        can_->sendMessage(addr, req, 8);
        delay(30); // dar tiempo al ECU para procesar
        // Drenar respuesta (resultado no importa)
        uint32_t rxId; uint8_t data[8]; uint8_t len;
        uint32_t t = millis();
        while (millis() - t < 50) {
            if (can_->readMessage(rxId, data, len)) break;
            delayMicroseconds(500);
        }
    }

    // ── FIX v5.3: Cerrar todas las sesiones abiertas al finalizar el scan ────
    void closeAllSessions() {
        if (detectedECUs_.empty()) return;
        uint8_t req[] = {0x02, 0x10, 0x01, 0, 0, 0, 0, 0};
        for (auto& ecu : detectedECUs_) {
            can_->sendMessage(ecu.diag_id, req, 8);
            delay(25);
            // Drenar respuesta
            uint32_t rxId; uint8_t data[8]; uint8_t len;
            uint32_t t = millis();
            while (millis() - t < 40) {
                if (can_->readMessage(rxId, data, len)) break;
                delayMicroseconds(500);
            }
        }
        Serial.printf("[FP] Sesiones cerradas en %d ECUs\n", (int)detectedECUs_.size());
    }

    // ── Probe ECU range with UDS TesterPresent ──────────────────────────────
    void probeECURange(uint32_t startAddr, uint32_t endAddr) {
        for (uint32_t addr = startAddr; addr <= endAddr; addr++) {
            probeECUAddr(addr);
        }
    }

    void probeECUAddr(uint32_t addr) {
        // Send TesterPresent (0x3E 0x00) to addr, expect response from addr+8
        uint8_t req[] = {0x02, 0x3E, 0x00, 0, 0, 0, 0, 0};
        if (!can_->sendMessage(addr, req, 8)) return;

        // Wait for response
        uint32_t start = millis();
        while (millis() - start < 100) {
            uint32_t rxId;
            uint8_t data[8], len;
            if (can_->readMessage(rxId, data, len)) {
                // Positive response: 0x7E + subfunction
                if (rxId == (addr + 8) && len >= 2 && data[1] == 0x7E) {
                    DetectedECU ecu;
                    ecu.diag_id = addr;
                    ecu.arb_id = rxId;
                    ecu.name = lookupECUName(addr);
                    ecu.services = 0;

                    // Also check if already exists
                    bool exists = false;
                    for (auto& e : detectedECUs_) {
                        if (e.diag_id == addr) { exists = true; break; }
                    }
                    if (!exists) {
                        detectedECUs_.push_back(ecu);
                        Serial.printf("[FP] ECU @ 0x%03X → %s\n", addr, ecu.name.c_str());
                    }
                    // FIX v5.3: Retornar a sesión por defecto inmediatamente
                    sendReturnToDefault(addr);
                    return;
                }
                // Negative response still means ECU exists
                if (rxId == (addr + 8) && len >= 3 && data[1] == 0x7F) {
                    DetectedECU ecu;
                    ecu.diag_id = addr;
                    ecu.arb_id = rxId;
                    ecu.name = lookupECUName(addr);
                    ecu.services = 0;
                    bool exists = false;
                    for (auto& e : detectedECUs_) {
                        if (e.diag_id == addr) { exists = true; break; }
                    }
                    if (!exists) {
                        detectedECUs_.push_back(ecu);
                        Serial.printf("[FP] ECU @ 0x%03X (NRC) → %s\n", addr, ecu.name.c_str());
                    }
                    return;
                }
            }
            delay(2);
        }
    }

    // ── Look up known ECU name by address (multi-brand via CANDatabase) ────
    String lookupECUName(uint32_t addr) const {
        // Primero buscar en CANDatabase con la marca detectada
        const BrandECUAddr* ecu = CANDatabase::lookupECU(addr, detectedBrand_);
        if (ecu) return String(ecu->name);
        // Si no encontró con marca específica, buscar genérico
        ecu = CANDatabase::lookupECU(addr, BRAND_UNKNOWN);
        if (ecu) return String(ecu->name);
        // Fallback legacy GM names
        for (uint8_t i = 0; i < KNOWN_ECU_NAME_COUNT; i++) {
            if (KNOWN_ECU_NAMES[i].addr == addr)
                return String(KNOWN_ECU_NAMES[i].name);
        }
        // Generic name by range
        if (addr >= 0x7E0 && addr <= 0x7E7) {
            char buf[24];
            snprintf(buf, sizeof(buf), "ECU_%X", addr);
            return String(buf);
        }
        char buf[24];
        snprintf(buf, sizeof(buf), "Module_%03X", addr);
        return String(buf);
    }
};

#endif