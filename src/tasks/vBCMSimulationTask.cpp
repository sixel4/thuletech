#include "vBCMSimulationTask.h"
#include "../drivers/SWCAN_Driver.h"
#include "../drivers/CAN_Driver.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

// BCM Simulation Task - Non-blocking permanent simulation
static SWCANDriver* g_swcan = nullptr;
static CANDriver* g_can = nullptr;
static bool g_bcm_sim_running = false;
static TaskHandle_t g_bcm_sim_task = nullptr;

// BCM simulation parameters
static uint32_t g_bcm_tx_id = 0x641;
static uint32_t g_bcm_interval_ms = 200;
static uint8_t g_bcm_payload[8] = {0x01, 0xBD, 0xDF, 0xDB, 0x40, 0x00, 0x00, 0x00};
static bool g_bcm_rolling_enabled = false;
static uint8_t g_bcm_rolling_counter = 0;
static char g_bcm_vin[18] = "";  // VIN for ID generation
static uint8_t g_bcm_jump_pattern = 0;  // Jump pattern for ID generation

void setBCMSimulationParameters(uint32_t tx_id, uint32_t interval_ms, uint8_t* payload, bool rolling, const char* vin, uint8_t jump_pattern) {
    // If VIN is provided, generate ID from VIN
    if (vin && strlen(vin) > 0) {
        g_bcm_tx_id = generateRollingIDFromVIN(vin, jump_pattern);
        Serial.printf("[BCM SIM] VIN-based ID generated: VIN='%s', Pattern=%d -> ID=0x%03X\n",
                      vin, jump_pattern, g_bcm_tx_id);
    } else {
        g_bcm_tx_id = tx_id;
    }

    g_bcm_interval_ms = interval_ms;
    if (payload) memcpy(g_bcm_payload, payload, 8);
    g_bcm_rolling_enabled = rolling;

    // Store VIN and jump pattern for later use
    if (vin) {
        strncpy(g_bcm_vin, vin, sizeof(g_bcm_vin) - 1);
        g_bcm_vin[sizeof(g_bcm_vin) - 1] = '\0';
    } else {
        g_bcm_vin[0] = '\0';
    }
    g_bcm_jump_pattern = jump_pattern;

    Serial.printf("[BCM SIM] Parameters updated: ID=0x%03X, Interval=%lums, Rolling=%s, VIN='%s', Pattern=%d\n",
                  g_bcm_tx_id, interval_ms, rolling ? "ON" : "OFF", vin ? vin : "N/A", jump_pattern);
}

void startBCMSimulation(SWCANDriver* swcan, CANDriver* can) {
    if (g_bcm_sim_running) {
        Serial.println("[BCM SIM] Already running");
        return;
    }

    g_swcan = swcan;
    g_can = can;
    g_bcm_sim_running = true;

    // Create non-blocking task
    xTaskCreatePinnedToCore(
        [](void* pv) {
            Serial.println("[BCM SIM] Task started - Permanent simulation active");
            uint32_t last_send = 0;

            while (g_bcm_sim_running) {
                uint32_t now = millis();
                if (now - last_send >= g_bcm_interval_ms) {
                    // Update rolling counter if enabled
                    if (g_bcm_rolling_enabled) {
                        g_bcm_payload[7] = g_bcm_rolling_counter++;
                    }

                    // Send on both buses
                    if (g_swcan) {
                        g_swcan->sendMessage(g_bcm_tx_id, g_bcm_payload, 8);
                    }
                    if (g_can) {
                        g_can->sendMessage(g_bcm_tx_id, g_bcm_payload, 8);
                    }

                    Serial.printf("[BCM SIM] Sent 0x%03X: %02X %02X %02X %02X %02X %02X %02X %02X\n",
                                  g_bcm_tx_id,
                                  g_bcm_payload[0], g_bcm_payload[1], g_bcm_payload[2], g_bcm_payload[3],
                                  g_bcm_payload[4], g_bcm_payload[5], g_bcm_payload[6], g_bcm_payload[7]);

                    last_send = now;
                }
                vTaskDelay(pdMS_TO_TICKS(10)); // Small delay to prevent hogging CPU
            }

            Serial.println("[BCM SIM] Task stopped");
            vTaskDelete(NULL);
        },
        "BCM_SIM", 4096, NULL, 5, &g_bcm_sim_task, 1
    );

    Serial.println("[BCM SIM] Simulation started");
}

void stopBCMSimulation() {
    if (!g_bcm_sim_running) {
        Serial.println("[BCM SIM] Not running");
        return;
    }

    g_bcm_sim_running = false;

    if (g_bcm_sim_task) {
        vTaskDelay(pdMS_TO_TICKS(100)); // Give task time to exit
    }

    Serial.println("[BCM SIM] Simulation stopped");
}

bool isBCMSimulationRunning() {
    return g_bcm_sim_running;
}

// VIN-based ID generation with jump patterns
uint32_t generateRollingIDFromVIN(const char* vin, uint8_t jump_pattern) {
    if (!vin || strlen(vin) != 17) {
        Serial.println("[VIN] Invalid VIN - using default ID");
        return 0x641; // Default fallback
    }

    // Extract base ID from VIN characters (positions 9-17 are WMI+VDS+VIS)
    uint32_t base_id = 0;
    for (int i = 9; i < 17 && i < strlen(vin); i++) {
        char c = toupper(vin[i]);
        if (isalpha(c)) {
            base_id = (base_id << 4) | ((c - 'A' + 10) & 0xF);
        } else if (isdigit(c)) {
            base_id = (base_id << 4) | (c - '0');
        }
    }

    // Apply jump pattern
    uint32_t jump = 0;
    switch (jump_pattern) {
        case 0: jump = 0; break; // No jump
        case 1: jump = (millis() / 1000) % 256; break; // Time-based jump
        case 2: jump = (base_id >> 8) & 0xFF; break; // VIN-derived jump
        case 3: jump = random(0, 256); break; // Random jump
        case 4: jump = (millis() / 500) % 16; break; // Fast alternating
        default: jump = 0;
    }

    uint32_t final_id = (base_id & 0xFFF) | ((jump & 0xFF) << 12);
    final_id &= 0x7FF; // Ensure 11-bit CAN ID

    Serial.printf("[VIN] VIN='%s' Pattern=%d -> Base=0x%03X Jump=%d -> ID=0x%03X\n",
                  vin, jump_pattern, base_id & 0xFFF, jump, final_id);

    return final_id;
}