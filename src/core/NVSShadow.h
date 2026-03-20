/*
 * NVSShadow.h — Dual-Copy NVS Protection System
 * ThuleTech HackTools v5.3 — Protección Anti-Corrupción
 *
 * PROBLEMA: NVS puede corromperse por corte de energía, brownout,
 *   o crash durante escritura. Un blob parcialmente escrito = datos perdidos.
 *
 * SOLUCIÓN: "Shadowing" — cada dato crítico se guarda en DOS copias:
 *   - Slot A: "key_a" con CRC32
 *   - Slot B: "key_b" con CRC32
 *   Al leer, verifica CRC de ambas. Si una falla, usa la otra.
 *   Si ambas fallan, retorna default (dato corrupto irrecuperable).
 *
 * USO:
 *   NVSShadow::saveBlob("zenkai", &data, sizeof(data));
 *   bool ok = NVSShadow::loadBlob("zenkai", &data, sizeof(data));
 *   NVSShadow::saveU32("hcount", count);
 *   uint32_t c = NVSShadow::loadU32("hcount", 0);
 */
#ifndef NVS_SHADOW_H
#define NVS_SHADOW_H

#include <Arduino.h>
#include "core/NVSManager.h"
#include <esp_rom_crc.h>  // CRC32 hardware-accelerated en ESP32-S3

class NVSShadow {
public:

    // ═══════════════════════════════════════════════════════════════════
    //  BLOB — Datos binarios con shadowing + CRC32
    // ═══════════════════════════════════════════════════════════════════

    // Guardar blob en ambos slots (A + B) con CRC
    static bool saveBlob(const char* baseKey, const void* data, size_t len) {
        if (!data || len == 0 || len > MAX_BLOB_SIZE) return false;

        // Calcular CRC32 del payload
        uint32_t crc = calcCRC32(data, len);

        // Construir paquete: [CRC32 (4 bytes)][payload (len bytes)]
        uint8_t packet[MAX_BLOB_SIZE + 4];
        memcpy(packet, &crc, 4);
        memcpy(packet + 4, data, len);
        size_t pktLen = len + 4;

        // Generar keys para slots A y B
        char keyA[16], keyB[16];
        snprintf(keyA, sizeof(keyA), "%.11s_a", baseKey);
        snprintf(keyB, sizeof(keyB), "%.11s_b", baseKey);

        // Escribir en ambos slots
        bool okA = NVSManager::setBlob(keyA, packet, pktLen);
        if (okA) NVSManager::commitConfig();
        bool okB = NVSManager::setBlob(keyB, packet, pktLen);
        if (okB) NVSManager::commitConfig();

        if (!okA && !okB) {
            Serial.printf("[NVS-SHADOW] FALLO: Ni A ni B pudieron escribir '%s'\n", baseKey);
            return false;
        }
        if (!okA || !okB) {
            Serial.printf("[NVS-SHADOW] WARN: Solo slot %c escrito para '%s'\n",
                          okA ? 'A' : 'B', baseKey);
        }

        writes_++;
        return true;
    }

    // Leer blob verificando CRC — fallback al otro slot si uno está corrupto
    static bool loadBlob(const char* baseKey, void* outData, size_t expectedLen) {
        if (!outData || expectedLen == 0 || expectedLen > MAX_BLOB_SIZE) return false;

        char keyA[16], keyB[16];
        snprintf(keyA, sizeof(keyA), "%.11s_a", baseKey);
        snprintf(keyB, sizeof(keyB), "%.11s_b", baseKey);

        uint8_t packet[MAX_BLOB_SIZE + 4];
        size_t pktLen = expectedLen + 4;

        // Intentar Slot A
        size_t readA = NVSManager::getBlob(keyA, packet, pktLen);
        if (readA == pktLen && verifyCRC(packet, expectedLen)) {
            memcpy(outData, packet + 4, expectedLen);
            reads_++;
            return true;
        }

        // Slot A falló — intentar Slot B
        size_t readB = NVSManager::getBlob(keyB, packet, pktLen);
        if (readB == pktLen && verifyCRC(packet, expectedLen)) {
            memcpy(outData, packet + 4, expectedLen);
            recoveries_++;
            Serial.printf("[NVS-SHADOW] Recovery: '%s' restaurado desde Slot B\n", baseKey);

            // Re-escribir Slot A desde B (reparar)
            NVSManager::setBlob(keyA, packet, pktLen);
            NVSManager::commitConfig();

            reads_++;
            return true;
        }

        // Ambos slots corruptos
        corruptions_++;
        Serial.printf("[NVS-SHADOW] CORRUPTO: '%s' — ambos slots fallaron CRC\n", baseKey);
        return false;
    }

    // ═══════════════════════════════════════════════════════════════════
    //  U32 — Entero de 32 bits con shadowing
    // ═══════════════════════════════════════════════════════════════════

    static bool saveU32(const char* baseKey, uint32_t value) {
        return saveBlob(baseKey, &value, sizeof(uint32_t));
    }

    static uint32_t loadU32(const char* baseKey, uint32_t defaultVal = 0) {
        uint32_t val = defaultVal;
        if (!loadBlob(baseKey, &val, sizeof(uint32_t))) {
            return defaultVal;
        }
        return val;
    }

    // ═══════════════════════════════════════════════════════════════════
    //  STRING — String corto con shadowing (max 64 chars)
    // ═══════════════════════════════════════════════════════════════════

    static bool saveString(const char* baseKey, const char* str) {
        size_t len = strlen(str) + 1;  // include null terminator
        if (len > 64) len = 64;
        return saveBlob(baseKey, str, len);
    }

    static String loadString(const char* baseKey, const char* defaultVal = "") {
        char buf[64] = {0};
        if (loadBlob(baseKey, buf, sizeof(buf))) {
            buf[63] = '\0';  // seguridad
            return String(buf);
        }
        return String(defaultVal);
    }

    // ═══════════════════════════════════════════════════════════════════
    //  ESTADÍSTICAS
    // ═══════════════════════════════════════════════════════════════════

    static uint32_t getWrites()      { return writes_; }
    static uint32_t getReads()       { return reads_; }
    static uint32_t getRecoveries()  { return recoveries_; }
    static uint32_t getCorruptions() { return corruptions_; }

    static String buildJSON() {
        char buf[160];
        snprintf(buf, sizeof(buf),
            "{\"type\":\"nvs_shadow\",\"writes\":%u,\"reads\":%u,"
            "\"recoveries\":%u,\"corruptions\":%u}",
            writes_, reads_, recoveries_, corruptions_);
        return String(buf);
    }

private:
    static constexpr size_t MAX_BLOB_SIZE = 256;  // max payload (sin CRC)

    // CRC32 hardware-accelerated (ESP32 ROM)
    static uint32_t calcCRC32(const void* data, size_t len) {
        return esp_rom_crc32_le(0, (const uint8_t*)data, len);
    }

    // Verificar CRC de un paquete [CRC32][payload]
    static bool verifyCRC(const uint8_t* packet, size_t payloadLen) {
        uint32_t storedCRC;
        memcpy(&storedCRC, packet, 4);
        uint32_t calcCRC = calcCRC32(packet + 4, payloadLen);
        return (storedCRC == calcCRC);
    }

    static inline uint32_t writes_      = 0;
    static inline uint32_t reads_       = 0;
    static inline uint32_t recoveries_  = 0;
    static inline uint32_t corruptions_ = 0;
};

#endif
