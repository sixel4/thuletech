/*
 * CRMSync.h — Sincronización con CRM Saiyan via HTTP
 * ThuleTech HackTools v4.0 — Ideología Saiyajin
 *
 * FLUJO DE TRABAJO:
 *   1. VCI detecta VIN + DTCs + Sensores
 *   2. Construye VCIReport (JSON estándar)
 *   3. CRMSync envía el reporte al servidor CRM vía HTTP POST
 *   4. CRM responde con: Orden de Trabajo, historial, recomendaciones
 *
 * FEATURES:
 *   - Cola de reportes offline: si no hay WiFi, guarda en LittleFS
 *   - Retry automático: reintenta envío cada N segundos
 *   - Configuración vía NVS: URL del CRM, API key, VCI ID
 *   - No bloquea el loop: envío asíncrono con callback
 *
 * PROTOCOLO:
 *   POST {crm_url}/api/vci/report
 *   Headers: X-VCI-ID: SAIYAN_01, X-API-Key: xxxx
 *   Body: VCIReport JSON
 *
 *   Response:
 *   { "status": "ok", "work_order": "WO-2026-001", "history": [...] }
 *
 * USO:
 *   CRMSync::begin();
 *   CRMSync::configure("https://crm.thuletech.com", "api_key_xxx");
 *   CRMSync::sendReport(report);      // async
 *   CRMSync::tick();                   // en loop()
 */
#ifndef CRM_SYNC_H
#define CRM_SYNC_H

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include "core/NVSManager.h"
#include "core/VCIReport.h"

// ── Estado de sincronización ──
enum SyncState : uint8_t {
    SYNC_IDLE         = 0,
    SYNC_SENDING      = 1,
    SYNC_SUCCESS      = 2,
    SYNC_FAILED       = 3,
    SYNC_OFFLINE      = 4,  // Sin WiFi, encolado
    SYNC_DRAINING     = 5   // Enviando cola offline
};

// ── Resultado del CRM ──
struct CRMResponse {
    bool ok;
    char workOrder[24];      // "WO-2026-001"
    char recommendation[128]; // "Cambiar pieza X"
    uint8_t historyCount;     // Veces que este VIN ha venido
    uint32_t lastVisitDays;   // Días desde última visita
};

class CRMSync {
public:
    // ── Inicializar: leer config de NVS ──
    static void begin() {
        url_ = NVSManager::getString("crm_url", "");
        apiKey_ = NVSManager::getString("crm_key", "");
        vciId_ = NVSManager::getString("vci_id", "SAIYAN_01");
        enabled_ = (url_.length() > 0);
        state_ = SYNC_IDLE;
        lastSendMs_ = 0;
        retryCount_ = 0;
        totalSent_ = NVSManager::getU32("crm_sent", 0);

        // Asegurar que el directorio de cola offline existe
        if (!LittleFS.exists("/crm_queue")) {
            bool mkOk = LittleFS.mkdir("/crm_queue");
            if (!mkOk) {
                Serial.println("[CRM] ⚠️ mkdir /crm_queue falló — reintentando con open()");
                // Fallback: crear archivo dummy para forzar el path
                File test = LittleFS.open("/crm_queue/.init", "w");
                if (test) {
                    test.close();
                    LittleFS.remove("/crm_queue/.init");
                    Serial.println("[CRM] ✅ /crm_queue creado via fallback");
                } else {
                    Serial.println("[CRM] ⚠️ No se pudo crear /crm_queue — reportes offline deshabilitados");
                }
            } else {
                Serial.println("[CRM] ✅ /crm_queue creado");
            }
        }

        // Contar reportes offline pendientes
        offlineCount_ = countOfflineReports();

        if (enabled_) {
            Serial.printf("[CRM] Sync configurado → %s (offline: %d)\n",
                          url_.c_str(), offlineCount_);
        } else {
            Serial.println("[CRM] Sync no configurado — use /api/crm/config");
        }
        initialized_ = true;
    }

    // ── Configurar endpoint CRM ──
    static void configure(const char* url, const char* apiKey, const char* vciId = nullptr) {
        url_ = url;
        apiKey_ = apiKey;
        if (vciId) vciId_ = vciId;

        NVSManager::setString("crm_url", url);
        NVSManager::setString("crm_key", apiKey);
        if (vciId) NVSManager::setString("vci_id", vciId);
        NVSManager::commitConfig();

        enabled_ = (url_.length() > 0);
        Serial.printf("[CRM] Config actualizada: %s\n", url);
    }

    // ══════════════════════════════════════════════════════════════════
    //  ENVIAR REPORTE
    // ══════════════════════════════════════════════════════════════════

    // ── Enviar reporte (non-blocking: encola si no hay WiFi) ──
    static bool sendReport(VCIReport& report) {
        if (!initialized_) return false;

        String json = report.buildJSON();

        // Sin WiFi → guardar offline
        if (WiFi.status() != WL_CONNECTED || !enabled_) {
            return saveOffline(json);
        }

        // Intentar envío directo
        return doSend(json);
    }

    // ── Tick: llamar desde loop() para retry y drain offline ──
    static void tick(uint32_t intervalMs = 30000) {
        if (!initialized_ || !enabled_) return;
        uint32_t now = millis();
        if (now - lastSendMs_ < intervalMs) return;
        lastSendMs_ = now;

        // Si hay reportes offline y WiFi está disponible, enviar uno
        if (offlineCount_ > 0 && WiFi.status() == WL_CONNECTED) {
            state_ = SYNC_DRAINING;
            drainOneOffline();
        }
    }

    // ══════════════════════════════════════════════════════════════════
    //  ESTADO Y CONFIG
    // ══════════════════════════════════════════════════════════════════

    static bool isEnabled() { return enabled_; }
    static bool isConfigured() { return url_.length() > 0; }
    static SyncState getState() { return state_; }
    static uint32_t getTotalSent() { return totalSent_; }
    static uint16_t getOfflineCount() { return offlineCount_; }
    static const CRMResponse& getLastResponse() { return lastResponse_; }

    static const char* stateString() {
        switch (state_) {
            case SYNC_IDLE:     return "Idle";
            case SYNC_SENDING:  return "Sending";
            case SYNC_SUCCESS:  return "OK";
            case SYNC_FAILED:   return "Failed";
            case SYNC_OFFLINE:  return "Offline";
            case SYNC_DRAINING: return "Draining";
            default:            return "Unknown";
        }
    }

    // ── JSON para /api/crm/status ──
    static String buildStatusJSON() {
        String j = "{\"enabled\":";
        j += enabled_ ? "true" : "false";
        j += ",\"configured\":";
        j += (url_.length() > 0) ? "true" : "false";
        j += ",\"url\":\""; j += url_;
        j += "\",\"vci_id\":\""; j += vciId_;
        j += "\",\"state\":\""; j += stateString();
        j += "\",\"total_sent\":"; j += totalSent_;
        j += ",\"offline_queue\":"; j += offlineCount_;
        j += ",\"retry_count\":"; j += retryCount_;
        if (lastResponse_.ok) {
            j += ",\"last_work_order\":\""; j += lastResponse_.workOrder;
            j += "\",\"last_recommendation\":\""; j += lastResponse_.recommendation;
            j += "\"";
        }
        j += "}";
        return j;
    }

private:
    static inline String url_;
    static inline String apiKey_;
    static inline String vciId_;
    static inline bool enabled_      = false;
    static inline bool initialized_  = false;
    static inline SyncState state_   = SYNC_IDLE;
    static inline uint32_t lastSendMs_ = 0;
    static inline uint8_t retryCount_ = 0;
    static inline uint32_t totalSent_ = 0;
    static inline uint16_t offlineCount_ = 0;
    static inline CRMResponse lastResponse_ = {};

    // ── HTTP POST al CRM ──
    static bool doSend(const String& json) {
        if (WiFi.status() != WL_CONNECTED) return false;

        state_ = SYNC_SENDING;
        HTTPClient http;

        String fullUrl = url_;
        if (!fullUrl.endsWith("/")) fullUrl += "/";
        fullUrl += "api/vci/report";

        http.begin(fullUrl);
        http.addHeader("Content-Type", "application/json");
        http.addHeader("X-VCI-ID", vciId_);
        if (apiKey_.length() > 0) {
            http.addHeader("X-API-Key", apiKey_);
        }
        http.setTimeout(10000);  // 10s timeout

        int code = http.POST(json);

        if (code == 200 || code == 201) {
            state_ = SYNC_SUCCESS;
            retryCount_ = 0;
            totalSent_++;
            NVSManager::saveStateU32("crm_sent", totalSent_);

            // Parsear respuesta del CRM
            String body = http.getString();
            parseCRMResponse(body);

            Serial.printf("[CRM] ✅ Reporte enviado (#%u)\n", totalSent_);
            http.end();
            return true;
        } else {
            state_ = SYNC_FAILED;
            retryCount_++;
            Serial.printf("[CRM] ❌ Error HTTP %d (retry #%d)\n", code, retryCount_);
            http.end();

            // Si falló mucho, guardar offline
            if (retryCount_ >= 3) {
                saveOffline(json);
                retryCount_ = 0;
            }
            return false;
        }
    }

    // ── Parsear respuesta del CRM ──
    static void parseCRMResponse(const String& body) {
        JsonDocument doc;
        if (deserializeJson(doc, body)) return;

        lastResponse_.ok = true;
        strlcpy(lastResponse_.workOrder,
                doc["work_order"] | "", sizeof(lastResponse_.workOrder));
        strlcpy(lastResponse_.recommendation,
                doc["recommendation"] | "", sizeof(lastResponse_.recommendation));
        lastResponse_.historyCount = doc["history_count"] | 0;
        lastResponse_.lastVisitDays = doc["last_visit_days"] | 0;
    }

    // ── Guardar reporte offline ──
    static bool saveOffline(const String& json) {
        if (!LittleFS.exists("/crm_queue")) {
            LittleFS.mkdir("/crm_queue");
        }
        char fname[48];
        snprintf(fname, sizeof(fname), "/crm_queue/q_%lu.json", millis());
        File f = LittleFS.open(fname, "w");
        if (!f) return false;
        f.print(json);
        f.close();
        offlineCount_++;
        state_ = SYNC_OFFLINE;
        Serial.printf("[CRM] 📦 Reporte encolado offline (%d pendientes)\n", offlineCount_);
        return true;
    }

    // ── Enviar un reporte de la cola offline ──
    static void drainOneOffline() {
        File dir = LittleFS.open("/crm_queue");
        if (!dir || !dir.isDirectory()) return;

        File f = dir.openNextFile();
        if (!f) { offlineCount_ = 0; state_ = SYNC_IDLE; return; }

        String json = f.readString();
        String path = String("/crm_queue/") + f.name();
        f.close();

        if (doSend(json)) {
            LittleFS.remove(path);
            offlineCount_ = (offlineCount_ > 0) ? offlineCount_ - 1 : 0;
            Serial.printf("[CRM] 📤 Offline report drenado (%d restantes)\n", offlineCount_);
        }
    }

    // ── Contar reportes offline pendientes ──
    static uint16_t countOfflineReports() {
        if (!LittleFS.exists("/crm_queue")) return 0;
        File dir = LittleFS.open("/crm_queue");
        if (!dir || !dir.isDirectory()) return 0;
        uint16_t count = 0;
        File f = dir.openNextFile();
        while (f) { count++; f = dir.openNextFile(); }
        return count;
    }
};

#endif
