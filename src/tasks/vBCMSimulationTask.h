#ifndef V_BCM_SIMULATION_TASK_H
#define V_BCM_SIMULATION_TASK_H

#include <Arduino.h>

// BCM Simulation Task Functions
void setBCMSimulationParameters(uint32_t tx_id, uint32_t interval_ms, uint8_t* payload, bool rolling, const char* vin = nullptr, uint8_t jump_pattern = 0);
void startBCMSimulation(class SWCANDriver* swcan, class CANDriver* can);
void stopBCMSimulation();
bool isBCMSimulationRunning();

// VIN-based ID generation
uint32_t generateRollingIDFromVIN(const char* vin, uint8_t jump_pattern = 0);

#endif