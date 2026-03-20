/*
 * SWCAN_Driver.h — TJA1054T SWCAN via ESP32-S3 TWAI Controller
 * ThuleTech HackTools v5.3
 *
 * ═══ ARQUITECTURA CORREGIDA ═══
 * El TJA1054T es un TRANSCEIVER CAN (ISO 11898-3, fault-tolerant).
 * Sus pines TXD/RXD llevan señales CAN a nivel de bit (NRZ con bit
 * stuffing, CRC, ACK), NO son UART.
 *
 * Usamos el controlador TWAI nativo del ESP32-S3 conectado a:
 *   - TWAI TX (GPIO 17) → TJA1054T TXD (pin 2, input al transceiver)
 *   - TWAI RX (GPIO 16) ← TJA1054T RXD (pin 3, output del transceiver)
 *     NOTE: PSRAM OPI usa GPIO33-37, GPIO16 está libre.
 *
 * El TJA1054T opera en modo single-wire (solo CANH conectado al
 * OBD-II pin 1). El transceiver auto-detecta la falta de CANL y
 * conmuta a modo single-wire. ERR debe estar HIGH (limpio).
 * Si ERR=LOW → TXD dominant timeout → transmisor deshabilitado.
 * El fix en configurePins() previene esto forzando GPIO17 HIGH
 * ANTES de que TJA1054T entre a Normal mode.
 *
 * Control de modo (Datasheet TJA1054T Table 5, NXP Rev.4):
 *   Normal:        STB=HIGH, EN=HIGH (11) → TX + RX habilitados
 *   Power-on STB:  STB=HIGH, EN=LOW  (10) → Leer power-on flag
 *   Goto-sleep:    STB=LOW,  EN=HIGH (01) → Transición a sleep
 *   Standby/Sleep: STB=LOW,  EN=LOW  (00) → Bajo consumo
 *
 * ═══ DUAL-SPEED ═══
 *   SWCAN_33K: 33.3 kbps (GMLAN low-speed, default)
 *              BRP=120, TSEG1=15, TSEG2=4 → 80M/(120×20) = 33333
 *   SWCAN_83K: 83.3 kbps (GM high-speed SWCAN fallback)
 *              BRP=48, TSEG1=15, TSEG2=4 → 80M/(48×20) = 83333
 *
 * ═══ HAL ABSTRACTION ═══
 *   SWCANPins struct permite configurar GPIOs sin tocar el driver.
 */
#ifndef SWCAN_DRIVER_H
#define SWCAN_DRIVER_H

#include <Arduino.h>
#include "GPIO_CONFIGURATION.h"
#include "core/ICanBus.h"

// ═══ Velocidades SWCAN ═══
enum SWCANSpeed : uint8_t {
    SWCAN_33K = 0,   // 33.3 kbps — GMLAN low-speed (default)
    SWCAN_83K = 1    // 83.3 kbps — GM high-speed SWCAN fallback
};

// ═══ HAL: Pines TJA1054T ═══
struct SWCANPins {
    int8_t stb  = GPIO_SWCAN_STB;   // Standby (7)
    int8_t en   = GPIO_SWCAN_EN;    // Enable  (42)
    int8_t wake = GPIO_SWCAN_WAKE;  // Wake    (4)
    int8_t err  = GPIO_SWCAN_ERR;   // Error   (5)
    int8_t tx   = GPIO_SWCAN_TX;    // TX      (17)
    int8_t rx   = GPIO_SWCAN_RX;    // RX      (16)
};

// ═══ Estadísticas SWCAN (read-only snapshot) ═══
struct SWCANStats {
    uint32_t framesRx;
    uint32_t framesTx;
    uint32_t errors;
    uint32_t busOffCount;
    uint32_t consecutiveTimeouts;
    uint32_t queuePurgeCount;
    uint32_t hvWakeUpCount;
    uint32_t lastRxMs;
    SWCANSpeed speed;
    bool     initialized;
    // ── TWAI HW status (diagnóstico) ──
    uint32_t twaiTxErr;       // TX error counter del controlador TWAI
    uint32_t twaiRxErr;       // RX error counter del controlador TWAI
    uint32_t twaiState;       // 0=STOPPED,1=RUNNING,2=BUS_OFF,3=RECOVERING
    uint32_t twaiMsgsToTx;    // Mensajes pendientes en cola TX
    uint32_t twaiMsgsToRx;    // Mensajes pendientes en cola RX
};

class SWCANDriver : public ICanBus {
public:
    SWCANDriver();
    explicit SWCANDriver(const SWCANPins& pins);

    bool begin(SWCANSpeed speed = SWCAN_33K);
    bool sendMessage(uint32_t id, uint8_t *data, uint8_t len) override;
    bool readMessage(uint32_t &id, uint8_t *data, uint8_t &len) override;
    bool isInitialized() override { return initialized_; }
    void standby();
    void wakeup();
    void printStatus();

    // ── Velocidad ──
    SWCANSpeed getSpeed() const { return speed_; }
    const char* getSpeedName() const { return speed_ == SWCAN_83K ? "83.3 kbps" : "33.3 kbps"; }
    bool changeSpeed(SWCANSpeed newSpeed);  // Re-init TWAI a nueva velocidad

    // ── High Voltage Wake-Up (TJA1054T pin 7 WAKE) ──
    bool hvWakeUp(uint32_t pulse_ms = 100, uint32_t settle_ms = 50);
    void setHvPulseMs(uint32_t ms)  { hvPulseMs_  = (ms < 10) ? 10 : (ms > 500 ? 500 : ms); }
    void setHvSettleMs(uint32_t ms) { hvSettleMs_ = (ms < 5)  ? 5  : (ms > 200 ? 200 : ms); }
    uint32_t getHvPulseMs()  const { return hvPulseMs_; }
    uint32_t getHvSettleMs() const { return hvSettleMs_; }

    // ── TX Queue Purge (forzar limpieza) ──
    void purgeTransmitQueue();

    // ── Auto-switch control ──
    void setInhibitAutoSwitch(bool v) { inhibitAutoSwitch_ = v; }

    // ── Bus-off control ──
    bool isBusOffStopped() const { return busOffStopped_; }
    void resetBusOff();  // Reset bus-off state y reintentar (usar tras cooldown)

    // ── Stats snapshot ──
    SWCANStats getStats() const;

    // ── Hardware diagnostic ──
    void diagnoseHardware();  // Test cada GPIO + leer niveles + TWAI status
    bool selfTest();          // Loopback test: TX→TJA1054T→RX echo

    // ── HAL: obtener config de pines ──
    const SWCANPins& getPins() const { return pins_; }

    // ── Sniff mode: imprime TODOS los RX sin filtro ──
    void setSniffMode(bool on) { sniffMode_ = on; }
    bool getSniffMode() const { return sniffMode_; }
    void setSuppressLog(bool s) override { suppressLog_ = s; }

    // ── Monitor Filter: solo imprime IDs de interés ──
    enum LogLevel : uint8_t {
        LOG_ALL   = 0,  // Imprimir TODO (sniff clásico)
        LOG_SMART = 1,  // Solo IDs de interés + TX throttled
        LOG_QUIET = 2,  // Solo eventos importantes (challenge, errors)
        LOG_OFF   = 3   // No imprimir nada
    };
    void setLogLevel(LogLevel lv) { logLevel_ = lv; }
    LogLevel getLogLevel() const { return logLevel_; }
    void addFilterId(uint32_t id);
    void removeFilterId(uint32_t id);
    void clearFilterIds();
    void setDefaultTDMFilter();  // Preset: IDs relevantes para TDM Suzuki
    uint8_t getFilterIdCount() const { return filterIdCount_; }
    void setTxLogInterval(uint32_t ms) { txLogIntervalMs_ = ms; }  // Throttle TX log

    // ── TX Direct mode ──
    bool isTxDirect() const { return txWorksDirect_; }
    void forceTxDirect(bool on);   // Forzar modo TX (true=directo, false=loopback)
    bool probeTxDirect();          // Probe empírico: enviar frame y verificar bus-off

    // ── Diagnóstico: estado interno del driver ──
    bool isInLoopback() const { return txLoopback_; }
    bool isRxStuckLow() const { return rxStuckLow_; }

    // ── GPIO Matrix RX switching (público para diagnóstico) ──
    void switchRxToLoopback();  // TWAI RX → GPIO TX (para transmitir)
    void switchRxToReal();      // TWAI RX → GPIO RX real (para recibir del bus)

    // ── TX Pin isolation (FIX: TWAI LISTEN_ONLY drives TXD LOW) ──
    void disconnectTxPin();     // Desconectar GPIO17 de TWAI TX, forzar HIGH
    void reconnectTxPin();      // Reconectar GPIO17 → TWAI TX (para TX mode)
    bool isTxPinDisconnected() const { return txPinDisconnected_; }

    // ── Capture support: nuclear stop/restart de TWAI ──
    void forceStopForCapture();   // Detener TWAI, liberar GPIO TX completamente
    void restoreAfterCapture();   // Reinstalar TWAI en LISTEN_ONLY + reset TJA1054T

private:
    SWCANPins  pins_;
    SWCANSpeed speed_          = SWCAN_33K;
    bool initialized_          = false;
    bool driverInstalled_      = false;
    bool txLoopback_           = false;  // true = RX en GPIO TX (loopback activo)
    bool rxStuckLow_           = false;  // true = GPIO RX LOW al boot → conmutación dinámica
    bool txWorksDirect_        = false;  // true = ERR limpio, TX real sin loopback
    bool txPinDisconnected_    = false;  // true = GPIO17 forzado HIGH, no conectado a TWAI TX

    // ── Internal ──
    void restartTWAI();         // stop+start+PIN_INPUT_ENABLE+loopback
    bool switchToTxMode();      // LISTEN_ONLY → NO_ACK + loopback (para transmitir)
    void switchToListenMode();  // NO_ACK → LISTEN_ONLY (para recibir del bus)
    uint8_t currentMode_  = 2; // 0=NO_ACK, 1=LISTEN_ONLY, 2=uninitialized

    // ── Estadísticas ──
    uint32_t framesRx_   = 0;
    uint32_t framesTx_   = 0;
    uint32_t errors_     = 0;
    uint32_t lastRxMs_   = 0;
    uint32_t lastTxMs_   = 0;  // Para auto-switch NO_ACK → LISTEN_ONLY
    bool     inhibitAutoSwitch_ = false; // true = NO volver a LISTEN_ONLY automáticamente
    uint32_t busOffCount_= 0;
    uint32_t consecutiveTimeouts_ = 0;
    uint32_t queuePurgeCount_ = 0;

    // ── Bus-off protection ──
    bool     busOffStopped_     = false;  // true = límite alcanzado, TX bloqueado
    uint32_t busOffCooldownMs_  = 0;      // timestamp para cooldown auto-retry
    uint32_t lastBusOffLogMs_   = 0;      // throttle de logs bus-off
    static constexpr uint32_t BUS_OFF_LIMIT    = 10;
    static constexpr uint32_t BUS_OFF_COOLDOWN = 30000; // 30s cooldown antes de auto-retry
    static constexpr uint32_t BUS_OFF_LOG_INTERVAL = 10000; // log cada 10s max

    // ── TX Throttle (cola no drena → capa física con problemas) ──
    bool     txThrottled_        = false;
    uint32_t txThrottleUntilMs_  = 0;
    static constexpr uint32_t TX_THROTTLE_COOLDOWN = 10000; // 10s pausa
    static constexpr uint32_t TX_SATURATE_LIMIT    = 3;     // purgas antes de throttle

    // ── HV Wake-Up config ──
    uint32_t hvPulseMs_  = 100;
    uint32_t hvSettleMs_ = 50;
    uint32_t hvWakeUpCount_ = 0;
    bool     hvWakeDone_    = false;  // true = ya enviamos HV wake en esta sesión
    bool     sniffMode_     = true;   // raw RX print (siempre ON)
    bool     suppressLog_   = false;  // Suppress RX log during IsoTP ops

    // ── Monitor Filter ──
    LogLevel logLevel_       = LOG_SMART;  // default: throttle IDs rutinarios
    static constexpr uint8_t MAX_FILTER_IDS = 24;
    uint32_t filterIds_[MAX_FILTER_IDS] = {};
    uint8_t  filterIdCount_  = 0;
    uint32_t txLogIntervalMs_ = 5000;  // Throttle: log TX resumen cada 5s
    uint32_t lastTxLogMs_     = 0;
    uint32_t txLogSuppressed_ = 0;     // Conteo de TX logs suprimidos
    bool isFilteredId(uint32_t id) const;

    // ── RX Frame Callback (para broadcast capture sin dependencia circular) ──
    typedef void (*RxFrameCallback)(void* ctx, uint32_t id, const uint8_t* data, uint8_t len);
    RxFrameCallback rxCallback_    = nullptr;
    void*           rxCallbackCtx_ = nullptr;
public:
    void setRxCallback(RxFrameCallback cb, void* ctx) { rxCallback_ = cb; rxCallbackCtx_ = ctx; }
private:

    // ── RX Sniff Rate-Limiting (tabla per-ID para broadcast cycling) ──
    struct SniffEntry {
        uint32_t id;
        uint8_t  data[8];
        uint8_t  len;
        uint32_t count;        // Frames suprimidos desde último print
        uint32_t lastPrintMs;  // Cuándo se imprimió este ID
    };
    static constexpr uint8_t  SNIFF_TABLE_SIZE      = 40;
    static constexpr uint32_t SNIFF_DEDUP_WINDOW     = 10000; // Suprimir duplicados 10s
    static constexpr uint32_t SNIFF_SUMMARY_INTERVAL = 30000; // Resumen global cada 30s
    SniffEntry sniffTable_[SNIFF_TABLE_SIZE] = {};
    uint8_t    sniffTableCount_     = 0;
    uint32_t   sniffTotalSuppressed_= 0;
    uint32_t   lastSniffSummaryMs_  = 0;

    // ── Internos ──
    bool installTWAI(SWCANSpeed speed);   // Instalar TWAI con timing específico
    void configurePins();                  // Setup GPIO via HAL
    void forceUninstallTWAI();             // Desinstalar TWAI desde cualquier estado
};

#endif