#include "GM_Procedure.h"

// Variables para temporizador y validación
static uint32_t cycle_timer = 0;
static uint32_t last_security_light_check = 0;
static bool security_light_detected = false;

#include "KeyProtocol.h"
#include "CycleValidator.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

// Globals for TDM response task
struct TdmItem { uint32_t respId; uint8_t data[8]; uint8_t dlc; uint32_t send_at; };
static QueueHandle_t g_tdmQueue = NULL;
static GMProcedure* g_gm_instance = NULL;

GMProcedure::GMProcedure(CANDriver *can, SWCANDriver *swcan, RFIDModule *rfid)
    : can_(can), swcan_(swcan), rfid_(rfid), current_state_(STATE_IDLE),
      state_start_time_(0), cycle_count_(0), ignition_on_(false), tdm_ready_(false),
      capture_started_(false), capture_window_active_(false), capture_window_end_time_(0), window_started_capture_(false),
      learning_mode_(false), simulate_tdm_(false), immo_detect_enabled_(false), immo_can_id_(0), immo_byte_index_(0), immo_mask_(0xFF), immo_off_value_(0), immo_off_flag_(false),
      last_progress_print_time_(0), waiting_end_confirmation_(false), end_confirmation_waiting_(false), end_confirmation_wait_start_(0), waiting_immo_off_postcycle_(false), pending_cycle_num_(0),
      presence_enabled_(false), presence_id_(0x621), presence_len_(4), presence_interval_ms_(200), last_presence_send_ms_(0),
      swcan_filter_enabled_(false), wakeup_done_(false), swcan_tdm_enabled_(false), tdm_request_id_(0x241), tdm_response_id_(0x641), tdm_presence_id_(0x621), tdm_status_id_(0x1F9), tdm_sim_interval_ms_(150), last_tdm_send_ms_(0),
      last_response_time(0), active_key_index_(0)
{
    // Initialize TDM procedure state
    tdm_procedure_running_ = false;
    tdm_proc_start_ms_ = 0;
    tdm_nvs_last_save_ms_ = 0;
    tdm_handshake_ok_ = false;
    tdm_ecu_unlocked_ = false;
    tdm_security_light_off_ = false;
    tdm_proc_phase_ = 0;
    tdm_first_641_ms_ = 0;
    tdm_bcm_challenge_count_ = 0;
    tdm_end_burst_remain_ = 0;
    tdm_end_burst_next_ms_ = 0;

    keyProto_ = new KeyProtocol();
    cv_ = new CycleValidator();
    tdmSec_ = new TDMSecurity();  // TDM Security module

    // ─── KL FSM init ───────────────────────────────────────────────────────
    kl_state_     = KL_IDLE;
    kl_cycle_     = 0;
    kl_ign_on_    = false;
    kl_timeout_ms_= 0;
    memset(kl_challenge_, 0, sizeof(kl_challenge_));
    
    // Pre-reservar vectores en PSRAM para evitar fragmentación
    pre_capture_buffer_.reserve(MAX_PREBUF_ENTRIES);
    captured_packets_.reserve(MAX_LOG_ENTRIES);
    
    // Initialize generated keys
    memset(generated_keys_, 0, sizeof(generated_keys_));
    
    // Default TDM presence data: B0=0x01, B1-B3=BD DF DB (mismo que TDM real)
    presence_data_[0] = 0x01;
    presence_data_[1] = 0xBD;
    presence_data_[2] = 0xDF;
    presence_data_[3] = 0xDB;
    for (int i = 4; i < 8; i++)
        presence_data_[i] = 0;
    // Default TDM response data: B0=0x01, B1-B3=BD DF DB, B4=0x40
    tdm_response_data_[0] = 0x01;
    tdm_response_data_[1] = 0xBD;
    tdm_response_data_[2] = 0xDF;
    tdm_response_data_[3] = 0xDB;
    tdm_response_data_[4] = 0x40;
    for (int i = 5; i < 8; i++)
        tdm_response_data_[i] = 0x00;

    // Initialize SWCAN allowed IDs - Strict whitelist
    swcan_allowed_ids_.clear();
    swcan_allowed_ids_.push_back(0x241); // BCM Request
    swcan_allowed_ids_.push_back(0x641); // TDM Response
    swcan_allowed_ids_.push_back(0x621); // Presence
    swcan_allowed_ids_.push_back(0x1F9); // Security Status
    swcan_allowed_ids_.push_back(0xF8);  // Immobilizer

    // Inicializar retry/pause
    retry_pause_until_ = 0;

    // Registrar instancia global accesible por la tarea
    g_gm_instance = this;
    // Crear cola si no existe
    if (g_tdmQueue == NULL) {
        g_tdmQueue = xQueueCreate(10, sizeof(TdmItem));
        if (g_tdmQueue != NULL) {
            // Crear tarea de alta prioridad en Core 0
            auto tdmTask = [](void* pv) {
                QueueHandle_t q = (QueueHandle_t)pv;
                TdmItem item;
                for (;;) {
                    if (xQueueReceive(q, &item, portMAX_DELAY) == pdTRUE) {
                        int32_t wait = (int32_t)(item.send_at - millis());
                        if (wait > 0) vTaskDelay(pdMS_TO_TICKS(wait));
                        // Respect retry pause
                        if (g_gm_instance && millis() < g_gm_instance->retry_pause_until_) {
                            vTaskDelay(pdMS_TO_TICKS(g_gm_instance->retry_pause_until_ - millis()));
                        }
                        // Enviar respuesta SWCAN si el objeto existe
                        if (g_gm_instance && g_gm_instance->swcan_) {
                            g_gm_instance->swcan_->sendMessage(item.respId, item.data, item.dlc);
                        }
                        // ═══ DUAL-BUS: También enviar respuesta reactiva por CAN HS ═══
                        if (g_gm_instance && g_gm_instance->can_) {
                            g_gm_instance->can_->sendMessage(item.respId, item.data, item.dlc);
                        }
                    }
                }
            };
            // Crear tarea de alta prioridad en Core 0
            // NOTA: FreeRTOS en ESP32-S3 requiere stack en RAM interna
            // (xPortcheckValidStackMem rechaza PSRAM), usar xTaskCreatePinnedToCore
            xTaskCreatePinnedToCore((TaskFunction_t)tdmTask, "TDM_RESP", 4096, g_tdmQueue, 20, NULL, 0);
        }
    }
}

void GMProcedure::setSWCANFilterEnabled(bool enable)
{
    swcan_filter_enabled_ = enable;
    if (enable)
    {
        Serial.println("[SWCAN] Filtro activado - Solo IDs: 0x241, 0x641, 0x621, 0x1F9, 0x1F1");
    }
    else
    {
        Serial.println("[SWCAN] Filtro desactivado");
    }
}

void GMProcedure::setSWCANTDMEnabled(bool enable)
{
    // ═══ LEGACY — Envío periódico de 0x641 ═══
    // Reemplazado por respuesta reactiva en startTDMProcedure().
    // Se mantiene el setter pero se recomienda usar tdm_start en su lugar.
    if (tdm_procedure_running_) {
        Serial.println("[SWCAN TDM] ⚠ Ignorado — Procedimiento TDM coordinado activo");
        return;
    }
    swcan_tdm_enabled_ = enable;
    if (enable) {
        presence_621_session_ = 0;  // Reset contador 0x621 por sesión
        Serial.println("[SWCAN TDM] Simulación periódica activada (legacy)");
    } else {
        Serial.println("[SWCAN TDM] Simulación periódica desactivada");
    }
}

void GMProcedure::setTDMSimInterval(uint32_t ms)
{
    tdm_sim_interval_ms_ = ms;
    Serial.printf("[SWCAN TDM] Intervalo ajustado: %lums\n", ms);
}

void GMProcedure::stopKeyLearning()
{
    learning_mode_ = false;
    Serial.println("[GM] MODO LEARNING DESACTIVADO (legacy — usar generateKeyPair)");
}

void GMProcedure::showSavedKey()
{
    uint8_t key[8];
    uint8_t klen = 0;
    if (keyProto_->getKey(key, klen))
    {
        Serial.print("[GM] Key guardada: ");
        for (int i = 0; i < klen; i++)
        {
            if (key[i] < 0x10)
                Serial.print("0");
            Serial.print(key[i], HEX);
            Serial.print(" ");
        }
        Serial.println();
    }
    else
    {
        Serial.println("[GM] No hay Key guardada");
    }
}

void GMProcedure::start()
{
    // ═══ LEGACY REDIRIGIDO A TDM PROCEDURE ═══
    // La FSM de 3 ciclos ya no se usa. start() ahora lanza el procedimiento TDM.
    Serial.println("[GM] start() redirigido → startTDMProcedure()");
    startTDMProcedure();
}

void GMProcedure::reset()
{
    transitionTo(STATE_IDLE);
    cycle_count_ = 0;
    ignition_on_ = false;
    tdm_ready_ = false;
    capture_started_ = false;
    clearDataBuffer();
    Serial.println("[GM] Procedimiento reiniciado");
}

void GMProcedure::update()
{
    // ═══ FSM LEGACY DESHABILITADA ═══
    // El procedimiento TDM coordinado (startTDMProcedure) reemplaza completamente
    // la máquina de estados de 3 ciclos. update() ya no ejecuta la FSM.
    // Solo se mantiene updateTDMProcedure() llamado desde loop().
    // Si se necesita la FSM legacy en el futuro, descomentar el switch.
    /*
    switch (current_state_)
    {
    case STATE_IDLE:              onStateIdle(); break;
    case STATE_WAITING_IGNITION:  onStateWaitingIgnition(); break;
    case STATE_CYCLE_1:           onStateCycle(1); break;
    case STATE_CYCLE_2:           onStateCycle(2); break;
    case STATE_CYCLE_3:           onStateCycle(3); break;
    case STATE_FINISH:            onStateFinish(); break;
    default: break;
    }
    */
}

void GMProcedure::onStateIdle()
{
    // Esperando comando "START" en serial
    // (Implementado en main.cpp)
}

void GMProcedure::onStateWaitingIgnition()
{
    if (ignition_on_)
    {
        Serial.println("[GM] IGNICIÓN ON detectada!");
        tdm_ready_ = true;
        transitionTo(STATE_CYCLE_1);
    }
}

void GMProcedure::onStateCycle(uint8_t cycle_num)
{
    uint32_t elapsed = getElapsedTime();

    // Iniciar captura de datos a los 9:30 (AMBOS buses) si configurado
    if (elapsed >= CAPTURE_START_OFFSET && !capture_started_)
    {
        startDataCapture();
    }

    // Ventana automática: iniciar captura cuando quede 1 minuto y mantener 2 min tras el final
    const uint32_t PRE_MS = 60UL * 1000UL;        // 1 minuto
    const uint32_t POST_MS = 2UL * 60UL * 1000UL; // 2 minutos
    uint32_t cycle_end_time = state_start_time_ + CYCLE_DURATION;
    uint32_t window_start_time = (cycle_end_time > PRE_MS) ? (cycle_end_time - PRE_MS) : state_start_time_;
    uint32_t window_end_time = cycle_end_time + POST_MS;

    if (!capture_window_active_ && millis() >= window_start_time)
    {
        startWindowCapture(window_end_time);
    }

    if (capture_window_active_ && millis() >= capture_window_end_time_)
    {
        stopWindowCapture();
    }

    // Capturar datos de CAN normal y SWCAN continuamente (se activa si capture_started_ o capture_window_active_)
    checkAndCaptureCANData();
    checkAndCaptureSWCANData();

    // ═══ BLOQUES LEGACY DESHABILITADOS ═══
    // learning_mode_ y simulate_tdm_ ya no se ejecutan aquí.
    // El procedimiento TDM coordinado (updateTDMProcedure) maneja toda la lógica
    // de respuesta reactiva SWCAN, presencia, y monitoreo.
    // (onStateCycle ya no se llama desde update() de todas formas)

    // Manejo de PRESENCE (envío periódico en SWCAN) — solo si legacy FSM activa
    // SKIP si el procedimiento TDM coordinado está activo (lo maneja updateTDMProcedure)
    if ((current_state_ == STATE_CYCLE_1 || current_state_ == STATE_CYCLE_2 || current_state_ == STATE_CYCLE_3) && presence_enabled_ && !tdm_procedure_running_)
    {
        uint32_t now = millis();
        if (now - last_presence_send_ms_ >= presence_interval_ms_)
        {
            sendPresenceNow();
            last_presence_send_ms_ = now;
        }
    }

    // SWCAN TDM Simulation: Enviar 0x641 periódicamente si activado
    // SKIP: updateTDMProcedure() ya lo maneja cuando swcan_tdm_enabled_
    // Este bloque solo se activa si updateTDMProcedure() NO está corriendo
    // (safety net para el caso donde solo update() se llama)
    if (swcan_tdm_enabled_ && !tdm_procedure_running_)
    {
        // updateTDMProcedure() corre justo después y maneja el TX real.
        // Solo enviar aquí si last_tdm_send_ms_ indica que TDMProcedure no envió.
        // (En práctica: updateTDMProcedure siempre corre, así que este bloque
        //  queda como fallback silencioso — no duplicar log)
    }

    // Mostrar progreso periódico (cada 30s), y cada 1s durante el último minuto
    uint32_t remaining = (elapsed >= CYCLE_DURATION) ? 0 : (CYCLE_DURATION - elapsed);
    uint32_t now = millis();
    if ((remaining > 60000 && (now - last_progress_print_time_ >= 30000)) ||
        (remaining <= 60000 && (now - last_progress_print_time_ >= 1000)))
    {
        last_progress_print_time_ = now;
        Serial.print("[GM] Ciclo ");
        Serial.print(cycle_num);
        Serial.print(" - Tiempo transcurrido: ");
        Serial.print(elapsed / 1000);
        Serial.print(" s | Restan: ");
        Serial.print(remaining / 1000);
        Serial.print(" s - Paquetes capturados: ");
        Serial.println(captured_packets_.size());

        if (remaining <= 60000 && !capture_window_active_)
        {
            // Iniciamos ventana si no se ha iniciado
            uint32_t cycle_end_time = state_start_time_ + CYCLE_DURATION;
            uint32_t window_start_time = (cycle_end_time > 60000) ? (cycle_end_time - 60000) : state_start_time_;
            startWindowCapture(cycle_end_time + 2UL * 60UL * 1000UL);
            Serial.println("[GM] >>> INICIANDO GRABACIÓN (ULTIMO MIN) - Mostrando paquetes en vivo...");
        }
    }

    // Si se cumplen 10 minutos, pedir confirmación al operador en lugar de transicionar directamente
    if (elapsed >= CYCLE_DURATION && !waiting_end_confirmation_ && !end_confirmation_waiting_)
    {
        // Detener captura normal (la ventana puede permanecer si fue iniciada por ventana)
        if (capture_started_)
            stopDataCapture();

        waiting_end_confirmation_ = true;
        pending_cycle_num_ = cycle_num;
        Serial.println("[GM] >>> CICLO FINALIZADO: ¿Se apagó el testigo IMMO? Ingrese 1=SI  2=NO");
        Serial.println("[GM] - Si responde 1: cortar contacto 5s y pasar al siguiente ciclo");
        Serial.println("[GM] - Si responde 2: esperar a IMMO_OFF (escriba IMMO_OFF o espere detección CAN)");
    }

    // Si la confirmación fue afirmativa y estamos esperando el corte (non-blocking)
    if (end_confirmation_waiting_)
    {
        if (millis() - end_confirmation_wait_start_ >= CUTOFF_WAIT)
        {
            // proceder a siguiente estado
            if (cycle_num < 3)
            {
                ProcedureState next_state = (cycle_num == 1) ? STATE_CYCLE_2 : STATE_CYCLE_3;
                end_confirmation_waiting_ = false;
                transitionTo(next_state);
            }
            else
            {
                end_confirmation_waiting_ = false;
                transitionTo(STATE_FINISH);
            }
        }
    }
}

// Simular petición entrante (para testing sin hardware MCP2515)
void GMProcedure::simulateRequest(uint32_t req_id)
{
    Serial.print("[GM][SIMULATE] Simulando petición ID: 0x");
    Serial.println(req_id, HEX);
    uint32_t req = 0, resp = 0;
    keyProto_->getMapping(req, resp);

    // Si estamos en modo learning y tenemos key temporal, crear mapping
    if (learning_mode_ && keyProto_->hasKey())
    {
        keyProto_->setMapping(req_id, 0x641); // estándar
        keyProto_->saveToNVS();
        Serial.println("[GM][SIMULATE] Durante LEARN: mapping guardado y learning detenido.");
        stopKeyLearning();
        return;
    }

    // Si tenemos key y mapa, responder como TDM si simulado ON
    if (simulate_tdm_ && keyProto_->hasKey())
    {
        uint8_t pk[8];
        keyProto_->buildResponse(pk, 8);
        can_->sendMessage(req_id == 0 ? 0x641 : req_id, pk, 8);
        Serial.println("[GM][SIMULATE] Respuesta enviada (simulada)");
    }
    else
    {
        Serial.println("[GM][SIMULATE] No se envió respuesta: modo simulado OFF o no hay key");
    }
}

void GMProcedure::generateKeyPair() {
    Serial.println("[KEY_GEN] Generando par de llaves con HW RNG (esp_random)...");
    
    // Delegate to TDM_Security (uses esp_random, saves to NVS immediately)
    tdmSec_->generateKeyPair();
    
    // Copy keys to legacy generated_keys_ for backward compat
    uint8_t klen = 0;
    tdmSec_->getKey(0, generated_keys_[0], klen);
    tdmSec_->getKey(1, generated_keys_[1], klen);
    
    // Set primary key as active by default
    setGeneratedKey(0);
}

void GMProcedure::setGeneratedKey(uint8_t key_index) {
    if (key_index >= 2) {
        Serial.println("[KEY_GEN] ERROR: Índice de llave inválido (0=primaria, 1=secundaria)");
        return;
    }
    
    active_key_index_ = key_index;
    keyProto_->setKey(generated_keys_[key_index], 4);
    
    const char* key_name = (key_index == 0) ? "primaria" : "secundaria";
    Serial.printf("[KEY_GEN] Llave %s activada: %02X %02X %02X %02X\n", 
                  key_name,
                  generated_keys_[key_index][0], generated_keys_[key_index][1], 
                  generated_keys_[key_index][2], generated_keys_[key_index][3]);
}

void GMProcedure::onStateFinish()
{
    Serial.println("[GM] ✓ PROCEDIMIENTO COMPLETADO");
    Serial.println("[GM] La BCM ha escrito el nuevo ID de llave en su memoria");
    transitionTo(STATE_IDLE);
}

void GMProcedure::processEndCycleConfirmation(bool confirmed)
{
    if (!waiting_end_confirmation_ && !waiting_immo_off_postcycle_)
        return;

    if (confirmed)
    {
        Serial.println("[GM] Confirmación: IMMO APAGADO -> procediendo a cortar contacto 5s...");
        waiting_end_confirmation_ = false;
        end_confirmation_waiting_ = true;
        end_confirmation_wait_start_ = millis();
        // corte contacto
        ignition_on_ = false;
        // dejar que el flujo no bloqueante realice la transición después de CUTOFF_WAIT
    }
    else
    {
        Serial.println("[GM] Confirmación: IMMO sigue ENCENDIDO. Esperando IMMO_OFF manual (comando IMMO_OFF) o detección CAN...");
        waiting_end_confirmation_ = false;
        waiting_immo_off_postcycle_ = true;
    }
}

void GMProcedure::manualImmoOffPostCycle()
{
    if (!waiting_immo_off_postcycle_)
        return;
    Serial.println("[GM] IMMO_OFF recibido manualmente tras finalizar ciclo. Procediendo como confirmación.");
    waiting_immo_off_postcycle_ = false;
    // Simular confirmación positiva
    processEndCycleConfirmation(true);
}

void GMProcedure::transitionTo(ProcedureState new_state)
{
    current_state_ = new_state;
    state_start_time_ = millis();
    cycle_count_++;

    Serial.print("[GM] Transición -> ");
    Serial.println(getStateName());
}

const char *GMProcedure::getStateName()
{
    switch (current_state_)
    {
    case STATE_IDLE:
        return "IDLE (Esperando START)";
    case STATE_WAITING_IGNITION:
        return "WAITING_IGNITION";
    case STATE_CYCLE_1:
        return "CYCLE_1 (Ciclo 1/3)";
    case STATE_CYCLE_2:
        return "CYCLE_2 (Ciclo 2/3)";
    case STATE_CYCLE_3:
        return "CYCLE_3 (Ciclo 3/3)";
    case STATE_FINISH:
        return "FINISH (Completado)";
    case STATE_ERROR:
        return "ERROR";
    default:
        return "UNKNOWN";
    }
}

void GMProcedure::respondToKeyIDRequest(uint8_t *rfid_id)
{
    if (!tdm_ready_)
    {
        Serial.println("[GM] ERROR: TDM no está listo para responder");
        return;
    }

    // Construir trama CAN de respuesta
    // ID de respuesta típico para Key ID: 0x241 (BCM Request)
    uint8_t response_data[8];
    response_data[0] = rfid_id[0];
    response_data[1] = rfid_id[1];
    response_data[2] = rfid_id[2];
    response_data[3] = rfid_id[3];
    response_data[4] = 0x00;
    response_data[5] = 0x00;
    response_data[6] = 0x00;
    response_data[7] = 0x00;

    can_->sendMessage(0x641, response_data, 8); // TDM Response ID
    Serial.println("[GM] Respuesta Key ID enviada por CAN");
}

void GMProcedure::setPresence(uint32_t id, uint8_t *data, uint8_t len)
{
    presence_id_ = id;
    presence_len_ = (len > 8) ? 8 : len;
    for (int i = 0; i < presence_len_; i++)
        presence_data_[i] = data[i];
    Serial.print("[GM] PRESENCE configurado ID: 0x");
    Serial.print(presence_id_, HEX);
    Serial.print(" Len:");
    Serial.println(presence_len_);
}

void GMProcedure::setPresenceInterval(uint32_t ms)
{
    presence_interval_ms_ = ms;
    Serial.print("[GM] PRESENCE intervalo ajustado a (ms): ");
    Serial.println(ms);
}

void GMProcedure::enablePresence(bool enable)
{
    presence_enabled_ = enable;
    Serial.print("[GM] PRESENCE ");
    Serial.println(enable ? "ENABLED" : "DISABLED");
}

void GMProcedure::sendPresenceNow()
{
    if (!presence_enabled_)
        return;
    if (!swcan_)
        return;
    uint8_t d[8];
    memset(d, 0, 8);
    for (int i = 0; i < presence_len_; i++)
        d[i] = presence_data_[i];
    if (swcan_->sendMessage(presence_id_, d, presence_len_))
    {
        Serial.print("[PRESENCE SWCAN TX] ID: 0x");
        Serial.print(presence_id_, HEX);
        Serial.print(" Data:");
        for (int i = 0; i < presence_len_; i++)
        {
            if (d[i] < 0x10)
                Serial.print("0");
            Serial.print(d[i], HEX);
            Serial.print(" ");
        }
        Serial.println();
    }
    else
    {
        Serial.println("[PRESENCE SWCAN TX] Error enviando mensaje");
    }
}

// ============================================================================
// TDM Wake-up: simular arranque del TDM original
// Patrón: 0x621 cada 200ms durante 1 segundo, luego activar filtro + respuesta
// ============================================================================
void GMProcedure::performTDMWakeUp()
{
    if (!swcan_) {
        Serial.println("[TDM WAKEUP] ERROR: SWCAN driver no inicializado");
        return;
    }
    if (wakeup_done_) {
        Serial.println("[TDM WAKEUP] Ya completado anteriormente, saltando");
        return;
    }

    Serial.println("==================================================");
    Serial.println("[TDM WAKEUP] Simulando arranque de TDM original...");
    Serial.println("[TDM WAKEUP] Enviando 0x621 (Presencia) por 1 segundo");
    Serial.println("==================================================");

    // Configurar payload de presencia del TDM XL7
    // Byte 0: Status (01 = normal)
    // Byte 1-3: Identificador del módulo
    uint8_t presencePayload[4] = {0x01, 0xBD, 0xDF, 0xDB};
    setPresence(0x621, presencePayload, 4);
    enablePresence(true);

    // Enviar ráfaga de presencia: 5 envíos × 200ms = 1 segundo
    const int WAKEUP_SENDS = 5;
    const uint32_t WAKEUP_INTERVAL_MS = 200;
    int okCount = 0;

    for (int i = 0; i < WAKEUP_SENDS; i++) {
        uint8_t d[8] = {0};
        memcpy(d, presencePayload, 4);
        if (swcan_->sendMessage(0x621, d, 4)) {
            okCount++;
            Serial.printf("[TDM WAKEUP] TX #%d/5 → 0x621 [01 BD DF DB] OK\n", i + 1);
        } else {
            Serial.printf("[TDM WAKEUP] TX #%d/5 → 0x621 FALLO\n", i + 1);
        }
        if (i < WAKEUP_SENDS - 1) {
            delay(WAKEUP_INTERVAL_MS);
        }
    }

    // Activar filtro SWCAN y simulación TDM reactiva
    setSWCANFilterEnabled(true);
    setSWCANTDMEnabled(true);

    wakeup_done_ = true;

    Serial.println("==================================================");
    Serial.printf("[TDM WAKEUP] Completado: %d/%d tramas enviadas\n", okCount, WAKEUP_SENDS);
    Serial.println("[TDM WAKEUP] Filtro SWCAN: ACTIVO");
    Serial.println("[TDM WAKEUP] TDM Reactivo: ACTIVO (0x241 → 0x641)");
    Serial.println("[TDM WAKEUP] BCM no notará ausencia del TDM original");
    Serial.println("==================================================");

    // Registrar evento en TDM_Security
    if (tdmSec_) {
        uint8_t wkData[4] = {0x01, 0xBD, 0xDF, 0xDB};
        tdmSec_->pushEvent(0x621, wkData, 4, 1, TDMEvent::EVT_HANDSHAKE_OK);
    }
}

// ============================================================================
// PROCEDIMIENTO TDM COORDINADO — UN SOLO BOTÓN
// Wake-up → Sync (esperar 0x241) → Timer 10min → Mirror → Monitor milestones
// ============================================================================

void GMProcedure::startTDMProcedure()
{
    if (tdm_procedure_running_) {
        Serial.println("[TDM PROC] ⚠ Ya está en ejecución — ignorando");
        return;
    }
    Serial.println("╔══════════════════════════════════════════════════╗");
    Serial.println("║  PROCEDIMIENTO TDM COORDINADO — INICIO          ║");
    Serial.println("╚══════════════════════════════════════════════════╝");

    // Reset state
    tdm_procedure_running_ = true;
    tdm_handshake_ok_ = false;
    tdm_ecu_unlocked_ = false;
    tdm_security_light_off_ = false;
    tdm_first_641_ms_ = 0;
    tdm_bcm_challenge_count_ = 0;
    tdm_proc_phase_ = 1; // WAKEUP

    // Try to resume from NVS (survives reboot)
    CycleState saved = tdmSec_->loadCycleState();
    if (saved.elapsed_seconds > 0 && saved.elapsed_seconds < 600) {
        Serial.printf("[TDM PROC] 🔄 Resumiendo desde NVS: %lu segundos transcurridos\n", saved.elapsed_seconds);
        tdm_proc_start_ms_ = millis() - (saved.elapsed_seconds * 1000);
        tdm_proc_phase_ = 3; // Skip to TIMER
    } else {
        tdm_proc_start_ms_ = millis();
    }
    tdm_nvs_last_save_ms_ = millis();

    // FASE 1 → Presencia (0x621) se envia al FIN del countdown, no al inicio
    if (tdm_proc_phase_ == 1) {
        Serial.println("[TDM PROC] Configurando presencia (se enviara al fin del conteo)");
        // Payload de presencia para el burst final
        uint8_t presencePayload[4] = {0x01, 0xBD, 0xDF, 0xDB};
        setPresence(0x621, presencePayload, 4);
        // Habilitar filtro + TDM reactivo SIN enviar presencia todavia
        setSWCANFilterEnabled(true);
        setSWCANTDMEnabled(true);
        wakeup_done_ = true;
        tdm_end_burst_remain_ = 0;
        // Saltar directamente a TIMER
        tdm_proc_phase_ = 3;
        Serial.println("[TDM PROC] FASE 3: TIMER — Conteo iniciado (0x621 se envia al finalizar)");
    } else {
        // Reanudando desde NVS: solo habilitar filtro + reactivo
        setSWCANFilterEnabled(true);
        setSWCANTDMEnabled(true);
        wakeup_done_ = true;
        tdm_end_burst_remain_ = 0;
        Serial.println("[TDM PROC] FASE 3: TIMER — Reanudando conteo");
    }

    // Enable capture
    capture_started_ = true;
}

void GMProcedure::stopTDMProcedure()
{
    if (!tdm_procedure_running_) return;

    tdm_procedure_running_ = false;
    tdm_proc_phase_ = 0; // IDLE
    swcan_tdm_enabled_ = false;
    presence_enabled_ = false;
    capture_started_ = false;

    // Save final state to NVS
    uint32_t elapsed_s = getTDMElapsedSeconds();
    tdmSec_->saveCycleState(1, elapsed_s);

    Serial.println("╔══════════════════════════════════════════════════╗");
    Serial.println("║  PROCEDIMIENTO TDM — DETENIDO                   ║");
    Serial.printf( "║  Tiempo: %lu segundos                            \n", elapsed_s);
    Serial.printf( "║  Handshake: %s  ECU: %s  Light: %s              \n",
        tdm_handshake_ok_ ? "✓" : "✗",
        tdm_ecu_unlocked_ ? "✓" : "✗",
        tdm_security_light_off_ ? "✓" : "✗");
    Serial.println("╚══════════════════════════════════════════════════╝");
}

uint32_t GMProcedure::getTDMElapsedSeconds()
{
    if (!tdm_procedure_running_) return 0;
    return (millis() - tdm_proc_start_ms_) / 1000;
}

String GMProcedure::getTDMPhase()
{
    switch (tdm_proc_phase_) {
        case 1: return "WAKEUP";
        case 2: return "SYNC";
        case 3: return "TIMER";
        case 4: return "VALIDATION";
        case 5: return "DONE";
        default: return "IDLE";
    }
}

void GMProcedure::updateTDMProcedure()
{
    // Corre si: procedimiento TDM activo, KL FSM activo, o TX loop (swcan_tdm_enabled_) activo
    bool klActive = (kl_state_ != KL_IDLE && kl_state_ != KL_PAIRED && kl_state_ != KL_FAILED);
    if (!tdm_procedure_running_ && !klActive && !swcan_tdm_enabled_) return;

    uint32_t now = millis();
    uint32_t elapsed_s = getTDMElapsedSeconds();

    // ══════════════════════════════════════════════════════════════════════════
    // TX PERIÓDICO 0x641 — LOOP TDM (NÚCLEO DEL PROCEDIMIENTO)
    // El TDM real transmite 0x641 continuamente para declarar su presencia al BCM.
    // Sin este loop, el BCM no detecta el TDM y nunca inicia el proceso PK3+.
    // Se activa con swcan_tdm_on desde el procedimiento guiado o desde el panel.
    // ══════════════════════════════════════════════════════════════════════════
    if (swcan_tdm_enabled_ && swcan_ &&
        (now - last_tdm_send_ms_ >= tdm_sim_interval_ms_) &&
        (now >= retry_pause_until_))
    {
        last_tdm_send_ms_ = now;
        // Rolling mode: incrementar byte rotativo antes de enviar
        if (tdm_mode_id_ == 1 /* ROLLING */) {
            tdm_rolling_counter_++;
            tdm_response_data_[tdm_rolling_byte_idx_] = tdm_rolling_counter_;
        }
        if (swcan_->sendMessage(tdm_response_id_, tdm_response_data_, 8)) {
            // ═══ DUAL-BUS: También enviar 0x641 por CAN HS (500kbps) ═══
            if (can_) can_->sendMessage(tdm_response_id_, tdm_response_data_, 8);
            tdm_tx_log_count_++;
            tdm_sent_641_++;
            // WS log cada 100 envíos (reduce flood en pantalla)
            if (wsLogCb_ && (tdm_tx_log_count_ % 100 == 0)) {
                char buf[120];
                snprintf(buf, sizeof(buf),
                    "[TDM] 0x641 SW+HS ×%lu — %02X %02X %02X %02X %02X %02X %02X %02X",
                    (unsigned long)tdm_tx_log_count_,
                    tdm_response_data_[0], tdm_response_data_[1],
                    tdm_response_data_[2], tdm_response_data_[3],
                    tdm_response_data_[4], tdm_response_data_[5],
                    tdm_response_data_[6], tdm_response_data_[7]);
                wsLogCb_("ok", buf);
            }
        }
    }

    // ── Envío LIMITADO de PRESENCIA 0x621 (3× al inicio, luego solo 0x641) ──
    // El TDM real envía presencia al arrancar y luego solo 0x641.
    // Límite: presence_621_limit_ frames por sesión (default 3).
    if (swcan_ && (presence_621_session_ < presence_621_limit_) &&
        ((tdm_proc_phase_ >= 2 && tdm_proc_phase_ <= 3) || swcan_tdm_enabled_ || klActive)) {
        if (now - last_presence_send_ms_ >= presence_interval_ms_) {
            if (now >= retry_pause_until_) {
                uint8_t d[8] = {0};
                memcpy(d, presence_data_, presence_len_);
                swcan_->sendMessage(presence_id_, d, presence_len_);
                // ═══ DUAL-BUS: También enviar 0x621 por CAN HS (500kbps) ═══
                if (can_) can_->sendMessage(presence_id_, d, presence_len_);
                tdm_sent_621_++;
                presence_621_session_++;
                Serial.printf("[TDM] 0x621 presencia %u/%u\n",
                    presence_621_session_, presence_621_limit_);
                if (presence_621_session_ >= presence_621_limit_) {
                    Serial.println("[TDM] 0x621 ×3 completado → solo 0x641 en adelante");
                    if (wsLogCb_) wsLogCb_("ok", "[TDM] 0x621 x3 OK → solo 0x641");
                }
            }
            last_presence_send_ms_ = now;
        }
    }

    // ── Read SWCAN bus (handles 0x241 → 0x641 reactive, handshake detection, etc.) ──
    // We always read SWCAN when procedure is running
    if (swcan_) {
        uint32_t swcan_id = 0;
        uint8_t data[8] = {0};
        uint8_t len = 0;

        while (swcan_->readMessage(swcan_id, data, len)) {
            // Forward to monitor BEFORE any filtering
            if (rxFrameCb_) rxFrameCb_(swcan_id, data, len, 1);

            // Whitelist filter — DESHABILITADO: mostrar TODO para análisis
            // if (swcan_filter_enabled_ && !TDMSecurity::isWhitelisted(swcan_id))
            //     continue;

            // Delta logging (only prints changes)
            tdmSec_->printDelta(swcan_id, data, len);

            // ── MILESTONE A: BCM Challenge (0x241) ──
            if (swcan_id == TDM_ID_BCM_REQUEST && swcan_tdm_enabled_) {
                tdm_bcm_challenge_count_++;
                tdmSec_->pushEvent(swcan_id, data, len, 1, EVT_BCM_CHALLENGE);

                // First 0x241 → transition from SYNC to TIMER
                if (tdm_proc_phase_ == 2) {
                    tdm_proc_phase_ = 3;
                    tdm_proc_start_ms_ = millis(); // Real timer starts NOW
                    tdm_nvs_last_save_ms_ = millis();
                    Serial.println("[TDM PROC] ✅ SYNC OK — Primer 0x241 recibido");
                    Serial.println("[TDM PROC] ▶ FASE 3: TIMER — Conteo de 10 minutos iniciado");
                }

                // Schedule mirror response (20ms delay via FreeRTOS queue)
                scheduleTdmResponse(swcan_id, data, len);

                // Track first 0x641 sent time (Evento A)
                if (tdm_first_641_ms_ == 0) {
                    tdm_first_641_ms_ = millis() + 20; // Will be sent in 20ms
                    Serial.printf("[TDM PROC] 📡 Evento A: Primer 0x641 programado a +20ms\n");
                    tdmSec_->saveSingleFrame(swcan_id, data, len, "first_241");
                }
            }

            // ── MILESTONE B: Handshake 0xF8 byte3 change (58→00) ──
            if (swcan_id == TDM_ID_IMMOBILIZER && len >= 4) {
                if (tdmSec_->checkHandshake_F8(data, len)) {
                    tdm_handshake_ok_ = true;
                    tdmSec_->pushEvent(swcan_id, data, len, 1, EVT_HANDSHAKE_OK);
                    tdmSec_->saveSingleFrame(swcan_id, data, len, "handshake_F8");
                    Serial.println("[TDM PROC] ✅ Evento B: Handshake 0xF8 OK (byte3: 58→00)");
                }
            }

            // ── MILESTONE C: Security Light 0x1F9 ──
            if (swcan_id == TDM_ID_SECURITY_STS && len >= 1) {
                if (tdmSec_->checkSecurityLight(data, len)) {
                    tdm_security_light_off_ = true;
                    tdmSec_->pushEvent(swcan_id, data, len, 1, EVT_SECURITY_CHANGE);
                    tdmSec_->saveSingleFrame(swcan_id, data, len, "security_light");
                    Serial.println("[TDM PROC] ✅ Evento C: Security Light cambió (0x1F9)");
                    // Notificar al browser inmediatamente
                    if (wsLogCb_) {
                        wsLogCb_("ok", "[TDM] ✅ IMMO OFF detectado (0x1F9) — Testigo de seguridad apagado");
                    }
                }
            }

            // ── Ignition 0x1F1 ──
            if (swcan_id == TDM_ID_IGNITION && len >= 1) {
                if (tdmSec_->checkIgnition(data, len)) {
                    tdmSec_->pushEvent(swcan_id, data, len, 1, EVT_IGNITION_ON);
                    // ── KL FSM: IGN ON detectado → enviar 0x4D1 START ──
                    if (kl_state_ == KL_WAIT_IGN_ON) {
                        kl_ign_on_     = true;
                        kl_state_      = KL_SEND_START;
                        kl_timeout_ms_ = millis() + 5000UL; // 5s para recibir 0x4D2
                        Serial.println("[KL] 🔌 IGN ON detectado (0x1F1) → enviando 0x4D1");
                        kl_send4D1();
                        kl_state_ = KL_WAIT_CHALLENGE;
                    }
                }
            }

            // ── KL FSM: BCM Challenge 0x4D2 ──
            if (swcan_id == 0x4D2 && len >= 4 && kl_state_ == KL_WAIT_CHALLENGE) {
                memcpy(kl_challenge_, data, len);
                kl_state_ = KL_SEND_RESPONSE;
                Serial.printf("[KL] ❓ 0x4D2 Challenge recibido: %02X %02X %02X %02X...\n",
                              data[0], data[1], data[2], data[3]);
                // Calcular y enviar respuesta 0x4D3 usando KeyProtocol
                uint8_t resp[8] = {0};
                if (keyProto_ && keyProto_->hasKey()) {
                    keyProto_->buildResponse(resp, 8);
                } else {
                    // Sin llave guardada: usar challenge bytes XOR con patrón conocido
                    for (int i = 0; i < 4; i++) resp[i] = kl_challenge_[i] ^ 0xFF;
                }
                if (swcan_) swcan_->sendMessage(0x4D3, resp, 8);
                Serial.printf("[KL] 📩 0x4D3 Respuesta enviada: %02X %02X %02X %02X...\n",
                              resp[0], resp[1], resp[2], resp[3]);
                kl_state_      = KL_WAIT_CONFIRM;
                kl_timeout_ms_ = millis() + 5000UL; // 5s para recibir 0x4D4
            }

            // ── KL FSM: BCM Confirmation 0x4D4 ──
            if (swcan_id == 0x4D4 && len >= 1 && kl_state_ == KL_WAIT_CONFIRM) {
                bool cycleOK = (data[0] == 0x01 || data[0] == 0x00); // BCM OK
                if (cycleOK) {
                    kl_cycle_++;
                    Serial.printf("[KL] ✅ 0x4D4 Ciclo %u/3 confirmado por BCM\n", kl_cycle_);
                    if (kl_cycle_ >= 3) {
                        // 3 ciclos completos → PAIRED, guardar en NVS
                        kl_state_ = KL_PAIRED;
                        // Guardar estado de emparejamiento en NVS via KeyProtocol
                        if (keyProto_) {
                            if (!keyProto_->hasKey()) {
                                // Si no hay llave explícita, guardar challenge como key ID
                                keyProto_->setKey(kl_challenge_, 4);
                            }
                            keyProto_->saveToNVS();
                        }
                        Serial.println("[KL] 🎉 EMPAREJADO — 3 ciclos OK, llave grabada en NVS");
                        Serial.println("[KL] 🌱 Solo Mode disponible");
                    } else {
                        // Más ciclos: esperar IGN OFF
                        kl_state_      = KL_WAIT_IGN_OFF;
                        kl_ign_on_     = false;
                        kl_timeout_ms_ = millis() + 30000UL; // 30s para girar a OFF
                        Serial.printf("[KL] 🔄 Ciclo %u/3 OK → gira llave a OFF\n", kl_cycle_);
                    }
                } else {
                    kl_state_ = KL_FAILED;
                    Serial.printf("[KL] ❌ 0x4D4 FAIL (byte0=0x%02X) — KL fallido\n", data[0]);
                }
            }

            // ── KL FSM: IGN OFF detectado → siguiente ciclo ──
            if (swcan_id == TDM_ID_IGNITION && len >= 1 && kl_state_ == KL_WAIT_IGN_OFF) {
                // 0x1F1 con ignición OFF (bit4=0 o byte0<4)
                if (!tdmSec_->checkIgnition(data, len)) {
                    kl_state_      = KL_WAIT_IGN_ON;
                    kl_timeout_ms_ = millis() + 60000UL; // 60s para siguiente ciclo
                    Serial.printf("[KL] 🔌 IGN OFF → esperando IGN ON para ciclo %u/3\n", kl_cycle_ + 1);
                }
            }
        }
    }

    // ── KL FSM: Timeout check ──
    if (kl_state_ != KL_IDLE && kl_state_ != KL_PAIRED && kl_state_ != KL_FAILED) {
        if (kl_timeout_ms_ > 0 && millis() > kl_timeout_ms_) {
            Serial.printf("[KL] ⏰ Timeout en estado %s — KL fallido\n", getKLStateName());
            kl_state_ = KL_FAILED;
        }
    }

    // ── Read CAN normal (ECU monitoring) ──
    if (can_) {
        uint32_t can_id = 0;
        uint8_t data[8] = {0};
        uint8_t len = 0;

        while (can_->readMessage(can_id, data, len)) {
            // Forward to monitor
            if (rxFrameCb_) rxFrameCb_(can_id, data, len, 0);

            // ═══ Log CAN HS RX relevantes a WS (IDs de interés BCM/ECU) ═══
            // 0x241=BCM challenge, 0x641=TDM, 0x621=Presence, 0x7E0-0x7EF=UDS
            // Rate-limited: solo enviar si data cambió o cada 10s por ID
            if (wsLogCb_ && (can_id == 0x241 || can_id == 0x641 || can_id == 0x621 ||
                (can_id >= 0x7E0 && can_id <= 0x7EF) || can_id == 0x1F1 || can_id == 0x1F9)) {
                static struct { uint32_t id; uint8_t data[8]; uint8_t len; uint32_t lastMs; } hsWsDedup[8] = {};
                static uint8_t hsWsDedupN = 0;
                uint32_t nowMs = millis();
                int slot = -1;
                for (uint8_t s = 0; s < hsWsDedupN; s++) { if (hsWsDedup[s].id == can_id) { slot = s; break; } }
                if (slot < 0 && hsWsDedupN < 8) { slot = hsWsDedupN++; hsWsDedup[slot].id = can_id; hsWsDedup[slot].lastMs = 0; }
                bool sendWs = true;
                if (slot >= 0) {
                    bool same = (hsWsDedup[slot].len == len && memcmp(hsWsDedup[slot].data, data, len) == 0);
                    if (same && (nowMs - hsWsDedup[slot].lastMs < 10000)) { sendWs = false; }
                    else { hsWsDedup[slot].lastMs = nowMs; hsWsDedup[slot].len = len; memcpy(hsWsDedup[slot].data, data, len); }
                }
                if (sendWs) {
                    char buf[80];
                    snprintf(buf, sizeof(buf), "[HS RX] 0x%03X [%d] %02X %02X %02X %02X %02X %02X %02X %02X",
                        can_id, len, data[0], data[1], data[2], data[3],
                        data[4], data[5], data[6], data[7]);
                    wsLogCb_("info", buf);
                }
            }

            // ECU Busy: 0x7E2 NRC 0x21 → pause SWCAN TX 500ms
            if (can_id == 0x7E2 && len >= 3) {
                if (data[1] == 0x7F && data[2] == 0x21) {
                    retry_pause_until_ = millis() + 500;
                    Serial.println("[TDM PROC] ⏸ ECU Busy (NRC 0x21) → Pausa 500ms");
                    tdmSec_->pushEvent(can_id, data, len, 0, EVT_ECU_BUSY);
                }
                // ECU Unlock: 6F 2F
                if (tdmSec_->checkECUUnlock(data, len)) {
                    tdm_ecu_unlocked_ = true;
                    tdmSec_->pushEvent(can_id, data, len, 0, EVT_ECU_UNLOCK);
                    tdmSec_->saveSingleFrame(can_id, data, len, "ecu_unlock");
                    Serial.println("[TDM PROC] ✅ ECU DESBLOQUEADA (6F 2F en 0x7E2)");
                }
            }
        }
    }

    // ── NVS save every 60 seconds (timer persistence) ──
    if (tdm_proc_phase_ == 3 && (now - tdm_nvs_last_save_ms_) >= 60000) {
        tdm_nvs_last_save_ms_ = now;
        tdmSec_->saveCycleState(1, elapsed_s);
        Serial.printf("[TDM PROC] 💾 NVS: Timer guardado (%lu s)\n", elapsed_s);
    }

    // ── Progress print every 30 seconds ──
    static uint32_t last_proc_progress = 0;
    if (tdm_proc_phase_ == 3 && (now - last_proc_progress) >= 30000) {
        last_proc_progress = now;
        uint32_t remaining = (elapsed_s < 600) ? (600 - elapsed_s) : 0;
        Serial.printf("[TDM PROC] ⏱ %lu/%d seg | 0x241 recibidos: %lu | H:%s E:%s L:%s\n",
            elapsed_s, 600, tdm_bcm_challenge_count_,
            tdm_handshake_ok_ ? "✓" : "✗",
            tdm_ecu_unlocked_ ? "✓" : "✗",
            tdm_security_light_off_ ? "✓" : "✗");
    }

    // ── Cycle end at 600 seconds → enter VALIDATION phase ──
    // Loop stays active to keep monitoring 0x1F9 (security light / IMMO)
    if (tdm_proc_phase_ == 3 && elapsed_s >= 600) {
        tdm_proc_phase_ = 4; // VALIDATION — loop stays ON
        // DO NOT disable swcan_tdm_enabled_ — keep loop active
        // DO NOT disable presence_enabled_ — keep presence going

        Serial.println("╔══════════════════════════════════════════════════╗");
        Serial.println("║  TDM — 10 MINUTOS COMPLETADOS                   ║");
        Serial.printf( "║  Handshake 0xF8: %s                              \n", tdm_handshake_ok_ ? "OK" : "NO");
        Serial.printf( "║  Security Light: %s                              \n", tdm_security_light_off_ ? "Apagada" : "Sin cambio");
        Serial.printf( "║  ECU Unlock:     %s                              \n", tdm_ecu_unlocked_ ? "Desbloqueada" : "Sin confirmacion");
        Serial.printf( "║  0x241 recibidos: %lu                            \n", tdm_bcm_challenge_count_);
        Serial.println("║                                                  ║");
        Serial.println("║  VALIDANDO: Loop activo, esperando IMMO OFF      ║");
        Serial.println("╚══════════════════════════════════════════════════╝");

        if (wsLogCb_) {
            wsLogCb_("info", "[TDM] ⏱ 10min completados — Validando: loop activo, esperando IMMO OFF");
        }

        // If security light already off during timer, move to DONE immediately
        if (tdm_security_light_off_) {
            Serial.println("[TDM PROC] ✅ Security Light ya OFF — completando procedimiento");
            if (wsLogCb_) {
                wsLogCb_("ok", "[TDM] ✅ IMMO apagado confirmado — procedimiento exitoso");
            }
            tdm_proc_phase_ = 5; // DONE
        }
    }

    // ── VALIDATION phase: keep loop, wait for security light off ──
    if (tdm_proc_phase_ == 4) {
        // Check if security light turned off during validation
        if (tdm_security_light_off_) {
            Serial.println("[TDM PROC] ✅ IMMO OFF detectado durante validación — completando");
            if (wsLogCb_) {
                wsLogCb_("ok", "[TDM] ✅ IMMO apagado confirmado durante validación");
            }
            tdm_proc_phase_ = 5; // DONE
        }
        // Extended timeout: 3 extra minutes after 10min (13min total)
        if (elapsed_s >= 780) {
            Serial.println("[TDM PROC] ⏰ Timeout validación (13min) — IMMO no confirmado");
            if (wsLogCb_) {
                wsLogCb_("warn", "[TDM] ⏰ Timeout 13min — IMMO no se apagó, completando");
            }
            tdm_proc_phase_ = 5; // DONE
        }
    }

    // ── DONE phase: send final presence burst and stop ──
    if (tdm_proc_phase_ == 5 && tdm_end_burst_remain_ == 0) {
        swcan_tdm_enabled_ = false; // Stop reactive TX
        presence_enabled_ = false;

        // Clear NVS timer (procedure completed)
        tdmSec_->saveCycleState(0, 0);

        Serial.println("╔══════════════════════════════════════════════════╗");
        Serial.println("║  TDM — PROCEDIMIENTO COMPLETADO                  ║");
        Serial.printf( "║  IMMO: %s                                        \n", tdm_security_light_off_ ? "APAGADO ✓" : "NO CONFIRMADO");
        Serial.println("║  Enviando rafaga de presencia 0x621 (fin)        ║");
        Serial.println("╚══════════════════════════════════════════════════╝");

        // Disparar burst de presencia al fin (non-blocking, 5x 0x621 @ 200ms)
        tdm_end_burst_remain_ = 5;
        tdm_end_burst_next_ms_ = now;
    }

    // ── Burst de presencia al fin del countdown (no bloqueante) ──
    if (tdm_end_burst_remain_ > 0 && now >= tdm_end_burst_next_ms_) {
        uint8_t d[8] = {0};
        memcpy(d, presence_data_, presence_len_);
        bool ok = swcan_ ? swcan_->sendMessage(presence_id_, d, presence_len_) : false;
        Serial.printf("[TDM PROC] Presencia final #%u/5 -> 0x%03X: %s\n",
                      (unsigned)(6 - tdm_end_burst_remain_), presence_id_, ok ? "OK" : "FALLO");
        tdm_end_burst_remain_--;
        tdm_end_burst_next_ms_ = now + 200;
        if (tdm_end_burst_remain_ == 0) {
            Serial.println("[TDM PROC] Rafaga de presencia final completada");
            tdm_procedure_running_ = false; // Procedimiento completamente finalizado
        }
    }
}

// ============================================================================
// MÉTODOS DE CAPTURA DE DATOS CAN
// ============================================================================

void GMProcedure::startDataCapture()
{
    capture_started_ = true;
    // Para captura normal reiniciamos buffer
    captured_packets_.clear();
    window_started_capture_ = false;
    Serial.println("[GM] ===== INICIANDO CAPTURA DE DATOS CAN (9:30 en adelante) =====");
}

// Inicia captura para ventana (no limpia buffer si ya había registros)
void GMProcedure::startWindowCapture(uint32_t end_time)
{
    capture_window_active_ = true;
    capture_window_end_time_ = end_time;
    Serial.print("[GM] >>> Ventana de captura ACTIVADA hasta ");
    Serial.println(capture_window_end_time_);
    if (!capture_started_)
    {
        capture_started_ = true;
        window_started_capture_ = true; // marca que esta captura fue iniciada por la ventana
        Serial.println("[GM] Captura iniciada por ventana (buffer preservado)");
        // Volcar pre-buffer para recuperar paquetes previos al evento
        dumpPreBufferToCaptured();
    }
    else
    {
        Serial.println("[GM] Captura ya activa - ventana añadida");
    }
}

void GMProcedure::stopWindowCapture()
{
    capture_window_active_ = false;
    Serial.println("[GM] >>> Ventana de captura FINALIZADA");
    if (window_started_capture_)
    {
        // Detener la captura que fue iniciada por la ventana
        stopDataCapture();
        window_started_capture_ = false;
    }
}

void GMProcedure::stopDataCapture()
{
    capture_started_ = false;
    Serial.print("[GM] ===== CAPTURA FINALIZADA - PAQUETES GRABADOS: ");
    Serial.print(captured_packets_.size());
    Serial.println(" =====");

    // Guardar captura a filesystem (LittleFS) con nombre significativo
    char fname[64];
    const char *stage = "unknown";
    switch (current_state_)
    {
    case STATE_CYCLE_1:
        stage = "C1";
        break;
    case STATE_CYCLE_2:
        stage = "C2";
        break;
    case STATE_CYCLE_3:
        stage = "C3";
        break;
    default:
        stage = "GEN";
        break;
    }
    snprintf(fname, sizeof(fname), "/captures/capture_%s_%lu.csv", stage, millis());
    saveCapturedDataToFile(fname);

    printCapturedData();
}

void GMProcedure::clearDataBuffer()
{
    captured_packets_.clear();
    capture_started_ = false;
}

void GMProcedure::checkAndCaptureCANData()
{
    if (!capture_started_ && !capture_window_active_)
        return;

    // Leer mensajes CAN normal (bus 500 kbps)
    uint32_t can_id = 0;
    uint8_t data[8] = {0};
    uint8_t len = 0;

    while (can_->readMessage(can_id, data, len))
    {
        // Forward to monitor
        if (rxFrameCb_) rxFrameCb_(can_id, data, len, 0);

        CANDataLog log_entry;
        log_entry.timestamp = getElapsedTime();
        log_entry.can_id = can_id;
        log_entry.dlc = len;
        log_entry.bus_type = 0; // CAN normal
        memcpy(log_entry.data, data, len);

        // Agregar al pre-buffer siempre para no perder tráfico previo al evento
        addToPreBuffer(log_entry);

        // Si captura está activa o la ventana está activa, también guardar en buffer final
        if (capture_started_ || capture_window_active_)
        {
            if (captured_packets_.size() < MAX_LOG_ENTRIES)
            {
                captured_packets_.push_back(log_entry);
            }
        }

        // Detección automática IMMO_OFF si está configurada (por ID CAN)
        if (immo_detect_enabled_ && can_id == immo_can_id_ && len > immo_byte_index_)
        {
            uint8_t b = data[immo_byte_index_];
            if ((b & immo_mask_) == immo_off_value_)
            {
                if (!immo_off_flag_)
                {
                    immo_off_flag_ = true;
                    Serial.println("[GM] ⚡ IMMO_OFF detectado automáticamente por CAN");
                }
            }
        }

        // ========= ECU Monitoring on CAN normal (BCM→ECM) =========
        // ECU Busy: 0x7E2 with NRC 0x21 -> pause SWCAN TX 500ms
        if (can_id == 0x7E2 && len >= 3) {
            if (data[1] == 0x7F && data[2] == 0x21) {
                retry_pause_until_ = millis() + 500;
                Serial.println("[CAN] ECU Busy (NRC 0x21) → Pausing SWCAN TX 500ms");
                tdmSec_->pushEvent(can_id, data, len, 0, EVT_ECU_BUSY);
            }
            // ECU Unlock: data[1]=0x6F, data[2]=0x2F
            if (tdmSec_->checkECUUnlock(data, len)) {
                Serial.println("[CAN] ✅ ECU DESBLOQUEADA (6F 2F detectado en 0x7E2)");
                tdmSec_->pushEvent(can_id, data, len, 0, EVT_ECU_UNLOCK);
                tdmSec_->saveSingleFrame(can_id, data, len, "ecu_unlock");
            }
        }

        // ECU response on 0x7EA (positive response to BCM diagnostic)
        if (can_id == 0x7EA && len >= 2) {
            Serial.printf("[CAN] ECM Response 0x7EA: ");
            for (uint8_t i = 0; i < len; i++) Serial.printf("%02X ", data[i]);
            Serial.println();
        }

        // Live display if in capture window
        if (capture_window_active_)
        {
            Serial.print("[LIVE CAN RX] @");
        }
        else
        {
            Serial.print("[CAN LOG] @");
        }
        Serial.print(log_entry.timestamp / 1000);
        Serial.print("s ID:0x");
        Serial.print(log_entry.can_id, HEX);
        Serial.print(" DLC:");
        Serial.print(len);
        Serial.print(" Data:");
        for (int i = 0; i < len; i++)
        {
            Serial.print(" ");
            if (log_entry.data[i] < 0x10)
                Serial.print("0");
            Serial.print(log_entry.data[i], HEX);
        }
        Serial.println();
    }
}

void GMProcedure::checkAndCaptureSWCANData()
{
    if (!capture_started_ && !capture_window_active_ && !swcan_tdm_enabled_)
        return;

    // Leer mensajes SWCAN (bus 33.3 kbps)
    uint32_t swcan_id = 0;
    uint8_t data[8] = {0};
    uint8_t len = 0;

    while (swcan_->readMessage(swcan_id, data, len))
    {
        // Forward to monitor BEFORE any filtering
        if (rxFrameCb_) rxFrameCb_(swcan_id, data, len, 1);

        // Aplicar filtro whitelist — DESHABILITADO: mostrar TODO para análisis
        // if (swcan_filter_enabled_ && !TDMSecurity::isWhitelisted(swcan_id))
        // {
        //     continue; // ID no está en whitelist SWCAN
        // }

        // Process delta logging for critical SWCAN messages (0x1F9, 0xF8)
        tdmSec_->printDelta(swcan_id, data, len);

        // Handshake detection: 0xF8 byte3 58→00
        if (swcan_id == TDM_ID_IMMOBILIZER && len >= 4) {
            if (tdmSec_->checkHandshake_F8(data, len)) {
                tdmSec_->pushEvent(swcan_id, data, len, 1, EVT_HANDSHAKE_OK);
                tdmSec_->saveSingleFrame(swcan_id, data, len, "handshake_F8");
            }
        }

        // Security light change: 0x1F9
        if (swcan_id == TDM_ID_SECURITY_STS && len >= 1) {
            if (tdmSec_->checkSecurityLight(data, len)) {
                tdmSec_->pushEvent(swcan_id, data, len, 1, EVT_SECURITY_CHANGE);
                tdmSec_->saveSingleFrame(swcan_id, data, len, "security");
            }
        }

        // Ignition validation: 0x1F1 bit4 = ON (SWCAN bus)
        if (swcan_id == TDM_ID_IGNITION && len >= 1) {
            if (tdmSec_->checkIgnition(data, len)) {
                if (Serial.availableForWrite() > 32) Serial.println("[IGNITION] Llave detectada en ON (0x1F1 bit4) [SWCAN]");
                tdmSec_->pushEvent(swcan_id, data, len, 1, EVT_IGNITION_ON);
            }
        }

        // Reactive TDM Response: If we receive 0x241 (BCM Request) on SWCAN, schedule 0x641 response in 20ms
        if (swcan_id == TDM_ID_BCM_REQUEST && swcan_tdm_enabled_)
        {
            tdmSec_->pushEvent(swcan_id, data, len, 1, EVT_BCM_CHALLENGE);
            scheduleTdmResponse(swcan_id, data, len);
            if (Serial.availableForWrite() > 32) Serial.println("[TDM] 📡 BCM Request 0x241 received [SWCAN] → scheduled 0x641 in 20ms");
        }

        CANDataLog log_entry;
        log_entry.timestamp = getElapsedTime();
        log_entry.can_id = swcan_id;
        log_entry.dlc = len;
        log_entry.bus_type = 1; // SWCAN
        memcpy(log_entry.data, data, len);

        // Agregar al pre-buffer siempre
        addToPreBuffer(log_entry);

        // Si captura activa o ventana, agregar al buffer final
        if (capture_started_ || capture_window_active_)
        {
            if (captured_packets_.size() < MAX_LOG_ENTRIES)
                captured_packets_.push_back(log_entry);
        }

        if (capture_window_active_)
            Serial.print("[LIVE SWCAN RX] @");
        else
            Serial.print("[SWCAN LOG] @");
        Serial.print(log_entry.timestamp / 1000);
        Serial.print("s ID:0x");
        Serial.print(log_entry.can_id, HEX);
        Serial.print(" DLC:");
        Serial.print(len);
        Serial.print(" Data:");
        for (int i = 0; i < len; i++)
        {
            Serial.print(" ");
            if (log_entry.data[i] < 0x10)
                Serial.print("0");
            Serial.print(log_entry.data[i], HEX);
        }
        Serial.println();
    }

    // NOTE: Reactive 0x641 response now handled exclusively by
    // Core 0 FreeRTOS task via scheduleTdmResponse() queue.
    // No inline polling needed here.
}

void GMProcedure::printCapturedData()
{
    Serial.println("\n[GM] === DATOS CAPTURADOS DURANTE EL CICLO ===\n");

    if (captured_packets_.empty())
    {
        Serial.println("[GM] No hay datos capturados");
        return;
    }

    Serial.println("Timestamp(ms) | Bus   | CAN_ID  | DLC | Datos");
    Serial.println("-------------|-------|---------|-----|----------------------------");

    uint16_t can_count = 0;
    uint16_t swcan_count = 0;

    for (const auto &log : captured_packets_)
    {
        Serial.print(log.timestamp);
        Serial.print(" | ");

        if (log.bus_type == 0)
        {
            Serial.print("CAN  ");
            can_count++;
        }
        else
        {
            Serial.print("SWCAN");
            swcan_count++;
        }

        Serial.print(" | 0x");
        Serial.print(log.can_id, HEX);
        Serial.print(" | ");
        Serial.print(log.dlc);
        Serial.print(" | ");

        for (int i = 0; i < log.dlc; i++)
        {
            if (log.data[i] < 0x10)
                Serial.print("0");
            Serial.print(log.data[i], HEX);
            Serial.print(" ");
        }
        Serial.println();
    }

    Serial.print("\nTotal paquetes: ");
    Serial.println(captured_packets_.size());
    Serial.print("  - CAN normal: ");
    Serial.println(can_count);
    Serial.print("  - SWCAN: ");
    Serial.println(swcan_count);
}

// ======= Pre-buffer & IMMO detection helpers ======
void GMProcedure::addToPreBuffer(const CANDataLog &log)
{
    if (pre_capture_buffer_.size() >= MAX_PREBUF_ENTRIES)
    {
        // eliminar el más antiguo
        pre_capture_buffer_.erase(pre_capture_buffer_.begin());
    }
    pre_capture_buffer_.push_back(log);
}

void GMProcedure::dumpPreBufferToCaptured()
{
    if (pre_capture_buffer_.empty())
        return;
    Serial.print("[GM] >>> Volcando pre-buffer de ");
    Serial.print(pre_capture_buffer_.size());
    Serial.println(" entradas a captura");
    for (const auto &l : pre_capture_buffer_)
    {
        if (captured_packets_.size() < MAX_LOG_ENTRIES)
            captured_packets_.push_back(l);
    }
    pre_capture_buffer_.clear();
}

void GMProcedure::setImmoCanConfig(uint32_t id, uint8_t byteIndex, uint8_t mask, uint8_t offValue)
{
    immo_detect_enabled_ = true;
    immo_can_id_ = id;
    immo_byte_index_ = byteIndex;
    immo_mask_ = mask;
    immo_off_value_ = offValue;
    Serial.print("[GM] IMMO detection config set -> ID: 0x");
    Serial.print(id, HEX);
    Serial.print(" byte:");
    Serial.print(byteIndex);
    Serial.print(" mask:0x");
    Serial.print(mask, HEX);
    Serial.print(" offValue:0x");
    Serial.println(offValue, HEX);
}

#include <LittleFS.h>

void GMProcedure::saveCapturedDataToFile(const char *filename)
{
    Serial.print("[GM] Guardando datos a: ");
    Serial.println(filename);

    if (!LittleFS.begin())
    {
        Serial.println("[GM] ⚠ LittleFS no montado - no se puede guardar");
        return;
    }

    // Ensure /captures/ directory exists
    if (!LittleFS.exists("/captures"))
        LittleFS.mkdir("/captures");

    File f = LittleFS.open(filename, FILE_WRITE);
    if (!f)
    {
        Serial.println("[GM] ⚠ Error al abrir archivo para escritura");
        return;
    }

    // Cabecera
    f.print("Timestamp(ms),Bus,CAN_ID,DLC,Data\n");
    for (const auto &log : captured_packets_)
    {
        f.print(log.timestamp);
        f.print(",");
        f.print((log.bus_type == 0) ? "CAN" : "SWCAN");
        f.print(",0x");
        f.print(log.can_id, HEX);
        f.print(",");
        f.print(log.dlc);
        f.print(",\"");
        for (int i = 0; i < log.dlc; i++)
        {
            if (log.data[i] < 0x10)
                f.print('0');
            f.print(log.data[i], HEX);
            if (i < (log.dlc - 1))
                f.print(' ');
        }
        f.print("\"\n");
    }

    f.close();
    Serial.print("[GM] ✅ Captura guardada en: ");
    Serial.println(filename);
}

// Save a single frame to LittleFS /captures/ directory
void GMProcedure::saveFrameToFile(uint32_t id, uint8_t* data, uint8_t dlc, const char* prefix)
{
    // Delegate to TDM_Security (saves under /captures/)
    tdmSec_->saveSingleFrame(id, data, dlc, prefix);
}

// Schedule a TDM response (0x641) via SWCAN, 20ms after receiving 0x241 on SWCAN
void GMProcedure::scheduleTdmResponse(uint32_t req_id, uint8_t* data, uint8_t dlc)
{
    if (g_tdmQueue == NULL) return;
    
    // Check cycle end: if elapsed >= 600s, send final frame and stop
    if (current_state_ >= STATE_CYCLE_1 && current_state_ <= STATE_CYCLE_3) {
        uint32_t elapsed_ms = getElapsedTime();
        if (tdmSec_->shouldStopTX(elapsed_ms)) {
            // Build and send final status frame, then stop
            uint8_t final_data[8];
            uint8_t final_dlc;
            tdmSec_->buildFinalStatusFrame(final_data, final_dlc);
            TdmItem item;
            item.respId = tdm_response_id_;
            memcpy(item.data, final_data, 8);
            item.dlc = final_dlc;
            item.send_at = millis() + 20;
            xQueueSend(g_tdmQueue, &item, 0);
            tdmSec_->pushEvent(tdm_response_id_, final_data, final_dlc, 1, EVT_CYCLE_COMPLETE);
            Serial.println("[TDM] 🏁 Cycle end (600s) — Final frame sent, stopping TX");
            // Save cycle state to NVS
            uint8_t cyc = (current_state_ == STATE_CYCLE_1) ? 1 : (current_state_ == STATE_CYCLE_2) ? 2 : 3;
            tdmSec_->saveCycleState(cyc, elapsed_ms / 1000);
            return;
        }
    }
    
    TdmItem item;
    item.respId = tdm_response_id_;
    // Use TDM_Security mirror builder for proper challenge-response
    uint8_t resp_dlc = 8;
    tdmSec_->buildMirrorResponse(data, dlc, item.data, resp_dlc);
    item.dlc = resp_dlc;
    item.send_at = millis() + 20;
    // Send to queue (non-blocking) → Core 0 task sends via SWCAN
    xQueueSend(g_tdmQueue, &item, 0);
    // Log critical event
    tdmSec_->pushEvent(item.respId, item.data, item.dlc, 1, EVT_TDM_RESPONSE);
}

void GMProcedure::printStatus()
{
    Serial.println("\n[GM PROCEDURE STATUS]");
    Serial.print("  Estado actual: ");
    Serial.println(getStateName());

    if (current_state_ >= STATE_CYCLE_1 && current_state_ <= STATE_CYCLE_3)
    {
        Serial.print("  Ciclo: ");
        Serial.println(cycle_count_);
        Serial.print("  Tiempo transcurrido: ");
        Serial.print(getElapsedTime() / 1000);
        Serial.println(" seg");
        Serial.print("  Tiempo restante: ");
        Serial.print((CYCLE_DURATION - getElapsedTime()) / 1000);
        Serial.println(" seg");
    }

    Serial.print("  Contacto ON: ");
    Serial.println(ignition_on_ ? "SI" : "NO");
    Serial.print("  TDM listo: ");
    Serial.println(tdm_ready_ ? "SI" : "NO");
    Serial.print("  Captura activa: ");
    Serial.println(capture_started_ ? "SI" : "NO");
    Serial.print("  Paquetes capturados: ");
    Serial.println(getCapturedPackets());

    // TDM Security info
    Serial.print("  SWCAN TDM sim: ");
    Serial.println(swcan_tdm_enabled_ ? "ON" : "OFF");
    Serial.print("  SWCAN filtro: ");
    Serial.println(swcan_filter_enabled_ ? "ON" : "OFF");
    Serial.print("  Presence: ");
    Serial.println(presence_enabled_ ? "ON" : "OFF");
    Serial.printf("  Event log entries: %d/20\n", tdmSec_->getEventCount());
    
    // Show keys
    tdmSec_->printKeys();
    
    // Show NVS cycle state
    CycleState cs = tdmSec_->loadCycleState();
    Serial.printf("  NVS cycle: %d, elapsed: %lu s, locked: %s\n",
                   cs.current_cycle, cs.elapsed_seconds, cs.locked ? "YES" : "NO");
}

void GMProcedure::startKeyLearning() {
    // ═══ LEGACY DESHABILITADO ═══
    // El aprendizaje por RFID ya no se usa. Usar generateKeyPair() + startTDMProcedure()
    Serial.println("[KEY_LEARNING] ⚠ LEGACY — Usar 'generateKeyPair()' + 'startTDMProcedure()'");
    Serial.println("[KEY_LEARNING] El modo RFID learning está deshabilitado.");
    // NO activar learning_mode_ ni reiniciar CAN/RFID
}

// ============================================================================
// KEY LEARNING FSM — Protocolo 0x4D* (PK3+ pairing en 3 ciclos)
// ============================================================================

void GMProcedure::startKL()
{
    if (kl_state_ == KL_PAIRED) {
        Serial.println("[KL] Ya emparejado — usa clearKL() primero");
        return;
    }
    kl_cycle_      = 0;
    kl_ign_on_     = true;           // IGN ON asumida — procedimiento guiado lo garantiza
    memset(kl_challenge_, 0, sizeof(kl_challenge_));
    // Asegurar que el filtro SWCAN está activo para recibir 0x4D2 y 0x4D4
    setSWCANFilterEnabled(true);
    bool has4D2 = false, has4D4 = false;
    for (auto id : swcan_allowed_ids_) {
        if (id == 0x4D2) has4D2 = true;
        if (id == 0x4D4) has4D4 = true;
    }
    if (!has4D2) swcan_allowed_ids_.push_back(0x4D2);
    if (!has4D4) swcan_allowed_ids_.push_back(0x4D4);

    // IGN ON asumida por procedimiento guiado → enviar 0x4D1 directamente
    Serial.println("[KL] ▶ IGN ON asumida → enviando 0x4D1 START directamente");
    kl_state_      = KL_SEND_START;
    kl_timeout_ms_ = millis() + 5000UL; // 5s para recibir 0x4D2
    kl_send4D1();
    kl_state_      = KL_WAIT_CHALLENGE;
    kl_timeout_ms_ = millis() + 5000UL;
    Serial.println("[KL] → KL_WAIT_CHALLENGE — esperando 0x4D2 del BCM");
}

void GMProcedure::stopKL()
{
    kl_state_   = KL_IDLE;
    kl_ign_on_  = false;
    kl_timeout_ms_ = 0;
    Serial.println("[KL] ⏹ Key Learning detenido");
}

void GMProcedure::clearKL()
{
    kl_state_  = KL_IDLE;
    kl_cycle_  = 0;
    kl_ign_on_ = false;
    kl_timeout_ms_ = 0;
    if (keyProto_) {
        keyProto_->clear(); // Borra NVS
    }
    Serial.println("[KL] 🗑 Emparejamiento borrado — NVS limpiado");
}

const char* GMProcedure::getKLStateName()
{
    switch (kl_state_) {
        case KL_IDLE:           return "KL_IDLE";
        case KL_WAIT_IGN_ON:    return "KL_WAIT_IGN_ON";
        case KL_SEND_START:     return "KL_SEND_START";
        case KL_WAIT_CHALLENGE: return "KL_WAIT_CHALLENGE";
        case KL_SEND_RESPONSE:  return "KL_SEND_RESPONSE";
        case KL_WAIT_CONFIRM:   return "KL_WAIT_CONFIRM";
        case KL_CYCLE_DONE:     return "KL_CYCLE_DONE";
        case KL_WAIT_IGN_OFF:   return "KL_WAIT_IGN_OFF";
        case KL_PAIRED:         return "KL_PAIRED";
        case KL_FAILED:         return "KL_FAILED";
        default:                return "KL_IDLE";
    }
}

void GMProcedure::kl_send4D1()
{
    // START frame: [01 00 00 00 00 00 00 00] → inicia aprendizaje en BCM
    uint8_t d[8] = {0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    if (swcan_) swcan_->sendMessage(0x4D1, d, 8);
    Serial.printf("[KL] 📤 0x4D1 START enviado (ciclo %u/3)\n", kl_cycle_ + 1);
}

// ============================================================================
// CRITICAL EVENT LOGGING (delegated to TDM_Security)
// ============================================================================

void GMProcedure::logCriticalEvent(uint32_t id, uint8_t* data, uint8_t dlc) {
    // Delegate to TDM_Security circular buffer (20 frames vs old 10)
    tdmSec_->pushEvent(id, data, dlc, 1, EVT_NONE);
}

void GMProcedure::printCanDelta(uint32_t id, uint8_t* data, uint8_t dlc) {
    // Delegate entirely to TDM_Security (handles 0x1F9 and 0xF8 delta,
    // plus anti-saturation via Serial.availableForWrite check)
    tdmSec_->printDelta(id, data, dlc);
}
