/*
 * SuzukiTDM.h — Simulador TDM Suzuki v4.0 "ZENKAI WARRIOR"
 * ThuleTech HackTools v5.4
 *
 * ═══════════════════════════════════════════════════════════════
 *  ARQUITECTURA COMPLETA — XL7 2007 PK3+ GMLAN LS 33.33 kbps
 * ═══════════════════════════════════════════════════════════════
 *  Sistema PK3+ (manual XL7 §10C):
 *    TDM (LS GMLAN) → BCM (gateway) → ECM (HS GMLAN)
 *    Flujo: TDM→prerelease_pw→ECM→challenge→TDM→response→ECM→ARRANQUE
 *
 *  Modos principales:
 *    1. TDM_SIMULATOR  — Simula TDM defectuoso (0x641 keep-alive)
 *    2. KEY_LEARNING   — FSM 3 ciclos PK3+ auto-learn
 *    3. TDM_SOLO       — Boot automático post-pairing (TDM replacement)
 *    4. AUTO_LOGGER    — Burst capture en eventos clave
 *    5. SEED_KEY       — Ingeniería inversa challenge/response UDS 27h
 *
 *  Plan B/C — Mutación automática:
 *    Cola saturada  → Zenkai Purge (reinit TWAI)
 *    Silencio total → Baudrate Switch (33.3→83.3 kbps)
 *    Immo parpadea  → Payload Search (byte4: 0x40→0x03→0x01)
 *    Timeout 2s     → Timing Boost (200ms→100ms)
 *
 *  NVS: "tdm_paired", "tdm_key_id", "zenkai" (Shadow dual-copy CRC32)
 * ═══════════════════════════════════════════════════════════════
 *  SWCAN IDs (XL7 2007):
 *    0x641 = TDM→BCM Response/Keep-alive (8 bytes)
 *    0x621 = TDM Presence/Wake-up (4 bytes) — CONTINUO en LOOP
 *    0x241 = BCM→TDM Challenge
 *    0x3F9 = BCM Status / Broadcast (alternativo BCM)
 *    0x1F1 = Ignición / Power Mode
 *    0x1F9 = Security Status (bit2=0 → luz OFF)
 *    0x0F8 = Immobilizer Handshake
 *    0x7E0 = UDS ECM request (HS vía BCM gateway)
 *    0x7E8 = UDS ECM response
 *    0x4D1 = TDM→BCM: Start Key Learning
 *    0x4D2 = BCM→TDM: Key Learning Challenge
 *    0x4D3 = TDM→BCM: Key Learning Response
 *    0x4D4 = BCM→TDM: Key Learning Confirm
 *    0x4E0 = VIN broadcast (BCM)
 *
 *  PROTOCOLO PRESENCIA (Escenario: ECM nueva, TDM ausente, BCM original):
 *    1. TRIGGER: HV Wake-Up → Burst 0x621 (3×) → Primer 0x641
 *    2. LOOP:    0x621 presencia cada presence_interval_ms_ (alternado)
 *               + 0x641 keep-alive cada interval_ms_
 *    3. KL:     0x4D1 Start → 0x4D2 Challenge → 0x4D3 Response → 0x4D4 Confirm (×3)
 * ═══════════════════════════════════════════════════════════════
 */
#ifndef SUZUKI_TDM_H
#define SUZUKI_TDM_H

#include <Arduino.h>
#include <functional>

// Forward
class SWCANDriver;

// Callback para enviar eventos RX relevantes al WebSocket
typedef std::function<void(const char* json)> TdmWsLogFn;

// ─── FSM principal ────────────────────────────────────────────
enum SuzukiTDMPhase : uint8_t {
    STDM_IDLE           = 0,
    STDM_COUNTDOWN      = 1,
    STDM_TRIGGER        = 2,
    STDM_LOOP           = 3,
    STDM_KEY_LEARNING   = 4,
    STDM_SEED_KEY       = 5,
    STDM_PLAN_B         = 6,
    STDM_SOLO_MODE      = 7
};

// ─── Sub-estados Fase B ───────────────────────────────────────
enum TriggerSubPhase : uint8_t {
    TRIG_HV_WAKEUP  = 0,
    TRIG_BURST_621  = 1,
    TRIG_FIRST_641  = 2,
    TRIG_DONE       = 3
};

// ─── FSM Key Learning (3 ciclos PK3+) ────────────────────────
enum KeyLearningState : uint8_t {
    SKL_IDLE             = 0,
    SKL_WAIT_IGN_ON      = 1,
    SKL_SEND_START       = 2,
    SKL_WAIT_CHALLENGE   = 3,
    SKL_SEND_RESPONSE    = 4,
    SKL_WAIT_CONFIRM     = 5,
    SKL_CYCLE_DONE       = 6,
    SKL_WAIT_IGN_OFF     = 7,
    SKL_PAIRED           = 8,
    SKL_FAILED           = 9
};

// ─── FSM Seed-Key Engine ──────────────────────────────────────
enum SeedKeyState : uint8_t {
    SK_IDLE             = 0,
    SK_REQUEST_SEED     = 1,
    SK_WAIT_SEED        = 2,
    SK_CALC_KEY         = 3,
    SK_SEND_KEY         = 4,
    SK_WAIT_RESPONSE    = 5,
    SK_SUCCESS          = 6,
    SK_FAILED           = 7,
    SK_LOCKED_OUT       = 8
};

// ─── Plan B/C ─────────────────────────────────────────────────
enum PlanBStrategy : uint8_t {
    PLAN_A          = 0,
    PLAN_B_PURGE    = 1,
    PLAN_B_BAUD     = 2,
    PLAN_C_PAYLOAD  = 3,
    PLAN_C_TIMING   = 4
};

// ─── Modos loop ───────────────────────────────────────────────
enum SuzukiTDMMode : uint8_t {
    SMODE_STANDARD       = 0,
    SMODE_ROLLING        = 1,
    SMODE_REACTIVE       = 2,
    SMODE_BURST          = 3,
    SMODE_ADAPTIVE       = 4,
    SMODE_PRESENCE_LOOP  = 5   // 0x621 presencia + 0x641 keepalive alternados
};

enum SuzukiTDMSpeed : uint8_t {
    SSPEED_FAST     = 0,   // 100ms interval
    SSPEED_STANDARD = 1,   // 200ms interval
    SSPEED_SLOW     = 2    // 500ms interval
};

// ─── Estrategia de presencia 0x621 ───────────────────────────
enum PresenceStrategy : uint8_t {
    PRES_ALTERNATE    = 0,  // 621-641-621-641 alternados
    PRES_621_FIRST    = 1,  // 621 primero, luego 641 por N ciclos
    PRES_DUAL_BURST   = 2,  // Ráfaga 621×3, luego 641×5, repetir
    PRES_CONTINUOUS   = 3   // 621 cada presence_interval, 641 cada interval independiente
};

// ─── AUTO_LOGGER ──────────────────────────────────────────────
#define AUTO_LOGGER_BURST_SIZE   50
#define AUTO_LOGGER_MAX_BURSTS   8

struct AutoLogFrame {
    uint32_t timestamp_ms;
    uint32_t id;
    uint8_t  data[8];
    uint8_t  dlc;
    uint8_t  bus;     // 0=CAN, 1=SWCAN
};

struct AutoLogBurst {
    uint32_t   trigger_time_ms;
    char       trigger_event[32];
    uint8_t    frame_count;
    AutoLogFrame frames[AUTO_LOGGER_BURST_SIZE];
    bool       saved;
};

// ─── Parámetros de procedimiento (PERSONALIZABLES) ──────────
struct ProcedureParameters {
    // Fase COUNTDOWN
    uint8_t  countdown_seconds;         // 20s default
    
    // Fase TRIGGER (0x621 presencia)
    uint8_t  burst_621_count;           // 3 tramas default
    uint32_t burst_621_interval_ms;     // 200ms default entre tramas
    
    // Fase LOOP (0x641/0x621)
    uint32_t loop_duration_ms;          // 600000ms (10 min) default
    uint32_t frame_641_interval_ms;     // 200ms default
    uint32_t frame_621_interval_ms;     // 300ms default
    
    // Key Learning
    uint32_t ign_on_timeout_ms;         // 600000ms (10 min) default
    uint32_t ign_off_timeout_ms;        // 120000ms (2 min) default
    uint32_t inter_cycle_pause_ms;      // 5000ms default
    uint8_t  kl_cycles;                 // 3 default
    
    // Security light validation
    uint32_t security_light_check_ms;   // 10000ms default (10s)
    bool     validate_security_light;   // true default
    
    // NVS persistence tag
    uint32_t version;                   // Para validar estructura
    uint32_t crc32;                     // CRC32 para validación
};

// ─── Seed-Key sessions ────────────────────────────────────────
#define SEED_KEY_MAX_SESSIONS  5

struct SeedKeySession {
    uint32_t timestamp_ms;
    uint8_t  seed[4];
    uint8_t  key_sent[4];
    bool     accepted;
    uint8_t  algorithm_id; // 0=XOR,1=SUM,2=ROT,3=GM_VTD,4=unknown
};

// ─── Key aprendida ────────────────────────────────────────────
struct LearnedKeyData {
    bool     is_valid;
    uint8_t  key_id[4];
    uint8_t  key_type;      // 0x00=master, 0x01=service, 0xFF=unknown
    uint8_t  cycles_done;
    uint32_t learned_at_ms;
    uint8_t  bcm_confirm[8];
    uint8_t  bcm_confirm_len;
};

// ─── Stats ────────────────────────────────────────────────────
struct SuzukiTDMStats {
    uint32_t frames_641_sent;
    uint32_t frames_621_sent;
    uint32_t frames_failed;
    uint32_t bcm_challenges;
    uint32_t ign_events;
    uint32_t cycles_completed;
    uint32_t total_on_time_ms;
    uint32_t plan_b_activations;
    uint8_t  rolling_counter;
    bool     bcm_responding;
    bool     security_light_off;
    bool     handshake_ok;
    bool     bcm_pulse_pending;
    bool     ignition_on;
    uint8_t  current_strategy;
    uint8_t  payload_variant;
};

// ─── Zenkai NVS ───────────────────────────────────────────────
struct SuzukiZenkai {
    bool     bcm_responded;
    bool     handshake_achieved;
    bool     security_off;
    uint32_t total_641_sent;
    uint32_t total_621_sent;
    uint32_t total_attempts;
    uint32_t last_attempt_ms;
    uint8_t  last_bcm_data[8];
    uint8_t  last_bcm_len;
    // Key Learning
    bool            is_paired;
    LearnedKeyData  learned_key;
    uint8_t         key_learning_cycles;
    uint8_t         last_kl_challenge[4];
    uint8_t         last_kl_challenge_len;
    // Seed-Key
    SeedKeySession  sk_sessions[SEED_KEY_MAX_SESSIONS];
    uint8_t         sk_session_count;
    bool            sk_access_granted;
    // Plan B
    uint8_t  plan_b_activations;
    uint8_t  last_strategy;
};

// ─── Eventos ─────────────────────────────────────────────────
struct SuzukiTDMEvent {
    uint32_t timestamp_ms;
    uint8_t  phase;
    char     detail[48];
};

// ═══════════════════════════════════════════════════════════════
//  CLASE PRINCIPAL
// ═══════════════════════════════════════════════════════════════
class SuzukiTDM {
public:
    SuzukiTDM(SWCANDriver* swcan);

    // ── Control TDM Simulator ──
    void start();
    void startFullLoop();  // Función independiente: 621+641 directo sin fases
    void stop();
    void update();

    // ── Key Learning ──
    bool startKeyLearning();
    bool startKLSolo(uint32_t intervalMs);  // KL Solo: solo 0x641 a timing custom
    void stopKeyLearning();
    bool isKeyLearning() const { return phase_ == STDM_KEY_LEARNING; }
    bool isKLSoloMode() const { return klSoloMode_; }
    uint32_t getKLSoloIntervalMs() const { return klSoloIntervalMs_; }
    const LearnedKeyData& getLearnedKey() const { return zenkai_.learned_key; }
    bool isPaired() const { return zenkai_.is_paired; }
    void clearPairing();
    String getLearnedKeyIdHex() const {
        if (!zenkai_.learned_key.is_valid) return "--------";
        char buf[10];
        snprintf(buf, sizeof(buf), "%02X%02X%02X%02X",
            zenkai_.learned_key.key_id[0], zenkai_.learned_key.key_id[1],
            zenkai_.learned_key.key_id[2], zenkai_.learned_key.key_id[3]);
        return String(buf);
    }

    // ── Solo Mode ──
    void startSoloMode();
    bool isSoloMode() const { return soloModeActive_ || phase_ == STDM_SOLO_MODE; }

    // ── TDM Directo — Enviar payload sin Key Learning ──
    bool startTDMDirect(uint32_t intervalMs, bool with621 = true);
    void stopTDMDirect();
    bool isTDMDirectMode() const { return tdmDirectMode_; }
    uint32_t getTDMDirectIntervalMs() const { return tdmDirectIntervalMs_; }
    bool getTDMDirectWith621() const { return tdmDirectWith621_; }

    // ── Seed-Key Engine ──
    void startSeedKeyCapture(uint32_t target_ecu_id = 0x7E0);
    void stopSeedKeyCapture();
    bool isSeedKeyRunning() const { return phase_ == STDM_SEED_KEY; }
    const SeedKeySession* getSeedKeySessions() const { return zenkai_.sk_sessions; }
    uint8_t getSeedKeySessionCount() const { return zenkai_.sk_session_count; }
    bool hasSeedKeyAccess() const { return zenkai_.sk_access_granted; }

    // ── AUTO_LOGGER ──
    void enableAutoLogger(bool en) { autoLoggerEnabled_ = en; }
    bool isAutoLoggerEnabled() const { return autoLoggerEnabled_; }
    const AutoLogBurst* getLogBursts() const { return logBursts_; }
    uint8_t getLogBurstCount() const { return logBurstCount_; }
    void saveLogBurstsToFS();
    void clearLogBursts();
    void setVIN(const char* vin) { strncpy(vinBuffer_, vin, 17); vinBuffer_[17] = '\0'; }

    // ── Plan B/C ──
    void activatePlanB(PlanBStrategy strategy);
    PlanBStrategy getCurrentStrategy() const { return (PlanBStrategy)stats_.current_strategy; }
    const char* getStrategyName() const;

    // ── TX Pause (para evitar colisión 0x641 con GMLAN diagnóstico) ──
    void pauseTx()  { txPaused_ = true;  Serial.println("[TDM] ⏸ TX PAUSED (GMLAN diag active)"); }
    void resumeTx() { txPaused_ = false; Serial.println("[TDM] ▶ TX RESUMED"); }
    bool isTxPaused() const { return txPaused_; }

    // ── Estado ──
    bool isRunning() const { return running_; }
    SuzukiTDMPhase getPhase() const { return phase_; }
    const char* getPhaseName() const;
    const char* getModeName() const;
    uint8_t getCountdown() const;
    uint32_t getElapsedSeconds() const;
    uint32_t getLoopElapsedMs() const;
    const SuzukiTDMStats& getStats() const { return stats_; }
    const SuzukiZenkai& getZenkai() const { return zenkai_; }
    SuzukiTDMMode getMode() const { return mode_; }
    uint32_t getInterval() const { return interval_ms_; }
    bool isTriggerComplete() const { return trigger_complete_; }
    KeyLearningState getKLState() const { return klState_; }
    uint8_t getKLCycle() const { return klCycle_; }
    const char* getKLStateName() const { return klStateName(); }
    bool isIgnOn() const { return klIgnOnDetected_ || soloIgnitionOn_; }
    uint32_t getKLElapsedMs() const { return (klState_ != SKL_IDLE) ? (millis() - klPhaseMs_) : 0; }
    uint32_t getKLCycleDurationMs() const { return klCycleDurationMs_; }

    // ── Payload ──
    void setPayload(const uint8_t* data, uint8_t len);
    void setPayloadByte(uint8_t index, uint8_t value);
    void setCountdownSeconds(uint8_t sec) { countdown_total_ = sec; }
    void setWakeupCount(uint8_t n) { wakeup_count_ = (n<1)?1:(n>10?10:n); }
    void setSpeed(SuzukiTDMSpeed spd);
    void setInterval(uint32_t ms);
    void setMode(SuzukiTDMMode m);
    void setRollingByte(uint8_t idx) { rolling_byte_idx_ = (idx>7)?4:idx; }
    void setPayloadUSA();
    void setPayloadCanadian();
    void setPayloadVariant(uint8_t v);
    void requestResync();
    void setSkipHvWakeUp(bool skip) { skipHv_ = skip; }
    bool getSkipHvWakeUp() const { return skipHv_; }
    void setForceBlindTx(bool f) { forceBlindTx_ = f; }
    bool getForceBlindTx() const { return forceBlindTx_; }

    // ── Presencia 0x621 continua ──
    void setPresenceEnabled(bool en) { presence_enabled_ = en; }
    bool getPresenceEnabled() const  { return presence_enabled_; }
    void setPresenceInterval(uint32_t ms) { presence_interval_ms_ = (ms < 50) ? 50 : (ms > 2000 ? 2000 : ms); }
    uint32_t getPresenceInterval() const  { return presence_interval_ms_; }
    void setPresenceStrategy(PresenceStrategy s) { presStrategy_ = s; }
    PresenceStrategy getPresenceStrategy() const { return presStrategy_; }
    void setPresencePayload(const uint8_t* data, uint8_t len);
    bool sendPresenceFrame();  // Envío 0x621 sin restricción de fase
    const char* presenceStrategyName() const;

    // ── TX IDs configurables ──
    void setPrimaryTxId(uint32_t id) { primaryTxId_ = id; }
    uint32_t getPrimaryTxId() const { return primaryTxId_; }
    void setPresenceTxId(uint32_t id) { presenceTxId_ = id; }
    uint32_t getPresenceTxId() const { return presenceTxId_; }

    // ── Full payload getters ──
    const uint8_t* getPayload() const { return payload_; }
    uint8_t getPayloadLen() const { return payload_len_; }
    const uint8_t* getPresencePayload() const { return presence_payload_; }
    uint8_t getPresencePayloadLen() const { return presence_payload_len_; }
    uint8_t getCountdownConfig() const { return countdown_total_; }
    uint8_t getWakeupCount() const { return wakeup_count_; }

    // ── Config JSON (para enviar al frontend) ──
    String buildConfigJSON() const;

    // ── Parámetros de Procedimiento (PERSONALIZABLES) ──
    void setProcedureParameters(const ProcedureParameters& params);
    ProcedureParameters getProcedureParameters() const { return procParams_; }
    void resetProcedureToDefaults();
    void saveProcedureParametersToNVS();
    void loadProcedureParametersFromNVS();
    
    // Setters rápidos para parámetros comunes
    void setProcBurst621Count(uint8_t count);
    void setProcBurst621Interval(uint32_t ms);
    void setProcLoopDuration(uint32_t ms);
    void setProcFrame641Interval(uint32_t ms);
    void setProcFrame621Interval(uint32_t ms);
    void setProcIgnOnTimeout(uint32_t ms);
    void setProcIgnOffTimeout(uint32_t ms);
    void setProcInterCyclePause(uint32_t ms);
    void setProcValidateSecurityLight(bool en);

    // ── BCM 0x3F9 ──
    bool     isBcm3F9Detected() const { return bcm3F9_detected_; }
    uint32_t getBcm3F9Count() const    { return bcm3F9_count_; }

    // ── NVS ──
    void saveZenkaiToNVS();
    void loadZenkaiFromNVS();

    // ── IGN Injection (para operación autónoma / bench testing) ──
    void injectIgnOn();
    void injectIgnOff();
    void setIgnInjectionEnabled(bool en) { ignInjectionEnabled_ = en; }
    bool isIgnInjectionEnabled() const { return ignInjectionEnabled_; }

    // ── WS Event Callback (para enviar RX frames al frontend) ──
    void setWsLogCallback(TdmWsLogFn fn) { wsLogFn_ = fn; }

    // ── Feed frames desde BusQueue ──
    void feedFrame(uint32_t id, const uint8_t* data, uint8_t len, uint8_t bus = 1);

    // ── JSON ──
    String buildStatusJSON() const;
    String buildKeyLearningJSON() const;
    String buildSeedKeyJSON() const;
    String buildAutoLoggerJSON() const;

    // ── Event log ──
    static const uint8_t MAX_EVENTS = 48;
    const SuzukiTDMEvent* getEvents() const { return events_; }
    uint8_t getEventCount() const { return eventCount_; }

    // ── Key Generation & Alternatives ──
    // Generar alternativas de Key ID basadas en diferentes algoritmos
    struct KeyAlternative {
        uint8_t  key_id[4];
        uint8_t  algorithm;     // 0=XOR, 1=SUM, 2=ROT, 3=GM_VTD
        uint32_t confidence;    // 0-100 (porcentaje de confianza)
        char     description[48];
    };
    
    void generateKeyAlternatives(uint8_t count = 4);
    const KeyAlternative* getKeyAlternatives() const { return keyAlternatives_; }
    uint8_t getKeyAlternativeCount() const { return keyAltCount_; }
    
    // Probar un Key ID específico
    bool tryKeyID(const uint8_t* key_id);
    bool tryKeyIDByIndex(uint8_t idx);  // Probar alternativa por índice
    
    // Historial de intentos
    struct KeyTryResult {
        uint32_t timestamp_ms;
        uint8_t  key_id[4];
        bool     accepted;
        uint8_t  algorithm;
    };
    static const uint8_t MAX_KEY_TRIES = 16;
    const KeyTryResult* getKeyTries() const { return keyTries_; }
    uint8_t getKeyTryCount() const { return keyTryCount_; }
    void clearKeyTries() { keyTryCount_ = 0; }

private:
    SWCANDriver* swcan_;
    bool         running_           = false;
    bool         txPaused_          = false;  // Pausa TX 0x641/0x621 durante GMLAN diagnóstico
    SuzukiTDMPhase phase_           = STDM_IDLE;
    SuzukiTDMMode  mode_            = SMODE_STANDARD;
    SuzukiTDMStats stats_           = {};
    SuzukiZenkai   zenkai_          = {};
    bool           trigger_complete_= false;
    bool           skipHv_          = false;

    // Fase B
    TriggerSubPhase trigSub_        = TRIG_HV_WAKEUP;
    uint8_t  trigBurstIdx_          = 0;
    uint32_t trigLastMs_            = 0;
    bool     trigHvDone_            = false;

    // Timing
    uint32_t proc_start_ms_         = 0;
    uint32_t phase_start_ms_        = 0;
    uint32_t last_tx_ms_            = 0;
    uint32_t last_rx_ms_            = 0;
    uint32_t loop_start_ms_         = 0;
    uint32_t last_status_ms_        = 0;
    uint32_t last_progress_ms_      = 0;

    // Config
    uint32_t interval_ms_           = 200;   // 200ms intervalo 0x641 en Full Loop
    uint8_t  countdown_total_       = 5;
    uint8_t  wakeup_count_          = 3;
    uint8_t  rolling_byte_idx_      = 4;

    // Presencia 0x621 continua en LOOP
    uint32_t presence_interval_ms_  = 200;   // Intervalo envío 0x621 en loop
    uint32_t last_621_tx_ms_        = 0;     // Último envío 0x621
    PresenceStrategy presStrategy_  = PRES_CONTINUOUS;
    uint8_t  presence_burst_count_  = 0;     // Contador burst en modo DUAL_BURST
    uint16_t presence_621_sent_     = 0;     // Contador sesión 0x621
    uint16_t presence_621_limit_    = 0;     // 0 = ILIMITADO, >0 = tope exacto
    bool     presence_enabled_      = true;  // 0x621 presencia en LOOP habilitada
    uint8_t  presence_payload_[8]   = {0x00, 0x7F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    uint8_t  presence_payload_len_  = 8;     // DLC para 0x621 (real TDM = 8 bytes)

    // BCM 0x3F9 tracking
    bool     bcm3F9_detected_       = false;
    uint32_t last_bcm3F9_ms_        = 0;
    uint8_t  bcm3F9_data_[8]        = {};
    uint8_t  bcm3F9_len_            = 0;
    uint32_t bcm3F9_count_          = 0;

    // Payload
    uint8_t  payload_[8]            = {0x01, 0xBD, 0xDF, 0xDB, 0x40, 0x00, 0x00, 0x00};
    uint8_t  payload_len_           = 8;

    // Burst mode state
    uint8_t  burst_count_           = 0;
    uint32_t burst_pause_start_     = 0;
    bool     burst_in_pause_        = false;

    // Adaptive mode
    uint32_t adaptive_last_bcm_ms_  = 0;
    uint32_t adaptive_interval_     = 200;

    // Key Learning
    KeyLearningState klState_       = SKL_IDLE;
    uint8_t  klCycle_               = 0;
    uint32_t klPhaseMs_             = 0;
    uint8_t  klChallenge_[8]        = {};
    uint8_t  klChallengeLen_        = 0;
    uint8_t  klRespPayload_[8]      = {};
    bool     klIgnOnDetected_       = false;
    bool     klIgnOffDetected_      = false;
    uint8_t  klStartPayload_[8]     = {0xBD, 0xDF, 0xDB, 0x40, 0x00, 0x00, 0x00, 0x00};
    uint8_t  klChallengeRetries_    = 0;   // Reintentos challenge separado de klCycle_
    uint32_t klInterCycleWaitMs_    = 0;   // Pausa non-blocking entre ciclos (millis target)
    uint32_t klCycleDurationMs_     = 600000UL;  // 10 min per cycle (GM PK3+ relearn)

    // KL Solo Mode: solo envía 0x641 (sin 0x621) a intervalo personalizable
    bool     klSoloMode_            = false;
    uint32_t klSoloIntervalMs_      = 200;  // Intervalo personalizable en ms
    uint32_t klSoloLastTxMs_        = 0;    // Último TX en modo KL Solo

    // TDM Directo: envía payload con key sincronizada SIN Key Learning
    bool     tdmDirectMode_         = false;
    uint32_t tdmDirectIntervalMs_   = 200;  // Intervalo configurable
    uint32_t tdmDirectLastTxMs_     = 0;
    bool     tdmDirectWith621_      = true; // Enviar también 0x621

    // Seed-Key
    SeedKeyState skState_           = SK_IDLE;
    uint32_t skTargetECU_           = 0x7E0;
    uint32_t skPhaseMs_             = 0;
    uint8_t  skSeed_[4]             = {};
    uint8_t  skKey_[4]              = {};
    uint8_t  skRetries_             = 0;
    uint8_t  skAlgorithmIdx_        = 0;

    // Plan B/C
    uint32_t lastBcmRxMs_           = 0;
    bool     planBActive_           = false;
    uint32_t planBActivateMs_       = 0;
    uint8_t  planBTotalCount_       = 0;     // Contador total de Plan B activaciones
    static const uint8_t PLAN_B_MAX = 3;     // Máximo 3 Plan B antes de abortar
    bool     rxVerified_            = false;  // Se verificó que SWCAN RX funciona
    bool     forceBlindTx_          = false;  // Override: permitir TX sin RX

    // AUTO_LOGGER
    bool     autoLoggerEnabled_     = false;
    bool     autoLogRecording_      = false;
    uint32_t autoLogStartMs_        = 0;
    AutoLogBurst logBursts_[AUTO_LOGGER_MAX_BURSTS];
    uint8_t  logBurstCount_         = 0;
    char     vinBuffer_[18]         = "UNKNOWN";

    // Solo Mode
    bool     soloModeActive_        = false;
    uint32_t soloLastTxMs_          = 0;
    bool     soloIgnitionOn_        = false;
    bool     soloTriggered_         = false;
    uint8_t  soloBurstIdx_          = 0;    // Non-blocking burst counter
    uint32_t soloBurstMs_           = 0;    // Timer para burst non-blocking
    bool     soloBurstActive_       = false;

    // IGN Injection
    bool     ignInjectionEnabled_   = false;

    // WS Log Callback
    TdmWsLogFn wsLogFn_             = nullptr;
    uint32_t   wsLogLastMs_[8]      = {};  // Rate limiter per-ID slot
    uint8_t    wsLogSlotFor(uint32_t id) const;

    // SWCAN IDs (base — los TX son configurables vía primaryTxId_/presenceTxId_)
    static const uint32_t ID_TDM_RESPONSE    = 0x641;
    static const uint32_t ID_BCM_CHALLENGE   = 0x241;
    static const uint32_t ID_TDM_PRESENCE   = 0x621;

    // TX IDs configurables (por defecto usan las constantes)
    uint32_t primaryTxId_   = 0x641;  // ID principal keep-alive
    uint32_t presenceTxId_  = 0x621;  // ID presencia/wake-up
    static const uint32_t ID_BCM_STATUS     = 0x3F9;  // BCM Status/Broadcast alternativo
    static const uint32_t ID_IGNITION        = 0x1F1;
    static const uint32_t ID_SECURITY_STATUS= 0x1F9;
    static const uint32_t ID_IMMOBILIZER     = 0x0F8;
    static const uint32_t ID_BCM_SECURITY   = 0x244;
    static const uint32_t ID_KL_TDM_START   = 0x4D1;
    static const uint32_t ID_KL_BCM_CHAL    = 0x4D2;
    static const uint32_t ID_KL_TDM_RESP    = 0x4D3;
    static const uint32_t ID_KL_BCM_CONFIRM = 0x4D4;
    static const uint32_t ID_UDS_REQUEST    = 0x7E0;
    static const uint32_t ID_UDS_RESPONSE   = 0x7E8;
    static const uint32_t ID_VIN_BROADCAST  = 0x4E0;

    // Events
    SuzukiTDMEvent events_[MAX_EVENTS];
    uint8_t eventCount_ = 0;

    // Parámetros del procedimiento
    ProcedureParameters procParams_;

    // ── Internos ──
    void transitionTo(SuzukiTDMPhase p);
    bool sendTDMFrame();
    bool send621Frame();
    bool sendRawFrame(uint32_t id, const uint8_t* d, uint8_t len);
    void phaseB_update(uint32_t now);
    void loopStandard(uint32_t now);
    void loopRolling(uint32_t now);
    void loopReactive(uint32_t now);
    void loopBurst(uint32_t now);
    void loopAdaptive(uint32_t now);
    void loopPresenceLoop(uint32_t now);
    void sendPresenceInLoop(uint32_t now);  // Inyecta 0x621 en cualquier modo loop
    void klUpdate(uint32_t now);
    void klSendStart();
    void klCalculateResponse(const uint8_t* challenge, uint8_t len);
    void klSendResponse();
    void klSavePairing(const uint8_t* confirm, uint8_t len);
    void klTransitionTo(KeyLearningState s);
    const char* klStateName() const;
    void skUpdate(uint32_t now);
    void skRequestSeed();
    void skCalcKeyByAlgorithm();
    void skSendKey();
    void planBMonitor(uint32_t now);
    void executePlanB(PlanBStrategy strat);
    void alCheckTrigger(uint32_t id, const uint8_t* data, uint8_t len, uint8_t bus);
    void alRecordFrame(uint32_t id, const uint8_t* data, uint8_t len, uint8_t bus);
    void alFinalizeBurst(const char* event);
    void alExtractVIN(const uint8_t* data, uint8_t len);
    void soloModeUpdate(uint32_t now);
    void readSWCAN();
    void pushEvent(const char* detail);
    void printProgress();

    // ── Key Alternatives Storage ──
    KeyAlternative keyAlternatives_[8];
    uint8_t keyAltCount_;
    KeyTryResult keyTries_[MAX_KEY_TRIES];
    uint8_t keyTryCount_;

    // ── Key Generation Helpers ──
    void calculateKeyAlternative_XOR(uint8_t idx, const uint8_t* challenge);
    void calculateKeyAlternative_SUM(uint8_t idx, const uint8_t* challenge);
    void calculateKeyAlternative_ROT(uint8_t idx, const uint8_t* challenge);
    void calculateKeyAlternative_GM_VTD(uint8_t idx, const uint8_t* challenge);
};

#endif // SUZUKI_TDM_H
