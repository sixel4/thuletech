/*
 * BusDiagnostic.h — Auto-Diagnóstico de Capa Física CAN/SWCAN
 * ThuleTech HackTools v5.3 — Inteligencia de Bus
 *
 * Monitorea el estado del bus en tiempo real y genera diagnósticos:
 *   - CAN_TX_ERR / timeouts → "Falla de capa física o falta de ACK"
 *   - Bus-off recurrente → "Corto circuito o terminación faltante"
 *   - Cola saturada persistente → "ECU no responde, sin ACK en bus"
 *   - Genera órdenes de trabajo automáticas para CRM
 *
 * USO:
 *   BusDiagnostic::begin(&swcanDriver, &canDriver);
 *   BusDiagnostic::tick();  // llamar cada loop()
 *   String json = BusDiagnostic::buildJSON();
 */
#ifndef BUS_DIAGNOSTIC_H
#define BUS_DIAGNOSTIC_H

#include <Arduino.h>
#include "driver/twai.h"

// Forward declarations
class SWCANDriver;
class CANDriver;

// ── Códigos de falla ──
enum BusFaultCode : uint8_t {
    FAULT_NONE          = 0x00,
    FAULT_TX_NO_ACK     = 0x01,  // Enviamos pero nadie hace ACK
    FAULT_BUS_OFF       = 0x02,  // Bus-off (corto, terminación)
    FAULT_TX_TIMEOUT    = 0x03,  // twai_transmit timeout persistente
    FAULT_QUEUE_STUCK   = 0x04,  // Cola TX permanentemente llena
    FAULT_RX_OVERFLOW   = 0x05,  // Overflow RX (muchos frames, poco CPU)
    FAULT_PHY_LAYER     = 0x06,  // Error de capa física genérico
    FAULT_DRIVER_DEAD   = 0x07,  // Driver no responde (twai_get_status falla)
};

static const char* FAULT_NAMES[] = {
    "OK", "TX_NO_ACK", "BUS_OFF", "TX_TIMEOUT",
    "QUEUE_STUCK", "RX_OVERFLOW", "PHY_LAYER", "DRIVER_DEAD"
};

// ── Snapshot de diagnóstico ──
struct BusDiagSnapshot {
    BusFaultCode swcanFault   = FAULT_NONE;
    BusFaultCode canHsFault   = FAULT_NONE;
    uint32_t swcanTxErrors    = 0;
    uint32_t swcanRxErrors    = 0;
    uint32_t swcanBusOffCount = 0;
    uint32_t canHsTxErrors    = 0;
    uint32_t canHsRxErrors    = 0;
    uint32_t lastCheckMs      = 0;
    uint32_t totalChecks      = 0;
    uint32_t faultCount       = 0;
    bool     criticalAlert    = false;
    char     diagnosis[80]    = {0};
};

class BusDiagnostic {
public:
    static void begin(SWCANDriver* swcan, CANDriver* canHs) {
        swcan_ = swcan;
        canHs_ = canHs;
        memset(&snap_, 0, sizeof(snap_));
        initialized_ = true;
    }

    // ── Llamar desde loop() — ejecuta check cada intervalo ──
    static void tick(uint32_t intervalMs = 5000) {
        if (!initialized_) return;
        uint32_t now = millis();
        if (now - snap_.lastCheckMs < intervalMs) return;

        snap_.lastCheckMs = now;
        snap_.totalChecks++;

        checkSWCAN();
        checkCritical();
    }

    // ── Forzar check inmediato ──
    static void forceCheck() {
        if (!initialized_) return;
        snap_.lastCheckMs = millis();
        snap_.totalChecks++;
        checkSWCAN();
        checkCritical();
    }

    // ── Estado ──
    static const BusDiagSnapshot& getSnapshot() { return snap_; }
    static bool hasFault() { return snap_.swcanFault != FAULT_NONE || snap_.canHsFault != FAULT_NONE; }
    static bool isCritical() { return snap_.criticalAlert; }
    static const char* getDiagnosis() { return snap_.diagnosis; }

    // ── JSON para WS/REST ──
    static String buildJSON() {
        char buf[320];
        snprintf(buf, sizeof(buf),
            "{\"type\":\"bus_diag\","
            "\"swcan\":{\"fault\":\"%s\",\"tx_err\":%u,\"rx_err\":%u,\"bus_off\":%u},"
            "\"can_hs\":{\"fault\":\"%s\",\"tx_err\":%u,\"rx_err\":%u},"
            "\"checks\":%u,\"faults\":%u,\"critical\":%s,"
            "\"diagnosis\":\"%s\"}",
            FAULT_NAMES[snap_.swcanFault],
            snap_.swcanTxErrors, snap_.swcanRxErrors, snap_.swcanBusOffCount,
            FAULT_NAMES[snap_.canHsFault],
            snap_.canHsTxErrors, snap_.canHsRxErrors,
            snap_.totalChecks, snap_.faultCount,
            snap_.criticalAlert ? "true" : "false",
            snap_.diagnosis);
        return String(buf);
    }

    // ── Generar orden de trabajo automática (para CRM) ──
    static String generateWorkOrder() {
        if (!hasFault()) return "{}";
        char buf[256];
        snprintf(buf, sizeof(buf),
            "{\"type\":\"auto_work_order\","
            "\"priority\":\"%s\","
            "\"fault_swcan\":\"%s\","
            "\"fault_can\":\"%s\","
            "\"description\":\"%s\","
            "\"recommendation\":\"%s\"}",
            snap_.criticalAlert ? "CRITICAL" : "WARNING",
            FAULT_NAMES[snap_.swcanFault],
            FAULT_NAMES[snap_.canHsFault],
            snap_.diagnosis,
            getRecommendation());
        return String(buf);
    }

private:
    static void checkSWCAN() {
        // Leer estado TWAI directamente
        twai_status_info_t status;
        esp_err_t err = twai_get_status_info(&status);

        if (err != ESP_OK) {
            snap_.swcanFault = FAULT_DRIVER_DEAD;
            strlcpy(snap_.diagnosis, "SWCAN: Driver TWAI no responde", sizeof(snap_.diagnosis));
            snap_.faultCount++;
            return;
        }

        snap_.swcanTxErrors = status.tx_error_counter;
        snap_.swcanRxErrors = status.rx_error_counter;

        // ── Análisis de estado ──
        BusFaultCode prev = snap_.swcanFault;

        if (status.state == TWAI_STATE_BUS_OFF) {
            snap_.swcanFault = FAULT_BUS_OFF;
            snap_.swcanBusOffCount++;
            strlcpy(snap_.diagnosis,
                "SWCAN Bus-Off: Verificar cableado, terminacion 120ohm, cortos",
                sizeof(snap_.diagnosis));
        }
        else if (status.tx_error_counter > 127) {
            // Error Passive state — muchos errores TX
            snap_.swcanFault = FAULT_TX_NO_ACK;
            strlcpy(snap_.diagnosis,
                "SWCAN: Falla de capa fisica o falta de ACK — ECU no responde",
                sizeof(snap_.diagnosis));
        }
        else if (status.msgs_to_tx >= 5 && status.tx_error_counter > 50) {
            snap_.swcanFault = FAULT_QUEUE_STUCK;
            strlcpy(snap_.diagnosis,
                "SWCAN: Cola TX saturada persistente — sin ACK en bus",
                sizeof(snap_.diagnosis));
        }
        else if (status.rx_error_counter > 127) {
            snap_.swcanFault = FAULT_RX_OVERFLOW;
            strlcpy(snap_.diagnosis,
                "SWCAN: Overflow RX — ruido excesivo o baudrate incorrecto",
                sizeof(snap_.diagnosis));
        }
        else if (status.tx_error_counter > 20) {
            snap_.swcanFault = FAULT_PHY_LAYER;
            strlcpy(snap_.diagnosis,
                "SWCAN: Errores intermitentes — verificar conexion fisica",
                sizeof(snap_.diagnosis));
        }
        else {
            snap_.swcanFault = FAULT_NONE;
            if (prev != FAULT_NONE) {
                strlcpy(snap_.diagnosis, "SWCAN: Recuperado — bus OK", sizeof(snap_.diagnosis));
            }
        }

        if (snap_.swcanFault != FAULT_NONE && snap_.swcanFault != prev) {
            snap_.faultCount++;
            Serial.printf("[BUS-DIAG] %s | TxErr:%u RxErr:%u Q:%u\n",
                snap_.diagnosis, status.tx_error_counter,
                status.rx_error_counter, status.msgs_to_tx);
        }

        // ── Leer alertas TWAI ──
        uint32_t alerts = 0;
        if (twai_read_alerts(&alerts, 0) == ESP_OK) {
            if (alerts & TWAI_ALERT_TX_FAILED) {
                if (snap_.swcanFault == FAULT_NONE) {
                    snap_.swcanFault = FAULT_TX_TIMEOUT;
                    strlcpy(snap_.diagnosis,
                        "SWCAN: TX fallido — posible falta de ACK o bus desconectado",
                        sizeof(snap_.diagnosis));
                    snap_.faultCount++;
                }
            }
        }
    }

    static void checkCritical() {
        // Alerta crítica: bus-off repetido o errores altos persistentes
        snap_.criticalAlert =
            (snap_.swcanBusOffCount >= 3) ||
            (snap_.swcanTxErrors > 200) ||
            (snap_.swcanFault == FAULT_DRIVER_DEAD) ||
            (snap_.canHsFault == FAULT_DRIVER_DEAD);
    }

    static const char* getRecommendation() {
        switch (snap_.swcanFault) {
            case FAULT_TX_NO_ACK:   return "Verificar ECU conectada al SWCAN, cableado OK";
            case FAULT_BUS_OFF:     return "Revisar cortos en CANH/CANL, terminacion 120ohm";
            case FAULT_TX_TIMEOUT:  return "Bus posiblemente desconectado o ECU apagada";
            case FAULT_QUEUE_STUCK: return "Reiniciar TWAI driver, verificar ACK";
            case FAULT_RX_OVERFLOW: return "Reducir trafico o verificar baudrate (33.3k)";
            case FAULT_PHY_LAYER:   return "Inspeccionar conector OBD, pines SWCAN";
            case FAULT_DRIVER_DEAD: return "Reiniciar ESP32, posible fallo de hardware";
            default:                return "Sin accion requerida";
        }
    }

    static inline SWCANDriver* swcan_ = nullptr;
    static inline CANDriver*   canHs_ = nullptr;
    static inline BusDiagSnapshot snap_;
    static inline bool initialized_ = false;
};

#endif
