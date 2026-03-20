#include "vTCMSimulationTask.h"
#include "../drivers/SWCAN_Driver.h"
#include "../drivers/CAN_Driver.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// TCM Simulation Task - Non-blocking permanent simulation
static SWCANDriver* g_tcm_swcan = nullptr;
static CANDriver* g_tcm_can = nullptr;
static bool g_tcm_sim_running = false;
static TaskHandle_t g_tcm_sim_task = nullptr;

// TCM simulation parameters
static uint32_t g_tcm_tx_id = 0x7EA;  // TCM response ID on HS CAN
static uint32_t g_tcm_interval_ms = 1000;  // TCM typically responds slower
static uint8_t g_tcm_payload[8] = {0x62, 0xF1, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00};  // Example TCM response
static bool g_tcm_rolling_enabled = false;
static uint8_t g_tcm_rolling_counter = 0;
static char g_tcm_vin[18] = "";  // VIN for ID generation
static uint8_t g_tcm_jump_pattern = 0;  // Jump pattern for ID generation

void setTCMSimulationParameters(uint32_t tx_id, uint32_t interval_ms, uint8_t* payload, bool rolling, const char* vin, uint8_t jump_pattern) {
    // If VIN is provided, generate ID from VIN (using same function from BCM)
    if (vin && strlen(vin) > 0) {
        // Use the same VIN generation logic as BCM
        if (!vin || strlen(vin) != 17) {
            Serial.println("[VIN] Invalid VIN - using default ID");
            g_tcm_tx_id = 0x7EA; // Default TCM ID
        } else {
            uint32_t base_id = 0;
            for (int i = 9; i < 17 && i < strlen(vin); i++) {
                char c = toupper(vin[i]);
                if (isalpha(c)) {
                    base_id = (base_id << 4) | ((c - 'A' + 10) & 0xF);
                } else if (isdigit(c)) {
                    base_id = (base_id << 4) | (c - '0');
                }
            }
            
            uint32_t jump = 0;
            switch (jump_pattern) {
                case 0: jump = 0; break;
                case 1: jump = (millis() / 1000) % 256; break;
                case 2: jump = (base_id >> 8) & 0xFF; break;
                case 3: jump = random(0, 256); break;
                case 4: jump = (millis() / 500) % 16; break;
                default: jump = 0;
            }
            
            g_tcm_tx_id = (base_id & 0x7FF) | ((jump & 0xFF) << 12);
            g_tcm_tx_id &= 0x7FF;
            
            Serial.printf("[VIN] TCM VIN='%s' Pattern=%d -> ID=0x%03X\n", vin, jump_pattern, g_tcm_tx_id);
        }
    } else {
        g_tcm_tx_id = tx_id;
    }

    g_tcm_interval_ms = interval_ms;
    if (payload) memcpy(g_tcm_payload, payload, 8);
    g_tcm_rolling_enabled = rolling;

    // Store VIN and jump pattern
    if (vin) {
        strncpy(g_tcm_vin, vin, sizeof(g_tcm_vin) - 1);
        g_tcm_vin[sizeof(g_tcm_vin) - 1] = '\0';
    } else {
        g_tcm_vin[0] = '\0';
    }
    g_tcm_jump_pattern = jump_pattern;

    Serial.printf("[TCM SIM] Parameters updated: ID=0x%03X, Interval=%lums, Rolling=%s, VIN='%s', Pattern=%d\n",
                  g_tcm_tx_id, interval_ms, rolling ? "ON" : "OFF", vin ? vin : "N/A", jump_pattern);
}

void startTCMSimulation(SWCANDriver* swcan, CANDriver* can) {
    if (g_tcm_sim_running) {
        Serial.println("[TCM SIM] Already running");
        return;
    }

    g_tcm_swcan = swcan;
    g_tcm_can = can;
    g_tcm_sim_running = true;

    // Create non-blocking task
    xTaskCreatePinnedToCore(
        [](void* pv) {
            Serial.println("[TCM SIM] Task started - Permanent simulation active");
            uint32_t last_send = 0;

            while (g_tcm_sim_running) {
                uint32_t now = millis();
                if (now - last_send >= g_tcm_interval_ms) {
                    // Update rolling counter if enabled
                    if (g_tcm_rolling_enabled) {
                        g_tcm_payload[7] = g_tcm_rolling_counter++;
                    }

                    // Send on HS CAN (TCM is typically HS CAN)
                    if (g_tcm_can) {
                        g_tcm_can->sendMessage(g_tcm_tx_id, g_tcm_payload, 8);
                    }

                    Serial.printf("[TCM SIM] Sent 0x%03X: %02X %02X %02X %02X %02X %02X %02X %02X\n",
                                  g_tcm_tx_id,
                                  g_tcm_payload[0], g_tcm_payload[1], g_tcm_payload[2], g_tcm_payload[3],
                                  g_tcm_payload[4], g_tcm_payload[5], g_tcm_payload[6], g_tcm_payload[7]);

                    last_send = now;
                }
                vTaskDelay(pdMS_TO_TICKS(10)); // Small delay to prevent hogging CPU
            }

            Serial.println("[TCM SIM] Task stopped");
            vTaskDelete(NULL);
        },
        "TCM_SIM", 4096, NULL, 5, &g_tcm_sim_task, 1
    );

    Serial.println("[TCM SIM] Simulation started");
}

void stopTCMSimulation() {
    if (!g_tcm_sim_running) {
        Serial.println("[TCM SIM] Not running");
        return;
    }

    g_tcm_sim_running = false;

    if (g_tcm_sim_task) {
        vTaskDelay(pdMS_TO_TICKS(100)); // Give task time to exit
    }

    Serial.println("[TCM SIM] Simulation stopped");
}

bool isTCMSimulationRunning() {
    return g_tcm_sim_running;
}