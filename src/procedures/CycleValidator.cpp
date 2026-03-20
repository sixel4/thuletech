#include "CycleValidator.h"

CycleValidator::CycleValidator() 
    : cycle_num_(0), current_status_(CYCLE_WAITING_START), 
      cycle_start_time_(0), cycle_duration_(0),
      security_light_off_(false), can_ok_(false), 
      rfid_ready_(false), key_id_ok_(false) {
}

void CycleValidator::initCycle(uint8_t cycle_num, uint32_t duration_ms) {
    cycle_num_ = cycle_num;
    cycle_start_time_ = millis();
    cycle_duration_ = duration_ms;
    current_status_ = CYCLE_RUNNING;
    
    // Reset de validaciones
    security_light_off_ = false;
    can_ok_ = true;      // Asumir OK por defecto
    rfid_ready_ = true;  // Asumir OK por defecto
    key_id_ok_ = false;
    
    Serial.print("[CYCLE] Ciclo ");
    Serial.print(cycle_num_);
    Serial.print(" iniciado - Duración: ");
    Serial.print(duration_ms / 60000);
    Serial.println(" minutos");
}

bool CycleValidator::updateCycleStatus() {
    if (current_status_ == CYCLE_WAITING_START) {
        return false;
    }
    
    uint32_t elapsed = millis() - cycle_start_time_;
    
    // Si el tiempo no se ha cumplido
    if (elapsed < cycle_duration_) {
        return false;
    }
    
    // Tiempo cumplido - Verificar condiciones específicas
    current_status_ = CYCLE_VERIFY_CONDITIONS;
    
    // Validación específica por ciclo
    bool conditions_met = false;
    
    if (cycle_num_ == 1) {
        // Ciclo 1: Necesita luz antirrobo OFF
        conditions_met = security_light_off_ && can_ok_ && rfid_ready_;
    }
    else if (cycle_num_ == 2) {
        // Ciclo 2: Sistema en standby, listo
        conditions_met = can_ok_ && rfid_ready_;
    }
    else if (cycle_num_ == 3) {
        // Ciclo 3: Respondiendo Key ID correctamente
        conditions_met = can_ok_ && rfid_ready_ && key_id_ok_;
    }
    
    if (conditions_met) {
        current_status_ = CYCLE_COMPLETE;
        Serial.print("[CYCLE] Ciclo ");
        Serial.print(cycle_num_);
        Serial.println(" COMPLETADO ✓");
        return true;
    } else {
        current_status_ = CYCLE_ERROR;
        Serial.print("[CYCLE] ⚠ Ciclo ");
        Serial.print(cycle_num_);
        Serial.println(" finalizado pero con condiciones pendientes");
        return true;
    }
}

bool CycleValidator::allConditionsMet() {
    return current_status_ == CYCLE_COMPLETE;
}

uint32_t CycleValidator::getTimeRemaining() {
    uint32_t elapsed = millis() - cycle_start_time_;
    if (elapsed > cycle_duration_) {
        return 0;
    }
    return cycle_duration_ - elapsed;
}

void CycleValidator::printCycleInfo() {
    Serial.print("[CYCLE] Ciclo ");
    Serial.print(cycle_num_);
    Serial.print(" | Estado: ");
    
    switch (current_status_) {
        case CYCLE_WAITING_START:
            Serial.print("ESPERANDO INICIO");
            break;
        case CYCLE_RUNNING:
            Serial.print("EN EJECUCIÓN");
            break;
        case CYCLE_VERIFY_CONDITIONS:
            Serial.print("VERIFICANDO CONDICIONES");
            break;
        case CYCLE_COMPLETE:
            Serial.print("COMPLETADO ✓");
            break;
        case CYCLE_ERROR:
            Serial.print("ERROR");
            break;
    }
    
    Serial.print(" | Validaciones: ");
    Serial.print(security_light_off_ ? "L " : "- ");
    Serial.print(can_ok_ ? "C " : "- ");
    Serial.print(rfid_ready_ ? "R " : "- ");
    Serial.print(key_id_ok_ ? "K" : "-");
    Serial.println();
}
