#pragma once

#include "../core/UDSClient.h"
#include "../drivers/CAN_Driver.h"
#include <ArduinoJson.h>

// ══════════════════════════════════════════════════════════════════════════
// HS CAN (500kbps) Diagnostic Engine — ECM/TCM/ABS on HS CAN
// ══════════════════════════════════════════════════════════════════════════

struct HSCANEcuDef {
  uint16_t txId;              // Request ID (0x7E0=ECM, 0x7E2=TCM, 0x7E4=ABS)
  uint16_t rxId;              // Response ID (0x7E8, 0x7EA, 0x7EC)
  char name[12];              // "ECM", "TCM", "ABS"
  bool discovered;
  uint8_t supportedServices;  // Bitmask of supported UDS services
};

struct HSCANDTCRecord {
  char code[8];
  uint8_t status;
  char description[40];
};

struct HSCANDIDRecord {
  uint16_t did;
  uint8_t data[64];
  uint8_t dataLen;
  char name[24];
  bool ok;
};

struct HSCANCapturedFrame {
  uint32_t timestamp;
  uint16_t id;
  uint8_t data[8];
  uint8_t len;
};

enum HSCANDiagSessionState {
  HSDIAG_IDLE,
  HSDIAG_CONNECTING,
  HSDIAG_EXTENDED,
  HSDIAG_SECURED,
  HSDIAG_PROGRAMMING,
  HSDIAG_FAILED
};

enum HSCANDiscoveryPhase {
  HSDISC_IDLE,
  HSDISC_PASSIVE_CAPTURE,
  HSDISC_ECU_SCAN,
  HSDISC_SERVICE_PROBE,
  HSDISC_DID_SCAN,
  HSDISC_DTC_READ,
  HSDISC_COMPLETE
};

class HSCANDiagEngine {
public:
  // Constants
  static constexpr int MAX_ECUS = 6;
  static constexpr int MAX_DTCS = 32;
  static constexpr int MAX_DIDS = 16;
  static constexpr int MAX_CAPTURE_FRAMES = 500;

  // Constructor
  HSCANDiagEngine(UDSClient* hsUds, CANDriver* can);

  // Lifecycle
  void update();

  // Connection
  void connectBCM();
  void connectECU(const char* ecuName);  // "ECM", "TCM", "ABS"
  void disconnect();
  bool isConnected() const { return connected_; }

  // Session
  void requestSecurityAccess(uint8_t level = 1);
  const char* getSessionName() const;

  // Discovery
  void startDiscovery();
  void stopDiscovery();

  // DTCs
  void readDTCs(const char* ecuName = nullptr);
  void clearDTCs(const char* ecuName = nullptr);
  void clearAllDTCs();

  // DIDs
  void readDID(const char* ecuName, uint16_t did);
  void readECMStatus();

  // Capture
  void startCapture();
  void stopCapture();

  // Injection
  void injectFrame(uint16_t id, const uint8_t* data, uint8_t len);

  // Status
  JsonDocument& buildStatusJSON();
  JsonDocument& buildDiscoveryJSON();
  JsonDocument& buildDTCsJSON();
  JsonDocument& buildDIDsJSON();
  JsonDocument& buildCaptureJSON();

  // Callback for WebSocket logs
  void setWsLogCallback(void (*cb)(const char*)) { wsLogCallback_ = cb; }

private:
  // State
  UDSClient* hsUds_;
  CANDriver* canDriver_;
  HSCANDiagSessionState sessionState_;
  HSCANDiscoveryPhase discoveryPhase_;
  
  bool connected_;
  HSCANEcuDef ecus_[MAX_ECUS];
  int ecuCount_;

  uint32_t sessionStartMs_;
  uint32_t discoveryStartMs_;
  uint32_t lastTesterPresentMs_;

  HSCANDTCRecord dtcs_[MAX_DTCS];
  int dtcCount_;

  HSCANDIDRecord dids_[MAX_DIDS];
  int didCount_;

  HSCANCapturedFrame captureFrames_[MAX_CAPTURE_FRAMES];
  int captureFrameCount_;
  bool capturing_;

  JsonDocument statusJson_;
  JsonDocument discoveryJson_;
  JsonDocument dtcJson_;
  JsonDocument didJson_;
  JsonDocument captureJson_;

  void (*wsLogCallback_)(const char*);

  // Internal methods
  void updateSession();
  void updateDiscovery();
  void updateCapture();

  void log(const char* msg);
  void openSessionOnEcu(const char* ecuName);
  void populateKnownECUs();
  void parseDTCResponse(const uint8_t* data, uint8_t len);
  void addDID(uint16_t did, const uint8_t* data, uint8_t len, const char* name);
  const char* dtcToString(const HSCANDTCRecord& rec);
};
