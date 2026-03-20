/*
 * BusQueue.h — Capa 1: El Vigilante
 * ThuleTech HackTools v4.0 — Ideología Saiyajin
 *
 * Solo mueve bytes entre el bus (CAN/SWCAN) y un Queue de FreeRTOS.
 * NO analiza, NO interpreta. Solo captura y entrega.
 *
 * Tarea dedicada en Core 0 para captura continua sin bloquear
 * el loop() principal (Core 1).
 *
 * Diagrama:
 *   [MCP2515] ──SPI──►  ┌──────────┐     xQueue      ┌──────────┐
 *   [TJA1054] ──UART──► │ Vigilante│ ──BusFrame──►    │ Cerebro  │
 *                        └──────────┘                  └──────────┘
 *                          Core 0                         Core 1
 */
#ifndef BUS_QUEUE_H
#define BUS_QUEUE_H

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include "core/WatchdogManager.h"

// ─── Estructura: Un frame del bus ──────────────────────────────────────────
struct BusFrame {
    uint32_t id;           // CAN Arbitration ID
    uint8_t  data[8];      // Payload
    uint8_t  dlc;          // Data Length Code
    uint8_t  bus;          // 0=CAN, 1=SWCAN
    uint32_t timestamp;    // millis() al momento de captura
};

// Include drivers
#include "drivers/CAN_Driver.h"
#include "drivers/SWCAN_Driver.h"

// ═══════════════════════════════════════════════════════════════════════════
//  BusQueue — El Vigilante
// ═══════════════════════════════════════════════════════════════════════════
class BusQueue {
public:
    BusQueue() {}

    // ── Inicializar con los drivers de hardware ──
    bool begin(CANDriver* can, SWCANDriver* swcan, uint16_t queueDepth = 128) {
        can_   = can;
        swcan_ = swcan;

        // Contadores por bus
        canFrames_ = 0;
        swcanFrames_ = 0;
        firstSwcanLogged_ = false;

        // Crear la cola en PSRAM si está disponible, sino en RAM normal
        queue_ = xQueueCreate(queueDepth, sizeof(BusFrame));
        if (!queue_) {
            Serial.println("[VIGILANTE] ERROR: No se pudo crear Queue");
            return false;
        }

        running_ = false;
        totalFrames_ = 0;
        droppedFrames_ = 0;
        Serial.printf("[VIGILANTE] Queue creado (%d slots)\n", queueDepth);
        return true;
    }

    // ── Arrancar tarea de captura en Core 0 ──
    bool startCapture(uint8_t core = 0, uint16_t stackSize = 8192) {
        if (running_) return true;  // Ya corriendo
        if (!queue_) return false;

        running_ = true;
        BaseType_t r = xTaskCreatePinnedToCore(
            captureTaskStatic,       // Función de la tarea
            "Vigilante",             // Nombre
            stackSize,               // Stack
            this,                    // Parámetro (this)
            2,                       // Prioridad (alta)
            &taskHandle_,            // Handle
            core                     // Core (0 = dedicado)
        );

        if (r != pdPASS) {
            running_ = false;
            Serial.println("[VIGILANTE] ERROR: No se pudo crear tarea");
            return false;
        }

        Serial.printf("[VIGILANTE] Captura activa en Core %d\n", core);
        return true;
    }

    // ── Detener captura ──
    void stopCapture() {
        running_ = false;
        if (taskHandle_) {
            vTaskDelay(pdMS_TO_TICKS(50));  // Esperar que termine el ciclo
            taskHandle_ = nullptr;
        }
        Serial.println("[VIGILANTE] Captura detenida");
    }

    // ── Pausar/Reanudar captura (para operaciones diagnósticas) ──
    // Pausa la lectura CAN sin destruir la tarea — permite que OBD/UDS/IsoTP
    // lean respuestas directamente sin competencia.
    void pause() {
        if (!paused_) {
            paused_ = true;
            vTaskDelay(pdMS_TO_TICKS(10));  // Esperar que termine el ciclo actual
        }
    }

    void resume() {
        paused_ = false;
    }

    bool isPaused() const { return paused_; }

    // ── Leer un frame de la cola (usado por Cerebro en Core 1) ──
    // Retorna true si había un frame disponible
    bool receive(BusFrame& frame, uint32_t waitMs = 0) {
        if (!queue_) return false;
        TickType_t ticks = (waitMs > 0) ? pdMS_TO_TICKS(waitMs) : 0;
        return xQueueReceive(queue_, &frame, ticks) == pdTRUE;
    }

    // ── Leer TODOS los frames disponibles (burst) ──
    uint16_t receiveBurst(BusFrame* buffer, uint16_t maxFrames) {
        if (!queue_) return 0;
        uint16_t count = 0;
        while (count < maxFrames) {
            if (xQueueReceive(queue_, &buffer[count], 0) != pdTRUE) break;
            count++;
        }
        return count;
    }

    // ── Estadísticas ──
    uint32_t getTotalFrames() const { return totalFrames_; }
    uint32_t getDroppedFrames() const { return droppedFrames_; }
    uint32_t getCanFrames() const { return canFrames_; }
    uint32_t getSwcanFrames() const { return swcanFrames_; }
    uint16_t getPending() const { return queue_ ? uxQueueMessagesWaiting(queue_) : 0; }    uint32_t getStackHighWater() const { return stackHighWater_; }    bool     isRunning() const { return running_; }

    // ── Permitir push manual (para UDS responses, testing, etc.) ──
    bool pushManual(uint32_t id, uint8_t* data, uint8_t dlc, uint8_t bus) {
        if (!queue_) return false;
        BusFrame f;
        f.id = id;
        f.dlc = dlc;
        f.bus = bus;
        f.timestamp = millis();
        memcpy(f.data, data, min(dlc, (uint8_t)8));
        return xQueueSend(queue_, &f, 0) == pdTRUE;
    }

    // ── Limpiar cola ──
    void flush() {
        if (queue_) xQueueReset(queue_);
    }

private:
    QueueHandle_t queue_    = nullptr;
    TaskHandle_t  taskHandle_ = nullptr;
    CANDriver*    can_      = nullptr;
    SWCANDriver*  swcan_    = nullptr;
    volatile bool running_  = false;
    volatile bool paused_   = false;
    volatile uint32_t totalFrames_   = 0;
    volatile uint32_t droppedFrames_ = 0;
    volatile uint32_t canFrames_     = 0;
    volatile uint32_t swcanFrames_   = 0;
    volatile bool firstSwcanLogged_  = false;

    // ── Tarea estática (wrapper para método de instancia) ──
    static void captureTaskStatic(void* param) {
        BusQueue* self = static_cast<BusQueue*>(param);
        self->captureLoop();
        vTaskDelete(nullptr);
    }

    // ── Stack monitor ──
    volatile uint32_t stackHighWater_ = 0;
    volatile uint32_t spiFailCount_   = 0;
    static constexpr uint32_t SPI_FAIL_THRESHOLD = 200; // reinit MCP2515 tras N fallos

    // ── Loop principal de captura ──
    void captureLoop() {
        // Suscribir esta tarea al WDT (Core 0)
        WatchdogManager::subscribe();

        BusFrame frame;
        uint32_t lastWdtFeed = 0;
        uint32_t lastStackCheck = 0;
        uint32_t canReadAttempts = 0;
        while (running_) {
            // ── WDT feed cada 2s ──
            uint32_t now = millis();
            if (now - lastWdtFeed > 2000) {
                WatchdogManager::feedTask();
                lastWdtFeed = now;
            }

            // ── Stack high-water mark cada 30s ──
            if (now - lastStackCheck > 30000) {
                lastStackCheck = now;
                stackHighWater_ = uxTaskGetStackHighWaterMark(nullptr);
                if (stackHighWater_ < 512) {
                    Serial.printf("[VIGILANTE] ⚠️ Stack bajo: %lu bytes libres\n", stackHighWater_);
                }
            }

            // ── Modo pausa: ceder CPU sin consumir frames ──
            if (paused_) {
                vTaskDelay(pdMS_TO_TICKS(5));
                continue;
            }

            bool gotFrame = false;

            // ── CAN (MCP2515 via SPI) ──
            if (can_ && can_->isInitialized()) {
                uint32_t id; uint8_t data[8]; uint8_t len;
                canReadAttempts = 0;
                while (can_->readMessage(id, data, len) && canReadAttempts++ < 16) {
                    frame.id = id;
                    frame.dlc = len;
                    frame.bus = 0;  // CAN
                    frame.timestamp = millis();
                    memcpy(frame.data, data, min(len, (uint8_t)8));

                    if (xQueueSend(queue_, &frame, 0) != pdTRUE) {
                        droppedFrames_++;
                    }
                    totalFrames_++;
                    canFrames_++;
                    gotFrame = true;
                }
            }

            // ── SWCAN (TJA1054T via TWAI 33.3kbps) ──
            if (swcan_ && swcan_->isInitialized()) {
                uint32_t id; uint8_t data[8]; uint8_t len;
                while (swcan_->readMessage(id, data, len)) {
                    frame.id = id;
                    frame.dlc = len;
                    frame.bus = 1;  // SWCAN
                    frame.timestamp = millis();
                    memcpy(frame.data, data, min(len, (uint8_t)8));

                    if (xQueueSend(queue_, &frame, 0) != pdTRUE) {
                        droppedFrames_++;
                    }
                    totalFrames_++;
                    swcanFrames_++;
                    gotFrame = true;

                    // Log primer frame SWCAN recibido (confirma HW RX ok)
                    if (!firstSwcanLogged_) {
                        firstSwcanLogged_ = true;
                        Serial.printf("[VIGILANTE] ★ PRIMER SWCAN RX! ID:0x%03lX DLC:%d Data:",
                                      (unsigned long)id, len);
                        for (int i = 0; i < len; i++) Serial.printf(" %02X", data[i]);
                        Serial.println();
                    }
                }
            }

            // Yield si no hubo frames para no saturar CPU
            if (!gotFrame) {
                vTaskDelay(pdMS_TO_TICKS(1));
            }
        }
        WatchdogManager::unsubscribe();  // Limpiar WDT al salir
    }
};

#endif
