#include "RFID_Module.h"  // FIX v5.2: path local (movido a drivers/)

#ifndef DISABLE_RFID

// RFID RDM6300 pin definitions
// NOTA: GPIO5 = SWCAN_ERR (conflicto) — RX en GPIO6, TX sin asignar
#define RDM_TX_PIN 255      // sin asignar — RDM6300 solo usa RX
#define RDM_RX_PIN 6        // GPIO 6 - RX (UART2 RX)
#define RDM_BAUDRATE 9600   // RDM6300 baud rate

// RFID RDM6300 protocol constants
#define RDM_FRAME_SIZE 14
#define RDM_FRAME_START 0x02
#define RDM_FRAME_END 0x03

RFIDModule::RFIDModule() {
    memset(last_tag_, 0, 4);
    last_read_time_ = 0;
}

void RFIDModule::begin() {
    // Inicializar UART2 para RDM6300 (no Serial1 que es para SWCAN)
    // Nota: si utiliza GPIOs conectadas a la flash (6..11) esto puede causar conflictos.
    Serial2.begin(RDM_BAUDRATE, SERIAL_8N1, RDM_RX_PIN, -1);
    Serial.print("[RFID] RDM6300 inicializado en GPIO ");
    Serial.print(RDM_RX_PIN);
    Serial.println(" @ UART2 (9600 baud)");
}

bool RFIDModule::isDataAvailable() {
    return Serial2.available() > 0;
}

bool RFIDModule::readTag(uint8_t *rfid_id, uint8_t id_len) {
    if (!isDataAvailable()) {
        return false;
    }
    
    // Leer trama completa del RDM6300
    uint8_t frame[RDM_FRAME_SIZE] = {0};
    int bytes_read = Serial2.readBytes(frame, RDM_FRAME_SIZE);
    
    if (bytes_read < RDM_FRAME_SIZE) {
        Serial.print("[RFID] Trama incompleta: ");
        Serial.println(bytes_read);
        return false;
    }
    
    // Validar STX y ETX
    if (frame[0] != RDM_FRAME_START || frame[13] != RDM_FRAME_END) {
        Serial.println("[RFID] ERROR: Formato de trama inválido");
        return false;
    }
    
    // Parsear y extraer ID
    if (parseFrame(frame, rfid_id)) {
        memcpy(last_tag_, rfid_id, id_len);
        last_read_time_ = millis();
        Serial.print("[RFID] TAG leído: ");
        for (int i = 0; i < id_len; i++) {
            Serial.print(rfid_id[i], HEX);
            Serial.print(" ");
        }
        Serial.println();
        return true;
    }
    
    return false;
}

bool RFIDModule::parseFrame(uint8_t *frame_data, uint8_t *rfid_id) {
    // Extrae bytes 1-10 como ID (en ASCII hex)
    uint8_t id_ascii[10];
    memcpy(id_ascii, &frame_data[1], 10);

    // Convertir de ASCII a binario (2 caracteres ASCII = 1 byte hex)
    uint8_t bytes[4] = {0};
    for (int i = 0; i < 4; i++) {
        char high = id_ascii[i * 2];
        char low = id_ascii[i * 2 + 1];

        high = (high >= 'a' && high <= 'f') ? (high - 32) : high;
        low = (low >= 'a' && low <= 'f') ? (low - 32) : low;

        if (!((high >= '0' && high <= '9') || (high >= 'A' && high <= 'F')) ||
            !((low >= '0' && low <= '9') || (low >= 'A' && low <= 'F'))) {
            Serial.println("[RFID] ERROR: Caracter no hex en ID");
            return false;
        }

        uint8_t high_val = (high >= '0' && high <= '9') ? (high - '0') : (high - 'A' + 10);
        uint8_t low_val = (low >= '0' && low <= '9') ? (low - '0') : (low - 'A' + 10);

        bytes[i] = (high_val << 4) | low_val;
        rfid_id[i] = bytes[i];
    }

    // Validar checksum (siempre que haya bytes de checksum presentes)
    // Suponemos que frame[11..12] contienen checksum ASCII hex (1 byte)
    char cs_high = frame_data[11];
    char cs_low = frame_data[12];
    cs_high = (cs_high >= 'a' && cs_high <= 'f') ? (cs_high - 32) : cs_high;
    cs_low = (cs_low >= 'a' && cs_low <= 'f') ? (cs_low - 32) : cs_low;
    if (!((cs_high >= '0' && cs_high <= '9') || (cs_high >= 'A' && cs_high <= 'F')) ||
        !((cs_low >= '0' && cs_low <= '9') || (cs_low >= 'A' && cs_low <= 'F'))) {
        Serial.println("[RFID] WARNING: CRC non-hex or missing; skipping CRC validation");
        // Aceptar sin CRC
        return true;
    }

    uint8_t cs_val = ((cs_high >= '0' && cs_high <= '9') ? (cs_high - '0') : (cs_high - 'A' + 10)) << 4;
    cs_val |= (cs_low >= '0' && cs_low <= '9') ? (cs_low - '0') : (cs_low - 'A' + 10);

    // Calculamos checksum simple XOR de los 4 bytes (heurística común)
    uint8_t calc = 0x00;
    for (int i = 0; i < 4; i++) calc ^= bytes[i];

    if (calc != cs_val) {
        Serial.print("[RFID] ERROR: Checksum fallo (calc=0x"); Serial.print(calc, HEX);
        Serial.print(" expected=0x"); Serial.print(cs_val, HEX); Serial.println(")");
        return false;
    }

    return true;
}

uint16_t RFIDModule::calculateChecksum(uint8_t *data, uint8_t len) {
    uint16_t checksum = 0;
    for (int i = 0; i < len; i++) {
        checksum ^= data[i];
    }
    return checksum;
}

void RFIDModule::printLastTag() {
    Serial.print("[RFID] Último TAG: ");
    for (int i = 0; i < 4; i++) {
        Serial.print(last_tag_[i], HEX);
        Serial.print(" ");
    }
    Serial.print("(hace ");
    Serial.print(millis() - last_read_time_);
    Serial.println(" ms)");
}

#else // DISABLE_RFID

// Cuando RFID está deshabilitado, evitamos tocar UART/pines sensibles (GPIO6..GPIO11)
RFIDModule::RFIDModule() {
    memset(last_tag_, 0, 4);
    last_read_time_ = 0;
}

void RFIDModule::begin() {
    Serial.println("[RFID] Módulo RFID deshabilitado en compilación; no se configuran pines ni UART.");
}

bool RFIDModule::isDataAvailable() {
    return false;
}

bool RFIDModule::readTag(uint8_t *rfid_id, uint8_t id_len) {
    (void)rfid_id; (void)id_len;
    return false;
}

bool RFIDModule::parseFrame(uint8_t *frame_data, uint8_t *rfid_id) {
    (void)frame_data; (void)rfid_id;
    return false;
}

uint16_t RFIDModule::calculateChecksum(uint8_t *data, uint8_t len) {
    (void)data; (void)len; return 0;
}

void RFIDModule::printLastTag() {
    Serial.println("[RFID] deshabilitado: sin último TAG.");
}

#endif // DISABLE_RFID

