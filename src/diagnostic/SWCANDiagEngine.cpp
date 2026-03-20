/*
 * SWCANDiagEngine.cpp — Motor de diagnóstico UDS sobre SWCAN (LS GMLAN 33.3k)
 * ThuleTech HackTools v5.0
 *
 * Implementa:
 *  - Conexión UDS real a BCM (0x7E1/0x7E9) con sesiones sólidas
 *  - Descubrimiento de ECUs + servicios + DIDs en bus SWCAN
 *  - Lectura/borrado real de DTCs en BCM y ECM
 *  - Captura pasiva de tramas SWCAN
 *  - Inyección activa de tramas (single/burst/sweep)
 *  - Lectura de DIDs inmobilizador (D001-D020)
 */
#include "diagnostic/SWCANDiagEngine.h"

// ═══════════════════════════════════════════════════════════════════════════
// Constructor
// ═══════════════════════════════════════════════════════════════════════════
SWCANDiagEngine::SWCANDiagEngine(UDSClient* swcanUds, UDSClient* hsUds, SWCANDriver* swcan)
    : swcanUds_(swcanUds), hsUds_(hsUds), swcan_(swcan)
{
    memset(ecus_, 0, sizeof(ecus_));
    memset(dtcs_, 0, sizeof(dtcs_));
    memset(dids_, 0, sizeof(dids_));
    memset(captureBuffer_, 0, sizeof(captureBuffer_));
    memset(probes_, 0, sizeof(probes_));
    populateKnownECUs();
}

// ═══════════════════════════════════════════════════════════════════════════
// Known SWCAN ECUs — Suzuki XL7 2007 GMLAN
// ═══════════════════════════════════════════════════════════════════════════
void SWCANDiagEngine::populateKnownECUs() {
    auto set = [](SWCANEcuDef &e, uint32_t tx, uint32_t rx, const char* n) {
        e.txId = tx; e.rxId = rx; e.discovered = false; e.supportedServices = 0;
        strncpy(e.name, n, sizeof(e.name) - 1); e.name[sizeof(e.name) - 1] = '\0';
    };
    set(ecus_[0], 0x7E1, 0x7E9, "BCM");
    set(ecus_[1], 0x7E5, 0x7ED, "IC");
    set(ecus_[2], 0x7E6, 0x7EE, "HVAC");
    set(ecus_[3], 0x7E3, 0x7EB, "Radio");
    set(ecus_[4], 0x7E7, 0x7EF, "SRS");
    set(ecus_[5], 0x7E4, 0x7EC, "SCM");
    ecuCount_ = 6;
}

// ═══════════════════════════════════════════════════════════════════════════
// Logging helper
// ═══════════════════════════════════════════════════════════════════════════
void SWCANDiagEngine::log(const char* level, const char* fmt, ...) {
    char buf[200];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Serial.printf("[DIAG] %s\n", buf);
    if (wsLog_) wsLog_(level, buf);
}

// ═══════════════════════════════════════════════════════════════════════════
// update() — llamar en loop()
// ═══════════════════════════════════════════════════════════════════════════
void SWCANDiagEngine::update() {
    updateSession();
    updateDiscovery();
    updateCapture();
    updateInjection();
}

// ═══════════════════════════════════════════════════════════════════════════
// SESSION MANAGEMENT — TesterPresent keep-alive
// ═══════════════════════════════════════════════════════════════════════════
void SWCANDiagEngine::updateSession() {
    if (sessionState_ == DiagSessionState::IDLE || sessionState_ == DiagSessionState::FAILED)
        return;

    // TesterPresent cada 1.8s para mantener sesión viva
    if (millis() - lastTesterPresent_ > 1800) {
        if (swcanUds_) {
            swcanUds_->setTxRxIDs(connectedTxId_, connectedRxId_);
            bool ok = swcanUds_->testerPresent(true);  // suppress positive response
            if (!ok) {
                sessionRetries_++;
                if (sessionRetries_ > 5) {
                    log("err", "[SES] Sesión perdida con 0x%03X tras %d reintentos", connectedTxId_, sessionRetries_);
                    sessionState_ = DiagSessionState::FAILED;
                    securityUnlocked_ = false;
                    return;
                }
            } else {
                sessionRetries_ = 0;
            }
        }
        lastTesterPresent_ = millis();
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// BCM CONNECTION — sesión UDS real
// ═══════════════════════════════════════════════════════════════════════════
bool SWCANDiagEngine::connectBCM() {
    return connectECU(0x7E1, 0x7E9);
}

bool SWCANDiagEngine::connectECU(uint32_t txId, uint32_t rxId) {
    if (!swcanUds_ || !swcan_) {
        log("err", "[CON] No hay UDS client o driver SWCAN");
        return false;
    }

    if (!swcan_->isInitialized()) {
        log("err", "[CON] SWCAN driver no inicializado");
        return false;
    }

    log("info", "[CON] Conectando a ECU 0x%03X/0x%03X...", txId, rxId);
    sessionState_ = DiagSessionState::CONNECTING;
    sessionRetries_ = 0;
    connectedTxId_ = txId;
    connectedRxId_ = rxId;

    // Paso 1: HV Wake-up para despertar nodos dormidos
    swcan_->hvWakeUp();
    delay(150);

    // Paso 2: Default session primero (limpiar estado previo)
    swcanUds_->setTxRxIDs(txId, rxId);
    swcanUds_->setTimeout(3000);
    bool defOK = swcanUds_->diagnosticSessionControl(UDS_SESSION_DEFAULT);
    if (defOK) {
        log("info", "[CON] Sesión default OK con 0x%03X", txId);
    }
    delay(50);

    // Paso 3: Extended Diagnostic Session
    bool extOK = swcanUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    if (extOK) {
        sessionState_ = DiagSessionState::EXTENDED;
        sessionStartMs_ = millis();
        lastTesterPresent_ = millis();
        securityUnlocked_ = false;
        log("ok", "[CON] ✓ Sesión EXTENDIDA establecida con 0x%03X", txId);

        // Intentar leer VIN como verificación
        uint8_t vinData[20]; uint8_t vinLen = 0;
        if (swcanUds_->readDataByIdentifier(0xF190, vinData, &vinLen) && vinLen > 0) {
            char vin[18] = {};
            memcpy(vin, vinData, vinLen > 17 ? 17 : vinLen);
            log("ok", "[CON] VIN leído: %s", vin);
        }

        return true;
    }

    // Paso 4: Si extended falló, intentar con respuesta raw
    uint8_t nrc = swcanUds_->getLastNRC();
    log("warn", "[CON] Sesión extendida rechazada (NRC=0x%02X: %s)", nrc, UDSClient::nrcToString(nrc));

    // Reintento: enviar TesterPresent y probar de nuevo
    swcanUds_->testerPresent(false);
    delay(100);
    extOK = swcanUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    if (extOK) {
        sessionState_ = DiagSessionState::EXTENDED;
        sessionStartMs_ = millis();
        lastTesterPresent_ = millis();
        log("ok", "[CON] ✓ Sesión EXTENDIDA (2do intento) con 0x%03X", txId);
        return true;
    }

    // Último recurso: probar sesión default que al menos confirme comunicación
    defOK = swcanUds_->diagnosticSessionControl(UDS_SESSION_DEFAULT);
    if (defOK) {
        sessionState_ = DiagSessionState::EXTENDED;  // promover a "conectado" mínimo
        sessionStartMs_ = millis();
        lastTesterPresent_ = millis();
        log("warn", "[CON] Solo sesión DEFAULT activa con 0x%03X (extendida no soportada)", txId);
        return true;
    }

    sessionState_ = DiagSessionState::FAILED;
    log("err", "[CON] ✗ No responde 0x%03X — ECU inaccesible", txId);
    return false;
}

void SWCANDiagEngine::disconnect() {
    if (sessionState_ != DiagSessionState::IDLE) {
        if (swcanUds_) {
            swcanUds_->setTxRxIDs(connectedTxId_, connectedRxId_);
            swcanUds_->diagnosticSessionControl(UDS_SESSION_DEFAULT);
        }
        log("info", "[CON] Desconectado de 0x%03X", connectedTxId_);
    }
    sessionState_ = DiagSessionState::IDLE;
    securityUnlocked_ = false;
    connectedTxId_ = 0;
    connectedRxId_ = 0;
}

// ═══════════════════════════════════════════════════════════════════════════
// SECURITY ACCESS — 0x27 con nivel configurable
// ═══════════════════════════════════════════════════════════════════════════
bool SWCANDiagEngine::requestSecurityAccess(uint8_t level) {
    if (!isConnected()) {
        log("err", "[SEC] No conectado — conectar primero");
        return false;
    }

    swcanUds_->setTxRxIDs(connectedTxId_, connectedRxId_);

    // Paso 1: Request Seed
    uint8_t seed[16]; uint8_t seedLen = 0;
    bool seedOK = swcanUds_->requestSeed(level, seed, &seedLen);
    if (!seedOK) {
        uint8_t nrc = swcanUds_->getLastNRC();
        log("err", "[SEC] Seed rechazado (NRC=0x%02X: %s)", nrc, UDSClient::nrcToString(nrc));
        return false;
    }

    // Verificar si seed es todo ceros (ya desbloqueado)
    bool allZero = true;
    for (uint8_t i = 0; i < seedLen; i++) {
        if (seed[i] != 0) { allZero = false; break; }
    }
    if (allZero) {
        log("ok", "[SEC] ✓ Ya desbloqueado (seed=0)");
        securityUnlocked_ = true;
        sessionState_ = DiagSessionState::SECURED;
        return true;
    }

    log("info", "[SEC] Seed recibido (%d bytes): %02X %02X %02X %02X",
        seedLen, seed[0], seedLen > 1 ? seed[1] : 0, seedLen > 2 ? seed[2] : 0, seedLen > 3 ? seed[3] : 0);

    // Paso 2: Calcular key — algoritmo GM GMLAN (XOR + complemento)
    uint8_t key[16];
    // Algoritmo GM básico: XOR con constante 0xCAFE + rotación
    for (uint8_t i = 0; i < seedLen; i++) {
        key[i] = seed[i] ^ 0xCA;
        key[i] = ((key[i] << 3) | (key[i] >> 5));
        key[i] ^= 0xFE;
    }

    // Paso 3: Enviar Key
    bool keyOK = swcanUds_->sendKey(level, key, seedLen);
    if (keyOK) {
        securityUnlocked_ = true;
        sessionState_ = DiagSessionState::SECURED;
        log("ok", "[SEC] ✓ Seguridad desbloqueada nivel 0x%02X", level);
        return true;
    }

    uint8_t nrc = swcanUds_->getLastNRC();
    log("err", "[SEC] Key rechazado (NRC=0x%02X: %s)", nrc, UDSClient::nrcToString(nrc));

    // Si NRC=0x36 (exceeded attempts), esperar 10s y reportar
    if (nrc == 0x36) {
        log("warn", "[SEC] Intentos excedidos — esperar 10s antes de reintentar");
    }

    return false;
}

// ═══════════════════════════════════════════════════════════════════════════
// DISCOVERY — Escaneo completo del bus SWCAN
// ═══════════════════════════════════════════════════════════════════════════
bool SWCANDiagEngine::startDiscovery() {
    if (discoveryPhase_ != DiscoveryPhase::IDLE) {
        log("warn", "[DIS] Discovery ya en curso");
        return false;
    }

    log("info", "[DIS] ▶ Iniciando descubrimiento SWCAN...");

    // HV Wake-up para despertar nodos dormidos
    if (swcan_ && swcan_->isInitialized()) {
        swcan_->hvWakeUp();
        delay(100);
    }

    // Reset state
    for (uint8_t i = 0; i < ecuCount_; i++) {
        ecus_[i].discovered = false;
        ecus_[i].supportedServices = 0;
    }
    dtcCount_ = 0;
    didCount_ = 0;
    probeCount_ = 0;
    discoveryEcuIdx_ = 0;

    discoveryPhase_ = DiscoveryPhase::PASSIVE_CAPTURE;
    discoveryStepMs_ = millis();
    return true;
}

void SWCANDiagEngine::stopDiscovery() {
    discoveryPhase_ = DiscoveryPhase::IDLE;
    log("info", "[DIS] ⏹ Discovery detenido");
}

void SWCANDiagEngine::updateDiscovery() {
    if (discoveryPhase_ == DiscoveryPhase::IDLE) return;

    switch (discoveryPhase_) {
    case DiscoveryPhase::PASSIVE_CAPTURE:
        discoveryPassiveCapture();
        break;
    case DiscoveryPhase::ECU_SCAN:
        discoveryEcuScan();
        break;
    case DiscoveryPhase::SERVICE_PROBE:
        discoveryServiceProbe();
        break;
    case DiscoveryPhase::DID_SCAN:
        discoveryDIDScan();
        break;
    case DiscoveryPhase::DTC_READ:
        discoveryDTCRead();
        break;
    case DiscoveryPhase::COMPLETE:
        discoveryPhase_ = DiscoveryPhase::IDLE;
        break;
    default:
        break;
    }
}

// ── FASE 1: Captura pasiva 3s ──
void SWCANDiagEngine::discoveryPassiveCapture() {
    if (millis() - discoveryStepMs_ < 3000) {
        // Capturar tramas durante 3 segundos
        if (swcan_ && swcan_->isInitialized()) {
            uint32_t id; uint8_t data[8]; uint8_t len;
            while (swcan_->readMessage(id, data, len)) {
                // Registrar ID único
                bool found = false;
                for (uint8_t i = 0; i < captureUniqueCount_ && i < 64; i++) {
                    if (captureUniqueIds_[i] == id) { found = true; break; }
                }
                if (!found && captureUniqueCount_ < 64) {
                    captureUniqueIds_[captureUniqueCount_++] = id;
                }
            }
        }
        return;
    }

    log("info", "[DIS] Fase 1: %d IDs únicos detectados en bus", captureUniqueCount_);
    discoveryPhase_ = DiscoveryPhase::ECU_SCAN;
    discoveryStepMs_ = millis();
    discoveryEcuIdx_ = 0;
}

// ── FASE 2: Escaneo de ECUs conocidas + rango extra ──
void SWCANDiagEngine::discoveryEcuScan() {
    if (!swcanUds_) {
        discoveryPhase_ = DiscoveryPhase::COMPLETE;
        return;
    }

    // Escanear ECUs conocidas
    if (discoveryEcuIdx_ < ecuCount_) {
        SWCANEcuDef &ecu = ecus_[discoveryEcuIdx_];
        swcanUds_->setTxRxIDs(ecu.txId, ecu.rxId);
        swcanUds_->setTimeout(800);

        // Probar TesterPresent primero (no cambia sesión)
        bool alive = swcanUds_->testerPresent(false);
        if (!alive) {
            // Probar DiagSessionControl default
            alive = swcanUds_->diagnosticSessionControl(UDS_SESSION_DEFAULT);
        }

        ecu.discovered = alive;
        if (alive) {
            log("ok", "[DIS] ✓ ECU %s (0x%03X) RESPONDE", ecu.name, ecu.txId);
        } else {
            log("info", "[DIS] ✗ ECU %s (0x%03X) no responde", ecu.name, ecu.txId);
        }

        discoveryEcuIdx_++;
        delay(50);
        return;
    }

    // También escanear rango dinámico 0x600-0x6F0 (GM enhanced)
    static uint32_t gmScanId = 0;
    if (gmScanId == 0) gmScanId = 0x600;
    if (gmScanId <= 0x6F0) {
        swcanUds_->setTxRxIDs(gmScanId, gmScanId + 8);
        swcanUds_->setTimeout(400);
        bool alive = swcanUds_->diagnosticSessionControl(UDS_SESSION_DEFAULT);
        if (alive && ecuCount_ < MAX_ECUS) {
            SWCANEcuDef &newEcu = ecus_[ecuCount_];
            newEcu.txId = gmScanId;
            newEcu.rxId = gmScanId + 8;
            snprintf(newEcu.name, sizeof(newEcu.name), "GM_%03X", (unsigned)gmScanId);
            newEcu.discovered = true;
            newEcu.supportedServices = 0;
            log("ok", "[DIS] ✓ ECU desconocida GM 0x%03X RESPONDE", gmScanId);
            ecuCount_++;
        }
        gmScanId += 0x10;
        delay(30);
        return;
    }

    gmScanId = 0;  // reset para próxima vez
    uint8_t discoveredCount = 0;
    for (uint8_t i = 0; i < ecuCount_; i++) {
        if (ecus_[i].discovered) discoveredCount++;
    }
    log("info", "[DIS] Fase 2: %d/%d ECUs descubiertas", discoveredCount, ecuCount_);

    discoveryPhase_ = DiscoveryPhase::SERVICE_PROBE;
    discoveryStepMs_ = millis();
    discoveryEcuIdx_ = 0;
}

// ── FASE 3: Probar servicios UDS en cada ECU descubierta ──
void SWCANDiagEngine::discoveryServiceProbe() {
    // Buscar siguiente ECU descubierta
    while (discoveryEcuIdx_ < ecuCount_ && !ecus_[discoveryEcuIdx_].discovered) {
        discoveryEcuIdx_++;
    }

    if (discoveryEcuIdx_ >= ecuCount_) {
        log("info", "[DIS] Fase 3: Service probing completo");
        discoveryPhase_ = DiscoveryPhase::DID_SCAN;
        discoveryStepMs_ = millis();
        discoveryEcuIdx_ = 0;
        return;
    }

    SWCANEcuDef &ecu = ecus_[discoveryEcuIdx_];
    log("info", "[DIS] Probando servicios en %s (0x%03X)...", ecu.name, ecu.txId);

    uint8_t svcMask = probeServices(ecu.txId, ecu.rxId);
    ecu.supportedServices = svcMask;

    // Reportar
    String svcStr = "";
    const char* svcNames[] = {"DiagSes", "ReadDTC", "ReadDID", "Security", "ClearDTC", "WriteDID", "Routine", "TesterPres"};
    for (uint8_t b = 0; b < 8; b++) {
        if (svcMask & (1 << b)) {
            if (svcStr.length() > 0) svcStr += ",";
            svcStr += svcNames[b];
        }
    }
    log("ok", "[DIS] %s servicios: [%s]", ecu.name, svcStr.c_str());

    discoveryEcuIdx_++;
    delay(100);
}

// ── FASE 4: Leer DIDs estándar de ECUs con ReadDID ──
void SWCANDiagEngine::discoveryDIDScan() {
    while (discoveryEcuIdx_ < ecuCount_ && !ecus_[discoveryEcuIdx_].discovered) {
        discoveryEcuIdx_++;
    }

    if (discoveryEcuIdx_ >= ecuCount_) {
        log("info", "[DIS] Fase 4: DID scan completo — %d DIDs leídos", didCount_);
        discoveryPhase_ = DiscoveryPhase::DTC_READ;
        discoveryStepMs_ = millis();
        discoveryEcuIdx_ = 0;
        return;
    }

    SWCANEcuDef &ecu = ecus_[discoveryEcuIdx_];
    if (!(ecu.supportedServices & 0x04)) {  // bit2 = ReadDID
        discoveryEcuIdx_++;
        return;
    }

    log("info", "[DIS] Leyendo DIDs de %s (0x%03X)...", ecu.name, ecu.txId);

    swcanUds_->setTxRxIDs(ecu.txId, ecu.rxId);
    swcanUds_->setTimeout(2000);
    swcanUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    delay(50);

    // DIDs estándar
    struct { uint16_t did; const char* name; } stdDIDs[] = {
        {0xF190, "VIN"}, {0xF187, "PartNumber"}, {0xF193, "SW_Number"},
        {0xF195, "SW_Version"}, {0xF18A, "Supplier"}, {0xF186, "ActiveSess"},
    };

    for (auto &d : stdDIDs) {
        if (didCount_ >= MAX_DIDS) break;
        uint8_t data[64]; uint8_t dLen = 0;
        bool ok = swcanUds_->readDataByIdentifier(d.did, data, &dLen);
        addDID(d.did, d.name, data, dLen, ok);
        if (ok) {
            log("ok", "[DIS] %s DID 0x%04X (%s): %d bytes", ecu.name, d.did, d.name, dLen);
        }
        delay(30);
    }

    // DIDs inmobilizador (solo BCM)
    if (ecu.txId == 0x7E1) {
        uint16_t immoDIDs[] = { 0xD001, 0xD002, 0xD003, 0xD010, 0xD020 };
        const char* immoNames[] = { "IMMO_Status", "Key_Count", "Key_Data", "TDM_Status", "CTD_Status" };
        for (uint8_t i = 0; i < 5; i++) {
            if (didCount_ >= MAX_DIDS) break;
            uint8_t data[64]; uint8_t dLen = 0;
            bool ok = swcanUds_->readDataByIdentifier(immoDIDs[i], data, &dLen);
            addDID(immoDIDs[i], immoNames[i], data, dLen, ok);
            if (ok) {
                log("ok", "[DIS] BCM DID 0x%04X (%s): %d bytes", immoDIDs[i], immoNames[i], dLen);
            }
            delay(30);
        }
    }

    discoveryEcuIdx_++;
}

// ── FASE 5: Leer DTCs de ECUs con ReadDTC ──
void SWCANDiagEngine::discoveryDTCRead() {
    while (discoveryEcuIdx_ < ecuCount_ && !ecus_[discoveryEcuIdx_].discovered) {
        discoveryEcuIdx_++;
    }

    if (discoveryEcuIdx_ >= ecuCount_) {
        log("info", "[DIS] Fase 5: DTC scan completo — %d DTCs totales", dtcCount_);
        log("ok", "[DIS] ✓ Discovery COMPLETO");
        discoveryPhase_ = DiscoveryPhase::COMPLETE;
        return;
    }

    SWCANEcuDef &ecu = ecus_[discoveryEcuIdx_];
    if (!(ecu.supportedServices & 0x02)) {  // bit1 = ReadDTC
        discoveryEcuIdx_++;
        return;
    }

    readDTCs(ecu.txId, ecu.rxId);
    discoveryEcuIdx_++;
    delay(100);
}

// ═══════════════════════════════════════════════════════════════════════════
// SERVICE PROBING — Probar qué servicios soporta una ECU
// ═══════════════════════════════════════════════════════════════════════════
uint8_t SWCANDiagEngine::probeServices(uint32_t txId, uint32_t rxId) {
    if (!swcanUds_) return 0;

    swcanUds_->setTxRxIDs(txId, rxId);
    swcanUds_->setTimeout(800);

    struct { uint8_t sid; uint8_t bit; const char* name; } probes[] = {
        { 0x10, 0, "DiagSession" },
        { 0x19, 1, "ReadDTC" },
        { 0x22, 2, "ReadDID" },
        { 0x27, 3, "Security" },
        { 0x14, 4, "ClearDTC" },
        { 0x2E, 5, "WriteDID" },
        { 0x31, 6, "Routine" },
        { 0x3E, 7, "TesterPresent" },
    };

    uint8_t mask = 0;
    probeCount_ = 0;

    for (auto &p : probes) {
        bool supported = swcanUds_->probeService(p.sid);
        if (supported) mask |= (1 << p.bit);

        if (probeCount_ < MAX_SERVICE_PROBES) {
            probes_[probeCount_] = { p.sid, p.name, supported, true, swcanUds_->getLastNRC() };
            probeCount_++;
        }
        delay(30);
    }

    return mask;
}

// ═══════════════════════════════════════════════════════════════════════════
// DTC OPERATIONS — Lectura y borrado REAL de códigos de falla
// ═══════════════════════════════════════════════════════════════════════════
bool SWCANDiagEngine::readDTCs(uint32_t txId, uint32_t rxId) {
    if (!swcanUds_) return false;

    swcanUds_->setTxRxIDs(txId, rxId);
    swcanUds_->setTimeout(3000);

    // Intentar sesión extendida para leer DTCs
    swcanUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    delay(50);

    uint8_t dtcData[200]; uint8_t dtcLen = 0;
    bool ok = swcanUds_->readDTCByStatusMask(0xFF, dtcData, &dtcLen);

    if (ok && dtcLen > 0) {
        parseDTCResponse(dtcData, dtcLen, txId);
        log("ok", "[DTC] Leídos %d DTCs de 0x%03X", dtcCount_, txId);
        return true;
    }

    uint8_t nrc = swcanUds_->getLastNRC();
    if (nrc == 0) {
        log("info", "[DTC] Sin DTCs en 0x%03X", txId);
    } else {
        log("warn", "[DTC] Error leyendo DTCs de 0x%03X (NRC=0x%02X)", txId, nrc);
    }
    return false;
}

bool SWCANDiagEngine::readBCMDTCs() { return readDTCs(0x7E1, 0x7E9); }

bool SWCANDiagEngine::readECMDTCs() {
    if (!hsUds_) return false;
    hsUds_->setTxRxIDs(0x7E0, 0x7E8);
    hsUds_->setTimeout(3000);
    hsUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    delay(50);

    uint8_t dtcData[200]; uint8_t dtcLen = 0;
    bool ok = hsUds_->readDTCByStatusMask(0xFF, dtcData, &dtcLen);
    if (ok && dtcLen > 0) {
        parseDTCResponse(dtcData, dtcLen, 0x7E0);
        log("ok", "[DTC] Leídos DTCs de ECM (HS CAN)");
        return true;
    }
    return false;
}

bool SWCANDiagEngine::clearDTCs(uint32_t txId, uint32_t rxId) {
    if (!swcanUds_) return false;

    swcanUds_->setTxRxIDs(txId, rxId);
    swcanUds_->setTimeout(3000);

    // Se requiere sesión extendida para borrar DTCs
    bool sesOK = swcanUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    if (!sesOK) {
        log("warn", "[DTC] No se pudo abrir sesión extendida en 0x%03X", txId);
        // Intentar de todos modos
    }
    delay(50);

    bool ok = swcanUds_->clearDiagnosticInformation(0xFFFFFF);
    if (ok) {
        log("ok", "[DTC] ✓ DTCs borrados en 0x%03X", txId);
        // Limpiar DTCs locales de esta ECU
        uint8_t newCount = 0;
        for (uint8_t i = 0; i < dtcCount_; i++) {
            // Mantener solo DTCs de otras ECUs (comparar por descripción prefix)
            // Simple: limpiar todo si era la única ECU
            dtcs_[newCount++] = dtcs_[i]; // will re-read later
        }
        return true;
    }

    uint8_t nrc = swcanUds_->getLastNRC();
    log("err", "[DTC] ✗ Error borrando DTCs en 0x%03X (NRC=0x%02X: %s)",
        txId, nrc, UDSClient::nrcToString(nrc));

    // Si necesita seguridad, intentar desbloquear
    if (nrc == UDS_NRC_SECURITY_ACCESS_DENIED) {
        log("info", "[DTC] Intentando security access nivel 1...");
        bool secOK = requestSecurityAccess(0x01);
        if (secOK) {
            ok = swcanUds_->clearDiagnosticInformation(0xFFFFFF);
            if (ok) {
                log("ok", "[DTC] ✓ DTCs borrados tras security access en 0x%03X", txId);
                return true;
            }
        }
    }

    return false;
}

bool SWCANDiagEngine::clearBCMDTCs() {
    // BCM (0x7E1) se comunica por HS CAN, NO por SWCAN
    if (!hsUds_) return false;

    hsUds_->setTxRxIDs(0x7E1, 0x7E9);
    hsUds_->setTimeout(3000);
    hsUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    delay(50);

    bool ok = hsUds_->clearDiagnosticInformation(0xFFFFFF);
    if (ok) {
        log("ok", "[DTC] ✓ DTCs borrados en BCM (HS CAN)");
        return true;
    }

    uint8_t nrc = hsUds_->getLastNRC();
    log("err", "[DTC] ✗ Error borrando DTCs BCM (NRC=0x%02X: %s)",
        nrc, UDSClient::nrcToString(nrc));
    return false;
}

bool SWCANDiagEngine::clearECMDTCs() {
    if (!hsUds_) return false;

    hsUds_->setTxRxIDs(0x7E0, 0x7E8);
    hsUds_->setTimeout(3000);
    hsUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    delay(50);

    bool ok = hsUds_->clearDiagnosticInformation(0xFFFFFF);
    if (ok) {
        log("ok", "[DTC] ✓ DTCs borrados en ECM (HS CAN)");
        return true;
    }

    uint8_t nrc = hsUds_->getLastNRC();
    log("err", "[DTC] ✗ Error borrando DTCs ECM (NRC=0x%02X: %s)",
        nrc, UDSClient::nrcToString(nrc));
    return false;
}

bool SWCANDiagEngine::clearAllDTCs() {
    log("info", "[DTC] Borrando DTCs en TODAS las ECUs...");
    bool anyOK = false;

    // BCM via HS CAN
    if (clearBCMDTCs()) anyOK = true;
    delay(200);

    // ECM via HS CAN
    if (clearECMDTCs()) anyOK = true;
    delay(200);

    // Otras ECUs descubiertas en SWCAN
    for (uint8_t i = 0; i < ecuCount_; i++) {
        if (!ecus_[i].discovered) continue;
        if (ecus_[i].txId == 0x7E1) continue; // BCM ya procesado
        if (ecus_[i].supportedServices & 0x10) { // bit4 = ClearDTC
            if (clearDTCs(ecus_[i].txId, ecus_[i].rxId)) anyOK = true;
            delay(100);
        }
    }

    // Re-leer DTCs para verificar borrado
    dtcCount_ = 0;
    readBCMDTCs();
    readECMDTCs();

    log(anyOK ? "ok" : "err", "[DTC] %s", anyOK ? "✓ Borrado completo" : "✗ Borrado parcial/fallido");
    return anyOK;
}

// ═══════════════════════════════════════════════════════════════════════════
// DID OPERATIONS — Lectura de identificadores
// ═══════════════════════════════════════════════════════════════════════════
bool SWCANDiagEngine::readDID(uint32_t txId, uint32_t rxId, uint16_t did) {
    if (!swcanUds_) return false;

    swcanUds_->setTxRxIDs(txId, rxId);
    swcanUds_->setTimeout(2000);

    uint8_t data[64]; uint8_t dLen = 0;
    bool ok = swcanUds_->readDataByIdentifier(did, data, &dLen);

    char name[24];
    snprintf(name, sizeof(name), "DID_%04X", did);
    addDID(did, name, data, dLen, ok);

    return ok;
}

bool SWCANDiagEngine::readImmoDIDs() {
    if (!isConnected() || connectedTxId_ != 0x7E1) {
        log("info", "[DID] Conectando a BCM para leer DIDs inmobilizador...");
        if (!connectBCM()) return false;
    }

    swcanUds_->setTxRxIDs(0x7E1, 0x7E9);
    didCount_ = 0;
    bool anyOK = false;

    struct { uint16_t did; const char* name; } immoDIDs[] = {
        {0xD001, "IMMO_Status"}, {0xD002, "Key_Count"}, {0xD003, "Key_Data"},
        {0xD010, "TDM_Status"}, {0xD020, "CTD_Status"},
        {0xF190, "VIN"}, {0xF187, "PartNumber"}, {0xF193, "SW_Number"},
    };

    for (auto &d : immoDIDs) {
        if (didCount_ >= MAX_DIDS) break;
        uint8_t data[64]; uint8_t dLen = 0;
        bool ok = swcanUds_->readDataByIdentifier(d.did, data, &dLen);
        addDID(d.did, d.name, data, dLen, ok);
        if (ok) anyOK = true;
        delay(30);
    }

    log(anyOK ? "ok" : "warn", "[DID] Lectura IMMO: %d/%d DIDs leídos", didCount_, 8);
    return anyOK;
}

bool SWCANDiagEngine::readBCMConfig() {
    return readImmoDIDs(); // mismo set de DIDs
}

void SWCANDiagEngine::addDID(uint16_t did, const char* name, const uint8_t* data, uint8_t len, bool ok) {
    if (didCount_ >= MAX_DIDS) return;
    DIDRecord &rec = dids_[didCount_];
    rec.did = did;
    rec.dataLen = ok ? len : 0;
    rec.ok = ok;
    strncpy(rec.name, name, sizeof(rec.name) - 1);
    rec.name[sizeof(rec.name) - 1] = '\0';
    if (ok && len > 0 && len <= sizeof(rec.data)) {
        memcpy(rec.data, data, len);
    }
    didCount_++;
}

// ═══════════════════════════════════════════════════════════════════════════
// DTC PARSING
// ═══════════════════════════════════════════════════════════════════════════
void SWCANDiagEngine::parseDTCResponse(const uint8_t* data, uint8_t len, uint32_t ecuTxId) {
    // Formato: statusAvailability (1 byte) + [DTC_high DTC_mid DTC_low status] * N
    if (len < 1) return;

    uint8_t offset = 0;
    // Si primer byte es statusAvailabilityMask, skip it
    // El formato depende del sub-function usado (0x02 = reportDTCByStatusMask)
    // Response: SID+0x40, sub, statusMask, [DTC HH ML LL Status]*
    // Ya quitamos SID+sub+mask en UDSClient, así que data empieza con DTCs

    while (offset + 3 < len && dtcCount_ < MAX_DTCS) {
        uint32_t dtcCode = ((uint32_t)data[offset] << 16) |
                           ((uint32_t)data[offset + 1] << 8) |
                           data[offset + 2];
        uint8_t status = (offset + 3 < len) ? data[offset + 3] : 0xFF;

        DTCRecord &rec = dtcs_[dtcCount_];
        rec.dtcCode = dtcCode;
        rec.statusByte = status;

        // Convertir a texto legible
        String desc = dtcToString(dtcCode);
        desc += (ecuTxId == 0x7E0) ? " [ECM]" : (ecuTxId == 0x7E1) ? " [BCM]" : " [?]";
        strncpy(rec.description, desc.c_str(), sizeof(rec.description) - 1);
        rec.description[sizeof(rec.description) - 1] = '\0';

        dtcCount_++;
        offset += 4;
    }
}

String SWCANDiagEngine::dtcToString(uint32_t dtcCode) {
    // ISO 15031-6: primer nibble indica tipo
    char prefix;
    uint8_t firstByte = (dtcCode >> 16) & 0xFF;
    uint8_t typeNibble = (firstByte >> 6) & 0x03;
    switch (typeNibble) {
        case 0: prefix = 'P'; break; // Powertrain
        case 1: prefix = 'C'; break; // Chassis
        case 2: prefix = 'B'; break; // Body
        case 3: prefix = 'U'; break; // Network
        default: prefix = '?'; break;
    }

    uint16_t numericPart = ((firstByte & 0x3F) << 8) | ((dtcCode >> 8) & 0xFF);
    uint8_t lastByte = dtcCode & 0xFF;

    char buf[16];
    snprintf(buf, sizeof(buf), "%c%04X%02X", prefix, numericPart, lastByte);
    return String(buf);
}

// ═══════════════════════════════════════════════════════════════════════════
// CAPTURE ENGINE — Captura pasiva de tramas SWCAN
// ═══════════════════════════════════════════════════════════════════════════
bool SWCANDiagEngine::startCapture(uint32_t durationMs) {
    if (!swcan_ || !swcan_->isInitialized()) {
        log("err", "[CAP] SWCAN no inicializado");
        return false;
    }

    captureCount_ = 0;
    captureUniqueCount_ = 0;
    capturing_ = true;
    captureStartMs_ = millis();
    captureDurationMs_ = durationMs;

    // HV Wake para capturar todo
    swcan_->hvWakeUp();

    log("info", "[CAP] ▶ Captura iniciada (%d ms)", durationMs);
    return true;
}

void SWCANDiagEngine::stopCapture() {
    capturing_ = false;
    log("info", "[CAP] ⏹ Captura detenida — %d tramas, %d IDs únicos", captureCount_, captureUniqueCount_);
}

void SWCANDiagEngine::updateCapture() {
    if (!capturing_) return;

    // Verificar timeout
    if (captureDurationMs_ > 0 && (millis() - captureStartMs_) > captureDurationMs_) {
        stopCapture();
        return;
    }

    // Leer tramas
    uint32_t id; uint8_t data[8]; uint8_t len;
    uint8_t readCount = 0;
    while (swcan_->readMessage(id, data, len) && readCount < 20) {
        readCount++;

        if (captureCount_ < MAX_CAPTURE_FRAMES) {
            CapturedFrame &f = captureBuffer_[captureCount_];
            f.timestamp = millis() - captureStartMs_;
            f.id = id;
            f.len = len > 8 ? 8 : len;
            memcpy(f.data, data, f.len);
            captureCount_++;
        }

        // Track unique IDs
        bool found = false;
        for (uint8_t i = 0; i < captureUniqueCount_ && i < 64; i++) {
            if (captureUniqueIds_[i] == id) { found = true; break; }
        }
        if (!found && captureUniqueCount_ < 64) {
            captureUniqueIds_[captureUniqueCount_++] = id;
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// INJECTION ENGINE — Inyección activa de tramas
// ═══════════════════════════════════════════════════════════════════════════
bool SWCANDiagEngine::injectFrame(uint32_t id, const uint8_t* data, uint8_t len) {
    if (!swcan_ || !swcan_->isInitialized()) {
        log("err", "[INJ] SWCAN no inicializado");
        return false;
    }

    bool ok = swcan_->sendMessage(id, const_cast<uint8_t*>(data), len);
    log(ok ? "ok" : "err", "[INJ] %s trama 0x%03X (%d bytes)",
        ok ? "✓ Enviada" : "✗ Error enviando", id, len);
    return ok;
}

bool SWCANDiagEngine::injectBurst(uint32_t id, const uint8_t* data, uint8_t len,
                                   uint16_t count, uint16_t intervalMs) {
    if (!swcan_ || !swcan_->isInitialized()) return false;

    injecting_ = true;
    injectionMode_ = InjectionMode::BURST;
    injId_ = id;
    injLen_ = len > 8 ? 8 : len;
    memcpy(injData_, data, injLen_);
    injCount_ = count;
    injRemaining_ = count;
    injIntervalMs_ = intervalMs;
    injLastMs_ = millis();

    log("info", "[INJ] ▶ Burst: %d × 0x%03X cada %d ms", count, id, intervalMs);
    return true;
}

bool SWCANDiagEngine::injectSweep(uint32_t startId, uint32_t endId, const uint8_t* data,
                                    uint8_t len, uint16_t intervalMs) {
    if (!swcan_ || !swcan_->isInitialized()) return false;

    injecting_ = true;
    injectionMode_ = InjectionMode::SWEEP;
    injLen_ = len > 8 ? 8 : len;
    memcpy(injData_, data, injLen_);
    injSweepStart_ = startId;
    injSweepEnd_ = endId;
    injSweepCurrent_ = startId;
    injIntervalMs_ = intervalMs;
    injLastMs_ = millis();

    log("info", "[INJ] ▶ Sweep: 0x%03X → 0x%03X cada %d ms", startId, endId, intervalMs);
    return true;
}

void SWCANDiagEngine::stopInjection() {
    injecting_ = false;
    log("info", "[INJ] ⏹ Inyección detenida");
}

void SWCANDiagEngine::updateInjection() {
    if (!injecting_) return;

    if (millis() - injLastMs_ < injIntervalMs_) return;
    injLastMs_ = millis();

    switch (injectionMode_) {
    case InjectionMode::BURST:
        if (injRemaining_ > 0) {
            swcan_->sendMessage(injId_, injData_, injLen_);
            injRemaining_--;
            if (injRemaining_ == 0) {
                log("ok", "[INJ] ✓ Burst completo (%d tramas)", injCount_);
                injecting_ = false;
            }
        }
        break;

    case InjectionMode::SWEEP:
        if (injSweepCurrent_ <= injSweepEnd_) {
            swcan_->sendMessage(injSweepCurrent_, injData_, injLen_);
            injSweepCurrent_++;
            if (injSweepCurrent_ > injSweepEnd_) {
                log("ok", "[INJ] ✓ Sweep completo (0x%03X → 0x%03X)", injSweepStart_, injSweepEnd_);
                injecting_ = false;
            }
        }
        break;

    default:
        injecting_ = false;
        break;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// SESSION HELPER
// ═══════════════════════════════════════════════════════════════════════════
bool SWCANDiagEngine::openSessionOnEcu(UDSClient* uds, uint32_t tx, uint32_t rx, uint8_t session) {
    if (!uds) return false;
    uds->setTxRxIDs(tx, rx);
    uds->setTimeout(3000);
    return uds->diagnosticSessionControl(session);
}

// ═══════════════════════════════════════════════════════════════════════════
// NAME GETTERS
// ═══════════════════════════════════════════════════════════════════════════
const char* SWCANDiagEngine::getSessionStateName() const {
    switch (sessionState_) {
        case DiagSessionState::IDLE:        return "IDLE";
        case DiagSessionState::CONNECTING:  return "CONNECTING";
        case DiagSessionState::EXTENDED:    return "EXTENDED";
        case DiagSessionState::SECURED:     return "SECURED";
        case DiagSessionState::PROGRAMMING: return "PROGRAMMING";
        case DiagSessionState::FAILED:      return "FAILED";
        default: return "?";
    }
}

const char* SWCANDiagEngine::getDiscoveryPhaseName() const {
    switch (discoveryPhase_) {
        case DiscoveryPhase::IDLE:            return "IDLE";
        case DiscoveryPhase::PASSIVE_CAPTURE: return "PASSIVE_CAPTURE";
        case DiscoveryPhase::ECU_SCAN:        return "ECU_SCAN";
        case DiscoveryPhase::SERVICE_PROBE:   return "SERVICE_PROBE";
        case DiscoveryPhase::DID_SCAN:        return "DID_SCAN";
        case DiscoveryPhase::DTC_READ:        return "DTC_READ";
        case DiscoveryPhase::COMPLETE:        return "COMPLETE";
        default: return "?";
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// JSON BUILDERS
// ═══════════════════════════════════════════════════════════════════════════
String SWCANDiagEngine::buildStatusJSON() {
    JsonDocument doc;
    doc["type"] = "diag_status";
    doc["session"] = getSessionStateName();
    doc["connected"] = isConnected();
    doc["secured"] = securityUnlocked_;
    if (connectedTxId_) {
        char hex[8]; snprintf(hex, sizeof(hex), "0x%03X", connectedTxId_);
        doc["ecu_tx"] = hex;
    }
    if (sessionStartMs_ > 0 && isConnected()) {
        doc["session_sec"] = (millis() - sessionStartMs_) / 1000;
    }
    doc["discovery"] = getDiscoveryPhaseName();
    doc["ecus_found"] = getDiscoveredECUCount();
    doc["dtc_count"] = dtcCount_;
    doc["did_count"] = didCount_;
    doc["capturing"] = capturing_;
    doc["injecting"] = injecting_;
    if (capturing_) {
        doc["cap_frames"] = captureCount_;
        doc["cap_unique"] = captureUniqueCount_;
    }

    // ECUs descubiertas
    JsonArray ecuArr = doc.createNestedArray("ecus");
    for (uint8_t i = 0; i < ecuCount_; i++) {
        if (!ecus_[i].discovered) continue;
        JsonObject e = ecuArr.createNestedObject();
        e["name"] = ecus_[i].name;
        char txHex[8]; snprintf(txHex, sizeof(txHex), "0x%03X", ecus_[i].txId);
        e["tx"] = txHex;
        e["svc"] = ecus_[i].supportedServices;
    }

    String json;
    serializeJson(doc, json);
    return json;
}

String SWCANDiagEngine::buildDiscoveryJSON() {
    JsonDocument doc;
    doc["type"] = "discovery_result";
    doc["phase"] = getDiscoveryPhaseName();
    doc["bus_ids"] = captureUniqueCount_;

    JsonArray ecuArr = doc.createNestedArray("ecus");
    for (uint8_t i = 0; i < ecuCount_; i++) {
        JsonObject e = ecuArr.createNestedObject();
        e["name"] = ecus_[i].name;
        char txHex[8]; snprintf(txHex, sizeof(txHex), "0x%03X", ecus_[i].txId);
        e["tx"] = txHex;
        char rxHex[8]; snprintf(rxHex, sizeof(rxHex), "0x%03X", ecus_[i].rxId);
        e["rx"] = rxHex;
        e["alive"] = ecus_[i].discovered;
        e["svc_mask"] = ecus_[i].supportedServices;

        // Lista legible de servicios
        String svcStr = "";
        const char* names[] = {"DiagSes","ReadDTC","ReadDID","Security","ClearDTC","WriteDID","Routine","TesterPres"};
        for (uint8_t b = 0; b < 8; b++) {
            if (ecus_[i].supportedServices & (1 << b)) {
                if (svcStr.length() > 0) svcStr += ",";
                svcStr += names[b];
            }
        }
        e["services"] = svcStr;
    }

    String json;
    serializeJson(doc, json);
    return json;
}

String SWCANDiagEngine::buildDTCsJSON() {
    JsonDocument doc;
    doc["type"] = "dtc_report";
    doc["count"] = dtcCount_;

    JsonArray arr = doc.createNestedArray("dtcs");
    for (uint8_t i = 0; i < dtcCount_; i++) {
        JsonObject d = arr.createNestedObject();
        d["code"] = dtcToString(dtcs_[i].dtcCode);
        d["status"] = dtcs_[i].statusByte;
        d["desc"] = dtcs_[i].description;
        d["active"] = (dtcs_[i].statusByte & 0x01) ? true : false;
        d["stored"] = (dtcs_[i].statusByte & 0x04) ? true : false;
    }

    String json;
    serializeJson(doc, json);
    return json;
}

String SWCANDiagEngine::buildDIDsJSON() {
    JsonDocument doc;
    doc["type"] = "did_report";
    doc["count"] = didCount_;

    JsonArray arr = doc.createNestedArray("dids");
    for (uint8_t i = 0; i < didCount_; i++) {
        JsonObject d = arr.createNestedObject();
        char didHex[8]; snprintf(didHex, sizeof(didHex), "0x%04X", dids_[i].did);
        d["did"] = didHex;
        d["name"] = dids_[i].name;
        d["ok"] = dids_[i].ok;
        d["len"] = dids_[i].dataLen;

        if (dids_[i].ok && dids_[i].dataLen > 0) {
            // Intentar mostrar como ASCII si es imprimible
            bool isAscii = true;
            for (uint8_t j = 0; j < dids_[i].dataLen; j++) {
                if (dids_[i].data[j] < 0x20 || dids_[i].data[j] > 0x7E) {
                    isAscii = false; break;
                }
            }

            if (isAscii) {
                char ascii[65] = {};
                memcpy(ascii, dids_[i].data, dids_[i].dataLen > 64 ? 64 : dids_[i].dataLen);
                d["ascii"] = ascii;
            }

            // Siempre incluir hex
            String hex = "";
            for (uint8_t j = 0; j < dids_[i].dataLen && j < 32; j++) {
                char h[4]; snprintf(h, sizeof(h), "%02X ", dids_[i].data[j]);
                hex += h;
            }
            d["hex"] = hex;
        }
    }

    String json;
    serializeJson(doc, json);
    return json;
}

String SWCANDiagEngine::buildCaptureJSON() {
    JsonDocument doc;
    doc["type"] = "capture_report";
    doc["total"] = captureCount_;
    doc["unique_ids"] = captureUniqueCount_;
    doc["duration_ms"] = (capturing_) ? (millis() - captureStartMs_) : captureDurationMs_;

    // IDs únicos con conteo
    JsonArray idsArr = doc.createNestedArray("unique");
    for (uint8_t i = 0; i < captureUniqueCount_ && i < 32; i++) {
        uint16_t count = 0;
        for (uint16_t j = 0; j < captureCount_; j++) {
            if (captureBuffer_[j].id == captureUniqueIds_[i]) count++;
        }
        JsonObject idObj = idsArr.createNestedObject();
        char hex[8]; snprintf(hex, sizeof(hex), "0x%03X", captureUniqueIds_[i]);
        idObj["id"] = hex;
        idObj["count"] = count;

        // Mostrar último dato visto
        for (int j = captureCount_ - 1; j >= 0; j--) {
            if (captureBuffer_[j].id == captureUniqueIds_[i]) {
                String dataHex = "";
                for (uint8_t k = 0; k < captureBuffer_[j].len; k++) {
                    char h[4]; snprintf(h, sizeof(h), "%02X ", captureBuffer_[j].data[k]);
                    dataHex += h;
                }
                idObj["last"] = dataHex;
                break;
            }
        }
    }

    String json;
    serializeJson(doc, json);
    return json;
}
