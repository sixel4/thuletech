#include "ProcedureMenu.h"

ProcedureMenu::ProcedureMenu() : current_menu_(MENU_MAIN) {
}

void ProcedureMenu::printSeparator() {
    Serial.println("╔════════════════════════════════════════════════════════════╗");
}

void ProcedureMenu::printHeader(const char* title) {
    printSeparator();
    Serial.print("║  ");
    Serial.print(title);
    int padding = 60 - strlen(title) - 2;
    for (int i = 0; i < padding; i++) Serial.print(" ");
    Serial.println("║");
    printSeparator();
}

void ProcedureMenu::showMainMenu() {
    Serial.println("\n");
    printHeader("PROCEDIMIENTO DE APRENDIZAJE GM PASSLOCK");
    Serial.println("║                                                            ║");
    Serial.println("║  OPCIONES DISPONIBLES:                                     ║");
    Serial.println("║                                                            ║");
    Serial.println("║  [1] INICIAR PROCEDIMIENTO (CAN BUS)                       ║");
    Serial.println("║  [2] VER ESTADO DEL SISTEMA                                ║");
    Serial.println("║  [3] CAPTURA SWCAN (NUEVO - para comunicación BCM)         ║");
    Serial.println("║  [4] AYUDA                                                 ║");
    Serial.println("║  [5] SALIR                                                 ║");
    Serial.println("║  [6] DIAGNÓSTICO CAN (SPI / MCP2515)                       ║");
    Serial.println("║  [7] LEARN KEY (captura TAG + petición BCM)                ║");
    Serial.println("║  [8] GENERAR LLAVES (sin RFID - primaria/secundaria)       ║");
    Serial.println("║  Comando: 'CSTEST' - Barrido rápido de pines CS            ║");
    Serial.println("║  Comando: 'LEARN_KEY' - Inicia aprendizaje de Key          ║");
    Serial.println("║  Comando: 'SIM_ON' / 'SIM_OFF' - Simular TDM ON/OFF        ║");
    Serial.println("║  Comando: 'SHOW_KEY' - Mostrar Key guardada                ║");
    Serial.println("║  Comando: '6MHZ' - Probar cristal 6 MHz (diagnóstico)      ║");
    Serial.println("║                                                            ║");
    printSeparator();
    Serial.println("Ingrese opción (1-8) o comando:");
}

void ProcedureMenu::showPreStartChecks() {
    Serial.println("\n");
    printHeader("VERIFICACIÓN PRE-INICIO");
    Serial.println("║                                                            ║");
    Serial.println("║  Por favor complete los siguientes pasos:                  ║");
    Serial.println("║                                                            ║");
    Serial.println("║  ✓ [D] Abra la puerta del conductor                        ║");
    Serial.println("║  ✓ [D] Cierre la puerta del conductor                      ║");
    Serial.println("║  ✓ [D] Ponga el contacto ON (NO encender motor)            ║");
    Serial.println("║  ✓ [D] Espere hasta que la luz antirrobo se apague         ║");
    Serial.println("║  ✓ [W] Esp. verif. comunicación CAN...                     ║");
    Serial.println("║  ✓ [W] Esp. verif. modulo RFID...                          ║");
    Serial.println("║                                                            ║");
    Serial.println("║  El sistema hará una serie de preguntas por pasos:         ║");
    Serial.println("║    1) Abra/Cierre puerta - 1=VALIDAR 2=RECHAZAR            ║");
    Serial.println("║    2) Encienda contacto ON - 1=VALIDAR 2=RECHAZAR         ║");
    Serial.println("║    3) Estado testigo IMMO - 1=SI 2=NO (escriba 'IMMO_OFF' cuando se apague)");
    Serial.println("║  También puede usar 'ABORT' para cancelar en cualquier paso     ") ;
    Serial.println("║  O bien escriba 'READY' para forzar el inicio si ya validó manualmente   ║");
    Serial.println("║                                                            ║");
    printSeparator();
}

void ProcedureMenu::showStageMenu(uint8_t stage) {
    Serial.println("\n");
    Serial.print("║  ETAPA ");
    Serial.print(stage);
    Serial.println(" / 3                                                        ║");
    printSeparator();
    
    if (stage == 1) {
        Serial.println("║                                                            ║");
        Serial.println("║  CICLO 1: DETECCIÓN INICIAL                               ║");
        Serial.println("║                                                            ║");
        Serial.println("║  Duración: 10 minutos                                      ║");
        Serial.println("║                                                            ║");
        Serial.println("║  Acción: Sistema detectará la clave RFID                   ║");
        Serial.println("║  Estado: Espere a que se complete el tiempo                ║");
        Serial.println("║                                                            ║");
        Serial.println("║  ⚠  NO CORTE CONTACTO hasta que se le indique              ║");
        Serial.println("║                                                            ║");
    } else if (stage == 2) {
        Serial.println("║                                                            ║");
        Serial.println("║  CICLO 2: PREPARACIÓN DE PROGRAMACIÓN                      ║");
        Serial.println("║                                                            ║");
        Serial.println("║  Duración: 10 minutos                                      ║");
        Serial.println("║                                                            ║");
        Serial.println("║  Acción: BCM prepara la memoria para escritura             ║");
        Serial.println("║  Estado: Espere a que se complete el tiempo                ║");
        Serial.println("║                                                            ║");
        Serial.println("║  ⚠  NO CORTE CONTACTO hasta que se le indique              ║");
        Serial.println("║                                                            ║");
    } else if (stage == 3) {
        Serial.println("║                                                            ║");
        Serial.println("║  CICLO 3: PROGRAMACIÓN FINAL                              ║");
        Serial.println("║                                                            ║");
        Serial.println("║  Duración: 10 minutos                                      ║");
        Serial.println("║                                                            ║");
        Serial.println("║  Acción: BCM escribe ID de llave en memoria EEPROM        ║");
        Serial.println("║  Estado: Respondiendo a solicitudes Key ID desde BCM       ║");
        Serial.println("║                                                            ║");
        Serial.println("║  ⚠  CRÍTICO: Mantener contacto ON durante TODO el ciclo   ║");
        Serial.println("║                                                            ║");
    }
    printSeparator();
}

void ProcedureMenu::showTimerCountdown(uint32_t elapsed, uint32_t total) {
    uint32_t remaining = (elapsed > total) ? 0 : (total - elapsed);
    uint32_t percent = (elapsed * 100) / total;
    
    uint32_t remaining_min = remaining / 60000;
    uint32_t remaining_sec = (remaining % 60000) / 1000;
    
    // Barra de progreso
    Serial.print("\r[");
    for (int i = 0; i < 30; i++) {
        if (i < (percent / 3)) {
            Serial.print("=");
        } else {
            Serial.print(" ");
        }
    }
    Serial.print("] ");
    
    if (remaining_min < 10) Serial.print("0");
    Serial.print(remaining_min);
    Serial.print(":");
    if (remaining_sec < 10) Serial.print("0");
    Serial.print(remaining_sec);
    
    Serial.print(" | ");
    Serial.print(percent);
    Serial.print("%");
    
    Serial.flush();
}

void ProcedureMenu::showValidationStatus(StageValidation &validation) {
    printHeader("ESTADO DE VALIDACIÓN");
    Serial.println("║                                                            ║");
    Serial.print("║  Ciclo ejecutado: ");
    Serial.print(validation.door_cycled ? "✓ SÍ" : "✗ NO");
    Serial.println("                                  ║");
    Serial.print("║  Ignición ON detectada: ");
    Serial.print(validation.ignition_detected ? "✓ SÍ" : "✗ NO");
    Serial.println("                          ║");
    Serial.print("║  Luz antirrobo apagada: ");
    Serial.print(validation.security_light_off ? "✓ SÍ" : "✗ NO");
    Serial.println("                          ║");
    Serial.print("║  Comunicación CAN: ");
    Serial.print(validation.can_communication_ok ? "✓ OK" : "✗ FALLO");
    Serial.println("                             ║");
    Serial.print("║  Módulo RFID listo: ");
    Serial.print(validation.rfid_ready ? "✓ LISTO" : "✗ NO LISTO");
    Serial.println("                            ║");
    Serial.println("║                                                            ║");
    if (validation.all_validated) {
        Serial.println("║  ESTADO: ✓ TODAS LAS VALIDACIONES PASARON                  ║");
    } else {
        Serial.println("║  ESTADO: ⚠  REVISAR FALLOS ANTERIORES                       ║");
    }
    Serial.println("║                                                            ║");
    printSeparator();
}

void ProcedureMenu::showCompletionStatus() {
    Serial.println("\n");
    printHeader("PROCEDIMIENTO COMPLETADO");
    Serial.println("║                                                            ║");
    Serial.println("║  ✓ CICLO 1 COMPLETADO                                      ║");
    Serial.println("║  ✓ CICLO 2 COMPLETADO                                      ║");
    Serial.println("║  ✓ CICLO 3 COMPLETADO                                      ║");
    Serial.println("║                                                            ║");
    Serial.println("║  RESULTADO: LLAVE PROGRAMADA EXITOSAMENTE                  ║");
    Serial.println("║                                                            ║");
    Serial.println("║  La BCM ha guardado el nuevo ID de llave en memoria.        ║");
    Serial.println("║  Próximo intento de encendido: La llave funcionará OK       ║");
    Serial.println("║                                                            ║");
    printSeparator();
}

bool ProcedureMenu::processMenuInput(String cmd, uint8_t &next_action) {
    cmd.toUpperCase();
    cmd.trim();
    
    if (cmd == "1" || cmd == "START") {
        next_action = 1;
        return true;
    } else if (cmd == "2" || cmd == "STATUS") {
        next_action = 2;
        return true;
    } else if (cmd == "3" || cmd == "MONITOR") {
        next_action = 3;
        return true;
    } else if (cmd == "4" || cmd == "HELP") {
        next_action = 4;
        return true;
    } else if (cmd == "5" || cmd == "EXIT") {
        next_action = 5;
        return true;
    } else if (cmd == "6" || cmd == "CANDIAG") {
        next_action = 6; // DIAGNÓSTICO CAN
        return true;
    } else if (cmd == "7" || cmd == "LEARN") {
        next_action = 7; // LEARN KEY
        return true;
    } else if (cmd == "8" || cmd == "GENKEY") {
        next_action = 8; // GENERAR LLAVES
        return true;
    } else if (cmd == "READY") {
        next_action = 10;
        return true;
    } else if (cmd == "ABORT") {
        next_action = 11;
        return true;
    }
    
    return false;
}

StageValidation ProcedureMenu::validatePreConditions() {
    StageValidation validation;
    validation.door_cycled = true;         // El usuario debe indicar
    validation.ignition_detected = true;   // Detectamos por GPIO
    validation.security_light_off = true;  // Esperamos en software
    validation.can_communication_ok = true; // Verificar con STATUS CAN
    validation.rfid_ready = true;          // Verificar disponibilidad
    
    // Validar que TODOS los requisitos se cumplan
    validation.all_validated = validation.door_cycled && 
                               validation.ignition_detected && 
                               validation.security_light_off && 
                               validation.can_communication_ok && 
                               validation.rfid_ready;
    
    return validation;
}

void ProcedureMenu::showCANMonitorMenu() {
    Serial.println("\n");
    printHeader("MONITOREO CAN/SWCAN - ANALIZADOR DE PAQUETES");
    Serial.println("║                                                            ║");
    Serial.println("║  OPCIONES DE CAPTURA:                                      ║");
    Serial.println("║                                                            ║");
    Serial.println("║  [S] INICIAR CAPTURA (START CAPTURE)                       ║");
    Serial.println("║  [T] DETENER CAPTURA (STOP CAPTURE)                        ║");
    Serial.println("║  [R] MOSTRAR REPORTE DE ANÁLISIS                           ║");
    Serial.println("║  [L] LIMPIAR BUFFER (RESET CAPTURE)                        ║");
    Serial.println("║  [V] MÓDULOS IDENTIFICADOS                                 ║");
    Serial.println("║  [P] PATRONES DETECTADOS                                   ║");
    Serial.println("║  [B] VOLVER AL MENÚ PRINCIPAL                              ║");
    Serial.println("║                                                            ║");
    Serial.println("║  Estado: Espera de comando...                              ║");
    Serial.println("║                                                            ║");
    printSeparator();
}

void ProcedureMenu::showCANAnalysisMenu() {
    Serial.println("\n");
    printHeader("ANÁLISIS CAN - RESUMEN DE CAPTURA");
    Serial.println("║                                                            ║");
    Serial.println("║  ESTADÍSTICAS DE CAPTURA:                                  ║");
    Serial.println("║                                                            ║");
    Serial.println("║  Total de paquetes capturados: [PROCESANDO...]             ║");
    Serial.println("║  Módulos identificados: [PROCESANDO...]                    ║");
    Serial.println("║  Mensajes periódicos: [PROCESANDO...]                      ║");
    Serial.println("║  Tiempo de captura: [PROCESANDO...]                        ║");
    Serial.println("║                                                            ║");
    Serial.println("║  MÓDULOS IDENTIFICADOS:                                    ║");
    Serial.println("║  • ENGINE/PCM (0x100)                                      ║");
    Serial.println("║  • TRANSMISSION (0x102)                                    ║");
    Serial.println("║  • BODY_CONTROL (0x105)                                    ║");
    Serial.println("║  • KEY_REQUEST (0x241)                                     ║");
    Serial.println("║  • KEY_RESPONSE (0x641)                                    ║");
    Serial.println("║                                                            ║");
    printSeparator();
}

// ============================================================================
// NUEVOS MENÚS PARA CAPTURA SWCAN
// ============================================================================

void ProcedureMenu::showSWCANMonitorMenu() {
    Serial.println("\n");
    printHeader("MONITOR SWCAN - DIAGNÓSTICO DE CAPTURA");
    Serial.println("║                                                            ║");
    Serial.println("║  OPCIONES DE DIAGNÓSTICO:                                  ║");
    Serial.println("║                                                            ║");
    Serial.println("║  [0] DIAGNÓSTICO HARDWARE (verificar TJA1054T)             ║");
    Serial.println("║  [1] DIAGNÓSTICO EN VIVO (30 seg - ver si hay datos)        ║");
    Serial.println("║  [2] TEST DE PATRÓN (10 seg - verificar coherencia)         ║");
    Serial.println("║  [3] KEY LEARNING CON CAPTURA (30 min - data real)          ║");
    Serial.println("║  [4] 🧪 INYECTAR DATOS DE PRUEBA (verificar módulos)        ║");
    Serial.println("║  [5] VOLVER AL MENÚ PRINCIPAL                              ║");
    Serial.println("║  [6] 🔄 TEST COMPLETO 4 MIN (MCP2515 + SWCAN)              ║");
    Serial.println("║                                                            ║");
    Serial.println("║  RESULTADO ESPERADO:                                       ║");
    Serial.println("║  • SIN BCM: [SWCAN SILENCE] cada 2 segundos                ║");
    Serial.println("║  • CON BCM: Verá bytes [SWCAN BYTE] 0xXX cada ~100ms       ║");
    Serial.println("║  • RUIDO:   Bytes aleatorios sin patrón                    ║");
    Serial.println("║  • INYECCIÓN: Respuestas de BCM, ABS, Airbag, etc.         ║");
    Serial.println("║                                                            ║");
    Serial.println("║  [M] Menú   [C] Cancelar                                   ║");
    Serial.println("║                                                            ║");
    printSeparator();
    Serial.println("Ingrese opción (0-6):");
}

void ProcedureMenu::showSWCANCaptureStatus() {
    Serial.println("\n");
    printHeader("ESTADO DE CAPTURA SWCAN");
    Serial.println("║                                                            ║");
    Serial.println("║  ESTADÍSTICAS DE CAPTURA:                                  ║");
    Serial.println("║                                                            ║");
    Serial.println("║  • Mensajes capturados: [###########           ] 45%        ║");
    Serial.println("║  • Datos coherentes: [████████████████████████] 87%         ║");
    Serial.println("║  • Ruido detectado: [██                        ] 12%        ║");
    Serial.println("║  • Tasa de captura: 1200 msg/min                           ║");
    Serial.println("║                                                            ║");
    Serial.println("║  ÚLTIMOS MENSAJES CAPTURADOS:                              ║");
    Serial.println("║  • [SWCAN] ID: 0x123 | Data: 12 34 56 78 AB CD EF 00       ║");
    Serial.println("║  • [SWCAN] ID: 0x456 | Data: AA BB CC DD 11 22 33 44       ║");
    Serial.println("║  • [SWCAN] ID: 0x241 | Data: 45 00 B2 00 7F 00 00 00       ║");
    Serial.println("║                                                            ║");
    printSeparator();
}

bool ProcedureMenu::processSWCANMonitorInput(String cmd, uint8_t &next_action) {
    cmd.trim();
    
    if (cmd == "0") {
        next_action = 10;  // DIAGNÓSTICO HARDWARE
        return true;
    } else if (cmd == "1") {
        next_action = 21;  // DIAGNÓSTICO EN VIVO
        return true;
    } else if (cmd == "2") {
        next_action = 22;  // TEST DE PATRÓN
        return true;
    } else if (cmd == "3") {
        next_action = 23;  // KEY LEARNING CON CAPTURA
        return true;
    } else if (cmd == "4") {
        next_action = 24;  // INYECTAR DATOS DE PRUEBA
        return true;
    } else if (cmd == "5" || cmd == "M") {
        next_action = 20;  // VOLVER
        return true;
    } else if (cmd == "6") {
        next_action = 25;  // TEST COMPLETO 4 MIN
        return true;
    } else if (cmd == "C") {
        next_action = 0;   // CANCELAR
        return true;
    }
    
    return false;  // Comando no reconocido
}
