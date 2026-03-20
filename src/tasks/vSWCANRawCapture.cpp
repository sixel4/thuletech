/*
 * vSWCANRawCapture.cpp — Captura RAW de todo el bus SWCAN sin filtros
 * ThuleTech HackTools v5.5
 * 
 * ═══════════════════════════════════════════════════════════════
 *  OBJETIVO: Monitorear TDM real dañado en el bus SWCAN
 * ═══════════════════════════════════════════════════════════════
 *  - Captura TODOS los frames (sin filtros)
 *  - Almacena en buffer circular (últimos 1000 frames)
 *  - Exportable via WebSocket (JSON)
 *  - Timing preciso (timestamp cada frame)
 *  - Detecta patrones repetitivos
 */

#include <Arduino.h>
#include "drivers/SWCAN_Driver.h"
#include "driver/twai.h"
#include "vSWCANRawCapture.h"

// ═══════════════════════════════════════════════════════════════
//  BUFFER CIRCULAR PARA FRAMES
// ═══════════════════════════════════════════════════════════════

#define SWCAN_CAPTURE_BUFFER_SIZE 1000

static SWCANCapturedFrame captureBuffer[SWCAN_CAPTURE_BUFFER_SIZE];
static volatile uint16_t captureIndex = 0;
static volatile uint32_t captureFrameCount = 0;
static volatile bool captureActive = false;
static volatile uint32_t captureStartTime = 0;

// Control de captura
static TaskHandle_t captureTaskHandle = nullptr;
static volatile bool captureTaskRunning = false;
static SWCANDriver* captureSWCANDriver = nullptr;

// ═══════════════════════════════════════════════════════════════
//  TAREA DE CAPTURA (Core 0 — lee desde TWAI sin procesar)
// ═══════════════════════════════════════════════════════════════

void vSWCANRawCaptureTask(void *pvParameters) {
    Serial.println("╔════════════════════════════════════════════════╗");
    Serial.println("║  📡 SWCAN RAW CAPTURE TASK INICIADA (Core 0)  ║");
    Serial.println("║  Buffer: 1000 frames (circular)                ║");
    Serial.println("║  Sin filtros — captura TODO                   ║");
    Serial.println("╚════════════════════════════════════════════════╝");
    
    captureTaskRunning = true;
    captureStartTime = millis();
    
    while (captureTaskRunning) {
        if (captureActive && captureSWCANDriver) {
            // Leer UN frame del bus SWCAN
            uint32_t can_id = 0;
            uint8_t data[8] = {0};
            uint8_t dlc = 0;
            
            if (captureSWCANDriver->readMessage(can_id, data, dlc)) {
                // Guardar en buffer circular
                captureBuffer[captureIndex].timestamp_ms = millis() - captureStartTime;
                captureBuffer[captureIndex].can_id = (uint16_t)(can_id & 0x7FF);
                captureBuffer[captureIndex].dlc = dlc;
                memcpy(captureBuffer[captureIndex].data, data, (dlc > 8) ? 8 : dlc);
                
                // Avanzar índice (circular)
                captureIndex = (captureIndex + 1) % SWCAN_CAPTURE_BUFFER_SIZE;
                captureFrameCount++;
                
                // Log cada frame capturado
                if (captureFrameCount % 10 == 0) {  // Log cada 10 frames para no saturar
                    Serial.printf("[CAP] #%lu @ %lums | ID:0x%03X DLC:%d | %02X %02X %02X %02X %02X %02X %02X %02X\n",
                                 captureFrameCount,
                                 captureBuffer[captureIndex > 0 ? captureIndex - 1 : SWCAN_CAPTURE_BUFFER_SIZE - 1].timestamp_ms,
                                 can_id & 0x7FF,
                                 dlc,
                                 data[0], data[1], data[2], data[3],
                                 data[4], data[5], data[6], data[7]);
                }
            }
        }
        
        // Pequeña pausa para permitir otros tasks
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    
    Serial.println("[CAP] ⏹ SWCAN Capture Task finalizada");
    vTaskDelete(NULL);
}

// ═══════════════════════════════════════════════════════════════
//  API PÚBLICA
// ═══════════════════════════════════════════════════════════════

void startSWCANRawCapture(SWCANDriver* swcan) {
    if (captureTaskHandle != nullptr) {
        Serial.println("[CAP] ⚠️  Captura ya iniciada");
        return;
    }
    
    if (!swcan || !swcan->isInitialized()) {
        Serial.println("[CAP] ❌ SWCAN no inicializado");
        return;
    }
    
    captureActive = false;  // Inicia parada
    captureSWCANDriver = swcan;
    captureFrameCount = 0;
    captureIndex = 0;
    
    BaseType_t result = xTaskCreatePinnedToCore(
        vSWCANRawCaptureTask,
        "SWCAN_RawCapture",
        4096,
        NULL,
        3,  // Prioridad media
        &captureTaskHandle,
        0   // Core 0 (para no interferir con TWAI en Core 1)
    );
    
    if (result == pdPASS) {
        Serial.println("✅ SWCAN Raw Capture Task creada en Core 0");
    } else {
        Serial.println("❌ Error creando Capture Task");
        captureTaskHandle = nullptr;
    }
}

void stopSWCANRawCapture() {
    if (captureTaskHandle == nullptr) {
        Serial.println("[CAP] ⚠️  Captura no está activa");
        return;
    }
    
    captureTaskRunning = false;
    captureActive = false;
    delay(100);
    captureTaskHandle = nullptr;
    
    Serial.printf("[CAP] ⏹ Captura detenida — Total: %lu frames\n", captureFrameCount);
}

void enableSWCANCapture(bool enable) {
    captureActive = enable;
    if (enable) {
        captureStartTime = millis();
        captureFrameCount = 0;
        captureIndex = 0;
        Serial.println("[CAP] ▶ CAPTURA INICIADA — escuchando SWCAN sin filtros...");
    } else {
        Serial.printf("[CAP] ⏸ Captura pausada — %lu frames capturados\n", captureFrameCount);
    }
}

bool isSWCANCaptureRunning() {
    return (captureTaskHandle != nullptr && captureTaskRunning && captureActive);
}

uint32_t getSWCANCaptureFrameCount() {
    return captureFrameCount;
}

// Obtener un frame del buffer (para exportar)
bool getSWCANCaptureFrame(uint16_t index, SWCANCapturedFrame& frame) {
    if (index >= SWCAN_CAPTURE_BUFFER_SIZE) {
        return false;
    }
    frame = captureBuffer[index];
    return true;
}

// Obtener todos los frames capturados recientemente
uint16_t getSWCANCaptureBufferSize() {
    return (captureFrameCount >= SWCAN_CAPTURE_BUFFER_SIZE) 
        ? SWCAN_CAPTURE_BUFFER_SIZE 
        : captureIndex;
}

// Limpiar buffer
void clearSWCANCapture() {
    captureIndex = 0;
    captureFrameCount = 0;
    memset(captureBuffer, 0, sizeof(captureBuffer));
    Serial.println("[CAP] 🧹 Buffer de captura limpiado");
}

// Detectar IDs únicos capturados
void analyzeSWCANCapture() {
    if (captureFrameCount == 0) {
        Serial.println("[CAP] ℹ️  No hay frames capturados aún");
        return;
    }
    
    // Análisis simple: contar ocurrencias por ID
    uint16_t idCount[0x800] = {0};  // Array para contar por ID
    uint16_t uniqueIDs = 0;
    
    uint16_t bufferSize = getSWCANCaptureBufferSize();
    for (uint16_t i = 0; i < bufferSize; i++) {
        uint16_t id = captureBuffer[i].can_id;
        if (id < 0x800) {
            if (idCount[id] == 0) uniqueIDs++;
            idCount[id]++;
        }
    }
    
    Serial.printf("[CAP] 📊 ANÁLISIS: %lu frames totales, %u IDs únicos\n", captureFrameCount, uniqueIDs);
    Serial.println("[CAP] IDs capturados:");
    
    for (uint16_t id = 0; id < 0x800; id++) {
        if (idCount[id] > 0) {
            Serial.printf("      0x%03X: %u frames\n", id, idCount[id]);
        }
    }
}

uint8_t getTDMCurrentStatusByte();  // Forward declaration