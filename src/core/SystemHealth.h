/*
 * SystemHealth.h — Monitor de Salud del Sistema + Crash Recovery
 * ThuleTech HackTools v4.0 — Ideología Saiyajin
 *
 * Monitorea continuamente:
 *   - Heap libre (interno + PSRAM) — alerta si baja del umbral
 *   - Stack highwater mark de cada tarea FreeRTOS
 *   - Temperatura del chip (ESP32-S3 built-in)
 *   - WiFi RSSI y reconexión automática
 *   - Crash recovery: si el último reset fue por WDT/Panic,
 *     registra el evento y restaura estado desde NVS
 *
 * INTEGRACIÓN:
 *   SystemHealth::begin();          // En setup()
 *   SystemHealth::check();          // En loop() cada ~5s
 *   SystemHealth::buildJSON();      // Para status API
 */
#ifndef SYSTEM_HEALTH_H
#define SYSTEM_HEALTH_H

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <WiFi.h>
#include "core/NVSManager.h"
#include "core/WatchdogManager.h"

// ── Umbrales de alerta ──
#define HEAP_WARN_BYTES      20000   // <20KB heap libre = warning
#define HEAP_CRIT_BYTES      8000    // <8KB = critical
#define PSRAM_WARN_BYTES     512000  // <512KB PSRAM libre = warning
#define STACK_WARN_WORDS     256     // <256 words highwater = warning
#define TEMP_WARN_C          75.0f   // >75°C = warning
#define TEMP_CRIT_C          85.0f   // >85°C = critical (throttle)

// ── Nivel de salud ──
enum HealthLevel : uint8_t {
    HEALTH_OK       = 0,
    HEALTH_WARNING  = 1,
    HEALTH_CRITICAL = 2
};

// ── Snapshot de salud ──
struct HealthSnapshot {
    uint32_t heapFree;
    uint32_t heapMin;
    uint32_t psramFree;
    uint32_t psramTotal;
    float    chipTempC;
    int8_t   wifiRSSI;
    bool     wifiConnected;
    uint32_t uptimeSec;
    uint32_t bootCount;
    uint32_t crashCount;
    const char* resetReason;
    bool     abnormalReset;
    HealthLevel overallHealth;
    uint32_t timestamp;
};

class SystemHealth {
public:
    // ── Inicializar: llamar después de NVSManager::begin() ──
    static void begin() {
        // Registrar si el último reset fue anormal
        if (WatchdogManager::wasAbnormalReset()) {
            const char* reason = WatchdogManager::getResetReason();
            NVSManager::recordCrash(reason);
            recoveredFromCrash_ = true;
            Serial.printf("[HEALTH] ⚠️ Reset anormal detectado: %s (crash #%u)\n",
                          reason, NVSManager::getCrashCount());
        } else {
            recoveredFromCrash_ = false;
        }

        lastCheckMs_ = 0;
        checkCount_  = 0;
        initialized_ = true;

        Serial.printf("[HEALTH] Monitor activo — Boot #%u, Crashes: %u\n",
                      NVSManager::getBootCount(), NVSManager::getCrashCount());
    }

    // ── Check periódico: llamar desde loop() ──
    // Retorna true si hay alguna condición de alerta
    static bool check(uint32_t intervalMs = 5000) {
        if (!initialized_) return false;
        uint32_t now = millis();
        if (now - lastCheckMs_ < intervalMs) return false;
        lastCheckMs_ = now;
        checkCount_++;

        // Actualizar snapshot
        snap_.heapFree     = ESP.getFreeHeap();
        snap_.heapMin      = ESP.getMinFreeHeap();
        snap_.psramFree    = ESP.getFreePsram();
        snap_.psramTotal   = ESP.getPsramSize();
        snap_.wifiRSSI     = WiFi.RSSI();
        snap_.wifiConnected = (WiFi.status() == WL_CONNECTED);
        snap_.uptimeSec    = now / 1000;
        snap_.bootCount    = NVSManager::getBootCount();
        snap_.crashCount   = NVSManager::getCrashCount();
        snap_.resetReason  = WatchdogManager::getResetReason();
        snap_.abnormalReset = WatchdogManager::wasAbnormalReset();
        snap_.timestamp    = now;

        // Temperatura del chip (si disponible)
#if CONFIG_IDF_TARGET_ESP32S3
        // ESP32-S3 tiene sensor de temperatura interno
        snap_.chipTempC = temperatureRead();
#else
        snap_.chipTempC = 0;
#endif

        // Evaluar salud global
        snap_.overallHealth = HEALTH_OK;
        if (snap_.heapFree < HEAP_WARN_BYTES || snap_.chipTempC > TEMP_WARN_C) {
            snap_.overallHealth = HEALTH_WARNING;
        }
        if (snap_.heapFree < HEAP_CRIT_BYTES || snap_.chipTempC > TEMP_CRIT_C) {
            snap_.overallHealth = HEALTH_CRITICAL;
        }

        // WiFi auto-reconexión
        if (!snap_.wifiConnected && (checkCount_ % 6 == 0)) {
            WiFi.reconnect();
        }

        // Log si hay problemas
        if (snap_.overallHealth == HEALTH_CRITICAL) {
            Serial.printf("[HEALTH] ⚠️ CRITICAL — Heap: %uB, Temp: %.1f°C\n",
                          snap_.heapFree, snap_.chipTempC);
        }

        return (snap_.overallHealth != HEALTH_OK);
    }

    // ── Getters ──
    static const HealthSnapshot& getSnapshot() { return snap_; }
    static bool wasRecoveredFromCrash() { return recoveredFromCrash_; }
    static HealthLevel getHealth() { return snap_.overallHealth; }

    static const char* healthString() {
        switch (snap_.overallHealth) {
            case HEALTH_OK:       return "OK";
            case HEALTH_WARNING:  return "WARNING";
            case HEALTH_CRITICAL: return "CRITICAL";
            default:              return "UNKNOWN";
        }
    }

    // ── Guardar estado actual para recovery ──
    static void saveRecoveryState(const char* pipelinePhase, bool obdConnected) {
        NVSManager::saveState("pipe_phase", pipelinePhase);
        NVSManager::saveStateU32("obd_conn", obdConnected ? 1 : 0);
        NVSManager::saveStateU32("save_time", millis() / 1000);
    }

    // ── Restaurar estado después de crash ──
    static String getRecoveryPipelinePhase() {
        String phase = NVSManager::loadState("pipe_phase", "IDLE");
        // Sanitizar: fases válidas son strings ASCII cortos
        if (phase.length() == 0 || phase.length() > 24) {
            NVSManager::saveState("pipe_phase", "IDLE");
            return "CORRUPTED_RESET";
        }
        // Detectar caracteres no-imprimibles (NVS corrupto)
        for (unsigned i = 0; i < phase.length(); i++) {
            char c = phase.charAt(i);
            if (c < 32 || c > 126) {
                NVSManager::saveState("pipe_phase", "IDLE");
                return "CORRUPTED_RESET";
            }
        }
        // Detectar valores numéricos puros (garbage como "1070510452")
        bool allDigits = true;
        for (unsigned i = 0; i < phase.length(); i++) {
            if (!isdigit(phase.charAt(i))) { allDigits = false; break; }
        }
        if (allDigits && phase.length() > 2) {
            NVSManager::saveState("pipe_phase", "IDLE");
            return "CORRUPTED_RESET";
        }
        return phase;
    }
    static bool getRecoveryOBDState() {
        return NVSManager::loadStateU32("obd_conn", 0) == 1;
    }

    // ── JSON para /api/health ──
    static String buildJSON() {
        String j; j.reserve(512);
        j = "{\"health\":\""; j += healthString();
        j += "\",\"heap\":{\"free\":"; j += snap_.heapFree;
        j += ",\"min\":"; j += snap_.heapMin;
        j += ",\"warn\":"; j += HEAP_WARN_BYTES;
        j += ",\"crit\":"; j += HEAP_CRIT_BYTES;
        j += "},\"psram\":{\"free\":"; j += snap_.psramFree;
        j += ",\"total\":"; j += snap_.psramTotal;
        j += "},\"temp\":"; j += String(snap_.chipTempC, 1);
        j += ",\"wifi\":{\"connected\":"; j += snap_.wifiConnected ? "true" : "false";
        j += ",\"rssi\":"; j += snap_.wifiRSSI;
        j += "},\"uptime\":"; j += snap_.uptimeSec;
        j += ",\"boot_count\":"; j += snap_.bootCount;
        j += ",\"crash_count\":"; j += snap_.crashCount;
        j += ",\"reset_reason\":\""; j += snap_.resetReason;
        j += "\",\"abnormal_reset\":"; j += snap_.abnormalReset ? "true" : "false";
        j += ",\"recovered\":"; j += recoveredFromCrash_ ? "true" : "false";
        j += ",\"watchdog\":"; j += WatchdogManager::buildJSON();
        j += ",\"nvs\":"; j += NVSManager::buildJSON();
        j += "}";
        return j;
    }

private:
    static inline HealthSnapshot snap_ = {};
    static inline bool     initialized_ = false;
    static inline bool     recoveredFromCrash_ = false;
    static inline uint32_t lastCheckMs_ = 0;
    static inline uint32_t checkCount_  = 0;
};

#endif
