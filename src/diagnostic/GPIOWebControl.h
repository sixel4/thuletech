/*
 * GPIOWebControl.h — Control de GPIO desde WebSocket
 * ThuleTech HackTools v5.3 — Hardware Testing sin Reflash
 *
 * Permite encender/apagar/leer/toggle pines GPIO desde la web UI,
 * sin necesidad de reflashear el firmware.
 *
 * SEGURIDAD:
 *   - Valida contra pines inseguros (USB, Flash, PSRAM)
 *   - Detecta conflictos con pines ya en uso por drivers
 *   - Log de cada operación por Serial
 *
 * COMANDOS WS (JSON):
 *   {"cmd":"gpio.set",   "pin":4, "value":1}      → OUTPUT HIGH
 *   {"cmd":"gpio.set",   "pin":4, "value":0}      → OUTPUT LOW
 *   {"cmd":"gpio.read",  "pin":4}                  → Lee nivel actual
 *   {"cmd":"gpio.toggle","pin":4}                  → Toggle
 *   {"cmd":"gpio.mode",  "pin":4, "mode":"input"}  → Cambiar modo
 *   {"cmd":"gpio.scan"}                            → Leer TODOS los pines
 *   {"cmd":"gpio.pulse", "pin":4, "ms":100}        → Pulso HIGH de N ms
 */
#ifndef GPIO_WEB_CONTROL_H
#define GPIO_WEB_CONTROL_H

#include <Arduino.h>
#include "core/PinManager.h"

class GPIOWebControl {
public:

    // ── Set pin como OUTPUT y escribir valor ──
    static bool setPin(uint8_t gpio, bool value) {
        if (PinManager::isUnsafe(gpio)) {
            Serial.printf("[GPIO-WEB] PIN %d es INSEGURO — rechazado\n", gpio);
            return false;
        }
        pinMode(gpio, OUTPUT);
        digitalWrite(gpio, value ? HIGH : LOW);
        Serial.printf("[GPIO-WEB] GPIO%d → %s\n", gpio, value ? "HIGH" : "LOW");
        return true;
    }

    // ── Leer estado actual de un pin ──
    static int readPin(uint8_t gpio) {
        if (PinManager::isUnsafe(gpio)) return -1;
        return digitalRead(gpio);
    }

    // ── Toggle pin ──
    static bool togglePin(uint8_t gpio) {
        if (PinManager::isUnsafe(gpio)) return false;
        pinMode(gpio, OUTPUT);
        bool current = digitalRead(gpio);
        digitalWrite(gpio, !current);
        Serial.printf("[GPIO-WEB] GPIO%d TOGGLE → %s\n", gpio, !current ? "HIGH" : "LOW");
        return true;
    }

    // ── Cambiar modo (INPUT/OUTPUT/INPUT_PULLUP/INPUT_PULLDOWN) ──
    static bool setMode(uint8_t gpio, const char* mode) {
        if (PinManager::isUnsafe(gpio)) return false;
        if (strcmp(mode, "output") == 0)       pinMode(gpio, OUTPUT);
        else if (strcmp(mode, "input") == 0)    pinMode(gpio, INPUT);
        else if (strcmp(mode, "pullup") == 0)   pinMode(gpio, INPUT_PULLUP);
        else if (strcmp(mode, "pulldown") == 0) pinMode(gpio, INPUT_PULLDOWN);
        else return false;
        Serial.printf("[GPIO-WEB] GPIO%d mode → %s\n", gpio, mode);
        return true;
    }

    // ── Pulso: HIGH por N ms, luego LOW ──
    static bool pulse(uint8_t gpio, uint32_t ms) {
        if (PinManager::isUnsafe(gpio)) return false;
        if (ms > 10000) ms = 10000;  // max 10 seconds
        pinMode(gpio, OUTPUT);
        digitalWrite(gpio, HIGH);
        delay(ms);
        digitalWrite(gpio, LOW);
        Serial.printf("[GPIO-WEB] GPIO%d PULSE %ums\n", gpio, ms);
        return true;
    }

    // ── Scan: leer todos los GPIOs seguros (0-48) ──
    static String scanAll() {
        String j = "{\"type\":\"gpio_scan\",\"pins\":[";
        bool first = true;
        for (uint8_t i = 0; i <= 48; i++) {
            if (PinManager::isUnsafe(i)) continue;
            if (!first) j += ",";
            first = false;
            int val = digitalRead(i);
            j += "{\"gpio\":"; j += i;
            j += ",\"value\":"; j += val;
            j += "}";
        }
        j += "]}";
        return j;
    }

    // ── JSON de estado de un pin específico ──
    static String pinJSON(uint8_t gpio) {
        char buf[80];
        if (PinManager::isUnsafe(gpio)) {
            snprintf(buf, sizeof(buf),
                "{\"type\":\"gpio\",\"pin\":%d,\"unsafe\":true}", gpio);
        } else {
            int val = digitalRead(gpio);
            snprintf(buf, sizeof(buf),
                "{\"type\":\"gpio\",\"pin\":%d,\"value\":%d,\"unsafe\":false}",
                gpio, val);
        }
        return String(buf);
    }
};

#endif
