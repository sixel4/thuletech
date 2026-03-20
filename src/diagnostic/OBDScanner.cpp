/*
 * OBDScanner.cpp — Real OBD-II Scanner Implementation
 * ThuleTech HackTools v4.0
 *
 * 0 hardcoded values. Every reading comes from the vehicle.
 */
#include "OBDScanner.h"

OBDScanner::OBDScanner(CANDriver *can, IsoTP *isotp)
    : can_(can), isotp_(isotp) {}

// ═══════════════════════════════════════════════════════════
//  DTC decoder helper  (P/C/B/U + 4 hex digits)
// ═══════════════════════════════════════════════════════════
static void decodeDTC(uint16_t raw, char* out) {
    static const char prefix[] = "PCBU";
    uint8_t type = (raw >> 14) & 0x03;
    out[0] = prefix[type];
    out[1] = '0' + ((raw >> 12) & 0x03);

    uint8_t byte2 = (raw >> 8) & 0x0F;
    out[2] = (byte2 < 10) ? ('0' + byte2) : ('A' + byte2 - 10);

    uint8_t byte3 = (raw >> 4) & 0x0F;
    out[3] = (byte3 < 10) ? ('0' + byte3) : ('A' + byte3 - 10);

    uint8_t byte4 = raw & 0x0F;
    out[4] = (byte4 < 10) ? ('0' + byte4) : ('A' + byte4 - 10);

    out[5] = '\0';
}

// ═══════════════════════════════════════════════════════════
//  Generic single-frame PID helper (Mode 01)
//
//  FIX v5.1: En buses CAN con tráfico pesado (68+ IDs activos,
//  ~2000 frames/sec), el MCP2515 tiene solo 2 RX buffers.
//  Sin flush previo y con delay(5), la respuesta OBD (0x7E8)
//  se pierde entre miles de frames pasivos.
//
//  Solución: flush + polling rápido + reintentos.
// ═══════════════════════════════════════════════════════════
bool OBDScanner::readPID(uint8_t pid, uint8_t* resp, uint8_t &respLen) {
    for (uint8_t attempt = 0; attempt < 3; attempt++) {
        // ── 1. Drain stale frames from MCP2515 RX buffers ──
        // Con BusQueue pausado, nadie lee el MCP2515 y sus 2 buffers
        // se llenan de tráfico pasivo en ~1ms. Drenar antes de enviar.
        {
            uint32_t fid; uint8_t fb[8]; uint8_t fl;
            uint32_t flushStart = millis();
            while (millis() - flushStart < 30) {
                if (!can_->readMessage(fid, fb, fl)) {
                    delayMicroseconds(200);
                    // Intentar una vez más por si llegó otro frame
                    if (!can_->readMessage(fid, fb, fl)) break;
                }
            }
        }

        // ── 2. Send OBD-II request ──
        uint8_t req[8] = {0x02, 0x01, pid, 0x00, 0x00, 0x00, 0x00, 0x00};
        if (!can_->sendMessage(0x7DF, req, 8)) {
            delay(50);
            continue;
        }

        // ── 3. Poll for response — FAST, no delay(5) ──
        // Con ~2000 frames/sec en el bus, cada delay(5) pierde ~10 frames.
        // Usar delay(1) mínimo y leer/descartar frames no-OBD rápidamente.
        uint32_t start = millis();
        while (millis() - start < 500) {
            uint32_t id; uint8_t len;
            if (can_->readMessage(id, resp, len)) {
                // Accept responses from any ECU (0x7E8-0x7EF)
                if (id >= 0x7E8 && id <= 0x7EF && len >= 4 &&
                    resp[1] == 0x41 && resp[2] == pid) {
                    respLen = len;
                    return true;
                }
                // Non-OBD frame — discard and immediately read next
                continue;
            }
            // Buffer empty — brief yield, then retry
            delay(1);
        }

        // Brief pause between retries
        delay(50);
    }
    return false;
}

// ═══════════════════════════════════════════════════════════
//  Sensor Reads — All real CAN data
// ═══════════════════════════════════════════════════════════

bool OBDScanner::readRPM(float &value) {
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x0C, data, len) || len < 6) return false;
    value = ((uint16_t)data[3] * 256 + data[4]) / 4.0f;
    return true;
}

bool OBDScanner::readSpeed(float &value) {
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x0D, data, len) || len < 5) return false;
    value = (float)data[3];
    return true;
}

bool OBDScanner::readMAF(float &value) {
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x10, data, len) || len < 6) return false;
    value = ((uint16_t)data[3] * 256 + data[4]) / 100.0f;
    return true;
}

bool OBDScanner::readBatteryVoltage(float &value) {
    // PID 0x42: Control module voltage (real, not hardcoded)
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x42, data, len) || len < 6) return false;
    value = ((uint16_t)data[3] * 256 + data[4]) / 1000.0f;
    return true;
}

bool OBDScanner::readFuelLevel(float &value) {
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x2F, data, len) || len < 5) return false;
    value = data[3] * 100.0f / 255.0f;
    return true;
}

bool OBDScanner::readIntakeTemp(float &value) {
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x0F, data, len) || len < 5) return false;
    value = (float)data[3] - 40.0f;
    return true;
}

bool OBDScanner::readOilTemp(float &value) {
    // PID 0x5C: Engine oil temperature (real, not hardcoded)
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x5C, data, len) || len < 5) return false;
    value = (float)data[3] - 40.0f;
    return true;
}

bool OBDScanner::readCoolantTemp(float &value) {
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x05, data, len) || len < 5) return false;
    value = (float)data[3] - 40.0f;
    return true;
}

bool OBDScanner::readThrottlePos(float &value) {
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x11, data, len) || len < 5) return false;
    value = data[3] * 100.0f / 255.0f;
    return true;
}

bool OBDScanner::readEngineLoad(float &value) {
    uint8_t data[8]; uint8_t len;
    if (!readPID(0x04, data, len) || len < 5) return false;
    value = data[3] * 100.0f / 255.0f;
    return true;
}

// ═══════════════════════════════════════════════════════════
//  Multi-frame operations via IsoTP
// ═══════════════════════════════════════════════════════════

bool OBDScanner::readVIN(char* vin) {
    if (!isotp_) return false;

    // Mode 09, PID 02 = VIN (up to 20 bytes response via IsoTP)
    uint8_t req[3] = {0x09, 0x02, 0x00};
    uint8_t resp[64]; uint16_t rLen = sizeof(resp);

    if (!isotp_->sendAndReceive(0x7DF, req, 2, 0x7E8, resp, &rLen, 2000))
        return false;

    // ── Hex dump for diagnosis ──
    Serial.printf("[OBD-VIN] Raw resp (%u bytes): ", rLen);
    for (uint16_t i = 0; i < rLen && i < 32; i++) Serial.printf("%02X ", resp[i]);
    Serial.println();

    // Response: 0x49 0x02 <count> <17 VIN bytes>
    if (rLen >= 5 && resp[0] == 0x49 && resp[1] == 0x02) {
        // Buscar offset dinámico: encontrar primer byte ASCII imprimible (0x30-0x5A)
        // Normalmente offset=3 (skip 0x49 0x02 <NODI>), pero algunos ECUs
        // pueden tener padding extra
        uint8_t offset = 3; // default: skip SID+PID+NODI
        // Verificar si resp[3] es ASCII VIN válido (0-9, A-Z)
        if (rLen > 3 && !((resp[3] >= '0' && resp[3] <= '9') || (resp[3] >= 'A' && resp[3] <= 'Z'))) {
            // resp[3] no es ASCII — buscar primer byte VIN-válido
            for (uint8_t i = 3; i < rLen && i < 8; i++) {
                if ((resp[i] >= '0' && resp[i] <= '9') || (resp[i] >= 'A' && resp[i] <= 'Z')) {
                    offset = i;
                    Serial.printf("[OBD-VIN] Offset ajustado: %u (byte 0x%02X)\n", offset, resp[offset]);
                    break;
                }
            }
        }
        uint8_t vinLen = rLen - offset;
        if (vinLen > 17) vinLen = 17;
        memcpy(vin, &resp[offset], vinLen);
        vin[vinLen] = '\0';

        // Validar que el VIN sea ASCII imprimible
        bool ascii = true;
        for (uint8_t i = 0; i < vinLen; i++) {
            if (vin[i] < 0x20 || vin[i] > 0x7E) { ascii = false; break; }
        }
        if (!ascii) {
            // VIN no es ASCII — reportar como hex
            char hex[52] = {};
            for (uint8_t i = 0; i < vinLen && i < 17; i++)
                sprintf(&hex[i*3], "%02X ", (uint8_t)vin[i]);
            Serial.printf("[OBD-VIN] ⚠ VIN no ASCII: %s\n", hex);
            // Intentar interpretar como hex-encoded VIN (algunos ECUs)
            // Devolver hex representation para diagnóstico
            snprintf(vin, 18, "HEX:%02X%02X%02X%02X%02X",
                     resp[offset], resp[offset+1], resp[offset+2],
                     resp[offset+3], resp[offset+4]);
            return true; // retornar true para mostrar el hex al usuario
        }
        Serial.printf("[OBD-VIN] ✓ VIN ASCII: %s\n", vin);
        return vinLen >= 17;
    }
    return false;
}

uint8_t OBDScanner::readDTCs(char dtcs[][6], uint8_t max) {
    if (!isotp_) {
        // Fallback: single-frame Mode 03
        // Flush stale frames
        { uint32_t fid; uint8_t fb[8]; uint8_t fl;
          while (can_->readMessage(fid, fb, fl)) {} }

        uint8_t req[8] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        if (!can_->sendMessage(0x7DF, req, 8)) return 0;

        uint32_t start = millis();
        uint8_t count = 0;
        while (millis() - start < 500 && count < max) {
            uint32_t id; uint8_t data[8]; uint8_t len;
            if (can_->readMessage(id, data, len)) {
                if (id >= 0x7E8 && id <= 0x7EF && len >= 4 && data[1] == 0x43) {
                    uint8_t numDTCs = data[2];
                    for (uint8_t i = 0; i < numDTCs && count < max && (3 + i * 2 + 1) < len; i++) {
                        uint16_t raw = (data[3 + i * 2] << 8) | data[4 + i * 2];
                        if (raw == 0x0000) continue;
                        decodeDTC(raw, dtcs[count]);
                        count++;
                    }
                }
                continue;  // Fast discard non-OBD frames
            }
            delay(1);
        }
        return count;
    }

    // IsoTP Mode 03 (multi-frame for many DTCs)
    uint8_t req[1] = {0x03};
    uint8_t resp[128]; uint16_t rLen = sizeof(resp);

    if (!isotp_->sendAndReceive(0x7DF, req, 1, 0x7E8, resp, &rLen, 2000))
        return 0;

    if (rLen < 2 || resp[0] != 0x43) return 0;

    uint8_t count = 0;
    // resp[1] = number of DTCs, then pairs of 2 bytes each
    for (uint16_t i = 2; i + 1 < rLen && count < max; i += 2) {
        uint16_t raw = (resp[i] << 8) | resp[i + 1];
        if (raw == 0x0000) continue;
        decodeDTC(raw, dtcs[count]);
        count++;
    }
    return count;
}

bool OBDScanner::clearDTCs() {
    // Mode 04 — Clear DTCs
    // Flush stale frames first
    { uint32_t fid; uint8_t fb[8]; uint8_t fl;
      while (can_->readMessage(fid, fb, fl)) {} }

    uint8_t req[8] = {0x01, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    if (!can_->sendMessage(0x7DF, req, 8)) return false;

    uint32_t start = millis();
    while (millis() - start < 2000) {
        uint32_t id; uint8_t data[8]; uint8_t len;
        if (can_->readMessage(id, data, len)) {
            if (id >= 0x7E8 && id <= 0x7EF) {
                if (len >= 2 && data[1] == 0x44) return true;  // positive
                if (len >= 3 && data[1] == 0x7F) return false;  // negative
            }
            continue;  // Discard non-OBD frame fast
        }
        delay(1);
    }
    return false;
}

// ═══════════════════════════════════════════════════════════
//  PID support bitmaps
// ═══════════════════════════════════════════════════════════

uint8_t OBDScanner::querySupportedPIDs(uint32_t* b0, uint32_t* b2, uint32_t* b4) {
    uint8_t banks = 0;

    // Query PID 0x00 (PIDs 01-20)
    uint8_t data[8]; uint8_t len;
    if (readPID(0x00, data, len) && len >= 8) {
        *b0 = ((uint32_t)data[3] << 24) | ((uint32_t)data[4] << 16) |
              ((uint32_t)data[5] << 8) | data[6];
        banks++;
    } else {
        *b0 = 0;
    }

    // Query PID 0x20 (PIDs 21-40)
    if (readPID(0x20, data, len) && len >= 8) {
        *b2 = ((uint32_t)data[3] << 24) | ((uint32_t)data[4] << 16) |
              ((uint32_t)data[5] << 8) | data[6];
        banks++;
    } else {
        *b2 = 0;
    }

    // Query PID 0x40 (PIDs 41-60)
    if (readPID(0x40, data, len) && len >= 8) {
        *b4 = ((uint32_t)data[3] << 24) | ((uint32_t)data[4] << 16) |
              ((uint32_t)data[5] << 8) | data[6];
        banks++;
    } else {
        *b4 = 0;
    }

    supportedPIDs_[0] = *b0;
    supportedPIDs_[1] = *b2;
    supportedPIDs_[2] = *b4;
    pidsQueried_ = true;
    return banks;
}

bool OBDScanner::isPIDSupported(uint8_t pid) {
    if (!pidsQueried_) return false;
    if (pid == 0 || pid > 0x60) return false;

    uint8_t bank, bit;
    if (pid <= 0x20) {
        bank = 0; bit = 0x20 - pid;
    } else if (pid <= 0x40) {
        bank = 1; bit = 0x40 - pid;
    } else {
        bank = 2; bit = 0x60 - pid;
    }
    return (supportedPIDs_[bank] >> bit) & 1;
}

// ═══════════════════════════════════════════════════════════
//  Connection & Protocol Detection
// ═══════════════════════════════════════════════════════════

bool OBDScanner::autoDetectProtocol() {
    uint8_t data[8]; uint8_t len;

    Serial.println("[OBD] autoDetect: Intentando PID 0x00 via broadcast 0x7DF...");

    // Try standard OBD query (PID 0x00) via broadcast
    if (readPID(0x00, data, len)) {
        protocolName_ = "ISO 15765-4 (CAN 500k/11-bit)";
        connected_ = true;
        Serial.println("[OBD] ✓ Protocolo detectado via broadcast");
        return true;
    }

    // Fallback: try direct ECM address 0x7E0
    // Algunos vehículos no responden al broadcast 0x7DF pero SÍ a 0x7E0 directo.
    // FIX v5.3: Solo 1 intento (antes: 3) para reducir error frames en el bus
    // si el ECM no responde. El bus_scan ya confirmó tráfico pasivo, por lo
    // que los ACKs físicos están garantizados — pero 1 intento es suficiente.
    Serial.println("[OBD] autoDetect: Broadcast falló, intentando directo 0x7E0 (1 intento)...");
    {
        // Flush
        uint32_t fid; uint8_t fb[8]; uint8_t fl;
        while (can_->readMessage(fid, fb, fl)) {}

        uint8_t req[8] = {0x02, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        // Flush before attempt
        while (can_->readMessage(fid, fb, fl)) {}

        if (can_->sendMessage(0x7E0, req, 8)) {
            uint32_t start = millis();
            while (millis() - start < 300) {  // 300ms (antes: 500ms)
                uint32_t id;
                if (can_->readMessage(id, data, len)) {
                    if (id == 0x7E8 && len >= 4 && data[1] == 0x41 && data[2] == 0x00) {
                        protocolName_ = "ISO 15765-4 (CAN 500k/11-bit)";
                        connected_ = true;
                        Serial.println("[OBD] ✓ Protocolo detectado via 0x7E0 directo");
                        return true;
                    }
                    continue;
                }
                delay(1);
            }
        }
    }

    Serial.println("[OBD] ✗ Sin respuesta OBD — verificar IGN ON y cable CAN");
    protocolName_ = "No protocol detected";
    connected_ = false;
    return false;
}

String OBDScanner::getProtocolName() {
    return protocolName_;
}

bool OBDScanner::isConnected() {
    // Retorna estado cacheado — NO re-consulta el bus.
    // autoDetectProtocol() establece connected_ = true,
    // y liveCheck() puede actualizar manualmente si se necesita.
    return connected_;
}

bool OBDScanner::liveCheck() {
    // Test real de conectividad: envía PID 0x00 y espera respuesta.
    // Usar solo con BusQueue pausado.
    uint8_t data[8]; uint8_t len;
    connected_ = readPID(0x00, data, len);
    return connected_;
}