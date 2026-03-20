/*
 * DiscoveryEngine.h — Motor de Descubrimiento Saiyan
 * ThuleTech HackTools v3.0
 *
 * Coordina el flujo: Absorción → Transformación → Evolución
 *
 *  1. ABSORCIÓN: Monitorea CAN/SWCAN pasivamente, registra IDs en VehicleProfile
 *  2. TRANSFORMACIÓN: Auto-clasifica IDs, detecta ECUs, genera fingerprint
 *  3. EVOLUCIÓN: Crea features dinámicas basadas en lo descubierto
 *
 * Se integra con:
 *  - VehicleProfile (almacenamiento persistente)
 *  - FeatureRegistry (manifest dinámico)
 *  - WebBridge (notificaciones al UI)
 */
#ifndef DISCOVERY_ENGINE_H
#define DISCOVERY_ENGINE_H

#include <Arduino.h>
#include "intelligence/VehicleProfile.h"
#include "server/FeatureRegistry.h"

// Forward declarations
class CANDriver;
class SWCANDriver;
class WebBridge;

// ─── Discovery Events (para notificar al UI) ──────────────────────────────
enum DiscoveryEventType : uint8_t {
    DISC_NEW_ID       = 0,   // Nuevo CAN ID descubierto
    DISC_ID_CLASSIFIED = 1,  // ID auto-clasificado  
    DISC_ECU_FOUND    = 2,   // ECU detectada via UDS
    DISC_PHASE_CHANGE = 3,   // Cambio de fase Saiyan
    DISC_FUNC_FOUND   = 4,   // Función ejecutable descubierta
    DISC_MILESTONE    = 5,   // Hito: 10 IDs, 50 IDs, 100 IDs...
};

struct DiscoveryEvent {
    DiscoveryEventType type;
    uint32_t canId;
    uint8_t  bus;
    IDCategory category;
    char     detail[64];
};

// ─── Callbacks ─────────────────────────────────────────────────────────────
typedef void (*DiscoveryCallback)(const DiscoveryEvent& evt);

// ═══════════════════════════════════════════════════════════════════════════
class DiscoveryEngine {
public:
    DiscoveryEngine() {}

    void begin(VehicleProfile* profile, FeatureRegistry* registry,
               CANDriver* can, SWCANDriver* swcan) {
        profile_  = profile;
        registry_ = registry;
        can_      = can;
        swcan_    = swcan;
        enabled_  = false;
        scanning_ = false;
        lastNewIdMs_ = 0;
        lastScanMs_ = 0;
        totalNewThisSession_ = 0;
    }

    void setCallback(DiscoveryCallback cb) { callback_ = cb; }

    // Activar/desactivar absorción pasiva
    void enable()  { enabled_ = true;  Serial.println("[DISC] Engine ON"); }
    void disable() { enabled_ = false; Serial.println("[DISC] Engine OFF"); }
    bool isEnabled() const { return enabled_; }

    // ── Core: llamar desde loop() cuando hay tráfico CAN ──
    // Retorna true si encontró algo nuevo
    bool processFrame(uint32_t id, uint8_t* data, uint8_t dlc, uint8_t bus) {
        if (!enabled_ || !profile_) return false;

        // FIX: SaiyanAnalyzer ya llamó observeFrame() — verificar si recién descubierto
        DiscoveredID* d = profile_->findID(id, bus);
        if (!d) return false;  // SaiyanAnalyzer aún no lo procesó
        bool isNew = (d->count == 1);  // count==1 = recién registrado por SaiyanAnalyzer

        if (isNew) {
            totalNewThisSession_++;
            lastNewIdMs_ = millis();

            IDCategory cat = d->category;

            // Notificar
            if (callback_) {
                DiscoveryEvent evt;
                evt.type = DISC_NEW_ID;
                evt.canId = id;
                evt.bus = bus;
                evt.category = cat;
                snprintf(evt.detail, sizeof(evt.detail), "Nuevo ID 0x%03X [%s] bus:%d",
                    id, IDCAT_NAMES[cat], bus);
                callback_(evt);
            }

            // Hitos
            uint16_t total = profile_->getUniqueIDs();
            if (total == 10 || total == 25 || total == 50 || total == 100 || total == 200) {
                if (callback_) {
                    DiscoveryEvent evt;
                    evt.type = DISC_MILESTONE;
                    evt.canId = total;
                    snprintf(evt.detail, sizeof(evt.detail), "¡%d IDs descubiertos! (%d sin categorizar)",
                        total, profile_->getUnknownCount());
                    callback_(evt);
                }
            }

            // Auto-clasificación puede haber cambiado la fase
            VehicleProfile::Phase prevPhase = lastPhase_;
            VehicleProfile::Phase curPhase = profile_->phase;
            if (curPhase != prevPhase) {
                lastPhase_ = curPhase;
                if (callback_) {
                    DiscoveryEvent evt;
                    evt.type = DISC_PHASE_CHANGE;
                    snprintf(evt.detail, sizeof(evt.detail), "Fase: %s → %s",
                        phaseStr(prevPhase), phaseStr(curPhase));
                    callback_(evt);
                }
                updateDynamicFeatures();
            }

            // Auto-save cada 30 nuevos IDs
            if (totalNewThisSession_ % 30 == 0) {
                profile_->save();
            }
        }
        return isNew;
    }

    // ── Actualizar features en el registry basado en lo descubierto ──
    void updateDynamicFeatures() {
        if (!registry_ || !profile_) return;

        // El "Extras" feature se actualiza con el conteo de IDs desconocidos
        FeatureDescriptor* extras = registry_->getFeatureById("extras");
        if (extras) {
            uint16_t unk = profile_->getUnknownCount();
            snprintf(extras->desc, sizeof(extras->desc), 
                "%d IDs sin categorizar — Asignar manualmente", unk);
            extras->available = (unk > 0);
        }

        // Actuator feature: actualizar si se descubrieron funciones
        if (profile_->functions.size() > 0) {
            FeatureDescriptor* act = registry_->getFeatureById("actuator");
            if (act) {
                snprintf(act->desc, sizeof(act->desc),
                    "Test de actuadores — %d funciones descubiertas", 
                    profile_->functions.size());
            }
        }

        // Discovery feature: mostrar progreso
        FeatureDescriptor* disc = registry_->getFeatureById("discovery");
        if (disc) {
            snprintf(disc->desc, sizeof(disc->desc),
                "%d IDs, %d ECUs — Fase: %s",
                profile_->getUniqueIDs(), profile_->ecus.size(),
                profile_->getPhaseName());
        }

        // VehicleDB: mostrar vehículo activo
        FeatureDescriptor* vdb = registry_->getFeatureById("vehicledb");
        if (vdb && profile_->name[0]) {
            snprintf(vdb->desc, sizeof(vdb->desc),
                "Activo: %s %s %d (%d IDs)", 
                profile_->make, profile_->model, profile_->year,
                profile_->getUniqueIDs());
        }

        manifestDirty_ = true;
    }

    // ── ¿Hay manifest nuevo pendiente para enviar? ──
    bool isManifestDirty() const { return manifestDirty_; }
    void clearManifestDirty() { manifestDirty_ = false; }

    // ── Estadísticas de sesión ──
    uint16_t getNewIDsThisSession() const { return totalNewThisSession_; }

    // ── JSON para estado del discovery ──
    String buildDiscoveryJSON() {
        if (!profile_) return "{}";
        String j;
        j.reserve(256);
        j = "{\"phase\":\""; j += profile_->getPhaseName();
        j += "\",\"totalIDs\":"; j += profile_->getUniqueIDs();
        j += ",\"unknown\":"; j += profile_->getUnknownCount();
        j += ",\"categorized\":"; j += profile_->getCategorizedCount();
        j += ",\"ecus\":"; j += profile_->ecus.size();
        j += ",\"funcs\":"; j += profile_->functions.size();
        j += ",\"newSession\":"; j += totalNewThisSession_;
        j += ",\"enabled\":"; j += enabled_ ? "true" : "false";
        j += "}";
        return j;
    }

    // ── JSON: IDs en categoría "unknown" (para UI Extras) ──
    String buildExtrasJSON() {
        if (!profile_) return "[]";
        String j = "[";
        bool first = true;
        for (auto& d : profile_->ids) {
            if (d.category != IDCAT_UNKNOWN) continue;
            if (!first) j += ",";
            j += "{\"id\":\"0x";
            char hex[8]; sprintf(hex, "%03X", d.id);
            j += hex;
            j += "\",\"bus\":"; j += d.bus;
            j += ",\"cnt\":"; j += d.count;
            j += ",\"per\":"; j += d.periodMs;
            j += ",\"dlc\":"; j += d.dlc;
            j += ",\"rec\":"; j += d.isRecurring ? "true" : "false";
            j += ",\"data\":\"";
            for (uint8_t i = 0; i < d.dlc; i++) {
                char b[3]; sprintf(b, "%02X", d.lastData[i]);
                j += b;
            }
            j += "\"}";
            first = false;
        }
        j += "]";
        return j;
    }

    // ── JSON: IDs por categoría (para UI de descubrimiento) ──
    String buildCategoryBreakdownJSON() {
        if (!profile_) return "{}";
        String j = "{";
        bool first = true;
        for (uint8_t c = 0; c < IDCAT_COUNT; c++) {
            uint16_t cnt = profile_->getIDsInCategory((IDCategory)c);
            if (cnt == 0) continue;
            if (!first) j += ",";
            j += "\""; j += IDCAT_NAMES[c]; j += "\":";
            j += cnt;
            first = false;
        }
        j += "}";
        return j;
    }

private:
    VehicleProfile*  profile_  = nullptr;
    FeatureRegistry* registry_ = nullptr;
    CANDriver*       can_      = nullptr;
    SWCANDriver*     swcan_    = nullptr;
    DiscoveryCallback callback_ = nullptr;

    bool enabled_ = false;
    bool scanning_ = false;
    bool manifestDirty_ = false;
    uint32_t lastNewIdMs_ = 0;
    uint32_t lastScanMs_ = 0;
    uint16_t totalNewThisSession_ = 0;
    VehicleProfile::Phase lastPhase_ = VehicleProfile::PHASE_NONE;

    static const char* phaseStr(VehicleProfile::Phase p) {
        switch (p) {
            case VehicleProfile::PHASE_ABSORBING:  return "Absorbing";
            case VehicleProfile::PHASE_IDENTIFIED: return "Identified";
            case VehicleProfile::PHASE_EVOLVED:    return "Evolved";
            default: return "None";
        }
    }
};

#endif
