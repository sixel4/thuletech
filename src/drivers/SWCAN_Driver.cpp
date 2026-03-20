/*
 * SWCAN_Driver.cpp — TJA1054T SWCAN via ESP32-S3 TWAI Controller
 * ThuleTech HackTools v5.3
 *
 * ═══ ARQUITECTURA CORREGIDA ═══
 * El TJA1054T es un TRANSCEIVER CAN cuyas líneas TXD/RXD llevan
 * señales CAN a nivel de bit (NRZ, bit stuffing, CRC, ACK).
 * NO son UART. Requiere un controlador CAN en el MCU.
 *
 * Usamos el TWAI (Two-Wire Automotive Interface) nativo del ESP32-S3
 * con soporte DUAL-SPEED:
 *   33.3 kbps — GMLAN low-speed / SWCAN (default)
 *   83.3 kbps — GM high-speed SWCAN (fallback)
 *
 * ═══ HAL ABSTRACTION ═══
 * Todos los pines GPIO se leen de SWCANPins struct.
 * No hay #define hardcoded en el driver — todo configurable.
 *
 * Control del transceiver (Datasheet TJA1054T Table 5, NXP Rev.4):
 *   Normal:        STB=HIGH, EN=HIGH (11) → TX + RX completo (CANH + CANL activos)
 *   Power-on STB:  STB=HIGH, EN=LOW  (10) → Leer VBAT power-on flag
 *   Goto-sleep:    STB=LOW,  EN=HIGH (01) → Transición a sleep (INH→Hi-Z)
 *   Standby/Sleep: STB=LOW,  EN=LOW  (00) → Bajo consumo (wake-up vía bus/WAKE)
 */

#include "SWCAN_Driver.h"  // FIX v5.2: path local (movido a drivers/)
#include "GPIO_CONFIGURATION.h"  // Para leer modos experimentales SWCAN_RX_MODE_*
#include "driver/twai.h"
#include "esp_rom_gpio.h"
#include "soc/gpio_sig_map.h"
#include "soc/twai_struct.h"       // FIX WDT: acceso directo a registros HW del TWAI

// ═══ FIX WDT v2: Atomic IER write — disable ALL error interrupts ═══
// Las escrituras individuales de bitfields (beie=0, eie=0…) generan
// ciclos read-modify-write sobre registros volátiles del periférico,
// lo cual es NO ATÓMICO y poco fiable con ISRs concurrentes.
// Resultado comprobado: e867909 (867K bus errors) en 30s ≡ BEI sigue
// disparando a pesar de los bitfield writes anteriores.
//
// Solución: escribir el registro IER completo con un solo store de 32 bits.
// Los registros TWAI del ESP32-S3 son de 8 bits mapeados al LSB de
// cada palabra de 32 bits. Solo bits [7:0] son significativos:
//   bit 0 = RIE  (Receive Interrupt Enable)
//   bit 1 = TIE  (Transmit Interrupt Enable)
//   bit 2 = EIE  (Error Warning)       ← desactivar
//   bit 3 = DOIE (Data Overrun)        ← MANTENER ACTIVO
//       Sin DOIE, cuando el FIFO RX (64B) se desborda, el flag de
//       Data Overrun queda puesto y la ISR nunca lo limpia → RX muerto.
//   bit 4 = reservado
//   bit 5 = EPIE (Error Passive)       ← desactivar
//   bit 6 = ALIE (Arbitration Lost)    ← desactivar
//   bit 7 = BEIE (Bus Error)           ← desactivar (~33K/s en SW)
//
// LISTEN_ONLY: val=0x09 (RIE + DOIE)
// NO_ACK (TX): val=0x0B (RIE + TIE + DOIE)
static void maskTwaiErrorInterrupts(bool txMode = false) {
    uint32_t ier = txMode ? 0x0Bu : 0x09u;
    TWAI.interrupt_enable_reg.val = ier;           // Atomic 32-bit store
    uint32_t readback = TWAI.interrupt_enable_reg.val;
    if ((readback & 0xFF) != ier) {
        Serial.printf("[SWCAN] ⚠ IER write FAILED: wrote 0x%02X, readback 0x%02X\n",
                      ier, readback & 0xFF);
    }
}
#include "soc/io_mux_reg.h"
#include "soc/gpio_periph.h"

// ═══════════════════════════════════════════════════════════════
//  CONSTRUCTORS — HAL pin config
// ═══════════════════════════════════════════════════════════════

SWCANDriver::SWCANDriver() {
    // Default pins from GPIO_CONFIGURATION.h via SWCANPins defaults
}

SWCANDriver::SWCANDriver(const SWCANPins& pins) : pins_(pins) {}

// ═══════════════════════════════════════════════════════════════
//  CONFIGURE PINS — HAL abstraction
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::configurePins() {
    // ═══ CRITICAL FIX: TXD HIGH PRIMERO — prevenir TXD dominant timeout ═══
    // Si GPIO17 está LOW >1.5ms cuando TJA1054T entra a Normal mode →
    // TXD dominant timeout → ERR latch → transmisor DESHABILITADO →
    // echo test falla → TX no sale a CANH → RX=0 (ECU nunca responde)
    // Ref: TJA1054T datasheet Section 7.1.4 (TXD dominant clamping)
    pinMode(pins_.tx, OUTPUT);
    digitalWrite(pins_.tx, HIGH);     // TXD = recesivo ANTES de Normal mode

    pinMode(pins_.stb, OUTPUT);
    pinMode(pins_.en, OUTPUT);
    pinMode(pins_.wake, OUTPUT);
    pinMode(pins_.err, INPUT_PULLUP);  // ERR es open-drain, active LOW

    // ═══ TJA1054T Power-on Reset Sequence (Datasheet Table 5 + Section 8.3.6) ═══
    // Modos: Normal=STB:HIGH+EN:HIGH(11), Goto-sleep=STB:LOW+EN:HIGH(01),
    //        Sleep=STB:LOW+EN:LOW(00), Power-on STB=STB:HIGH+EN:LOW(10)
    // Secuencia: Goto-sleep(01) → Sleep(00) → Normal(11)
    digitalWrite(pins_.wake, HIGH);   // WAKE=HIGH → inactivo (active LOW)

    // Paso 1: Goto-sleep command (STB=LOW, EN=HIGH) — transición a sleep
    digitalWrite(pins_.stb, LOW);
    digitalWrite(pins_.en, HIGH);
    delay(55);                        // >50μs th(sleep) max según datasheet

    // Paso 2: Sleep completo (STB=LOW, EN=LOW) — full power-down reset
    digitalWrite(pins_.en, LOW);
    delay(100);                       // 100ms en Sleep para reset completo

    // Reforzar TXD HIGH justo antes de Normal (prevenir glitch post-sleep)
    digitalWrite(pins_.tx, HIGH);

    // Paso 3: Normal mode (STB=HIGH, EN=HIGH) — AMBOS HIGH para operación
    digitalWrite(pins_.stb, HIGH);    // STB=HIGH
    digitalWrite(pins_.en, HIGH);     // EN=HIGH → Normal operating mode (11)
    delay(150);                       // 150ms estabilización post-sleep

    // Verificar TXD sigue HIGH
    digitalWrite(pins_.tx, HIGH);
    delay(20);

    bool errAfterReset = !digitalRead(pins_.err);
    Serial.printf("[SWCAN] TJA1054T reset: STB cycle done, ERR=%s\n",
        errAfterReset ? "LOW (ACTIVO — verificar TXD timing)" : "HIGH (LIMPIO ✓)");
}

// ═══════════════════════════════════════════════════════════════
//  FORCE UNINSTALL — Desinstala TWAI desde CUALQUIER estado
//  El problema: twai_driver_uninstall() requiere STOPPED state.
//  twai_stop() solo funciona desde RUNNING.
//  Si estamos en BUS_OFF/RECOVERING, twai_stop() falla y
//  twai_driver_uninstall() también → driver queda zombie.
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::forceUninstallTWAI() {
    if (!driverInstalled_) return;

    // 1) Intentar stop directo (funciona si RUNNING)
    esp_err_t e = twai_stop();
    if (e == ESP_OK) {
        twai_driver_uninstall();
        driverInstalled_ = false;
        // FIX: twai_driver_uninstall llama gpio_reset_pin → GPIO17 floating
        // Si queda LOW → TXD dominant timeout en próximo configurePins
        gpio_set_level((gpio_num_t)pins_.tx, 1);
        esp_rom_gpio_connect_out_signal(pins_.tx, SIG_GPIO_OUT_IDX, false, false);
        gpio_set_direction((gpio_num_t)pins_.tx, GPIO_MODE_INPUT_OUTPUT);
        gpio_set_level((gpio_num_t)pins_.tx, 1);
        return;
    }

    // 2) Si stop falló, probablemente BUS_OFF o RECOVERING
    //    Intentar recovery → esperar → stop → uninstall
    twai_status_info_t info;
    if (twai_get_status_info(&info) == ESP_OK) {
        if (info.state == TWAI_STATE_BUS_OFF) {
            switchRxToLoopback();  // recovery necesita bits recesivos
            twai_initiate_recovery();
        }
        // Esperar hasta 300ms para que recovery complete
        if (info.state == TWAI_STATE_BUS_OFF || info.state == TWAI_STATE_RECOVERING) {
            for (int i = 0; i < 30; i++) {
                vTaskDelay(pdMS_TO_TICKS(10));
                uint32_t alerts = 0;
                twai_read_alerts(&alerts, 0);
                if (alerts & TWAI_ALERT_BUS_RECOVERED) break;
                twai_status_info_t chk;
                if (twai_get_status_info(&chk) == ESP_OK) {
                    if (chk.state == TWAI_STATE_STOPPED || chk.state == TWAI_STATE_RUNNING) break;
                }
            }
            // Intentar stop de nuevo
            twai_stop();
        }
    }

    // 3) Intentar uninstall (puede funcionar ahora)
    e = twai_driver_uninstall();
    if (e != ESP_OK) {
        Serial.printf("[SWCAN] forceUninstall: uninstall falló (%s) — forzando flag\n",
                      esp_err_to_name(e));
    }
    driverInstalled_ = false;

    // FIX: Forzar GPIO17 HIGH post-uninstall
    gpio_set_level((gpio_num_t)pins_.tx, 1);
    esp_rom_gpio_connect_out_signal(pins_.tx, SIG_GPIO_OUT_IDX, false, false);
    gpio_set_direction((gpio_num_t)pins_.tx, GPIO_MODE_INPUT_OUTPUT);
    gpio_set_level((gpio_num_t)pins_.tx, 1);
}

// ═══════════════════════════════════════════════════════════════
//  INSTALL TWAI — Configurable speed
// ═══════════════════════════════════════════════════════════════

bool SWCANDriver::installTWAI(SWCANSpeed speed) {
    // Si ya estaba instalado, limpiar robustamente
    if (driverInstalled_) {
        forceUninstallTWAI();
    }

    // ═══ Pre-check: nivel de RX (solo INFORMATIVO) ═══
    gpio_set_direction((gpio_num_t)pins_.rx, GPIO_MODE_INPUT);
    gpio_set_pull_mode((gpio_num_t)pins_.rx, GPIO_PULLUP_ONLY);
    delay(150);  // 150ms — TJA1054T necesita estabilizar RXD tras Sleep→Normal
    int rxLevel = gpio_get_level((gpio_num_t)pins_.rx);
    // NOTA: rxStuckLow_ es INFORMATIVO, NO determina el modo de arranque.
    // Siempre arrancamos con RX REAL. El multímetro confirmó 3V en GPIO16
    // pero el TJA1054T puede tardar >150ms en estabilizar RXD al boot.
    rxStuckLow_ = (rxLevel == 0);
    txLoopback_ = false;

    Serial.printf("[SWCAN] RX GPIO%d nivel=%s (pre-check informativo)\n", pins_.rx, rxLevel ? "HIGH ✓" : "LOW ✗");
    Serial.println("[SWCAN] → Modo: RX REAL forzado (SIEMPRE escuchar bus)");

    // ═══ CONFIGURACIÓN TWAI EXPERIMENTAL para SWCAN RX ═══
    // Descomentar en GPIO_CONFIGURATION.h para cambiar modo:
    //   SWCAN_RX_MODE_LISTEN_ONLY    → Ultra-permisivo (no ACK, no TX, tolerante)
    //   SWCAN_RX_MODE_RELAXED_TIMING → Timing más tolerante (triple sampling)
    //   (ninguno)                    → Modo original NO_ACK

    #ifdef SWCAN_RX_MODE_LISTEN_ONLY
        // MODO 1: LISTEN_ONLY — Solo escucha, no transmite ACK, máxima tolerancia
        twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
            (gpio_num_t)pins_.tx,
            (gpio_num_t)pins_.rx,
            TWAI_MODE_LISTEN_ONLY  // ← Ultra-permisivo: no ACK, no bus-off recovery
        );
        g_config.rx_queue_len = 128;  // ← Cola grande para no perder frames
        g_config.tx_queue_len = 8;    // ← TX reducida (LISTEN_ONLY no transmite)
        g_config.alerts_enabled = 0;   // ← Deshabilitar TODAS las alertas
        Serial.println("[SWCAN] ⚠️  CONFIG: LISTEN_ONLY mode (ultra-permisivo)");
        Serial.println("[SWCAN] ⚠️  ADVERTENCIA: TX deshabilitado — solo recepción");
        Serial.println("[SWCAN] ⚠️  TDM y Key Learning NO funcionarán en este modo");
    #else
        // MODO 2 y 3: LISTEN_ONLY como default (no acumula TEC de bus traffic)
        // Para TX se cambia dinámicamente a NO_ACK vía switchToTxMode()
        twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
            (gpio_num_t)pins_.tx,
            (gpio_num_t)pins_.rx,
            TWAI_MODE_LISTEN_ONLY  // ← No transmite error frames → TEC=0 siempre
        );
        g_config.rx_queue_len = 64;
        g_config.tx_queue_len = 32;
        // FIX WDT: Solo BUS_OFF/RECOVERED. ERR_PASS y ABOVE_ERR_WARN
        // disparaban ISR ~33K/s en single-wire (sin CANL) → WDT crash
        g_config.alerts_enabled = TWAI_ALERT_BUS_OFF |
                                  TWAI_ALERT_BUS_RECOVERED;
        Serial.println("[SWCAN] CONFIG: LISTEN_ONLY mode (default — TX via switchToTxMode)");
    #endif

    // Timing config según velocidad y modo experimental
    // APB_CLK = 80 MHz, (1+TSEG1+TSEG2)=20, Sample point = 80%
    twai_timing_config_t t_config;

    #ifdef SWCAN_RX_MODE_RELAXED_TIMING
        // MODO RELAXED: Triple sampling + SJW aumentado para mayor tolerancia
        if (speed == SWCAN_83K) {
            // 83333 bps: BRP=48, (1+15+4)=20, triple sample ON
            t_config = {
                .brp = 48,
                .tseg_1 = 15,
                .tseg_2 = 4,
                .sjw = 4,              // ← SJW máximo (era 3)
                .triple_sampling = true // ← Triple sampling (era false)
            };
        } else {
            // 33333 bps: BRP=120, (1+15+4)=20, triple sample ON
            t_config = {
                .brp = 120,
                .tseg_1 = 15,
                .tseg_2 = 4,
                .sjw = 4,              // ← SJW máximo
                .triple_sampling = true // ← Triple sampling
            };
        }
        Serial.println("[SWCAN] TIMING: Relaxed (triple sampling + SJW=4)");
    #else
        // MODO ESTÁNDAR: Triple sampling habilitado para GMLAN SWCAN
        // TJA1054T tPD(L)=1.5μs max, tPD(H)=1.9μs max (C1=1nF, Table 9)
        // Single-wire bus es más susceptible a ruido → triple sampling mejora recepción
        if (speed == SWCAN_83K) {
            // 83333 bps: BRP=48, (1+15+4)=20 → 80M/(48×20) = 83333
            // TQ=0.6μs, bit=12μs, sample@TQ16=9.6μs, TJA1054T prop<2μs → OK
            t_config = {
                .brp = 48,
                .tseg_1 = 15,
                .tseg_2 = 4,
                .sjw = 3,
                .triple_sampling = true   // GMLAN SWCAN: ruido alto en single-wire
            };
        } else {
            // 33333 bps: BRP=120, (1+15+4)=20 → 80M/(120×20) = 33333
            // TQ=1.5μs, bit=30μs, sample@TQ16=24μs, TJA1054T prop<2μs → OK
            t_config = {
                .brp = 120,
                .tseg_1 = 15,
                .tseg_2 = 4,
                .sjw = 3,
                .triple_sampling = true   // GMLAN SWCAN: ruido alto en single-wire
            };
        }
        Serial.println("[SWCAN] TIMING: GMLAN optimizado (triple sampling + SJW=3)");
    #endif

    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    // Instalar
    esp_err_t err = twai_driver_install(&g_config, &t_config, &f_config);
    if (err != ESP_OK) {
        Serial.printf("[SWCAN] ERROR: TWAI install: %s (0x%X)\n",
                      esp_err_to_name(err), err);
        return false;
    }
    driverInstalled_ = true;

    // ═══════════════════════════════════════════════════════════════
    //  ANTI-GLITCH: Prevenir TXD dominant timeout en TJA1054T
    //
    //  twai_driver_install() conecta GPIO17 a la señal interna TWAI_TX.
    //  En estado STOPPED, esa señal puede tener un glitch LOW (dominant)
    //  que dura >1.5ms → TXD dominant timeout → ERR activo → TX deshabilitado.
    //
    //  Fix: Desconectar GPIO17 de TWAI inmediatamente, forzar HIGH,
    //  limpiar ERR con ciclo Sleep→Normal, y reconectar SOLO cuando
    //  TWAI esté RUNNING (su TX idle = recessive/HIGH).
    // ═══════════════════════════════════════════════════════════════

    // 1. Desconectar GPIO17 de TWAI TX → GPIO regular forzado HIGH
    esp_rom_gpio_connect_out_signal(pins_.tx, SIG_GPIO_OUT_IDX, false, false);
    gpio_set_direction((gpio_num_t)pins_.tx, GPIO_MODE_INPUT_OUTPUT);
    gpio_set_level((gpio_num_t)pins_.tx, 1);  // TXD = HIGH (recessive)

    // 2. Ciclo Sleep→Normal para limpiar cualquier TXD dominant timeout
    bool errPreClear = !digitalRead(pins_.err);
    if (errPreClear) {
        Serial.println("[SWCAN] TJA1054T ERR activo post-install — limpiando...");
    }
    // Goto-sleep (STB=LOW, EN=HIGH)
    digitalWrite(pins_.stb, LOW);
    digitalWrite(pins_.en, HIGH);
    delay(10);
    // Full sleep (STB=LOW, EN=LOW) — limpia error latch
    digitalWrite(pins_.en, LOW);
    delay(150);
    // Asegurar TXD HIGH durante transición
    gpio_set_level((gpio_num_t)pins_.tx, 1);
    // Normal mode (STB=HIGH, EN=HIGH)
    digitalWrite(pins_.stb, HIGH);
    digitalWrite(pins_.en, HIGH);
    delay(200);

    bool errAfterSleep = !digitalRead(pins_.err);
    Serial.printf("[SWCAN] ERR post-Sleep (GPIO%d=HIGH forzado): %s\n",
        pins_.tx, errAfterSleep ? "ACTIVO ✗" : "LIMPIO ✓");

    // 3. Arrancar TWAI (GPIO17 aún desconectado — no afecta bus físico)
    err = twai_start();
    if (err != ESP_OK) {
        Serial.printf("[SWCAN] ERROR: TWAI start: %s (0x%X)\n",
                      esp_err_to_name(err), err);
        twai_driver_uninstall();
        driverInstalled_ = false;
        return false;
    }
    speed_ = speed;

    // FIX WDT v2: Atomic IER write — solo RIE, sin errores
    maskTwaiErrorInterrupts(false);  // txMode=false → IER=0x01 (solo RIE)

    // TWAI running — pero NO reconectamos GPIO17 a TWAI TX
    delay(5);

    // 4. FIX: Mantener GPIO17 desconectado de TWAI TX en LISTEN_ONLY
    //    TWAI LISTEN_ONLY fuerza TXD=LOW (bug confirmado 2026-03-02)
    //    → TJA1054T transmite dominante → su propio RXD=LOW
    disconnectTxPin();
    Serial.println("[SWCAN] FIX: GPIO17 desconectado de TWAI TX → forzado HIGH (recesivo)");

    // 5. Verificar ERR después de fix
    delay(20);
    bool errPostConnect = !digitalRead(pins_.err);
    Serial.printf("[SWCAN] ERR post-reconexión TWAI TX: %s\n",
        errPostConnect ? "ACTIVO ✗" : "LIMPIO ✓");

    // 6. ERR post-init: solo informativo (pin opcional en single-wire)
    if (errPostConnect) {
        Serial.println("[SWCAN] ERR latched post-init — normal en single-wire sin CANL, TX procede");
    }

    // 7. MODO LISTEN_ONLY como default
    //
    // En NO_ACK mode, TWAI transmite error frames al bus cuando detecta
    // errores de formato en frames recibidos. Esto incrementa TEC.
    // En SWCAN single-wire, el ruido de bus causa errores frecuentes:
    //   - TEC acumula hasta 112-232 solo escuchando
    //   - Cuando intentamos TX, TEC ya está alto → bus-off instantáneo
    //
    // LISTEN_ONLY no transmite nada (ni error frames ni ACK):
    //   - TEC siempre = 0
    //   - RX funciona perfectamente
    //   - Para TX: switchToTxMode() cambia a NO_ACK, transmite, vuelve
    //
    // Evidencia empírica (4 iteraciones de test):
    //   NO_ACK + RX real → TEC=112 antes de primer TX → bus-off
    //   LISTEN_ONLY → TEC=0, RX limpio, TX via mode switch
    //
    currentMode_ = 1; // LISTEN_ONLY
    txWorksDirect_ = false;
    Serial.println("[SWCAN] Modo LISTEN_ONLY activo — TEC=0 garantizado");
    Serial.println("[SWCAN]   TX: automático via switchToTxMode() en sendMessage()");
    Serial.println("[SWCAN]   RX: directo del bus via GPIO16 (TJA1054T RXD)");

    // 8. Configurar RX
    gpio_set_pull_mode((gpio_num_t)pins_.rx, GPIO_PULLUP_ONLY);
    delayMicroseconds(100);
    int rxPostInstall = gpio_get_level((gpio_num_t)pins_.rx);
    Serial.printf("[SWCAN] GPIO%d post-install+pullup: %s\n",
        pins_.rx, rxPostInstall ? "HIGH ✓" : "LOW (TJA1054T no driving)");

    // RX REAL siempre
    txLoopback_ = false;
    switchRxToReal();
    Serial.printf("[SWCAN] GPIO%d RX REAL activo — escuchando bus SWCAN\n", pins_.rx);

    return true;
}

// ═══════════════════════════════════════════════════════════════
//  BEGIN — Inicializar con velocidad configurable
// ═══════════════════════════════════════════════════════════════

bool SWCANDriver::begin(SWCANSpeed speed) {
    Serial.printf("[SWCAN] Inicializando TJA1054T + TWAI (%s)...\n",
        speed == SWCAN_83K ? "83.3 kbps" : "33.3 kbps");

    // Si ya estaba inicializado, limpiar primero (robusto)
    if (driverInstalled_) {
        forceUninstallTWAI();
        initialized_ = false;
    }

    // ═══ 1. Configurar pines via HAL ═══
    configurePins();

    // ═══ 1.5 TJA1054T ECHO TEST — Prueba analógica ANTES de TWAI ═══
    // Verifica ruta TX(GPIO17)→TJA1054T→CANH→RXD→GPIO16
    // En single-wire CAN, el transceiver SIEMPRE refleja su propio TX
    // en RXD. Si no lo hace → hardware roto/desconectado.
    //
    // GPIO17 ya está en OUTPUT HIGH (recessive) desde configurePins()
    // GPIO16 aún no está bajo control de TWAI
    {
        // Baseline: RXD con TXD recessive (HIGH)
        pinMode(pins_.rx, INPUT_PULLUP);
        delayMicroseconds(200);
        int rxBaseline = digitalRead(pins_.rx);

        // Test 1: TXD → LOW (dominant) → RXD debería bajar
        digitalWrite(pins_.tx, LOW);
        delayMicroseconds(500);  // TJA1054T propagation ~200ns
        int rxDominant = digitalRead(pins_.rx);

        // Restaurar TXD → HIGH (recessive)
        digitalWrite(pins_.tx, HIGH);
        delayMicroseconds(500);
        int rxRecessive = digitalRead(pins_.rx);

        // Test 2: Sin pull-up, ¿GPIO16 flota o TJA1054T lo driva?
        gpio_set_pull_mode((gpio_num_t)pins_.rx, GPIO_FLOATING);
        delayMicroseconds(200);
        int rxFloat = digitalRead(pins_.rx);
        gpio_set_pull_mode((gpio_num_t)pins_.rx, GPIO_PULLUP_ONLY);

        bool echoOk = (rxDominant == LOW && rxRecessive == HIGH);
        bool tjaDriversPin = (rxFloat == HIGH);  // HIGH sin pullup = TJA1054T driving

        Serial.println("╔══════════════════════════════════════════════════╗");
        Serial.println("║  TJA1054T ECHO TEST (analógico, sin TWAI)       ║");
        Serial.println("╠══════════════════════════════════════════════════╣");
        Serial.printf( "║  GPIO%d (TXD) → GPIO%d (RXD)                     \n", pins_.tx, pins_.rx);
        Serial.printf( "║  Baseline (TXD=HIGH): RXD=%s                     \n",
            rxBaseline ? "HIGH ✓" : "LOW ✗");
        Serial.printf( "║  TXD=LOW (dominant):  RXD=%s  %s                 \n",
            rxDominant ? "HIGH" : "LOW",
            rxDominant == LOW ? "✓ ECHO!" : "✗ NO ECHO");
        Serial.printf( "║  TXD=HIGH (restore):  RXD=%s                     \n",
            rxRecessive ? "HIGH ✓" : "LOW ✗");
        Serial.printf( "║  Sin pull-up:         RXD=%s  → TJA1054T %s      \n",
            rxFloat ? "HIGH" : "LOW",
            tjaDriversPin ? "DRIVA ✓" : "NO DRIVA ✗ (solo pullup)");
        Serial.println("╠══════════════════════════════════════════════════╣");

        if (echoOk) {
            Serial.println("║  ✅ VEREDICTO: TJA1054T ECHO FUNCIONA           ║");
            Serial.println("║     Ruta TX→CANH→RXD confirmada OK              ║");
        } else if (!tjaDriversPin) {
            Serial.println("║  ❌ VEREDICTO: TJA1054T NO DRIVA GPIO16         ║");
            Serial.println("║     → Verificar soldadura RXD (pin4) ↔ GPIO16   ║");
            Serial.println("║     → Verificar alimentación VCC/VBAT del TJA   ║");
        } else if (rxDominant == HIGH) {
            Serial.println("║  ❌ VEREDICTO: TJA1054T NO REFLEJA TX en RXD    ║");
            Serial.println("║     → TJA1054T driva GPIO16 HIGH permanente     ║");
            Serial.println("║     → Verificar TXD (pin1) ↔ GPIO17 conexión    ║");
            Serial.println("║     → Verificar modo (STB/EN) del transceiver   ║");
            Serial.println("║     → Posible TJA1054T dañado                   ║");
        } else {
            Serial.println("║  ⚠️  VEREDICTO: Comportamiento anómalo          ║");
            Serial.printf( "║     RXD: base=%d dom=%d rec=%d float=%d          \n",
                rxBaseline, rxDominant, rxRecessive, rxFloat);
        }
        Serial.println("╚══════════════════════════════════════════════════╝");
    }

    // ═══ 2. Instalar TWAI con velocidad seleccionada ═══
    if (!installTWAI(speed)) {
        return false;
    }

    // ═══ 3. ERR pin: diagnóstico informativo (pin OPCIONAL) ═══
    // ERR latched en single-wire es común — sin CANL, el transceiver
    // puede latchear ERR durante boot (GPIO17 floating antes de setup).
    // El transmisor se re-habilita automáticamente con TXD=HIGH.
    bool errActive = !digitalRead(pins_.err);
    Serial.printf("[SWCAN] ERR=%s (informativo — %s)\n",
        errActive ? "latched" : "limpio ✓",
        errActive ? "normal en single-wire" : "transmisor OK");
    Serial.printf("[SWCAN] Pines: STB=%d EN=%d WAKE=%d TX=%d\n",
        digitalRead(pins_.stb), digitalRead(pins_.en),
        digitalRead(pins_.wake), digitalRead(pins_.tx));

    // Reset estadísticas
    framesRx_ = framesTx_ = errors_ = busOffCount_ = 0;
    consecutiveTimeouts_ = 0;
    lastRxMs_ = 0;

    initialized_ = true;
    Serial.printf("[SWCAN] TJA1054T + TWAI listo — %s (CAN single-wire)\n", getSpeedName());
    return true;
}

// ═══════════════════════════════════════════════════════════════
//  CHANGE SPEED — Re-init TWAI sin perder estado
// ═══════════════════════════════════════════════════════════════

bool SWCANDriver::changeSpeed(SWCANSpeed newSpeed) {
    if (newSpeed == speed_) return true;  // Ya en esa velocidad
    Serial.printf("[SWCAN] Cambiando velocidad: %s → %s\n",
        getSpeedName(), newSpeed == SWCAN_83K ? "83.3 kbps" : "33.3 kbps");

    if (!installTWAI(newSpeed)) {
        Serial.println("[SWCAN] ERROR: Fallo al cambiar velocidad — intentando restaurar");
        installTWAI(speed_);  // Intentar restaurar
        return false;
    }

    // Flush RX basura post-cambio
    twai_message_t flush;
    while (twai_receive(&flush, 0) == ESP_OK) { /* flush */ }

    Serial.printf("[SWCAN] Velocidad cambiada: %s\n", getSpeedName());
    return true;
}

// ═══════════════════════════════════════════════════════════════
//  GPIO MATRIX RX SWITCHING — Conmutación dinámica TX↔RX
//  Permite TX (loopback) y RX (real) sin reinstalar TWAI.
//  Usa esp_rom_gpio_connect_in_signal() para redirigir el
//  input del TWAI RX a otro GPIO instantáneamente.
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::switchRxToLoopback() {
    if (txLoopback_) return;  // Ya en loopback
    // Redirigir TWAI RX input → GPIO TX (self-loopback)
    esp_rom_gpio_connect_in_signal(
        pins_.tx,
        TWAI_RX_IDX,
        false);
    txLoopback_ = true;
}

void SWCANDriver::switchRxToReal() {
    if (!txLoopback_) return;  // Ya en RX real
    // Redirigir TWAI RX input → GPIO RX real (TJA1054T RXD)
    esp_rom_gpio_connect_in_signal(
        pins_.rx,
        TWAI_RX_IDX,
        false);
    txLoopback_ = false;
}

// ═══════════════════════════════════════════════════════════════
//  TX PIN ISOLATION — FIX para TWAI LISTEN_ONLY driving TXD LOW
//
//  Problema confirmado (swcan_tja_retest 2026-03-02):
//    TWAI en LISTEN_ONLY mantiene GPIO17=LOW (dominante)
//    → TJA1054T transmite en CANH → su propio receptor ve
//      dominante → RXD=LOW permanente → no recibe nada.
//
//  Fix: En LISTEN_ONLY, desconectar GPIO17 de TWAI_TX y forzar
//  HIGH (recesivo) manualmente. Reconectar solo para TX.
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::disconnectTxPin() {
    // ═══ FIX: Precargar GPIO register HIGH ANTES de cambiar mux ═══
    // Cuando el mux cambia de TWAI_TX (LOW) a SIG_GPIO_OUT_IDX,
    // el valor sale del GPIO register. Si ese registro está en 0,
    // hay un glitch LOW que causa TXD dominant timeout en TJA1054T.
    // Solución: escribir 1 en GPIO register primero, luego cambiar mux.
    gpio_set_level((gpio_num_t)pins_.tx, 1);  // Precargar HIGH en registro
    esp_rom_gpio_connect_out_signal(pins_.tx, SIG_GPIO_OUT_IDX, false, false);  // Mux → GPIO (ya HIGH)
    gpio_set_direction((gpio_num_t)pins_.tx, GPIO_MODE_INPUT_OUTPUT);  // INPUT_OUTPUT para leer nivel real
    gpio_set_level((gpio_num_t)pins_.tx, 1);  // Reforzar HIGH
    delayMicroseconds(10);
    // Verificar que realmente quedó HIGH
    int txCheck = gpio_get_level((gpio_num_t)pins_.tx);
    if (!txCheck) {
        // Segundo intento: gpio_reset_pin libera COMPLETAMENTE el pin
        gpio_reset_pin((gpio_num_t)pins_.tx);
        gpio_set_direction((gpio_num_t)pins_.tx, GPIO_MODE_INPUT_OUTPUT);
        gpio_set_level((gpio_num_t)pins_.tx, 1);
        delayMicroseconds(50);
        txCheck = gpio_get_level((gpio_num_t)pins_.tx);
        Serial.printf("[SWCAN] disconnectTxPin: 2do intento TX=%s\n", txCheck ? "HIGH \u2713" : "LOW \u2717 (HW issue)");
    }
    txPinDisconnected_ = true;
}

void SWCANDriver::reconnectTxPin() {
    esp_rom_gpio_connect_out_signal(pins_.tx, TWAI_TX_IDX, false, false);
    PIN_INPUT_ENABLE(GPIO_PIN_MUX_REG[pins_.tx]);
    txPinDisconnected_ = false;
}

// ═══════════════════════════════════════════════════════════════
//  CAPTURE SUPPORT — Nuclear stop/restart de TWAI
//
//  Para raw_capture y diagnósticos que necesitan control TOTAL
//  de GPIO17 sin interferencia de TWAI. Después de capture,
//  reinstalar TWAI con secuencia anti-glitch completa.
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::forceStopForCapture() {
    Serial.println("[SWCAN] forceStopForCapture: deteniendo TWAI...");

    // 1. Desinstalar TWAI completamente (maneja cualquier estado)
    forceUninstallTWAI();

    // 2. Reset completo de GPIO TX — liberarlo de CUALQUIER señal interna
    gpio_reset_pin((gpio_num_t)pins_.tx);
    gpio_set_direction((gpio_num_t)pins_.tx, GPIO_MODE_INPUT_OUTPUT);
    gpio_set_level((gpio_num_t)pins_.tx, 1);  // Recesivo HIGH
    delayMicroseconds(50);

    // 3. Verificar
    int txLvl = gpio_get_level((gpio_num_t)pins_.tx);
    Serial.printf("[SWCAN] forceStopForCapture: TX=%s (TWAI desinstalado)\n",
        txLvl ? "HIGH ✓" : "LOW ✗");

    txPinDisconnected_ = true;
    currentMode_ = 2;  // Uninitialized — permite reinstalar
}

void SWCANDriver::restoreAfterCapture() {
    Serial.println("[SWCAN] restoreAfterCapture: reinstalando TWAI...");

    // Forzar estado para que installTWAI funcione
    currentMode_ = 2;
    driverInstalled_ = false;

    // installTWAI hace: install → disconnect TX → Sleep/Normal → start → RX real
    if (!installTWAI(speed_)) {
        Serial.println("[SWCAN] restoreAfterCapture: installTWAI FALLÓ");
        return;
    }

    // Asegurar RX en modo real
    switchRxToReal();
    Serial.println("[SWCAN] restoreAfterCapture: TWAI restaurado ✓");
}

// ═══════════════════════════════════════════════════════════════
//  MODE SWITCHING — LISTEN_ONLY ↔ NO_ACK
//
//  LISTEN_ONLY: TEC=0 siempre (no transmite error frames).
//    Perfecto para RX pasivo, monitoreo, sniff.
//
//  NO_ACK: Puede transmitir frames (pero sin esperar ACK).
//    Necesario para sendMessage(). Problema: acumula TEC del
//    ruido de bus SWCAN → puede causar bus-off.
//
//  Solución: estar en LISTEN_ONLY por defecto, cambiar a NO_ACK
//  solo durante la ventana de TX+RX de una operación UDS.
//
//  Tiempo de switch: ~5-10ms (stop + uninstall + install + start).
//  P2 timing GMLAN: 50ms min → tenemos margen suficiente.
// ═══════════════════════════════════════════════════════════════

bool SWCANDriver::switchToTxMode() {
    if (currentMode_ == 0) return true;  // Ya en NO_ACK
    if (!driverInstalled_) return false;

    // 1. Detener TWAI
    twai_stop();
    twai_driver_uninstall();
    driverInstalled_ = false;

    // GPIO17 HIGH post-uninstall (gpio_reset_pin deja floating)
    gpio_set_level((gpio_num_t)pins_.tx, 1);
    esp_rom_gpio_connect_out_signal(pins_.tx, SIG_GPIO_OUT_IDX, false, false);
    gpio_set_direction((gpio_num_t)pins_.tx, GPIO_MODE_INPUT_OUTPUT);
    gpio_set_level((gpio_num_t)pins_.tx, 1);
    // NOTA: ERR pin ignorado — es diagnóstico opcional.
    // Con TXD=HIGH, el transmisor se re-habilita automáticamente (datasheet 7.1.4).

    // 2. Reinstalar con NO_ACK
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
        (gpio_num_t)pins_.tx,
        (gpio_num_t)pins_.rx,
        TWAI_MODE_NO_ACK
    );
    g_config.rx_queue_len = 64;
    g_config.tx_queue_len = 32;
    g_config.alerts_enabled = TWAI_ALERT_BUS_OFF | TWAI_ALERT_BUS_RECOVERED;

    twai_timing_config_t t_config;
    if (speed_ == SWCAN_83K) {
        t_config = { .brp = 48, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = true };
    } else {
        t_config = { .brp = 120, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = true };
    }
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    // Guard: Reintentar si driver ya estaba instalado (ESP_ERR_INVALID_STATE/NOT_FOUND)
    esp_err_t err = twai_driver_install(&g_config, &t_config, &f_config);
    if (err == ESP_ERR_INVALID_STATE || err == ESP_ERR_NOT_FOUND) {
        Serial.printf("[SWCAN] switchToTxMode: Guard — driver bereits installiert, recycling...\n");
        twai_driver_uninstall();
        err = twai_driver_install(&g_config, &t_config, &f_config);
    }
    if (err != ESP_OK) {
        Serial.printf("[SWCAN] switchToTxMode: install falló: %s\n", esp_err_to_name(err));
        return false;
    }
    driverInstalled_ = true;

    err = twai_start();
    if (err != ESP_OK) {
        Serial.printf("[SWCAN] switchToTxMode: start falló: %s\n", esp_err_to_name(err));
        twai_driver_uninstall();
        driverInstalled_ = false;
        return false;
    }

    // FIX WDT v2: Atomic IER write — solo RIE+TIE, sin errores
    maskTwaiErrorInterrupts(true);  // txMode=true → IER=0x03 (RIE+TIE)

    // Reconectar GPIO17 → TWAI TX para transmitir
    reconnectTxPin();

    // RX en loopback para TX (evitar bit monitoring errors)
    txLoopback_ = false;  // reset para que switchRxToLoopback actúe
    switchRxToLoopback();

    currentMode_ = 0; // NO_ACK
    return true;
}

void SWCANDriver::switchToListenMode() {
    if (currentMode_ == 1) return;  // Ya en LISTEN_ONLY
    if (!driverInstalled_) return;

    // 1. Detener TWAI
    twai_stop();
    twai_driver_uninstall();
    driverInstalled_ = false;

    // FIX: Forzar GPIO17 HIGH post-uninstall (gpio_reset_pin deja floating)
    gpio_set_level((gpio_num_t)pins_.tx, 1);
    esp_rom_gpio_connect_out_signal(pins_.tx, SIG_GPIO_OUT_IDX, false, false);
    gpio_set_direction((gpio_num_t)pins_.tx, GPIO_MODE_INPUT_OUTPUT);
    gpio_set_level((gpio_num_t)pins_.tx, 1);

    // 2. Reinstalar con LISTEN_ONLY
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
        (gpio_num_t)pins_.tx,
        (gpio_num_t)pins_.rx,
        TWAI_MODE_LISTEN_ONLY
    );
    g_config.rx_queue_len = 64;
    g_config.tx_queue_len = 32;
    // FIX WDT: Solo BUS_OFF/RECOVERED (ERR_PASS/ABOVE_ERR_WARN → ISR storm)
    g_config.alerts_enabled = TWAI_ALERT_BUS_OFF | TWAI_ALERT_BUS_RECOVERED;

    twai_timing_config_t t_config;
    if (speed_ == SWCAN_83K) {
        t_config = { .brp = 48, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = true };
    } else {
        t_config = { .brp = 120, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = true };
    }
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    esp_err_t err = twai_driver_install(&g_config, &t_config, &f_config);
    if (err != ESP_OK) {
        Serial.printf("[SWCAN] switchToListenMode: install falló: %s\n", esp_err_to_name(err));
        return;
    }
    driverInstalled_ = true;

    // FIX: Desconectar TX ANTES de start para evitar glitch dominant
    // twai_driver_install() conecta GPIO17 a TWAI_TX internamente.
    // En estado STOPPED, TWAI_TX puede ser LOW (dominant).
    // Si hacemos start() primero, el gap causa TXD dominant timeout.
    disconnectTxPin();

    err = twai_start();
    if (err != ESP_OK) {
        Serial.printf("[SWCAN] switchToListenMode: start falló: %s\n", esp_err_to_name(err));
        twai_driver_uninstall();
        driverInstalled_ = false;
        return;
    }

    // FIX WDT v2: Atomic IER write — solo RIE, sin errores
    maskTwaiErrorInterrupts(false);  // txMode=false → IER=0x01 (solo RIE)

    // Verificar TX realmente HIGH después de start
    delayMicroseconds(100);
    int txPost = gpio_get_level((gpio_num_t)pins_.tx);
    if (!txPost) {
        Serial.println("[SWCAN] switchToListenMode: TX aún LOW post-start! Re-disconnect...");
        disconnectTxPin();
    }

    txLoopback_ = true;  // reset para que switchRxToReal actúe
    switchRxToReal();

    currentMode_ = 1; // LISTEN_ONLY
}

// ═══ Helper: restart TWAI preservando loopback + PIN_INPUT_ENABLE ═══
// Cada vez que TWAI se detiene/reinicia, se pierde la config del GPIO
// matrix y el input pad. Este helper lo restaura todo.
//
// ═══ STATE MACHINE COMPLETA ═══
// El TWAI solo acepta transiciones válidas:
//   STOPPED  → twai_start()  → RUNNING   ✓
//   RUNNING  → twai_stop()   → STOPPED   ✓
//   BUS_OFF  → twai_initiate_recovery() → RECOVERING
//   RECOVERING → (automático, esperar TWAI_ALERT_BUS_RECOVERED) → STOPPED
//   BUS_OFF  → twai_stop()   → ✗ ESP_ERR_INVALID_STATE
//   RECOVERING → twai_stop() → ✗ ESP_ERR_INVALID_STATE
//
// Si nada funciona → uninstall + reinstall completo.
void SWCANDriver::restartTWAI() {
    if (!driverInstalled_) return;

    // ── 1. Obtener estado actual ──
    twai_status_info_t info;
    esp_err_t st = twai_get_status_info(&info);
    if (st != ESP_OK) {
        Serial.printf("[SWCAN] restartTWAI: no puedo leer estado (%s) — reinstalando\n",
                      esp_err_to_name(st));
        goto full_reinstall;
    }

    Serial.printf("[SWCAN] restartTWAI: estado=%d txErr=%lu rxErr=%lu\n",
                  info.state, info.tx_error_counter, info.rx_error_counter);

    // ── 2. Según estado actual, llevar a STOPPED ──
    switch (info.state) {

        case TWAI_STATE_RUNNING: {
            // Transición válida: RUNNING → STOPPED
            esp_err_t e = twai_stop();
            if (e != ESP_OK) {
                Serial.printf("[SWCAN] twai_stop falló: %s — reinstalando\n", esp_err_to_name(e));
                goto full_reinstall;
            }
            twai_clear_transmit_queue();
            break;
        }

        case TWAI_STATE_STOPPED:
            // Ya en STOPPED — solo limpiar cola
            twai_clear_transmit_queue();
            break;

        case TWAI_STATE_BUS_OFF: {
            // BUS_OFF: debemos iniciar recovery → esperar → STOPPED
            // Loopback primero: recovery necesita ver 128×11 bits recesivos
            switchRxToLoopback();
            twai_initiate_recovery();

            // Esperar hasta 500ms para BUS_RECOVERED
            bool recovered = false;
            for (int i = 0; i < 50; i++) {
                vTaskDelay(pdMS_TO_TICKS(10));
                uint32_t alerts = 0;
                twai_read_alerts(&alerts, 0);
                if (alerts & TWAI_ALERT_BUS_RECOVERED) {
                    recovered = true;
                    Serial.println("[SWCAN] Bus recuperado tras recovery en restartTWAI");
                    break;
                }
                // También verificar si el estado ya cambió
                twai_status_info_t chk;
                if (twai_get_status_info(&chk) == ESP_OK) {
                    if (chk.state == TWAI_STATE_STOPPED) { recovered = true; break; }
                    if (chk.state == TWAI_STATE_RUNNING) { recovered = true; break; }
                }
            }
            if (!recovered) {
                Serial.println("[SWCAN] Recovery timeout (500ms) — reinstalando TWAI completo");
                goto full_reinstall;
            }
            // Ahora debemos estar en STOPPED (post-recovery) o RUNNING
            twai_get_status_info(&info);
            if (info.state == TWAI_STATE_RUNNING) {
                twai_stop();
            }
            twai_clear_transmit_queue();
            break;
        }

        case TWAI_STATE_RECOVERING: {
            // Ya en recovery — esperar a que termine
            bool recovered = false;
            for (int i = 0; i < 50; i++) {
                vTaskDelay(pdMS_TO_TICKS(10));
                uint32_t alerts = 0;
                twai_read_alerts(&alerts, 0);
                if (alerts & TWAI_ALERT_BUS_RECOVERED) {
                    recovered = true;
                    break;
                }
                twai_status_info_t chk;
                if (twai_get_status_info(&chk) == ESP_OK) {
                    if (chk.state == TWAI_STATE_STOPPED) { recovered = true; break; }
                    if (chk.state == TWAI_STATE_RUNNING) { recovered = true; break; }
                }
            }
            if (!recovered) {
                Serial.println("[SWCAN] RECOVERING timeout — reinstalando TWAI completo");
                goto full_reinstall;
            }
            twai_get_status_info(&info);
            if (info.state == TWAI_STATE_RUNNING) {
                twai_stop();
            }
            twai_clear_transmit_queue();
            break;
        }

        default:
            Serial.printf("[SWCAN] Estado TWAI desconocido (%d) — reinstalando\n", info.state);
            goto full_reinstall;
    }

    // ── 3. Ahora en STOPPED: arrancar ──
    {
        vTaskDelay(pdMS_TO_TICKS(20));
        esp_err_t err = twai_start();
        if (err != ESP_OK) {
            Serial.printf("[SWCAN] twai_start falló tras recovery: %s — reinstalando\n",
                          esp_err_to_name(err));
            goto full_reinstall;
        }
    }
    goto post_start;

    // ── FALLBACK: Reinstalación completa ──
full_reinstall:
    {
        Serial.println("[SWCAN] === REINSTALACIÓN COMPLETA TWAI ===");
        forceUninstallTWAI();
        vTaskDelay(pdMS_TO_TICKS(50));
        // Reinstalar desde cero
        if (!installTWAI(speed_)) {
            Serial.println("[SWCAN] ✗ REINSTALACIÓN FALLÓ — TWAI inutilizable");
            initialized_ = false;
            return;
        }
        Serial.println("[SWCAN] ✓ TWAI reinstalado exitosamente");
    }

post_start:
    // Re-habilitar input pad en GPIO TX (twai_start puede resetear)
    PIN_INPUT_ENABLE(GPIO_PIN_MUX_REG[pins_.tx]);
    // ═══ SIEMPRE restaurar RX REAL tras restart ═══
    txLoopback_ = true;  // reset flag para que switchRxToReal() actúe
    switchRxToReal();
    // restartTWAI preserva el modo actual (NO_ACK o LISTEN_ONLY según config previa)
    // Si vino de full_reinstall → installTWAI() ya puso currentMode_=1 (LISTEN_ONLY)
    Serial.printf("[SWCAN] restartTWAI → RX REAL restaurado M%d (GPIO%d=%s)\n",
        currentMode_, pins_.rx, gpio_get_level((gpio_num_t)pins_.rx) ? "HIGH" : "LOW");
    // Flush basura
    twai_message_t flush;
    while (twai_receive(&flush, 0) == ESP_OK) { /* flush */ }
    // Reset contadores de error
    consecutiveTimeouts_ = 0;
}

// ═══════════════════════════════════════════════════════════════
//  RECEPCIÓN — TWAI hardware queue (no más buffer circular!)
// ═══════════════════════════════════════════════════════════════

bool SWCANDriver::readMessage(uint32_t &id, uint8_t *data, uint8_t &len) {
    if (!initialized_) return false;

    // ═══ DIAGNÓSTICO PERIÓDICO: estado TWAI cada 30s (compacto) ═══
    // Reducido a 1 línea para minimizar jitter Serial (~3ms vs ~30ms).
    // Para diagnóstico detallado usar comando WS 'swcan_rxtest'.
    static uint32_t lastDiagMs = 0;
    static uint32_t diagCount = 0;
    uint32_t nowMs = millis();
    if (nowMs - lastDiagMs > 30000) {
        lastDiagMs = nowMs;
        diagCount++;
        twai_status_info_t ds;
        if (twai_get_status_info(&ds) == ESP_OK) {
            const char* st[] = {"STP","RUN","BOFF","RCV"};
            int errLvl = gpio_get_level((gpio_num_t)pins_.err);
            bool errActive = !errLvl;  // Active-LOW, open-drain
            int txLvl = gpio_get_level((gpio_num_t)pins_.tx);
            Serial.printf("[SW %lu] %s T%lu R%lu e%lu rx%lu tx%lu lb%d G%d=%d TX%d=%d ERR=%s M%d rxT=%lu\n",
                diagCount,
                ds.state < 4 ? st[ds.state] : "?",
                ds.tx_error_counter, ds.rx_error_counter, ds.bus_error_count,
                ds.msgs_to_rx, ds.msgs_to_tx,
                txLoopback_ ? 1 : 0,
                pins_.rx, gpio_get_level((gpio_num_t)pins_.rx),
                pins_.tx, txLvl,
                errLvl ? "ok" : "ACT",
                currentMode_,
                framesRx_);

            // AUTO-FIX: Si TX=LOW en LISTEN_ONLY, forzar HIGH
            // (No hacer Sleep→Normal — interrumpe TWAI innecesariamente)
            if (currentMode_ == 1 && !txLvl) {
                Serial.println("[SWCAN] AUTO-FIX: TX=LOW en LISTEN_ONLY → forzar HIGH");
                disconnectTxPin();
            }
        }
    }

    // ═══ SAFETY NET: NO_ACK → LISTEN_ONLY (por si sendMessage no lo hizo) ═══
    //
    // Desde 2026-03-07, sendMessage() vuelve a LISTEN_ONLY inmediatamente
    // después de TX. Este auto-switch es solo un safety net para casos
    // donde algo interrumpió el flujo normal.
    //
    if (currentMode_ == 0 && lastTxMs_ > 0 && (nowMs - lastTxMs_) > 500 && !inhibitAutoSwitch_) {
        twai_status_info_t preSt;
        if (twai_get_status_info(&preSt) == ESP_OK) {
            Serial.printf("[SWCAN] Safety-switch → LISTEN_ONLY (500ms sin TX) TEC=%lu REC=%lu rxT=%lu\n",
                preSt.tx_error_counter, preSt.rx_error_counter, framesRx_);
        } else {
            Serial.println("[SWCAN] Safety-switch → LISTEN_ONLY");
        }
        switchToListenMode();
    }

    // ═══ DIAGNÓSTICO RX post-TX: GPIO_SWCAN_RX cada 1s mientras esperamos respuesta ═══
    // Ahora funciona en cualquier modo (LISTEN_ONLY o NO_ACK) post-TX.
    static uint32_t lastRxDiagMs = 0;
    if (lastTxMs_ > 0 && (nowMs - lastTxMs_) < 5000) {
        if (nowMs - lastRxDiagMs > 1000) {
            lastRxDiagMs = nowMs;
            twai_status_info_t rxSt;
            if (twai_get_status_info(&rxSt) == ESP_OK) {
                Serial.printf("[SWCAN RX-wait] GPIO%d=%d TEC=%lu REC=%lu rxQ=%lu lb=%d M%d rxT=%lu t+%lums\n",
                    pins_.rx, gpio_get_level((gpio_num_t)pins_.rx),
                    rxSt.tx_error_counter, rxSt.rx_error_counter,
                    rxSt.msgs_to_rx, txLoopback_ ? 1 : 0, currentMode_,
                    framesRx_, nowMs - lastTxMs_);
            }
        }
    }

    // ═══ Recovery: si loopback activo (no debería en LISTEN_ONLY) ═══
    if (txLoopback_ && currentMode_ == 1) {
        switchRxToReal();
    }

    // Bus-off handling (puede ocurrir si estamos en NO_ACK durante RX window)
    uint32_t alerts = 0;
    if (twai_read_alerts(&alerts, 0) == ESP_OK) {
        if (alerts & TWAI_ALERT_BUS_OFF) {
            busOffCount_++;
            Serial.printf("[SWCAN] Bus-off #%lu en readMessage — volviendo a LISTEN_ONLY\n", busOffCount_);
            // Volver a LISTEN_ONLY inmediatamente (reinstala TWAI, limpia estado)
            switchToListenMode();
        }
        if (alerts & TWAI_ALERT_BUS_RECOVERED) {
            Serial.printf("[SWCAN] Bus recuperado (acum=%lu)\n", busOffCount_);
            restartTWAI();
        }
    }

    // Lectura no-bloqueante del queue RX del hardware TWAI
    twai_message_t msg;
    if (twai_receive(&msg, 0) != ESP_OK) return false;

    // Descartar RTR (Remote Transmission Request)
    if (msg.rtr) return false;

    // Descartar extended frames (29-bit) — GMLAN/SWCAN solo usa 11-bit standard
    if (msg.extd) return false;

    id  = msg.identifier;
    len = msg.data_length_code;
    if (len > 8) len = 8;
    memcpy(data, msg.data, len);

    framesRx_++;
    lastRxMs_ = millis();

    // ── RX Callback: notificar frames recibidos (broadcast capture) ──
    if (rxCallback_) rxCallback_(rxCallbackCtx_, id, data, len);

    // ── Sniff mode: imprimir frame según LogLevel ──
    // suppressLog_ silencia durante IsoTP receive (evita flood de broadcasts)
    if (sniffMode_ && !suppressLog_) {
        bool shouldPrint = false;
        switch (logLevel_) {
            case LOG_ALL:   shouldPrint = true; break;
            case LOG_SMART: shouldPrint = isFilteredId(id); break;
            case LOG_QUIET: // Solo IDs "raros" (challenges, security, UDS)
                shouldPrint = (id == 0x241 || id == 0x244 || id == 0x4D2 ||
                               id == 0x4D4 || id == 0x7E8 || id == 0x0F8 ||
                               id == 0x1F9);
                break;
            case LOG_OFF:   shouldPrint = false; break;
        }
        if (shouldPrint) {
            // ── Rate-limiting: tabla per-ID para suprimir broadcast cycling ──
            uint32_t now_rl = millis();
            int8_t idx = -1;
            for (uint8_t i = 0; i < sniffTableCount_; i++) {
                if (sniffTable_[i].id == id) { idx = i; break; }
            }

            if (idx >= 0 && sniffTable_[idx].len == len &&
                memcmp(sniffTable_[idx].data, data, len) == 0) {
                // Mismo ID + mismos datos → suprimir
                sniffTable_[idx].count++;
                sniffTotalSuppressed_++;
                // Resumen per-ID cuando expira ventana
                if (now_rl - sniffTable_[idx].lastPrintMs >= SNIFF_DEDUP_WINDOW) {
                    Serial.printf("[SWCAN RX] 0x%08X [%d] x%lu (sin cambio %.0f/s)  #%lu\n",
                                  id, len, sniffTable_[idx].count,
                                  (float)sniffTable_[idx].count * 1000.0f / SNIFF_DEDUP_WINDOW,
                                  framesRx_);
                    sniffTable_[idx].count = 0;
                    sniffTable_[idx].lastPrintMs = now_rl;
                }
            } else {
                // Frame nuevo o datos cambiados → imprimir completo
                if (idx >= 0 && sniffTable_[idx].count > 0) {
                    Serial.printf("[SWCAN RX] 0x%08X x%lu suprimidos (datos cambiaron)\n",
                                  id, sniffTable_[idx].count);
                }
                Serial.printf("[SWCAN RX] 0x%08X [%d]", id, len);
                for (uint8_t i = 0; i < len; i++) Serial.printf(" %02X", data[i]);
                // ASCII hint si tiene texto legible
                bool hasAscii = false;
                for (uint8_t i = 0; i < len; i++) {
                    if (data[i] >= 0x20 && data[i] <= 0x7E) { hasAscii = true; break; }
                }
                if (hasAscii && len >= 4) {
                    Serial.printf("  '");
                    for (uint8_t i = 0; i < len; i++)
                        Serial.printf("%c", (data[i] >= 0x20 && data[i] <= 0x7E) ? data[i] : '.');
                    Serial.printf("'");
                }
                Serial.printf("  #%lu\n", framesRx_);

                // Actualizar tabla
                if (idx >= 0) {
                    memcpy(sniffTable_[idx].data, data, len);
                    sniffTable_[idx].len = len;
                    sniffTable_[idx].count = 0;
                    sniffTable_[idx].lastPrintMs = now_rl;
                } else if (sniffTableCount_ < SNIFF_TABLE_SIZE) {
                    auto& e = sniffTable_[sniffTableCount_++];
                    e.id = id; e.len = len; e.count = 0; e.lastPrintMs = now_rl;
                    memcpy(e.data, data, len);
                }
            }

            // Resumen global periódico
            if (now_rl - lastSniffSummaryMs_ >= SNIFF_SUMMARY_INTERVAL) {
                lastSniffSummaryMs_ = now_rl;
                if (sniffTotalSuppressed_ > 0) {
                    Serial.printf("[SWCAN RX] ─── %u IDs, %lu suprimidos en %us ───\n",
                                  sniffTableCount_, sniffTotalSuppressed_,
                                  SNIFF_SUMMARY_INTERVAL / 1000);
                    sniffTotalSuppressed_ = 0;
                }
            }
        }
    }

    return true;
}

// ═══════════════════════════════════════════════════════════════
//  ENVÍO — TWAI transmit con framing CAN real
// ═══════════════════════════════════════════════════════════════

bool SWCANDriver::sendMessage(uint32_t id, uint8_t *data, uint8_t len) {
    if (!initialized_) return false;
    if (len > 8) len = 8;

    // ═══ PRE-TX: TX Throttle (cola TWAI no drena) ═══
    if (txThrottled_) {
        if (millis() < txThrottleUntilMs_) return false;
        Serial.println("[SWCAN TX] Throttle expirado — reiniciando...");
        txThrottled_ = false;
        queuePurgeCount_ = 0;
        busOffCount_ = 0;
    }

    // ═══ PRE-TX: Bus-off protection ═══
    if (busOffStopped_) {
        if (busOffCooldownMs_ > 0 && millis() >= busOffCooldownMs_) {
            Serial.println("[SWCAN TX] ⏰ Cooldown expirado — reintentando...");
            resetBusOff();
        } else {
            uint32_t now_ms = millis();
            if (now_ms - lastBusOffLogMs_ >= BUS_OFF_LOG_INTERVAL) {
                lastBusOffLogMs_ = now_ms;
                uint32_t remaining = (busOffCooldownMs_ > now_ms) ? (busOffCooldownMs_ - now_ms) / 1000 : 0;
                Serial.printf("[SWCAN TX] ⛔ Bus-off — TX bloqueado (retry en %lus)\n", remaining);
            }
            return false;
        }
    }

    // ═══ AUTO HV WAKE-UP: despertar ECUs antes de primer TX ═══
    //
    // Las ECUs GMLAN en SWCAN suelen estar dormidas. El TJA1054T
    // envía pulso de 12V en CANH para despertarlas (Section 7.5).
    // Solo se ejecuta UNA VEZ en la vida del driver.
    //
    if (!hvWakeDone_) {
        Serial.println("[SWCAN TX] Auto-WAKE: pulso HV 12V antes de primer TX...");
        hvWakeUp(100, 150);  // 100ms pulso, 150ms estabilización
        hvWakeDone_ = true;
        delay(50);  // Margen extra para boot ECUs
    }

    // ═══ CAMBIAR A MODO TX (NO_ACK + loopback) ═══
    //
    // En LISTEN_ONLY no se puede transmitir. switchToTxMode() hace:
    //   stop → uninstall → install(NO_ACK) → start → loopback RX
    // Toma ~5-10ms. Solo se ejecuta si actualmente en LISTEN_ONLY.
    // Se queda en NO_ACK para la fase de RX posterior (IsoTP receive).
    //
    if (currentMode_ != 0) {  // No estamos en NO_ACK
        if (!switchToTxMode()) {
            Serial.printf("[SWCAN TX] No pude cambiar a modo TX — ID:0x%03X\n", id);
            return false;
        }
    } else {
        // Ya en NO_ACK — reconectar TX pin si estaba desconectado + loopback para TX
        if (txPinDisconnected_) reconnectTxPin();
        if (!txLoopback_) switchRxToLoopback();
    }

    // ═══ ERR INFO (no bloquea TX) ═══
    // ERR latched ≠ transmisor actualmente deshabilitado.
    // Per TJA1054T datasheet: transmisor se re-habilita cuando TXD=HIGH.
    // GPIO17=HIGH confirmado → transmisor debería funcionar.
    // ERR pin es OPCIONAL — solo diagnóstico, no afecta operación.
    {
        static bool errWarned = false;
        if (!errWarned && !digitalRead(pins_.err)) {
            Serial.println("[SWCAN TX] ℹ️ ERR latched (normal en single-wire sin CANL) — TX procede");
            errWarned = true;
        }
    }

    // ═══ TRANSMITIR ═══
    twai_message_t msg = {};
    msg.identifier       = id;
    msg.data_length_code = len;
    msg.extd = 0;
    msg.rtr  = 0;
    msg.self = 1;  // Self-reception (loopback — evita bit monitoring bus-off)
    memcpy(msg.data, data, len);

    esp_err_t txErr = twai_transmit(&msg, pdMS_TO_TICKS(100));

    // ═══ POST-TX ═══
    if (txErr == ESP_OK) {
        // Esperar a que la cola TX drene (frame sale al bus)
        // Frame a 33.3kbps: max 135 bits ≈ 4.05ms
        twai_status_info_t st;
        uint32_t t0 = millis();
        while (millis() - t0 < 15) {
            if (twai_get_status_info(&st) == ESP_OK && st.msgs_to_tx == 0) break;
            delayMicroseconds(200);
        }

        // Post-TX TWAI health check (rate-limited to avoid WDT)
        if (twai_get_status_info(&st) == ESP_OK) {
            static uint32_t lastPostTxLog_ = 0;
            uint32_t nowPt = millis();
            if (st.tx_error_counter > 0 || st.rx_error_counter > 0 || st.state != 1
                || (nowPt - lastPostTxLog_ >= 10000)) {
                Serial.printf("[SWCAN TX-post] TEC=%lu REC=%lu state=%d txQ=%lu drain=%lums\n",
                    st.tx_error_counter, st.rx_error_counter, st.state,
                    st.msgs_to_tx, nowPt - t0);
                lastPostTxLog_ = nowPt;
            }
        }

        // Drenar SOLO el self-reception echo (1 frame)
        // IMPORTANTE: NO drenar todo el RX queue — contiene frames
        // reales del bus que readMessage() necesita para detectar
        // 0x4D2 (BCM challenge), 0x1F1 (IGN), 0x3F9, etc.
        twai_message_t echo;
        uint8_t echoCnt = 0;
        if (twai_receive(&echo, pdMS_TO_TICKS(5)) == ESP_OK) {
            echoCnt = 1;
            // Si hay un segundo echo (raro), drenarlo también
            // pero NO drenar todo — el resto son frames del bus
            if (echo.identifier == id) {
                twai_message_t echo2;
                if (twai_receive(&echo2, 0) == ESP_OK && echo2.identifier == id) {
                    echoCnt = 2;
                }
            }
        }

        // ═══ FIX 2026-03-07: Volver a LISTEN_ONLY para fase RX ═══
        //
        // CRÍTICO en single-wire CAN: En NO_ACK, REC llega a 128 en ~4ms
        // (33K bus errors/sec). Con REC>=128 → error-passive → rxQ=0 →
        // no recibe NADA del bus. BCM responde a 50-100ms → ya es tarde.
        //
        // LISTEN_ONLY nunca incrementa REC (per CAN spec) → REC=0 siempre.
        // El switch toma ~2-5ms (uninstall+install+start).
        // BCM responde en 50-100ms → ventana suficiente.
        //
        // WDT protegido por: Serial.setTxBufferSize(4096) + alerts reducidas.
        switchToListenMode();

        // Verificar GPIO_SWCAN_RX (rate-limited — solo si anomalía o cada 10s)
        {
            static uint32_t lastEchoLog_ = 0;
            uint32_t nowE = millis();
            bool anomaly = (echoCnt != 1) || txLoopback_ || !txPinDisconnected_;
            if (anomaly || (nowE - lastEchoLog_ >= 10000)) {
                Serial.printf("[SWCAN TX-post] RX→real echo=%d GPIO%d=%d loopback=%d txDisc=%d\n",
                    echoCnt, pins_.rx, gpio_get_level((gpio_num_t)pins_.rx), txLoopback_, txPinDisconnected_);
                lastEchoLog_ = nowE;
            }
        }
    } else {
        // TX falló — asegurar RX real y TX desconectado
        switchRxToReal();
        if (!txPinDisconnected_) disconnectTxPin();
    }

    if (txErr == ESP_OK) {
        framesTx_++;
        consecutiveTimeouts_ = 0;
        static uint32_t last_tx_ms = 0;
        uint32_t now = millis();
        uint32_t delta = (last_tx_ms > 0) ? (now - last_tx_ms) : 0;

        // ── TX log según LogLevel ──
        bool printTx = true;
        if (logLevel_ == LOG_OFF) {
            printTx = false;
        } else if (logLevel_ >= LOG_SMART) {
            // IDs rutinarios (0x621, 0x641) → throttle: resumen periódico
            bool isRoutine = (id == 0x621 || id == 0x641);
            if (isRoutine) {
                txLogSuppressed_++;
                if ((now - lastTxLogMs_) >= txLogIntervalMs_) {
                    Serial.printf("[SWCAN TX] Resumen: %u frames TX en %lums (último→0x%03X) [#%u total]\n",
                                  txLogSuppressed_, txLogIntervalMs_, id, framesTx_);
                    lastTxLogMs_ = now;
                    txLogSuppressed_ = 0;
                    printTx = false;  // Ya imprimimos resumen
                } else {
                    printTx = false;  // Suprimido
                }
            }
            // IDs no-rutinarios siempre se imprimen (challenges, errors, etc.)
        }

        if (printTx) {
            Serial.printf("[SWCAN TX] t=%7lu Δ=%4lums → ID:0x%03X DLC:%d Data:", now, delta, id, len);
            for (uint8_t i = 0; i < len; i++) Serial.printf(" %02X", data[i]);
            Serial.printf("  [#%u]\n", framesTx_);
        }
        last_tx_ms = now;
        lastTxMs_ = now;  // Para auto-switch a LISTEN_ONLY
        return true;
    }

    errors_++;
    consecutiveTimeouts_++;
    if (txErr == ESP_ERR_TIMEOUT) {
        if (consecutiveTimeouts_ <= 3 || consecutiveTimeouts_ % 10 == 0) {
            Serial.printf("[SWCAN TX] Timeout #%u — ID:0x%03X\n",
                          consecutiveTimeouts_, id);
        }
        twai_clear_transmit_queue();
    } else if (txErr == ESP_ERR_INVALID_STATE) {
        Serial.printf("[SWCAN TX] TWAI no activo — ID:0x%03X\n", id);
    } else {
        Serial.printf("[SWCAN TX] Error: %s — ID:0x%03X\n",
                      esp_err_to_name(txErr), id);
    }
    return false;
}

// ═══════════════════════════════════════════════════════════════
//  HIGH VOLTAGE WAKE-UP (TJA1054T WAKE pin, active LOW)
//  Genera pulso de ~Vbat (12V) en CANH para despertar ECUs
//  dormidas en el bus SWCAN (GM GMLAN low-speed protocol).
//
//  Secuencia (Datasheet TJA1054T Section 7.5):
//    1. WAKE=LOW  → Transceiver fuerza CANH a ~Vbat (12V)
//    2. Mantener pulse_ms (típico 50-150ms para GM)
//    3. WAKE=HIGH → Volver a modo normal (~5V differential)
//    4. Esperar settle_ms para estabilización del bus
//
//  Después de esto, las ECUs despiertan y escuchan tramas CAN
//  normales (0x621 presence, etc.)
// ═══════════════════════════════════════════════════════════════

bool SWCANDriver::hvWakeUp(uint32_t pulse_ms, uint32_t settle_ms) {
    if (!initialized_) {
        Serial.println("[SWCAN HV] ERROR: Driver no inicializado");
        return false;
    }

    // Usar parámetros configurados si se pasan los defaults
    if (pulse_ms == 100)  pulse_ms  = hvPulseMs_;
    if (settle_ms == 50)  settle_ms = hvSettleMs_;

    hvWakeUpCount_++;
    Serial.println("╔══════════════════════════════════════════════════╗");
    Serial.printf( "║  SWCAN HV WAKE-UP #%lu                           \n", hvWakeUpCount_);
    Serial.printf( "║  Pulso: %lums a ~12V (Vbat) en CANH              \n", pulse_ms);
    Serial.printf( "║  Settle: %lums post-pulso                        \n", settle_ms);
    Serial.println("╚══════════════════════════════════════════════════╝");

    // Verificar que estamos en modo Normal antes del pulso HV (HAL pins)
    // Normal mode: STB=HIGH, EN=HIGH (Table 5 TJA1054T)
    bool stb = digitalRead(pins_.stb);
    bool en  = digitalRead(pins_.en);
    if (stb != HIGH || en != HIGH) {
        Serial.println("[SWCAN HV] WARN: No en modo Normal — forzando STB=HIGH, EN=HIGH");
        digitalWrite(pins_.stb, HIGH);
        digitalWrite(pins_.en, HIGH);
        delay(10);
    }

    // ═══ PASO 1: Activar WAKE (active LOW) → 12V en CANH ═══
    Serial.println("[SWCAN HV] WAKE=LOW → 12V en CANH (High Voltage Wake-Up)");
    digitalWrite(pins_.wake, LOW);

    // ═══ PASO 2: Mantener pulso HV durante pulse_ms ═══
    delay(pulse_ms);

    // ═══ PASO 3: Desactivar WAKE → volver a voltaje normal ═══
    digitalWrite(pins_.wake, HIGH);
    Serial.println("[SWCAN HV] WAKE=HIGH → modo normal (~5V)");

    // ═══ PASO 4: Estabilización post-pulso ═══
    delay(settle_ms);

    // Drenar frames basura que puedan haber aparecido durante el wake-up
    twai_message_t flush;
    uint8_t flushed = 0;
    while (twai_receive(&flush, 0) == ESP_OK && flushed < 32) { flushed++; }
    if (flushed > 0) {
        Serial.printf("[SWCAN HV] Flushed %d frames post-wakeup\n", flushed);
    }

    Serial.printf("[SWCAN HV] Wake-Up completado — ECUs deberían estar activas\n");
    return true;
}

// ═══════════════════════════════════════════════════════════════
//  TX QUEUE PURGE — Forzar limpieza de cola de transmisión
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::purgeTransmitQueue() {
    if (!driverInstalled_) return;
    twai_clear_transmit_queue();
    queuePurgeCount_++;
    Serial.printf("[SWCAN] TX Queue purgada (#%lu)\n", queuePurgeCount_);
}

// ═══════════════════════════════════════════════════════════════
//  RESET BUS-OFF — Desbloquear TX tras cooldown o manual
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::resetBusOff() {
    if (!driverInstalled_) return;
    Serial.println("[SWCAN] 🔄 Reset bus-off — reintentando...");
    busOffStopped_ = false;
    busOffCount_ = 0;
    busOffCooldownMs_ = 0;
    consecutiveTimeouts_ = 0;
    lastBusOffLogMs_ = 0;
    // Reinicio completo del TWAI (con PIN_INPUT_ENABLE + loopback)
    restartTWAI();
    Serial.println("[SWCAN] ✅ TWAI reiniciado — TX desbloqueado");
}

// ═══════════════════════════════════════════════════════════════
//  MONITOR FILTER — Solo imprimir IDs de interés
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::addFilterId(uint32_t id) {
    if (filterIdCount_ >= MAX_FILTER_IDS) return;
    // No duplicar
    for (uint8_t i = 0; i < filterIdCount_; i++)
        if (filterIds_[i] == id) return;
    filterIds_[filterIdCount_++] = id;
}

void SWCANDriver::removeFilterId(uint32_t id) {
    for (uint8_t i = 0; i < filterIdCount_; i++) {
        if (filterIds_[i] == id) {
            filterIds_[i] = filterIds_[--filterIdCount_];
            return;
        }
    }
}

void SWCANDriver::clearFilterIds() {
    filterIdCount_ = 0;
}

bool SWCANDriver::isFilteredId(uint32_t id) const {
    if (filterIdCount_ == 0) return true;  // Sin filtro = todo pasa
    for (uint8_t i = 0; i < filterIdCount_; i++)
        if (filterIds_[i] == id) return true;
    return false;
}

void SWCANDriver::setDefaultTDMFilter() {
    clearFilterIds();
    // ── IDs críticos para análisis TDM Suzuki XL7 ──
    addFilterId(0x621);  // TDM Presence
    addFilterId(0x641);  // TDM Keep-alive
    addFilterId(0x241);  // BCM Challenge
    addFilterId(0x244);  // BCM Security
    addFilterId(0x1F1);  // Ignition
    addFilterId(0x1F9);  // Security Status
    addFilterId(0x0F8);  // Immobilizer
    addFilterId(0x3F9);  // BCM Status
    addFilterId(0x4D1);  // KL TDM Start
    addFilterId(0x4D2);  // KL BCM Challenge
    addFilterId(0x4D3);  // KL TDM Response
    addFilterId(0x4D4);  // KL BCM Confirm
    addFilterId(0x7E0);  // UDS Request
    addFilterId(0x7E8);  // UDS Response
    addFilterId(0x4E0);  // VIN Broadcast
    Serial.printf("[SWCAN] Monitor filter ON — %u IDs watchados\n", filterIdCount_);
}

// ═══════════════════════════════════════════════════════════════
//  STATS SNAPSHOT — Read-only copy
// ═══════════════════════════════════════════════════════════════

SWCANStats SWCANDriver::getStats() const {
    SWCANStats s{};
    s.framesRx   = framesRx_;
    s.framesTx   = framesTx_;
    s.errors     = errors_;
    s.busOffCount = busOffCount_;
    s.consecutiveTimeouts = consecutiveTimeouts_;
    s.queuePurgeCount = queuePurgeCount_;
    s.hvWakeUpCount = hvWakeUpCount_;
    s.lastRxMs   = lastRxMs_;
    s.speed      = speed_;
    s.initialized = initialized_;
    // ── TWAI HW status ──
    if (initialized_) {
        twai_status_info_t info;
        if (twai_get_status_info(&info) == ESP_OK) {
            s.twaiTxErr   = info.tx_error_counter;
            s.twaiRxErr   = info.rx_error_counter;
            s.twaiState   = (uint32_t)info.state;
            s.twaiMsgsToTx = info.msgs_to_tx;
            s.twaiMsgsToRx = info.msgs_to_rx;
        }
    }
    return s;
}

// ═══════════════════════════════════════════════════════════════
//  TX DIRECT MODE — Control manual y probe empírico
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::forceTxDirect(bool on) {
    txWorksDirect_ = on;
    Serial.printf("[SWCAN] TX mode forzado → %s\n",
        on ? "DIRECTO (frames al bus real)" : "LOOPBACK (frames simulados)");
}

bool SWCANDriver::probeTxDirect() {
    if (!initialized_ || !driverInstalled_) {
        Serial.println("[SWCAN PROBE] Driver no inicializado");
        return false;
    }

    Serial.println("[SWCAN PROBE] Enviando frame de prueba en modo directo...");

    // Asegurar RX en real
    switchRxToReal();

    // Enviar frame diagnóstico (OBD broadcast, inocuo)
    twai_message_t probe = {};
    probe.identifier       = 0x7DF;
    probe.data_length_code = 2;
    probe.extd = 0;
    probe.rtr  = 0;
    probe.self = 0;  // Bit monitoring real
    probe.data[0] = 0x01;
    probe.data[1] = 0x00;

    esp_err_t txErr = twai_transmit(&probe, pdMS_TO_TICKS(100));
    if (txErr != ESP_OK) {
        Serial.printf("[SWCAN PROBE] twai_transmit falló: %s\n", esp_err_to_name(txErr));
        return false;
    }

    // Esperar procesamiento (~5ms a 33.3kbps)
    delay(15);

    twai_status_info_t st;
    if (twai_get_status_info(&st) != ESP_OK) {
        Serial.println("[SWCAN PROBE] No se pudo leer estado TWAI");
        return false;
    }

    bool ok = (st.state == TWAI_STATE_RUNNING);
    Serial.printf("[SWCAN PROBE] Resultado: state=%d TEC=%lu → %s\n",
        st.state, st.tx_error_counter,
        ok ? "TX DIRECTO OK ✓" : "BUS-OFF / ERROR ✗");

    if (!ok) {
        // Recuperar de bus-off
        if (st.state == TWAI_STATE_BUS_OFF) {
            twai_initiate_recovery();
            delay(100);
        }
        twai_get_status_info(&st);
        if (st.state != TWAI_STATE_RUNNING) {
            twai_stop();
            twai_start();
            delay(10);
        }
        switchRxToReal();
    }

    // Flush RX
    twai_message_t flush;
    while (twai_receive(&flush, 0) == ESP_OK) { /* flush */ }

    txWorksDirect_ = ok;
    return ok;
}

// ═══════════════════════════════════════════════════════════════
//  CONTROL DE ENERGÍA (TJA1054T Datasheet Table 5)
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::standby() {
    if (!initialized_) return;
    twai_stop();
    // Sleep mode: STB=LOW, EN=LOW (Table 5 TJA1054T)
    digitalWrite(pins_.stb, LOW);
    digitalWrite(pins_.en, LOW);
    Serial.println("[SWCAN] Sleep (STB=LOW, EN=LOW, TWAI detenido)");
}

void SWCANDriver::wakeup() {
    if (!initialized_) return;
    // Normal mode: STB=HIGH, EN=HIGH (Datasheet Table 5 TJA1054T)
    digitalWrite(pins_.stb, HIGH);
    digitalWrite(pins_.en, HIGH);
    delay(50);
    // Usar restartTWAI() que maneja cualquier estado del TWAI
    restartTWAI();
    Serial.println("[SWCAN] Normal (STB=HIGH, EN=HIGH, TWAI activo)");
}

// ═══════════════════════════════════════════════════════════════
//  ESTADO / DEBUG
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::printStatus() {
    Serial.println("\n[SWCAN Status]");
    Serial.printf("  Driver:     %s\n", initialized_ ? "TWAI + TJA1054T" : "NO INIT");
    Serial.printf("  Baudrate:   %s\n", getSpeedName());
    Serial.printf("  Frames RX:  %u\n", framesRx_);
    Serial.printf("  Frames TX:  %u\n", framesTx_);
    Serial.printf("  Errores:    %u\n", errors_);
    Serial.printf("  TX timeout: %u (consecutivos)\n", consecutiveTimeouts_);
    Serial.printf("  Bus-off:    %u\n", busOffCount_);
    Serial.printf("  HV wakeups: %u\n", hvWakeUpCount_);
    if (lastRxMs_ > 0) {
        Serial.printf("  Ultimo RX:  hace %lu ms\n", millis() - lastRxMs_);
    }

    // Estado pines TJA1054T (HAL)
    bool errActive = !digitalRead(pins_.err);
    Serial.printf("  Pins: STB=%d(GPIO%d) EN=%d(GPIO%d) WAKE(GPIO%d) ERR=%s(GPIO%d)\n",
        digitalRead(pins_.stb), pins_.stb,
        digitalRead(pins_.en), pins_.en,
        pins_.wake,
        errActive ? "ACTIVO" : "OK", pins_.err);

    // Estado TWAI
    if (driverInstalled_) {
        twai_status_info_t status;
        if (twai_get_status_info(&status) == ESP_OK) {
            const char* states[] = {"STOPPED","RUNNING","BUS_OFF","RECOVERING"};
            Serial.printf("  TWAI state: %s\n",
                status.state < 4 ? states[status.state] : "UNKNOWN");
            Serial.printf("  TX err cnt: %u\n", status.tx_error_counter);
            Serial.printf("  RX err cnt: %u\n", status.rx_error_counter);
            Serial.printf("  TX pending: %u\n", status.msgs_to_tx);
            Serial.printf("  RX pending: %u\n", status.msgs_to_rx);
        }
    }
}

// ═══════════════════════════════════════════════════════════════
//  DIAGNOSE HARDWARE — Test completo de GPIO + transceiver
//  Para verificar con multímetro/osciloscopio
// ═══════════════════════════════════════════════════════════════

void SWCANDriver::diagnoseHardware() {
    Serial.println("\n╔══════════════════════════════════════════════════════╗");
    Serial.println("║  SWCAN HARDWARE DIAGNOSTIC — TJA1054T               ║");
    Serial.println("╠══════════════════════════════════════════════════════╣");

    // ── 1. Leer estado actual de todos los pines ──
    Serial.println("║ 1. ESTADO ACTUAL DE GPIO:");
    Serial.printf("║   STB  (GPIO%2d): %s  [esperado: LOW para Normal]\n",
        pins_.stb, digitalRead(pins_.stb) ? "HIGH(STANDBY!)" : "LOW(NORMAL)");
    Serial.printf("║   EN   (GPIO%2d): %s  [esperado: HIGH para Normal]\n",
        pins_.en, digitalRead(pins_.en) ? "HIGH" : "LOW");
    Serial.printf("║   WAKE (GPIO%2d): %s  [esperado: HIGH = inactivo]\n",
        pins_.wake, digitalRead(pins_.wake) ? "HIGH" : "LOW");
    Serial.printf("║   ERR  (GPIO%2d): %s  [ACTIVO=LOW = fault detect]\n",
        pins_.err, digitalRead(pins_.err) ? "HIGH(OK)" : "LOW(FAULT)");
    Serial.printf("║   TX   (GPIO%2d): (TWAI controlled)\n", pins_.tx);
    Serial.printf("║   RX   (GPIO%2d): (TWAI controlled)\n", pins_.rx);

    // ── 2. Test WAKE pin toggle ──
    Serial.println("╠══════════════════════════════════════════════════════╣");
    Serial.println("║ 2. TEST WAKE PIN — Medir voltaje en GPIO con multímetro:");
    Serial.printf("║   WAKE = HIGH (3.3V)...\n");
    digitalWrite(pins_.wake, HIGH);
    delay(500);
    Serial.printf("║   → GPIO%d leído: %s\n", pins_.wake,
        digitalRead(pins_.wake) ? "HIGH(3.3V)" : "LOW(0V)");

    Serial.printf("║   WAKE = LOW (0V)...\n");
    digitalWrite(pins_.wake, LOW);
    delay(500);
    Serial.printf("║   → GPIO%d leído: %s\n", pins_.wake,
        digitalRead(pins_.wake) ? "HIGH(3.3V)" : "LOW(0V)");

    // Restaurar WAKE=HIGH (inactivo)
    digitalWrite(pins_.wake, HIGH);

    // ── 3. Test STB/EN modes ──
    Serial.println("╠══════════════════════════════════════════════════════╣");
    Serial.println("║ 3. TEST MODOS TJA1054T:");

    // Normal mode (STB=HIGH, EN=HIGH per Table 5)
    digitalWrite(pins_.stb, HIGH);
    digitalWrite(pins_.en, HIGH);
    delay(100);
    bool errNorm = !digitalRead(pins_.err);
    Serial.printf("║   NORMAL  (STB=HIGH, EN=HIGH): ERR=%s\n",
        errNorm ? "FAULT(esperado en SWCAN sin CANL)" : "OK");

    // Goto-sleep command (STB=LOW, EN=HIGH per Table 5) — transitional
    digitalWrite(pins_.stb, LOW);
    delay(100);
    bool errStby = !digitalRead(pins_.err);
    Serial.printf("║   GO-SLEEP(STB=LOW,  EN=HIGH): ERR=%s\n",
        errStby ? "FAULT" : "OK");

    // Sleep/Standby mode (STB=LOW, EN=LOW per Table 5)
    digitalWrite(pins_.en, LOW);
    delay(100);
    bool errSlp = !digitalRead(pins_.err);
    Serial.printf("║   SLEEP   (STB=LOW,  EN=LOW):  ERR=%s\n",
        errSlp ? "FAULT" : "OK");

    // Restaurar Normal (STB=HIGH, EN=HIGH per Table 5)
    digitalWrite(pins_.stb, HIGH);
    digitalWrite(pins_.en, HIGH);
    delay(50);

    // ── 4. Estado TWAI ──
    Serial.println("╠══════════════════════════════════════════════════════╣");
    Serial.println("║ 4. ESTADO TWAI CONTROLLER:");
    Serial.printf("║   Instalado: %s | Speed: %s\n",
        driverInstalled_ ? "SI" : "NO", getSpeedName());
    if (driverInstalled_) {
        twai_status_info_t st;
        if (twai_get_status_info(&st) == ESP_OK) {
            const char* states[] = {"STOPPED","RUNNING","BUS_OFF","RECOVERING"};
            Serial.printf("║   State: %s | TX_ERR:%u RX_ERR:%u\n",
                st.state < 4 ? states[st.state] : "?",
                st.tx_error_counter, st.rx_error_counter);
            Serial.printf("║   TX queue: %u | RX queue: %u\n",
                st.msgs_to_tx, st.msgs_to_rx);
        }
    }

    // ── 5. Estadísticas ──
    Serial.println("╠══════════════════════════════════════════════════════╣");
    Serial.printf("║ 5. STATS: TX:%lu RX:%lu ERR:%lu BusOff:%lu HV:%lu Purge:%lu\n",
        framesTx_, framesRx_, errors_, busOffCount_, hvWakeUpCount_, queuePurgeCount_);

    // ── 6. Advertencia HV ──
    Serial.println("╠══════════════════════════════════════════════════════╣");
    Serial.println("║ ⚠ IMPORTANTE — HV WAKE-UP:");
    Serial.println("║   El TJA1054T NO genera 12V HV en CANH.");
    Serial.println("║   GPIO WAKE solo produce 0V/3.3V.");
    Serial.println("║   Para HV real necesitas:");
    Serial.println("║   A) MOSFET externo: GPIO4 → Gate N-CH → Vbat(12V) → CANH");
    Serial.println("║   B) Transceiver con HV: NCV7356 o MCP2004");
    Serial.println("║   C) Bypass: Si llave ON, ECUs ya despiertas (skipHv)");
    Serial.println("╚══════════════════════════════════════════════════════╝\n");
}

// ═══════════════════════════════════════════════════════════════
//  SELF-TEST — Loopback: TX→TJA1054T→CANH→TJA1054T→RXD→GPIO
//  Verifica que el path completo TX↔RX funciona.
//  En TWAI_MODE_NO_ACK, el frame TX debería ser eco-recibido
//  por el mismo controlador a través del transceiver.
// ═══════════════════════════════════════════════════════════════

bool SWCANDriver::selfTest() {
    if (!initialized_ || !driverInstalled_) {
        Serial.println("[SWCAN TEST] ERROR: Driver no inicializado");
        return false;
    }

    Serial.println("\n╔══════════════════════════════════════════════════════╗");
    Serial.println("║  SWCAN SELF-TEST — Loopback TX→RX                   ║");
    Serial.println("╠══════════════════════════════════════════════════════╣");

    // ── Test 1: Verificar nivel eléctrico en GPIO RX ──
    Serial.println("║ TEST 1: Nivel eléctrico GPIO RX (lectura directa)");
    // Leer GPIO16 como input digital para ver qué nivel hay
    // TWAI lo controla, pero podemos verificar si hay actividad
    twai_status_info_t stPre;
    twai_get_status_info(&stPre);
    Serial.printf("║   TWAI PRE: state=%d TxErr=%u RxErr=%u rx_pending=%u\n",
        stPre.state, stPre.tx_error_counter, stPre.rx_error_counter, stPre.msgs_to_rx);

    // ── Test 2: Drenar cola RX ──
    Serial.println("║ TEST 2: Drenando cola RX...");
    twai_message_t flush;
    uint8_t drained = 0;
    while (twai_receive(&flush, 0) == ESP_OK && drained < 64) drained++;
    Serial.printf("║   Drenados: %d frames\n", drained);

    // ── Test 3: Enviar frame de test ──
    Serial.println("║ TEST 3: Enviando frame test ID=0x7FF DLC=2 [0xAA 0x55]");
    twai_message_t txMsg = {};
    txMsg.identifier = 0x7FF;
    txMsg.data_length_code = 2;
    txMsg.data[0] = 0xAA;
    txMsg.data[1] = 0x55;

    esp_err_t txErr = twai_transmit(&txMsg, pdMS_TO_TICKS(200));
    if (txErr != ESP_OK) {
        Serial.printf("║   ✗ TX FALLÓ: %s (0x%X)\n", esp_err_to_name(txErr), txErr);
        Serial.println("║   Posible causa: TWAI en BUS_OFF o cola llena");
        Serial.println("╚══════════════════════════════════════════════════════╝\n");
        return false;
    }
    Serial.println("║   ✓ TX OK — esperando echo en RX...");

    // ── Test 4: Esperar echo (hasta 500ms) ──
    Serial.println("║ TEST 4: Esperando self-echo (500ms timeout)...");
    twai_message_t rxMsg;
    bool gotEcho = false;
    uint32_t t0 = millis();
    while (millis() - t0 < 500) {
        if (twai_receive(&rxMsg, pdMS_TO_TICKS(50)) == ESP_OK) {
            Serial.printf("║   ★ RX! ID:0x%03lX DLC:%d Data:",
                (unsigned long)rxMsg.identifier, rxMsg.data_length_code);
            for (int i = 0; i < rxMsg.data_length_code; i++)
                Serial.printf(" %02X", rxMsg.data[i]);
            Serial.println();
            if (rxMsg.identifier == 0x7FF && rxMsg.data[0] == 0xAA) {
                gotEcho = true;
                break;
            }
        }
    }

    // ── Test 5: Estado TWAI post-test ──
    twai_status_info_t stPost;
    twai_get_status_info(&stPost);
    Serial.println("╠══════════════════════════════════════════════════════╣");
    Serial.printf("║ TWAI POST: state=%d TxErr=%u RxErr=%u rx_pending=%u\n",
        stPost.state, stPost.tx_error_counter, stPost.rx_error_counter, stPost.msgs_to_rx);

    // ── Diagnóstico ──
    Serial.println("╠══════════════════════════════════════════════════════╣");
    if (gotEcho) {
        Serial.println("║ ★ RESULTADO: PASS — Self-echo recibido");
        Serial.println("║   → TX y RX funcionan. Path: ESP32→TJA1054T→CANH→RXD→ESP32");
        Serial.println("║   → Si BCM no responde, problema es EXTERNO (cable/ECU)");
    } else {
        Serial.println("║ ✗ RESULTADO: FAIL — NO se recibió self-echo");
        Serial.println("║");
        if (stPost.rx_error_counter > stPre.rx_error_counter) {
            Serial.println("║   RxErr INCREMENTÓ → hay señal pero corrupta/timing malo");
            Serial.println("║   → Verificar: velocidad 33.3k, terminación bus, cable largo");
        } else if (stPost.tx_error_counter > stPre.tx_error_counter) {
            Serial.println("║   TxErr INCREMENTÓ → problema en el path TX");
            Serial.println("║   → Verificar: GPIO17 conectado a TJA1054T pin TXD");
        } else {
            Serial.println("║   TxErr=0 RxErr=0 → GPIO16(RX) NO ve señal eléctrica");
            Serial.println("║   CAUSAS PROBABLES:");
            Serial.println("║   1) GPIO16 NO conectado a TJA1054T pin RXD");
            Serial.println("║   2) TJA1054T sin alimentación (VCC/GND)");
            Serial.println("║   3) TJA1054T dañado o en modo incorrecto");
            Serial.println("║   4) Soldadura fría / trace cortado en PCB");
            Serial.println("║");
            Serial.println("║   VERIFICAR CON MULTÍMETRO:");
            Serial.printf("║   - TJA1054T VCC (pin 3): debe ser 3.3V o 5V\n");
            Serial.printf("║   - TJA1054T GND (pin 2): debe ser 0V\n");
            Serial.printf("║   - GPIO17 → TJA1054T TXD (pin 1): conectado?\n");
            Serial.printf("║   - GPIO16 ← TJA1054T RXD (pin 4): conectado?\n");
            Serial.printf("║   - TJA1054T CANH (pin 7): voltaje ~2.5V idle\n");
        }
    }
    Serial.println("╚══════════════════════════════════════════════════════╝\n");
    return gotEcho;
}
