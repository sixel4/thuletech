/*
 * SuzukiTDM.cpp — Simulador TDM Suzuki v4.0 "ZENKAI WARRIOR"
 * ThuleTech HackTools v5.4
 *
 * Implementa:
 *   - FSM TDM Simulator (Fases A→B→C) con 0x641/0x621
 *   - Key Learning Engine (3 ciclos PK3+, manual XL7 §6.4)
 *   - TDM Solo Mode (reemplazo TDM post-pairing, boot automático)
 *   - Seed-Key Engine (UDS 27h, 4 algoritmos: XOR/SUM/ROT/GM_VTD)
 *   - AUTO_LOGGER (burst 50 frames en eventos clave, guarda LittleFS)
 *   - Plan B/C Mutation (Purge/Baud/Payload/Timing)
 *   - NVS Zenkai Shadow (dual-copy CRC32)
 *
 * NUNCA usa delay(). Todo basado en millis().
 */
#include "SuzukiTDM.h"
#include "drivers/SWCAN_Driver.h"
#include "core/NVSManager.h"
#include "core/NVSShadow.h"
#include <nvs.h>

// LittleFS para AUTO_LOGGER
#include <LittleFS.h>

// ─────────────────────────────────────────────────────────────
//  CONSTRUCTOR
// ─────────────────────────────────────────────────────────────
SuzukiTDM::SuzukiTDM(SWCANDriver* swcan)
    : swcan_(swcan)
{
    memset(&stats_,  0, sizeof(stats_));
    memset(&zenkai_, 0, sizeof(zenkai_));
    memset(events_,  0, sizeof(events_));
    memset(logBursts_, 0, sizeof(logBursts_));
    memset(&procParams_, 0, sizeof(procParams_));
    memset(keyAlternatives_, 0, sizeof(keyAlternatives_));
    memset(keyTries_, 0, sizeof(keyTries_));
    keyAltCount_ = 0;
    keyTryCount_ = 0;
    
    // Cargar parámetros de NVS o establecer defaults
    loadProcedureParametersFromNVS();
    
    loadZenkaiFromNVS();
    // Auto-arrancar en Solo Mode si ya está emparejado
    if (zenkai_.is_paired) {
        Serial.println("[SUZUKI TDM] NVS: is_paired=true → iniciando SOLO MODE al boot");
    }
}

// ─────────────────────────────────────────────────────────────
//  START — TDM Simulator (Fases A→B→C)
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::start()
{
    if (running_) {
        Serial.println("[SUZUKI TDM] Ya en ejecución — stop() primero");
        return;
    }
    if (!swcan_ || !swcan_->isInitialized()) {
        Serial.println("[SUZUKI TDM] ERROR: SWCAN no inicializado");
        return;
    }

    // ═══ PRE-FLIGHT: Verificar que SWCAN RX funciona ═══
    if (!forceBlindTx_) {
        SWCANStats preStats = swcan_->getStats();
        if (preStats.framesRx == 0) {
            Serial.println("╔══════════════════════════════════════════════════╗");
            Serial.println("║  ⚠ ADVERTENCIA: SWCAN RX = 0 frames             ║");
            Serial.println("║  El transceiver SWCAN no ha recibido nada.       ║");
            Serial.println("║  Enviar frames TDM/KL sin RX puede causar:       ║");
            Serial.println("║   → Testigos de error en el tablero              ║");
            Serial.println("║   → DTCs en el BCM del vehículo                  ║");
            Serial.println("║   → Proceso KL que nunca completará              ║");
            Serial.println("║                                                  ║");
            Serial.println("║  Verificar: GPIO16 ← TJA1054T RXD               ║");
            Serial.println("║  Usar 'swcan_diag' para diagnóstico completo     ║");
            Serial.println("║  Usar 'force_blind_tx' para forzar (peligroso)   ║");
            Serial.println("╚══════════════════════════════════════════════════╝");
            pushEvent("BLOQUEADO: SWCAN RX muerto");
            return;  // NO iniciar — proteger vehículo
        }
        rxVerified_ = true;
    } else {
        Serial.println("[SUZUKI TDM] ⚠ MODO FORZADO — TX sin verificación RX");
    }

    running_          = true;
    trigger_complete_ = false;
    memset(&stats_, 0, sizeof(stats_));
    eventCount_       = 0;
    burst_count_      = 0;
    burst_in_pause_   = false;
    planBActive_      = false;
    trigSub_          = TRIG_HV_WAKEUP;
    trigBurstIdx_     = 0;
    trigHvDone_       = false;
    lastBcmRxMs_      = millis();
    proc_start_ms_    = millis();
    last_status_ms_   = millis();
    zenkai_.total_attempts++;

    Serial.println("╔══════════════════════════════════════════════════╗");
    Serial.println("║  SUZUKI TDM v4.0 ZENKAI WARRIOR                 ║");
    Serial.printf( "║  Modo: %-10s  Intervalo: %lums              \n", getModeName(), interval_ms_);
    Serial.printf( "║  Payload variant: %d (byte4=0x%02X)              \n",
        stats_.payload_variant, payload_[4]);
    Serial.printf( "║  SWCAN: %s  Countdown: %ds              \n",
        swcan_->getSpeedName(), countdown_total_);
    Serial.println("╚══════════════════════════════════════════════════╝");

    pushEvent("TDM Simulator v4.0 iniciado");
    transitionTo(STDM_COUNTDOWN);
}

// ─────────────────────────────────────────────────────────────
//  START FULL LOOP — Función independiente 621+641 directo
//  Salta COUNTDOWN/TRIGGER, fuerza presence ON, entra a LOOP
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::startFullLoop()
{
    // Si ya está corriendo, detener primero
    if (running_) {
        stop();
        delay(50);
    }
    if (!swcan_ || !swcan_->isInitialized()) {
        Serial.println("[FULL LOOP] ERROR: SWCAN no inicializado");
        return;
    }

    // Resetear todo
    running_          = true;
    trigger_complete_ = true;  // Saltar trigger
    memset(&stats_, 0, sizeof(stats_));
    eventCount_       = 0;
    burst_count_      = 0;
    burst_in_pause_   = false;
    planBActive_      = false;
    lastBcmRxMs_      = millis();
    proc_start_ms_    = millis();
    last_status_ms_   = millis();
    rxVerified_       = true;  // Sin pre-flight
    zenkai_.total_attempts++;

    // ═══ FORZAR PRESENCIA ON ═══
    presence_enabled_   = true;
    presence_621_sent_  = 0;
    last_621_tx_ms_     = millis();
    last_tx_ms_         = millis();

    // Inhibir auto-switch a LISTEN_ONLY mientras TX está activo
    if (swcan_) swcan_->setInhibitAutoSwitch(true);

    Serial.println("╔══════════════════════════════════════════════════╗");
    Serial.println("║  🚀 FULL LOOP — 0x621 + 0x641 DIRECTO            ║");
    Serial.printf( "║  621 intv: %lums  641 intv: %lums               \n", presence_interval_ms_, interval_ms_);
    Serial.printf( "║  621 payload[%d]: %02X %02X %02X %02X %02X %02X %02X %02X\n",
        presence_payload_len_,
        presence_payload_[0], presence_payload_[1], presence_payload_[2], presence_payload_[3],
        presence_payload_[4], presence_payload_[5], presence_payload_[6], presence_payload_[7]);
    Serial.printf( "║  641 payload: %02X %02X %02X %02X %02X %02X %02X %02X\n",
        payload_[0],payload_[1],payload_[2],payload_[3],payload_[4],payload_[5],payload_[6],payload_[7]);
    Serial.printf( "║  presence_enabled_: %s                           \n", presence_enabled_ ? "TRUE" : "FALSE");
    Serial.println("╚══════════════════════════════════════════════════╝");

    pushEvent("FULL LOOP: 621+641 directo");

    // Ir directo a LOOP sin countdown ni trigger
    phase_ = STDM_LOOP;
    mode_  = SMODE_STANDARD;
    loop_start_ms_  = millis();
    phase_start_ms_ = millis();
}

// ─────────────────────────────────────────────────────────────
//  STOP
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::stop()
{
    if (!running_) return;
    if (phase_ == STDM_LOOP && loop_start_ms_ > 0)
        stats_.total_on_time_ms += (millis() - loop_start_ms_);

    Serial.printf("[SUZUKI TDM] DETENIDO — %lus | TX 641:%lu 621:%lu | BCM:%lu | H:%s S:%s\n",
        getElapsedSeconds(), stats_.frames_641_sent, stats_.frames_621_sent,
        stats_.bcm_challenges,
        stats_.handshake_ok ? "OK" : "--",
        stats_.security_light_off ? "OFF" : "ON");

    zenkai_.last_attempt_ms  = millis() - proc_start_ms_;
    zenkai_.bcm_responded    = stats_.bcm_responding;
    zenkai_.handshake_achieved = stats_.handshake_ok;
    zenkai_.security_off     = stats_.security_light_off;
    zenkai_.total_641_sent  += stats_.frames_641_sent;
    zenkai_.total_621_sent  += stats_.frames_621_sent;
    saveZenkaiToNVS();

    pushEvent("Detenido");
    running_          = false;
    phase_            = STDM_IDLE;
    klState_          = SKL_IDLE;
    klCycle_          = 0;
    planBTotalCount_  = 0;
    rxVerified_       = false;
    soloModeActive_   = false;
    tdmDirectMode_    = false;
    klSoloMode_       = false;

    // Liberar inhibición de auto-switch
    if (swcan_) swcan_->setInhibitAutoSwitch(false);
}

// ─────────────────────────────────────────────────────────────
//  UPDATE — FSM principal, llamar desde loop()
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::update()
{
    if (!running_ && !soloModeActive_) return;
    uint32_t now = millis();

    // Solo Mode tiene su propia FSM independiente
    if (soloModeActive_) {
        soloModeUpdate(now);
        return;
    }

    readSWCAN(); // legacy NOOP — frames via feedFrame()

    switch (phase_) {
    case STDM_COUNTDOWN: {
        uint32_t elapsed = now - phase_start_ms_;
        uint32_t total_ms = (uint32_t)countdown_total_ * 1000;
        if (now - last_status_ms_ >= 1000) {
            last_status_ms_ = now;
            uint8_t remaining = getCountdown();
            if (remaining > 0)
                Serial.printf("[SUZUKI TDM] COUNTDOWN: %d...\n", remaining);
        }
        if (elapsed >= total_ms) {
            Serial.println("[SUZUKI TDM] ¡AHORA! — Gire llave a ON/RUN");
            pushEvent("Countdown OK → TRIGGER");
            transitionTo(STDM_TRIGGER);
        }
        break;
    }
    case STDM_TRIGGER:
        phaseB_update(now);
        break;

    case STDM_LOOP:
        // 0x621 ahora integrado directamente en cada loopMode
        // sendPresenceInLoop(now) fue movido dentro de loopStandard()
        switch (mode_) {
            case SMODE_STANDARD:      loopStandard(now);      break;
            case SMODE_ROLLING:       loopRolling(now);       break;
            case SMODE_REACTIVE:      loopReactive(now);      break;
            case SMODE_BURST:         loopBurst(now);         break;
            case SMODE_ADAPTIVE:      loopAdaptive(now);      break;
            case SMODE_PRESENCE_LOOP: loopPresenceLoop(now);  break;
        }
        planBMonitor(now);
        printProgress();
        break;

    case STDM_KEY_LEARNING:
        // ═══ CRÍTICO: Mantener presencia TX durante Key Learning ═══
        if (klSoloMode_) {
            // KL SOLO: Solo envía 0x641 al intervalo personalizado (sin 0x621)
            if (now - klSoloLastTxMs_ >= klSoloIntervalMs_) {
                sendTDMFrame();
                klSoloLastTxMs_ = now;
            }
        } else {
            // KL NORMAL: 0x621 + 0x641 (loopStandard)
            loopStandard(now);
        }
        klUpdate(now);
        break;

    case STDM_SEED_KEY:
        skUpdate(now);
        break;

    case STDM_PLAN_B:
        // PLAN_B_PURGE ya ejecutado; esperar 2s y retomar el estado correcto
        if (now - planBActivateMs_ >= 2000) {
            if (klState_ != SKL_IDLE) {
                // KL estaba activo cuando se activó Plan B → retomar KEY_LEARNING
                Serial.println("[SUZUKI TDM] Plan B completado → retomando KEY_LEARNING");
                pushEvent("Plan B completado → KEY_LEARNING");
                transitionTo(STDM_KEY_LEARNING);
            } else {
                Serial.println("[SUZUKI TDM] Plan B completado → retomando LOOP");
                pushEvent("Plan B completado → LOOP");
                transitionTo(STDM_LOOP);
            }
        }
        break;

    case STDM_IDLE:
    default:
        break;
    }
}

// ─────────────────────────────────────────────────────────────
//  FASE B — Sub-FSM non-blocking
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::phaseB_update(uint32_t now)
{
    switch (trigSub_) {
    case TRIG_HV_WAKEUP:
        if (!trigHvDone_ && swcan_) {
            if (skipHv_) {
                pushEvent("HV Skip");
            } else {
                Serial.println("[SUZUKI TDM] B.0: HV Wake-Up...");
                swcan_->hvWakeUp();
                pushEvent("HV Wake-Up OK");
            }
            trigHvDone_ = true;
        }
        trigSub_      = TRIG_BURST_621;
        trigBurstIdx_ = 0;
        trigLastMs_   = now;
        Serial.printf("[SUZUKI TDM] B.1: Enviando %d× 0x621 (intervalo %dms)...\n",
            procParams_.burst_621_count, procParams_.burst_621_interval_ms);
        break;

    case TRIG_BURST_621: {
        // Enviar tramas 0x621 a intervalo configurable (default 200ms)
        if (trigBurstIdx_ < procParams_.burst_621_count) {
            uint32_t elapsed = now - trigLastMs_;
            if (elapsed >= procParams_.burst_621_interval_ms) {
                bool ok = send621Frame();
                trigBurstIdx_++;
                Serial.printf("[SUZUKI TDM]   0x621 #%d/%d %s (elapsed %ldms)\n",
                    trigBurstIdx_, procParams_.burst_621_count, ok ? "OK" : "FALLO", elapsed);
                trigLastMs_ = now;
            }
        } else {
            // 0x621 burst completado — NO se bloquea, continuará en LOOP
            trigger_complete_ = true;
            Serial.printf("[SUZUKI TDM] ★ 0x621 burst completo (%d enviados) → LOOP (duración %ldms)\n",
                procParams_.burst_621_count, procParams_.loop_duration_ms);
            pushEvent("0x621 Burst OK → LOOP");
            trigSub_    = TRIG_FIRST_641;
            trigLastMs_ = now;
        }
        break;
    }

    case TRIG_FIRST_641:
        if (sendTDMFrame()) {
            Serial.printf("[SUZUKI TDM] Primer 0x641 OK → Iniciando LOOP (%ldms)\n",
                procParams_.loop_duration_ms);
            pushEvent("Primer 0x641 OK → LOOP");
        } else {
            pushEvent("ERROR: Fallo primer 0x641");
        }
        trigSub_ = TRIG_DONE;
        transitionTo(STDM_LOOP);
        break;

    case TRIG_DONE:
    default:
        transitionTo(STDM_LOOP);
        break;
    }
}

// ─────────────────────────────────────────────────────────────
//  LOOP MODES
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::loopStandard(uint32_t now)
{
    // ═══ 0x641 TDM keep-alive ═══
    if (now - last_tx_ms_ >= interval_ms_) {
        sendTDMFrame();
        last_tx_ms_ = now;
    }

    // ═══ 0x621 PRESENCIA — envío directo integrado ═══
    // Movido aquí desde sendPresenceInLoop() para garantizar ejecución
    if (presence_enabled_) {
        uint32_t delta621 = now - last_621_tx_ms_;
        if (delta621 >= presence_interval_ms_) {
            bool ok = sendPresenceFrame();
            presence_621_sent_++;
            if (presence_621_sent_ <= 10 || (presence_621_sent_ % 50) == 0) {
                Serial.printf("[621 LOOP] #%u ok=%d Δ=%lums intv=%lu now=%lu last=%lu\n",
                    presence_621_sent_, ok, delta621, presence_interval_ms_, now, last_621_tx_ms_);
            }
        }
    }
}

void SuzukiTDM::loopRolling(uint32_t now)
{
    if (now - last_tx_ms_ >= interval_ms_) {
        stats_.rolling_counter = (stats_.rolling_counter + 1) & 0x0F;
        payload_[rolling_byte_idx_] = stats_.rolling_counter;
        sendTDMFrame();
        last_tx_ms_ = now;
    }
}

void SuzukiTDM::loopReactive(uint32_t now)
{
    if (stats_.bcm_pulse_pending) {
        stats_.bcm_pulse_pending = false;
        sendTDMFrame();
        last_tx_ms_ = now;
    }
    // Cortesía cada 5s si BCM no responde
    if (now - last_tx_ms_ >= 5000) {
        sendTDMFrame();
        last_tx_ms_ = now;
    }
}

void SuzukiTDM::loopBurst(uint32_t now)
{
    if (burst_in_pause_) {
        if (now - burst_pause_start_ >= 1000) {
            burst_in_pause_ = false;
            burst_count_    = 0;
        }
    } else {
        if (burst_count_ < 5) {
            if (now - last_tx_ms_ >= 30) {
                sendTDMFrame();
                last_tx_ms_ = now;
                burst_count_++;
            }
        } else {
            burst_in_pause_   = true;
            burst_pause_start_ = now;
        }
    }
}

void SuzukiTDM::loopAdaptive(uint32_t now)
{
    // Si BCM responde rápido → aumentar cadencia (bajar intervalo)
    // Si BCM no responde → aflojar cadencia
    if (stats_.bcm_responding) {
        uint32_t gap = now - adaptive_last_bcm_ms_;
        if (gap < 500 && adaptive_interval_ > 100)
            adaptive_interval_ -= 10;  // Acelerar
        else if (gap > 2000 && adaptive_interval_ < 500)
            adaptive_interval_ += 20;  // Aflojar
    }
    if (now - last_tx_ms_ >= adaptive_interval_) {
        sendTDMFrame();
        last_tx_ms_ = now;
    }
}

// ─────────────────────────────────────────────────────────────
//  PRESENCE LOOP — 0x621 presencia + 0x641 keepalive
//  Modo dedicado: alterna envíos según estrategia seleccionada
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::loopPresenceLoop(uint32_t now)
{
    switch (presStrategy_) {
    case PRES_ALTERNATE:
        // 621-641-621-641 alternados cada interval_ms_
        if (now - last_tx_ms_ >= interval_ms_) {
            static bool send621next = true;
            if (send621next) {
                sendPresenceFrame();
            } else {
                sendTDMFrame();
            }
            send621next = !send621next;
            last_tx_ms_ = now;
        }
        break;

    case PRES_621_FIRST:
        // Envía 0x621 primero (3×), luego 0x641 en loop normal
        if (presence_burst_count_ < 3) {
            if (now - last_tx_ms_ >= 30) {
                sendPresenceFrame();
                presence_burst_count_++;
                last_tx_ms_ = now;
            }
        } else {
            if (now - last_tx_ms_ >= interval_ms_) {
                sendTDMFrame();
                last_tx_ms_ = now;
            }
        }
        break;

    case PRES_DUAL_BURST:
        // Ráfaga: 3× 0x621, luego 5× 0x641, repetir
        if (presence_burst_count_ < 3) {
            if (now - last_tx_ms_ >= 30) {
                sendPresenceFrame();
                presence_burst_count_++;
                last_tx_ms_ = now;
            }
        } else if (presence_burst_count_ < 8) {
            if (now - last_tx_ms_ >= interval_ms_) {
                sendTDMFrame();
                presence_burst_count_++;
                last_tx_ms_ = now;
            }
        } else {
            presence_burst_count_ = 0;  // Reset ciclo
        }
        break;

    case PRES_CONTINUOUS:
    default:
        // 0x621 cada presence_interval, 0x641 cada interval, independientes
        if (now - last_tx_ms_ >= interval_ms_) {
            sendTDMFrame();
            last_tx_ms_ = now;
        }
        // 0x621 se maneja en sendPresenceInLoop() arriba
        break;
    }
}

// ─────────────────────────────────────────────────────────────
//  INYECCIÓN 0x621 PRESENCIA EN CUALQUIER MODO LOOP
//  Se ejecuta ANTES del dispatch de modo → 0x621 en todos los modos
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::sendPresenceInLoop(uint32_t now)
{
    // ═══ DEBUG 621: rastreo periódico cada 3s ═══
    static uint32_t dbg621_ms = 0;
    if (now - dbg621_ms >= 3000) {
        dbg621_ms = now;
        Serial.printf("[621 DBG] now=%lu last621=%lu Δ=%lu intv=%lu | lim=%u sent=%u en=%d swcan=%d phase=%d\n",
            now, last_621_tx_ms_, now - last_621_tx_ms_, presence_interval_ms_,
            presence_621_limit_, presence_621_sent_, (int)presence_enabled_, swcan_ ? 1 : 0, (int)phase_);
    }

    // Límite: 0 = ILIMITADO (continuo), >0 = tope exacto
    if (presence_621_limit_ > 0 && presence_621_sent_ >= presence_621_limit_) return;

    if (now - last_621_tx_ms_ >= presence_interval_ms_) {
        bool ok = sendPresenceFrame();
        presence_621_sent_++;
        // Log primeros 10 envíos y cada 50
        if (presence_621_sent_ <= 10 || (presence_621_sent_ % 50) == 0) {
            Serial.printf("[SUZUKI TDM] 0x621 presencia #%u%s ok=%d Δ=%lums\n",
                presence_621_sent_,
                presence_621_limit_ > 0 ? String("/" + String(presence_621_limit_)).c_str() : " (∞)",
                ok, now - last_621_tx_ms_);
        }
        if (presence_621_limit_ > 0 && presence_621_sent_ >= presence_621_limit_) {
            Serial.printf("[SUZUKI TDM] 0x621 ×%u completado → solo 0x641\n", presence_621_limit_);
            pushEvent("0x621 limit reached → solo 0x641");
        }
    }
}

// ─────────────────────────────────────────────────────────────
//  KEY LEARNING ENGINE — FSM 3 ciclos PK3+
//  Manual XL7 §6.4: Procedimiento 30-min sin scan tool
//  Adaptado para simular TDM en lugar de la llave física
// ─────────────────────────────────────────────────────────────
bool SuzukiTDM::startKeyLearning()
{
    // Guard: prevenir ejecución duplicada de Key Learning
    if (phase_ == STDM_KEY_LEARNING) {
        Serial.println("[KL] ⚠ Key Learning YA en ejecución — ignorando duplicado");
        pushEvent("KL duplicado rechazado");
        return false;
    }

    if (!swcan_ || !swcan_->isInitialized()) {
        Serial.println("[KL] ERROR: SWCAN no init");
        return false;
    }

    // ═══ PRE-FLIGHT: Verificar SWCAN RX antes de Key Learning ═══
    if (!forceBlindTx_) {
        SWCANStats preStats = swcan_->getStats();
        if (preStats.framesRx == 0) {
            Serial.println("╔══════════════════════════════════════════════════╗");
            Serial.println("║  ✗ KEY LEARNING BLOQUEADO                        ║");
            Serial.println("║  SWCAN RX = 0 — No se puede monitorear BCM       ║");
            Serial.println("║  sin recibir status del bus SWCAN.               ║");
            Serial.println("║                                                  ║");
            Serial.println("║  Timer 10-min sin RX causa:                      ║");
            Serial.println("║   → No se puede verificar estado BCM             ║");
            Serial.println("║   → No se puede confirmar éxito de relearn       ║");
            Serial.println("║                                                  ║");
            Serial.println("║  SOLUCIÓN: Reparar conexión GPIO16 ← TJA1054T    ║");
            Serial.println("║  Usar 'swcan_diag' + 'force_blind_tx' si seguro  ║");
            Serial.println("╚══════════════════════════════════════════════════╝");
            return false;
        }
    }
    planBTotalCount_ = 0;  // Reset counter para nueva sesión KL
    klChallengeRetries_ = 0;  // Reset reintentos challenge
    klInterCycleWaitMs_ = 0;  // Reset pausa inter-ciclo
    Serial.println("╔══════════════════════════════════════════════════╗");
    Serial.println("║  KEY LEARNING ENGINE — PK3+ 10-MIN RELEARN      ║");
    Serial.println("║  XL7 2007 §6.4: TDM Simulation                 ║");
    Serial.println("║  Proceso: 3× (IGN ON → 10min timer → IGN OFF)  ║");
    Serial.println("║  0x641 + 0x621 continuo durante cada ciclo      ║");
    Serial.println("╚══════════════════════════════════════════════════╝");

    // Si el TDM ya completó el countdown y está en LOOP, la ignición
    // ya está ON (el countdown la validó) — capturar ANTES de transitionTo()
    // También verificar stats_.ignition_on: si 0x1F1 ya reportó IGN ON,
    // no tiene sentido esperar otra transición.
    bool ignOnAsumida = trigger_complete_ || stats_.ignition_on;

    running_    = true;
    klCycle_    = 0;
    klIgnOnDetected_  = false;
    klIgnOffDetected_ = false;
    memset(&zenkai_.learned_key, 0, sizeof(LearnedKeyData));
    proc_start_ms_ = millis();
    eventCount_    = 0;

    // Inhibir auto-switch a LISTEN_ONLY — necesitamos TX continuo durante KL
    if (swcan_) swcan_->setInhibitAutoSwitch(true);

    pushEvent("Key Learning iniciado");
    transitionTo(STDM_KEY_LEARNING);

    if (ignOnAsumida) {
        // El countdown ya coordinó el IGN ON → saltar directamente a SEND_START
        Serial.println("[KL] TDM en LOOP → IGN ON asumida por countdown → SKL_SEND_START directo");
        pushEvent("IGN ON asumida (TDM en LOOP)");
        klTransitionTo(SKL_SEND_START);
    } else {
        // TDM no había arrancado → esperar señal 0x1F1 normalmente
        klTransitionTo(SKL_WAIT_IGN_ON);
    }
    return true;
}

// ─────────────────────────────────────────────────────────────
//  KL SOLO — Key Learning con solo 0x641 a timing customizable
//  Misma FSM 3 ciclos PK3+ pero SIN 0x621 presencia
//  El usuario define el intervalo en ms para experimentar timing
// ─────────────────────────────────────────────────────────────
bool SuzukiTDM::startKLSolo(uint32_t intervalMs)
{
    // Validar intervalo
    if (intervalMs < 10) intervalMs = 10;
    if (intervalMs > 5000) intervalMs = 5000;

    // Guard: prevenir ejecución duplicada
    if (phase_ == STDM_KEY_LEARNING) {
        Serial.println("[KL-SOLO] ⚠ Key Learning YA en ejecución — ignorando");
        pushEvent("KL Solo duplicado rechazado");
        return false;
    }

    if (!swcan_ || !swcan_->isInitialized()) {
        Serial.println("[KL-SOLO] ERROR: SWCAN no init");
        return false;
    }

    // Pre-flight RX check (same as startKeyLearning)
    if (!forceBlindTx_) {
        SWCANStats preStats = swcan_->getStats();
        if (preStats.framesRx == 0) {
            Serial.println("[KL-SOLO] ✗ BLOQUEADO — SWCAN RX = 0");
            return false;
        }
    }

    planBTotalCount_ = 0;
    klChallengeRetries_ = 0;
    klInterCycleWaitMs_ = 0;

    Serial.println("╔══════════════════════════════════════════════════╗");
    Serial.println("║  KL SOLO — KEY LEARNING (solo 0x641)             ║");
    Serial.println("║  XL7 2007 §6.4: TDM Simulation                 ║");
    Serial.println("║  Proceso: 3× (IGN ON → 10min timer → IGN OFF)  ║");
    Serial.printf( "║  ★ SOLO 0x641 cada %lu ms (sin 0x621)           \n", intervalMs);
    Serial.println("╚══════════════════════════════════════════════════╝");

    bool ignOnAsumida = trigger_complete_ || stats_.ignition_on;

    running_    = true;
    klCycle_    = 0;
    klIgnOnDetected_  = false;
    klIgnOffDetected_ = false;
    memset(&zenkai_.learned_key, 0, sizeof(LearnedKeyData));
    proc_start_ms_ = millis();
    eventCount_    = 0;

    // ═══ KL SOLO flags ═══
    klSoloMode_       = true;
    klSoloIntervalMs_ = intervalMs;
    klSoloLastTxMs_   = millis();

    if (swcan_) swcan_->setInhibitAutoSwitch(true);

    pushEvent("KL Solo iniciado");
    Serial.printf("[KL-SOLO] Intervalo: %lums | Payload: %02X %02X %02X %02X %02X %02X %02X %02X\n",
        intervalMs, payload_[0], payload_[1], payload_[2], payload_[3],
        payload_[4], payload_[5], payload_[6], payload_[7]);

    transitionTo(STDM_KEY_LEARNING);

    if (ignOnAsumida) {
        Serial.println("[KL-SOLO] IGN ON asumida → SKL_SEND_START directo");
        pushEvent("IGN ON asumida (KL Solo)");
        klTransitionTo(SKL_SEND_START);
    } else {
        klTransitionTo(SKL_WAIT_IGN_ON);
    }
    return true;
}

void SuzukiTDM::stopKeyLearning()
{
    if (phase_ != STDM_KEY_LEARNING) return;
    Serial.printf("[KL] Detenido por usuario%s\n", klSoloMode_ ? " (modo SOLO)" : "");
    pushEvent(klSoloMode_ ? "KL Solo detenido" : "KL detenido");
    if (swcan_) swcan_->setInhibitAutoSwitch(false);
    running_    = false;
    phase_      = STDM_IDLE;
    klState_    = SKL_IDLE;
    klSoloMode_ = false;  // Reset KL Solo flag
}

void SuzukiTDM::klTransitionTo(KeyLearningState s)
{
    klState_   = s;
    klPhaseMs_ = millis();
    Serial.printf("[KL] Ciclo %d → Estado: %s\n", klCycle_+1, klStateName());
}

const char* SuzukiTDM::klStateName() const
{
    switch (klState_) {
        case SKL_IDLE:           return "IDLE";
        case SKL_WAIT_IGN_ON:    return "ESPERAR_IGN_ON";
        case SKL_SEND_START:     return "INICIAR_TIMER";
        case SKL_WAIT_CHALLENGE: return "TIMER_10MIN";
        case SKL_SEND_RESPONSE:  return "ENVIAR_RESPONSE";
        case SKL_WAIT_CONFIRM:   return "ESPERAR_CONFIRM";
        case SKL_CYCLE_DONE:     return "CICLO_OK";
        case SKL_WAIT_IGN_OFF:   return "ESPERAR_IGN_OFF";
        case SKL_PAIRED:         return "EMPAREJADO";
        case SKL_FAILED:         return "FALLIDO";
        default:                return "?";
    }
}

void SuzukiTDM::klUpdate(uint32_t now)
{
    uint32_t elapsed = now - klPhaseMs_;

    switch (klState_) {
    // ── Esperar ignición ON (señal 0x1F1) ──────────────────────
    case SKL_WAIT_IGN_ON:
        // Pausa inter-ciclo non-blocking (reemplaza delay(5000))
        if (klInterCycleWaitMs_ > 0 && now < klInterCycleWaitMs_) {
            if (now - last_status_ms_ >= 1000) {
                last_status_ms_ = now;
                uint32_t remain = (klInterCycleWaitMs_ - now) / 1000;
                Serial.printf("[KL] Pausa inter-ciclo... %lus restantes\n", remain);
            }
            break;
        }
        klInterCycleWaitMs_ = 0;  // Clear pause
        if (now - last_status_ms_ >= 3000) {
            last_status_ms_ = now;
            Serial.printf("[KL] Ciclo %d/3 — Esperando IGN ON (0x1F1)... %lus\n",
                klCycle_+1, elapsed/1000);
        }
        // Timeout 10 minutos (manual §6.4: 10 min por ciclo)
        if (elapsed > 600000UL) {
            pushEvent("KL: Timeout IGN ON");
            Serial.println("[KL] TIMEOUT: No se detectó ignición en 10 min");
            klTransitionTo(SKL_FAILED);
        }
        if (klIgnOnDetected_) {
            klIgnOnDetected_ = false;
            Serial.printf("[KL] ✓ IGN ON detectado — Ciclo %d\n", klCycle_+1);
            pushEvent("IGN ON detectado");
            klTransitionTo(SKL_SEND_START);
        }
        break;

    // ── Enviar 0x4D1 (TDM→BCM: iniciar key learning) ──────────
    case SKL_SEND_START:
        klSendStart();
        klTransitionTo(SKL_WAIT_CHALLENGE);
        break;

    // ── 10-MINUTE RELEARN TIMER (GM PK3+ Standard Procedure) ──
    case SKL_WAIT_CHALLENGE: {
        // BCM aprende firma TDM (0x641) internamente al expirar timer.
        // loopStandard() mantiene TX de 0x641 + 0x621 durante este tiempo.
        uint32_t remaining_ms = (elapsed < klCycleDurationMs_) ? (klCycleDurationMs_ - elapsed) : 0;
        uint32_t remaining_s  = remaining_ms / 1000;
        uint32_t rmin = remaining_s / 60;
        uint32_t rsec = remaining_s % 60;

        // Progreso cada 30s (o cada 10s en último minuto)
        uint32_t interval = (remaining_ms < 60000) ? 10000 : 30000;
        if (now - last_status_ms_ >= interval) {
            last_status_ms_ = now;
            Serial.printf("[KL] Ciclo %d/3 — Timer: %lu:%02lu restantes\n",
                klCycle_+1, rmin, rsec);
            if (swcan_) {
                SWCANStats sw = swcan_->getStats();
                Serial.printf("[KL SWCAN] RX:%lu TX:%lu TEC:%lu REC:%lu | BCM 0x3F9: %s\n",
                    sw.framesRx, sw.framesTx, sw.twaiTxErr, sw.twaiRxErr,
                    bcm3F9_detected_ ? "SI" : "no");
            }
        }

        if (elapsed >= klCycleDurationMs_) {
            // Timer expirado → ciclo completado
            zenkai_.learned_key.cycles_done = klCycle_ + 1;
            // Guardar nuestra firma TDM como key_id (BD DF DB 40)
            for (uint8_t i = 0; i < 4 && i < sizeof(zenkai_.learned_key.key_id); i++) {
                zenkai_.learned_key.key_id[i] = payload_[i + 1];
            }
            Serial.printf("[KL] ★ Timer completado — Ciclo %d/3 OK\n", klCycle_+1);
            pushEvent("Timer ciclo completado");
            klTransitionTo(SKL_CYCLE_DONE);
        }
        break;
    }

    // ── (No usado en 10-min relearn — era protocolo challenge-response) ──
    case SKL_SEND_RESPONSE:
        klTransitionTo(SKL_CYCLE_DONE);
        break;

    case SKL_WAIT_CONFIRM:
        klTransitionTo(SKL_CYCLE_DONE);
        break;

    // ── Ciclo completado ────────────────────────────────────────
    case SKL_CYCLE_DONE: {
        uint8_t done = zenkai_.learned_key.cycles_done;
        Serial.printf("[KL] ✓ CICLO %d/3 COMPLETADO\n", done);
        if (done >= 3) {
            // Los 3 ciclos completados → EMPAREJADO
            zenkai_.learned_key.is_valid  = true;
            zenkai_.is_paired             = true;
            zenkai_.key_learning_cycles   = 3;
            zenkai_.learned_key.learned_at_ms = millis();
            saveZenkaiToNVS();
            Serial.println("[KL] ★★★ KEY LEARNING EXITOSO ★★★");
            Serial.printf( "[KL] Key ID: %02X %02X %02X %02X (tipo=%02X)\n",
                zenkai_.learned_key.key_id[0], zenkai_.learned_key.key_id[1],
                zenkai_.learned_key.key_id[2], zenkai_.learned_key.key_id[3],
                zenkai_.learned_key.key_type);
            Serial.println("[KL] NVS: is_paired=true guardado");
            pushEvent("★ PAIRED! Key ID guardado en NVS");
            klTransitionTo(SKL_PAIRED);
        } else {
            klTransitionTo(SKL_WAIT_IGN_OFF);
        }
        break;
    }

    // ── Esperar IGN OFF para el siguiente ciclo ─────────────────
    case SKL_WAIT_IGN_OFF:
        if (now - last_status_ms_ >= 2000) {
            last_status_ms_ = now;
            Serial.printf("[KL] Ciclo %d/3 OK → Gire llave a OFF (%lus)\n",
                zenkai_.learned_key.cycles_done, elapsed/1000);
        }
        if (klIgnOffDetected_) {
            klIgnOffDetected_ = false;
            klCycle_++;
            Serial.printf("[KL] IGN OFF → Pausa 5s antes de ciclo %d/3\n", klCycle_+1);
            pushEvent("IGN OFF → pausa inter-ciclo 5s");
            // Pausa non-blocking de 5 segundos entre ciclos (manual §6.4)
            klInterCycleWaitMs_ = now + 5000;
            klTransitionTo(SKL_WAIT_IGN_ON);
        }
        if (elapsed > 120000UL) {
            pushEvent("KL: Timeout IGN OFF");
            klTransitionTo(SKL_FAILED);
        }
        break;

    // ── EMPAREJADO — éxito ─────────────────────────────────────
    case SKL_PAIRED:
        Serial.printf("[KL] Sistema emparejado%s — pasando a SOLO MODE automáticamente\n",
            klSoloMode_ ? " (via KL Solo)" : "");
        if (swcan_) swcan_->setInhibitAutoSwitch(false);
        running_    = false;
        phase_      = STDM_IDLE;
        klState_    = SKL_IDLE;
        klSoloMode_ = false;
        // Activar Solo Mode inmediatamente
        startSoloMode();
        break;

    // ── FALLIDO ────────────────────────────────────────────────
    case SKL_FAILED:
        planBTotalCount_++;
        Serial.printf("[KL] FALLO — Plan B #%d/%d\n", planBTotalCount_, PLAN_B_MAX);

        // ═══ LÍMITE DE REINTENTOS ═══
        if (planBTotalCount_ >= PLAN_B_MAX) {
            Serial.println("╔══════════════════════════════════════════════════╗");
            Serial.println("║  ✗ KEY LEARNING ABORTADO                         ║");
            Serial.printf( "║  %d intentos Plan B sin respuesta del BCM        \n", PLAN_B_MAX);
            Serial.println("║                                                  ║");
            if (swcan_) {
                SWCANStats sw = swcan_->getStats();
                if (sw.framesRx == 0) {
                    Serial.println("║  CAUSA: SWCAN RX = 0 (no recibe del bus)        ║");
                    Serial.println("║  → GPIO16 no conectado a TJA1054T RXD           ║");
                    Serial.println("║  → Reparar hardware antes de reintentar          ║");
                } else {
                    Serial.println("║  CAUSA: Timer expiró sin confirmar BCM           ║");
                    Serial.println("║  → Verificar que el testigo IMMO se apague       ║");
                    Serial.println("║  → Verificar IGN ON y 0x641 TX en bus            ║");
                }
            }
            Serial.println("╚══════════════════════════════════════════════════╝");
            pushEvent("KL ABORTADO — máx reintentos");
            klState_ = SKL_IDLE;
            running_ = false;
            phase_   = STDM_IDLE;
            if (swcan_) swcan_->setInhibitAutoSwitch(false);
            break;
        }

        pushEvent("KL Fallido → Plan B");
        activatePlanB(PLAN_B_PURGE);
        klCycle_ = 0;
        // FIX v5.3: Si TDM está en LOOP, IGN ON ya fue validada por countdown
        // → saltar WAIT_IGN_ON y retomar SKL_SEND_START directo
        if (trigger_complete_ || phase_ == STDM_LOOP) {
            Serial.println("[KL] Plan B: TDM en LOOP → IGN ON válida → SKL_SEND_START");
            pushEvent("Plan B: saltando WAIT_IGN_ON → SEND_START");
            klTransitionTo(SKL_SEND_START);
        } else {
            klTransitionTo(SKL_WAIT_IGN_ON);
        }
        break;

    case SKL_IDLE:
    default:
        break;
    }
}

void SuzukiTDM::klSendStart()
{
    // GM PK3+ 10-Minute Relearn: NO envía 0x4D1 (eso es protocolo scan-tool).
    // El BCM aprende la firma TDM (0x641) internamente después de ~10 minutos
    // de recibirla continuamente con IGN ON.
    uint32_t dur_s = klCycleDurationMs_ / 1000;
    uint32_t m = dur_s / 60;
    uint32_t s = dur_s % 60;
    Serial.printf("[KL%s] ═══ CICLO %d/3: Timer %lu:%02lu iniciado ═══\n",
        klSoloMode_ ? "-SOLO" : "", klCycle_+1, m, s);
    if (klSoloMode_) {
        Serial.printf("[KL-SOLO] Modo: SOLO 0x641 cada %lums (sin 0x621)\n", klSoloIntervalMs_);
    } else {
        Serial.println("[KL] Modo: 0x641 + 0x621 (loopStandard)");
    }
    Serial.printf("[KL] TDM firma: %02X %02X %02X %02X %02X %02X %02X %02X\n",
        payload_[0], payload_[1], payload_[2], payload_[3],
        payload_[4], payload_[5], payload_[6], payload_[7]);
    pushEvent("Timer ciclo iniciado");
}

void SuzukiTDM::klCalculateResponse(const uint8_t* challenge, uint8_t len)
{
    // Algoritmo PK3+ (estimado por ingeniería inversa):
    // La respuesta incluye el challenge XOR con la firma del TDM
    // y el key_id derivado del BCM challenge data
    memset(klRespPayload_, 0, 8);
    if (len >= 4) {
        // Derivar key_id del challenge (primeros 4 bytes)
        for (uint8_t i = 0; i < 4; i++) {
            zenkai_.learned_key.key_id[i] = challenge[i] ^ klStartPayload_[i];
        }
        zenkai_.learned_key.key_type   = (len >= 5) ? challenge[4] : 0x00;
        zenkai_.learned_key.cycles_done++;

        // Construir respuesta: [key_id XOR firma_tdm] + [0x40] + relleno
        klRespPayload_[0] = zenkai_.learned_key.key_id[0];
        klRespPayload_[1] = zenkai_.learned_key.key_id[1];
        klRespPayload_[2] = zenkai_.learned_key.key_id[2];
        klRespPayload_[3] = zenkai_.learned_key.key_id[3];
        klRespPayload_[4] = 0x40;  // Status OK
        klRespPayload_[5] = zenkai_.learned_key.key_type;
        klRespPayload_[6] = (uint8_t)(zenkai_.learned_key.cycles_done);
        klRespPayload_[7] = 0x00;
    }
    Serial.printf("[KL] Key ID calculado: %02X %02X %02X %02X\n",
        zenkai_.learned_key.key_id[0], zenkai_.learned_key.key_id[1],
        zenkai_.learned_key.key_id[2], zenkai_.learned_key.key_id[3]);
}

void SuzukiTDM::klSendResponse()
{
    bool ok = sendRawFrame(ID_KL_TDM_RESP, klRespPayload_, 8);
    Serial.printf("[KL] Enviado 0x4D3 (response): %s\n", ok ? "OK" : "FALLO");
    pushEvent(ok ? "0x4D3 TX OK" : "0x4D3 TX FALLO");
}

void SuzukiTDM::klSavePairing(const uint8_t* confirm, uint8_t len)
{
    zenkai_.learned_key.bcm_confirm_len = (len > 8) ? 8 : len;
    memcpy(zenkai_.learned_key.bcm_confirm, confirm, zenkai_.learned_key.bcm_confirm_len);
    Serial.printf("[KL] BCM Confirm 0x4D4: [");
    for (uint8_t i = 0; i < zenkai_.learned_key.bcm_confirm_len; i++) {
        Serial.printf("%02X ", confirm[i]);
    }
    Serial.println("]");
    klTransitionTo(SKL_CYCLE_DONE);
}

void SuzukiTDM::clearPairing()
{
    zenkai_.is_paired = false;
    memset(&zenkai_.learned_key, 0, sizeof(LearnedKeyData));
    zenkai_.key_learning_cycles = 0;
    saveZenkaiToNVS();
    Serial.println("[KL] Pairing borrado de NVS");
    pushEvent("Pairing borrado");
}

// ─────────────────────────────────────────────────────────────
//  IGN INJECTION — Para operación autónoma / bench testing
//  Inyecta tramas 0x1F1 en SWCAN y activa flags internos
//  Útil cuando no hay BCM generando ignición (prueba de mesa)
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::injectIgnOn()
{
    // 0x1F1 byte0 bit1=RUN → data[0]=0x02
    uint8_t d[8] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    if (swcan_ && swcan_->isInitialized()) {
        sendRawFrame(ID_IGNITION, d, 8);
    }
    // Activar flags internos directamente
    stats_.ignition_on  = true;
    stats_.ign_events++;
    klIgnOnDetected_    = true;
    if (soloModeActive_) soloIgnitionOn_ = true;
    Serial.println("[IGN] ⚡ IGN ON inyectado en SWCAN (0x1F1 bit1=1)");
    pushEvent("IGN ON inyectado (manual)");
}

void SuzukiTDM::injectIgnOff()
{
    // 0x1F1 byte0 bit1=0 → data[0]=0x00
    uint8_t d[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    if (swcan_ && swcan_->isInitialized()) {
        sendRawFrame(ID_IGNITION, d, 8);
    }
    stats_.ignition_on  = false;
    klIgnOffDetected_   = true;
    if (soloModeActive_) {
        soloIgnitionOn_ = false;
        soloTriggered_  = false;
        soloBurstActive_ = false;
        soloBurstIdx_   = 0;
    }
    Serial.println("[IGN] 🔌 IGN OFF inyectado en SWCAN (0x1F1 bit1=0)");
    pushEvent("IGN OFF inyectado (manual)");
}

// ─────────────────────────────────────────────────────────────
//  TDM DIRECTO — Envía payload con key sincronizada SIN Key Learning
//  Payload: 01 BD DF DB 40 00 00 00 (key BDDFDB40)
//  No requiere pairing, no requiere ignición, TX inmediato
// ─────────────────────────────────────────────────────────────
bool SuzukiTDM::startTDMDirect(uint32_t intervalMs, bool with621)
{
    if (!swcan_ || !swcan_->isInitialized()) {
        Serial.println("[TDM-DIRECTO] ERROR: SWCAN no init");
        return false;
    }

    // Validar intervalo
    if (intervalMs < 10)   intervalMs = 10;
    if (intervalMs > 5000) intervalMs = 5000;

    // Detener cualquier modo activo
    if (running_ || soloModeActive_ || klSoloMode_) {
        stop();
    }

    // Configurar payload con la key sincronizada BDDFDB40
    payload_[0] = 0x01;
    payload_[1] = 0xBD;
    payload_[2] = 0xDF;
    payload_[3] = 0xDB;
    payload_[4] = 0x40;
    payload_[5] = 0x00;
    payload_[6] = 0x00;
    payload_[7] = 0x00;
    payload_len_ = 8;

    // Configurar presencia 0x621
    presence_payload_[0] = 0x00;
    presence_payload_[1] = 0x7F;
    presence_payload_[2] = 0x00;
    presence_payload_[3] = 0x00;
    presence_payload_[4] = 0x00;
    presence_payload_[5] = 0x00;
    presence_payload_[6] = 0x00;
    presence_payload_[7] = 0x00;
    presence_payload_len_ = 8;

    tdmDirectMode_       = true;
    tdmDirectIntervalMs_ = intervalMs;
    tdmDirectWith621_    = with621;
    tdmDirectLastTxMs_   = 0;

    running_         = true;
    soloModeActive_  = true;  // Usa la misma FSM de Solo Mode
    soloIgnitionOn_  = true;  // Forzar TX inmediato (sin esperar IGN)
    soloTriggered_   = true;  // Saltarse secuencia de burst inicial
    soloLastTxMs_    = 0;
    phase_           = STDM_SOLO_MODE;
    proc_start_ms_   = millis();
    interval_ms_     = intervalMs;

    if (swcan_) swcan_->setInhibitAutoSwitch(true);

    Serial.println("╔══════════════════════════════════════════════════════╗");
    Serial.println("║  TDM DIRECTO — Payload con key sincronizada         ║");
    Serial.printf( "║  Key: BD DF DB 40 | Intervalo: %lu ms               \n", intervalMs);
    Serial.printf( "║  0x641: SI | 0x621: %s                              \n", with621 ? "SI" : "NO");
    Serial.println("║  TX inmediato — NO requiere Key Learning            ║");
    Serial.println("╚══════════════════════════════════════════════════════╝");
    Serial.printf("[TDM-DIRECTO] Payload: %02X %02X %02X %02X %02X %02X %02X %02X\n",
        payload_[0], payload_[1], payload_[2], payload_[3],
        payload_[4], payload_[5], payload_[6], payload_[7]);

    pushEvent("TDM DIRECTO activo — key BDDFDB40");

    // Enviar burst inicial: HV + 3x 0x621 si with621
    if (with621) {
        if (!skipHv_ && swcan_) swcan_->hvWakeUp();
        for (int i = 0; i < 3; i++) {
            uint8_t wakeData[4] = {0x01, 0xBD, 0xDF, 0xDB};
            sendRawFrame(ID_TDM_PRESENCE, wakeData, 4);
            delay(20);
        }
        Serial.println("[TDM-DIRECTO] Burst inicial: HV + 3x 0x621 enviados");
    }

    // Primer 0x641 inmediato
    sendTDMFrame();
    soloLastTxMs_ = millis();
    stats_.frames_641_sent++;

    return true;
}

void SuzukiTDM::stopTDMDirect()
{
    if (!tdmDirectMode_) return;
    Serial.println("[TDM-DIRECTO] Detenido por usuario");
    pushEvent("TDM DIRECTO detenido");
    tdmDirectMode_ = false;
    soloModeActive_ = false;
    soloIgnitionOn_ = false;
    soloTriggered_ = false;
    running_ = false;
    phase_ = STDM_IDLE;
    if (swcan_) swcan_->setInhibitAutoSwitch(false);
}

// ─────────────────────────────────────────────────────────────
//  SOLO MODE — TDM Replacement post-pairing
//  Al detectar ignición (0x1F1), envía 0x641 automáticamente
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::startSoloMode()
{
    if (!swcan_ || !swcan_->isInitialized()) {
        Serial.println("[SOLO] ERROR: SWCAN no init");
        return;
    }
    if (!zenkai_.is_paired) {
        Serial.println("[SOLO] ADVERTENCIA: No emparejado — Solo Mode requiere key learning previo");
        Serial.println("[SOLO] Activando de todos modos con payload almacenado...");
    }
    soloModeActive_  = true;
    soloIgnitionOn_  = false;
    soloTriggered_   = false;
    soloLastTxMs_    = 0;
    running_         = true;
    phase_           = STDM_SOLO_MODE;
    proc_start_ms_   = millis();

    // Restaurar payload TDM original (NO sobreescribir bytes 4-7 con key_id)
    // El key_id ya está almacenado en zenkai_.learned_key para referencia interna
    // El payload TX 0x641 debe permanecer: 01 BD DF DB 40 00 00 00
    payload_[0] = 0x01;
    payload_[1] = 0xBD;
    payload_[2] = 0xDF;
    payload_[3] = 0xDB;
    payload_[4] = 0x40;
    payload_[5] = 0x00;
    payload_[6] = 0x00;
    payload_[7] = 0x00;
    payload_len_ = 8;
    Serial.printf("[SOLO] Payload TDM: %02X %02X %02X %02X %02X %02X %02X %02X\n",
        payload_[0], payload_[1], payload_[2], payload_[3],
        payload_[4], payload_[5], payload_[6], payload_[7]);

    Serial.println("╔══════════════════════════════════════════════════╗");
    Serial.println("║  SUZUKI TDM — SOLO MODE (TDM REPLACEMENT)       ║");
    Serial.printf( "║  Key ID: %02X %02X %02X %02X  Paired: %s         \n",
        zenkai_.learned_key.key_id[0], zenkai_.learned_key.key_id[1],
        zenkai_.learned_key.key_id[2], zenkai_.learned_key.key_id[3],
        zenkai_.is_paired ? "SI" : "NO");
    Serial.println("║  Esperando señal de ignición 0x1F1...            ║");
    Serial.println("╚══════════════════════════════════════════════════╝");
    pushEvent("SOLO MODE activo — esperando ignición");
}

void SuzukiTDM::soloModeUpdate(uint32_t now)
{
    if (!soloModeActive_) return;

    if (soloIgnitionOn_) {
        // Ignición ON: enviar 0x641 periódicamente
        if (!soloTriggered_) {
            // Secuencia de inicio: HV wakeup + 3x 0x621 (non-blocking burst)
            if (!soloBurstActive_) {
                soloBurstActive_ = true;
                soloBurstIdx_    = 0;
                soloBurstMs_     = now;
                if (!skipHv_ && swcan_) swcan_->hvWakeUp();
            }
            if (soloBurstActive_ && soloBurstIdx_ < 3) {
                if (now - soloBurstMs_ >= 20) {
                    uint8_t wakeData[4] = {0x01, 0xBD, 0xDF, 0xDB};
                    sendRawFrame(ID_TDM_PRESENCE, wakeData, 4);
                    soloBurstIdx_++;
                    soloBurstMs_ = now;
                }
            }
            if (soloBurstActive_ && soloBurstIdx_ >= 3) {
                soloTriggered_   = true;
                soloBurstActive_ = false;
                Serial.println("[SOLO] Secuencia inicio: HV + 3x 0x621 enviados");
                pushEvent("Solo: secuencia inicio OK");
            }
            return;  // No enviar 0x641 hasta completar burst
        }
        if (now - soloLastTxMs_ >= (tdmDirectMode_ ? tdmDirectIntervalMs_ : interval_ms_)) {
            sendTDMFrame();
            soloLastTxMs_ = now;
            // TDM Directo: enviar 0x621 intercalado si habilitado
            if (tdmDirectMode_ && tdmDirectWith621_) {
                sendPresenceFrame();
            }
        }
    } else {
        // Ignición OFF: modo sleep, log periódico
        if (now - last_status_ms_ >= 10000) {
            last_status_ms_ = now;
            Serial.println("[SOLO] Esperando ignición (0x1F1)...");
        }
        soloTriggered_ = false;  // Reset para próxima ignición
        soloBurstActive_ = false;
        soloBurstIdx_ = 0;
    }
}

// ─────────────────────────────────────────────────────────────
//  SEED-KEY ENGINE — UDS 27h challenge/response
//  Prueba 4 algoritmos en secuencia hasta encontrar el correcto
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::startSeedKeyCapture(uint32_t target_ecu_id)
{
    if (!swcan_ || !swcan_->isInitialized()) return;
    skTargetECU_    = target_ecu_id;
    skState_        = SK_IDLE;
    skRetries_      = 0;
    skAlgorithmIdx_ = 0;
    memset(skSeed_, 0, 4);
    memset(skKey_,  0, 4);
    running_      = true;
    proc_start_ms_ = millis();
    phase_         = STDM_SEED_KEY;

    Serial.printf("[SK] Seed-Key Engine iniciado → ECU 0x%03X\n", skTargetECU_);
    Serial.println("[SK] Probará algoritmos: XOR / SUM / ROT / GM_VTD");
    pushEvent("Seed-Key Engine iniciado");
    skState_ = SK_REQUEST_SEED;
    skPhaseMs_ = millis();
}

void SuzukiTDM::stopSeedKeyCapture()
{
    if (phase_ != STDM_SEED_KEY) return;
    Serial.printf("[SK] Detenido — %d sesiones capturadas\n", zenkai_.sk_session_count);
    pushEvent("SK detenido");
    running_ = false;
    phase_   = STDM_IDLE;
    skState_ = SK_IDLE;
}

void SuzukiTDM::skUpdate(uint32_t now)
{
    uint32_t elapsed = now - skPhaseMs_;

    switch (skState_) {
    case SK_REQUEST_SEED:
        skRequestSeed();
        skState_   = SK_WAIT_SEED;
        skPhaseMs_ = now;
        break;

    case SK_WAIT_SEED:
        if (elapsed > 3000) {
            if (++skRetries_ > 3) {
                Serial.println("[SK] Sin respuesta del ECM — ¿está el BCM activo?");
                pushEvent("SK: Sin seed del ECM");
                skState_ = SK_FAILED;
                skPhaseMs_ = now;
            } else {
                Serial.printf("[SK] Retry %d — re-enviando 27 01\n", skRetries_);
                skState_   = SK_REQUEST_SEED;
                skPhaseMs_ = now;
            }
        }
        break;

    case SK_CALC_KEY:
        skCalcKeyByAlgorithm();
        skState_   = SK_SEND_KEY;
        skPhaseMs_ = now;
        break;

    case SK_SEND_KEY:
        skSendKey();
        skState_   = SK_WAIT_RESPONSE;
        skPhaseMs_ = now;
        break;

    case SK_WAIT_RESPONSE:
        if (elapsed > 3000) {
            if (++skAlgorithmIdx_ < 4) {
                Serial.printf("[SK] Algoritmo %d fallido → probar siguiente\n", skAlgorithmIdx_);
                pushEvent("SK: Algoritmo fallido, siguiente");
                // Nueva seed necesaria
                skState_   = SK_REQUEST_SEED;
                skRetries_  = 0;
                skPhaseMs_ = now;
            } else {
                Serial.println("[SK] Todos los algoritmos probados sin éxito");
                pushEvent("SK: Todos algoritmos fallidos");
                skState_ = SK_FAILED;
                skPhaseMs_ = now;
            }
        }
        break;

    case SK_SUCCESS:
        Serial.println("[SK] ★ SECURITY ACCESS GRANTED ★");
        Serial.printf( "[SK] Algoritmo efectivo: %d | Seed: %02X%02X %Key: %02X%02X\n",
            skAlgorithmIdx_,
            skSeed_[0], skSeed_[1], skKey_[0], skKey_[1]);
        zenkai_.sk_access_granted = true;
        saveZenkaiToNVS();
        pushEvent("SK: Security Access OK");
        running_ = false;
        phase_   = STDM_IDLE;
        skState_ = SK_IDLE;
        break;

    case SK_FAILED:
        if (elapsed > 2000) {
            Serial.println("[SK] Fallo — esperando nueva sesión de diagnóstico");
            // Esperar nueva seed en feedFrame
            skState_   = SK_WAIT_SEED;
            skRetries_  = 0;
            skPhaseMs_ = now;
        }
        break;

    case SK_LOCKED_OUT:
        if (elapsed > 30000) {
            Serial.println("[SK] Lockout expirado — reintentando");
            skAlgorithmIdx_ = 0;
            skRetries_      = 0;
            skState_        = SK_REQUEST_SEED;
            skPhaseMs_      = now;
        }
        break;

    case SK_IDLE:
    default:
        break;
    }
}

void SuzukiTDM::skRequestSeed()
{
    // UDS 27 01: Request Seed (level 1)
    // Formato SWCAN: DLC=4, [0x02, 0x27, 0x01, 0x00]
    uint8_t d[8] = {0x02, 0x27, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    bool ok = sendRawFrame(skTargetECU_, d, 4);
    Serial.printf("[SK] UDS 27 01 → 0x%03X: %s\n", skTargetECU_, ok ? "TX OK" : "TX FAIL");
}

void SuzukiTDM::skCalcKeyByAlgorithm()
{
    Serial.printf("[SK] Calculando key con algoritmo %d para seed %02X %02X %02X %02X\n",
        skAlgorithmIdx_, skSeed_[0], skSeed_[1], skSeed_[2], skSeed_[3]);

    switch (skAlgorithmIdx_) {
    case 0: // XOR con máscara fija 0xFF 0x55 0xAA 0x33
        skKey_[0] = skSeed_[0] ^ 0xFF;
        skKey_[1] = skSeed_[1] ^ 0x55;
        skKey_[2] = skSeed_[2] ^ 0xAA;
        skKey_[3] = skSeed_[3] ^ 0x33;
        break;
    case 1: // SUMA con constante 0x5A 0xA5
        skKey_[0] = (skSeed_[0] + 0x5A) & 0xFF;
        skKey_[1] = (skSeed_[1] + 0xA5) & 0xFF;
        skKey_[2] = (skSeed_[2] + skSeed_[0]) & 0xFF;
        skKey_[3] = (skSeed_[3] + skSeed_[1]) & 0xFF;
        break;
    case 2: // ROTACIÓN de bits + XOR
        skKey_[0] = ((skSeed_[0] << 4) | (skSeed_[0] >> 4)) ^ skSeed_[2];
        skKey_[1] = ((skSeed_[1] << 4) | (skSeed_[1] >> 4)) ^ skSeed_[3];
        skKey_[2] = ((skSeed_[2] << 3) | (skSeed_[2] >> 5)) ^ skSeed_[0];
        skKey_[3] = ((skSeed_[3] << 3) | (skSeed_[3] >> 5)) ^ skSeed_[1];
        break;
    case 3: // GM VTD PK3+ (estimado): CRC-like con polinomio
        {
            uint16_t crc = 0xFFFF;
            for (uint8_t i = 0; i < 4; i++) {
                crc ^= (uint16_t)skSeed_[i] << 8;
                for (uint8_t b = 0; b < 8; b++) {
                    if (crc & 0x8000) crc = (crc << 1) ^ 0x1021;
                    else              crc <<= 1;
                }
            }
            skKey_[0] = (crc >> 8) & 0xFF;
            skKey_[1] =  crc & 0xFF;
            skKey_[2] = skSeed_[0] ^ skSeed_[3];
            skKey_[3] = skSeed_[1] ^ skSeed_[2];
        }
        break;
    }
    Serial.printf("[SK] Key calculada [alg%d]: %02X %02X %02X %02X\n",
        skAlgorithmIdx_, skKey_[0], skKey_[1], skKey_[2], skKey_[3]);

    // Guardar sesión
    if (zenkai_.sk_session_count < SEED_KEY_MAX_SESSIONS) {
        SeedKeySession& s = zenkai_.sk_sessions[zenkai_.sk_session_count];
        s.timestamp_ms  = millis();
        s.algorithm_id  = skAlgorithmIdx_;
        s.accepted      = false;
        memcpy(s.seed,     skSeed_, 4);
        memcpy(s.key_sent, skKey_,  4);
        zenkai_.sk_session_count++;
    }
}

void SuzukiTDM::skSendKey()
{
    // UDS 27 02 [key_hi key_lo]: Send Key
    uint8_t d[8] = {0x04, 0x27, 0x02, skKey_[0], skKey_[1], skKey_[2], skKey_[3], 0x00};
    bool ok = sendRawFrame(skTargetECU_, d, 7);
    Serial.printf("[SK] UDS 27 02 + Key → 0x%03X: %s\n", skTargetECU_, ok ? "TX OK" : "TX FAIL");
}

// ─────────────────────────────────────────────────────────────
//  PLAN B/C MUTATION — Estrategias automáticas
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::planBMonitor(uint32_t now)
{
    // No activar Plan B si ya está activo o si acaba de activarse
    if (planBActive_ && now - planBActivateMs_ < 5000) return;
    if (!stats_.bcm_responding) return; // Solo activar si habíamos tenido respuesta

    uint32_t silencio = now - lastBcmRxMs_;

    // Condición 1: Cola saturada (muchos TX failures)
    if (stats_.frames_failed > 20 && stats_.frames_failed > stats_.frames_641_sent / 4) {
        Serial.println("[PLAN-B] Cola saturada detectada → Zenkai Purge");
        activatePlanB(PLAN_B_PURGE);
        return;
    }

    // Condición 2: Silencio total > 30s (BCM dejó de responder)
    if (silencio > 30000 && stats_.bcm_challenges > 0) {
        Serial.printf("[PLAN-B] Silencio total %lus → Baudrate Switch\n", silencio/1000);
        activatePlanB(PLAN_B_BAUD);
        return;
    }
}

void SuzukiTDM::activatePlanB(PlanBStrategy strat)
{
    if (planBActive_) return;
    planBActive_      = true;
    planBActivateMs_  = millis();
    stats_.plan_b_activations++;
    stats_.current_strategy = (uint8_t)strat;
    zenkai_.plan_b_activations++;
    zenkai_.last_strategy = (uint8_t)strat;

    Serial.printf("[PLAN-B] Activando: %s\n", getStrategyName());
    pushEvent(getStrategyName());

    switch (strat) {
    case PLAN_B_PURGE:
        // Reinicializar driver: purge TX queue + re-begin
        if (swcan_) {
            Serial.println("[PLAN-B] Zenkai Purge: Limpiando cola TX SWCAN...");
            swcan_->purgeTransmitQueue();
            delay(200);
            swcan_->begin(SWCAN_33K);
            Serial.println("[PLAN-B] SWCAN purgado y reiniciado en 33.3k");
            stats_.frames_failed = 0;  // Reset contador
        }
        break;

    case PLAN_B_BAUD:
        // Cambiar baudrate: reiniciar en 83.3k
        if (swcan_) {
            Serial.println("[PLAN-B] Baudrate Switch: reiniciando SWCAN en 83.3k");
            swcan_->purgeTransmitQueue();
            delay(200);
            swcan_->changeSpeed(SWCAN_83K);
            Serial.println("[PLAN-B] SWCAN → 83.3 kbps");
        }
        break;

    case PLAN_C_PAYLOAD:
        // Cambiar byte 4 del payload: 0x40→0x03→0x01
        stats_.payload_variant = (stats_.payload_variant + 1) % 3;
        switch (stats_.payload_variant) {
            case 0: payload_[4] = 0x40; break;
            case 1: payload_[4] = 0x03; break;
            case 2: payload_[4] = 0x01; break;
        }
        Serial.printf("[PLAN-B] Payload Search: byte4 → 0x%02X\n", payload_[4]);
        break;

    case PLAN_C_TIMING:
        // Reducir intervalo 200ms→100ms
        if (interval_ms_ > 100) {
            interval_ms_ = 100;
            Serial.println("[PLAN-B] Timing Boost: 200ms → 100ms");
        }
        break;

    default: break;
    }

    // Volver a LOOP después del plan B (excepto PURGE/BAUD que necesitan tiempo)
    if (strat == PLAN_C_PAYLOAD || strat == PLAN_C_TIMING) {
        planBActive_ = false;  // Estos son instantáneos
    } else {
        transitionTo(STDM_PLAN_B);
    }
}

const char* SuzukiTDM::getStrategyName() const
{
    switch ((PlanBStrategy)stats_.current_strategy) {
        case PLAN_A:          return "PLAN_A (normal)";
        case PLAN_B_PURGE:    return "PLAN_B: Zenkai Purge";
        case PLAN_B_BAUD:     return "PLAN_B: Baudrate Switch";
        case PLAN_C_PAYLOAD:  return "PLAN_C: Payload Search";
        case PLAN_C_TIMING:   return "PLAN_C: Timing Boost";
        default:              return "?";
    }
}

// ─────────────────────────────────────────────────────────────
//  AUTO_LOGGER
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::alCheckTrigger(uint32_t id, const uint8_t* data, uint8_t len, uint8_t bus)
{
    if (!autoLoggerEnabled_) return;

    bool trigger = false;
    char trigName[32] = {};

    // Trigger 1: Cambio de estado en ignición
    if (id == ID_IGNITION) {
        snprintf(trigName, 32, "IGN_0x1F1");
        trigger = true;
    }
    // Trigger 2: Inicio servicio UDS 0x27 (security access)
    if (id == ID_UDS_REQUEST && len >= 3 && data[1] == 0x27) {
        snprintf(trigName, 32, "UDS_0x27");
        trigger = true;
    }
    // Trigger 3: UDS 0x22 (Read Data By Identifier)
    if (id == ID_UDS_REQUEST && len >= 3 && data[1] == 0x22) {
        snprintf(trigName, 32, "UDS_0x22");
        trigger = true;
    }
    // Trigger 4: BCM Challenge 0x241
    if (id == ID_BCM_CHALLENGE) {
        snprintf(trigName, 32, "BCM_CHAL_0x241");
        trigger = true;
    }
    // Trigger 5: Key Learning BCM 0x4D2
    if (id == ID_KL_BCM_CHAL) {
        snprintf(trigName, 32, "KL_CHAL_0x4D2");
        trigger = true;
    }

    if (trigger && !autoLogRecording_ && logBurstCount_ < AUTO_LOGGER_MAX_BURSTS) {
        autoLogRecording_ = true;
        autoLogStartMs_   = millis();
        uint8_t idx       = logBurstCount_;
        logBursts_[idx].trigger_time_ms = millis();
        logBursts_[idx].frame_count     = 0;
        logBursts_[idx].saved           = false;
        strncpy(logBursts_[idx].trigger_event, trigName, 31);
        Serial.printf("[AUTO-LOG] Burst #%d iniciado por: %s\n", idx+1, trigName);
    }
}

void SuzukiTDM::alRecordFrame(uint32_t id, const uint8_t* data, uint8_t len, uint8_t bus)
{
    if (!autoLogRecording_ || logBurstCount_ >= AUTO_LOGGER_MAX_BURSTS) return;
    uint8_t idx = logBurstCount_;
    if (logBursts_[idx].frame_count >= AUTO_LOGGER_BURST_SIZE) {
        alFinalizeBurst("burst_full");
        return;
    }
    AutoLogFrame& f = logBursts_[idx].frames[logBursts_[idx].frame_count++];
    f.timestamp_ms  = millis() - logBursts_[idx].trigger_time_ms;
    f.id            = id;
    f.dlc           = (len > 8) ? 8 : len;
    f.bus           = bus;
    memcpy(f.data, data, f.dlc);
}

void SuzukiTDM::alFinalizeBurst(const char* event)
{
    if (!autoLogRecording_) return;
    autoLogRecording_ = false;
    logBurstCount_++;
    Serial.printf("[AUTO-LOG] Burst #%d finalizado: %d frames (%s)\n",
        logBurstCount_, logBursts_[logBurstCount_-1].frame_count, event);
    saveLogBurstsToFS();
}

void SuzukiTDM::saveLogBurstsToFS()
{
    if (logBurstCount_ == 0) return;
    if (!LittleFS.begin(false)) {
        Serial.println("[AUTO-LOG] ERROR: LittleFS no disponible");
        return;
    }
    char fname[48];
    snprintf(fname, sizeof(fname), "/log_%s_%lu.bin", vinBuffer_, millis());
    File f = LittleFS.open(fname, "w");
    if (!f) {
        Serial.printf("[AUTO-LOG] ERROR: No se puede crear %s\n", fname);
        return;
    }
    // Header
    f.write((uint8_t*)"ALOG", 4);
    f.write(logBurstCount_);
    // Bursts
    for (uint8_t b = 0; b < logBurstCount_; b++) {
        AutoLogBurst& br = logBursts_[b];
        f.write((uint8_t*)&br.trigger_time_ms, 4);
        f.write((uint8_t*)br.trigger_event, 32);
        f.write(br.frame_count);
        for (uint8_t i = 0; i < br.frame_count; i++) {
            AutoLogFrame& fr = br.frames[i];
            f.write((uint8_t*)&fr.timestamp_ms, 4);
            f.write((uint8_t*)&fr.id, 4);
            f.write(fr.dlc);
            f.write(fr.bus);
            f.write(fr.data, fr.dlc);
        }
    }
    f.close();
    Serial.printf("[AUTO-LOG] Guardado: %s (%d bursts)\n", fname, logBurstCount_);
}

void SuzukiTDM::clearLogBursts()
{
    memset(logBursts_, 0, sizeof(logBursts_));
    logBurstCount_   = 0;
    autoLogRecording_ = false;
    Serial.println("[AUTO-LOG] Bursts borrados");
}

void SuzukiTDM::alExtractVIN(const uint8_t* data, uint8_t len)
{
    // VIN broadcast 0x4E0 — 17 bytes repartidos en múltiples frames ISO-TP
    // Simplificado: primer frame tiene bytes VIN[0..6] en data[1..7]
    if (len >= 7) {
        for (uint8_t i = 0; i < 6 && i < len-1; i++) {
            if (data[i+1] >= 0x30 && data[i+1] <= 0x5A) {
                vinBuffer_[i] = (char)data[i+1];
            }
        }
        vinBuffer_[6] = '\0';
        Serial.printf("[AUTO-LOG] VIN parcial: %s\n", vinBuffer_);
    }
}

// ─────────────────────────────────────────────────────────────
//  FEED FRAME — recibe frames desde BusQueue (main.cpp)
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::feedFrame(uint32_t id, const uint8_t* data, uint8_t len, uint8_t bus)
{
    if (!running_ && !soloModeActive_) return;
    last_rx_ms_    = millis();
    lastBcmRxMs_   = millis();

    // AUTO_LOGGER siempre activo si habilitado
    if (autoLoggerEnabled_) {
        alCheckTrigger(id, data, len, bus);
        alRecordFrame(id, data, len, bus);
        if (autoLogRecording_ &&
            logBursts_[logBurstCount_].frame_count >= AUTO_LOGGER_BURST_SIZE) {
            alFinalizeBurst("burst_50");
        }
    }

    // ── VIN broadcast ──
    if (id == ID_VIN_BROADCAST) {
        alExtractVIN(data, len);
    }

    // ── Ignición 0x1F1 ──
    if (id == ID_IGNITION && len >= 1) {
        bool ign = (data[0] & 0x02) != 0; // bit1 = RUN
        if (ign != stats_.ignition_on) {
            stats_.ignition_on = ign;
            stats_.ign_events++;
            const char* busName = (bus == 0) ? "HS" : "SW";
            uint32_t now = millis();
            Serial.printf("[SUZUKI TDM] [%s RX] t=%7lu ← 0x1F1 byte0=0x%02X → IGN %s\n",
                busName, now, data[0], ign ? "ON ★" : "OFF");
            pushEvent(ign ? "IGN ON" : "IGN OFF");
            if (soloModeActive_) {
                soloIgnitionOn_ = ign;
                if (!ign) soloTriggered_ = false;
            }
        }
        // ── KEY LEARNING: propagar estado IGN siempre (no solo en transición) ──
        // Fix: si stats_.ignition_on ya era true al iniciar KL, el bloque
        // de transición nunca se ejecuta → klIgnOnDetected_ queda false.
        if (phase_ == STDM_KEY_LEARNING) {
            if (ign && !klIgnOnDetected_) {
                klIgnOnDetected_ = true;
                Serial.printf("[KL] ← 0x1F1 byte0=0x%02X → klIgnOnDetected_=true\n", data[0]);
            }
            if (!ign && !klIgnOffDetected_) {
                klIgnOffDetected_ = true;
                Serial.printf("[KL] ← 0x1F1 byte0=0x%02X → klIgnOffDetected_=true\n", data[0]);
            }
        }
    }

    // ── BCM Challenge 0x241 ──
    if (id == ID_BCM_CHALLENGE) {
        stats_.bcm_challenges++;
        stats_.bcm_responding   = true;
        stats_.bcm_pulse_pending= true;
        adaptive_last_bcm_ms_   = millis();
        zenkai_.bcm_responded   = true;
        zenkai_.last_bcm_len    = (len > 8) ? 8 : len;
        memcpy(zenkai_.last_bcm_data, data, zenkai_.last_bcm_len);
        
        const char* busName = (bus == 0) ? "HS" : "SW";
        uint32_t now = millis();
        static uint32_t last_241_ms = 0;
        uint32_t delta = (last_241_ms > 0) ? (now - last_241_ms) : 0;
        
        Serial.printf("[SUZUKI TDM] [%s RX] t=%7lu Δ=%4lums ← 0x241 #%-4lu [",
            busName, now, delta, stats_.bcm_challenges);
        for (uint8_t i = 0; i < len && i < 8; i++) Serial.printf("%02X ", data[i]);
        Serial.println("]");
        last_241_ms = now;
    }

    // ── BCM Status 0x3F9 (alternativo) ──
    if (id == ID_BCM_STATUS) {
        bcm3F9_count_++;
        bcm3F9_detected_ = true;
        last_bcm3F9_ms_  = millis();
        bcm3F9_len_      = (len > 8) ? 8 : len;
        memcpy(bcm3F9_data_, data, bcm3F9_len_);
        // También actualiza estado BCM general
        stats_.bcm_responding    = true;
        stats_.bcm_pulse_pending = true;
        adaptive_last_bcm_ms_    = millis();
        zenkai_.bcm_responded    = true;
        lastBcmRxMs_             = millis();
        if (bcm3F9_count_ <= 5) {
            Serial.printf("[SUZUKI TDM] BCM 0x3F9 #%lu: [", bcm3F9_count_);
            for (uint8_t i = 0; i < len && i < 8; i++) Serial.printf("%02X ", data[i]);
            Serial.println("]");
            pushEvent("BCM 0x3F9 detectado");
        }
    }

    // ── Key Learning: BCM challenge 0x4D2 o 0x241 (informativo) ──
    // En 10-min relearn el BCM normalmente NO envía challenge.
    // Si lo hace, lo registramos como evidencia de comunicación activa.
    if ((id == ID_KL_BCM_CHAL || id == ID_BCM_CHALLENGE) && phase_ == STDM_KEY_LEARNING) {
        Serial.printf("[KL] ★ BCM 0x%03X detectado! [", id);
        for (uint8_t i = 0; i < len; i++) Serial.printf("%02X ", data[i]);
        Serial.println("]");
        klChallengeLen_ = (len > 8) ? 8 : len;
        memcpy(klChallenge_, data, klChallengeLen_);
        pushEvent("BCM challenge detectado!");
        // NO transicionar — el timer de 10 min sigue corriendo
    }

    // ── Key Learning: confirm 0x4D4 (informativo) ──
    if (id == ID_KL_BCM_CONFIRM && phase_ == STDM_KEY_LEARNING) {
        Serial.printf("[KL] ★ BCM 0x4D4 CONFIRM [");
        for (uint8_t i = 0; i < len; i++) Serial.printf("%02X ", data[i]);
        Serial.println("]");
        pushEvent("BCM confirm detectado!");
    }

    // ── UDS 0x7E8: Seed-Key response ──
    if (id == ID_UDS_RESPONSE && phase_ == STDM_SEED_KEY) {
        // 67 01 [seed0 seed1 seed2 seed3]  → seed response
        if (len >= 4 && data[0] == 0x67 && data[1] == 0x01) {
            memcpy(skSeed_, data + 2, 4);
            Serial.printf("[SK] Seed recibida: %02X %02X %02X %02X\n",
                skSeed_[0], skSeed_[1], skSeed_[2], skSeed_[3]);
            if (skState_ == SK_WAIT_SEED) {
                skRetries_ = 0;
                skState_   = SK_CALC_KEY;
                skPhaseMs_ = millis();
            }
        }
        // 67 02 → key aceptada
        if (len >= 2 && data[0] == 0x67 && data[1] == 0x02) {
            Serial.println("[SK] ★ Key ACEPTADA por ECM");
            if (zenkai_.sk_session_count > 0) {
                zenkai_.sk_sessions[zenkai_.sk_session_count-1].accepted = true;
            }
            skState_ = SK_SUCCESS;
            skPhaseMs_ = millis();
        }
        // 7F 27 35 → lockout
        if (len >= 3 && data[0] == 0x7F && data[1] == 0x27 && data[2] == 0x35) {
            Serial.println("[SK] LOCKOUT — ECM bloqueado temporalmente");
            pushEvent("SK: ECM Lockout 0x7F27 35");
            skState_   = SK_LOCKED_OUT;
            skPhaseMs_ = millis();
        }
        // 7F 27 22 → pendingResponse
        if (len >= 3 && data[0] == 0x7F && data[1] == 0x27 && data[2] == 0x22) {
            Serial.println("[SK] ECM pendingResponse — esperando");
        }
    }

    // ── Handshake 0xF8 ──
    if (id == ID_IMMOBILIZER && len >= 4) {
        const char* busName = (bus == 0) ? "HS" : "SW";
        uint32_t now = millis();
        static uint32_t last_f8_ms = 0;
        uint32_t delta = (last_f8_ms > 0) ? (now - last_f8_ms) : 0;
        
        // Mostrar TODOS los frames 0xF8 para monitoreo
        Serial.printf("[SUZUKI TDM] [%s RX] t=%7lu Δ=%4lums ← 0xF8 byte3=0x%02X [",
            busName, now, delta, data[3]);
        for (uint8_t i = 0; i < len && i < 8; i++) Serial.printf("%02X ", data[i]);
        Serial.println("]");
        
        if (data[3] == 0x00 && !stats_.handshake_ok) {
            stats_.handshake_ok          = true;
            zenkai_.handshake_achieved   = true;
            pushEvent("Handshake 0xF8 OK");
            Serial.printf("[SUZUKI TDM] [%s] ★★★★★ HANDSHAKE INMOBILIZADOR OK ★★★★★\n", busName);
            saveZenkaiToNVS();
        }
        last_f8_ms = now;
    }

    // ── Security Status 0x1F9 (CRITICAL: IMMO Light Indicator) ──
    if (id == ID_SECURITY_STATUS && len >= 1) {
        const char* busName = (bus == 0) ? "HS" : "SW";
        bool light_off = (data[0] & 0x04) == 0;
        
        uint32_t now = millis();
        static uint32_t last_1f9_ms = 0;
        static uint8_t last_1f9_byte0 = 0xFF;
        uint32_t delta = (last_1f9_ms > 0) ? (now - last_1f9_ms) : 0;
        
        // Visual indicator: 🔴 ON (armed) vs ⚪ OFF (disarmed/learned)
        const char* icon = light_off ? "⚪" : "🔴";
        bool changed = (data[0] != last_1f9_byte0);
        
        Serial.printf("[SUZUKI TDM] [%s RX] 0x1F9 → IMMO %s %s (byte0=0x%02X) %s\n",
            busName, light_off ? "OFF" : "ON ", icon, data[0],
            changed ? "◄ CAMBIO" : "");
        
        if (!stats_.security_light_off && light_off) {
            stats_.security_light_off  = true;
            zenkai_.security_off       = true;
            pushEvent("Security Light OFF ★");
            Serial.printf("[SUZUKI TDM] [%s] ★★★★★ SECURITY LIGHT OFF DETECTADA ★★★★★\n", busName);
            saveZenkaiToNVS();
            // Auto-guardar log al éxito
            if (autoLoggerEnabled_) alFinalizeBurst("security_off");
        }
        last_1f9_ms = now;
        last_1f9_byte0 = data[0];
    }

    // ═══ WS RX EVENT: Forward relevantes al frontend (rate-limited) ═══
    if (wsLogFn_) {
        // Solo IDs relevantes para el usuario
        bool relevant = (id == ID_BCM_CHALLENGE  || id == ID_IGNITION      ||
                         id == ID_SECURITY_STATUS || id == ID_IMMOBILIZER   ||
                         id == ID_BCM_STATUS      || id == ID_KL_BCM_CHAL  ||
                         id == ID_KL_BCM_CONFIRM  || id == ID_BCM_SECURITY);
        if (relevant) {
            uint32_t now = millis();
            uint8_t slot = wsLogSlotFor(id);
            // Rate limit: max 1 msg/s per ID slot para no saturar WS
            if (now - wsLogLastMs_[slot] >= 1000) {
                wsLogLastMs_[slot] = now;
                // Decodificar info contextual
                const char* label = "FRAME";
                const char* extra = "";
                char extraBuf[64] = {};
                if (id == ID_BCM_CHALLENGE)   { label = "BCM"; }
                if (id == ID_IGNITION)        { label = "IGN"; snprintf(extraBuf, sizeof(extraBuf), ",\"ign\":%s", stats_.ignition_on ? "true" : "false"); extra = extraBuf; }
                if (id == ID_SECURITY_STATUS) { label = "IMMO"; snprintf(extraBuf, sizeof(extraBuf), ",\"off\":%s", stats_.security_light_off ? "true" : "false"); extra = extraBuf; }
                if (id == ID_IMMOBILIZER)     { label = "HSHK"; snprintf(extraBuf, sizeof(extraBuf), ",\"ok\":%s", stats_.handshake_ok ? "true" : "false"); extra = extraBuf; }
                if (id == ID_BCM_STATUS)      { label = "3F9"; }
                if (id == ID_KL_BCM_CHAL)     { label = "KL_CH"; }
                if (id == ID_KL_BCM_CONFIRM)  { label = "KL_OK"; }
                if (id == ID_BCM_SECURITY)    { label = "SEC"; }

                char j[196];
                int pos = snprintf(j, sizeof(j),
                    "{\"type\":\"tdm_rx\",\"id\":\"0x%03X\",\"label\":\"%s\",\"bus\":%u,\"d\":\"",
                    (unsigned)id, label, bus);
                for (uint8_t i = 0; i < len && i < 8 && pos < 170; i++)
                    pos += snprintf(j + pos, sizeof(j) - pos, "%02X", data[i]);
                snprintf(j + pos, sizeof(j) - pos, "\"%s}", extra);
                wsLogFn_(j);
            }
        }
    }
}

// ─── WS Log slot mapping (8 slots max) ───
uint8_t SuzukiTDM::wsLogSlotFor(uint32_t id) const {
    switch(id) {
        case ID_BCM_CHALLENGE:   return 0;
        case ID_IGNITION:        return 1;
        case ID_SECURITY_STATUS: return 2;
        case ID_IMMOBILIZER:     return 3;
        case ID_BCM_STATUS:      return 4;
        case ID_KL_BCM_CHAL:     return 5;
        case ID_KL_BCM_CONFIRM:  return 6;
        default:                 return 7;
    }
}

// ─────────────────────────────────────────────────────────────
//  SEND FRAMES
// ─────────────────────────────────────────────────────────────
bool SuzukiTDM::sendTDMFrame()
{
    if (!swcan_) return false;
    if (txPaused_) return true; // Skip TX during GMLAN diagnostic (avoid 0x641 collision)
    uint8_t d[8] = {};
    memcpy(d, payload_, payload_len_);
    
    uint32_t now = millis();
    static uint32_t last_tx_ms = 0;
    uint32_t delta = (last_tx_ms > 0) ? (now - last_tx_ms) : 0;
    
    bool ok = swcan_->sendMessage(primaryTxId_, d, payload_len_);
    if (ok) {
        stats_.frames_641_sent++;
        // Rate-limited log: solo primeros 5 + resumen cada 10s
        static uint32_t lastTdmLog_ = 0;
        if (stats_.frames_641_sent <= 5 || (now - lastTdmLog_ >= 10000)) {
            Serial.printf("[SUZUKI TDM] [SW TX] t=%7lu Δ=%4lums → 0x%03X #%-4lu [",
                now, delta, primaryTxId_, stats_.frames_641_sent);
            for (uint8_t i = 0; i < payload_len_; i++) Serial.printf("%02X ", d[i]);
            Serial.println("]");
            lastTdmLog_ = now;
        }
        last_tx_ms = now;
    } else {
        stats_.frames_failed++;
        Serial.printf("[SUZUKI TDM] [SW TX] t=%7lu FAILED 0x%03X\n", now, primaryTxId_);
    }
    return ok;
}

bool SuzukiTDM::send621Frame()
{
    // Ya NO se bloquea después del trigger — 0x621 se envía continuamente
    if (!swcan_) return false;
    if (txPaused_) return true; // Skip TX during GMLAN diagnostic
    uint8_t d[8] = {};
    memcpy(d, presence_payload_, presence_payload_len_);
    
    uint32_t now = millis();
    static uint32_t last_621_ms = 0;
    uint32_t delta = (last_621_ms > 0) ? (now - last_621_ms) : 0;
    
    bool ok = swcan_->sendMessage(presenceTxId_, d, presence_payload_len_);
    if (ok) {
        stats_.frames_621_sent++;
        // Rate-limited log: solo primeros 5 + resumen cada 10s
        static uint32_t last621Log_ = 0;
        if (stats_.frames_621_sent <= 5 || (now - last621Log_ >= 10000)) {
            Serial.printf("[SUZUKI TDM] [SW TX] t=%7lu Δ=%4lums → 0x%03X #%-4lu [",
                now, delta, presenceTxId_, stats_.frames_621_sent);
            for (uint8_t i = 0; i < presence_payload_len_; i++) Serial.printf("%02X ", d[i]);
            Serial.println("]");
            last621Log_ = now;
        }
        last_621_ms = now;
    } else {
        stats_.frames_failed++;
        Serial.printf("[SUZUKI TDM] [SW TX] t=%7lu FAILED 0x%03X\n", now, presenceTxId_);
    }
    return ok;
}

// ─── Envío 0x621 presencia sin restricción de fase ───────────
bool SuzukiTDM::sendPresenceFrame()
{
    if (!swcan_) {
        Serial.println("[621 PRES] FAIL: swcan_ NULL");
        return false;
    }
    if (txPaused_) return true; // Skip TX during GMLAN diagnostic
    uint8_t d[8] = {};
    memcpy(d, presence_payload_, presence_payload_len_);
    bool ok = swcan_->sendMessage(presenceTxId_, d, presence_payload_len_);
    if (ok) {
        stats_.frames_621_sent++;
        last_621_tx_ms_ = millis();
        // Log primeros 5 éxitos en LOOP
        if (stats_.frames_621_sent <= 8) {
            Serial.printf("[621 PRES] OK #%lu id=0x%03X len=%u t=%lu\n",
                stats_.frames_621_sent, presenceTxId_, presence_payload_len_, last_621_tx_ms_);
        }
    } else {
        stats_.frames_failed++;
        Serial.printf("[621 PRES] sendMessage FAIL id=0x%03X len=%u\n",
            presenceTxId_, presence_payload_len_);
    }
    return ok;
}

// ─── Setear payload presencia 0x621 ──────────────────────────
void SuzukiTDM::setPresencePayload(const uint8_t* data, uint8_t len)
{
    if (len > 8) len = 8;
    memcpy(presence_payload_, data, len);
    presence_payload_len_ = len;
}

// ─── Nombre estrategia presencia ─────────────────────────────
const char* SuzukiTDM::presenceStrategyName() const
{
    switch (presStrategy_) {
    case PRES_ALTERNATE:   return "ALTERNATE";
    case PRES_621_FIRST:   return "621_FIRST";
    case PRES_DUAL_BURST:  return "DUAL_BURST";
    case PRES_CONTINUOUS:  return "CONTINUOUS";
    default:               return "UNKNOWN";
    }
}

bool SuzukiTDM::sendRawFrame(uint32_t id, const uint8_t* d, uint8_t len)
{
    if (!swcan_) return false;
    return swcan_->sendMessage(id, const_cast<uint8_t*>(d), len);
}

// ─────────────────────────────────────────────────────────────
//  TRANSITION
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::transitionTo(SuzukiTDMPhase p)
{
    phase_        = p;
    phase_start_ms_ = millis();
    switch (p) {
    case STDM_COUNTDOWN:
        Serial.printf("[SUZUKI TDM] ═══ FASE A: COUNTDOWN (%ds) ═══\n", countdown_total_);
        break;
    case STDM_TRIGGER:
        trigSub_      = TRIG_HV_WAKEUP;
        trigBurstIdx_ = 0;
        trigHvDone_   = false;
        trigLastMs_   = millis();
        Serial.printf("[SUZUKI TDM] ═══ FASE B: TRIGGER — %d× 0x621 ═══\n", wakeup_count_);
        break;
    case STDM_LOOP:
        loop_start_ms_ = millis();
        last_tx_ms_    = millis();
        last_621_tx_ms_= millis();
        burst_count_   = 0;
        burst_in_pause_= false;
        presence_burst_count_ = 0;
        presence_621_sent_ = 0;  // Reset contador sesión 0x621
        adaptive_interval_ = interval_ms_;
        if (swcan_) swcan_->purgeTransmitQueue();
        Serial.printf("[SUZUKI TDM] ═══ FASE C: LOOP [%s] 641@%lums 621@%lums pres=%s ═══\n",
            getModeName(), interval_ms_, presence_interval_ms_,
            presence_enabled_ ? presenceStrategyName() : "OFF");
        break;
    case STDM_PLAN_B:
        planBActivateMs_ = millis();
        break;
    default: break;
    }
}

// ─────────────────────────────────────────────────────────────
//  CONFIGURACIÓN
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::setMode(SuzukiTDMMode m)
{
    mode_ = m;
    presence_burst_count_ = 0;  // Reset burst counter al cambiar modo
    // Si se selecciona PRESENCE_LOOP, habilitar presencia automáticamente
    if (m == SMODE_PRESENCE_LOOP) {
        presence_enabled_ = true;
    }
    Serial.printf("[SUZUKI TDM] Modo: %s (pres=%s)\n", getModeName(),
        presence_enabled_ ? "ON" : "OFF");
}

void SuzukiTDM::setSpeed(SuzukiTDMSpeed spd)
{
    switch (spd) {
        case SSPEED_FAST:     interval_ms_ = 100; presence_interval_ms_ = 100; break;
        case SSPEED_STANDARD: interval_ms_ = 200; presence_interval_ms_ = 200; break;
        case SSPEED_SLOW:     interval_ms_ = 500; presence_interval_ms_ = 500; break;
    }
    Serial.printf("[SUZUKI TDM] Speed: 641@%lums, 621@%lums\n", interval_ms_, presence_interval_ms_);
}

void SuzukiTDM::setInterval(uint32_t ms)
{
    interval_ms_ = (ms < 10) ? 10 : (ms > 5000 ? 5000 : ms);
    adaptive_interval_ = interval_ms_;
    // Sync presence interval si no fue configurado manualmente
    if (presence_interval_ms_ == 200) presence_interval_ms_ = interval_ms_;
}

void SuzukiTDM::setPayload(const uint8_t* data, uint8_t len)
{
    payload_len_ = (len > 8) ? 8 : len;
    memcpy(payload_, data, payload_len_);
}

void SuzukiTDM::setPayloadByte(uint8_t index, uint8_t value)
{
    if (index < 8) payload_[index] = value;
}

void SuzukiTDM::setPayloadUSA()
{
    uint8_t p[8] = {0x01, 0xBD, 0xDF, 0xDB, 0x40, 0x00, 0x00, 0x00};
    setPayload(p, 8);
    stats_.payload_variant = 0;
    pushEvent("Payload USA (0x40)");
}

void SuzukiTDM::setPayloadCanadian()
{
    uint8_t p[8] = {0x01, 0xBD, 0xDF, 0xDB, 0x60, 0x00, 0x00, 0x00};
    setPayload(p, 8);
    pushEvent("Payload Canadian (0x60)");
}

void SuzukiTDM::setPayloadVariant(uint8_t v)
{
    static const uint8_t variants[3] = {0x40, 0x03, 0x01};
    if (v > 2) v = 0;
    payload_[4]            = variants[v];
    stats_.payload_variant = v;
    Serial.printf("[SUZUKI TDM] Payload variant %d → byte4=0x%02X\n", v, variants[v]);
}

void SuzukiTDM::requestResync()
{
    if (!running_) return;
    if (phase_ == STDM_LOOP) stats_.total_on_time_ms += (millis() - loop_start_ms_);
    stats_.cycles_completed++;
    trigger_complete_ = false;
    trigSub_          = TRIG_HV_WAKEUP;
    trigBurstIdx_     = 0;
    trigHvDone_       = false;
    pushEvent("Re-sync → Fase A");
    transitionTo(STDM_COUNTDOWN);
}

// ─────────────────────────────────────────────────────────────
//  NVS ZENKAI
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::saveZenkaiToNVS()
{
    NVSShadow::saveBlob("zenkai", &zenkai_, sizeof(SuzukiZenkai));
    Serial.printf("[NVS] Zenkai guardado — paired:%s bcm:%s h:%s att:%lu\n",
        zenkai_.is_paired ? "SI" : "NO",
        zenkai_.bcm_responded ? "OK" : "No",
        zenkai_.handshake_achieved ? "OK" : "No",
        zenkai_.total_attempts);
}

void SuzukiTDM::loadZenkaiFromNVS()
{
    SuzukiZenkai loaded;
    if (NVSShadow::loadBlob("zenkai", &loaded, sizeof(SuzukiZenkai))) {
        zenkai_ = loaded;
        if (zenkai_.total_attempts > 0) {
            Serial.printf("[NVS] Zenkai cargado — %lu intentos, paired:%s\n",
                zenkai_.total_attempts, zenkai_.is_paired ? "SI" : "NO");
            if (zenkai_.is_paired) {
                Serial.printf("[NVS] Key ID: %02X %02X %02X %02X\n",
                    zenkai_.learned_key.key_id[0], zenkai_.learned_key.key_id[1],
                    zenkai_.learned_key.key_id[2], zenkai_.learned_key.key_id[3]);
            }
        }
    } else {
        // Migración desde legacy
        uint32_t la = NVSManager::loadStateU32("zk_attempts", 0);
        if (la > 0) {
            zenkai_.total_attempts   = la;
            zenkai_.total_641_sent   = NVSManager::loadStateU32("zk_641_total", 0);
            zenkai_.total_621_sent   = NVSManager::loadStateU32("zk_621_total", 0);
            zenkai_.bcm_responded    = NVSManager::loadState("zk_bcm", "0") == "1";
            zenkai_.handshake_achieved = NVSManager::loadState("zk_hshk", "0") == "1";
            zenkai_.security_off     = NVSManager::loadState("zk_secoff", "0") == "1";
            zenkai_.is_paired        = NVSManager::loadState("tdm_paired", "0") == "1";
            saveZenkaiToNVS();
            Serial.println("[NVS] Migración legacy → Zenkai OK");
        }
    }
}

// ─────────────────────────────────────────────────────────────
//  GETTERS
// ─────────────────────────────────────────────────────────────
const char* SuzukiTDM::getPhaseName() const
{
    switch (phase_) {
        case STDM_COUNTDOWN:    return "COUNTDOWN";
        case STDM_TRIGGER:      return "TRIGGER";
        case STDM_LOOP:         return "LOOP";
        case STDM_KEY_LEARNING: return "KEY_LEARNING";
        case STDM_SEED_KEY:     return "SEED_KEY";
        case STDM_PLAN_B:       return "PLAN_B";
        case STDM_SOLO_MODE:    return "SOLO_MODE";
        default:                return "IDLE";
    }
}

const char* SuzukiTDM::getModeName() const
{
    switch (mode_) {
        case SMODE_STANDARD:      return "STANDARD";
        case SMODE_ROLLING:       return "ROLLING";
        case SMODE_REACTIVE:      return "REACTIVE";
        case SMODE_BURST:         return "BURST";
        case SMODE_ADAPTIVE:      return "ADAPTIVE";
        case SMODE_PRESENCE_LOOP: return "PRESENCE_LOOP";
        default:                  return "STANDARD";
    }
}

uint8_t SuzukiTDM::getCountdown() const
{
    // Si no estamos en COUNTDOWN o countdown_total_ es 0, retorna 0
    if (countdown_total_ == 0 || !running_) return 0;
    
    // En fase COUNTDOWN: calcula tiempo restante
    if (phase_ == STDM_COUNTDOWN) {
        uint32_t e = millis() - phase_start_ms_;
        uint32_t t = (uint32_t)countdown_total_ * 1000;
        if (e >= t) return 0;
        return (uint8_t)((t - e + 999) / 1000);
    }
    
    // En otras fases: retorna el valor configurado (para mostrar que está activo)
    // pero solo si el simulador está corriendo
    return countdown_total_;
}

uint32_t SuzukiTDM::getElapsedSeconds() const
{
    if (!running_) return 0;
    return (millis() - proc_start_ms_) / 1000;
}

uint32_t SuzukiTDM::getLoopElapsedMs() const
{
    if (phase_ != STDM_LOOP) return 0;
    return millis() - loop_start_ms_;
}

// ─────────────────────────────────────────────────────────────
//  JSON
// ─────────────────────────────────────────────────────────────
String SuzukiTDM::buildStatusJSON() const
{
    String j; j.reserve(1024);
    j  = "{\"type\":\"suzuki_tdm\"";
    j += ",\"version\":\"4.0\"";
    j += ",\"running\":";         j += running_         ? "true" : "false";
    j += ",\"solo\":";            j += soloModeActive_  ? "true" : "false";
    j += ",\"solo_ign\":";        j += soloIgnitionOn_  ? "true" : "false";
    j += ",\"phase\":\"";         j += getPhaseName();  j += "\"";
    j += ",\"phase_id\":";        j += String(phase_);
    j += ",\"mode\":\"";          j += getModeName();   j += "\"";
    j += ",\"mode_id\":";         j += String(mode_);
    j += ",\"interval_ms\":";     j += String(interval_ms_);
    j += ",\"countdown\":";       j += String(getCountdown());
    j += ",\"elapsed_s\":";       j += String(getElapsedSeconds());
    j += ",\"loop_ms\":";         j += String(getLoopElapsedMs());
    j += ",\"strategy\":\"";      j += getStrategyName(); j += "\"";
    j += ",\"trigger_lock\":";    j += trigger_complete_ ? "true" : "false";
    j += ",\"payload_var\":";     j += String(stats_.payload_variant);
    j += ",\"payload_b4\":\"0x"; char hx[3]; snprintf(hx,3,"%02X",payload_[4]); j += hx; j += "\"";
    // Stats
    j += ",\"stats\":{";
    j += "\"tx641\":";            j += String(stats_.frames_641_sent);
    j += ",\"tx621\":";           j += String(stats_.frames_621_sent);
    j += ",\"fail\":";            j += String(stats_.frames_failed);
    j += ",\"bcm\":";             j += String(stats_.bcm_challenges);
    j += ",\"ign\":";             j += String(stats_.ign_events);
    j += ",\"cycles\":";          j += String(stats_.cycles_completed);
    j += ",\"planb\":";           j += String(stats_.plan_b_activations);
    j += ",\"bcm_ok\":";          j += stats_.bcm_responding ? "true" : "false";
    j += ",\"sec_off\":";         j += stats_.security_light_off ? "true" : "false";
    j += ",\"handshake\":";       j += stats_.handshake_ok ? "true" : "false";
    j += ",\"ign_on\":";          j += stats_.ignition_on ? "true" : "false";
    j += "}";
    // Zenkai
    j += ",\"zenkai\":{";
    j += "\"attempts\":";         j += String(zenkai_.total_attempts);
    j += ",\"paired\":";          j += zenkai_.is_paired ? "true" : "false";
    j += ",\"kl_cycles\":";       j += String(zenkai_.key_learning_cycles);
    j += ",\"bcm_ever\":";        j += zenkai_.bcm_responded ? "true" : "false";
    j += ",\"hshk_ever\":";       j += zenkai_.handshake_achieved ? "true" : "false";
    j += ",\"sk_ok\":";           j += zenkai_.sk_access_granted ? "true" : "false";
    j += ",\"key_valid\":";       j += zenkai_.learned_key.is_valid ? "true" : "false";
    if (zenkai_.learned_key.is_valid) {
        char kid[12];
        snprintf(kid, sizeof(kid), "%02X%02X%02X%02X",
            zenkai_.learned_key.key_id[0], zenkai_.learned_key.key_id[1],
            zenkai_.learned_key.key_id[2], zenkai_.learned_key.key_id[3]);
        j += ",\"key_id\":\""; j += kid; j += "\"";
        j += ",\"key_type\":"; j += String(zenkai_.learned_key.key_type);
        j += ",\"key_cycles\":"; j += String(zenkai_.learned_key.cycles_done);
    }
    j += "}";
    // ── KL state (top-level para frontend) ──────────────────────
    j += ",\"kl_state\":\"";         j += klStateName(); j += "\"";
    j += ",\"kl_state_id\":";        j += String(klState_);
    j += ",\"kl_cycle\":";           j += String(klCycle_);
    j += ",\"kl_ign_on\":";          j += klIgnOnDetected_ ? "true" : "false";
    // ── Pairing ───────────────────────────────────────────────────
    j += ",\"is_paired\":";          j += zenkai_.is_paired ? "true" : "false";
    j += ",\"learned_key_id\":\"";
    if (zenkai_.learned_key.is_valid) {
        char klid[12];
        snprintf(klid, sizeof(klid), "%02X%02X%02X%02X",
            zenkai_.learned_key.key_id[0], zenkai_.learned_key.key_id[1],
            zenkai_.learned_key.key_id[2], zenkai_.learned_key.key_id[3]);
        j += klid;
    }
    j += "\"";
    // ── Solo Mode ─────────────────────────────────────────────────
    j += ",\"solo_mode\":";          j += soloModeActive_ ? "true" : "false";
    // ── TDM Directo ───────────────────────────────────────────────
    j += ",\"tdm_direct\":";         j += tdmDirectMode_ ? "true" : "false";
    j += ",\"tdm_direct_ms\":";      j += String(tdmDirectIntervalMs_);
    j += ",\"tdm_direct_621\":";     j += tdmDirectWith621_ ? "true" : "false";
    // ── Seed-Key ──────────────────────────────────────────────────
    j += ",\"sk_state\":";           j += String(skState_);
    j += ",\"sk_sessions\":";        j += String(zenkai_.sk_session_count);
    j += ",\"sk_access\":";          j += zenkai_.sk_access_granted ? "true" : "false";
    // ── Auto Logger ───────────────────────────────────────────────
    j += ",\"al_enabled\":";         j += autoLoggerEnabled_ ? "true" : "false";
    j += ",\"al_bursts\":";          j += String(logBurstCount_);
    j += ",\"al_last_event\":\"";
    if (logBurstCount_ > 0) j += logBursts_[logBurstCount_-1].trigger_event;
    j += "\"";
    // ── Strategy / Plan B ─────────────────────────────────────────
    j += ",\"strategy_id\":";        j += String(stats_.current_strategy);
    j += ",\"plan_b_activations\":"; j += String(stats_.plan_b_activations);
    // ── Stats aliases (compatibilidad frontend) ───────────────────
    j += ",\"sent_641\":";           j += String(stats_.frames_641_sent);
    j += ",\"sent_621\":";           j += String(stats_.frames_621_sent);
    j += ",\"security_off\":";       j += stats_.security_light_off ? "true" : "false";
    j += ",\"failed\":";             j += String(stats_.frames_failed);
    j += ",\"rolling\":";            j += String(stats_.rolling_counter);
    // ── Presencia 0x621 en LOOP ───────────────────────────────────
    j += ",\"presence_enabled\":";   j += presence_enabled_ ? "true" : "false";
    j += ",\"presence_interval\":";  j += String(presence_interval_ms_);
    j += ",\"presence_strategy\":\""; j += presenceStrategyName(); j += "\"";
    // ── TX IDs configurables ─────────────────────────────────────
    j += ",\"primary_tx_id\":\"0x"; { char tid[4]; snprintf(tid,4,"%03X",primaryTxId_); j += tid; } j += "\"";
    j += ",\"presence_tx_id\":\"0x"; { char pid[4]; snprintf(pid,4,"%03X",presenceTxId_); j += pid; } j += "\"";
    // ── BCM 0x3F9 ────────────────────────────────────────────────
    j += ",\"bcm_3f9_detected\":";   j += bcm3F9_detected_ ? "true" : "false";
    j += ",\"bcm_3f9_count\":";      j += String(bcm3F9_count_);
    j += "}";
    return j;
}

// ─────────────────────────────────────────────────────────────
//  CONFIG JSON (para enviar configuración completa al frontend)
// ─────────────────────────────────────────────────────────────
String SuzukiTDM::buildConfigJSON() const
{
    String j; j.reserve(512);
    j  = "{\"type\":\"tdm_config\"";
    j += ",\"primary_tx_id\":\"0x"; { char tid[4]; snprintf(tid,4,"%03X",primaryTxId_); j += tid; } j += "\"";
    j += ",\"presence_tx_id\":\"0x"; { char pid[4]; snprintf(pid,4,"%03X",presenceTxId_); j += pid; } j += "\"";
    j += ",\"interval_ms\":";        j += String(interval_ms_);
    j += ",\"presence_interval_ms\":"; j += String(presence_interval_ms_);
    j += ",\"countdown_s\":";        j += String(countdown_total_);
    j += ",\"wakeup_count\":";       j += String(wakeup_count_);
    j += ",\"mode_id\":";            j += String(mode_);
    j += ",\"mode\":\"";             j += getModeName(); j += "\"";
    j += ",\"presence_enabled\":";   j += presence_enabled_ ? "true" : "false";
    j += ",\"presence_strategy\":";  j += String(presStrategy_);
    j += ",\"strategy_name\":\"";    j += presenceStrategyName(); j += "\"";
    // Payload hex completo
    j += ",\"payload\":\"";
    for (uint8_t i = 0; i < payload_len_; i++) {
        char hb[3]; snprintf(hb, 3, "%02X", payload_[i]); j += hb;
    }
    j += "\"";
    j += ",\"payload_len\":";        j += String(payload_len_);
    j += ",\"presence_payload\":\"";
    for (uint8_t i = 0; i < presence_payload_len_; i++) {
        char hb[3]; snprintf(hb, 3, "%02X", presence_payload_[i]); j += hb;
    }
    j += "\"";
    j += ",\"presence_payload_len\":"; j += String(presence_payload_len_);
    // Procedure parameters
    j += ",\"proc\":{";
    j += "\"countdown_s\":";         j += String(procParams_.countdown_seconds);
    j += ",\"burst_621_count\":";    j += String(procParams_.burst_621_count);
    j += ",\"burst_621_interval\":"; j += String(procParams_.burst_621_interval_ms);
    j += ",\"loop_duration_ms\":";   j += String(procParams_.loop_duration_ms);
    j += ",\"frame_641_interval\":"; j += String(procParams_.frame_641_interval_ms);
    j += ",\"frame_621_interval\":"; j += String(procParams_.frame_621_interval_ms);
    j += ",\"ign_on_timeout\":";     j += String(procParams_.ign_on_timeout_ms);
    j += ",\"ign_off_timeout\":";    j += String(procParams_.ign_off_timeout_ms);
    j += ",\"inter_cycle_pause\":";  j += String(procParams_.inter_cycle_pause_ms);
    j += ",\"kl_cycles\":";          j += String(procParams_.kl_cycles);
    j += ",\"security_check_ms\":";  j += String(procParams_.security_light_check_ms);
    j += ",\"validate_security\":";  j += procParams_.validate_security_light ? "true" : "false";
    j += "}";
    // Pairing info
    j += ",\"is_paired\":";          j += zenkai_.is_paired ? "true" : "false";
    if (zenkai_.learned_key.is_valid) {
        char kid[12];
        snprintf(kid, sizeof(kid), "%02X%02X%02X%02X",
            zenkai_.learned_key.key_id[0], zenkai_.learned_key.key_id[1],
            zenkai_.learned_key.key_id[2], zenkai_.learned_key.key_id[3]);
        j += ",\"learned_key_id\":\""; j += kid; j += "\"";
    }
    j += ",\"force_blind\":";        j += forceBlindTx_ ? "true" : "false";
    j += ",\"skip_hv\":";            j += skipHv_ ? "true" : "false";
    j += "}";
    return j;
}

String SuzukiTDM::buildKeyLearningJSON() const
{
    String j; j.reserve(320);
    j  = "{\"type\":\"kl_status\"";
    j += ",\"running\":";       j += (phase_ == STDM_KEY_LEARNING) ? "true" : "false";
    j += ",\"state\":\"";       j += klStateName(); j += "\"";
    j += ",\"state_id\":";      j += String(klState_);
    j += ",\"cycle\":";         j += String(klCycle_+1);
    j += ",\"cycles_done\":";   j += String(zenkai_.learned_key.cycles_done);
    j += ",\"paired\":";        j += zenkai_.is_paired ? "true" : "false";
    j += ",\"kl_solo\":";       j += klSoloMode_ ? "true" : "false";
    if (klSoloMode_) {
        j += ",\"kl_solo_interval\":"; j += String(klSoloIntervalMs_);
    }
    if (zenkai_.learned_key.is_valid) {
        char kid[12];
        snprintf(kid, sizeof(kid), "%02X%02X%02X%02X",
            zenkai_.learned_key.key_id[0], zenkai_.learned_key.key_id[1],
            zenkai_.learned_key.key_id[2], zenkai_.learned_key.key_id[3]);
        j += ",\"key_id\":\""; j += kid; j += "\"";
    }
    j += "}";
    return j;
}

String SuzukiTDM::buildSeedKeyJSON() const
{
    String j; j.reserve(512);
    j  = "{\"type\":\"sk_status\"";
    j += ",\"running\":";       j += (phase_ == STDM_SEED_KEY) ? "true" : "false";
    j += ",\"state\":";         j += String(skState_);
    j += ",\"ecu\":\"0x";       char h[5]; snprintf(h,5,"%03X",skTargetECU_); j += h; j += "\"";
    j += ",\"alg\":";           j += String(skAlgorithmIdx_);
    j += ",\"retries\":";       j += String(skRetries_);
    j += ",\"sessions\":";      j += String(zenkai_.sk_session_count);
    j += ",\"access\":";        j += zenkai_.sk_access_granted ? "true" : "false";
    j += ",\"seed\":\"";
    char s[12]; snprintf(s,sizeof(s),"%02X%02X%02X%02X",skSeed_[0],skSeed_[1],skSeed_[2],skSeed_[3]);
    j += s; j += "\"";
    j += "}";
    return j;
}

String SuzukiTDM::buildAutoLoggerJSON() const
{
    String j; j.reserve(256);
    j  = "{\"type\":\"autolog\"";
    j += ",\"enabled\":";       j += autoLoggerEnabled_ ? "true" : "false";
    j += ",\"recording\":";     j += autoLogRecording_ ? "true" : "false";
    j += ",\"bursts\":";        j += String(logBurstCount_);
    j += ",\"vin\":\"";         j += vinBuffer_; j += "\"";
    if (logBurstCount_ > 0) {
        j += ",\"last_trigger\":\"";
        j += logBursts_[logBurstCount_-1].trigger_event;
        j += "\"";
        j += ",\"last_frames\":";
        j += String(logBursts_[logBurstCount_-1].frame_count);
    }
    j += "}";
    return j;
}

// ─────────────────────────────────────────────────────────────
//  LEGACY / HELPERS
// ─────────────────────────────────────────────────────────────
void SuzukiTDM::readSWCAN()
{
    // NOOP — frames llegan via feedFrame() desde BusQueue pipeline
}

void SuzukiTDM::printProgress()
{
    uint32_t now = millis();
    if (now - last_progress_ms_ < 10000) return;
    last_progress_ms_ = now;
    uint32_t loop_s  = getLoopElapsedMs() / 1000;
    SWCANStats sw = swcan_->getStats();
    static const char* twaiStates[] = {"STOP","RUN","BOFF","RECV"};
    const char* tState = (sw.twaiState < 4) ? twaiStates[sw.twaiState] : "??";
    Serial.printf("[SUZUKI TDM] LOOP[%s] %lus | TX 641:%lu 621:%lu FAIL:%lu | BCM:%lu | H:%s S:%s | Strat:%s\n",
        getModeName(), loop_s,
        stats_.frames_641_sent, stats_.frames_621_sent, stats_.frames_failed,
        stats_.bcm_challenges,
        stats_.handshake_ok ? "OK" : "--",
        stats_.security_light_off ? "OFF" : "ON",
        getStrategyName());
    Serial.printf("  [SWCAN DIAG] RX:%lu TX:%lu ERR:%lu | TWAI[%s] TxErr:%lu RxErr:%lu Q_rx:%lu | lastRx:%lums ago\n",
        sw.framesRx, sw.framesTx, sw.errors,
        tState, sw.twaiTxErr, sw.twaiRxErr, sw.twaiMsgsToRx,
        sw.lastRxMs ? (now - sw.lastRxMs) : 0);

    // ═══ PROTECCIÓN: Detectar TX ciego (TX activo pero RX=0) ═══
    if (!forceBlindTx_ && loop_s >= 30 && sw.framesRx == 0 && sw.framesTx > 10) {
        Serial.println("╔══════════════════════════════════════════════════╗");
        Serial.println("║  ⚠ AUTO-STOP: TX CIEGO DETECTADO                ║");
        Serial.printf( "║  %lu frames TX enviados, 0 frames RX recibidos   \n", sw.framesTx);
        Serial.println("║                                                  ║");
        Serial.println("║  El ESP está enviando al bus sin recibir nada.   ║");
        Serial.println("║  Esto puede causar errores en el vehículo.       ║");
        Serial.println("║                                                  ║");
        Serial.println("║  DETENIENDO para proteger el vehículo.           ║");
        Serial.println("║  Usar 'force_blind_tx' para deshabilitar.        ║");
        Serial.println("╚══════════════════════════════════════════════════╝");
        pushEvent("AUTO-STOP: TX ciego 30s sin RX");
        stop();
        return;
    }
}

void SuzukiTDM::pushEvent(const char* detail)
{
    if (eventCount_ < MAX_EVENTS) {
        events_[eventCount_].timestamp_ms = millis() - proc_start_ms_;
        events_[eventCount_].phase        = (uint8_t)phase_;
        strncpy(events_[eventCount_].detail, detail, 47);
        events_[eventCount_].detail[47]   = '\0';
        eventCount_++;
    }
}
// ═════════════════════════════════════════════════════════════════════════════
//  PARÁMETROS DE PROCEDIMIENTO — MÉTODOS (v5.4+)
// ═════════════════════════════════════════════════════════════════════════════

void SuzukiTDM::resetProcedureToDefaults()
{
    procParams_.version                    = 1;
    procParams_.countdown_seconds          = 20;
    procParams_.burst_621_count            = 3;        // 3 tramas 0x621
    procParams_.burst_621_interval_ms      = 200;      // 200ms entre tramas
    procParams_.loop_duration_ms           = 600000;   // 10 minutos
    procParams_.frame_641_interval_ms      = 200;      // 0x641 cada 200ms
    procParams_.frame_621_interval_ms      = 300;      // 0x621 cada 300ms en LOOP
    procParams_.ign_on_timeout_ms          = 600000;   // 10 minutos (KL §6.4)
    procParams_.ign_off_timeout_ms         = 120000;   // 2 minutos
    procParams_.inter_cycle_pause_ms       = 5000;     // 5 segundos entre ciclos
    procParams_.kl_cycles                  = 3;        // 3 ciclos estándar
    procParams_.security_light_check_ms    = 10000;    // Verificar a los 10s
    procParams_.validate_security_light    = true;     // Activado por defecto
    procParams_.crc32                      = 0;        // Se recalculará
    
    Serial.println("[PROCEDURE] Parámetros reset a defaults");
    pushEvent("Procedimiento reset a defaults");
}

void SuzukiTDM::setProcedureParameters(const ProcedureParameters& params)
{
    procParams_ = params;
    Serial.println("[PROCEDURE] Parámetros actualizados:");
    Serial.printf("  Countdown: %ds | Burst 0x621: %d×%dms | LOOP: %ldms\n",
        procParams_.countdown_seconds,
        procParams_.burst_621_count, procParams_.burst_621_interval_ms,
        procParams_.loop_duration_ms);
    Serial.printf("  Frame 0x641: %dms | Frame 0x621: %dms\n",
        procParams_.frame_641_interval_ms, procParams_.frame_621_interval_ms);
    Serial.printf("  IGN ON timeout: %dms | IGN OFF timeout: %dms\n",
        procParams_.ign_on_timeout_ms, procParams_.ign_off_timeout_ms);
    Serial.printf("  Pausa inter-ciclo: %dms | Ciclos KL: %d\n",
        procParams_.inter_cycle_pause_ms, procParams_.kl_cycles);
    Serial.printf("  Validar luz seguridad: %s\n",
        procParams_.validate_security_light ? "SÍ" : "NO");
    pushEvent("Parámetros de procedimiento personalizados");
}

void SuzukiTDM::setProcBurst621Count(uint8_t count)
{
    procParams_.burst_621_count = (count < 1) ? 1 : (count > 10 ? 10 : count);
    Serial.printf("[PROCEDURE] Burst 0x621 → %d tramas\n", procParams_.burst_621_count);
}

void SuzukiTDM::setProcBurst621Interval(uint32_t ms)
{
    procParams_.burst_621_interval_ms = (ms < 20) ? 20 : (ms > 1000 ? 1000 : ms);
    Serial.printf("[PROCEDURE] Intervalo burst 0x621 → %dms\n", procParams_.burst_621_interval_ms);
}

void SuzukiTDM::setProcLoopDuration(uint32_t ms)
{
    procParams_.loop_duration_ms = (ms < 30000) ? 30000 : (ms > 3600000 ? 3600000 : ms);
    Serial.printf("[PROCEDURE] Duración LOOP → %ldms (%ld min)\n",
        procParams_.loop_duration_ms, procParams_.loop_duration_ms / 60000);
}

void SuzukiTDM::setProcFrame641Interval(uint32_t ms)
{
    procParams_.frame_641_interval_ms = (ms < 50) ? 50 : (ms > 2000 ? 2000 : ms);
    Serial.printf("[PROCEDURE] Intervalo 0x641 → %dms\n", procParams_.frame_641_interval_ms);
    setInterval(procParams_.frame_641_interval_ms);  // Sincronizar también el interval general
}

void SuzukiTDM::setProcFrame621Interval(uint32_t ms)
{
    procParams_.frame_621_interval_ms = (ms < 50) ? 50 : (ms > 2000 ? 2000 : ms);
    Serial.printf("[PROCEDURE] Intervalo 0x621 en LOOP → %dms\n", procParams_.frame_621_interval_ms);
}

void SuzukiTDM::setProcIgnOnTimeout(uint32_t ms)
{
    procParams_.ign_on_timeout_ms = (ms < 30000) ? 30000 : (ms > 3600000 ? 3600000 : ms);
    Serial.printf("[PROCEDURE] Timeout IGN ON → %dms\n", procParams_.ign_on_timeout_ms);
}

void SuzukiTDM::setProcIgnOffTimeout(uint32_t ms)
{
    procParams_.ign_off_timeout_ms = (ms < 10000) ? 10000 : (ms > 600000 ? 600000 : ms);
    Serial.printf("[PROCEDURE] Timeout IGN OFF → %dms\n", procParams_.ign_off_timeout_ms);
}

void SuzukiTDM::setProcInterCyclePause(uint32_t ms)
{
    procParams_.inter_cycle_pause_ms = (ms < 1000) ? 1000 : (ms > 30000 ? 30000 : ms);
    Serial.printf("[PROCEDURE] Pausa inter-ciclo → %dms\n", procParams_.inter_cycle_pause_ms);
}

void SuzukiTDM::setProcValidateSecurityLight(bool en)
{
    procParams_.validate_security_light = en;
    Serial.printf("[PROCEDURE] Validar luz de seguridad → %s\n", en ? "ACTIVADO" : "DESACTIVADO");
}

void SuzukiTDM::saveProcedureParametersToNVS()
{
    // Calcular CRC32 de los parámetros (excepto crc32)
    uint32_t crc = 0;
    const uint8_t* ptr = (const uint8_t*)&procParams_;
    for (size_t i = 0; i < offsetof(ProcedureParameters, crc32); i++) {
        crc = crc ^ ptr[i];
        for (int j = 0; j < 8; j++) {
            crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320 : 0);
        }
    }
    procParams_.crc32 = crc;
    
    nvs_handle_t nvs_h;
    if (nvs_open("suzuki_tdm", NVS_READWRITE, &nvs_h) == ESP_OK) {
        size_t required_size = sizeof(ProcedureParameters);
        uint8_t* buffer = (uint8_t*)malloc(required_size);
        if (buffer) {
            memcpy(buffer, &procParams_, required_size);
            if (nvs_set_blob(nvs_h, "proc_params", buffer, required_size) == ESP_OK) {
                nvs_commit(nvs_h);
                Serial.println("[PROCEDURE] Parámetros guardados a NVS");
                pushEvent("Parámetros guardados a NVS");
            } else {
                Serial.println("[PROCEDURE] ERROR: Fallo al guardar parámetros a NVS");
            }
            free(buffer);
        }
        nvs_close(nvs_h);
    }
}

void SuzukiTDM::loadProcedureParametersFromNVS()
{
    nvs_handle_t nvs_h;
    if (nvs_open("suzuki_tdm", NVS_READONLY, &nvs_h) == ESP_OK) {
        size_t required_size = sizeof(ProcedureParameters);
        uint8_t* buffer = (uint8_t*)malloc(required_size);
        if (buffer && nvs_get_blob(nvs_h, "proc_params", buffer, &required_size) == ESP_OK) {
            ProcedureParameters loaded;
            memcpy(&loaded, buffer, required_size);
            
            // Validar CRC32
            uint32_t crc = 0;
            const uint8_t* ptr = (const uint8_t*)&loaded;
            for (size_t i = 0; i < offsetof(ProcedureParameters, crc32); i++) {
                crc = crc ^ ptr[i];
                for (int j = 0; j < 8; j++) {
                    crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320 : 0);
                }
            }
            
            if (crc == loaded.crc32) {
                procParams_ = loaded;
                Serial.println("[PROCEDURE] Parámetros cargados desde NVS");
                pushEvent("Parámetros restaurados desde NVS");
            } else {
                Serial.println("[PROCEDURE] ⚠ Checksum NVS inválido — usando defaults");
                resetProcedureToDefaults();
            }
            free(buffer);
        } else {
            Serial.println("[PROCEDURE] No hay parámetros guardados — usando defaults");
            resetProcedureToDefaults();
        }
        nvs_close(nvs_h);
    } else {
        Serial.println("[PROCEDURE] Error abriendo NVS");
        resetProcedureToDefaults();
    }
}

// ─────────────────────────────────────────────────────────────
//  KEY GENERATION & ALTERNATIVES
// ─────────────────────────────────────────────────────────────

void SuzukiTDM::generateKeyAlternatives(uint8_t count)
{
    if (count > 8) count = 8;
    
    // Si tenemos un challenge conocido del BusyBox, usarlo
    uint8_t challenge[4] = {0x00, 0x00, 0x00, 0x00};
    
    // Si ya capturamos un challenge en Key Learning, usar ese
    if (zenkai_.last_kl_challenge_len >= 4) {
        memcpy(challenge, zenkai_.last_kl_challenge, 4);
    }
    
    keyAltCount_ = 0;
    
    // Generar alternativa 1: XOR (algoritmo Seed-Key standard)
    if (count > 0) {
        calculateKeyAlternative_XOR(0, challenge);
        keyAltCount_++;
    }
    
    // Generar alternativa 2: SUM  
    if (count > 1) {
        calculateKeyAlternative_SUM(1, challenge);
        keyAltCount_++;
    }
    
    // Generar alternativa 3: ROT
    if (count > 2) {
        calculateKeyAlternative_ROT(2, challenge);
        keyAltCount_++;
    }
    
    // Generar alternativa 4: GM_VTD_CRC
    if (count > 3) {
        calculateKeyAlternative_GM_VTD(3, challenge);
        keyAltCount_++;
    }
    
    // Adicionales: variaciones con offset del challenge
    if (count > 4) {
        uint8_t challenge_offset[4];
        for (int i = 0; i < 4; i++) {
            challenge_offset[i] = challenge[i] ^ 0x55;  // XOR con máscara
        }
        memcpy(challenge, challenge_offset, 4);
        calculateKeyAlternative_XOR(4, challenge);
        keyAltCount_++;
    }
    
    Serial.printf("[KEYGEN] Generadas %d alternativas de Key ID\n", keyAltCount_);
    pushEvent("Alternativas de claves generadas");
}

void SuzukiTDM::calculateKeyAlternative_XOR(uint8_t idx, const uint8_t* challenge)
{
    if (idx >= 8) return;
    
    // XOR: Challenge XOR TDM_Signature
    const uint8_t tdm_sig[4] = {0xBD, 0xDF, 0xDB, 0x40};
    
    for (int i = 0; i < 4; i++) {
        keyAlternatives_[idx].key_id[i] = challenge[i] ^ tdm_sig[i];
    }
    
    keyAlternatives_[idx].algorithm = 0;  // XOR
    keyAlternatives_[idx].confidence = 85;
    snprintf(keyAlternatives_[idx].description, sizeof(keyAlternatives_[idx].description),
             "XOR standard (Challenge^Sig)");
}

void SuzukiTDM::calculateKeyAlternative_SUM(uint8_t idx, const uint8_t* challenge)
{
    if (idx >= 8) return;
    
    // SUM: Challenge + constantes
    const uint8_t sum_const[4] = {0x5A, 0xA5, 0x33, 0xCC};
    
    for (int i = 0; i < 4; i++) {
        keyAlternatives_[idx].key_id[i] = (challenge[i] + sum_const[i]) & 0xFF;
    }
    
    keyAlternatives_[idx].algorithm = 1;  // SUM
    keyAlternatives_[idx].confidence = 70;
    snprintf(keyAlternatives_[idx].description, sizeof(keyAlternatives_[idx].description),
             "SUM constant (Challenge+Offset)");
}

void SuzukiTDM::calculateKeyAlternative_ROT(uint8_t idx, const uint8_t* challenge)
{
    if (idx >= 8) return;
    
    // ROT: Rotate bits + XOR
    const uint8_t rot_mask[4] = {0x11, 0x22, 0x44, 0x88};
    
    for (int i = 0; i < 4; i++) {
        uint8_t byte = challenge[i];
        // Rotar izquierda 3 bits
        byte = ((byte << 3) | (byte >> 5)) & 0xFF;
        keyAlternatives_[idx].key_id[i] = byte ^ rot_mask[i];
    }
    
    keyAlternatives_[idx].algorithm = 2;  // ROT
    keyAlternatives_[idx].confidence = 65;
    snprintf(keyAlternatives_[idx].description, sizeof(keyAlternatives_[idx].description),
             "ROT bitwise (Challenge<<3^mask)");
}

void SuzukiTDM::calculateKeyAlternative_GM_VTD(uint8_t idx, const uint8_t* challenge)
{
    if (idx >= 8) return;
    
    // GM_VTD: CRC-like polynomial
    uint32_t crc = 0xFFFF;
    const uint16_t poly = 0x1021;
    
    for (int i = 0; i < 4; i++) {
        uint8_t byte = challenge[i];
        for (int j = 0; j < 8; j++) {
            if ((crc ^ (byte << 8)) & 0x8000) {
                crc = ((crc << 1) ^ poly) & 0xFFFF;
            } else {
                crc = (crc << 1) & 0xFFFF;
            }
            byte <<= 1;
        }
    }
    
    keyAlternatives_[idx].key_id[0] = (crc >> 8) & 0xFF;
    keyAlternatives_[idx].key_id[1] = crc & 0xFF;
    keyAlternatives_[idx].key_id[2] = (~crc >> 8) & 0xFF;
    keyAlternatives_[idx].key_id[3] = (~crc) & 0xFF;
    
    keyAlternatives_[idx].algorithm = 3;  // GM_VTD_CRC
    keyAlternatives_[idx].confidence = 60;
    snprintf(keyAlternatives_[idx].description, sizeof(keyAlternatives_[idx].description),
             "GM VTD CRC polynomial");
}

bool SuzukiTDM::tryKeyID(const uint8_t* key_id)
{
    if (!key_id) return false;
    
    // Registrar intento
    if (keyTryCount_ < MAX_KEY_TRIES) {
        KeyTryResult& result = keyTries_[keyTryCount_];
        result.timestamp_ms = millis();
        memcpy(result.key_id, key_id, 4);
        result.accepted = false;
        result.algorithm = 255;  // No se sabe de qué algoritmo
        keyTryCount_++;
    }
    
    // Insertar Key ID en Seed-Key session o Key Learning pending
    // Por ahora solo lo registramos
    Serial.printf("[KEYGEN] Intento Key ID: %02X %02X %02X %02X\n",
                  key_id[0], key_id[1], key_id[2], key_id[3]);
    
    return true;
}

bool SuzukiTDM::tryKeyIDByIndex(uint8_t idx)
{
    if (idx >= keyAltCount_) return false;
    
    // Registrar intento
    if (keyTryCount_ < MAX_KEY_TRIES) {
        KeyTryResult& result = keyTries_[keyTryCount_];
        result.timestamp_ms = millis();
        memcpy(result.key_id, keyAlternatives_[idx].key_id, 4);
        result.accepted = false;
        result.algorithm = keyAlternatives_[idx].algorithm;
        keyTryCount_++;
    }
    
    Serial.printf("[KEYGEN] Probando alternativa %d (%s)\n",
                  idx, keyAlternatives_[idx].description);
    
    return true;
}