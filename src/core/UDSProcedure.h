/*
 * UDSProcedure.h — Orquestador de procedimientos UDS multi-paso
 * ThuleTech HackTools v4.0
 *
 * Encadena secuencias UDS (sesión → security → read/write/ioCtrl)
 * en una pipeline ejecutable con reporte de progreso por WebSocket.
 *
 * Patrones soportados:
 *   - ReadDID:       session(ext) → readDID(did) → display
 *   - SecuredRead:   session(ext) → security(lvl) → readDID(did) → display
 *   - IOControl:     session(ext) → security(lvl) → ioCtrl(did,ctrl) → delay → returnCtrl
 *   - Routine:       session(ext) → security(lvl) → routine(id,sub) → result
 *   - ReadDTC:       session(ext) → readDTC(mask) → display
 *   - ClearDTC:      session(ext) → clearDTC(group) → result
 *   - MultiDID:      session(ext) → [readDID × N] → display all
 */
#ifndef UDS_PROCEDURE_H
#define UDS_PROCEDURE_H

#include <Arduino.h>
#include "core/UDSClient.h"

// ─── Tipos de paso ──────────────────────────────────────────────────────
enum ProcStepType : uint8_t {
    STEP_SESSION     = 0,  // DiagnosticSessionControl
    STEP_SECURITY    = 1,  // SecurityAccess (requestSeed+sendKey)
    STEP_READ_DID    = 2,  // ReadDataByIdentifier
    STEP_IO_CTRL     = 3,  // IOControlByIdentifier
    STEP_ROUTINE     = 4,  // RoutineControl
    STEP_READ_DTC    = 5,  // ReadDTCByStatusMask
    STEP_CLEAR_DTC   = 6,  // ClearDiagnosticInformation
    STEP_ECU_RESET   = 7,  // ECUReset
    STEP_DELAY       = 8,  // Delay en ms
    STEP_TESTER      = 9,  // TesterPresent keep-alive
    STEP_RAW_SEND    = 10, // Envío CAN raw (fallback)
};

// ─── Paso de procedimiento ─────────────────────────────────────────────
struct ProcStep {
    ProcStepType type;
    uint8_t  subFunc;       // Subfunción (session type, reset type, security level, etc.)
    uint16_t did;           // DID para read/ioCtrl
    uint16_t routineId;     // Routine ID para routineControl
    uint8_t  data[8];       // Datos adicionales (ioCtrl value, routine option, raw payload)
    uint8_t  dataLen;       // Longitud de datos
    uint16_t timeout;       // Timeout en ms (0 = usar default)
    char     label[28];     // Descripción del paso para UI
};

// ─── Resultado de un paso ──────────────────────────────────────────────
struct ProcStepResult {
    bool     ok;
    uint8_t  nrc;           // NRC si falló
    uint8_t  data[64];      // Datos de respuesta
    uint8_t  dataLen;
    char     display[80];   // Texto formateado para UI
};

// ─── Callback de progreso ──────────────────────────────────────────────
// step: índice del paso actual (0-based)
// total: total de pasos
// label: descripción del paso
// result: resultado del paso (nullptr si aún en progreso)
typedef void (*ProcProgressCB)(uint8_t step, uint8_t total, const char* label, const ProcStepResult* result);

// ─── Callback de cálculo de key (para SecurityAccess) ──────────────────
// seed: bytes del seed recibido
// seedLen: longitud del seed
// key: buffer para escribir el key calculado
// keyLen: longitud del key (output)
// returns: true si pudo calcular el key
typedef bool (*SecurityKeyCalcCB)(const uint8_t* seed, uint8_t seedLen, uint8_t* key, uint8_t* keyLen);

// ═══════════════════════════════════════════════════════════════════════════
//  UDS PROCEDURE — Secuencia de pasos ejecutables
// ═══════════════════════════════════════════════════════════════════════════
class UDSProcedure {
public:
    static const uint8_t MAX_STEPS = 12;

    UDSProcedure() { clear(); }

    void clear() {
        stepCount_ = 0;
        memset(name_, 0, sizeof(name_));
        memset(desc_, 0, sizeof(desc_));
        txId_ = 0x7E0;
        rxId_ = 0x7E8;
        keyCalcCB_ = nullptr;
    }

    // ── Configuración ──────────────────────────────────────────────────
    void setName(const char* n) { strncpy(name_, n, sizeof(name_) - 1); }
    void setDesc(const char* d) { strncpy(desc_, d, sizeof(desc_) - 1); }
    void setTarget(uint32_t tx, uint32_t rx) { txId_ = tx; rxId_ = rx; }
    void setKeyCalculator(SecurityKeyCalcCB cb) { keyCalcCB_ = cb; }

    const char* getName() const { return name_; }
    const char* getDesc() const { return desc_; }
    uint8_t getStepCount() const { return stepCount_; }

    // ── Agregar pasos ──────────────────────────────────────────────────
    bool addSession(uint8_t sessionType, const char* label = "Sesión diagnóstica") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_SESSION;
        s.subFunc = sessionType;
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    bool addSecurity(uint8_t level, const char* label = "Acceso seguridad") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_SECURITY;
        s.subFunc = level;
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    bool addReadDID(uint16_t did, const char* label = "Leer DID") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_READ_DID;
        s.did = did;
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    bool addIOControl(uint16_t did, uint8_t ctrl, const uint8_t* data = nullptr, uint8_t len = 0,
                      const char* label = "Control IO") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_IO_CTRL;
        s.did = did;
        s.subFunc = ctrl;
        if (data && len > 0 && len <= 8) {
            memcpy(s.data, data, len);
            s.dataLen = len;
        }
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    bool addRoutine(uint16_t routineId, uint8_t subFunc, const uint8_t* opt = nullptr, uint8_t optLen = 0,
                    const char* label = "Rutina") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_ROUTINE;
        s.routineId = routineId;
        s.subFunc = subFunc;
        if (opt && optLen > 0 && optLen <= 8) {
            memcpy(s.data, opt, optLen);
            s.dataLen = optLen;
        }
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    bool addReadDTC(uint8_t mask = 0xFF, const char* label = "Leer DTCs") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_READ_DTC;
        s.subFunc = mask;
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    bool addClearDTC(uint32_t group = 0xFFFFFF, const char* label = "Borrar DTCs") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_CLEAR_DTC;
        s.data[0] = (group >> 16) & 0xFF;
        s.data[1] = (group >> 8) & 0xFF;
        s.data[2] = group & 0xFF;
        s.dataLen = 3;
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    bool addECUReset(uint8_t resetType = 0x01, const char* label = "Reset ECU") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_ECU_RESET;
        s.subFunc = resetType;
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    bool addDelay(uint16_t ms, const char* label = "Espera") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_DELAY;
        s.timeout = ms;
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    bool addRawSend(uint32_t canId, const uint8_t* data, uint8_t len, const char* label = "Envío raw") {
        if (stepCount_ >= MAX_STEPS) return false;
        ProcStep& s = steps_[stepCount_++];
        memset(&s, 0, sizeof(s));
        s.type = STEP_RAW_SEND;
        s.did = canId & 0xFFFF; // Store low 16 bits
        s.routineId = (canId >> 16) & 0xFFFF; // Store high 16 bits
        if (data && len > 0 && len <= 8) {
            memcpy(s.data, data, len);
            s.dataLen = len;
        }
        strncpy(s.label, label, sizeof(s.label) - 1);
        return true;
    }

    // ── Ejecución ──────────────────────────────────────────────────────
    // Ejecuta todos los pasos secuencialmente.
    // Retorna: true si TODOS los pasos fueron exitosos.
    // lastResult contiene los datos del último paso ejecutado.
    bool execute(UDSClient* uds, ProcProgressCB progress = nullptr, ProcStepResult* lastResult = nullptr) {
        if (!uds || stepCount_ == 0) return false;

        // Configurar target
        uds->setTxRxIDs(txId_, rxId_);
        uds->setKeepAlive(false);

        bool allOk = true;
        for (uint8_t i = 0; i < stepCount_; i++) {
            ProcStep& step = steps_[i];
            ProcStepResult res = {};

            // Reportar inicio del paso
            if (progress) progress(i, stepCount_, step.label, nullptr);

            // Ejecutar según tipo
            switch (step.type) {
                case STEP_SESSION:
                    res.ok = uds->diagnosticSessionControl(step.subFunc);
                    if (res.ok) {
                        snprintf(res.display, sizeof(res.display), "Sesión %s activa",
                            step.subFunc == 0x01 ? "Default" :
                            step.subFunc == 0x02 ? "Programming" : "Extended");
                        uds->setKeepAlive(step.subFunc != 0x01);
                    } else {
                        res.nrc = uds->getLastNRC();
                        snprintf(res.display, sizeof(res.display), "Sesión falló: %s",
                            UDSClient::nrcToString(res.nrc));
                    }
                    break;

                case STEP_SECURITY: {
                    uint8_t seed[32], seedLen = 0;
                    res.ok = uds->requestSeed(step.subFunc, seed, &seedLen);
                    if (res.ok && seedLen > 0) {
                        // Verificar si seed es todo-ceros (ya desbloqueado)
                        bool allZero = true;
                        for (uint8_t j = 0; j < seedLen; j++) {
                            if (seed[j] != 0) { allZero = false; break; }
                        }
                        if (allZero) {
                            snprintf(res.display, sizeof(res.display), "Seguridad: ya desbloqueado");
                        } else if (keyCalcCB_) {
                            uint8_t key[32], keyLen = 0;
                            if (keyCalcCB_(seed, seedLen, key, &keyLen)) {
                                res.ok = uds->sendKey(step.subFunc, key, keyLen);
                                if (res.ok) {
                                    snprintf(res.display, sizeof(res.display), "Seguridad nivel %d OK", step.subFunc);
                                } else {
                                    res.nrc = uds->getLastNRC();
                                    snprintf(res.display, sizeof(res.display), "Key rechazado: %s",
                                        UDSClient::nrcToString(res.nrc));
                                }
                            } else {
                                res.ok = false;
                                snprintf(res.display, sizeof(res.display), "Error calculando key");
                            }
                        } else {
                            res.ok = false;
                            snprintf(res.display, sizeof(res.display), "Sin calculador de key");
                        }
                    } else if (!res.ok) {
                        res.nrc = uds->getLastNRC();
                        snprintf(res.display, sizeof(res.display), "Security falló: %s",
                            UDSClient::nrcToString(res.nrc));
                    }
                    break;
                }

                case STEP_READ_DID: {
                    uint8_t data[64]; uint8_t len = 0;
                    res.ok = uds->readDataByIdentifier(step.did, data, &len);
                    if (res.ok) {
                        res.dataLen = len > sizeof(res.data) ? sizeof(res.data) : len;
                        memcpy(res.data, data, res.dataLen);
                        // Formatear para display
                        formatDIDDisplay(step.did, data, len, res.display, sizeof(res.display));
                    } else {
                        res.nrc = uds->getLastNRC();
                        snprintf(res.display, sizeof(res.display), "DID 0x%04X falló: %s",
                            step.did, UDSClient::nrcToString(res.nrc));
                    }
                    break;
                }

                case STEP_IO_CTRL:
                    res.ok = uds->ioControlByIdentifier(step.did, step.subFunc, step.data, step.dataLen);
                    if (res.ok) {
                        snprintf(res.display, sizeof(res.display), "IOCtrl DID 0x%04X ctrl=0x%02X OK",
                            step.did, step.subFunc);
                    } else {
                        res.nrc = uds->getLastNRC();
                        snprintf(res.display, sizeof(res.display), "IOCtrl falló: %s",
                            UDSClient::nrcToString(res.nrc));
                    }
                    break;

                case STEP_ROUTINE:
                    res.ok = uds->routineControl(step.subFunc, step.routineId, step.data, step.dataLen);
                    if (res.ok) {
                        snprintf(res.display, sizeof(res.display), "Rutina 0x%04X OK", step.routineId);
                    } else {
                        res.nrc = uds->getLastNRC();
                        snprintf(res.display, sizeof(res.display), "Rutina falló: %s",
                            UDSClient::nrcToString(res.nrc));
                    }
                    break;

                case STEP_READ_DTC: {
                    uint8_t data[64]; uint8_t len = 0;
                    res.ok = uds->readDTCByStatusMask(step.subFunc, data, &len);
                    if (res.ok) {
                        res.dataLen = len > sizeof(res.data) ? sizeof(res.data) : len;
                        memcpy(res.data, data, res.dataLen);
                        uint8_t dtcCount = len / 4; // cada DTC = 3 bytes + status
                        snprintf(res.display, sizeof(res.display), "%d DTCs encontrados", dtcCount);
                    } else {
                        res.nrc = uds->getLastNRC();
                        snprintf(res.display, sizeof(res.display), "ReadDTC falló: %s",
                            UDSClient::nrcToString(res.nrc));
                    }
                    break;
                }

                case STEP_CLEAR_DTC: {
                    uint32_t group = ((uint32_t)step.data[0] << 16) | ((uint32_t)step.data[1] << 8) | step.data[2];
                    res.ok = uds->clearDiagnosticInformation(group);
                    snprintf(res.display, sizeof(res.display), res.ok ? "DTCs borrados" : "Error borrando DTCs");
                    if (!res.ok) res.nrc = uds->getLastNRC();
                    break;
                }

                case STEP_ECU_RESET:
                    res.ok = uds->ecuReset(step.subFunc);
                    snprintf(res.display, sizeof(res.display), res.ok ? "ECU Reset OK" : "ECU Reset falló");
                    if (!res.ok) res.nrc = uds->getLastNRC();
                    break;

                case STEP_DELAY:
                    delay(step.timeout);
                    res.ok = true;
                    snprintf(res.display, sizeof(res.display), "Espera %dms", step.timeout);
                    break;

                case STEP_TESTER:
                    res.ok = uds->testerPresent(false);
                    snprintf(res.display, sizeof(res.display), res.ok ? "TesterPresent OK" : "TesterPresent falló");
                    break;

                case STEP_RAW_SEND:
                    // Raw send — handled externally via callback
                    res.ok = true;
                    snprintf(res.display, sizeof(res.display), "Raw send (externo)");
                    break;

                default:
                    res.ok = false;
                    snprintf(res.display, sizeof(res.display), "Paso desconocido");
                    break;
            }

            // Reportar resultado
            if (progress) progress(i, stepCount_, step.label, &res);

            // Guardar último resultado
            if (lastResult) *lastResult = res;

            if (!res.ok) {
                allOk = false;
                // Algunos NRCs son no-fatales
                if (res.nrc == UDS_NRC_BUSY_REPEAT || res.nrc == UDS_NRC_RESPONSE_PENDING) {
                    delay(500);
                    continue; // Reintentar
                }
                break; // Error fatal — abortar procedimiento
            }
        }

        return allOk;
    }

    // ═══════════════════════════════════════════════════════════════════════
    //  FACTORY METHODS — Procedimientos predefinidos
    // ═══════════════════════════════════════════════════════════════════════

    // Leer un DID con sesión extendida
    static UDSProcedure readDID(uint32_t txId, uint32_t rxId, uint16_t did,
                                 const char* name = "Leer DID") {
        UDSProcedure p;
        p.setName(name);
        p.setTarget(txId, rxId);
        p.addSession(UDS_SESSION_EXTENDED, "Abrir sesión extendida");
        p.addReadDID(did, name);
        return p;
    }

    // Leer un DID con seguridad
    static UDSProcedure securedReadDID(uint32_t txId, uint32_t rxId, uint16_t did,
                                        uint8_t secLevel, const char* name = "Leer DID (seguro)") {
        UDSProcedure p;
        p.setName(name);
        p.setTarget(txId, rxId);
        p.addSession(UDS_SESSION_EXTENDED, "Abrir sesión extendida");
        p.addSecurity(secLevel, "Acceso seguridad");
        p.addReadDID(did, name);
        return p;
    }

    // IOControl con sesión y seguridad
    static UDSProcedure ioControl(uint32_t txId, uint32_t rxId, uint16_t did,
                                   uint8_t ctrl, uint8_t secLevel = 0x01,
                                   const uint8_t* data = nullptr, uint8_t len = 0,
                                   const char* name = "Control IO") {
        UDSProcedure p;
        p.setName(name);
        p.setTarget(txId, rxId);
        p.addSession(UDS_SESSION_EXTENDED, "Abrir sesión extendida");
        p.addSecurity(secLevel, "Acceso seguridad");
        p.addIOControl(did, ctrl, data, len, name);
        return p;
    }

    // RoutineControl con sesión y seguridad
    static UDSProcedure routine(uint32_t txId, uint32_t rxId, uint16_t routineId,
                                 uint8_t subFunc = 0x01, uint8_t secLevel = 0x01,
                                 const char* name = "Rutina") {
        UDSProcedure p;
        p.setName(name);
        p.setTarget(txId, rxId);
        p.addSession(UDS_SESSION_EXTENDED, "Abrir sesión extendida");
        p.addSecurity(secLevel, "Acceso seguridad");
        p.addRoutine(routineId, subFunc, nullptr, 0, name);
        return p;
    }

    // Leer DTCs
    static UDSProcedure readAllDTCs(uint32_t txId, uint32_t rxId,
                                     const char* name = "Leer DTCs") {
        UDSProcedure p;
        p.setName(name);
        p.setTarget(txId, rxId);
        p.addSession(UDS_SESSION_EXTENDED, "Abrir sesión extendida");
        p.addReadDTC(0xFF, "Leer todos los DTCs");
        return p;
    }

    // Borrar DTCs
    static UDSProcedure clearAllDTCs(uint32_t txId, uint32_t rxId,
                                      const char* name = "Borrar DTCs") {
        UDSProcedure p;
        p.setName(name);
        p.setTarget(txId, rxId);
        p.addSession(UDS_SESSION_EXTENDED, "Abrir sesión extendida");
        p.addClearDTC(0xFFFFFF, "Borrar todos los DTCs");
        return p;
    }

    // Reporte de ECU — leer múltiples DIDs
    static UDSProcedure ecuReport(uint32_t txId, uint32_t rxId, const char* ecuName = "ECU") {
        UDSProcedure p;
        char buf[40];
        snprintf(buf, sizeof(buf), "Reporte %s", ecuName);
        p.setName(buf);
        p.setTarget(txId, rxId);
        p.addSession(UDS_SESSION_EXTENDED, "Abrir sesión extendida");
        p.addReadDID(0xF190, "VIN");                  // VIN
        p.addReadDID(0xF187, "Part Number");           // ECU Part Number
        p.addReadDID(0xF191, "HW Version");            // Hardware Version
        p.addReadDID(0xF193, "SW Version");            // Software Version
        p.addReadDID(0xF188, "Calibration ID");        // Calibration ID
        return p;
    }

private:
    ProcStep steps_[MAX_STEPS];
    uint8_t stepCount_ = 0;
    char name_[40] = {};
    char desc_[80] = {};
    uint32_t txId_ = 0x7E0;
    uint32_t rxId_ = 0x7E8;
    SecurityKeyCalcCB keyCalcCB_ = nullptr;

    // Formatear datos de DID para display legible
    static void formatDIDDisplay(uint16_t did, const uint8_t* data, uint8_t len,
                                  char* buf, size_t bufSize) {
        // DIDs estándar con formato conocido
        switch (did) {
            case 0xF190: // VIN
                if (len >= 17) {
                    snprintf(buf, bufSize, "VIN: %.17s", (const char*)data);
                } else {
                    snprintf(buf, bufSize, "VIN: %.*s", len, (const char*)data);
                }
                return;
            case 0xF187: // Part Number
                snprintf(buf, bufSize, "Part#: %.*s", len, (const char*)data);
                return;
            case 0xF191: // HW Version
                snprintf(buf, bufSize, "HW: %.*s", len, (const char*)data);
                return;
            case 0xF193: // SW Version
                snprintf(buf, bufSize, "SW: %.*s", len, (const char*)data);
                return;
            case 0xF188: // Calibration ID
                snprintf(buf, bufSize, "Cal: %.*s", len, (const char*)data);
                return;
        }

        // Formato genérico: DID 0xXXXX = hex bytes
        int pos = snprintf(buf, bufSize, "0x%04X[%d]: ", did, len);
        for (uint8_t i = 0; i < len && pos < (int)bufSize - 3; i++) {
            pos += snprintf(buf + pos, bufSize - pos, "%02X", data[i]);
        }
    }
};

#endif
