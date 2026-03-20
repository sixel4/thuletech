#ifndef TDM_SECURITY_H
#define TDM_SECURITY_H

#include <Arduino.h>
#include <Preferences.h>

// ============================================================================
// TDM Security Module — Suzuki XL7 (GM Theta SWCAN 33.3kbps)
// Handles: Key generation, NVS persistence, cycle counter, security events
// ============================================================================

// Whitelist IDs — Solo estos pasan el filtro
#define TDM_ID_BCM_REQUEST   0x241  // BCM Challenge/Request
#define TDM_ID_TDM_RESPONSE  0x641  // TDM Response
#define TDM_ID_PRESENCE      0x621  // TDM Presence/Wake-up
#define TDM_ID_SECURITY_STS  0x1F9  // Security Status (luz antirrobo)
#define TDM_ID_IMMOBILIZER   0x0F8  // Immobilizer Status
#define TDM_ID_IGNITION      0x1F1  // Ignition / Key Position
// Key Learning 0x4D* (PK3+ pairing protocol)
#define TDM_ID_KL_START      0x4D1  // KL START → BCM
#define TDM_ID_KL_CHALLENGE  0x4D2  // KL CHALLENGE ← BCM
#define TDM_ID_KL_RESPONSE   0x4D3  // KL RESPONSE → BCM
#define TDM_ID_KL_CONFIRM    0x4D4  // KL CONFIRM ← BCM

#define TDM_WHITELIST_COUNT  10

static const uint32_t TDM_WHITELIST[] = {
    TDM_ID_BCM_REQUEST,
    TDM_ID_TDM_RESPONSE,
    TDM_ID_PRESENCE,
    TDM_ID_SECURITY_STS,
    TDM_ID_IMMOBILIZER,
    TDM_ID_IGNITION,
    TDM_ID_KL_START,
    TDM_ID_KL_CHALLENGE,
    TDM_ID_KL_RESPONSE,
    TDM_ID_KL_CONFIRM
};

// Critical event buffer (RAM interna, sin PSRAM)
struct CriticalFrame {
    uint32_t id;
    uint8_t  data[8];
    uint8_t  dlc;
    uint32_t ms;       // millis() timestamp
    uint8_t  bus;      // 0=CAN, 1=SWCAN
    uint8_t  event;    // Event type code
};

// Event type codes
enum TDMEvent : uint8_t {
    EVT_NONE            = 0,
    EVT_BCM_CHALLENGE   = 1,   // Received 0x241
    EVT_TDM_RESPONSE    = 2,   // Sent 0x641
    EVT_IMMO_CHANGE     = 3,   // 0xF8 data changed
    EVT_SECURITY_CHANGE = 4,   // 0x1F9 data changed
    EVT_HANDSHAKE_OK    = 5,   // 0xF8 byte3: 0x58→0x00
    EVT_IGNITION_ON     = 6,   // 0x1F1 bit4 set
    EVT_ECU_UNLOCK      = 7,   // 0x7E2: 6F 2F detected
    EVT_ECU_BUSY        = 8,   // 0x7E2: NRC 0x21
    EVT_CYCLE_COMPLETE  = 9,   // Cycle milestone
    EVT_KEY_LEARNED     = 10,  // Key accepted by BCM
};

// Cycle persistence in NVS
struct CycleState {
    uint8_t  current_cycle;     // 0-3 (0=not started)
    uint32_t elapsed_seconds;   // Seconds elapsed in current cycle
    uint32_t total_seconds;     // Total seconds across all cycles
    uint8_t  keys_learned;      // Number of keys learned (0-2)
    bool     locked;            // true when procedure is complete
};

class TDMSecurity {
public:
    TDMSecurity();
    
    // ── Whitelist ──
    static bool isWhitelisted(uint32_t id);
    
    // ── Circular buffer (RAM interna, max 20 frames) ──
    void pushEvent(uint32_t id, uint8_t* data, uint8_t dlc, uint8_t bus, TDMEvent evt);
    const CriticalFrame* getEventLog() const { return ring_; }
    uint8_t getEventCount() const { return (count_ < RING_SIZE) ? count_ : RING_SIZE; }
    void printEventLog();
    
    // ── Delta logging ──
    // Returns true if data changed (and updates internal state)
    bool deltaCheck_1F9(uint8_t* data, uint8_t dlc);
    bool deltaCheck_F8(uint8_t* data, uint8_t dlc);
    void printDelta(uint32_t id, uint8_t* data, uint8_t dlc);
    
    // ── Handshake detection ──
    bool checkHandshake_F8(uint8_t* data, uint8_t dlc);   // byte3: 0x58→0x00
    bool checkSecurityLight(uint8_t* data, uint8_t dlc);   // 0x1F9 byte0 changed
    bool checkIgnition(uint8_t* data, uint8_t dlc);        // 0x1F1 bit4
    bool checkECUUnlock(uint8_t* data, uint8_t dlc);       // 0x7E2: 7F→6F transition
    bool checkECUBusy(uint8_t* data, uint8_t dlc);         // 0x7E2 NRC 0x21
    
    // ── Mirroring ──
    // Build 0x641 response from 0x241 request data
    void buildMirrorResponse(uint8_t* req_data, uint8_t req_dlc,
                             uint8_t* resp_out, uint8_t& resp_dlc);
    
    // ── Key generation & storage ──
    void generateKeyPair();
    bool saveKeyToNVS(uint8_t index);  // 0=primary, 1=secondary
    bool loadKeysFromNVS();
    void getKey(uint8_t index, uint8_t* out, uint8_t& len);
    bool hasKey(uint8_t index);
    void setActiveKey(uint8_t index) { active_key_ = (index < 2) ? index : 0; }
    uint8_t getActiveKeyIndex() const { return active_key_; }
    void printKeys();
    
    // ── NVS Cycle counter (survives reboot) ──
    void saveCycleState(uint8_t cycle, uint32_t elapsed_sec);
    CycleState loadCycleState();
    void clearCycleState();
    void markLocked();  // Final state: procedure complete
    bool isLocked();
    
    // ── Cycle end validation ──
    // At second 600, send final "Locked/Learned" frame and stop TX
    bool shouldStopTX(uint32_t cycle_elapsed_ms);
    void buildFinalStatusFrame(uint8_t* out_data, uint8_t& dlc);
    
    // ── Captures to LittleFS /captures/ ──
    bool saveCapture(const char* label, const CriticalFrame* frames, uint8_t count);
    bool saveSingleFrame(uint32_t id, uint8_t* data, uint8_t dlc, const char* prefix);
    String listCaptures();       // JSON array of files
    bool deleteCapture(const char* filename);
    bool formatCaptures();

private:
    static const uint8_t RING_SIZE = 20;
    CriticalFrame ring_[RING_SIZE];
    uint8_t head_;
    uint8_t count_;
    
    // Delta state
    uint8_t prev_1F9_[8];
    uint8_t prev_F8_[8];
    bool has_prev_1F9_;
    bool has_prev_F8_;
    
    // Keys
    uint8_t keys_[2][6];      // Up to 6 bytes per key
    uint8_t key_lens_[2];
    uint8_t active_key_;
    
    // Default response template
    uint8_t default_resp_[8];
    
    Preferences prefs_;
};

#endif
