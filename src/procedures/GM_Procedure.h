#ifndef GM_PROCEDURE_H
#define GM_PROCEDURE_H

#include <Arduino.h>
#include <functional>
#include <vector>
#include <esp_heap_caps.h>
#include "drivers/CAN_Driver.h"
#include "drivers/SWCAN_Driver.h"
#include "drivers/RFID_Module.h"
#include "TDM_Security.h"

// ── Allocator PSRAM para std::vector ────────────────────────────────────────
// Usa PSRAM si disponible, sino fallback a RAM interna
template <typename T>
struct PSRAMAllocator {
    using value_type = T;
    PSRAMAllocator() noexcept {}
    template <class U> PSRAMAllocator(const PSRAMAllocator<U>&) noexcept {}
    T* allocate(size_t n) {
        void* p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!p) p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_8BIT); // fallback
        if (!p) throw std::bad_alloc();
        return static_cast<T*>(p);
    }
    void deallocate(T* p, size_t) noexcept { heap_caps_free(p); }
};
template <class T, class U>
bool operator==(const PSRAMAllocator<T>&, const PSRAMAllocator<U>&) { return true; }
template <class T, class U>
bool operator!=(const PSRAMAllocator<T>&, const PSRAMAllocator<U>&) { return false; }

// Tipo alias para vectores en PSRAM
template <typename T>
using PSRAMVector = std::vector<T, PSRAMAllocator<T>>;

// Estructura para grabar datos CAN
struct CANDataLog
{
    uint32_t timestamp; // Tiempo desde inicio del ciclo
    uint32_t can_id;    // ID del mensaje CAN
    uint8_t data[8];    // Datos del mensaje
    uint8_t dlc;        // Longitud de datos
    uint8_t bus_type;   // 0=CAN, 1=SWCAN
};

// Estructura para logging crítico (solo cambios)
struct CriticalLog {
    uint32_t id;
    uint8_t data[8];
    uint32_t ms;
    uint8_t dlc;
};

// Estados de la máquina de estados
typedef enum
{
    STATE_IDLE,
    STATE_WAITING_IGNITION,
    STATE_CYCLE_1,
    STATE_CYCLE_2,
    STATE_CYCLE_3,
    STATE_FINISH,
    STATE_ERROR
} ProcedureState;

// ─── KL FSM: Key Learning 0x4D* protocol ────────────────────────────────────
// Paso 2 del procedimiento TDM: aprende la llave PK3+ del BCM en 3 ciclos
typedef enum
{
    KL_IDLE = 0,
    KL_WAIT_IGN_ON,    // Esperando 0x1F1 IGN_ON del BCM
    KL_SEND_START,     // Enviando 0x4D1 START al BCM
    KL_WAIT_CHALLENGE, // Esperando 0x4D2 challenge del BCM
    KL_SEND_RESPONSE,  // Enviando 0x4D3 respuesta calculada
    KL_WAIT_CONFIRM,   // Esperando 0x4D4 confirmación del BCM
    KL_CYCLE_DONE,     // Ciclo completo - esperar IGN OFF
    KL_WAIT_IGN_OFF,   // Esperando que bajen a OFF (llave fuera)
    KL_PAIRED,         // 3 ciclos OK - llave grabada en NVS
    KL_FAILED          // Error o timeout
} KLState;

// Constantes de tiempo (en ms)
#define CYCLE_DURATION (10 * 60 * 1000)                  // 10 minutos
#define CAPTURE_START_OFFSET (9 * 60 * 1000 + 30 * 1000) // 9:30 desde inicio del ciclo
#define IGNITION_TIMEOUT (30 * 1000)                     // 30 segundos para detectar ignición
#define CUTOFF_WAIT (5 * 1000)                           // 5 segundos después de "corte contacto"
#define MAX_LOG_ENTRIES 1000                             // Máximo 500 CAN + 500 SWCAN

class GMProcedure
{
public:
    GMProcedure(CANDriver *can, SWCANDriver *swcan, RFIDModule *rfid);

    // Máquina de estados
    void update();
    void start();
    void reset();

    // Getters
    ProcedureState getState() { return current_state_; }
    const char *getStateName();
    uint32_t getElapsedTime() { return millis() - state_start_time_; }
    uint16_t getCapturedPackets() { return captured_packets_.size(); }

    // Setters/Callbacks
    void setIgnitionState(bool state) { ignition_on_ = state; }

    // Key learning / TDM simulation
    void startKeyLearning();
    void stopKeyLearning();
    bool isLearning() { return learning_mode_; }
    void setSimulateTDM(bool enable) { simulate_tdm_ = enable; }
    bool isSimulating() { return simulate_tdm_; }
    void showSavedKey();
    void simulateRequest(uint32_t req_id = 0x241);

    // Key generation without RFID dependency
    void generateKeyPair(); // Generate primary and secondary keys
    void setGeneratedKey(uint8_t key_index); // Set active key (0=primary, 1=secondary)

    // SWCAN TDM Simulation
    void setSWCANFilterEnabled(bool enable);
    void setSWCANTDMEnabled(bool enable);
    void setTDMSimInterval(uint32_t ms);
    bool isSWCANTDMEnabled() { return swcan_tdm_enabled_; }

    // Actualizar un byte específico del payload 0x641 en tiempo de ejecución
    // Permite cambiar Plan A→B→C (ej. byte 4: 0x40=USA/PlanA, 0x60=CAN/PlanB)
    void setTDMPayloadByte(uint8_t idx, uint8_t val) {
        if (idx < 8) {
            tdm_response_data_[idx] = val;
            Serial.printf("[TDM] Payload byte[%u] = 0x%02X\n", idx, val);
        }
    }

    // Recuperar el payload completo (para mostrar en status)
    void getTDMPayload(uint8_t out[8]) const {
        memcpy(out, tdm_response_data_, 8);
    }

    // TDM Wake-up: envía 0x621 por 1s, luego activa filtro + respuesta reactiva
    void performTDMWakeUp();
    bool isWakeUpDone() { return wakeup_done_; }

    // ═══ PROCEDIMIENTO TDM COORDINADO (UN SOLO BOTÓN) ═══
    // Ejecuta: Wake-up → Timer 10min → TDM reactivo → Mirror 0x241→0x641
    // Monitorea: 0xF8 handshake, 0x1F9 security light, 0x7E2 ECU unlock
    // Persiste timer en NVS cada minuto (sobrevive reboot)
    void startTDMProcedure();
    void stopTDMProcedure();
    bool isTDMProcedureRunning() { return tdm_procedure_running_; }
    uint32_t getTDMElapsedSeconds();
    String getTDMPhase();           // "WAKEUP", "SYNC", "TIMER", "DONE", "IDLE"
    bool isTDMHandshakeOK() { return tdm_handshake_ok_; }
    bool isTDMECUUnlocked() { return tdm_ecu_unlocked_; }
    void updateTDMProcedure();      // Llamar desde loop() — gestiona timer NVS + monitor

    // Critical Event Logging
    void logCriticalEvent(uint32_t id, uint8_t* data, uint8_t dlc);
    void printCanDelta(uint32_t id, uint8_t* data, uint8_t dlc);

    // ═══ KEY LEARNING FSM (Paso 2 — protocolo 0x4D*) ═══
    void startKL();                          // Arranca KL FSM → KL_WAIT_IGN_ON
    void stopKL();                           // Detiene KL FSM → KL_IDLE
    void clearKL();                          // Borra llave de NVS + resetea FSM
    KLState   getKLState()     { return kl_state_; }
    const char* getKLStateName();            // Retorna string del estado KL
    uint8_t   getKLCycle()     { return kl_cycle_; }
    bool      isKLIgnOn()      { return kl_ign_on_; }
    bool      isKLActive()     { return kl_state_ != KL_IDLE && kl_state_ != KL_PAIRED && kl_state_ != KL_FAILED; }

    // Stats getters (para buildStatusJSON)
    uint32_t getTDMChallengeCount()  { return tdm_bcm_challenge_count_; }
    bool     isTDMSecurityLightOff() { return tdm_security_light_off_; }

    // ═══ TDM MODE / PLAN / ROLLING — UI-driven state ═══
    // Modos: 0=STANDARD, 1=ROLLING, 2=REACTIVE, 3=BURST, 4=ADAPTIVE
    void setTDMMode(uint8_t mode) {
        tdm_mode_id_ = (mode <= 4) ? mode : 0;
        Serial.printf("[TDM] Modo → %s (id=%u)\n", getTDMModeName(), tdm_mode_id_);
    }
    uint8_t  getTDMMode()     const { return tdm_mode_id_; }
    const char* getTDMModeName() const {
        static const char* names[] = {"STANDARD","ROLLING","REACTIVE","BURST","ADAPTIVE"};
        return (tdm_mode_id_ <= 4) ? names[tdm_mode_id_] : "UNKNOWN";
    }
    // Estrategia/Plan: 0=PLAN_A, 1=PLAN_B_PURGE, 2=PLAN_B_BAUD, 3=PLAN_C_PAYLOAD, 4=PLAN_C_TIMING
    void setTDMStrategy(uint8_t strat) {
        tdm_strategy_id_ = (strat <= 4) ? strat : 0;
        tdm_plan_b_activations_++;
        Serial.printf("[TDM] Estrategia → %s (id=%u, activaciones=%lu)\n",
                      getTDMStrategyName(), tdm_strategy_id_, (unsigned long)tdm_plan_b_activations_);
        // Aplicar cambios de payload/baud según estrategia
        applyTDMStrategy();
    }
    uint8_t  getTDMStrategy()     const { return tdm_strategy_id_; }
    const char* getTDMStrategyName() const {
        static const char* names[] = {"PLAN_A","PLAN_B_PURGE","PLAN_B_BAUD","PLAN_C_PAYLOAD","PLAN_C_TIMING"};
        return (tdm_strategy_id_ <= 4) ? names[tdm_strategy_id_] : "UNKNOWN";
    }
    uint32_t getTDMPlanBActivations() const { return tdm_plan_b_activations_; }
    // Rolling
    void setTDMRollingByte(uint8_t idx) {
        tdm_rolling_byte_idx_ = (idx < 8) ? idx : 4;
        Serial.printf("[TDM] Rolling byte index → %u\n", tdm_rolling_byte_idx_);
    }
    uint8_t getTDMRollingCounter() const { return tdm_rolling_counter_; }
    // Frame counters
    uint32_t getTDMSent641() const { return tdm_sent_641_; }
    uint32_t getTDMSent621() const { return tdm_sent_621_; }
    // Wakeup count
    void setTDMWakeupCount(uint8_t n) { tdm_wakeup_count_ = (n > 0) ? n : 5; }
    uint8_t getTDMWakeupCount() const { return tdm_wakeup_count_; }
    // Interval getter
    uint32_t getTDMSimIntervalMs() const { return tdm_sim_interval_ms_; }

    // Getters for internal objects
    class KeyProtocol *getKeyProtocol() { return keyProto_; }
    class CycleValidator *getCycleValidator() { return cv_; }
    TDMSecurity *getTDMSecurity() { return tdmSec_; }

    // ── wsLog callback (set from main.cpp para broadcast al browser) ──
    void setWsLogCallback(std::function<void(const char*, const char*)> cb) { wsLogCb_ = cb; }

    // ── RX frame callback — notifica a main.cpp cada trama leída por GM_Procedure ──
    // Evita que updateTDMProcedure() consuma tramas sin que el monitor las vea
    // bus: 0=CAN, 1=SWCAN
    using RxFrameCb = std::function<void(uint32_t id, uint8_t* data, uint8_t len, uint8_t bus)>;
    void setRxFrameCallback(RxFrameCb cb) { rxFrameCb_ = cb; }

    // Test helpers (exposed via serial commands)
    void startCaptureNow() { startDataCapture(); }
    void stopCaptureNow() { stopDataCapture(); }
    void startWindowNow(uint32_t ms_from_now) { startWindowCapture(millis() + ms_from_now); }

    // PRESENCE (exposed publicly)
    void setPresence(uint32_t id, uint8_t *data, uint8_t len);
    void setPresenceInterval(uint32_t ms);
    void enablePresence(bool enable);
    void sendPresenceNow();

    // Logging/Data capture
    void printCapturedData();
    void saveCapturedDataToFile(const char *filename);
    void printStatus();

    // Detección IMMO (expuestos públicamente)
    void setImmoCanConfig(uint32_t id, uint8_t byteIndex, uint8_t mask, uint8_t offValue);
    bool isImmoOffDetected() { return immo_off_flag_; }
    void clearImmoOffDetectedFlag() { immo_off_flag_ = false; }

    // End-of-cycle confirmation helpers (públicos para menu)
    bool isWaitingEndConfirmation() { return waiting_end_confirmation_; }
    bool isWaitingImmoOffPostCycle() { return waiting_immo_off_postcycle_; }
    void processEndCycleConfirmation(bool confirmed);
    void manualImmoOffPostCycle();

private:
    CANDriver *can_;
    SWCANDriver *swcan_;
    RFIDModule *rfid_;

    // Estado de la FSM
    ProcedureState current_state_;
    uint32_t state_start_time_;
    uint8_t cycle_count_;

    // Flags
    bool ignition_on_;
    bool tdm_ready_;
    bool capture_started_;             // Flag para iniciar captura a los 9:30
    bool capture_window_active_;       // true si la ventana automática está activa
    uint32_t capture_window_end_time_; // timestamp absoluto (millis) de fin de ventana
    bool window_started_capture_;      // true si la captura fue iniciada por la ventana (preservar buffer)

    // Progreso / impresión periódica
    uint32_t last_progress_print_time_;

    // Estado al final de ciclo: confirmar IMMO y controlar espera no bloqueante
    bool waiting_end_confirmation_;        // true cuando se pregunta al operario al final de ciclo
    bool end_confirmation_waiting_;        // true cuando esperamos los 5s de corte contacto para transicionar
    uint32_t end_confirmation_wait_start_; // timestamp para el corte de 5s
    bool waiting_immo_off_postcycle_;      // true si en fin de ciclo el IMMO no se apagó y esperamos IMMO_OFF
    uint8_t pending_cycle_num_;            // ciclo para el que pedimos confirmación

    // Almacenamiento de datos CAN capturados (AMBOS buses) — en PSRAM
    PSRAMVector<CANDataLog> captured_packets_;

    // Métodos de estado
    void onStateIdle();
    void onStateWaitingIgnition();
    void onStateCycle(uint8_t cycle_num);
    void onStateFinish();

    // Manual confirmations (por hardware o por operador)
    void confirmDoorCycle();
    void setSecurityLightOff(bool state);
    void setKeyIdOk(bool state);

    // Captura de datos
    void checkAndCaptureCANData();   // Lee CAN normal
    void checkAndCaptureSWCANData(); // Lee SWCAN
    void startDataCapture();         // Iniciar captura (limpia buffer)
    void stopDataCapture();          // Detener captura (imprime resumen)
    void clearDataBuffer();          // Limpiar buffer

    // Captura en ventana automatizada (último minuto + 2 minutos post-estado)
    void startWindowCapture(uint32_t end_time);
    void stopWindowCapture();
    bool isCaptureWindowActive() { return capture_window_active_; }

    // PRE-CAPTURE buffer (circular) para retener paquetes antes del evento — en PSRAM
    static const size_t MAX_PREBUF_ENTRIES = 1200; // número máximo de entradas en buffer previo
    PSRAMVector<CANDataLog> pre_capture_buffer_;
    void addToPreBuffer(const CANDataLog &log);
    void dumpPreBufferToCaptured();

    // Detección automática IMMO_OFF via CAN (configurable)
    bool immo_detect_enabled_;
    uint32_t immo_can_id_;
    uint8_t immo_byte_index_;
    uint8_t immo_mask_;
    uint8_t immo_off_value_;
    bool immo_off_flag_; // se pone a true cuando detecta IMMO_OFF

    // Utilidades
    void transitionTo(ProcedureState new_state);
    void respondToKeyIDRequest(uint8_t *rfid_id);

    // Key learning + TDM simulation
    bool learning_mode_;
    bool simulate_tdm_;
    class KeyProtocol *keyProto_;

    // Generated keys (without RFID dependency)
    uint8_t generated_keys_[2][4]; // Primary and secondary keys
    uint8_t active_key_index_; // 0=primary, 1=secondary

    // SWCAN Filtering for TDM Security Trinity
    bool swcan_filter_enabled_;
    PSRAMVector<uint32_t> swcan_allowed_ids_; // 0x241, 0x641, 0x621, 0x1F9, 0x1F1

    // SWCAN TDM Simulation
    bool wakeup_done_;             // true after wake-up sequence completed
    bool swcan_tdm_enabled_;
    uint32_t tdm_request_id_;      // 0x241 (BCM Request)
    uint32_t tdm_response_id_;     // 0x641 (TDM Response)
    uint32_t tdm_presence_id_;     // 0x621 (Presence/Wake-up)
    uint32_t tdm_status_id_;       // 0x1F9 or 0x1F1 (Status)
    uint32_t tdm_sim_interval_ms_; // 100-200ms
    uint32_t last_tdm_send_ms_;
    uint8_t tdm_response_data_[8]; // Payload for 0x641
    uint32_t tdm_tx_log_count_ = 0;  // Contador para throttle del log de TX

    // wsLog callback (set from main.cpp)
    std::function<void(const char*, const char*)> wsLogCb_;
    // RX frame callback (forwards frames to monitor)
    RxFrameCb rxFrameCb_;

    // ═══ TDM Procedure State ═══
    bool     tdm_procedure_running_;  // Master flag for coordinated procedure
    uint32_t tdm_proc_start_ms_;      // millis() when procedure started
    uint32_t tdm_nvs_last_save_ms_;   // Last NVS save timestamp
    bool     tdm_handshake_ok_;       // 0xF8 byte3: 58→00 detected
    bool     tdm_ecu_unlocked_;       // 0x7E2: 6F 2F detected
    bool     tdm_security_light_off_; // 0x1F9 light went off
    uint8_t  tdm_proc_phase_;         // 0=idle, 1=wakeup, 2=sync, 3=timer, 4=done
    uint32_t tdm_first_641_ms_;       // When first 0x641 was sent (Evento A)
    uint32_t tdm_bcm_challenge_count_; // Count of 0x241 received
    uint8_t  tdm_end_burst_remain_;   // Frames restantes del burst de presencia final (0x621)
    uint32_t tdm_end_burst_next_ms_;  // Proximo envio del burst final (non-blocking)
    // Cycle Validator
    class CycleValidator *cv_;
    // PRESENCE (SWCAN) - presencia de TDM para aprendizaje sin RFID
    bool presence_enabled_;          // si true, envía trama periódica
    uint32_t presence_id_;           // e.g., 0x621
    uint8_t presence_len_;           // longitud de datos (4 o 5 típicamente)
    uint8_t presence_data_[8];       // payload a enviar
    uint32_t presence_interval_ms_;  // intervalo entre envíos (ej. 200 ms)
    uint32_t last_presence_send_ms_; // timestamp del último envío

    // Critical Event Logging (delegated to TDM_Security)
    TDMSecurity* tdmSec_;          // TDM Security module (owns lifecycle)

    // Legacy delta state (kept for backward compat, delegates to tdmSec_)
    uint32_t last_response_time;     // Para timing de respuesta 0x641
    // TDM response queue/task
    void scheduleTdmResponse(uint32_t req_id, uint8_t* data, uint8_t dlc);
    // Retry/pause handling
    uint32_t retry_pause_until_;
    // Helper to save single frame to LittleFS
    void saveFrameToFile(uint32_t id, uint8_t* data, uint8_t dlc, const char* prefix="frame");

    // ─── KL FSM private state ────────────────────────────────────────────────
    KLState  kl_state_;          // Estado actual de la FSM KL
    uint8_t  kl_cycle_;          // Ciclos completados (0-3)
    bool     kl_ign_on_;         // true = 0x1F1 IGN ON detectado
    uint32_t kl_timeout_ms_;     // Timeout para estados de espera
    uint8_t  kl_challenge_[8];   // Seed recibido en 0x4D2
    // Helper: enviar trama 0x4D1 START al BCM
    void kl_send4D1();

    // ─── TDM MODE / PLAN / ROLLING tracking ─────────────────────────────────
    uint8_t  tdm_mode_id_ = 0;            // 0=STD,1=ROLLING,2=REACTIVE,3=BURST,4=ADAPTIVE
    uint8_t  tdm_strategy_id_ = 0;        // 0=PLAN_A .. 4=PLAN_C_TIMING
    uint32_t tdm_plan_b_activations_ = 0; // Veces que se cambió de plan
    uint8_t  tdm_rolling_byte_idx_ = 4;   // Byte del payload que rota
    uint8_t  tdm_rolling_counter_ = 0;    // Valor actual del byte rolling
    uint32_t tdm_sent_641_ = 0;           // Tramas 0x641 enviadas
    uint32_t tdm_sent_621_ = 0;           // Tramas 0x621 enviadas
    uint8_t  presence_621_session_ = 0;   // Contador sesión 0x621 (max 3)
    uint8_t  presence_621_limit_ = 3;     // Límite 0x621 por sesión
    uint8_t  tdm_wakeup_count_ = 5;       // Wakeup frames configuradas
    // Helper: aplicar cambios de payload/timing según estrategia activa
    void applyTDMStrategy() {
        switch (tdm_strategy_id_) {
            case 0: // PLAN_A (USA default)
                tdm_response_data_[4] = 0x40;
                break;
            case 1: // PLAN_B_PURGE — purge payload alternativo
                tdm_response_data_[4] = 0x60;
                tdm_response_data_[5] = 0x01;
                break;
            case 2: // PLAN_B_BAUD — cambiar intervalo a 100ms (más agresivo)
                tdm_sim_interval_ms_ = 100;
                tdm_response_data_[4] = 0x60;
                break;
            case 3: // PLAN_C_PAYLOAD — payload experimental
                tdm_response_data_[4] = 0x80;
                tdm_response_data_[5] = 0x02;
                tdm_response_data_[6] = 0x01;
                break;
            case 4: // PLAN_C_TIMING — burst rápido con intervalo corto
                tdm_sim_interval_ms_ = 50;
                break;
        }
        Serial.printf("[TDM] Estrategia aplicada: %s\n", getTDMStrategyName());
    }
};

#endif
