#ifndef PROCEDURE_MENU_H
#define PROCEDURE_MENU_H

#include <Arduino.h>

// Estados del menú
typedef enum {
    MENU_MAIN,
    MENU_PRE_START,
    MENU_STAGE_1,
    MENU_STAGE_2,
    MENU_STAGE_3,
    MENU_VALIDATION,
    MENU_COMPLETE
} MenuState;

// Estructura para validación
struct StageValidation {
    bool door_cycled;
    bool ignition_detected;
    bool security_light_off;
    bool can_communication_ok;
    bool rfid_ready;
    bool all_validated;
};

class ProcedureMenu {
public:
    ProcedureMenu();
    
    // Mostrar menús
    void showMainMenu();
    void showPreStartChecks();
    void showStageMenu(uint8_t stage);
    void showTimerCountdown(uint32_t elapsed, uint32_t total);
    void showValidationStatus(StageValidation &validation);
    void showCompletionStatus();
    void showCANMonitorMenu();
    void showCANAnalysisMenu();
    void showSWCANMonitorMenu();  // NUEVO: Menú de captura SWCAN
    void showSWCANCaptureStatus();  // NUEVO: Estado de captura SWCAN
    
    // Procesar entrada
    bool processMenuInput(String cmd, uint8_t &next_action);
    bool processSWCANMonitorInput(String cmd, uint8_t &next_action);
    
    // Validación
    StageValidation validatePreConditions();
    
    // Utilidades
    void printSeparator();
    void printHeader(const char* title);
    
private:
    MenuState current_menu_;
};

#endif
