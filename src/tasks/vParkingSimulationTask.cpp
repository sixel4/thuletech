/*
 * vParkingSimulationTask.cpp -- Parking Simulation (Stub Implementation)
 * 
 * Stub implementation for parking simulation functionality.
 * Can be expanded with full simulation logic later.
 */

#include "vParkingSimulationTask.h"
#include "../drivers/SWCAN_Driver.h"
#include "../drivers/CAN_Driver.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Parking Simulation globals
static SWCANDriver* g_parking_swcan = nullptr;
static CANDriver* g_parking_can = nullptr;
static bool g_parking_sim_running = false;
static TaskHandle_t g_parking_sim_task = nullptr;

// Parking simulation parameters
static uint32_t g_parking_tx_id = 0x200;
static uint32_t g_parking_interval_ms = 100;
static uint8_t g_parking_payload[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
static bool g_parking_rolling_enabled = false;
static uint8_t g_parking_rolling_counter = 0;

void setParkingSimulationParameters(uint32_t tx_id, uint32_t interval_ms, uint8_t* payload, bool rolling, const char* vin, uint8_t jump_pattern) {
    g_parking_tx_id = tx_id;
    g_parking_interval_ms = interval_ms;
    if (payload) memcpy(g_parking_payload, payload, 8);
    g_parking_rolling_enabled = rolling;
    
    Serial.printf("[PARKING SIM] Parameters updated: ID=0x%03X, Interval=%lums, Rolling=%s\n",
                  g_parking_tx_id, interval_ms, rolling ? "ON" : "OFF");
}

void startParkingSimulation(SWCANDriver* swcan, CANDriver* can) {
    if (g_parking_sim_running) {
        Serial.println("[PARKING SIM] Already running");
        return;
    }

    g_parking_swcan = swcan;
    g_parking_can = can;
    g_parking_sim_running = true;
    
    Serial.println("[PARKING SIM] Parking simulation started");
}

void stopParkingSimulation() {
    g_parking_sim_running = false;
    Serial.println("[PARKING SIM] Parking simulation stopped");
}

bool isParkingSimulationRunning() {
    return g_parking_sim_running;
}
