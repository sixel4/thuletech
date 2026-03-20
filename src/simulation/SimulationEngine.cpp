/*
 * SimulationEngine.cpp — Implementación del Motor de Simulación
 */

#include "SimulationEngine.h"

// ═══════════════════════════════════════════════════════════════════════════
// SIMULADOR PRNDL (Selector de Cambios)
// ═══════════════════════════════════════════════════════════════════════════

bool PRNDLSimulator::begin(const SimulatorConfig &cfg) {
    config = cfg;
    running = true;
    last_send_ms = millis();
    frame_count = 0;
    rolling_value = 0;
    memcpy(current_payload, payload.base, 8);
    
    log("[PRNDL] Simulador iniciado - Bus: " + String(cfg.bus == BusType::SWCAN ? "SWCAN" : "CAN"));
    return true;
}

void PRNDLSimulator::setPayload(const PayloadProfile &profile) {
    payload = profile;
    memcpy(current_payload, profile.base, 8);
}

void PRNDLSimulator::stop() {
    running = false;
    log("[PRNDL] Simulador detenido");
}

void PRNDLSimulator::update() {
    if (!running) return;
    
    uint32_t now = millis();
    if (now - last_send_ms < config.interval_ms) return;
    
    last_send_ms = now;
    
    // Aplicar rolling bytes si está configurado
    if (payload.rolling_bytes) {
        updateRollingBytes(current_payload);
    }
    
    // Calcular checksum si se requiere
    if (payload.use_checksum) {
        current_payload[7] = calculateChecksum(current_payload, 7, payload.checksum_type);
    }
    
    // Enviar frame
    send(config.txId, current_payload, 8, config.bus);
    frame_count++;
    
    // Verificar duración
    if (config.duration_ms > 0) {
        if (millis() - start_time_ms > config.duration_ms) {
            running = false;
        }
    }
}

bool PRNDLSimulator::isRunning() const {
    return running;
}

void PRNDLSimulator::analyzeFrame(const CANMessage &frame) {
    if (!config.auto_detect) return;
    
    // Si vemos patrones de PRNDL, detectar el ID
    // PRNDL típicamente es 0x200-0x300 en CAN HS
    if (frame.bus == BusType::CAN_HS && frame.id >= 0x200 && frame.id <= 0x300) {
        if (detected_tx_id == -1) {
            detected_tx_id = frame.id;
            log("[PRNDL] ID detectado: 0x" + String(frame.id, HEX));
        }
    }
}

String PRNDLSimulator::getStatus() const {
    return "{\"type\":\"prndl_status\",\"running\":" + String(running ? "true" : "false") +
           ",\"frames\":" + String(frame_count) + ",\"payload\":\"" + getPayloadHex() + "\"}";
}

String PRNDLSimulator::getPayloadHex() const {
    String hex;
    for (int i = 0; i < 8; i++) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02X", current_payload[i]);
        hex += buf;
    }
    return hex;
}

void PRNDLSimulator::detectPRNDLFrame(const CANMessage &frame) {
    // Lógica para detectar cuál es la posición basada en análisis
}

void PRNDLSimulator::calculatePayloadForGear(int gear, uint8_t *out) {
    // gear: -1=R, 0=P, 1=N, 2=D, 3=3, 4=2, 5=1, 6=S
}

// ═══════════════════════════════════════════════════════════════════════════
// SIMULADOR TCM (Transmission Control Module)
// ═══════════════════════════════════════════════════════════════════════════

bool TCMSimulator::begin(const SimulatorConfig &cfg) {
    config = cfg;
    running = true;
    last_send_ms = millis();
    frame_count = 0;
    rolling_value = 0;
    memcpy(current_payload, payload.base, 8);
    
    // TCM típicamente transmite en 0x1F0, 0x4E1, etc
    rpm = 1000;
    speed = 0;
    gear = 2;  // D
    
    log("[TCM] Simulador iniciado - TX:0x" + String(cfg.txId, HEX) + " RX:0x" + String(cfg.rxId, HEX));
    return true;
}

void TCMSimulator::setPayload(const PayloadProfile &profile) {
    payload = profile;
    memcpy(current_payload, profile.base, 8);
}

void TCMSimulator::stop() {
    running = false;
    log("[TCM] Simulador detenido");
}

void TCMSimulator::update() {
    if (!running) return;
    
    uint32_t now = millis();
    if (now - last_send_ms < config.interval_ms) return;
    
    last_send_ms = now;
    
    // Simular variaciones realistas
    simulateActiveGear();
    simulateRPMResponse();
    
    // Actualizar payload con valores simulados
    current_payload[0] = (rpm >> 8) & 0xFF;      // RPM high byte
    current_payload[1] = rpm & 0xFF;              // RPM low byte
    current_payload[2] = speed & 0xFF;            // Speed
    current_payload[3] = (gear << 4) | 0x0F;     // Gear encoded
    
    if (payload.rolling_bytes) {
        updateRollingBytes(current_payload);
    }
    
    if (payload.use_checksum) {
        current_payload[7] = calculateChecksum(current_payload, 7, payload.checksum_type);
    }
    
    send(config.txId, current_payload, 8, config.bus);
    frame_count++;
    
    if (config.duration_ms > 0) {
        if (millis() - start_time_ms > config.duration_ms) {
            running = false;
        }
    }
}

bool TCMSimulator::isRunning() const {
    return running;
}

void TCMSimulator::analyzeFrame(const CANMessage &frame) {
    if (!config.auto_detect) return;
    
    // TCM IDs típicos
    if ((frame.id == 0x1F0 || frame.id == 0x4E1 || frame.id == 0x1A1) && frame.dlc >= 4) {
        detected_tx_id = frame.id;
        // Extraer RPM del payload
        rpm = (frame.data[0] << 8) | frame.data[1];
        speed = frame.data[2];
    }
}

String TCMSimulator::getStatus() const {
    return "{\"type\":\"tcm_status\",\"running\":" + String(running ? "true" : "false") +
           ",\"rpm\":" + String(rpm) + ",\"speed\":" + String(speed) + ",\"gear\":" + String(gear) +
           ",\"frames\":" + String(frame_count) + "}";
}

String TCMSimulator::getPayloadHex() const {
    String hex;
    for (int i = 0; i < 8; i++) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02X", current_payload[i]);
        hex += buf;
    }
    return hex;
}

void TCMSimulator::simulateActiveGear() {
    // Simular cambios de marcha suave
    static uint32_t last_gear_change = 0;
    if (millis() - last_gear_change > 2000) {
        if (gear < 4) gear++;  // Simular subida de marchas
        last_gear_change = millis();
    }
}

void TCMSimulator::simulateRPMResponse() {
    // RPM sigue patrón realista
    if (rpm < 2000) rpm += 50;
    else if (rpm > 3000) rpm -= 30;
}

// ═══════════════════════════════════════════════════════════════════════════
// SIMULADOR ABS
// ═══════════════════════════════════════════════════════════════════════════

bool ABSSimulator::begin(const SimulatorConfig &cfg) {
    config = cfg;
    running = true;
    last_send_ms = millis();
    frame_count = 0;
    memcpy(current_payload, payload.base, 8);
    
    log("[ABS] Simulador iniciado - TX:0x" + String(cfg.txId, HEX));
    return true;
}

void ABSSimulator::setPayload(const PayloadProfile &profile) {
    payload = profile;
    memcpy(current_payload, profile.base, 8);
}

void ABSSimulator::stop() {
    running = false;
    log("[ABS] Simulador detenido");
}

void ABSSimulator::update() {
    if (!running) return;
    
    uint32_t now = millis();
    if (now - last_send_ms < config.interval_ms) return;
    
    last_send_ms = now;
    
    simulateABSActivity();
    
    // Codificar estado en payload
    current_payload[0] = wheel_slip;
    current_payload[1] = simulating_brake ? 0xFF : 0x00;
    
    if (payload.use_checksum) {
        current_payload[7] = calculateChecksum(current_payload, 7, payload.checksum_type);
    }
    
    send(config.txId, current_payload, 8, config.bus);
    frame_count++;
    
    if (config.duration_ms > 0) {
        if (millis() - start_time_ms > config.duration_ms) {
            running = false;
        }
    }
}

bool ABSSimulator::isRunning() const {
    return running;
}

void ABSSimulator::analyzeFrame(const CANMessage &frame) {
    // ABS detectable por IDs como 0x1F0, 0x105, etc
    if (frame.id == 0x1F0 || frame.id == 0x105) {
        detected_tx_id = frame.id;
    }
}

String ABSSimulator::getStatus() const {
    return "{\"type\":\"abs_status\",\"running\":" + String(running ? "true" : "false") +
           ",\"wheel_slip\":" + String(wheel_slip) + ",\"active\":" + String(simulating_brake ? "true" : "false") +
           ",\"frames\":" + String(frame_count) + "}";
}

String ABSSimulator::getPayloadHex() const {
    String hex;
    for (int i = 0; i < 8; i++) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02X", current_payload[i]);
        hex += buf;
    }
    return hex;
}

void ABSSimulator::simulateWheelSlip() {
    static uint32_t last_slip = 0;
    if (millis() - last_slip > 100) {
        wheel_slip = random(0, 30);  // 0-30% de deslizamiento
        last_slip = millis();
    }
}

void ABSSimulator::simulateABSActivity() {
    static uint32_t brake_time = 0;
    static bool braking = false;
    
    if (millis() - brake_time > 4000) {
        braking = !braking;
        brake_time = millis();
        simulating_brake = braking;
    }
    
    if (simulating_brake) {
        simulateWheelSlip();
    } else {
        wheel_slip = 0;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// SIMULADOR ESC (Electronic Stability Control)
// ═══════════════════════════════════════════════════════════════════════════

bool ESCSimulator::begin(const SimulatorConfig &cfg) {
    config = cfg;
    running = true;
    last_send_ms = millis();
    frame_count = 0;
    memcpy(current_payload, payload.base, 8);
    
    log("[ESC] Simulador iniciado");
    return true;
}

void ESCSimulator::setPayload(const PayloadProfile &profile) {
    payload = profile;
    memcpy(current_payload, profile.base, 8);
}

void ESCSimulator::stop() {
    running = false;
    log("[ESC] Simulador detenido");
}

void ESCSimulator::update() {
    if (!running) return;
    
    uint32_t now = millis();
    if (now - last_send_ms < config.interval_ms) return;
    
    last_send_ms = now;
    
    simulateYawControl();
    
    current_payload[0] = yaw_rate;
    current_payload[1] = active ? 0x01 : 0x00;
    
    if (payload.use_checksum) {
        current_payload[7] = calculateChecksum(current_payload, 7, payload.checksum_type);
    }
    
    send(config.txId, current_payload, 8, config.bus);
    frame_count++;
    
    if (config.duration_ms > 0) {
        if (millis() - start_time_ms > config.duration_ms) {
            running = false;
        }
    }
}

bool ESCSimulator::isRunning() const {
    return running;
}

void ESCSimulator::analyzeFrame(const CANMessage &frame) {
    if ((frame.id >= 0x200 && frame.id <= 0x210) && frame.dlc >= 3) {
        detected_tx_id = frame.id;
    }
}

String ESCSimulator::getStatus() const {
    return "{\"type\":\"esc_status\",\"running\":" + String(running ? "true" : "false") +
           ",\"yaw_rate\":" + String(yaw_rate) + ",\"active\":" + String(active ? "true" : "false") +
           ",\"frames\":" + String(frame_count) + "}";
}

String ESCSimulator::getPayloadHex() const {
    String hex;
    for (int i = 0; i < 8; i++) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02X", current_payload[i]);
        hex += buf;
    }
    return hex;
}

void ESCSimulator::simulateYawControl() {
    static uint32_t last_event = 0;
    if (millis() - last_event > 3000) {
        active = !active;
        last_event = millis();
    }
    
    if (active) {
        yaw_rate = random(-30, 31);
    } else {
        yaw_rate = 0;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// SIMULADOR HVAC (Aire Acondicionado)
// ═══════════════════════════════════════════════════════════════════════════

bool HVACSimulator::begin(const SimulatorConfig &cfg) {
    config = cfg;
    running = true;
    last_send_ms = millis();
    frame_count = 0;
    temp_target = 21;
    compressor_active = 0;
    memcpy(current_payload, payload.base, 8);
    
    log("[HVAC] Simulador iniciado");
    return true;
}

void HVACSimulator::setPayload(const PayloadProfile &profile) {
    payload = profile;
    memcpy(current_payload, profile.base, 8);
}

void HVACSimulator::stop() {
    running = false;
    log("[HVAC] Simulador detenido");
}

void HVACSimulator::update() {
    if (!running) return;
    
    uint32_t now = millis();
    if (now - last_send_ms < config.interval_ms) return;
    
    last_send_ms = now;
    
    simulateCompressor();
    simulateTemperature();
    
    current_payload[0] = temp_target;
    current_payload[1] = compressor_active;
    
    if (payload.use_checksum) {
        current_payload[7] = calculateChecksum(current_payload, 7, payload.checksum_type);
    }
    
    send(config.txId, current_payload, 8, config.bus);
    frame_count++;
    
    if (config.duration_ms > 0) {
        if (millis() - start_time_ms > config.duration_ms) {
            running = false;
        }
    }
}

bool HVACSimulator::isRunning() const {
    return running;
}

void HVACSimulator::analyzeFrame(const CANMessage &frame) {
    // HVAC típicamente en SWCAN, IDs 0x24x
    if (frame.bus == BusType::SWCAN && frame.id >= 0x240 && frame.id < 0x250) {
        detected_tx_id = frame.id;
    }
}

String HVACSimulator::getStatus() const {
    return "{\"type\":\"hvac_status\",\"running\":" + String(running ? "true" : "false") +
           ",\"temp_target\":" + String(temp_target) + ",\"compressor\":" + String(compressor_active ? "true" : "false") +
           ",\"frames\":" + String(frame_count) + "}";
}

String HVACSimulator::getPayloadHex() const {
    String hex;
    for (int i = 0; i < 8; i++) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02X", current_payload[i]);
        hex += buf;
    }
    return hex;
}

void HVACSimulator::simulateCompressor() {
    static uint32_t last_toggle = 0;
    if (millis() - last_toggle > 5000) {
        compressor_active = !compressor_active;
        last_toggle = millis();
    }
}

void HVACSimulator::simulateTemperature() {
    // Temperatura fluctúa ligeramente
    if (random(100) > 90) {
        if (temp_target < 30) temp_target++;
        else temp_target--;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// SIMULADOR TPMS (Tire Pressure Monitoring System)
// ═══════════════════════════════════════════════════════════════════════════

bool TPMSSimulator::begin(const SimulatorConfig &cfg) {
    config = cfg;
    running = true;
    last_send_ms = millis();
    frame_count = 0;
    memcpy(current_payload, payload.base, 8);
    
    // Presiones realistas
    pressure[0] = 32 + random(-2, 3);
    pressure[1] = 32 + random(-2, 3);
    pressure[2] = 32 + random(-2, 3);
    pressure[3] = 32 + random(-2, 3);
    
    log("[TPMS] Simulador iniciado");
    return true;
}

void TPMSSimulator::setPayload(const PayloadProfile &profile) {
    payload = profile;
    memcpy(current_payload, profile.base, 8);
}

void TPMSSimulator::stop() {
    running = false;
    log("[TPMS] Simulador detenido");
}

void TPMSSimulator::update() {
    if (!running) return;
    
    uint32_t now = millis();
    if (now - last_send_ms < config.interval_ms) return;
    
    last_send_ms = now;
    
    simulatePressureVariation();
    simulateSensorNoise();
    
    // Cada frame contiene dos neumáticos (alternancia)
    static uint8_t wheel_pair = 0;
    int wheel1 = wheel_pair * 2;
    int wheel2 = wheel1 + 1;
    
    current_payload[0] = pressure[wheel1];
    current_payload[1] = temp_sensor[wheel1];
    current_payload[2] = pressure[wheel2];
    current_payload[3] = temp_sensor[wheel2];
    current_payload[4] = wheel_pair;
    
    if (payload.use_checksum) {
        current_payload[7] = calculateChecksum(current_payload, 7, payload.checksum_type);
    }
    
    send(config.txId, current_payload, 8, config.bus);
    frame_count++;
    
    wheel_pair = (wheel_pair + 1) % 2;
    
    if (config.duration_ms > 0) {
        if (millis() - start_time_ms > config.duration_ms) {
            running = false;
        }
    }
}

bool TPMSSimulator::isRunning() const {
    return running;
}

void TPMSSimulator::analyzeFrame(const CANMessage &frame) {
    // TPMS generalmente en 0x2xx range
    if (frame.id >= 0x200 && frame.id <= 0x300 && frame.dlc >= 5) {
        detected_tx_id = frame.id;
    }
}

String TPMSSimulator::getStatus() const {
    return "{\"type\":\"tpms_status\",\"running\":" + String(running ? "true" : "false") +
           ",\"pressure\":[" + String(pressure[0]) + "," + String(pressure[1]) + "," + 
           String(pressure[2]) + "," + String(pressure[3]) + "],\"frames\":" + String(frame_count) + "}";
}

String TPMSSimulator::getPayloadHex() const {
    String hex;
    for (int i = 0; i < 8; i++) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02X", current_payload[i]);
        hex += buf;
    }
    return hex;
}

void TPMSSimulator::simulatePressureVariation() {
    static uint32_t last_var = 0;
    if (millis() - last_var > 2000) {
        for (int i = 0; i < 4; i++) {
            if (random(100) > 70) {
                pressure[i] += random(-1, 2);
                if (pressure[i] < 28) pressure[i] = 28;
                if (pressure[i] > 36) pressure[i] = 36;
            }
        }
        last_var = millis();
    }
}

void TPMSSimulator::simulateSensorNoise() {
    static uint32_t last_noise = 0;
    if (millis() - last_noise > 3000) {
        for (int i = 0; i < 4; i++) {
            temp_sensor[i] = 20 + random(0, 20);  // 20-40°C
        }
        last_noise = millis();
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// MOTOR CENTRAL - SIMULATIONENGINE
// ═══════════════════════════════════════════════════════════════════════════

void SimulationEngine::registerSimulator(const String &name, Simulator *sim) {
    if (!sim) return;
    
    // Registrar el simulador
    simulators[name] = sim;
    
    // Asignar los callbacks del engine al simulador
    sim->setSendCallback([this](uint32_t id, uint8_t *data, uint8_t dlc, BusType bus) {
        notifySend(id, data, dlc, bus);
    });
    
    sim->setLogCallback([this](const String &msg) {
        notifyLog(msg);
    });
}

Simulator *SimulationEngine::getSimulator(const String &name) const {
    auto it = simulators.find(name);
    return (it != simulators.end()) ? it->second : nullptr;
}

bool SimulationEngine::startSimulation(const String &name, const SimulatorConfig &cfg,
                                       const PayloadProfile &payload) {
    auto sim = getSimulator(name);
    if (!sim) return false;
    
    sim->setPayload(payload);
    if (!sim->begin(cfg)) return false;
    
    active.push_back(name);
    return true;
}

bool SimulationEngine::stopSimulation(const String &name) {
    auto sim = getSimulator(name);
    if (!sim) return false;
    
    sim->stop();
    
    auto it = std::find(active.begin(), active.end(), name);
    if (it != active.end()) {
        active.erase(it);
    }
    
    return true;
}

void SimulationEngine::stopAll() {
    for (const auto &name : active) {
        auto sim = getSimulator(name);
        if (sim) sim->stop();
    }
    active.clear();
}

void SimulationEngine::update() {
    for (const auto &name : active) {
        auto sim = getSimulator(name);
        if (sim) sim->update();
    }
}

void SimulationEngine::feedFrame(const CANMessage &frame) {
    for (const auto &name : active) {
        auto sim = getSimulator(name);
        if (sim) sim->analyzeFrame(frame);
    }
    
    if (frame_rx_callback) {
        frame_rx_callback(frame);
    }
}

String SimulationEngine::getRunningSimulators() const {
    String result = "[";
    for (size_t i = 0; i < active.size(); i++) {
        result += "\"" + active[i] + "\"";
        if (i < active.size() - 1) result += ",";
    }
    result += "]";
    return result;
}

String SimulationEngine::getStatus(const String &name) const {
    auto sim = getSimulator(name);
    return sim ? sim->getStatus() : "{\"error\":\"not_found\"}";
}

void SimulationEngine::setPayload(const String &name, const PayloadProfile &profile) {
    auto sim = getSimulator(name);
    if (sim) sim->setPayload(profile);
}

// ═══════════════════════════════════════════════════════════════════════════
// HEALTHY VEHICLE SIMULATOR - DASHBOARD CLEANUP
// ═══════════════════════════════════════════════════════════════════════════

bool HealthyVehicleSimulator::begin(const SimulatorConfig &cfg) {
    config = cfg;
    running = true;
    frame_count = 0;
    messages_sent = 0;
    rolling_counter = 0;
    
    // Limpiar mensajes previos
    messages.clear();
    
    // ═══════════════════════════════════════════════════════════════════════════
    // CONFIGURACIÓN REAL - SUZUKI/GM ARCHITECTURE (HS-CAN 500kbps)
    // Los valores están optimizados para limpiar dashboard sin detener > 500ms
    // ═══════════════════════════════════════════════════════════════════════════
    
    // 1. 0x1F5 - TCM Park (CRÍTICO para permiso de arranque)
    //    Byte 0: 0x02 = PARK, 0x04 = NEUTRAL
    //    Byte 3: 0x01 = Neutral/Park Switch Closed (a veces obligatorio)
    uint8_t msg_1f5[] = {0x02, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00};
    addHealthyMessage(0x1F5, msg_1f5, 25, "TCM: Gear = Park [CRITICAL]");

    // 1b. 0x4E1 - TCM Health / Transmisión (mantener módulo vivo)
    //    Byte 0: 0x10 = OK (general health)
    uint8_t msg_4e1[] = {0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    addHealthyMessage(0x4E1, msg_4e1, 25, "TCM: Health / Transmission OK");

    // 2. 0x1A1 - ABS/EBCM (Frenos y Control de Tracción)
    //    Byte 4: 0x01 = Pedal de freno presionado (necesario para START)
    uint8_t msg_1a1[] = {0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00};
    addHealthyMessage(0x1A1, msg_1a1, 20, "ABS/EBCM: OK + Brake Pressed");

    // 2b. 0x1F0 - ABS/Traction Control (mantener luz apagada)
    //    Byte 0: 0x02 indica estabilidad/traction OK
    uint8_t msg_1f0[] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    addHealthyMessage(0x1F0, msg_1f0, 25, "ABS/TC: Traction Control OFF");
    
    // 3. 0x430 - Airbag SDM (Heartbeat para SDM)
    //    Todo en 0x00 = No hay fallas
    uint8_t msg_430[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    addHealthyMessage(0x430, msg_430, 100, "Airbag SDM: OK (heartbeat)");
    
    // 4. 0x19D - Engine ECM Status (Sensores OK)
    //    Byte 3: 0x1F = Sensor bitmask (todos OK)
    uint8_t msg_19d[] = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00, 0x00};
    addHealthyMessage(0x19D, msg_19d, 25, "Engine ECM: All sensors OK");
    
    // 5. 0x34A - TPMS (Monitoreo de presión de neumáticos)
    //    Bytes 0-3: 0x1E = 30 PSI (presión normal)
    uint8_t msg_34a[] = {0x1E, 0x1E, 0x1E, 0x1E, 0x00, 0x00, 0x00, 0x00};
    addHealthyMessage(0x34A, msg_34a, 500, "TPMS: 30 PSI all tires");
    
    // 6. 0x242 - AC/HVAC System (Sistema de aire acondicionado)
    //    Byte 1: 0x80 = Presión de gas dentro de rango normal
    uint8_t msg_242[] = {0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    addHealthyMessage(0x242, msg_242, 100, "AC/HVAC: System OK");
    
    log("[HEALTHY] Board cleanup initiated - " + String(messages.size()) + " real CAN messages");
    return true;
}

void HealthyVehicleSimulator::setPayload(const PayloadProfile &profile) {
    // No se usa payload profile para este simulador
    // Los mensajes se configuran vía addHealthyMessage()
}

void HealthyVehicleSimulator::stop() {
    running = false;
    log("[HEALTHY] Dashboard cleanup detenido - " + String(messages_sent) + " frames enviados");
}

void HealthyVehicleSimulator::update() {
    if (!running) return;
    
    uint32_t now = millis();
    
    // Lógica de Differential Scan
    if (diffScanActive_) {
        // Cambiar valor cada diffScanDelayMs_
        if (now - diffScanLastChangeMs_ >= diffScanDelayMs_) {
            // Buscar el mensaje objetivo
            for (auto &msg : messages) {
                if (msg.id == diffScanTargetId_) {
                    // Guardar valor original en la primera ejecución
                    if (diffScanLastChangeMs_ == 0) {
                        diffScanOriginalValue_ = msg.data[diffScanTargetByte_];
                        log("[DIFF_SCAN] Target: 0x" + String(msg.id, HEX) + ", Byte[" + String(diffScanTargetByte_) + 
                            "], Original: 0x" + String(diffScanOriginalValue_, HEX));
                    }
                    
                    // Modificar byte
                    msg.data[diffScanTargetByte_] = diffScanCurrentValue_;
                    
                    // Log del cambio
                    Serial.printf("[DIFF_SCAN] ID:0x%03lX Byte[%d]=0x%02X (sending)\n", 
                        (unsigned long)msg.id, diffScanTargetByte_, diffScanCurrentValue_);
                    
                    // Incrementar para siguiente iteración
                    diffScanCurrentValue_++;
                    if (diffScanCurrentValue_ > 255) {
                        diffScanCurrentValue_ = 0;  // Reiniciar desde 0
                    }
                    
                    diffScanLastChangeMs_ = now;
                    break;
                }
            }
        }
    }
    
    // Enviar cada mensaje según su intervalo
    for (auto &msg : messages) {
        if (now - msg.last_send_ms >= msg.interval_ms) {
            // Muchos módulos esperen un "rolling counter" en el byte 7 para validar que el frame es vivo.
            // Si un Differential Scan está activo y modifica byte 7, lo respetamos.
            bool applyRollingCounter = true;
            if (diffScanActive_ && diffScanTargetId_ == msg.id && diffScanTargetByte_ == 7) {
                applyRollingCounter = false;
            }

            if (applyRollingCounter) {
                msg.data[7] = rolling_counter++;
            }

            send(msg.id, (uint8_t *)msg.data, 8, config.bus);
            msg.last_send_ms = now;
            messages_sent++;
            frame_count++;
        }
    }
}

bool HealthyVehicleSimulator::isRunning() const {
    return running;
}

void HealthyVehicleSimulator::analyzeFrame(const CANMessage &frame) {
    // Monitorear respuestas del ECM/BCM
    if (frame.id == 0x510 || frame.id == 0x411) {
        // ECM respondió positivamente
        log("[HEALTHY] ECM response detected: 0x" + String(frame.id, HEX));
    }
}

String HealthyVehicleSimulator::getStatus() const {
    return "{\"type\":\"healthy_status\",\"running\":" + String(running ? "true" : "false") +
           ",\"messages_active\":" + String(messages.size()) +
           ",\"frames_sent\":" + String(messages_sent) + "}";
}

String HealthyVehicleSimulator::getPayloadHex() const {
    String result = "Messages: ";
    for (size_t i = 0; i < messages.size() && i < 3; i++) {
        result += "0x" + String(messages[i].id, HEX) + " ";
    }
    if (messages.size() > 3) result += "...";
    return result;
}

void HealthyVehicleSimulator::addHealthyMessage(uint32_t id, const uint8_t *data, uint16_t interval_ms, const String &desc) {
    HealthyVehicleMessage msg;
    msg.id = id;
    memcpy(msg.data, data, 8);
    msg.interval_ms = interval_ms;
    msg.last_send_ms = millis();
    msg.description = desc;
    messages.push_back(msg);
}

void HealthyVehicleSimulator::clearMessages() {
    messages.clear();
    messages_sent = 0;
}

String HealthyVehicleSimulator::getMessageSummary() const {
    String summary = "Dashboard Cleanup Messages:\n";
    for (const auto &msg : messages) {
        summary += "  0x" + String(msg.id, HEX) + " @ " + String(msg.interval_ms) + "ms - " + msg.description + "\n";
    }
    return summary;
}

// ═══════════════════════════════════════════════════════════════════════════
// DIFFERENTIAL SCAN IMPLEMENTATION
// ═══════════════════════════════════════════════════════════════════════════

void HealthyVehicleSimulator::startDifferentialScan(uint32_t targetId, uint8_t targetByte, uint16_t delayMs) {
    // Validar que el ID existe en la lista de mensajes
    bool found = false;
    for (const auto &msg : messages) {
        if (msg.id == targetId) {
            found = true;
            break;
        }
    }
    
    if (!found) {
        log("[DIFF_SCAN] ERROR: ID 0x" + String(targetId, HEX) + " no encontrado en lista de mensajes");
        return;
    }
    
    if (targetByte >= 8) {
        log("[DIFF_SCAN] ERROR: Byte fuera de rango (0-7)");
        return;
    }
    
    // Inicializar scan
    diffScanActive_ = true;
    diffScanTargetId_ = targetId;
    diffScanTargetByte_ = targetByte;
    diffScanCurrentValue_ = 0;
    diffScanDelayMs_ = delayMs;
    diffScanLastChangeMs_ = 0;  // Forzar primer cambio inmediato
    
    log("[DIFF_SCAN] ✓ INICIADO - ID: 0x" + String(targetId, HEX) + 
        ", Byte[" + String(targetByte) + "], Delay: " + String(delayMs) + "ms");
}

void HealthyVehicleSimulator::stopDifferentialScan() {
    if (!diffScanActive_) {
        log("[DIFF_SCAN] Ya está detenido");
        return;
    }
    
    // Restaurar valor original
    for (auto &msg : messages) {
        if (msg.id == diffScanTargetId_) {
            msg.data[diffScanTargetByte_] = diffScanOriginalValue_;
            log("[DIFF_SCAN] ✓ DETENIDO - Byte[" + String(diffScanTargetByte_) + 
                "] restaurado a 0x" + String(diffScanOriginalValue_, HEX));
            break;
        }
    }
    
    diffScanActive_ = false;
    diffScanLastChangeMs_ = 0;
}
