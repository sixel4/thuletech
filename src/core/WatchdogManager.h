/*
 * WatchdogManager.h — Guardián de Nivel Militar
 * ThuleTech HackTools v4.0 — Ideología Saiyajin
 *
 * Implementa Watchdog Timers (WDT) para ambos cores del ESP32-S3.
 * Si el sistema se cuelga por ruido eléctrico del motor o cualquier
 * anomalía, el guardián reinicia el sistema en milisegundos y lo
 * devuelve exactamente al estado donde estaba (via NVSManager).
 *
 * ARQUITECTURA:
 *   Core 0 (Vigilante/BusQueue): Task WDT — reinicia si la tarea CAN muere
 *   Core 1 (Cerebro/loop):       Task WDT — reinicia si loop() se congela
 *   Sistema:                      Interrupt WDT — último recurso
 *
 * USO:
 *   WatchdogManager::begin(8000);   // 8s timeout
 *   // En loop():
 *   WatchdogManager::feed();        // Alimentar watchdog
 *   // En FreeRTOS task:
 *   WatchdogManager::feedTask();    // Alimentar desde tarea
 */
#ifndef WATCHDOG_MANAGER_H
#define WATCHDOG_MANAGER_H

#include <Arduino.h>
#include <esp_task_wdt.h>
#include <esp_system.h>

class WatchdogManager {
public:
    // ── Inicializar WDT con timeout en ms ──
    // panic=true → reinicia ESP32 si no se alimenta a tiempo
    static bool begin(uint32_t timeoutMs = 8000, bool panic = true) {
        timeoutMs_ = timeoutMs;
        enabled_ = true;

        // ESP-IDF v4.4 API: esp_task_wdt_init(timeout_seconds, panic)
        uint32_t timeoutSec = timeoutMs / 1000;
        if (timeoutSec < 1) timeoutSec = 1;

        esp_err_t err = esp_task_wdt_init(timeoutSec, panic);
        if (err == ESP_ERR_INVALID_STATE) {
            // Ya inicializado — OK, continuamos
        } else if (err != ESP_OK) {
            Serial.printf("[WDT] Error init: %d\n", err);
            enabled_ = false;
            return false;
        }

        // Suscribir la tarea actual (loop = Core 1)
        err = esp_task_wdt_add(nullptr);
        if (err == ESP_ERR_INVALID_STATE) {
            // Ya suscrita, OK
        } else if (err != ESP_OK) {
            Serial.printf("[WDT] Error add task: %d\n", err);
        }

        lastFeedMs_ = millis();
        Serial.printf("[WDT] Guardián activo — %lums timeout, panic=%s\n",
                      timeoutMs, panic ? "SI" : "NO");
        return true;
    }

    // ── Alimentar WDT desde loop() (Core 1) ──
    static void feed() {
        if (!enabled_) return;
        esp_task_wdt_reset();
        lastFeedMs_ = millis();
        feedCount_++;
    }

    // ── Alimentar WDT desde una tarea FreeRTOS (Core 0) ──
    // NOTA: NO depende de enabled_ — las tareas suscritas via subscribe()
    // son independientes del disable/enable que maneja loopTask en Core 1.
    static void feedTask() {
        esp_task_wdt_reset();
    }

    // ── Suscribir una tarea FreeRTOS al WDT ──
    static bool subscribe(TaskHandle_t task = nullptr) {
        esp_err_t err = esp_task_wdt_add(task);
        return (err == ESP_OK || err == ESP_ERR_INVALID_STATE);
    }

    // ── Desuscribir tarea (para operaciones largas controladas) ──
    static bool unsubscribe(TaskHandle_t task = nullptr) {
        esp_err_t err = esp_task_wdt_delete(task);
        return (err == ESP_OK);
    }

    // ── Deshabilitar temporalmente (para flash/OTA/scans largos) ──
    static void disable() {
        if (!enabled_) return;
        // Alimentar una última vez antes de desuscribir
        esp_task_wdt_reset();
        esp_err_t err = esp_task_wdt_delete(nullptr);
        if (err == ESP_OK || err == ESP_ERR_NOT_FOUND) {
            enabled_ = false;
            Serial.println("[WDT] Guardián DESACTIVADO (temporal)");
        } else {
            // Falló el delete — intentar de nuevo con handle explícito
            TaskHandle_t me = xTaskGetCurrentTaskHandle();
            err = esp_task_wdt_delete(me);
            if (err == ESP_OK || err == ESP_ERR_NOT_FOUND) {
                enabled_ = false;
                Serial.println("[WDT] Guardián DESACTIVADO (handle explícito)");
            } else {
                Serial.printf("[WDT] ⚠️ disable falló (err=%d) — WDT sigue activo\n", (int)err);
                // NO poner enabled_=false — feed() seguirá funcionando como safety net
            }
        }
    }

    // ── Re-habilitar después de operación crítica ──
    static void enable() {
        if (enabled_) return;
        esp_err_t err = esp_task_wdt_add(nullptr);
        if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
            enabled_ = true;
            lastFeedMs_ = millis();
            esp_task_wdt_reset();  // Feed inmediato tras reactivar
            Serial.println("[WDT] Guardián REACTIVADO");
        } else {
            // Intentar con handle explícito
            TaskHandle_t me = xTaskGetCurrentTaskHandle();
            err = esp_task_wdt_add(me);
            if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
                enabled_ = true;
                lastFeedMs_ = millis();
                esp_task_wdt_reset();
                Serial.println("[WDT] Guardián REACTIVADO (handle explícito)");
            } else {
                Serial.printf("[WDT] ⚠️ enable falló (err=%d)\n", (int)err);
                // Forzar estado habilitado para que feed() funcione
                enabled_ = true;
                lastFeedMs_ = millis();
            }
        }
    }

    // ── Obtener razón del último reset ──
    static const char* getResetReason() {
        esp_reset_reason_t reason = esp_reset_reason();
        switch (reason) {
            case ESP_RST_POWERON:  return "Power-on";
            case ESP_RST_EXT:     return "External";
            case ESP_RST_SW:      return "Software";
            case ESP_RST_PANIC:   return "Panic/Exception";
            case ESP_RST_INT_WDT: return "Interrupt WDT";
            case ESP_RST_TASK_WDT: return "Task WDT";
            case ESP_RST_WDT:     return "Other WDT";
            case ESP_RST_DEEPSLEEP: return "Deep Sleep";
            case ESP_RST_BROWNOUT: return "Brownout";
            case ESP_RST_SDIO:    return "SDIO";
            default:              return "Unknown";
        }
    }

    // ── ¿Fue el último reset un crash/WDT? ──
    static bool wasAbnormalReset() {
        esp_reset_reason_t r = esp_reset_reason();
        return (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT ||
                r == ESP_RST_TASK_WDT || r == ESP_RST_WDT ||
                r == ESP_RST_BROWNOUT);
    }

    // ── Stats ──
    static bool isEnabled() { return enabled_; }
    static uint32_t getTimeout() { return timeoutMs_; }
    static uint32_t getLastFeed() { return lastFeedMs_; }
    static uint32_t getFeedCount() { return feedCount_; }

    // ── JSON para status ──
    static String buildJSON() {
        String j = "{\"enabled\":";
        j += enabled_ ? "true" : "false";
        j += ",\"timeout_ms\":"; j += timeoutMs_;
        j += ",\"last_feed\":"; j += lastFeedMs_;
        j += ",\"feeds\":"; j += feedCount_;
        j += ",\"reset_reason\":\""; j += getResetReason();
        j += "\",\"abnormal\":"; j += wasAbnormalReset() ? "true" : "false";
        j += "}";
        return j;
    }

private:
    static inline bool     enabled_    = false;
    static inline uint32_t timeoutMs_  = 8000;
    static inline uint32_t lastFeedMs_ = 0;
    static inline uint32_t feedCount_  = 0;
};

#endif
