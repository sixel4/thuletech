#ifndef V_PARKING_SIMULATION_TASK_H
#define V_PARKING_SIMULATION_TASK_H

#include <Arduino.h>

// Parking Simulation Task Functions
void setParkingSimulationParameters(uint32_t tx_id, uint32_t interval_ms, uint8_t* payload, bool rolling, const char* vin = nullptr, uint8_t jump_pattern = 0);
void startParkingSimulation(class SWCANDriver* swcan, class CANDriver* can);
void stopParkingSimulation();
bool isParkingSimulationRunning();

#endif  // V_PARKING_SIMULATION_TASK_H
