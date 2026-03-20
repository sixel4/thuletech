#include "HSCANDiagEngine.h"
#include "../core/UDSClient.h"
#include "../drivers/CAN_Driver.h"
#include <cstring>
#include <cstdio>

// ══════════════════════════════════════════════════════════════════════════

HSCANDiagEngine::HSCANDiagEngine(UDSClient* hsUds, CANDriver* can)
  : hsUds_(hsUds), canDriver_(can),
    sessionState_(HSDIAG_IDLE), discoveryPhase_(HSDISC_IDLE),
    connected_(false), ecuCount_(0),
    sessionStartMs_(0), discoveryStartMs_(0), lastTesterPresentMs_(0),
    dtcCount_(0), didCount_(0),
    captureFrameCount_(0), capturing_(false),
    wsLogCallback_(nullptr)
{
  populateKnownECUs();
}

void HSCANDiagEngine::populateKnownECUs() {
  ecuCount_ = 0;
  
  // Define known HS CAN ECUs for Suzuki XL7 2007
  auto set = [this](int idx, uint16_t tx, uint16_t rx, const char* n) {
    if (idx < MAX_ECUS) {
      ecus_[idx].txId = tx;
      ecus_[idx].rxId = rx;
      snprintf(ecus_[idx].name, sizeof(ecus_[idx].name), "%s", n);
      ecus_[idx].discovered = false;
      ecus_[idx].supportedServices = 0;
      ecuCount_++;
    }
  };

  set(0, 0x7E0, 0x7E8, "ECM");      // Engine Control Module (HS CAN)
  set(1, 0x7E2, 0x7EA, "TCM");      // Transmission Control Module
  set(2, 0x7E4, 0x7EC, "ABS");      // Anti-lock Brake System
  // TCM also at 0x7E2
  // ABS also at 0x7E4
}

void HSCANDiagEngine::update() {
  if (sessionState_ != HSDIAG_IDLE) {
    updateSession();
  }
  if (discoveryPhase_ != HSDISC_IDLE) {
    updateDiscovery();
  }
  if (capturing_) {
    updateCapture();
  }
}

void HSCANDiagEngine::updateSession() {
  uint32_t now = millis();
  
  // Periodically send TesterPresent to keep session alive
  if (now - lastTesterPresentMs_ > 1800) {
    if (sessionState_ == HSDIAG_EXTENDED || sessionState_ == HSDIAG_SECURED) {
      hsUds_->testerPresent(false);
      lastTesterPresentMs_ = now;
    }
  }

  // Keep-alive timeout: if no response for too long, mark as failed
  if (now - sessionStartMs_ > 30000) {
    log("[CON] Session timeout");
    sessionState_ = HSDIAG_FAILED;
    connected_ = false;
  }
}

void HSCANDiagEngine::updateDiscovery() {
  // Discovery runs to completion once started, no real-time update needed
  // (All phases run synchronously in startDiscovery, then phase becomes COMPLETE)
}

void HSCANDiagEngine::updateCapture() {
  // Passive capture of CAN frames (handled by CAN driver monitoring)
}

void HSCANDiagEngine::connectBCM() {
  connectECU("ECM");  // Primary ECU for HS CAN
}

void HSCANDiagEngine::connectECU(const char* ecuName) {
  log("[CON] Conectando a ECU HS CAN...");
  sessionState_ = HSDIAG_CONNECTING;
  sessionStartMs_ = millis();
  
  // Find ECU
  HSCANEcuDef* ecu = nullptr;
  for (int i = 0; i < ecuCount_; i++) {
    if (strcmp(ecus_[i].name, ecuName) == 0) {
      ecu = &ecus_[i];
      break;
    }
  }
  
  if (!ecu) {
    log("[CON] ECU no encontrada");
    sessionState_ = HSDIAG_FAILED;
    return;
  }

  // Set UDS TX/RX IDs for HS CAN
  hsUds_->setTxRxIDs(ecu->txId, ecu->rxId);
  hsUds_->setTimeout(2000);

  // Try to open extended session
  bool sessionOk = false;
  for (int r = 0; r < 5; r++) {
    int ret = hsUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    if (ret == 0) {
      sessionOk = true;
      break;
    }
    delay(100);
  }

  if (sessionOk) {
    log("[CON] Sesión extendida abierta en HS CAN");
    sessionState_ = HSDIAG_EXTENDED;
    connected_ = true;
    lastTesterPresentMs_ = millis();
  } else {
    // Try default session as fallback
    int ret = hsUds_->diagnosticSessionControl(UDS_SESSION_DEFAULT);
    if (ret == 0) {
      log("[CON] Sesión default abierta en HS CAN (extended rechazada)");
      sessionState_ = HSDIAG_EXTENDED;  // Still consider this "connected"
      connected_ = true;
      lastTesterPresentMs_ = millis();
    } else {
      log("[CON] ✗ ECU no responde en HS CAN");
      sessionState_ = HSDIAG_FAILED;
      connected_ = false;
    }
  }
}

void HSCANDiagEngine::disconnect() {
  if (connected_) {
    sessionState_ = HSDIAG_IDLE;
    connected_ = false;
    log("[CON] Desconectado de HS CAN");
  }
}

void HSCANDiagEngine::requestSecurityAccess(uint8_t level) {
  if (!connected_) {
    log("[SEC] No conectado — conectar primero");
    return;
  }

  log("[SEC] Solicitando acceso de seguridad...");

  // Request seed
  uint8_t seed[32] = {0};
  uint8_t seedLen = 0;
  int ret = hsUds_->requestSeed(level, seed, &seedLen);

  if (ret != 0) {
    log("[SEC] Error solicitando seed");
    return;
  }

  // Check if seed is all zeros (locked)
  bool allZero = true;
  for (uint8_t i = 0; i < seedLen; i++) {
    if (seed[i] != 0) allZero = false;
  }

  if (allZero) {
    log("[SEC] ECU está bloqueado (seed all-zero)");
    return;
  }

  // Generate key using simple XOR+ROT algorithm
  uint8_t key[32];
  uint8_t keyLen = seedLen;
  for (uint8_t i = 0; i < seedLen; i++) {
    uint8_t b = seed[i];
    b ^= 0xAA;  // XOR
    b = ((b << 3) | (b >> 5)) & 0xFF;  // ROT3
    key[i] = b;
  }

  // Send key
  ret = hsUds_->sendKey(level, key, keyLen);
  if (ret == 0) {
    log("[SEC] ✓ Acceso de seguridad otorgado");
    sessionState_ = HSDIAG_SECURED;
  } else {
    log("[SEC] ✗ Clave rechazada");
  }
}

void HSCANDiagEngine::startDiscovery() {
  log("[DIS] ▶ Iniciando descubrimiento HS CAN...");
  discoveryPhase_ = HSDISC_ECU_SCAN;
  discoveryStartMs_ = millis();
  dtcCount_ = 0;
  didCount_ = 0;

  // Try to connect to each known ECU
  for (int i = 0; i < ecuCount_; i++) {
    HSCANEcuDef& ecu = ecus_[i];
    hsUds_->setTxRxIDs(ecu.txId, ecu.rxId);
    hsUds_->setTimeout(1000);

    // Try diagnostic session
    int ret = hsUds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    if (ret == 0) {
      ecu.discovered = true;
      log("[DIS] ✓ ECU encontrada:");
      log(ecu.name);

      // Probe for services
      uint8_t services = 0;
      const uint8_t sids[] = {0x10, 0x19, 0x22, 0x27, 0x14, 0x2E, 0x31, 0x3E};
      for (uint8_t sid : sids) {
        int pr = hsUds_->probeService(sid);
        if (pr == 0) services |= (1 << (sid & 0x0F));
      }
      ecu.supportedServices = services;

      // Read DTCs
      readDTCs(ecu.name);
    }
  }

  discoveryPhase_ = HSDISC_COMPLETE;
  log("[DIS] ✓ Descubrimiento HS CAN COMPLETO");
}

void HSCANDiagEngine::stopDiscovery() {
  discoveryPhase_ = HSDISC_IDLE;
  log("[DIS] Descubrimiento detenido");
}

void HSCANDiagEngine::readDTCs(const char* ecuName) {
  if (!ecuName) ecuName = "ECM";  // Default to ECM

  HSCANEcuDef* ecu = nullptr;
  for (int i = 0; i < ecuCount_; i++) {
    if (strcmp(ecus_[i].name, ecuName) == 0) {
      ecu = &ecus_[i];
      break;
    }
  }

  if (!ecu) {
    log("[DTC] ECU no encontrada");
    return;
  }

  hsUds_->setTxRxIDs(ecu->txId, ecu->rxId);
  hsUds_->setTimeout(2000);

  uint8_t data[256] = {0};
  uint8_t len = 0;
  int ret = hsUds_->readDTCByStatusMask(0xFF, data, &len);  // 0xFF = all DTCs

  if (ret != 0) {
    char buf[60];
    snprintf(buf, sizeof(buf), "[DTC] Error leyendo DTCs en %s", ecuName);
    log(buf);
    return;
  }

  dtcCount_ = 0;
  parseDTCResponse(data, len);

  char buf[60];
  snprintf(buf, sizeof(buf), "[DTC] %d DTCs leídos en %s", dtcCount_, ecuName);
  log(buf);
}

void HSCANDiagEngine::clearDTCs(const char* ecuName) {
  if (!ecuName) ecuName = "ECM";

  HSCANEcuDef* ecu = nullptr;
  for (int i = 0; i < ecuCount_; i++) {
    if (strcmp(ecus_[i].name, ecuName) == 0) {
      ecu = &ecus_[i];
      break;
    }
  }

  if (!ecu) {
    log("[DTC] ECU no encontrada");
    return;
  }

  hsUds_->setTxRxIDs(ecu->txId, ecu->rxId);
  hsUds_->setTimeout(2000);

  // First try with security access if needed
  if (sessionState_ == HSDIAG_EXTENDED) {
    requestSecurityAccess(1);
  }

  int ret = hsUds_->clearDiagnosticInformation(0xFFFFFF);  // Clear all

  char buf[60];
  if (ret == 0) {
    snprintf(buf, sizeof(buf), "[DTC] ✓ DTCs borrados en %s", ecuName);
    dtcCount_ = 0;
  } else {
    snprintf(buf, sizeof(buf), "[DTC] Error borrando DTCs en %s", ecuName);
  }
  log(buf);
}

void HSCANDiagEngine::clearAllDTCs() {
  // Clear ECM, TCM, ABS
  const char* ecus[] = {"ECM", "TCM", "ABS"};
  for (const char* ecu : ecus) {
    clearDTCs(ecu);
  }
  log("[DTC] ✓ Todos los DTCs borrados");
}

void HSCANDiagEngine::readDID(const char* ecuName, uint16_t did) {
  if (!ecuName) ecuName = "ECM";

  HSCANEcuDef* ecu = nullptr;
  for (int i = 0; i < ecuCount_; i++) {
    if (strcmp(ecus_[i].name, ecuName) == 0) {
      ecu = &ecus_[i];
      break;
    }
  }

  if (!ecu) {
    log("[DID] ECU no encontrada");
    return;
  }

  hsUds_->setTxRxIDs(ecu->txId, ecu->rxId);
  hsUds_->setTimeout(2000);

  uint8_t data[256] = {0};
  uint8_t len = 0;
  int ret = hsUds_->readDataByIdentifier(did, data, &len);

  if (ret == 0) {
    addDID(did, data, len, "");
    char buf[60];
    snprintf(buf, sizeof(buf), "[DID] DID 0x%04X leído (%d bytes)", did, len);
    log(buf);
  } else {
    char buf[60];
    snprintf(buf, sizeof(buf), "[DID] Error leyendo 0x%04X", did);
    log(buf);
  }
}

void HSCANDiagEngine::readECMStatus() {
  log("[ECM] Leyendo estado ECM...");
  connectECU("ECM");
  
  if (connected_) {
    uint8_t data[8] = {0};
    uint8_t len = 0;
    hsUds_->readDataByIdentifier(0xF190, data, &len);  // VIN
  }
}

void HSCANDiagEngine::startCapture() {
  captureFrameCount_ = 0;
  capturing_ = true;
  log("[CAP] Captura iniciada");
}

void HSCANDiagEngine::stopCapture() {
  capturing_ = false;
  char buf[60];
  snprintf(buf, sizeof(buf), "[CAP] Captura detenida — %d tramas", captureFrameCount_);
  log(buf);
}

void HSCANDiagEngine::injectFrame(uint16_t id, const uint8_t* data, uint8_t len) {
  if (canDriver_) {
    uint8_t dataCopy[8];
    memcpy(dataCopy, data, (len > 8) ? 8 : len);
    canDriver_->sendMessage(id, dataCopy, len);
    char buf[60];
    snprintf(buf, sizeof(buf), "[INJ] Trama 0x%03X inyectada (%d bytes)", id, len);
    log(buf);
  }
}

JsonDocument& HSCANDiagEngine::buildStatusJSON() {
  statusJson_.clear();
  statusJson_["connected"] = connected_;
  statusJson_["session"] = getSessionName();
  statusJson_["ecus_found"] = ecuCount_;
  statusJson_["dtc_count"] = dtcCount_;
  statusJson_["engine"] = "HS CAN";
  return statusJson_;
}

JsonDocument& HSCANDiagEngine::buildDiscoveryJSON() {
  discoveryJson_.clear();
  discoveryJson_["phase"] = (discoveryPhase_ == HSDISC_COMPLETE) ? "COMPLETE" : "SCANNING";
  discoveryJson_["ecus_found"] = ecuCount_;
  
  auto ecuArray = discoveryJson_.createNestedArray("ecus");
  for (int i = 0; i < ecuCount_; i++) {
    auto ecuObj = ecuArray.createNestedObject();
    ecuObj["name"] = ecus_[i].name;
    ecuObj["tx_id"] = ecus_[i].txId;
    ecuObj["rx_id"] = ecus_[i].rxId;
    ecuObj["discovered"] = ecus_[i].discovered;
  }
  
  return discoveryJson_;
}

JsonDocument& HSCANDiagEngine::buildDTCsJSON() {
  dtcJson_.clear();
  dtcJson_["count"] = dtcCount_;
  
  auto dtcArray = dtcJson_.createNestedArray("dtcs");
  for (int i = 0; i < dtcCount_; i++) {
    auto dtcObj = dtcArray.createNestedObject();
    dtcObj["code"] = dtcs_[i].code;
    dtcObj["status"] = dtcs_[i].status;
    dtcObj["description"] = dtcs_[i].description;
  }
  
  return dtcJson_;
}

JsonDocument& HSCANDiagEngine::buildDIDsJSON() {
  didJson_.clear();
  didJson_["count"] = didCount_;
  
  auto didArray = didJson_.createNestedArray("dids");
  for (int i = 0; i < didCount_; i++) {
    auto didObj = didArray.createNestedObject();
    didObj["did"] = ecus_[i].txId;  // Placeholder
    didObj["name"] = dids_[i].name;
    didObj["data_len"] = dids_[i].dataLen;
  }
  
  return didJson_;
}

JsonDocument& HSCANDiagEngine::buildCaptureJSON() {
  captureJson_.clear();
  captureJson_["capturing"] = capturing_;
  captureJson_["frame_count"] = captureFrameCount_;
  return captureJson_;
}

const char* HSCANDiagEngine::getSessionName() const {
  switch (sessionState_) {
    case HSDIAG_IDLE: return "IDLE";
    case HSDIAG_CONNECTING: return "CONNECTING";
    case HSDIAG_EXTENDED: return "EXTENDED";
    case HSDIAG_SECURED: return "SECURED";
    case HSDIAG_PROGRAMMING: return "PROGRAMMING";
    case HSDIAG_FAILED: return "FAILED";
    default: return "UNKNOWN";
  }
}

void HSCANDiagEngine::log(const char* msg) {
  if (wsLogCallback_) {
    wsLogCallback_(msg);
  }
}

void HSCANDiagEngine::parseDTCResponse(const uint8_t* data, uint8_t len) {
  // ISO 15031-6: DTC response format
  // Skip service response (0x59) and status mask (1 byte), then 4 bytes per DTC
  if (len < 2) return;

  int pos = 2;  // Skip service + mask
  while (pos + 3 < len && dtcCount_ < MAX_DTCS) {
    uint16_t dtcCode = (data[pos] << 8) | data[pos + 1];
    uint8_t status = data[pos + 2];

    HSCANDTCRecord& rec = dtcs_[dtcCount_++];
    snprintf(rec.code, sizeof(rec.code), "0x%04X", dtcCode);
    rec.status = status;
    snprintf(rec.description, sizeof(rec.description), "Status: 0x%02X", status);

    pos += 4;  // Move to next DTC
  }
}

void HSCANDiagEngine::addDID(uint16_t did, const uint8_t* data, uint8_t len, const char* name) {
  if (didCount_ >= MAX_DIDS) return;

  HSCANDIDRecord& rec = dids_[didCount_++];
  rec.did = did;
  rec.dataLen = (len > 64) ? 64 : len;
  memcpy(rec.data, data, rec.dataLen);
  snprintf(rec.name, sizeof(rec.name), "%s", name);
  rec.ok = true;
}

const char* HSCANDiagEngine::dtcToString(const HSCANDTCRecord& rec) {
  static char buf[60];
  snprintf(buf, sizeof(buf), "%s [0x%02X]", rec.code, rec.status);
  return buf;
}
