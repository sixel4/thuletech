/*
 * VCIReport.h — Protocolo de Mensajería Unificado (VCI → CRM)
 * ThuleTech HackTools v4.0 — Ideología Saiyajin
 *
 * El ESP32 NO envía "texto". Envía ESTRUCTURAS de datos JSON estandarizadas
 * que el CRM puede consumir directamente para análisis masivo.
 *
 * FORMATO ESTÁNDAR DE REPORTE:
 * {
 *   "vci_id": "SAIYAN_01",          // ID único de esta VCI
 *   "vin": "ABC123...",              // VIN del vehículo
 *   "timestamp": 1740000000,         // Unix timestamp
 *   "session_id": "sess_xxx",        // ID de sesión de diagnóstico
 *   "vehicle": { make, model, year, platform },
 *   "status": "OK|WARN|FAIL",
 *   "dtcs": [...],                   // Códigos de falla
 *   "sensors": [...],                // Lecturas de sensores
 *   "ecus": [...],                   // ECUs encontradas
 *   "discovery": { ids, ecus, phase },
 *   "health": { heap, psram, temp, uptime }
 * }
 *
 * USOS:
 *   - Sincronización con CRM Saiyan vía HTTP POST
 *   - Generación de Orden de Trabajo automática
 *   - Análisis de flota: si 50 VCIs detectan el mismo error → alerta
 *   - Histórico de diagnósticos por VIN
 */
#ifndef VCI_REPORT_H
#define VCI_REPORT_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include "core/NVSManager.h"

// ── Módulo dentro del reporte ──
enum ReportModule : uint8_t {
    MOD_OBD      = 0,
    MOD_TDM      = 1,
    MOD_SUZUKI   = 2,
    MOD_MONITOR  = 3,
    MOD_ACTUATOR = 4,
    MOD_ECU      = 5,
    MOD_DISCOVERY = 6,
    MOD_SYSTEM   = 7
};

static const char* MODULE_NAMES[] = {
    "OBD", "TDM", "SUZUKI", "MONITOR", "ACTUATOR", "ECU", "DISCOVERY", "SYSTEM"
};

// ── DTC entry (VCI report) ──
struct VCIDTCEntry {
    char code[6];
    char description[64];
    bool active;
};

// ── Sensor entry (VCI report) ──
struct VCISensorEntry {
    uint8_t pid;
    char name[32];
    float value;
    char unit[8];
    char status[12];  // "ok", "warn", "critical"
};

// ── ECU entry (VCI report) ──
struct VCIECUEntry {
    uint32_t txId;
    uint32_t rxId;
    char name[32];
    bool responding;
};

// ═══════════════════════════════════════════════════════════════════════════
class VCIReport {
public:
    VCIReport() {
        clear();
    }

    // ── Identificación de la VCI ──
    void setVCIId(const char* id) { strlcpy(vciId_, id, sizeof(vciId_)); }
    void setVIN(const char* vin) { strlcpy(vin_, vin, sizeof(vin_)); }
    void setSessionId(const char* sid) { strlcpy(sessionId_, sid, sizeof(sessionId_)); }

    // ── Vehículo ──
    void setVehicle(const char* make, const char* model, uint16_t year, const char* platform) {
        strlcpy(make_, make, sizeof(make_));
        strlcpy(model_, model, sizeof(model_));
        year_ = year;
        strlcpy(platform_, platform, sizeof(platform_));
    }

    // ── Estado general ──
    void setStatus(const char* status) { strlcpy(status_, status, sizeof(status_)); }
    void setModule(ReportModule mod) { module_ = mod; }

    // ── Agregar DTC ──
    bool addDTC(const char* code, const char* desc, bool active = true) {
        if (dtcCount_ >= MAX_DTCS) return false;
        strlcpy(dtcs_[dtcCount_].code, code, sizeof(dtcs_[dtcCount_].code));
        strlcpy(dtcs_[dtcCount_].description, desc, sizeof(dtcs_[dtcCount_].description));
        dtcs_[dtcCount_].active = active;
        dtcCount_++;
        return true;
    }

    // ── Agregar Sensor ──
    bool addSensor(uint8_t pid, const char* name, float val, const char* unit, const char* status) {
        if (sensorCount_ >= MAX_SENSORS) return false;
        sensors_[sensorCount_].pid = pid;
        strlcpy(sensors_[sensorCount_].name, name, 32);
        sensors_[sensorCount_].value = val;
        strlcpy(sensors_[sensorCount_].unit, unit, 8);
        strlcpy(sensors_[sensorCount_].status, status, 12);
        sensorCount_++;
        return true;
    }

    // ── Agregar ECU ──
    bool addECU(uint32_t txId, uint32_t rxId, const char* name, bool responding) {
        if (ecuCount_ >= MAX_ECUS) return false;
        ecus_[ecuCount_].txId = txId;
        ecus_[ecuCount_].rxId = rxId;
        strlcpy(ecus_[ecuCount_].name, name, 32);
        ecus_[ecuCount_].responding = responding;
        ecuCount_++;
        return true;
    }

    // ── Raw hex (para datos CAN crudos) ──
    void setRawHex(const char* hex) { strlcpy(rawHex_, hex, sizeof(rawHex_)); }

    // ── Discovery stats ──
    void setDiscovery(uint16_t uniqueIDs, uint8_t ecus, const char* phase) {
        discIDs_ = uniqueIDs;
        discECUs_ = ecus;
        strlcpy(discPhase_, phase, sizeof(discPhase_));
    }

    // ── Health data ──
    void setHealth(uint32_t heap, uint32_t psram, float tempC, uint32_t uptimeSec) {
        healthHeap_ = heap;
        healthPsram_ = psram;
        healthTemp_ = tempC;
        healthUptime_ = uptimeSec;
    }

    // ── Notas del técnico ──
    void setNotes(const char* notes) { strlcpy(notes_, notes, sizeof(notes_)); }

    // ── Limpiar reporte ──
    void clear() {
        memset(vciId_, 0, sizeof(vciId_));
        memset(vin_, 0, sizeof(vin_));
        memset(sessionId_, 0, sizeof(sessionId_));
        memset(make_, 0, sizeof(make_));
        memset(model_, 0, sizeof(model_));
        memset(platform_, 0, sizeof(platform_));
        memset(status_, 0, sizeof(status_));
        memset(rawHex_, 0, sizeof(rawHex_));
        memset(discPhase_, 0, sizeof(discPhase_));
        memset(notes_, 0, sizeof(notes_));
        year_ = 0;
        module_ = MOD_SYSTEM;
        dtcCount_ = 0;
        sensorCount_ = 0;
        ecuCount_ = 0;
        discIDs_ = 0;
        discECUs_ = 0;
        healthHeap_ = 0;
        healthPsram_ = 0;
        healthTemp_ = 0;
        healthUptime_ = 0;

        // Default VCI ID from NVS
        String id = NVSManager::getString("vci_id", "SAIYAN_01");
        strlcpy(vciId_, id.c_str(), sizeof(vciId_));
    }

    // ═══════════════════════════════════════════════════════════════════
    //  SERIALIZAR A JSON — Formato estándar CRM Saiyan
    // ═══════════════════════════════════════════════════════════════════
    String buildJSON() {
        JsonDocument doc;

        // Cabecera
        doc["vci_id"] = vciId_;
        doc["vin"] = vin_[0] ? vin_ : "UNKNOWN";
        doc["timestamp"] = millis() / 1000;  // Relativo (sin RTC)
        doc["session_id"] = sessionId_[0] ? sessionId_ : generateSessionId();
        doc["status"] = status_[0] ? status_ : "OK";
        doc["module"] = MODULE_NAMES[module_];

        // Vehículo
        JsonObject veh = doc["vehicle"].to<JsonObject>();
        veh["make"] = make_[0] ? make_ : "Unknown";
        veh["model"] = model_[0] ? model_ : "Unknown";
        veh["year"] = year_;
        veh["platform"] = platform_[0] ? platform_ : "Unknown";

        // DTCs
        if (dtcCount_ > 0) {
            JsonArray dtcArr = doc["dtcs"].to<JsonArray>();
            for (uint8_t i = 0; i < dtcCount_; i++) {
                JsonObject d = dtcArr.add<JsonObject>();
                d["code"] = dtcs_[i].code;
                d["desc"] = dtcs_[i].description;
                d["active"] = dtcs_[i].active;
            }
        }

        // Sensores
        if (sensorCount_ > 0) {
            JsonArray sArr = doc["sensors"].to<JsonArray>();
            for (uint8_t i = 0; i < sensorCount_; i++) {
                JsonObject s = sArr.add<JsonObject>();
                s["pid"] = sensors_[i].pid;
                s["name"] = sensors_[i].name;
                s["value"] = serialized(String(sensors_[i].value, 2));
                s["unit"] = sensors_[i].unit;
                s["status"] = sensors_[i].status;
            }
        }

        // ECUs
        if (ecuCount_ > 0) {
            JsonArray eArr = doc["ecus"].to<JsonArray>();
            for (uint8_t i = 0; i < ecuCount_; i++) {
                JsonObject e = eArr.add<JsonObject>();
                char txH[8], rxH[8];
                snprintf(txH, sizeof(txH), "0x%03X", ecus_[i].txId);
                snprintf(rxH, sizeof(rxH), "0x%03X", ecus_[i].rxId);
                e["tx"] = txH;
                e["rx"] = rxH;
                e["name"] = ecus_[i].name;
                e["ok"] = ecus_[i].responding;
            }
        }

        // Raw hex
        if (rawHex_[0]) doc["raw_hex"] = rawHex_;

        // Discovery
        if (discIDs_ > 0) {
            JsonObject disc = doc["discovery"].to<JsonObject>();
            disc["unique_ids"] = discIDs_;
            disc["ecus"] = discECUs_;
            disc["phase"] = discPhase_;
        }

        // Health
        JsonObject health = doc["health"].to<JsonObject>();
        health["heap"] = healthHeap_ ? healthHeap_ : ESP.getFreeHeap();
        health["psram"] = healthPsram_ ? healthPsram_ : ESP.getFreePsram();
        health["temp"] = serialized(String(healthTemp_, 1));
        health["uptime"] = healthUptime_ ? healthUptime_ : (millis() / 1000);

        // Notas
        if (notes_[0]) doc["notes"] = notes_;

        String output;
        serializeJson(doc, output);
        return output;
    }

    // ═══════════════════════════════════════════════════════════════════
    //  GUARDAR EN LittleFS — Historial local
    // ═══════════════════════════════════════════════════════════════════
    bool saveToFile(const char* filename = nullptr) {
        char path[64];
        if (filename) {
            snprintf(path, sizeof(path), "/reports/%s", filename);
        } else {
            snprintf(path, sizeof(path), "/reports/rpt_%lu.json", millis());
        }

        LittleFS.mkdir("/reports");
        File f = LittleFS.open(path, "w");
        if (!f) return false;
        f.print(buildJSON());
        f.close();
        return true;
    }

    // ── Getters ──
    const char* getVCIId() const { return vciId_; }
    const char* getVIN() const { return vin_; }
    uint8_t getDTCCount() const { return dtcCount_; }
    uint8_t getSensorCount() const { return sensorCount_; }
    uint8_t getECUCount() const { return ecuCount_; }

private:
    static const uint8_t MAX_DTCS    = 20;
    static const uint8_t MAX_SENSORS = 16;
    static const uint8_t MAX_ECUS    = 16;

    char vciId_[24];
    char vin_[18];
    char sessionId_[24];
    char make_[24];
    char model_[24];
    char platform_[16];
    char status_[12];
    uint16_t year_;
    ReportModule module_;

    VCIDTCEntry   dtcs_[MAX_DTCS];
    uint8_t    dtcCount_;
    VCISensorEntry sensors_[MAX_SENSORS];
    uint8_t    sensorCount_;
    VCIECUEntry   ecus_[MAX_ECUS];
    uint8_t    ecuCount_;

    char rawHex_[128];

    uint16_t discIDs_;
    uint8_t  discECUs_;
    char     discPhase_[16];

    uint32_t healthHeap_;
    uint32_t healthPsram_;
    float    healthTemp_;
    uint32_t healthUptime_;

    char notes_[128];

    // ── Generar session ID único basado en millis + random ──
    static String generateSessionId() {
        char sid[24];
        snprintf(sid, sizeof(sid), "sess_%08lX%04X", millis(), (uint16_t)esp_random());
        return String(sid);
    }
};

#endif
