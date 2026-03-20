#ifndef CYCLE_VALIDATOR_H
#define CYCLE_VALIDATOR_H

#include <Arduino.h>

/**
 * PROCEDIMIENTO ESPECÍFICO GM PASSLOCK 3-CYCLE
 * Basado en documentación técnica de GM
 *
 * ETAPA 1 (Ciclo 1):
 *   - Duración: 10 minutos
 *   - Objetivo: BCM detecta y aprende ID de llave
 *   - Validación: Luz antirrobo encendida, luego apagada
 *   - Condición fin: Tiempo cumplido + luz antirrobo OFF
 *
 * ETAPA 2 (Ciclo 2):
 *   - Duración: 10 minutos
 *   - Objetivo: BCM prepara memoria para escritura
 *   - Validación: Sistema en standby, pero listo
 *   - Condición fin: Tiempo cumplido
 *
 * ETAPA 3 (Ciclo 3):
 *   - Duración: 10 minutos
 *   - Objetivo: BCM escribe ID en EEPROM
 *   - Validación: TDM responde a solicitudes Key ID
 *   - Condición fin: Tiempo cumplido + confirmación de escritura
 */

typedef enum
{
    CYCLE_WAITING_START,
    CYCLE_RUNNING,
    CYCLE_VERIFY_CONDITIONS,
    CYCLE_COMPLETE,
    CYCLE_ERROR
} CycleStatus;

class CycleValidator
{
public:
    CycleValidator();

    // Configuración de ciclo
    void initCycle(uint8_t cycle_num, uint32_t duration_ms = 10 * 60 * 1000);

    // Validación
    bool updateCycleStatus();
    bool allConditionsMet();

    // Getters
    CycleStatus getStatus() { return current_status_; }
    uint32_t getTimeRemaining();
    uint8_t getCycleNumber() { return cycle_num_; }

    // Getters for validation flags
    bool isSecurityLightOff() { return security_light_off_; }
    bool isCanOK() { return can_ok_; }
    bool isRFIDReady() { return rfid_ready_; }
    bool isKeyIDOK() { return key_id_ok_; }

    // Debug
    void printCycleInfo();

private:
    uint8_t cycle_num_;
    CycleStatus current_status_;
    uint32_t cycle_start_time_;
    uint32_t cycle_duration_;

    // Validaciones por ciclo
    bool security_light_off_;
    bool can_ok_;
    bool rfid_ready_;
    bool key_id_ok_;
};

#endif
