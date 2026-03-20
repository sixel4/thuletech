/*
 * PinManager.h — Dynamic GPIO Mapping via NVS
 * ThuleTech HackTools v4.0 — Ideología Saiyajin
 *
 * Los pines se configuran por software según el protocolo.
 * Un mismo hardware sirve para funciones distintas. La configuración
 * persiste en NVS: si cambias pines via web UI, se guardan y
 * sobreviven un reinicio.
 *
 * PRINCIPIOS:
 *   - Hardware Abstraction Layer (HAL): el código no usa GPIO números
 *     directos, sino "roles" (CAN_CS, CAN_INT, SWCAN_TX, etc.)
 *   - Dynamic remapping: el usuario puede cambiar pines desde la UI
 *   - Validación de pines seguros (no tocar USB, flash, PSRAM)
 *   - Persistencia en NVS con fallback a defaults
 *
 * USO:
 *   PinManager::begin();
 *   uint8_t cs = PinManager::getPin(PIN_CAN_CS);  // lee de NVS o default
 *   PinManager::setPin(PIN_CAN_CS, 15);            // remap + save
 */
#ifndef PIN_MANAGER_H
#define PIN_MANAGER_H

#include <Arduino.h>
#include "core/NVSManager.h"

// ── Roles de pines (no GPIO numbers, sino funciones lógicas) ──
enum PinRole : uint8_t {
    PIN_CAN_MOSI    = 0,
    PIN_CAN_MISO    = 1,
    PIN_CAN_SCK     = 2,
    PIN_CAN_CS      = 3,
    PIN_CAN_INT     = 4,
    PIN_SWCAN_STB   = 5,
    PIN_SWCAN_EN    = 6,
    PIN_SWCAN_TX    = 7,
    PIN_SWCAN_RX    = 8,
    PIN_SWCAN_ERR   = 9,
    PIN_SWCAN_WAKE  = 10,
    PIN_RFID_RX     = 11,
    PIN_RFID_TX     = 12,
    // Extensibles: Pantalla OLED, SD, K-Line, etc.
    PIN_OLED_SDA    = 13,
    PIN_OLED_SCL    = 14,
    PIN_SD_CS       = 15,
    PIN_KLINE_TX    = 16,
    PIN_KLINE_RX    = 17,
    PIN_ROLE_COUNT  = 18
};

// ── Nombres legibles para cada rol ──
static const char* PIN_ROLE_NAMES[] = {
    "CAN MOSI", "CAN MISO", "CAN SCK", "CAN CS", "CAN INT",
    "SWCAN STB", "SWCAN EN", "SWCAN TX", "SWCAN RX", "SWCAN ERR", "SWCAN WAKE",
    "RFID RX", "RFID TX",
    "OLED SDA", "OLED SCL", "SD CS", "K-Line TX", "K-Line RX"
};

// ── NVS keys para cada rol ──
static const char* PIN_NVS_KEYS[] = {
    "p_mosi", "p_miso", "p_sck", "p_cs", "p_int",
    "p_stb", "p_en", "p_stx", "p_srx", "p_serr", "p_swk",
    "p_rrx", "p_rtx",
    "p_sda", "p_scl", "p_sdcs", "p_ktx", "p_krx"
};

class PinManager {
public:
    // ── Defaults para ESP32-S3 DevKit C1 (hardware actual ThuleTech) ──
    static constexpr uint8_t DEFAULTS[PIN_ROLE_COUNT] = {
        11,   // CAN MOSI
        13,   // CAN MISO
        12,   // CAN SCK
        10,   // CAN CS
        2,    // CAN INT
        7,    // SWCAN STB
        42,   // SWCAN EN
        17,   // SWCAN TX
        15,   // SWCAN RX  ← era 16 (SPIHD flash hold en N16R8)
        5,    // SWCAN ERR
        4,    // SWCAN WAKE
        6,    // RFID RX   ← era 5 (conflicto con SWCAN ERR)
        255,  // RFID TX   (sin asignar — RDM6300 solo usa RX)
        // Extensiones: no conectados por default
        0xFF, // OLED SDA (sin asignar)
        0xFF, // OLED SCL
        0xFF, // SD CS
        0xFF, // K-Line TX
        0xFF  // K-Line RX
    };

    // ── Pines que NUNCA se deben reasignar (USB, Flash, PSRAM) ──
    static bool isUnsafe(uint8_t gpio) {
        // ESP32-S3 N16R8 pines críticos:
        // 0  = BOOT/strapping
        // 16 = SPIHD (Flash Hold) — internamente usado en módulo N16R8
        // 19-20 = USB-OTG D-/D+
        // 26-32 = SPI Flash interno (no accesibles en módulo)
        // 33-37 = OPI PSRAM (8MB Octal SPI)
        static const uint8_t unsafe[] = {0, 16, 19, 20, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37};
        for (auto u : unsafe) { if (gpio == u) return true; }
        return (gpio > 48);  // ESP32-S3 max GPIO = 48
    }

    // ── Inicializar: leer pines de NVS o usar defaults ──
    static void begin() {
        for (uint8_t i = 0; i < PIN_ROLE_COUNT; i++) {
            uint8_t stored = NVSManager::getU8(PIN_NVS_KEYS[i], 0xFF);
            if (stored != 0xFF && !isUnsafe(stored)) {
                pins_[i] = stored;
            } else {
                pins_[i] = DEFAULTS[i];
            }
        }
        initialized_ = true;
        Serial.println("[PIN] GPIO Manager — Pines cargados de NVS/defaults");
    }

    // ── Obtener GPIO number para un rol ──
    static uint8_t getPin(PinRole role) {
        if (role >= PIN_ROLE_COUNT) return 0xFF;
        return pins_[role];
    }

    // ── Reasignar un pin ──
    // Retorna false si es un pin inseguro
    static bool setPin(PinRole role, uint8_t gpio) {
        if (role >= PIN_ROLE_COUNT) return false;
        if (isUnsafe(gpio)) {
            Serial.printf("[PIN] ⚠️ GPIO %d es inseguro — rechazado\n", gpio);
            return false;
        }
        // Verificar conflicto con otros roles
        for (uint8_t i = 0; i < PIN_ROLE_COUNT; i++) {
            if (i != role && pins_[i] == gpio && pins_[i] != 0xFF) {
                Serial.printf("[PIN] ⚠️ GPIO %d ya asignado a '%s'\n", gpio, PIN_ROLE_NAMES[i]);
                return false;
            }
        }
        pins_[role] = gpio;
        NVSManager::setU8(PIN_NVS_KEYS[role], gpio);
        NVSManager::commitConfig();
        Serial.printf("[PIN] %s → GPIO %d (guardado)\n", PIN_ROLE_NAMES[role], gpio);
        return true;
    }

    // ── Resetear un rol a su default ──
    static void resetPin(PinRole role) {
        if (role >= PIN_ROLE_COUNT) return;
        pins_[role] = DEFAULTS[role];
        NVSManager::setU8(PIN_NVS_KEYS[role], 0xFF);  // borrar override
        NVSManager::commitConfig();
    }

    // ── Resetear TODOS a defaults ──
    static void resetAll() {
        for (uint8_t i = 0; i < PIN_ROLE_COUNT; i++) {
            pins_[i] = DEFAULTS[i];
            NVSManager::setU8(PIN_NVS_KEYS[i], 0xFF);
        }
        NVSManager::commitConfig();
        Serial.println("[PIN] Todos los pines reseteados a defaults");
    }

    // ── ¿Está asignado un rol? (no 0xFF) ──
    static bool isAssigned(PinRole role) {
        return (role < PIN_ROLE_COUNT && pins_[role] != 0xFF);
    }

    // ── JSON para /api/pinout/dynamic ──
    static String buildJSON() {
        String j = "{\"pins\":[";
        for (uint8_t i = 0; i < PIN_ROLE_COUNT; i++) {
            if (i > 0) j += ",";
            j += "{\"role\":\""; j += PIN_ROLE_NAMES[i];
            j += "\",\"gpio\":"; j += (pins_[i] != 0xFF) ? String(pins_[i]) : "null";
            j += ",\"default\":"; j += (DEFAULTS[i] != 0xFF) ? String(DEFAULTS[i]) : "null";
            j += ",\"custom\":"; j += (pins_[i] != DEFAULTS[i]) ? "true" : "false";
            j += "}";
        }
        j += "]}";
        return j;
    }

private:
    static inline uint8_t pins_[PIN_ROLE_COUNT] = {};
    static inline bool initialized_ = false;
};

// Static constexpr definition
constexpr uint8_t PinManager::DEFAULTS[];

#endif
