#ifndef V_TCM_SIMULATION_TASK_H
#define V_TCM_SIMULATION_TASK_H

#include <Arduino.h>

// TCM Simulation Task Functions
void setTCMSimulationParameters(uint32_t tx_id, uint32_t interval_ms, uint8_t* payload, bool rolling, const char* vin = nullptr, uint8_t jump_pattern = 0);
void startTCMSimulation(class SWCANDriver* swcan, class CANDriver* can);
void stopTCMSimulation();
bool isTCMSimulationRunning();

#endif