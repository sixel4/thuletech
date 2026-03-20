/*
 * SWCANDiagEngine.h — Motor de diagnóstico UDS sobre SWCAN (LS GMLAN 33.3k)
 * ThuleTech HackTools v5.0
 *
 * Resuelve:
 *  - Conexión real a BCM via UDS (0x7E1 / 0x7E9)
 *  - Descubrimiento de ECUs y servicios en bus SWCAN
 *  - Gestión sólida de sesiones UDS + TesterPresent
 *  - Lectura/borrado de DTCs reales en BCM + ECM
 *  - Captura pasiva + inyección activa de tramas
 *  - Lectura de DIDs de inmobilizador (D001-D020, F190, etc.)
 */
#ifndef SWCAN_DIAG_ENGINE_H
#define SWCAN_DIAG_ENGINE_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include "core/UDSClient.h"
#include "drivers/SWCAN_Driver.h"

// ── ECU conocidas en SWCAN XL7 2007 ──────────────────────────────────────
struct SWCANEcuDef {
    uint32_t txId;
    uint32_t rxId;
    char     name[12];
    bool discovered;
    uint8_t supportedServices;    // bitmask: bit0=0x10, bit1=0x19, bit2=0x22, bit3=0x27, bit4=0x14, bit5=0x2E, bit6=0x31, bit7=0x3E
};

// ── DTC Record ──────────────────────────────────────────────────────────
struct DTCRecord {
    uint32_t dtcCode;             // 3-byte DTC
    uint8_t  statusByte;          // DTC status
    char     description[40];     // human-readable
};

// ── DID Record ──────────────────────────────────────────────────────────
struct DIDRecord {
    uint16_t did;
    uint8_t  data[64];
    uint8_t  dataLen;
    char     name[24];
    bool     ok;
};

// ── Captured Frame ──────────────────────────────────────────────────────
struct CapturedFrame {
    uint32_t timestamp;
    uint32_t id;
    uint8_t  data[8];
    uint8_t  len;
};

// ── Service Probe Result ────────────────────────────────────────────────
struct ServiceProbe {
    uint8_t     sid;
    const char* name;
    bool        supported;
    bool        responded;
    uint8_t     nrc;
};

// ── Session State ───────────────────────────────────────────────────────
enum class DiagSessionState : uint8_t {
    IDLE,
    CONNECTING,
    EXTENDED,
    SECURED,
    PROGRAMMING,
    FAILED
};

// ── Discovery Phase ─────────────────────────────────────────────────────
enum class DiscoveryPhase : uint8_t {
    IDLE,
    PASSIVE_CAPTURE,
    ECU_SCAN,
    SERVICE_PROBE,
    DID_SCAN,
    DTC_READ,
    COMPLETE
};

// ── Inyección Mode ──────────────────────────────────────────────────────
enum class InjectionMode : uint8_t {
    SINGLE,         // una sola trama
    BURST,          // ráfaga repetida
    SWEEP           // barrido de IDs
};

// ═════════════════════════════════════════════════════════════════════════
class SWCANDiagEngine {
public:
    static constexpr uint8_t MAX_ECUS = 12;
    static constexpr uint8_t MAX_DTCS = 32;
    static constexpr uint8_t MAX_DIDS = 20;
    static constexpr uint16_t MAX_CAPTURE_FRAMES = 500;
    static constexpr uint8_t MAX_SERVICE_PROBES = 12;

    SWCANDiagEngine(UDSClient* swcanUds, UDSClient* hsUds, SWCANDriver* swcan);

    // ── Lifecycle ──
    void update();                      // llamar en loop()

    // ── BCM Connection ──
    bool connectBCM();                  // establecer sesión extendida con BCM
    bool connectECU(uint32_t txId, uint32_t rxId);
    void disconnect();
    bool isConnected() const { return sessionState_ == DiagSessionState::EXTENDED || sessionState_ == DiagSessionState::SECURED; }
    DiagSessionState getSessionState() const { return sessionState_; }

    // ── Security Access ──
    bool requestSecurityAccess(uint8_t level = 0x01);

    // ── Discovery ──
    bool startDiscovery();              // escaneo completo del bus
    void stopDiscovery();
    bool isDiscoveryRunning() const { return discoveryPhase_ != DiscoveryPhase::IDLE; }
    DiscoveryPhase getDiscoveryPhase() const { return discoveryPhase_; }

    // ── DTC Operations ──
    bool readDTCs(uint32_t txId, uint32_t rxId);     // leer DTCs de una ECU
    bool readBCMDTCs();                                // atajo para BCM
    bool readECMDTCs();                                // atajo para ECM (HS CAN)
    bool clearDTCs(uint32_t txId, uint32_t rxId);     // borrar DTCs de una ECU
    bool clearBCMDTCs();                               // borrar DTCs BCM via HS CAN
    bool clearECMDTCs();                               // borrar DTCs ECM via HS CAN
    bool clearAllDTCs();                               // borrar BCM + ECM + todos

    // ── DID Operations ──
    bool readDID(uint32_t txId, uint32_t rxId, uint16_t did);
    bool readImmoDIDs();                               // leer D001-D020 del BCM
    bool readBCMConfig();                              // VIN, Part#, etc.

    // ── Capture Engine ──
    bool startCapture(uint32_t durationMs = 10000);
    void stopCapture();
    bool isCapturing() const { return capturing_; }
    uint16_t getCapturedCount() const { return captureCount_; }

    // ── Injection Engine ──
    bool injectFrame(uint32_t id, const uint8_t* data, uint8_t len);
    bool injectBurst(uint32_t id, const uint8_t* data, uint8_t len, uint16_t count, uint16_t intervalMs);
    bool injectSweep(uint32_t startId, uint32_t endId, const uint8_t* data, uint8_t len, uint16_t intervalMs);
    void stopInjection();
    bool isInjecting() const { return injecting_; }

    // ── Service Probing ──
    uint8_t probeServices(uint32_t txId, uint32_t rxId);

    // ── JSON Builders ──
    String buildStatusJSON();
    String buildDiscoveryJSON();
    String buildDTCsJSON();
    String buildDIDsJSON();
    String buildCaptureJSON();

    // ── Getters ──
    uint8_t getDiscoveredECUCount() const { return ecuCount_; }
    const SWCANEcuDef* getECUs() const { return ecus_; }
    uint8_t getDTCCount() const { return dtcCount_; }
    const DTCRecord* getDTCs() const { return dtcs_; }
    uint8_t getDIDCount() const { return didCount_; }
    const DIDRecord* getDIDs() const { return dids_; }
    const char* getSessionStateName() const;
    const char* getDiscoveryPhaseName() const;

    // ── wsLog callback ──
    using WsLogCb = void(*)(const char* level, const char* msg);
    void setWsLogCallback(WsLogCb cb) { wsLog_ = cb; }

private:
    // ── Internal helpers ──
    void updateSession();
    void updateDiscovery();
    void updateCapture();
    void updateInjection();
    void log(const char* level, const char* fmt, ...);
    bool openSessionOnEcu(UDSClient* uds, uint32_t tx, uint32_t rx, uint8_t session);
    void parseDTCResponse(const uint8_t* data, uint8_t len, uint32_t ecuTxId);
    void addDID(uint16_t did, const char* name, const uint8_t* data, uint8_t len, bool ok);
    String dtcToString(uint32_t dtcCode);

    // ── Known SWCAN ECUs for XL7 2007 ──
    void populateKnownECUs();

    // ── Discovery steps ──
    void discoveryPassiveCapture();
    void discoveryEcuScan();
    void discoveryServiceProbe();
    void discoveryDIDScan();
    void discoveryDTCRead();

    // ── Objects ──
    UDSClient*    swcanUds_;
    UDSClient*    hsUds_;
    SWCANDriver*  swcan_;
    WsLogCb       wsLog_ = nullptr;

    // ── Session Management ──
    DiagSessionState sessionState_ = DiagSessionState::IDLE;
    uint32_t connectedTxId_ = 0;
    uint32_t connectedRxId_ = 0;
    uint32_t lastTesterPresent_ = 0;
    uint32_t sessionStartMs_ = 0;
    uint8_t  sessionRetries_ = 0;
    bool     securityUnlocked_ = false;

    // ── Discovery ──
    DiscoveryPhase discoveryPhase_ = DiscoveryPhase::IDLE;
    uint32_t discoveryStepMs_ = 0;
    uint8_t  discoveryEcuIdx_ = 0;
    SWCANEcuDef ecus_[MAX_ECUS];
    uint8_t  ecuCount_ = 0;

    // ── DTCs ──
    DTCRecord dtcs_[MAX_DTCS];
    uint8_t   dtcCount_ = 0;
    uint32_t  lastDtcEcuTx_ = 0;

    // ── DIDs ──
    DIDRecord dids_[MAX_DIDS];
    uint8_t   didCount_ = 0;

    // ── Capture ──
    bool          capturing_ = false;
    uint32_t      captureStartMs_ = 0;
    uint32_t      captureDurationMs_ = 0;
    CapturedFrame captureBuffer_[MAX_CAPTURE_FRAMES];
    uint16_t      captureCount_ = 0;
    uint32_t      captureUniqueIds_[64];
    uint8_t       captureUniqueCount_ = 0;

    // ── Injection ──
    bool          injecting_ = false;
    InjectionMode injectionMode_ = InjectionMode::SINGLE;
    uint32_t      injId_ = 0;
    uint8_t       injData_[8] = {};
    uint8_t       injLen_ = 0;
    uint16_t      injCount_ = 0;
    uint16_t      injRemaining_ = 0;
    uint16_t      injIntervalMs_ = 100;
    uint32_t      injLastMs_ = 0;
    uint32_t      injSweepStart_ = 0;
    uint32_t      injSweepEnd_ = 0;
    uint32_t      injSweepCurrent_ = 0;

    // ── Service probes ──
    ServiceProbe probes_[MAX_SERVICE_PROBES];
    uint8_t      probeCount_ = 0;
};

#endif // SWCAN_DIAG_ENGINE_H
