/*
 * SaiyanAnalyzer.h — Capa 2: El Cerebro Saiyajin
 * ThuleTech HackTools v4.0 — Ideología Saiyajin
 *
 * Lee frames del BusQueue, los clasifica, detecta cambios (Delta),
 * y genera el Manifiesto de Capacidades (capability_manifest).
 *
 * PROCESOS:
 *   A) Delta Scanner: detecta bytes que cambian → sensores automáticos
 *   B) ECU Scanner:   UDS sweep 0x7E0-0x7EF en bloques de 10
 *   C) Absorción:     alimenta VehicleProfile con cada frame
 *
 * SALIDA:
 *   capability_manifest.json — Lo que la Vitrina (UI) consumirá
 */
#ifndef SAIYAN_ANALYZER_H
#define SAIYAN_ANALYZER_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <vector>
#include "core/BusQueue.h"
#include "intelligence/VehicleProfile.h"
#include "intelligence/CANDatabase.h"
#include "server/FeatureRegistry.h"

// Forward declarations
class WebBridge;
class CANDriver;
class UDSClient;

// ─── Sensor descubierto por Delta Scanner ──────────────────────────────────
struct DeltaSensor {
    uint32_t canId;
    uint8_t  bus;
    uint8_t  byteIndex;      // Qué byte cambió
    uint8_t  bitMask;        // 0xFF = byte completo, o máscara de bits
    char     label[32];      // Nombre auto-generado o asignado
    float    minVal;         // Valor mínimo observado
    float    maxVal;         // Valor máximo observado
    float    lastVal;        // Último valor leído
    uint32_t changeCount;    // Veces que cambió
    bool     confirmed;      // Usuario confirmó que es un sensor real
    uint8_t  sensorType;     // 0=byte, 1=word(BE), 2=word(LE), 3=bit
};

// ─── Estado del Delta Scanner ──────────────────────────────────────────────
enum DeltaPhase : uint8_t {
    DELTA_IDLE     = 0,
    DELTA_BASELINE = 1,   // Capturando estado base (motor apagado)
    DELTA_ACTIVE   = 2,   // Capturando estado activo (motor encendido/acción)
    DELTA_ANALYZE  = 3,   // Comparando baseline vs active
    DELTA_DONE     = 4
};

// ─── Estructura para tracking de bytes en baseline/active ──────────────────
struct ByteTracker {
    uint32_t canId;
    uint8_t  bus;
    uint8_t  dlc;
    uint8_t  baseline[8];     // Datos de referencia
    uint8_t  baseMin[8];      // Mínimos en baseline
    uint8_t  baseMax[8];      // Máximos en baseline
    uint16_t baseCount;       // Frames en baseline
    uint8_t  activeMin[8];    // Mínimos en active
    uint8_t  activeMax[8];    // Máximos en active  
    uint16_t activeCount;     // Frames en active
    uint16_t changeCount[8];  // Cambios por byte en active
    uint8_t  prevData[8];     // Para detectar cambios
    bool     hasPrev;
};

// ─── Entrada del Manifiesto de Capacidades ─────────────────────────────────
struct CapabilityEntry {
    char id[24];           // ID único: "obd_rpm", "delta_0x1F5_b3", "act_horn"
    char name[48];         // Nombre legible
    char category[16];     // "sensor", "actuator", "info", "diag", "system"
    char type[16];         // "gauge", "button", "toggle", "text", "chart"
    char icon[8];          // Emoji/icono
    bool available;        // ¿Funcionó la última vez?
    bool validated;        // ¿Se probó al menos una vez?
    uint32_t canId;        // CAN ID asociado (0 si no aplica)
    uint8_t  bus;          // Bus asociado
    char     extra[64];    // Datos extra JSON (unidad, rango, etc.)
};

// ═══════════════════════════════════════════════════════════════════════════
class SaiyanAnalyzer {
public:
    SaiyanAnalyzer() {}

    void begin(BusQueue* queue, VehicleProfile* profile, 
               FeatureRegistry* registry, CANDriver* can) {
        queue_    = queue;
        profile_  = profile;
        registry_ = registry;
        can_      = can;
        
        deltaPhase_ = DELTA_IDLE;
        manifestDirty_ = true;  // Forzar primera generación
        lastManifestMs_ = 0;
        
        // Reservar espacio para trackers
        trackers_.reserve(64);
        sensors_.reserve(32);
        capabilities_.reserve(48);
        
        Serial.println("[CEREBRO] Analyzer inicializado");
    }

    void setWebBridge(WebBridge* wb) { webBridge_ = wb; }
    void setUDSClient(UDSClient* uds) { uds_ = uds; }

    // ═══════════════════════════════════════════════════════════════════════
    //  PROCESO PRINCIPAL — llamar desde loop()
    // ═══════════════════════════════════════════════════════════════════════
    void process() {
        if (!queue_) return;

        // Consumir todos los frames pendientes del Queue
        BusFrame frame;
        uint16_t processed = 0;
        while (queue_->receive(frame) && processed < 64) {
            // ── Absorción Saiyan (solo si hay profile activo) ──
            if (profile_) {
                profile_->observeFrame(frame.id, frame.data, frame.dlc, frame.bus);
            }

            // ── Delta Scanner (si está activo) ──
            if (deltaPhase_ == DELTA_BASELINE || deltaPhase_ == DELTA_ACTIVE) {
                feedDeltaTracker(frame);
            }

            // ── Trend Recorder callback (si registrado) ──
            if (trendCallback_) {
                trendCallback_(frame);
            }

            // ── Monitor passthrough ──
            if (monitorCallback_) {
                monitorCallback_(frame);
            }

            processed++;
        }

        // ── Delta Scanner: verificar timeouts ──
        if (deltaPhase_ == DELTA_BASELINE || deltaPhase_ == DELTA_ACTIVE) {
            if (millis() - deltaStartMs_ > deltaDurationMs_) {
                if (deltaPhase_ == DELTA_BASELINE) {
                    // FIX: Transicionar correctamente a IDLE esperando acción del usuario
                    deltaPhase_ = DELTA_IDLE;
                    baselineDone_ = true;
                    notifyLog("ok", "[DELTA] Baseline capturado: %d IDs", (int)trackers_.size());
                } else {
                    analyzeDelta();
                    deltaPhase_ = DELTA_DONE;
                }
            }
        }

        // ── Regenerar manifiesto si es necesario (máx cada 2s) ──
        if (manifestDirty_ && (millis() - lastManifestMs_ > 2000)) {
            rebuildManifest();
            lastManifestMs_ = millis();
            manifestDirty_ = false;
        }
    }

    // ═══════════════════════════════════════════════════════════════════════
    //  DELTA SCANNER — Proceso A: "Aprender Sensor"
    // ═══════════════════════════════════════════════════════════════════════
    
    // Fase 1: Capturar baseline (estado de reposo)
    void startBaseline(uint32_t durationMs = 5000) {
        trackers_.clear();
        deltaPhase_ = DELTA_BASELINE;
        deltaStartMs_ = millis();
        deltaDurationMs_ = durationMs;
        baselineDone_ = false;
        notifyLog("info", "[DELTA] Capturando baseline %dms...", (int)durationMs);
    }

    // Fase 2: Capturar estado activo (usuario activa algo)
    void startActive(uint32_t durationMs = 5000) {
        if (!baselineDone_) {
            notifyLog("err", "[DELTA] Baseline no capturado aún");
            return;
        }
        // Resetear contadores active
        for (auto& t : trackers_) {
            memset(t.activeMin, 0xFF, 8);
            memset(t.activeMax, 0x00, 8);
            t.activeCount = 0;
            memset(t.changeCount, 0, sizeof(t.changeCount));
            t.hasPrev = false;
        }
        deltaPhase_ = DELTA_ACTIVE;
        deltaStartMs_ = millis();
        deltaDurationMs_ = durationMs;
        notifyLog("info", "[DELTA] Capturando active %dms — ¡Activa el sensor ahora!", (int)durationMs);
    }

    // analyzeBurst: captura + análisis en una sola operación
    void analyzeBurst(uint32_t durationMs = 8000) {
        trackers_.clear();
        baselineDone_ = false;
        
        notifyLog("info", "[DELTA] Burst analysis %dms...", (int)durationMs);
        
        // Capturar todo como baseline directo
        deltaPhase_ = DELTA_ACTIVE;
        deltaStartMs_ = millis();
        deltaDurationMs_ = durationMs;
        
        // Pre-llenar baseline con zeros (sin referencia)
        // El análisis detectará bytes que varían naturalmente
        baselineDone_ = true;
    }

    DeltaPhase getDeltaPhase() const { return deltaPhase_; }
    bool isBaselineDone() const { return baselineDone_; }
    const std::vector<DeltaSensor>& getSensors() const { return sensors_; }

    // ═══════════════════════════════════════════════════════════════════════
    //  MANIFIESTO DE CAPACIDADES
    // ═══════════════════════════════════════════════════════════════════════
    
    void markManifestDirty() { manifestDirty_ = true; }

    // Generar el JSON completo del manifiesto
    String buildManifestJSON() {
        String j;
        j.reserve(2048);
        j = "{\"type\":\"manifest\",\"ts\":"; j += millis() / 1000;
        j += ",\"phase\":\""; j += profile_ ? profile_->getPhaseName() : "None";
        j += "\",\"caps\":[";

        bool first = true;
        for (auto& cap : capabilities_) {
            if (!first) j += ",";
            j += "{\"id\":\""; j += cap.id;
            j += "\",\"name\":\""; j += cap.name;
            j += "\",\"cat\":\""; j += cap.category;
            j += "\",\"type\":\""; j += cap.type;
            j += "\",\"icon\":\""; j += cap.icon;
            j += "\",\"ok\":"; j += cap.available ? "true" : "false";
            j += ",\"val\":"; j += cap.validated ? "true" : "false";
            if (cap.canId > 0) {
                j += ",\"cid\":"; j += cap.canId;
                j += ",\"bus\":"; j += cap.bus;
            }
            if (cap.extra[0]) {
                j += ",\"x\":"; j += cap.extra;  // Ya es JSON
            }
            j += "}";
            first = false;
        }
        j += "],\"delta\":{\"phase\":\"";
        j += deltaPhaseStr();
        j += "\",\"sensors\":"; j += sensors_.size();
        j += ",\"trackers\":"; j += trackers_.size();
        j += "},\"stats\":{\"ids\":"; j += profile_ ? profile_->getUniqueIDs() : 0;
        j += ",\"ecus\":"; j += profile_ ? (int)profile_->ecus.size() : 0;
        j += ",\"funcs\":"; j += profile_ ? (int)profile_->functions.size() : 0;
        j += ",\"q_pending\":"; j += queue_ ? queue_->getPending() : 0;
        j += ",\"q_total\":"; j += queue_ ? queue_->getTotalFrames() : 0;
        j += ",\"q_drop\":"; j += queue_ ? queue_->getDroppedFrames() : 0;
        j += "}}";
        return j;
    }

    // Guardar manifiesto en LittleFS
    bool saveManifest(const char* path = "/manifest.json") {
        File f = LittleFS.open(path, "w");
        if (!f) return false;
        f.print(buildManifestJSON());
        f.close();
        notifyLog("ok", "[CEREBRO] Manifiesto guardado: %s", path);
        return true;
    }

    // Delta Scanner sensors JSON
    String buildDeltaSensorsJSON() {
        String j = "{\"type\":\"delta_sensors\",\"phase\":\"";
        j += deltaPhaseStr();
        j += "\",\"sensors\":[";
        for (size_t i = 0; i < sensors_.size(); i++) {
            if (i > 0) j += ",";
            auto& s = sensors_[i];
            j += "{\"id\":\"0x"; 
            char hex[8]; sprintf(hex, "%03X", s.canId); j += hex;
            j += "\",\"bus\":"; j += s.bus;
            j += ",\"byte\":"; j += s.byteIndex;
            j += ",\"label\":\""; j += s.label;
            j += "\",\"min\":"; j += String(s.minVal, 1);
            j += ",\"max\":"; j += String(s.maxVal, 1);
            j += ",\"last\":"; j += String(s.lastVal, 1);
            j += ",\"changes\":"; j += s.changeCount;
            j += ",\"confirmed\":"; j += s.confirmed ? "true" : "false";
            j += "}";
        }
        j += "]}";
        return j;
    }

    // ═══════════════════════════════════════════════════════════════════════
    //  CALLBACKS — para que main.cpp conecte otros módulos
    // ═══════════════════════════════════════════════════════════════════════
    typedef void (*FrameCallback)(const BusFrame& frame);
    void setTrendCallback(FrameCallback cb) { trendCallback_ = cb; }
    void setMonitorCallback(FrameCallback cb) { monitorCallback_ = cb; }

    // ═══════════════════════════════════════════════════════════════════════
    //  SISTEMA
    // ═══════════════════════════════════════════════════════════════════════
    
    // sys.wipe — Formatear todo el LittleFS
    static void systemWipe() {
        Serial.println("[SYS] WIPE — Formateando LittleFS...");
        LittleFS.format();
        LittleFS.begin(true);
        Serial.println("[SYS] WIPE completo. Reiniciando...");
        delay(500);
        ESP.restart();
    }

    // sys.reboot
    static void systemReboot() {
        Serial.println("[SYS] Reiniciando...");
        delay(200);
        ESP.restart();
    }

private:
    BusQueue*        queue_    = nullptr;
    VehicleProfile*  profile_  = nullptr;
    FeatureRegistry* registry_ = nullptr;
    CANDriver*       can_      = nullptr;
    WebBridge*       webBridge_ = nullptr;
    UDSClient*       uds_      = nullptr;

    // Delta Scanner state
    DeltaPhase deltaPhase_ = DELTA_IDLE;
    uint32_t deltaStartMs_ = 0;
    uint32_t deltaDurationMs_ = 5000;
    bool baselineDone_ = false;
    std::vector<ByteTracker> trackers_;
    std::vector<DeltaSensor> sensors_;

    // Manifest
    std::vector<CapabilityEntry> capabilities_;
    bool     manifestDirty_ = true;
    uint32_t lastManifestMs_ = 0;

    // Callbacks
    FrameCallback trendCallback_   = nullptr;
    FrameCallback monitorCallback_ = nullptr;

    // ── Feed frame al Delta Tracker ──
    void feedDeltaTracker(const BusFrame& frame) {
        // Buscar tracker existente
        ByteTracker* found = nullptr;
        for (auto& t : trackers_) {
            if (t.canId == frame.id && t.bus == frame.bus) {
                found = &t;
                break;
            }
        }

        if (!found) {
            if (trackers_.size() >= 128) return;  // Límite
            ByteTracker t = {};
            t.canId = frame.id;
            t.bus = frame.bus;
            t.dlc = frame.dlc;
            memcpy(t.baseline, frame.data, 8);
            memset(t.baseMin, 0xFF, 8);
            memset(t.baseMax, 0x00, 8);
            t.hasPrev = false;
            trackers_.push_back(t);
            found = &trackers_.back();
        }

        if (deltaPhase_ == DELTA_BASELINE) {
            found->baseCount++;
            for (uint8_t b = 0; b < frame.dlc; b++) {
                if (frame.data[b] < found->baseMin[b]) found->baseMin[b] = frame.data[b];
                if (frame.data[b] > found->baseMax[b]) found->baseMax[b] = frame.data[b];
            }
            memcpy(found->baseline, frame.data, 8);
        } 
        else if (deltaPhase_ == DELTA_ACTIVE) {
            found->activeCount++;
            for (uint8_t b = 0; b < frame.dlc; b++) {
                if (frame.data[b] < found->activeMin[b]) found->activeMin[b] = frame.data[b];
                if (frame.data[b] > found->activeMax[b]) found->activeMax[b] = frame.data[b];
                if (found->hasPrev && frame.data[b] != found->prevData[b]) {
                    found->changeCount[b]++;
                }
            }
            memcpy(found->prevData, frame.data, 8);
            found->hasPrev = true;
        }
    }

    // ── Analizar diferencias baseline vs active ──
    void analyzeDelta() {
        sensors_.clear();
        int discovered = 0;

        for (auto& t : trackers_) {
            if (t.activeCount < 5) continue;  // Muy pocos samples

            for (uint8_t b = 0; b < t.dlc; b++) {
                // ¿Este byte cambió significativamente vs baseline?
                uint8_t baseRange = t.baseMax[b] - t.baseMin[b];
                uint8_t activeRange = t.activeMax[b] - t.activeMin[b];
                float changeRate = (float)t.changeCount[b] / (float)t.activeCount;

                // Criterios para considerar "sensor":
                // 1. Cambió más en active que en baseline
                // 2. Tasa de cambio > 15%
                // 3. Rango activo > rango baseline
                bool isSensor = false;
                if (baselineDone_ && t.baseCount > 0) {
                    // Con baseline: comparar
                    isSensor = (activeRange > baseRange + 3) && (changeRate > 0.10f);
                } else {
                    // Sin baseline (burst mode): cualquier byte que cambie mucho
                    isSensor = (changeRate > 0.15f) && (activeRange > 5);
                }

                if (isSensor && sensors_.size() < 32) {
                    DeltaSensor s = {};
                    s.canId = t.canId;
                    s.bus = t.bus;
                    s.byteIndex = b;
                    s.bitMask = 0xFF;
                    s.minVal = t.activeMin[b];
                    s.maxVal = t.activeMax[b];
                    s.lastVal = t.prevData[b];
                    s.changeCount = t.changeCount[b];
                    s.confirmed = false;
                    s.sensorType = 0;  // byte

                    // Auto-label enriquecido con CANDatabase
                    const KnownCANID* kn = CANDatabase::lookupID(t.canId, t.bus);
                    if (kn) {
                        snprintf(s.label, sizeof(s.label), "%s B%d", kn->module, b);
                    } else {
                        snprintf(s.label, sizeof(s.label), "0x%03X.B%d", t.canId, b);
                    }
                    
                    sensors_.push_back(s);
                    discovered++;
                }
            }
        }

        notifyLog("ok", "[DELTA] Análisis completo: %d sensores descubiertos", discovered);
        manifestDirty_ = true;

        // Guardar sensores descubiertos en profile
        if (profile_) {
            for (auto& s : sensors_) {
                // Agregar como función descubierta
                DiscoveredFunction f;
                f.id = s.canId;
                f.bus = s.bus;
                memset(f.data, 0, 8);
                f.data[s.byteIndex] = 0xFF;  // Marcar byte activo
                f.dlc = 8;
                strncpy(f.name, s.label, sizeof(f.name) - 1);
                f.category = IDCAT_UNKNOWN;
                f.confirmed = false;
                profile_->addFunction(s.canId, s.bus, f.data, f.dlc, s.label, IDCAT_UNKNOWN);
            }
            profile_->save();
        }
    }

    // ── Rebuild del Manifiesto de Capacidades ──
    void rebuildManifest() {
        // FIX: Reservar espacio para evitar fragmentación del heap
        size_t prevSize = capabilities_.size();
        capabilities_.clear();
        if (prevSize > 0) capabilities_.reserve(prevSize + 4);

        // ─── 1. Capacidades estáticas del sistema ───
        addCap("sys_reboot", "Reiniciar", "system", "button", "🔄", true, true);
        addCap("sys_wipe", "Formatear FS", "system", "button", "🗑️", true, true);
        addCap("sys_status", "Estado Sistema", "system", "text", "📊", true, true);

        // ─── 2. Diagnóstico OBD (si hay hardware) ───
        if (can_ && can_->isInitialized()) {
            addCap("obd_connect", "Conectar OBD", "diag", "button", "🔌", true, true);
            addCap("obd_dash", "Dashboard OBD", "diag", "gauge", "📊", true, false);
            addCap("obd_dtc", "Leer DTCs", "diag", "button", "⚠️", true, false);
            addCap("obd_clear", "Borrar DTCs", "diag", "button", "🧹", true, false);
            addCap("obd_vin", "Leer VIN", "diag", "button", "🔍", true, false);
            addCap("scan_pids", "Escanear PIDs", "diag", "button", "📋", true, false);
            addCap("scan_ecu", "Escanear ECUs", "diag", "button", "🔎", true, false);
            addCap("deep_scan", "Deep Scan", "diag", "button", "🧬", true, false);
            addCap("fingerprint", "Fingerprint", "diag", "button", "🧬", true, false);
            addCap("sensor_ranges", "Sensor Ranges", "diag", "button", "📏", true, false);
        }

        // ─── 3. Monitor CAN ───
        addCap("mon_can", "Monitor CAN", "monitor", "button", "📡", true, true);
        addCap("mon_swcan", "Monitor SWCAN", "monitor", "button", "📡", true, true);
        addCap("mon_dual", "Monitor Dual", "monitor", "button", "📡", true, true);
        addCap("capture_5s", "Captura 5s", "capture", "button", "⏱️", true, true);
        addCap("capture_30s", "Captura 30s", "capture", "button", "⏱️", true, true);

        // ─── 4. Delta Scanner ───
        addCap("delta_baseline", "Delta: Baseline", "delta", "button", "📸", true, true);
        addCap("delta_active", "Delta: Activar", "delta", "button", "🎯", true, true);
        addCap("delta_burst", "Delta: Burst", "delta", "button", "⚡", true, true);

        // ─── 5. Trend Recorder ───
        addCap("trend_start", "Grabar Tendencia", "trend", "button", "📈", true, true);
        addCap("trend_stop", "Detener Tendencia", "trend", "button", "⏹️", true, true);

        // ─── 6. Sensores descubiertos por Delta ───
        for (auto& s : sensors_) {
            char capId[24];
            snprintf(capId, sizeof(capId), "ds_%03X_b%d", s.canId, s.byteIndex);
            
            char extraJson[64];
            snprintf(extraJson, sizeof(extraJson), 
                "{\"min\":%.0f,\"max\":%.0f,\"cid\":%u,\"byte\":%d}",
                s.minVal, s.maxVal, s.canId, s.byteIndex);

            CapabilityEntry cap = {};
            strncpy(cap.id, capId, sizeof(cap.id) - 1);
            strncpy(cap.name, s.label, sizeof(cap.name) - 1);
            strncpy(cap.category, "sensor", sizeof(cap.category) - 1);
            strncpy(cap.type, "gauge", sizeof(cap.type) - 1);
            strncpy(cap.icon, "📊", sizeof(cap.icon) - 1);
            cap.available = true;
            cap.validated = s.confirmed;
            cap.canId = s.canId;
            cap.bus = s.bus;
            strncpy(cap.extra, extraJson, sizeof(cap.extra) - 1);
            capabilities_.push_back(cap);
        }

        // ─── 7. Funciones descubiertas del VehicleProfile ───
        if (profile_) {
            for (auto& f : profile_->functions) {
                char capId[24];
                snprintf(capId, sizeof(capId), "fn_%03X", f.id);
                
                // Evitar duplicados con delta sensors
                bool isDup = false;
                for (auto& c : capabilities_) {
                    if (strcmp(c.id, capId) == 0) { isDup = true; break; }
                }
                if (isDup) continue;

                CapabilityEntry cap = {};
                strncpy(cap.id, capId, sizeof(cap.id) - 1);
                strncpy(cap.name, f.name, sizeof(cap.name) - 1);
                strncpy(cap.category, IDCAT_LABELS[(int)f.category], sizeof(cap.category) - 1);
                strncpy(cap.type, f.confirmed ? "button" : "text", sizeof(cap.type) - 1);
                strncpy(cap.icon, "⚡", sizeof(cap.icon) - 1);
                cap.available = true;
                cap.validated = f.confirmed;
                cap.canId = f.id;
                cap.bus = f.bus;
                capabilities_.push_back(cap);
            }
        }

        // ─── 8. Actuadores estáticos (UDS) ───
        if (can_ && can_->isInitialized()) {
            addCap("act_pump", "Bomba Combustible", "actuator", "button", "⛽", true, false);
            addCap("act_fan_low", "Fan LOW", "actuator", "button", "🌀", true, false);
            addCap("act_fan_high", "Fan HIGH", "actuator", "button", "💨", true, false);
            addCap("act_horn", "Claxon", "actuator", "button", "📢", true, false);
            addCap("act_lock", "Cerrar Puertas", "actuator", "button", "🔒", true, false);
            addCap("act_unlock", "Abrir Puertas", "actuator", "button", "🔓", true, false);
            addCap("act_injector", "Inyector Test", "actuator", "button", "💉", true, false);
            addCap("act_abs", "ABS Purge", "actuator", "button", "🛞", true, false);
        }

        // ─── 9. GM / TDM ───
        addCap("tdm_start", "TDM Start", "gm", "button", "🔑", true, true);
        addCap("tdm_stop", "TDM Stop", "gm", "button", "⏹️", true, true);
        addCap("tdm_keygen", "Key Gen", "gm", "button", "🗝️", true, true);

        // ─── 10. CANDatabase — Identificación Multi-Marca ───
        addCap("candb_summary", "CAN Database", "diag", "text", "📚", true, true);
        addCap("candb_identify", "Identificar Marca", "diag", "button", "🔍", true, true);
        addCap("candb_lookup", "Buscar CAN ID", "diag", "button", "🔎", true, true);

        // ─── 11. Donación ───
        addCap("donate_start", "Donar Datos", "donation", "button", "🎁", true, true);
        addCap("donate_stop", "Detener Donación", "donation", "button", "⏹️", true, true);
    }

    void addCap(const char* id, const char* name, const char* cat,
                const char* type, const char* icon, bool avail, bool valid,
                uint32_t canId = 0, uint8_t bus = 0) {
        CapabilityEntry cap = {};
        strncpy(cap.id, id, sizeof(cap.id) - 1);
        strncpy(cap.name, name, sizeof(cap.name) - 1);
        strncpy(cap.category, cat, sizeof(cap.category) - 1);
        strncpy(cap.type, type, sizeof(cap.type) - 1);
        strncpy(cap.icon, icon, sizeof(cap.icon) - 1);
        cap.available = avail;
        cap.validated = valid;
        cap.canId = canId;
        cap.bus = bus;
        cap.extra[0] = 0;
        capabilities_.push_back(cap);
    }

    const char* deltaPhaseStr() const {
        switch (deltaPhase_) {
            case DELTA_IDLE: return "idle";
            case DELTA_BASELINE: return "baseline";
            case DELTA_ACTIVE: return "active";
            case DELTA_ANALYZE: return "analyzing";
            case DELTA_DONE: return "done";
            default: return "unknown";
        }
    }

    void notifyLog(const char* level, const char* fmt, ...);  // Implementado abajo
};

// ─── Implementación de notifyLog (necesita WebBridge forward-declared) ─────
#include "server/WebBridge.h"
inline void SaiyanAnalyzer::notifyLog(const char* level, const char* fmt, ...) {
    char buf[128];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    
    Serial.println(buf);
    if (webBridge_) {
        webBridge_->wsLog(level, buf);
    }
}

#endif
