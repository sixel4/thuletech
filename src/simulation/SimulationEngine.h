/*
 * SimulationEngine.h — Motor de Simulación Modular
 * ThuleTech v8.4
 * 
 * Sistema no-bloqueante de simulación multi-módulo con análisis de frames
 * Soporta: PRNDL, TCM, ABS, ESC, HVAC, TPMS
 */

#pragma once
#include <Arduino.h>
#include <map>
#include <vector>

// ═══════════════════════════════════════════════════════════════════════════
// TIPOS BÁSICOS
// ═══════════════════════════════════════════════════════════════════════════

enum class BusType { CAN_HS = 0, SWCAN = 1, AUTO = 2 };
enum class SimulatorType { PRNDL, TCM, ABS, ESC, HVAC, TPMS, CUSTOM };

struct CANMessage {
    uint32_t id;
    uint8_t data[8];
    uint8_t dlc;
    BusType bus;
    uint32_t timestamp;
};

struct SimulatorConfig {
    SimulatorType type;
    BusType bus;
    uint32_t txId;
    uint32_t rxId;
    uint16_t interval_ms;
    uint16_t duration_ms;  // 0 = indefinido
    bool auto_detect;       // analizar frames para detectar IDs
};

struct PayloadProfile {
    String name;
    uint8_t base[8];
    uint8_t rolling_bytes;  // máscara de bytes que cambian
    uint8_t rolling_increment; // cuánto incrementar en cada ciclo
    bool use_checksum;
    uint8_t checksum_type;  // XOR, CRC, etc
};

// ═══════════════════════════════════════════════════════════════════════════
// CLASE BASE SIMULADOR
// ═══════════════════════════════════════════════════════════════════════════

class Simulator {
public:
    virtual ~Simulator() = default;

    // Configuración
    virtual bool begin(const SimulatorConfig &cfg) = 0;
    virtual void setPayload(const PayloadProfile &profile) = 0;
    virtual void stop() = 0;

    // Control no-bloqueante
    virtual void update() = 0;  // Llamar desde main loop
    virtual bool isRunning() const = 0;

    // Análisis
    virtual void analyzeFrame(const CANMessage &frame) = 0;
    virtual String getStatus() const = 0;
    virtual String getPayloadHex() const = 0;

    // Callbacks - establecer en el simulador
    typedef std::function<void(uint32_t id, uint8_t *data, uint8_t dlc, BusType bus)> SendCallback;
    typedef std::function<void(const String &msg)> LogCallback;

    void setSendCallback(SendCallback cb) { onSend = cb; }
    void setLogCallback(LogCallback cb) { onLog = cb; }

protected:
    SimulatorConfig config;
    PayloadProfile payload;
    uint32_t last_send_ms;
    uint32_t start_time_ms;
    uint32_t frame_count;
    uint8_t rolling_value;

    SendCallback onSend;
    LogCallback onLog;

    void send(uint32_t id, uint8_t *data, uint8_t dlc, BusType bus) {
        if (onSend) onSend(id, data, dlc, bus);
    }

    void log(const String &msg) {
        if (onLog) onLog(msg);
    }

    uint8_t calculateChecksum(uint8_t *data, uint8_t dlc, uint8_t type) {
        uint8_t sum = 0;
        for (int i = 0; i < dlc; i++) {
            if (type == 0) sum ^= data[i];          // XOR
            else if (type == 1) sum += data[i];     // Sum
        }
        return sum;
    }

    void updateRollingBytes(uint8_t *data) {
        for (int i = 0; i < 8; i++) {
            if ((payload.rolling_bytes >> i) & 1) {
                data[i] += payload.rolling_increment;
            }
        }
    }
};

// ═══════════════════════════════════════════════════════════════════════════
// MOTOR CENTRAL
// ═══════════════════════════════════════════════════════════════════════════

class SimulationEngine {
public:
    static SimulationEngine &instance() {
        static SimulationEngine inst;
        return inst;
    }

    // Registro de simuladores
    void registerSimulator(const String &name, Simulator *sim);
    Simulator *getSimulator(const String &name) const;

    // Control maestro
    bool startSimulation(const String &name, const SimulatorConfig &cfg, 
                        const PayloadProfile &payload);
    bool stopSimulation(const String &name);
    void stopAll();

    // Update (llamar desde main loop @ ~100 Hz)
    void update();

    // Frame analysis (retroalimentación)
    void feedFrame(const CANMessage &frame);

    // Estado global
    String getRunningSimulators() const;
    String getStatus(const String &name) const;

    // Config dinámica
    void setPayload(const String &name, const PayloadProfile &profile);

    // Callbacks globales
    typedef std::function<void(uint32_t id, const uint8_t *data, uint8_t dlc, BusType bus)> SendCallback;
    typedef std::function<void(const String &msg)> LogCallback;
    typedef std::function<void(const CANMessage &)> FrameRxCallback;

    void setSendCallback(SendCallback cb) { send_callback = cb; }
    void setLogCallback(LogCallback cb) { log_callback = cb; }
    void setFrameRxCallback(FrameRxCallback cb) { frame_rx_callback = cb; }

    void notifySend(uint32_t id, const uint8_t *data, uint8_t dlc, BusType bus) {
        if (send_callback) send_callback(id, data, dlc, bus);
    }

    void notifyLog(const String &msg) {
        if (log_callback) log_callback(msg);
    }

private:
    SimulationEngine() {}

    std::map<String, Simulator *> simulators;
    std::vector<String> active;
    SendCallback send_callback;
    LogCallback log_callback;
    FrameRxCallback frame_rx_callback;
};

// ═══════════════════════════════════════════════════════════════════════════
// SIMULADORES ESPECÍFICOS (Headers)
// ═══════════════════════════════════════════════════════════════════════════

class PRNDLSimulator : public Simulator {
public:
    bool begin(const SimulatorConfig &cfg) override;
    void setPayload(const PayloadProfile &profile) override;
    void stop() override;
    void update() override;
    bool isRunning() const override;
    void analyzeFrame(const CANMessage &frame) override;
    String getStatus() const override;
    String getPayloadHex() const override;

private:
    uint8_t current_payload[8];
    bool running = false;
    int detected_tx_id = -1;
    int detected_rx_id = -1;
    uint32_t last_analysis_ms = 0;

    void detectPRNDLFrame(const CANMessage &frame);
    void calculatePayloadForGear(int gear, uint8_t *out);
};

class TCMSimulator : public Simulator {
public:
    bool begin(const SimulatorConfig &cfg) override;
    void setPayload(const PayloadProfile &profile) override;
    void stop() override;
    void update() override;
    bool isRunning() const override;
    void analyzeFrame(const CANMessage &frame) override;
    String getStatus() const override;
    String getPayloadHex() const override;

private:
    uint8_t current_payload[8];
    bool running = false;
    uint16_t rpm = 1000;
    uint16_t speed = 0;
    uint8_t gear = 0;
    int detected_tx_id = -1;

    void simulateActiveGear();
    void simulateRPMResponse();
};

class ABSSimulator : public Simulator {
public:
    bool begin(const SimulatorConfig &cfg) override;
    void setPayload(const PayloadProfile &profile) override;
    void stop() override;
    void update() override;
    bool isRunning() const override;
    void analyzeFrame(const CANMessage &frame) override;
    String getStatus() const override;
    String getPayloadHex() const override;

private:
    uint8_t current_payload[8];
    bool running = false;
    bool simulating_brake = false;
    uint8_t wheel_slip = 0;
    int detected_tx_id = -1;

    void simulateWheelSlip();
    void simulateABSActivity();
};

class ESCSimulator : public Simulator {
public:
    bool begin(const SimulatorConfig &cfg) override;
    void setPayload(const PayloadProfile &profile) override;
    void stop() override;
    void update() override;
    bool isRunning() const override;
    void analyzeFrame(const CANMessage &frame) override;
    String getStatus() const override;
    String getPayloadHex() const override;

private:
    uint8_t current_payload[8];
    bool running = false;
    bool active = false;
    uint8_t yaw_rate = 0;
    int detected_tx_id = -1;

    void simulateYawControl();
};

class HVACSimulator : public Simulator {
public:
    bool begin(const SimulatorConfig &cfg) override;
    void setPayload(const PayloadProfile &profile) override;
    void stop() override;
    void update() override;
    bool isRunning() const override;
    void analyzeFrame(const CANMessage &frame) override;
    String getStatus() const override;
    String getPayloadHex() const override;

private:
    uint8_t current_payload[8];
    bool running = false;
    uint8_t temp_target = 21;
    uint8_t compressor_active = 0;
    int detected_tx_id = -1;

    void simulateCompressor();
    void simulateTemperature();
};

class TPMSSimulator : public Simulator {
public:
    bool begin(const SimulatorConfig &cfg) override;
    void setPayload(const PayloadProfile &profile) override;
    void stop() override;
    void update() override;
    bool isRunning() const override;
    void analyzeFrame(const CANMessage &frame) override;
    String getStatus() const override;
    String getPayloadHex() const override;

private:
    uint8_t current_payload[8];
    bool running = false;
    uint16_t pressure[4] = {32, 32, 32, 32};  // PSI
    uint8_t temp_sensor[4] = {25, 25, 25, 25};  // Celsius
    int detected_tx_id = -1;

    void simulatePressureVariation();
    void simulateSensorNoise();
};

// ═══════════════════════════════════════════════════════════════════════════
// SIMULADOR HEALTHY VEHICLE (Limpiar Tablero / Dashboard Cleanup)
// ═══════════════════════════════════════════════════════════════════════════

struct HealthyVehicleMessage {
    uint32_t id;
    uint8_t data[8];
    uint16_t interval_ms;
    uint32_t last_send_ms;
    String description;
};

class HealthyVehicleSimulator : public Simulator {
public:
    bool begin(const SimulatorConfig &cfg) override;
    void setPayload(const PayloadProfile &profile) override;
    void stop() override;
    void update() override;
    bool isRunning() const override;
    void analyzeFrame(const CANMessage &frame) override;
    String getStatus() const override;
    String getPayloadHex() const override;
    
    // Configuración específica para vehículos "sanos"
    void addHealthyMessage(uint32_t id, const uint8_t *data, uint16_t interval_ms, const String &desc);
    void clearMessages();
    String getMessageSummary() const;
    
    // ═══════════════════════════════════════════════════════════════════════════
    // DIFFERENTIAL SCAN - Investigación de bytes para limpiar testigos
    // ═══════════════════════════════════════════════════════════════════════════
    
    // Iniciar scan diferencial: variar un byte específico de 0-255
    void startDifferentialScan(uint32_t targetId, uint8_t targetByte, uint16_t delayMs = 1000);
    
    // Detener scan diferencial
    void stopDifferentialScan();
    
    // Obtener estado del scan
    bool isDifferentialScanRunning() const { return diffScanActive_; }
    
    // Obtener próximo valor de byte para scan
    uint8_t getDifferentialScanValue() const { return diffScanCurrentValue_; }

private:
    std::vector<HealthyVehicleMessage> messages;
    bool running = false;
    uint32_t frame_count = 0;
    uint32_t messages_sent = 0;
    uint8_t rolling_counter = 0;  // Algunos mensajes esperan un contador en el byte 7
    
    // Differential Scan state
    bool diffScanActive_ = false;
    uint32_t diffScanTargetId_ = 0;
    uint8_t diffScanTargetByte_ = 0;
    uint8_t diffScanCurrentValue_ = 0;
    uint32_t diffScanLastChangeMs_ = 0;
    uint16_t diffScanDelayMs_ = 1000;  // Delay entre cambios de byte
    uint8_t diffScanOriginalValue_ = 0;  // Guardar valor original
};
