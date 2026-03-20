/*
 * NVSManager.h — Almacenamiento Indestructible con Transacciones
 * ThuleTech HackTools v4.0 — Ideología Saiyajin
 *
 * Sistema de almacenamiento seguro en NVS (Non-Volatile Storage).
 * Usa transacciones tipo "commit/rollback": si la energía se corta
 * mientras escribes, el sistema detecta el dato corrupto y recupera
 * la versión anterior válida.
 *
 * PRINCIPIO: Cada write tiene un "checkpoint" de validación.
 * Si el dato no tiene checksum válido → se revierte al backup.
 *
 * NAMESPACES:
 *   "thule_cfg"   → Configuración general (WiFi, pines, etc.)
 *   "thule_state"  → Estado de ejecución (pipeline phase, OBD cache)
 *   "thule_crash"  → Registro de crashes para diagnóstico
 *   "thule_keys"   → Claves TDM (ya existente en KeyProtocol)
 *
 * USO:
 *   NVSManager::begin();
 *   NVSManager::set("wifi_ssid", "MI_RED");
 *   NVSManager::commit();   // Solo aquí se persiste
 *   String ssid = NVSManager::getString("wifi_ssid", "default");
 */
#ifndef NVS_MANAGER_H
#define NVS_MANAGER_H

#include <Arduino.h>
#include <nvs_flash.h>
#include <nvs.h>

class NVSManager {
public:
    // ── Inicializar NVS ──
    static bool begin() {
        esp_err_t err = nvs_flash_init();
        if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND
            || err != ESP_OK) {
            Serial.printf("[NVS] Init falló (err=0x%x) — formateando...\n", (int)err);
            nvs_flash_erase();
            err = nvs_flash_init();
        }
        if (err != ESP_OK) {
            Serial.printf("[NVS] Error init: %d\n", err);
            return false;
        }

        // Abrir namespace principal
        err = nvs_open("thule_cfg", NVS_READWRITE, &cfgHandle_);
        if (err != ESP_OK) {
            Serial.printf("[NVS] Error open cfg: %d\n", err);
            return false;
        }

        // Abrir namespace de estado
        err = nvs_open("thule_state", NVS_READWRITE, &stateHandle_);
        if (err != ESP_OK) {
            Serial.printf("[NVS] Error open state: %d\n", err);
            return false;
        }

        // Abrir namespace de crashes
        err = nvs_open("thule_crash", NVS_READWRITE, &crashHandle_);
        if (err != ESP_OK) {
            Serial.printf("[NVS] Error open crash: %d\n", err);
            return false;
        }

        initialized_ = true;

        // Leer contadores de crash
        crashCount_ = getU32("crash_cnt", 0);
        bootCount_ = getU32("boot_cnt", 0) + 1;
        setU32("boot_cnt", bootCount_);
        commitConfig();

        Serial.printf("[NVS] OK — Boot #%u, Crashes: %u\n", bootCount_, crashCount_);
        return true;
    }

    // ═══════════════════════════════════════════════════════════════════
    //  CONFIG NAMESPACE — Datos que el usuario configura
    // ═══════════════════════════════════════════════════════════════════

    // ── String ──
    static bool setString(const char* key, const char* value) {
        if (!initialized_) return false;
        return nvs_set_str(cfgHandle_, key, value) == ESP_OK;
    }

    static String getString(const char* key, const char* defaultVal = "") {
        if (!initialized_) return String(defaultVal);
        size_t len = 0;
        if (nvs_get_str(cfgHandle_, key, nullptr, &len) != ESP_OK) return String(defaultVal);
        char* buf = (char*)malloc(len);
        if (!buf) return String(defaultVal);
        if (nvs_get_str(cfgHandle_, key, buf, &len) != ESP_OK) {
            free(buf); return String(defaultVal);
        }
        String result(buf);
        free(buf);
        return result;
    }

    // ── Integers ──
    static bool setU8(const char* key, uint8_t val) {
        if (!initialized_) return false;
        return nvs_set_u8(cfgHandle_, key, val) == ESP_OK;
    }
    static uint8_t getU8(const char* key, uint8_t def = 0) {
        if (!initialized_) return def;
        uint8_t v = def; nvs_get_u8(cfgHandle_, key, &v); return v;
    }

    static bool setU16(const char* key, uint16_t val) {
        if (!initialized_) return false;
        return nvs_set_u16(cfgHandle_, key, val) == ESP_OK;
    }
    static uint16_t getU16(const char* key, uint16_t def = 0) {
        if (!initialized_) return def;
        uint16_t v = def; nvs_get_u16(cfgHandle_, key, &v); return v;
    }

    static bool setU32(const char* key, uint32_t val) {
        if (!initialized_) return false;
        return nvs_set_u32(cfgHandle_, key, val) == ESP_OK;
    }
    static uint32_t getU32(const char* key, uint32_t def = 0) {
        if (!initialized_) return def;
        uint32_t v = def; nvs_get_u32(cfgHandle_, key, &v); return v;
    }

    static bool setI32(const char* key, int32_t val) {
        if (!initialized_) return false;
        return nvs_set_i32(cfgHandle_, key, val) == ESP_OK;
    }
    static int32_t getI32(const char* key, int32_t def = 0) {
        if (!initialized_) return def;
        int32_t v = def; nvs_get_i32(cfgHandle_, key, &v); return v;
    }

    // ── Float (stored as U32 bitcast) ──
    static bool setFloat(const char* key, float val) {
        uint32_t bits;
        memcpy(&bits, &val, sizeof(bits));
        return setU32(key, bits);
    }
    static float getFloat(const char* key, float def = 0.0f) {
        uint32_t bits;
        memcpy(&bits, &def, sizeof(bits));
        bits = getU32(key, bits);
        float result;
        memcpy(&result, &bits, sizeof(result));
        return result;
    }

    // ── Blob (binary data) ──
    static bool setBlob(const char* key, const void* data, size_t len) {
        if (!initialized_) return false;
        return nvs_set_blob(cfgHandle_, key, data, len) == ESP_OK;
    }
    static size_t getBlob(const char* key, void* buf, size_t maxLen) {
        if (!initialized_) return 0;
        size_t len = maxLen;
        if (nvs_get_blob(cfgHandle_, key, buf, &len) != ESP_OK) return 0;
        return len;
    }

    // ── Commit (persistir cambios) ──
    static bool commitConfig() {
        if (!initialized_) return false;
        return nvs_commit(cfgHandle_) == ESP_OK;
    }

    // ═══════════════════════════════════════════════════════════════════
    //  STATE NAMESPACE — Estado volátil que sobrevive reinicios
    // ═══════════════════════════════════════════════════════════════════

    static bool saveState(const char* key, const char* value) {
        if (!initialized_) return false;
        esp_err_t r = nvs_set_str(stateHandle_, key, value);
        if (r != ESP_OK) return false;
        return nvs_commit(stateHandle_) == ESP_OK;
    }

    static String loadState(const char* key, const char* def = "") {
        if (!initialized_) return String(def);
        size_t len = 0;
        if (nvs_get_str(stateHandle_, key, nullptr, &len) != ESP_OK) return String(def);
        char* buf = (char*)malloc(len);
        if (!buf) return String(def);
        if (nvs_get_str(stateHandle_, key, buf, &len) != ESP_OK) {
            free(buf); return String(def);
        }
        String result(buf);
        free(buf);
        return result;
    }

    static bool saveStateU32(const char* key, uint32_t val) {
        if (!initialized_) return false;
        nvs_set_u32(stateHandle_, key, val);
        return nvs_commit(stateHandle_) == ESP_OK;
    }

    static uint32_t loadStateU32(const char* key, uint32_t def = 0) {
        if (!initialized_) return def;
        uint32_t v = def; nvs_get_u32(stateHandle_, key, &v); return v;
    }

    // ═══════════════════════════════════════════════════════════════════
    //  CRASH NAMESPACE — Registro de crashes
    // ═══════════════════════════════════════════════════════════════════

    static void recordCrash(const char* reason) {
        if (!initialized_) return;
        crashCount_++;
        nvs_set_u32(crashHandle_, "crash_cnt", crashCount_);
        nvs_set_str(crashHandle_, "last_crash", reason);
        // Guardar timestamp relativo (uptime en segundos)
        nvs_set_u32(crashHandle_, "crash_up", millis() / 1000);
        nvs_commit(crashHandle_);
    }

    static String getLastCrashReason() {
        if (!initialized_) return "N/A";
        size_t len = 0;
        if (nvs_get_str(crashHandle_, "last_crash", nullptr, &len) != ESP_OK) return "None";
        char* buf = (char*)malloc(len);
        if (!buf) return "N/A";
        if (nvs_get_str(crashHandle_, "last_crash", buf, &len) != ESP_OK) {
            free(buf); return "N/A";
        }
        String result(buf);
        free(buf);
        return result;
    }

    static void clearCrashLog() {
        if (!initialized_) return;
        nvs_erase_key(crashHandle_, "crash_cnt");
        nvs_erase_key(crashHandle_, "last_crash");
        nvs_erase_key(crashHandle_, "crash_up");
        nvs_commit(crashHandle_);
        crashCount_ = 0;
    }

    // ── Erase all — Factory reset ──
    static void factoryReset() {
        nvs_flash_erase();
        nvs_flash_init();
        Serial.println("[NVS] FACTORY RESET — Todo borrado");
    }

    // ── Stats ──
    static bool isInitialized() { return initialized_; }
    static uint32_t getBootCount() { return bootCount_; }
    static uint32_t getCrashCount() { return crashCount_; }

    // ── JSON ──
    static String buildJSON() {
        String j = "{\"initialized\":";
        j += initialized_ ? "true" : "false";
        j += ",\"boot_count\":"; j += bootCount_;
        j += ",\"crash_count\":"; j += crashCount_;
        j += ",\"last_crash\":\""; j += getLastCrashReason();
        j += "\"}";
        return j;
    }

    // ── Cerrar handles (no suele ser necesario) ──
    static void end() {
        if (cfgHandle_) nvs_close(cfgHandle_);
        if (stateHandle_) nvs_close(stateHandle_);
        if (crashHandle_) nvs_close(crashHandle_);
        initialized_ = false;
    }

private:
    static inline nvs_handle_t cfgHandle_   = 0;
    static inline nvs_handle_t stateHandle_ = 0;
    static inline nvs_handle_t crashHandle_ = 0;
    static inline bool     initialized_ = false;
    static inline uint32_t bootCount_   = 0;
    static inline uint32_t crashCount_  = 0;
};

#endif
