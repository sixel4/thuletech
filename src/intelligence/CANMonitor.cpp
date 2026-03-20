#include "CANMonitor.h"  // FIX v5.2: path local (movido a intelligence/)

CANMonitor::CANMonitor() 
    : capturing_(false), capture_start_(0), packet_count_(0), unique_ids_(0) {
}

void CANMonitor::startCapture() {
    capturing_ = true;
    capture_start_ = millis();
    packet_count_ = 0;
    unique_ids_ = 0;
    packets_.clear();
    modules_.clear();
    Serial.println("[CAN MONITOR] Captura iniciada...");
}

void CANMonitor::stopCapture() {
    capturing_ = false;
    uint32_t duration = millis() - capture_start_;
    Serial.print("[CAN MONITOR] Captura finalizada - Duración: ");
    Serial.print(duration / 1000);
    Serial.println(" segundos");
}

void CANMonitor::resetCapture() {
    capturing_ = false;
    packets_.clear();
    modules_.clear();
    packet_count_ = 0;
    unique_ids_ = 0;
    Serial.println("[CAN MONITOR] Captura reiniciada");
}

void CANMonitor::capturePacket(uint32_t id, uint8_t *data, uint8_t len, uint8_t bus) {
    if (!capturing_) return;
    
    // Crear paquete
    CANPacket pkt;
    pkt.id = id;
    pkt.dlc = len;
    pkt.timestamp = millis() - capture_start_;
    memcpy(pkt.data, data, len);
    pkt.count = 1;
    
    // Verificar si ya existe este ID
    bool found = false;
    for (auto &p : packets_) {
        if (p.id == id) {
            p.count++;
            found = true;
            break;
        }
    }
    
    if (!found) {
        packets_.push_back(pkt);
        unique_ids_++;
        identifyModuleByID(id);
    }
    
    packet_count_++;
}

void CANMonitor::identifyModuleByID(uint32_t id) {
    CANModule mod;
    mod.id = id;
    mod.first_seen = millis() - capture_start_;
    mod.last_seen = mod.first_seen;
    mod.packet_count = 1;
    mod.period_ms = 0;
    
    // Buscar en lista conocida
    bool known = false;
    for (int i = 0; i < KNOWN_MODULES_COUNT; i++) {
        if (KNOWN_MODULES[i].id == id) {
            mod.name = KNOWN_MODULES[i].name;
            mod.period_ms = KNOWN_MODULES[i].period_ms;
            known = true;
            break;
        }
    }
    
    if (!known) {
        mod.name = "UNKNOWN";
        mod.period_ms = calculatePeriod(id);
    }
    
    modules_.push_back(mod);
}

void CANMonitor::analyzePatterns() {
    Serial.println("\n[CAN MONITOR] === ANÁLISIS DE PATRONES ===\n");
    
    for (auto &pkt : packets_) {
        uint16_t period = calculatePeriod(pkt.id);
        
        if (period > 0) {
            Serial.print("ID 0x");
            Serial.print(pkt.id, HEX);
            Serial.print(" - Período: ~");
            Serial.print(period);
            Serial.println(" ms (periódico)");
        } else {
            Serial.print("ID 0x");
            Serial.print(pkt.id, HEX);
            Serial.println(" - Envío espontáneo");
        }
    }
}

void CANMonitor::identifyModules() {
    Serial.println("\n[CAN MONITOR] === MÓDULOS IDENTIFICADOS ===\n");
    
    for (auto &mod : modules_) {
        Serial.print("ID 0x");
        Serial.print(mod.id, HEX);
        Serial.print(" - ");
        Serial.print(mod.name);
        Serial.print(" | Visto: ");
        Serial.print(mod.packet_count);
        Serial.println(" veces");
    }
}

uint16_t CANMonitor::calculatePeriod(uint32_t id) {
    // Buscar todos los tiempos de este ID
    std::vector<uint32_t> times;
    for (auto &pkt : packets_) {
        if (pkt.id == id) {
            times.push_back(pkt.timestamp);
        }
    }
    
    if (times.size() < 2) return 0;
    
    // Calcular diferencias
    uint32_t sum_diff = 0;
    for (int i = 1; i < times.size(); i++) {
        sum_diff += (times[i] - times[i-1]);
    }
    
    return sum_diff / (times.size() - 1);
}

bool CANMonitor::isRecurringPattern(uint32_t id) {
    // Si hay más de 5 paquetes con mismo ID, probablemente sea periódico
    uint16_t count = 0;
    for (auto &pkt : packets_) {
        if (pkt.id == id) count++;
    }
    return count >= 5;
}

void CANMonitor::printCapturedPackets() {
    Serial.println("\n[CAN MONITOR] === PAQUETES CAPTURADOS ===\n");
    
    if (packets_.empty()) {
        Serial.println("No hay paquetes capturados");
        return;
    }
    
    Serial.println("ID        Data                              Veces");
    Serial.println("──────────────────────────────────────────────────");
    
    for (auto &pkt : packets_) {
        Serial.print("0x");
        if (pkt.id < 0x100) Serial.print("0");
        Serial.print(pkt.id, HEX);
        Serial.print("      ");
        
        for (int i = 0; i < pkt.dlc; i++) {
            if (pkt.data[i] < 0x10) Serial.print("0");
            Serial.print(pkt.data[i], HEX);
            Serial.print(" ");
        }
        
        // Alineación
        for (int i = pkt.dlc; i < 8; i++) {
            Serial.print("   ");
        }
        
        Serial.print("    ");
        Serial.println(pkt.count);
    }
}

void CANMonitor::printIdentifiedModules() {
    Serial.println("\n[CAN MONITOR] === MÓDULOS IDENTIFICADOS ===\n");
    
    if (modules_.empty()) {
        Serial.println("No hay módulos identificados");
        return;
    }
    
    Serial.println("ID        Módulo                    Paquetes");
    Serial.println("──────────────────────────────────────────────");
    
    for (auto &mod : modules_) {
        Serial.print("0x");
        if (mod.id < 0x100) Serial.print("0");
        Serial.print(mod.id, HEX);
        Serial.print("      ");
        Serial.print(mod.name);
        
        // Alineación
        int name_len = mod.name.length();
        for (int i = 0; i < (25 - name_len); i++) {
            Serial.print(" ");
        }
        
        Serial.println(mod.packet_count);
    }
}

void CANMonitor::printStatistics() {
    Serial.println("\n[CAN MONITOR] === ESTADÍSTICAS ===\n");
    
    uint32_t duration = millis() - capture_start_;
    
    Serial.print("Tiempo de captura: ");
    Serial.print(duration / 1000);
    Serial.println(" segundos");
    
    Serial.print("Total paquetes: ");
    Serial.println(packet_count_);
    
    Serial.print("IDs únicos: ");
    Serial.println(unique_ids_);
    
    Serial.print("Paquetes por segundo: ");
    Serial.println(packet_count_ / (duration / 1000 + 1));
    
    Serial.print("Módulos identificados: ");
    Serial.println(modules_.size());
}

void CANMonitor::printSuggestedValidationMessage() {
    Serial.println("\n[CAN MONITOR] === MENSAJE DE VALIDACIÓN SUGERIDO ===\n");
    
    // Buscar paquetes recurrentes
    bool found_key_request = false;
    uint32_t key_request_id = 0;
    
    for (auto &pkt : packets_) {
        if (pkt.id == 0x241 || pkt.id == 0x100 || pkt.id == 0x105) {
            if (pkt.count >= 3) {  // Si se repite al menos 3 veces
                Serial.print("Mensaje potencial de solicitud encontrado:");
                Serial.print(" ID=0x");
                Serial.print(pkt.id, HEX);
                Serial.print(" Data=[");
                
                for (int i = 0; i < pkt.dlc; i++) {
                    if (pkt.data[i] < 0x10) Serial.print("0");
                    Serial.print(pkt.data[i], HEX);
                    if (i < pkt.dlc - 1) Serial.print(" ");
                }
                
                Serial.println("]");
                found_key_request = true;
                key_request_id = pkt.id;
                
                // Sugerir respuesta
                Serial.println("\nRespuesta sugerida:");
                Serial.print("  ID: 0x");
                Serial.println((key_request_id + 0x400), HEX);  // Típicamente offset +0x400
                Serial.println("  Data: [RFID_ID_BYTE1] [RFID_ID_BYTE2] [RFID_ID_BYTE3] [RFID_ID_BYTE4] [00] [00] [00] [00]");
                break;
            }
        }
    }
    
    if (!found_key_request) {
        Serial.println("No se detectaron patrones de solicitud de Key ID");
        Serial.println("\nPatrones detectados en la red:");
        
        uint16_t pattern_count = 0;
        for (auto &pkt : packets_) {
            if (pkt.count >= 3) {
                Serial.print("  - ID 0x");
                Serial.print(pkt.id, HEX);
                Serial.print(" aparece ");
                Serial.print(pkt.count);
                Serial.println(" veces");
                pattern_count++;
                if (pattern_count >= 5) break;
            }
        }
    }
}

void CANMonitor::generateReport() {
    Serial.println("\n");
    Serial.println("╔════════════════════════════════════════════════════════════╗");
    Serial.println("║  REPORTE DE ANÁLISIS CAN/SWCAN                            ║");
    Serial.println("╚════════════════════════════════════════════════════════════╝");
    
    printStatistics();
    printIdentifiedModules();
    printCapturedPackets();
    analyzePatterns();
    printSuggestedValidationMessage();
    
    Serial.println("\n╚════════════════════════════════════════════════════════════╝\n");
}

uint16_t CANMonitor::getPacketCount() {
    return packet_count_;
}

uint16_t CANMonitor::getUniqueIDs() {
    return unique_ids_;
}

uint32_t CANMonitor::getCaptureDuration() {
    if (capturing_) {
        return millis() - capture_start_;
    }
    return 0;
}
