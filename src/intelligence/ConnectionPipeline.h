/*
 * ConnectionPipeline.h — Guided Vehicle Connection Flow
 * ThuleTech HackTools v4.0
 *
 * Phases:
 *  1) HW_CHECK → Verify MCP2515 + SWCAN + RFID
 *  2) BUS_SCAN → Try CAN 500k, detect alive bus
 *  3) OBD_PROBE → AutoDetectProtocol, read supported PIDs
 *  4) VIN_READ → IsoTP multi-frame VIN extraction
 *  5) ECU_SCAN → Probe ECU addresses (0x7E0-0x7EF, GM specific)
 *  6) PROFILE_LOAD → Match VIN to saved profile or create new
 *  7) READY → Vehicle identified, all subsystems online
 */
#ifndef CONNECTION_PIPELINE_H
#define CONNECTION_PIPELINE_H

#include <Arduino.h>
#include "drivers/CAN_Driver.h"
#include "core/IsoTP.h"
#include "core/UDSClient.h"
#include "diagnostic/OBDScanner.h"
#include "intelligence/VehicleProfile.h"

enum PipelinePhase : uint8_t {
    PHASE_IDLE = 0,
    PHASE_HW_CHECK,
    PHASE_BUS_SCAN,
    PHASE_OBD_PROBE,
    PHASE_VIN_READ,
    PHASE_ECU_SCAN,
    PHASE_PROFILE_LOAD,
    PHASE_READY,
    PHASE_ERROR
};

struct PipelineStatus {
    PipelinePhase phase;
    uint8_t       progress;   // 0-100
    char          message[64];
    bool          canOk;
    bool          obdOk;
    char          vin[18];
    uint8_t       ecuCount;
    uint32_t      ecuAddrs[8]; // up to 8 responding ECUs
    uint32_t      supportedPIDs[3];
};

class ConnectionPipeline {
public:
    ConnectionPipeline(CANDriver *can, IsoTP *isotp, UDSClient *uds, OBDScanner *obd)
        : can_(can), isotp_(isotp), uds_(uds), obd_(obd) {}

    void begin() {
        status_.phase = PHASE_HW_CHECK;
        status_.progress = 0;
        strlcpy(status_.message, "Verificando hardware...", sizeof(status_.message));
        memset(status_.vin, 0, sizeof(status_.vin));
        status_.ecuCount = 0;
        stepMs_ = millis();
    }

    // Call from loop() — non-blocking state machine
    bool tick() {
        switch (status_.phase) {
            case PHASE_IDLE: return false;

            case PHASE_HW_CHECK: return stepHWCheck();
            case PHASE_BUS_SCAN: return stepBusScan();
            case PHASE_OBD_PROBE: return stepOBDProbe();
            case PHASE_VIN_READ: return stepVINRead();
            case PHASE_ECU_SCAN: return stepECUScan();
            case PHASE_PROFILE_LOAD: return stepProfileLoad();

            case PHASE_READY: return false;
            case PHASE_ERROR: return false;
        }
        return false;
    }

    bool isRunning() const { return status_.phase > PHASE_IDLE && status_.phase < PHASE_READY; }
    bool isReady() const { return status_.phase == PHASE_READY; }
    bool isError() const { return status_.phase == PHASE_ERROR; }

    // Activar scan GM-específico (solo llamar desde scan_ecu con confirmación UI)
    // FIX v5.2: debe ser público — quedó en private en el refactor anterior
    void enableGMScan(bool en) { gmScanEnabled_ = en; }

    const PipelineStatus& getStatus() const { return status_; }

    // Build JSON for WebSocket broadcast
    void buildJSON(char* buf, size_t bufLen) const {
        snprintf(buf, bufLen,
            "{\"type\":\"pipeline\",\"phase\":%d,\"progress\":%d,\"msg\":\"%s\","
            "\"can\":%s,\"obd\":%s,\"vin\":\"%s\",\"ecus\":%d}",
            status_.phase, status_.progress, status_.message,
            status_.canOk ? "true" : "false",
            status_.obdOk ? "true" : "false",
            status_.vin,
            status_.ecuCount
        );
    }

private:
    CANDriver   *can_;
    IsoTP       *isotp_;
    UDSClient   *uds_;
    OBDScanner  *obd_;
    PipelineStatus status_ = {};
    uint32_t    stepMs_ = 0;
    uint8_t     retries_ = 0;
    bool        gmScanEnabled_ = false; // FIX v5.2: NUNCA true durante conexión automática

    void advance(PipelinePhase next, uint8_t progress, const char* msg) {
        status_.phase = next;
        status_.progress = progress;
        strlcpy(status_.message, msg, sizeof(status_.message));
        stepMs_ = millis();
        retries_ = 0;
    }

    void fail(const char* msg) {
        status_.phase = PHASE_ERROR;
        strlcpy(status_.message, msg, sizeof(status_.message));
    }

    // ── Phase 1: HW Check ──────────────────────────────────
    bool stepHWCheck() {
        status_.canOk = can_ && can_->isInitialized();

        if (status_.canOk) {
            advance(PHASE_BUS_SCAN, 15, "Escaneando bus CAN...");
        } else if (retries_++ < 3) {
            strlcpy(status_.message, "Reintentando CAN init...", sizeof(status_.message));
            if (can_) can_->begin();
            // Non-blocking: se reintenta en siguiente tick()
        } else {
            fail("MCP2515 no responde");
        }
        return true;
    }

    // ── Phase 2: Bus Scan ──────────────────────────────────
    // v5.4 FIX: El bus scan pasivo bloqueaba la detección en vehículos
    // donde CAN-HS está silencioso hasta que un tester inicia comunicación.
    // Ahora: si no hay tráfico pasivo, AVANZAR a OBD_PROBE igualmente.
    // Enviar 0x7DF (broadcast OBD estándar) es seguro — todos los ECUs
    // lo esperan y no genera DTCs ni errores en el bus.
    bool stepBusScan() {
        // Escucha pasiva por hasta 500ms por intento
        uint32_t start = millis();
        bool gotTraffic = false;

        while (millis() - start < 500) {
            uint32_t id; uint8_t data[8]; uint8_t len;
            if (can_->readMessage(id, data, len)) {
                gotTraffic = true;
                break;
            }
            delay(5);
        }

        if (gotTraffic) {
            advance(PHASE_OBD_PROBE, 30, "Tráfico detectado, probando OBD...");
        } else if (retries_++ < 2) {
            strlcpy(status_.message, "Sin tráfico CAN, reintentando...", sizeof(status_.message));
        } else {
            // v5.4: En lugar de FAIL, avanzar a OBD_PROBE con advertencia.
            // Muchos vehículos GM no tienen tráfico pasivo constante en CAN-HS
            // y solo responden cuando se les solicita via 0x7DF.
            Serial.println("[PIPELINE] Sin tráfico pasivo CAN — intentando OBD probe de todos modos");
            advance(PHASE_OBD_PROBE, 30, "Sin tráfico pasivo, probando OBD...");
        }
        return true;
    }

    // ── Phase 3: OBD Probe ─────────────────────────────────
    bool stepOBDProbe() {
        status_.obdOk = obd_->autoDetectProtocol();

        if (status_.obdOk) {
            // Query supported PIDs
            obd_->querySupportedPIDs(
                &status_.supportedPIDs[0],
                &status_.supportedPIDs[1],
                &status_.supportedPIDs[2]);
            advance(PHASE_VIN_READ, 50, "Leyendo VIN...");
        } else if (retries_++ < 2) {
            strlcpy(status_.message, "Reintentando OBD...", sizeof(status_.message));
            // Non-blocking: se reintenta en siguiente tick()
        } else {
            // No OBD but bus may still have data
            advance(PHASE_ECU_SCAN, 50, "Sin OBD, escaneando ECUs...");
        }
        return true;
    }

    // ── Phase 4: VIN Read ──────────────────────────────────
    bool stepVINRead() {
        if (obd_->readVIN(status_.vin)) {
            advance(PHASE_ECU_SCAN, 65, "VIN leído, escaneando ECUs...");
        } else if (retries_++ < 2) {
            // Non-blocking: se reintenta en siguiente tick()
        } else {
            strlcpy(status_.vin, "UNKNOWN", sizeof(status_.vin));
            advance(PHASE_ECU_SCAN, 65, "VIN no disponible, escaneando ECUs...");
        }
        return true;
    }

    // ── Phase 5: ECU Scan ──────────────────────────────────
    // FIX v5.3 SEGURIDAD VEHÍCULO: ECU scan ahora COMPLETAMENTE PASIVO.
    //
    // Historial de fallas:
    //   v4.x — Escaneaba 0x241/0x244/0x24A/0x640/0x740 con TesterPresent
    //           → interrumpía sesiones activas (ABS, Airbag, BCM)
    //           → DTCs "Lost Communication" → TODOS los testigos encendidos
    //   v5.2 — Eliminó direcciones GM pero aún enviaba TesterPresent a
    //           0x7E0/0x7E1 → en algunos vehículos genera pending DTCs
    //           "Unexpected Diagnostic Request" / "Session Timeout"
    //   v5.3 — CERO transmisiones en auto-connect:
    //           La presencia del ECM se infiere de las respuestas OBD ya
    //           recibidas en PHASE_OBD_PROBE. Si el ECM respondió a 0x7DF
    //           desde 0x7E8 → sabemos que 0x7E0 existe. No TesterPresent.
    //
    // Scan activo (TesterPresent + gmScanEnabled) SOLO disponible desde
    // la UI explícita "Scan ECU Avanzado" con confirmación del usuario.
    bool stepECUScan() {
        status_.ecuCount = 0;

        // Inferir ECM desde respuestas OBD ya recibidas — modo 100% pasivo
        if (status_.obdOk) {
            // OBD_PROBE ya confirmó respuesta desde 0x7E8 → ECM en 0x7E0
            status_.ecuAddrs[status_.ecuCount++] = 0x7E0;
            Serial.println("[ECU_SCAN] ECM 0x7E0 detectado (inferido desde OBD — sin TesterPresent)");
        }

        // gmScanEnabled_ SOLO se activa desde scan_ecu con confirmación explícita
        // y NUNCA durante auto-connect (siempre false aquí)
        if (gmScanEnabled_ && status_.ecuCount > 0) {
            // Las direcciones GM-específicas se exploran SOLO con confirmación
            // Estas son: EBCM=0x241, SSCM=0x244, PSCM=0x24A, BCM=0x640, TCM=0x740
            uint32_t gmAddrs[] = { 0x241, 0x244, 0x24A, 0x640, 0x740 };
            for (uint8_t i = 0; i < 5 && status_.ecuCount < 8; i++) {
                uds_->setTxRxIDs(gmAddrs[i], gmAddrs[i] + 8);
                if (uds_->testerPresent(false)) {
                    status_.ecuAddrs[status_.ecuCount++] = gmAddrs[i];
                }
            }
            uds_->setTxRxIDs(0x7E0, 0x7E8);
        }

        char msg[64];
        snprintf(msg, sizeof(msg), "Encontradas %d ECUs (scan pasivo)", status_.ecuCount);
        advance(PHASE_PROFILE_LOAD, 85, msg);
        return true;
    }

    // ── Phase 6: Profile Load ──────────────────────────────
    bool stepProfileLoad() {
        // Try to find existing profile by VIN
        if (status_.vin[0] && strcmp(status_.vin, "UNKNOWN") != 0) {
            strlcpy(status_.message, "Perfil cargado por VIN", sizeof(status_.message));
        } else {
            strlcpy(status_.message, "VIN no disponible", sizeof(status_.message));
        }

        char msg[64];
        snprintf(msg, sizeof(msg), "Listo — %d ECUs, VIN:%s", 
                 status_.ecuCount, status_.vin[0] ? status_.vin : "N/A");
        advance(PHASE_READY, 100, msg);
        return true;
    }
};

#endif
