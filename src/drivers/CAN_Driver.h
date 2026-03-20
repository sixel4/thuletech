#ifndef CAN_DRIVER_H
#define CAN_DRIVER_H

#include <Arduino.h>
#include <SPI.h>
#include <mcp_can.h>
#include <freertos/semphr.h>

#include "GPIO_CONFIGURATION.h"
#include "core/ICanBus.h"

// ============================================================================
// DRIVER PARA CAN BUS ESTÁNDAR - MCP2515 (500 kbps, OBD pin 6 y 14)
// ============================================================================

// Pines SPI para MCP2515 (definidos en GPIO_CONFIGURATION.h)
#ifndef MOSI_PIN
#define MOSI_PIN GPIO_CAN_MOSI
#endif
#ifndef MISO_PIN
#define MISO_PIN GPIO_CAN_MISO
#endif
#ifndef SCK_PIN
#define SCK_PIN GPIO_CAN_SCK
#endif
#ifndef CS_CAN_PIN
#define CS_CAN_PIN GPIO_CAN_CS
#endif
#ifndef INT_CAN_PIN
#define INT_CAN_PIN GPIO_CAN_INT
#endif

class CANDriver : public ICanBus {
private:
    MCP_CAN* mcp_;
    uint16_t cs_pin_;
    uint16_t int_pin_;
    bool initialized_;
    SemaphoreHandle_t spiMutex_;  // Protege acceso SPI entre cores
    
public:
    CANDriver(uint16_t cs_pin, uint16_t int_pin);
    
    // Inicialización - DEBE TENER ÉXITO O DETENER SISTEMA
    bool begin();
    
    // Lectura de mensajes (ICanBus interface)
    bool readMessage(uint32_t &id, uint8_t *data, uint8_t &len) override;
    
    // Envío de mensajes (ICanBus interface)
    bool sendMessage(uint32_t id, uint8_t *data, uint8_t len) override;
    
    // Status
    void printStatus();
    bool isInitialized() override { return initialized_; }

    // Diagnóstico avanzado
    void runFullDiagnostics();
    uint8_t spiReadRegister(uint8_t addr);
    void spiReset();

    // Tests adicionales
    void testCSPin(uint16_t test_pin);
    void testSPIFrequencies();
    // Prueba específica para cristal 6 MHz (diagnóstico)
    void test6MHzCrystal();

    // Barrido automático de pines CS para diagnóstico rápido
    int runCSPinSweep();
    bool setCsPin(uint16_t new_cs);

    // Pruebas adicionales de señal
    void runMISOTest(uint32_t duration_ms = 500);
    void runMOSILoopbackTest(uint8_t pattern = 0xAA, uint8_t len = 8);

    // Pines inseguros (no tocar durante test)
    static const uint16_t unsafe_pins_[];
    bool isPinUnsafe(uint16_t pin);

    // ── Diagnóstico avanzado v5.5 ──
    struct MCP2515Diag {
        uint8_t canstat;     // 0x0E
        uint8_t canctrl;     // 0x0F
        uint8_t tec;         // 0x1C  Transmit Error Counter
        uint8_t rec;         // 0x1D  Receive Error Counter
        uint8_t eflg;        // 0x2D  Error Flag register
        uint8_t canintf;     // 0x2C  Interrupt Flag register
        uint8_t intPin;      // Estado del pin INT
    };
    MCP2515Diag readDiagRegisters();
    void printDiagRegisters();
    bool selfTest();  // Loopback test: envía frame y verifica echo
    
};

#endif