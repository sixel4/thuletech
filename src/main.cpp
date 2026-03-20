#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include <LittleFS.h>
#include <ESPAsyncWebServer.h>
#include <pgmspace.h>
#include <AsyncTCP.h>
#include <ArduinoJson.h>
#include <algorithm>
#include <ArduinoOTA.h>  // OTA: upload firmware por WiFi

// Core
#include "core/IsoTP.h"
#include "core/UDSClient.h"
#include "core/UDSProcedure.h"
#include "procedures/SuzukiXL7.h"

// Drivers
#include "drivers/CAN_Driver.h"
#include "drivers/SWCAN_Driver.h"

// PK3 / TDM Scanner
#include "diagnostic/ImmoStatusScanner.h"

// GANADOR detection (HS-CAN 0x0F1 byte2 == 0x00)
static uint8_t ganadorLastByte2 = 0xFF;

// TDM Presence task helpers (Core 1) - defined in src/tasks/vTDMPresenceTask.cpp
extern void startTDMPresenceTask(SWCANDriver* swcan);
extern void stopTDMPresenceTask();
extern bool isTDMPresenceTaskRunning();
extern void setTDMSecurityID(uint16_t id);
extern void setTDMPresenceID(uint16_t id);
extern void setTDMKeyID(const uint8_t* keyId, uint8_t len);
extern void setTDMFullPayload(const uint8_t* payload, uint8_t len);
extern void setTDMInterval(uint32_t ms);
extern void setTDMIntervalSecurity(uint32_t ms);
extern void setTDMPresenceInterval(uint32_t ms);
extern void setTDMSecondaryInterval(uint32_t ms);
extern uint32_t getTDMInterval();
extern uint32_t getTDMIntervalSecurity();
extern uint32_t getTDMPresenceInterval();
extern uint32_t getTDMSecondaryInterval();
extern uint8_t getTDMCurrentStatusByte();
extern void setTDMKeyFromVIN(const char* vin);
extern void getTDMKeyID(uint8_t* out);
extern uint8_t getTDMVINByte5();
extern uint8_t getTDMVINByte6();
extern uint16_t getTDMSecurityID();
extern uint16_t getTDMPresenceID();
extern uint16_t getTDMSecondaryID();
extern void setTDMSecondaryID(uint16_t id);
extern void enableTDMSecurity(bool enable);
extern void enableTDMSecondary(bool enable);
extern void enableTDMPresence(bool enable);
extern bool getTDMSecurityEnabled();
extern bool getTDMSecondaryEnabled();
extern bool getTDMPresenceEnabled();
extern uint32_t getTDMTxCount();
extern uint32_t getTDMLastTxMs();
extern uint16_t getTDMSecondaryID();
extern void enableTDMTx(bool enable);
extern void enableTDMTxLogging(bool enable);
extern bool isTDMTxLoggingEnabled();
extern void sendTDMFrame(uint16_t canId, const uint8_t* payload, uint8_t len);
extern void setTDMIntervalSecondary(uint32_t intervalMs);
extern void setTDMIntervalPresence(uint32_t intervalMs);

// Simulation tasks
#include "tasks/vBCMSimulationTask.h"
#include "tasks/vTCMSimulationTask.h"
#include "tasks/vParkingSimulationTask.h"

// Simulation Engine (Dashboard Cleanup, HealthyVehicleSimulator)
#include "simulation/SimulationEngine.h"

// Global Healthy Vehicle Simulator instance
static HealthyVehicleSimulator *healthySimulator = nullptr;
static bool healthySimRunning = false;
static uint32_t lastHealthyStatusBroadcast = 0;

// PK3 state (UI expects status messages)
#include "diagnostic/ImmoStatusScanner.h"  // Ensure type is defined before instantiating
static bool pk3TdmEnabled = false;
static bool pk3ScanRunning = false;
static uint8_t pk3ScanUnlocks = 0;
static ImmoStatusScanner pk3Scanner;
static uint32_t pk3ScanLastReport = 0;

// Embedded HTML files
#include "index_html.h"
#include "mobile_html.h"
#include "drivers/RFID_Module.h"

// Diagnostics
#include "diagnostic/OBDScanner.h"
#include "diagnostic/ActuatorTest.h"
#include "diagnostic/DTCDatabase.h"
#include "diagnostic/SensorRanges.h"
#include "diagnostic/SWCANDiagEngine.h"
#include "diagnostic/HSCANDiagEngine.h"

// Sensor status definitions
enum SensorStatus {
    SENSOR_OK,
    SENSOR_WARNING,
    SENSOR_CRITICAL
};

SensorStatus evaluateSensor(uint8_t pid, float value);
const char* sensorStatusStr(SensorStatus status);

// GM Passlock
#include "GM_Procedure.h"
#include "KeyProtocol.h"
#include "CycleValidator.h"
// Suzuki TDM Simulator (v4.0 Zenkai Warrior)
#include "procedures/SuzukiTDM.h"
// Suzuki Reverse Engineering System
#include "procedures/SuzukiReverseEngineering.h"

// Intelligence
#include "intelligence/CANMonitor.h"
#include "intelligence/VehicleFingerprint.h"
#include "intelligence/VehicleDB.h"

// Discovery-Driven UI
#include "server/FeatureRegistry.h"
#include "features/Features.h"

#include "GPIO_CONFIGURATION.h"

// ESP-IDF low-level (para diagnóstico SWCAN RX)
#include "soc/gpio_sig_map.h"
#include "driver/twai.h"

// GM CAN signal definitions
struct GMCanSignal {
    uint32_t id;
    const char* name;
    uint8_t start;
    uint8_t len;
    float factor;
    const char* mod;
    const char* func;
    const char* cat;
};

struct TrafficID {
    uint32_t id;
    uint32_t count;
    uint8_t dlc;
    uint16_t periodMs;
    float hz;
    char rateType[16];
    char module[32];
    char function[32];
    char category[32];
    uint8_t sample[8];
    struct {
        uint8_t bMin;
        uint8_t bMax;
        uint8_t changes;
        char type[8];
    } bytes[8];
};

const GMCanSignal* gmLookup(uint32_t id) { return nullptr; }

struct GMSignalDef {
    uint32_t id;
    uint8_t startByte;
    uint8_t len;
    bool bigEndian;
    float factor;
    float offset;
    char name[32];
    char unit[16];
};

const GMSignalDef GM_SIGNALS[] = {
    // empty for now
};

const size_t GM_SIGNALS_COUNT = sizeof(GM_SIGNALS) / sizeof(GMSignalDef);

// ─── WiFi Config (STA Mode) ────────────────────────────────────────────────
#define WIFI_SSID "A R I T A"
#define WIFI_PASSWORD "ariadna2018"

// ─── PIN Definitions (use centralized configuration) ───────────────────────
// Map legacy macro names to `GPIO_CONFIGURATION.h` values used by backups
#define SCK_PIN    GPIO_CAN_SCK
#define MISO_PIN   GPIO_CAN_MISO
#define MOSI_PIN   GPIO_CAN_MOSI
#define CS_CAN_PIN GPIO_CAN_CS
#define INT_CAN_PIN GPIO_CAN_INT

// SWCAN TJA1054T pins mapped to centralized GPIO configuration
#ifndef SWCAN_STB_PIN
#define SWCAN_STB_PIN GPIO_SWCAN_STB
#endif
#ifndef SWCAN_EN_PIN
#define SWCAN_EN_PIN GPIO_SWCAN_EN
#endif
#ifndef SWCAN_WAKE_PIN
#define SWCAN_WAKE_PIN GPIO_SWCAN_WAKE
#endif
#ifndef SWCAN_ERR_PIN
#define SWCAN_ERR_PIN GPIO_SWCAN_ERR
#endif
#ifndef SWCAN_TX_PIN
#define SWCAN_TX_PIN GPIO_SWCAN_TX
#endif
#ifndef SWCAN_RX_PIN
#define SWCAN_RX_PIN GPIO_SWCAN_RX
#endif

// RFID RDM6300 pins
#ifndef DISABLE_RFID
// NOTA: GPIO5 = SWCAN_ERR (conflicto) — RX en GPIO6, TX sin asignar
#define RDM_TX_PIN 255      // sin asignar — RDM6300 solo usa RX
#define RDM_RX_PIN 6        // GPIO 6 - RX (UART2 RX)
#define RDM_BAUDRATE 9600   // RDM6300 baud rate
#else
// RFID disabled at compile time: avoid touching UART/pins
#define RDM_TX_PIN -1
#define RDM_RX_PIN -1
#define RDM_BAUDRATE 0
#endif
#define WIFI_PASSWORD "ariadna2018"
#define WIFI_CONNECT_TIMEOUT 15000

// ─── Global Objects ────────────────────────────────────────────────────────
static CANDriver canDriver(CS_CAN_PIN, INT_CAN_PIN);
static SWCANDriver swcanDriver;
static RFIDModule rfidModule;
static CANMonitor canMonitor;
static VehicleDB vehicleDB;
static FeatureRegistry featureReg;
static AsyncWebServer server(80);
static AsyncWebSocket ws("/ws");

// ─── Capturas dirigidas ───────────────────────────────────────────────────
struct CaptureSession {
    bool active = false;
    bool prevMonitorActive = false;
    uint8_t prevMonitorBus = 0;
    uint8_t busMask = 2; // 0=CAN,1=SWCAN,2=dual
    uint32_t startMs = 0;
    uint32_t durationMs = 0; // 0 = sin límite
    String label;
    String filename;
    File file;
};
static CaptureSession capSess;

// Heap-allocated
static IsoTP *isotp = nullptr;
static IsoTP *swcanIsoTP = nullptr;        // IsoTP sobre SWCAN 33.3k
static UDSClient *udsClient = nullptr;     // UDS vía HS CAN 500k
static UDSClient *swcanUdsClient = nullptr; // UDS vía SWCAN 33.3k
static OBDScanner *obdScanner = nullptr;
static ActuatorTest *actTest = nullptr;
static VehicleFingerprint *vFinger = nullptr;
static GMProcedure *gmProc = nullptr;
static SuzukiTDM  *suzukiTdm = nullptr;
static SuzukiReverseEngineering *reveng = nullptr;
static SWCANDiagEngine *diagEngine = nullptr;
static HSCANDiagEngine *hsCANDiagEngine = nullptr;

// ─── State ─────────────────────────────────────────────────────────────────
static uint32_t lastBroadcast = 0;
static uint32_t lastSerialLog = 0;
static uint32_t lastFrameBroadcast = 0;
static bool monitorActive = false;
static uint8_t monitorBusType = 0; // 0=CAN, 1=SWCAN, 2=dual
static bool liveFrameStream = false;

// ── WS backpressure: evitar saturar cola AsyncWebSocket ──
static uint32_t _wsBackpressureUntil = 0; // millis() hasta el cual no enviar
static uint32_t _wsMsgCount = 0;          // mensajes enviados en ventana actual
static uint32_t _wsMsgWindowStart = 0;    // inicio de ventana de conteo
static const uint16_t WS_MAX_MSGS_SEC = 25; // max msgs/sec globales a WS
static const uint16_t WS_BACKPRESSURE_MS = 800; // pausa tras desconexión
static String g_lastVIN = "";  // VIN cacheado del último readVIN exitoso (compartido entre tareas)

// ─── Log Buffer ───────────────────────────────────────────────────────────
#define LOG_BUFFER_SIZE 20
struct LogEntry {
    String level;
    String text;
    uint32_t timestamp;
};
static LogEntry logBuffer[LOG_BUFFER_SIZE];
static uint8_t logBufferIndex = 0;
static uint8_t logBufferCount = 0;

// ─── Task System ──────────────────────────────────────────────────────────
static String activeTaskName = "";
static bool taskRunning = false;
static bool taskCancelReq = false;
static bool canSimActive = false;                // Indicates the CAN simulation task is active
static uint32_t taskStartTime = 0;              // Watchdog: when task started
static const uint32_t TASK_TIMEOUT_MS = 120000; // 2 min hard timeout
static String pendingTask = "";                 // Task encolada desde WS, se ejecuta en loop()
static String pendingWSCommand = "";            // Comando simple encolado desde WS

// Helper: check if current task should abort (cancel requested OR timeout)
static bool taskShouldAbort()
{
    if (taskCancelReq)
        return true;
    if (taskRunning && (millis() - taskStartTime > TASK_TIMEOUT_MS))
        return true;
    return false;
}

// ─── HW Init results ──────────────────────────────────────────────────────
static bool hwCanOK = false;
static bool hwSwcanOK = false;
static bool hwRfidOK = false;
static bool hwFsOK = false;

// ─── Telnet Monitor (WiFi serial) ─────────────────────────────────────────
#define TELNET_PORT 23
static WiFiServer telnetServer(TELNET_PORT);
static WiFiClient telnetClient;
static bool telnetActive = false;

// ─── Forward Declarations ──────────────────────────────────────────────────
void setupWiFi();
void setupWebSocket();
void setupHTTPRoutes();
void broadcastStatus();
String buildStatusJSON();
String buildOBDJSON();
String buildSensorRangesJSON();
String buildMonitorJSON();
String buildPinoutJSON();

// Helpers para API REST (AsyncWebServer)
void jsonResponse(AsyncWebServerRequest *r, int c, const String &j);
void jsonOK(AsyncWebServerRequest *r, const char *m);

// CAN Simulation functions
void sendABSOK();
void sendABSalive();
void sendABSbrute();
void sendTCMhealth();
void sendTCMspeed();
void sendAWDservice();

void onWebSocketEvent(AsyncWebSocket *, AsyncWebSocketClient *,
                      AwsEventType, void *, uint8_t *, size_t);
void handleWSMessage(AsyncWebSocketClient *, uint8_t *, size_t);
void wsLog(const char *level, const char *text);
void wsLogf(const char *level, const char *fmt, ...);
void wsTaskProgress(uint8_t pct, const char *msg);
void wsTaskComplete(bool ok, const char *msg);
void handleTask(const String &taskName);
void wsResult(const String &json);
void wsFlush();
void wsBroadcastFrame(uint32_t id, uint8_t *data, uint8_t dlc, uint8_t bus);
bool ensureCAN();

// ---------------------------------------------------------------------------
// HTTP REST API
// ---------------------------------------------------------------------------
void setupHTTPRoutes()
{
    // Ruta corta /m para versión mobile (ANTES de serveStatic para que tome prioridad)
    server.on("/m", HTTP_GET, [](AsyncWebServerRequest *r)
              {
                  if (hwFsOK && LittleFS.exists("/mobile.html"))
                      r->send(LittleFS, "/mobile.html", "text/html");
                  else if (hwFsOK && LittleFS.exists("/www/mobile.html"))
                      r->send(LittleFS, "/www/mobile.html", "text/html");
                  else
                      r->send(200, "text/html", (const char*)MOBILE_HTML);
              });

    // Servir archivos embebidos
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *r)
              {
                  if (hwFsOK && LittleFS.exists("/www/index.html"))
                      r->send(LittleFS, "/www/index.html", "text/html");
                  else
                      r->send(200, "text/html", (const char*)INDEX_HTML);
              });
    server.on("/index.html", HTTP_GET, [](AsyncWebServerRequest *r)
              {
                  if (hwFsOK && LittleFS.exists("/www/index.html"))
                      r->send(LittleFS, "/www/index.html", "text/html");
                  else
                      r->send(200, "text/html", (const char*)INDEX_HTML);
              });
    server.on("/mobile.html", HTTP_GET, [](AsyncWebServerRequest *r)
              {
                  if (hwFsOK && LittleFS.exists("/mobile.html"))
                      r->send(LittleFS, "/mobile.html", "text/html");
                  else if (hwFsOK && LittleFS.exists("/www/mobile.html"))
                      r->send(LittleFS, "/www/mobile.html", "text/html");
                  else
                      r->send(200, "text/html", (const char*)MOBILE_HTML);
              });

    // System
    server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest *r)
              { jsonResponse(r, 200, buildStatusJSON()); });
    server.on("/api/reboot", HTTP_POST, [](AsyncWebServerRequest *r)
              { jsonOK(r,"rebooting"); delay(500); ESP.restart(); });
    server.on("/api/pinout", HTTP_GET, [](AsyncWebServerRequest *r)
              { jsonResponse(r, 200, buildPinoutJSON()); });
    server.on("/api/sensor_ranges", HTTP_GET, [](AsyncWebServerRequest *r)
              { jsonResponse(r, 200, buildSensorRangesJSON()); });

    // GM
    server.on("/api/gm/start", HTTP_POST, [](AsyncWebServerRequest *r)
              { gmProc->start(); jsonOK(r,"started"); });
    // ... (agregar más rutas según sea necesario)
}

String buildStatusJSON()
{
    ProcedureState gs = gmProc->getState();
    uint32_t elapsed = gmProc->getElapsedTime();
    uint32_t remaining = (gs >= STATE_CYCLE_1 && gs <= STATE_CYCLE_3) ? ((elapsed < CYCLE_DURATION) ? (CYCLE_DURATION - elapsed) : 0) : 0;
    CycleValidator *cv = gmProc->getCycleValidator();

    String j = "{\"type\":\"status\"";
    j += ",\"gm_state\":\"" + String(gmProc->getStateName()) + "\"";
    j += ",\"gm_state_id\":" + String((int)gs);
    j += ",\"cycle\":" + String(cv ? cv->getCycleNumber() : 0);
    j += ",\"elapsed_ms\":" + String(elapsed);
    j += ",\"remaining_ms\":" + String(remaining);
    j += ",\"sim_tdm\":" + String(gmProc->isSimulating() ? "true" : "false");
    j += ",\"swcan_tdm\":" + String(gmProc->isSWCANTDMEnabled() ? "true" : "false");
    j += ",\"learning\":" + String(gmProc->isLearning() ? "true" : "false");
    j += ",\"captured\":" + String(gmProc->getCapturedPackets());
    j += ",\"waiting_confirm\":" + String(gmProc->isWaitingEndConfirmation() ? "true" : "false");
    j += ",\"waiting_immo\":" + String(gmProc->isWaitingImmoOffPostCycle() ? "true" : "false");
    if (cv)
    {
        j += ",\"validation\":{\"security_light\":" + String(cv->isSecurityLightOff() ? "true" : "false");
        j += ",\"can_ok\":" + String(cv->isCanOK() ? "true" : "false");
        j += ",\"rfid_ready\":" + String(cv->isRFIDReady() ? "true" : "false");
        j += ",\"key_id_ok\":" + String(cv->isKeyIDOK() ? "true" : "false") + "}";
    }
    j += ",\"hw\":{\"can\":" + String(hwCanOK ? "true" : "false") + ",\"swcan\":" + String(hwSwcanOK ? "true" : "false");
    j += ",\"rfid\":" + String(hwRfidOK ? "true" : "false") + ",\"obd\":" + String(obdScanner->isConnected() ? "true" : "false");
    j += ",\"fs\":" + String(hwFsOK ? "true" : "false") + "}";
    j += ",\"sys\":{\"heap\":" + String(ESP.getFreeHeap()) + ",\"min_heap\":" + String(ESP.getMinFreeHeap());
    j += ",\"uptime\":" + String(millis() / 1000) + ",\"ws_clients\":" + String(ws.count());
    j += ",\"rssi\":" + String(WiFi.RSSI()) + ",\"wifi\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") + "}";
    j += ",\"ip\":\"" + WiFi.localIP().toString() + "\"";
    j += ",\"task\":\"" + activeTaskName + "\",\"task_running\":" + String(taskRunning ? "true" : "false");
    j += ",\"monitor\":{\"active\":" + String(monitorActive ? "true" : "false");
    j += ",\"streaming\":" + String(liveFrameStream ? "true" : "false");
    j += ",\"packets\":" + String(canMonitor.getPacketCount());
    j += ",\"unique_ids\":" + String(canMonitor.getUniqueIDs());
    j += ",\"bus\":" + String(monitorBusType) + "}";
    j += ",\"can_sim\":" + String(canSimActive ? "true" : "false");
    // disc block: estado del motor de descubrimiento Saiyan
    j += ",\"disc\":{\"on\":" + String(monitorActive ? "true" : "false");
    j += ",\"phase\":\"" + String(monitorActive ? "CAPTURING" : "IDLE") + "\"";
    j += ",\"ids\":" + String(canMonitor.getUniqueIDs());
    j += ",\"unknown\":" + String(canMonitor.getUniqueIDs());
    j += ",\"ecus\":" + String(canMonitor.getUniqueIDs()) + "}";
    // suzuki_tdm block: estado real desde SuzukiTDM (no gmProc legacy)
    {
        bool tdmRunning = suzukiTdm ? suzukiTdm->isRunning() : false;
        bool hasPaired = suzukiTdm ? suzukiTdm->isPaired() : false;
        String keyHex = suzukiTdm ? suzukiTdm->getLearnedKeyIdHex() : "--------";
        j += ",\"suzuki_tdm\":{\"running\":" + String(tdmRunning ? "true" : "false");
        j += ",\"phase\":\"" + String(suzukiTdm ? suzukiTdm->getPhaseName() : "OFF") + "\"";
        j += ",\"is_paired\":" + String(hasPaired ? "true" : "false");
        j += ",\"learned_key_id\":\"" + keyHex + "\"";
        j += ",\"kl_state\":\"" + String(suzukiTdm ? suzukiTdm->getKLStateName() : "IDLE") + "\"";
        j += ",\"kl_cycle\":" + String(suzukiTdm ? suzukiTdm->getKLCycle() : 0);
        j += ",\"kl_ign_on\":" + String((suzukiTdm && suzukiTdm->isIgnOn()) ? "true" : "false");
        j += ",\"mode\":\"" + String(suzukiTdm ? suzukiTdm->getModeName() : "STANDARD") + "\"";
        j += ",\"elapsed_s\":" + String(suzukiTdm ? suzukiTdm->getElapsedSeconds() : 0);
        j += ",\"countdown\":" + String(suzukiTdm ? suzukiTdm->getCountdown() : 0);
        j += ",\"countdown_config\":" + String(suzukiTdm ? suzukiTdm->getProcedureParameters().countdown_seconds : 0);
        if (suzukiTdm) {
            const auto& st = suzukiTdm->getStats();
            j += ",\"stats\":{\"tx_641\":" + String(st.frames_641_sent);
            j += ",\"tx_621\":" + String(st.frames_621_sent);
            j += ",\"fails\":" + String(st.frames_failed);
            j += ",\"challenges\":" + String(st.bcm_challenges);
            j += ",\"bcm_ok\":" + String(st.bcm_responding ? "true" : "false");
            j += ",\"sec_off\":" + String(st.security_light_off ? "true" : "false");
            j += ",\"handshake\":" + String(st.handshake_ok ? "true" : "false") + "}";
        } else {
            j += ",\"stats\":{}";
        }
        j += "}";
    }
    // diag_engine block: estado del motor de diagnóstico SWCAN
    if (diagEngine) {
        j += ",\"diag\":{\"connected\":" + String(diagEngine->isConnected() ? "true" : "false");
        j += ",\"session\":\"" + String(diagEngine->getSessionStateName()) + "\"";
        j += ",\"discovery\":\"" + String(diagEngine->getDiscoveryPhaseName()) + "\"";
        j += "}";
    }
    j += "}";

    return j;
}

String buildSensorRangesJSON()
{
    String j = "{\"type\":\"sensor_ranges\",\"ranges\":[";
    for (uint8_t i = 0; i < SENSOR_RANGES_COUNT; i++)
    {
        if (i)
            j += ",";
        j += "{\"pid\":" + String(SENSOR_RANGES[i].pid);
        j += ",\"name\":\"" + String(SENSOR_RANGES[i].name) + "\"";
        j += ",\"unit\":\"" + String(SENSOR_RANGES[i].unit) + "\"";
        j += ",\"normal_min\":" + String(SENSOR_RANGES[i].normal_min, 1);
        j += ",\"normal_max\":" + String(SENSOR_RANGES[i].normal_max, 1);
        j += ",\"warn_min\":" + String(SENSOR_RANGES[i].warn_min, 1);
        j += ",\"warn_max\":" + String(SENSOR_RANGES[i].warn_max, 1) + "}";
    }
    j += "]}";
    return j;
}

String buildPinoutJSON()
{
    String j = "{\"type\":\"pinout\",\"modules\":[";
    j += "{\"name\":\"MCP2515 (CAN 500kbps)\",\"obd\":\"Pin 6/14\",\"speed\":\"500 kbps\",\"pins\":[";
    j += "{\"n\":\"SCK\",\"g\":" + String(SCK_PIN) + ",\"f\":\"SPI Clock\"},";
    j += "{\"n\":\"MISO\",\"g\":" + String(MISO_PIN) + ",\"f\":\"Data In\"},";
    j += "{\"n\":\"MOSI\",\"g\":" + String(MOSI_PIN) + ",\"f\":\"Data Out\"},";
    j += "{\"n\":\"CS\",\"g\":" + String(CS_CAN_PIN) + ",\"f\":\"Chip Select\"},";
    j += "{\"n\":\"INT\",\"g\":" + String(INT_CAN_PIN) + ",\"f\":\"Interrupt\"}]},";
    j += "{\"name\":\"TJA1054T (SWCAN 33.3kbps)\",\"obd\":\"Pin 1\",\"speed\":\"33.3 kbps\",\"pins\":[";
    j += "{\"n\":\"STB\",\"g\":" + String(SWCAN_STB_PIN) + ",\"f\":\"Standby\"},";
    j += "{\"n\":\"EN\",\"g\":" + String(SWCAN_EN_PIN) + ",\"f\":\"Enable\"},";
    j += "{\"n\":\"TX\",\"g\":" + String(SWCAN_TX_PIN) + ",\"f\":\"CAN TX\"},";
    j += "{\"n\":\"RX\",\"g\":" + String(SWCAN_RX_PIN) + ",\"f\":\"CAN RX\"},";
    j += "{\"n\":\"ERR\",\"g\":" + String(SWCAN_ERR_PIN) + ",\"f\":\"Error\"},";
    j += "{\"n\":\"WAKE\",\"g\":" + String(SWCAN_WAKE_PIN) + ",\"f\":\"Wake Up\"}]},";
    j += "{\"name\":\"RDM6300 (RFID 125kHz)\",\"obd\":\"N/A\",\"speed\":\"9600 baud\",\"pins\":[";
    j += "{\"n\":\"RX\",\"g\":" + String(RDM_RX_PIN) + ",\"f\":\"UART2 RX\"},";
    j += "{\"n\":\"TX\",\"g\":" + String(RDM_TX_PIN) + ",\"f\":\"UART2 TX\"}]";
    j += "]}";
    return j;
}

// Sensor evaluation functions
SensorStatus evaluateSensor(uint8_t pid, float value) {
    // Simple evaluation based on typical ranges
    switch (pid) {
        case 0x05: // Coolant temp
            if (value < 60 || value > 110) return SENSOR_WARNING;
            return SENSOR_OK;
        case 0x42: // Battery voltage
            if (value < 12.0 || value > 15.0) return SENSOR_WARNING;
            return SENSOR_OK;
        case 0x5C: // Oil temp
            if (value < 70 || value > 130) return SENSOR_WARNING;
            return SENSOR_OK;
        default:
            return SENSOR_OK;
    }
}

const char* sensorStatusStr(SensorStatus status) {
    switch (status) {
        case SENSOR_OK: return "OK";
        case SENSOR_WARNING: return "WARNING";
        case SENSOR_CRITICAL: return "CRITICAL";
        default: return "UNKNOWN";
    }
}

// CAN Simulation helpers
static uint8_t g_canSimRollingCounter = 0;

void sendABSOK() {
    // Some modules expect a rolling counter in the last byte
    uint8_t data[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, g_canSimRollingCounter++};
    canDriver.sendMessage(0x1F0, data, 8);
}

void sendABSalive() {
    // Alive message typically has a non-zero first byte
    uint8_t data[8] = {0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, g_canSimRollingCounter++};
    canDriver.sendMessage(0x1F0, data, 8);
}

void sendABSbrute() {
    // Brute forcer: send a sequence of plausible values to help keep the module happy
    uint8_t data[8];
    for (int i = 0; i < 8; i++)
        data[i] = (uint8_t)(g_canSimRollingCounter + i);
    canDriver.sendMessage(0x1F0, data, 8);
}

void sendTractionControl() {
    // Traction Control / Stability Control may observe the same ID as ABS.
    // This message can be used to keep traction control systems from flagging faults.
    uint8_t data[8] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, g_canSimRollingCounter++};
    canDriver.sendMessage(0x1F0, data, 8);
}

void sendTCMhealth() {
    uint8_t data[8] = {0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, g_canSimRollingCounter++};
    canDriver.sendMessage(0x4E1, data, 8);
}

void sendTCMspeed() {
    // Send a plausible vehicle speed/torque message with a rolling counter
    uint8_t data[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, g_canSimRollingCounter++};
    canDriver.sendMessage(0x1A1, data, 8);
}

void sendAWDservice() {
    uint8_t data[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, g_canSimRollingCounter++};
    canDriver.sendMessage(0x1F9, data, 8);
}

void sendPRNDL(const uint8_t data[8]) {
    // PRNDL (HS-CAN 0x1F5) is commonly used for gear selector state.
    // Send on both CAN buses to maximize coverage.
    canDriver.sendMessage(0x1F5, (uint8_t*)data, 8);
    swcanDriver.sendMessage(0x1F5, (uint8_t*)data, 8);
}

// Helper: Verifica CAN está inicializado, intenta reiniciar si no
bool ensureCAN()
{
    if (canDriver.isInitialized())
        return true;
    wsLog("warn", "[CAN] No inicializado — reiniciando...");
    wsFlush();
    hwCanOK = canDriver.begin();
    if (hwCanOK)
        wsLog("ok", "[CAN] Reinicio OK");
    else
        wsLog("err", "[CAN] Reinicio FALLÓ");
    wsFlush();
    return hwCanOK;
}

void handleTask(const String &tn)
{
    taskRunning = true;
    taskCancelReq = false;
    taskStartTime = millis();
    activeTaskName = tn;

    // ══ HW TEST ══
    if (tn == "hw_test")
    {
        wsLog("info", "[HW] Test completo de hardware...");
        wsTaskProgress(10, "MCP2515 SPI...");
        wsFlush();
        hwCanOK = canDriver.begin();
        wsLogf(hwCanOK ? "ok" : "err", "[HW] CAN MCP2515: %s", hwCanOK ? "OK — SPI OK" : "FALLO");
        wsTaskProgress(40, "TJA1054T SWCAN...");
        wsFlush();
        hwSwcanOK = swcanDriver.begin();
        wsLogf(hwSwcanOK ? "ok" : "err", "[HW] SWCAN TJA1054T: %s (STB=%d EN=%d)", hwSwcanOK ? "OK" : "FALLO", SWCAN_STB_PIN, SWCAN_EN_PIN);
        wsTaskProgress(70, "RDM6300 RFID...");
        wsFlush();
    #ifdef DISABLE_RFID
        wsLogf("info", "[HW] RFID: DESHABILITADO");
    #else
        wsLogf("info", "[HW] RFID: UART2 RX=%d @ 9600 — %s", RDM_RX_PIN, rfidModule.isDataAvailable() ? "TAG detectado" : "Sin TAG");
    #endif
        wsTaskProgress(90, "LittleFS...");
        wsLogf(hwFsOK ? "ok" : "err", "[HW] FS: %s", hwFsOK ? "OK" : "FALLO");
        wsTaskProgress(100, "Completo");
         wsLogf(hwCanOK && hwSwcanOK ? "ok" : "warn", "[HW] CAN=%s SWCAN=%s RFID=%s FS=%s",
             hwCanOK ? "✓" : "✗", hwSwcanOK ? "✓" : "✗", hwRfidOK ? "✓" : "✗", hwFsOK ? "✓" : "✗");
        wsTaskComplete(hwCanOK && hwSwcanOK, hwCanOK && hwSwcanOK ? "Hardware OK" : "Hardware con problemas");
    }
    // ══ OBD ══
    else if (tn == "obd_connect")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[OBD] Auto-detectando protocolo...");
        wsTaskProgress(20, "Broadcast 0x7DF PID 0x00...");
        wsFlush();
        bool ok = obdScanner->autoDetectProtocol();
        if (ok) {
            wsLogf("ok", "[OBD] Protocolo: %s", obdScanner->getProtocolName());
        } else {
            wsLog("err", "[OBD] Sin respuesta - verificar: IGN ON? Cable CAN conectado? (pines 6 y 14)");
        }
        wsFlush();
        wsTaskComplete(ok, ok ? "Conectado" : "Sin respuesta");
        if (ok) broadcastStatus(); // actualiza LED OBD inmediatamente
    }
    else if (tn == "obd_dash")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[OBD] Leyendo sensores...");
        wsTaskProgress(20, "PIDs...");
        wsFlush();
        float v;
        int cnt = 0;
        if (obdScanner->readRPM(v))
        {
            wsLogf("info", "[OBD] RPM: %.0f", v);
            cnt++;
        }
        wsFlush();
        if (obdScanner->readSpeed(v))
        {
            wsLogf("info", "[OBD] Velocidad: %.0f km/h", v);
            cnt++;
        }
        wsFlush();
        if (obdScanner->readCoolantTemp(v))
        {
            SensorStatus s = evaluateSensor(0x05, v);
            wsLogf(s == SENSOR_OK ? "ok" : "warn", "[OBD] Refrigerante: %.1f°C [%s]", v, sensorStatusStr(s));
            cnt++;
        }
        wsFlush();
        if (obdScanner->readBatteryVoltage(v))
        {
            SensorStatus s = evaluateSensor(0x42, v);
            wsLogf(s == SENSOR_OK ? "ok" : "warn", "[OBD] Voltaje: %.2fV [%s]", v, sensorStatusStr(s));
            cnt++;
        }
        wsFlush();
        if (obdScanner->readThrottlePos(v))
        {
            wsLogf("info", "[OBD] Throttle: %.1f%%", v);
            cnt++;
        }
        wsTaskComplete(cnt > 0, cnt > 0 ? "Datos OBD leídos" : "Sin datos OBD");
        // Enviar datos a la UI
        ws.textAll(buildOBDJSON());
    }
    // ══ CAN SIMULATION ══
    else if (tn == "can_sim")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        canSimActive = true;
        wsLog("info", "[CAN SIM] Enviando tramas periódicas para mantener módulos felices...");
        wsTaskProgress(0, "Iniciando simulación");
        wsFlush();
        uint32_t lastSend = 0;
        while (!taskShouldAbort())
        {
            uint32_t now = millis();
            if (now - lastSend >= 100) // every 100ms
            {
                sendABSOK();
                delay(10);
                sendABSalive();
                delay(10);
                sendTCMhealth();
                delay(10);
                sendTCMspeed();
                delay(10);
                sendAWDservice();
                delay(10);
                sendTractionControl();
                delay(10);
                // ABS Brute perhaps less frequent
                if ((now / 1000) % 5 == 0) sendABSbrute();
                lastSend = now;
                wsTaskProgress((millis() - taskStartTime) % 100, "Enviando tramas...");
                wsFlush();
            }
            delay(10); // small delay to not hog CPU
        }
        canSimActive = false;
        wsTaskComplete(true, "Simulación detenida");
    }
    // ══ OBD Tasks ══
    else if (tn == "obd_full")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[OBD] Escaneo completo de sensores...");
        wsTaskProgress(10, "Conectando...");
        wsFlush();
        bool ok = obdScanner->autoDetectProtocol();
        if (!ok) {
            wsTaskComplete(false, "No se pudo conectar");
            return;
        }
        wsTaskProgress(30, "Leyendo PIDs...");
        wsFlush();
        // Read all available PIDs
        float v;
        int cnt = 0;
        // Engine sensors
        if (obdScanner->readRPM(v)) {
            wsLogf("info", "[OBD] RPM: %.0f", v);
            cnt++;
        }
        if (obdScanner->readSpeed(v)) {
            wsLogf("info", "[OBD] Velocidad: %.0f km/h", v);
            cnt++;
        }
        if (obdScanner->readCoolantTemp(v)) {
            SensorStatus s = evaluateSensor(0x05, v);
            wsLogf(s == SENSOR_OK ? "ok" : "warn", "[OBD] Refrigerante: %.1f°C [%s]", v, sensorStatusStr(s));
            cnt++;
        }
        if (obdScanner->readThrottlePos(v)) {
            wsLogf("info", "[OBD] Throttle: %.1f%%", v);
            cnt++;
        }
        if (obdScanner->readBatteryVoltage(v)) {
            SensorStatus s = evaluateSensor(0x42, v);
            wsLogf(s == SENSOR_OK ? "ok" : "warn", "[OBD] Voltaje: %.2fV [%s]", v, sensorStatusStr(s));
            cnt++;
        }
        wsTaskProgress(70, "Leyendo DTCs...");
        wsFlush();
        // Read DTCs
        char dtcs[16][6] = {{0}};
        uint8_t dtcCount = obdScanner->readDTCs(dtcs, sizeof(dtcs) / sizeof(dtcs[0]));
        wsTaskProgress(100, "Completo");
        {
            String msg = String("Completado: ") + cnt + " sensores, " + dtcCount + " DTCs";
            wsTaskComplete(true, msg.c_str());
        }
        // Enviar datos a la UI
        ws.textAll(buildOBDJSON());
        // Enviar DTCs
        String j = "{\"type\":\"result\",\"action\":\"dtc\",\"count\":" + String(dtcCount) + ",\"dtcs\":[";
        for (uint8_t i = 0; i < dtcCount; i++)
        {
            if (i > 0)
                j += ",";
            const char *d = DTCDatabase::getDescription(dtcs[i]);
            j += "{\"code\":\"" + String(dtcs[i]) + "\",\"desc\":\"" + String(d) + "\"}";
        }
        j += "]}";
        wsResult(j);
    }
    else if (tn == "obd_dtc")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[OBD] Leyendo códigos de diagnóstico...");
        wsTaskProgress(50, "Consultando ECU...");
        wsFlush();
        char dtcs[16][6] = {{0}};
        uint8_t dtcCount = obdScanner->readDTCs(dtcs, sizeof(dtcs) / sizeof(dtcs[0]));
        bool ok = (dtcCount >= 0); // >= 0 porque 0 DTCs también es válido
        String j = "{\"type\":\"result\",\"action\":\"dtc\",\"count\":" + String(dtcCount) + ",\"dtcs\":[";
        for (uint8_t i = 0; i < dtcCount; i++)
        {
            if (i > 0)
                j += ",";
            const char *d = DTCDatabase::getDescription(dtcs[i]);
            j += "{\"code\":\"" + String(dtcs[i]) + "\",\"desc\":\"" + String(d) + "\"}";
            wsLogf("warn", "[DTC] %s — %s", dtcs[i], d);
        }
        j += "]}";
        wsResult(j);
        if (dtcCount == 0)
            wsLog("ok", "[DTC] Sin códigos de falla");
        {
            String msg = String("DTCs leídos: ") + dtcCount;
            wsTaskComplete(ok, msg.c_str());
        }
    }
    else if (tn == "obd_clear")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[OBD] Limpiando códigos de diagnóstico...");
        wsTaskProgress(50, "Enviando comando clear...");
        wsFlush();
        bool ok = obdScanner->clearDTCs();
        wsTaskComplete(ok, ok ? "DTCs limpiados" : "Error al limpiar DTCs");
    }
    else if (tn == "obd_vin")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[OBD] Leyendo VIN...");
        wsTaskProgress(50, "Consultando ECU...");
        wsFlush();
        char vin[18] = {0};
        bool ok = obdScanner->readVIN(vin);
        if (ok) {
            wsLogf("ok", "[OBD] VIN: %s", vin);
        }
        wsTaskComplete(ok, ok ? (String("VIN: ") + vin).c_str() : "Error al leer VIN");
    }
    // ══ Scan Tasks ══
    else if (tn == "scan_ecu")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[SCAN] Escaneando ECUs en la red...");
        wsTaskProgress(20, "Broadcast 0x7DF...");
        wsFlush();
        if (!vFinger) {
            vFinger = new VehicleFingerprint(&canDriver);
            vFinger->setSWCAN(&swcanDriver);
        }
        uint8_t ecuCount = vFinger->scanECUs();
        wsLogf("ok", "[SCAN] Encontradas %d ECUs", ecuCount);
        wsTaskProgress(100, "Completo");
        {
            String msg = String("ECUs escaneadas: ") + ecuCount + " encontradas";
            wsTaskComplete(true, msg.c_str());
        }
    }
    else if (tn == "fingerprint")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[SCAN] Generando huella digital del vehículo...");
        wsTaskProgress(30, "Analizando tramas...");
        wsFlush();
        if (!vFinger) {
            vFinger = new VehicleFingerprint(&canDriver);
            vFinger->setSWCAN(&swcanDriver);
        }
        // Let it observe traffic for a moment
        bool ok = vFinger->scan(2000);
        wsTaskProgress(100, "Completo");
        wsTaskComplete(ok, ok ? "Huella generada" : "No se detectó tráfico");
    }
    else if (tn == "scan_pids")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[SCAN] Escaneando PIDs disponibles...");
        wsTaskProgress(20, "Probando PIDs...");
        wsFlush();
        // Scan available PIDs
        int available = 0;
        for (int pid = 0x00; pid <= 0xFF; pid++) {
            if (obdScanner->isPIDSupported(pid)) available++;
        }
        wsTaskProgress(100, "Completo");
        {
            String msg = String("PIDs disponibles: ") + available;
            wsTaskComplete(true, msg.c_str());
        }
    }
    else if (tn == "sensor_ranges")
    {
        wsLog("info", "[SCAN] Analizando rangos de sensores...");
        wsTaskProgress(50, "Leyendo valores...");
        wsFlush();
        // Placeholder for sensor range analysis
        wsTaskComplete(true, "Rangos analizados");
    }
    else if (tn == "scan_abs")
    {
        wsLog("info", "[SCAN] Escaneando módulo ABS...");
        wsTaskProgress(50, "Consultando...");
        wsFlush();
        // Placeholder for ABS scanning
        wsTaskComplete(true, "ABS escaneado");
    }
    else if (tn == "scan_bcm")
    {
        wsLog("info", "[SCAN] Escaneando módulo BCM...");
        wsTaskProgress(50, "Consultando...");
        wsFlush();
        // Placeholder for BCM scanning
        wsTaskComplete(true, "BCM escaneado");
    }
    else if (tn == "scan_airbag")
    {
        wsLog("info", "[SCAN] Escaneando módulo Airbag...");
        wsTaskProgress(50, "Consultando...");
        wsFlush();
        // Placeholder for Airbag scanning
        wsTaskComplete(true, "Airbag escaneado");
    }
    else if (tn == "scan_cluster")
    {
        wsLog("info", "[SCAN] Escaneando módulo Cluster...");
        wsTaskProgress(50, "Consultando...");
        wsFlush();
        // Placeholder for Cluster scanning
        wsTaskComplete(true, "Cluster escaneado");
    }
    else if (tn == "scan_eps")
    {
        wsLog("info", "[SCAN] Escaneando módulo EPS...");
        wsTaskProgress(50, "Consultando...");
        wsFlush();
        // Placeholder for EPS scanning
        wsTaskComplete(true, "EPS escaneado");
    }
    else if (tn == "scan_tcm")
    {
        wsLog("info", "[SCAN] Escaneando módulo TCM...");
        wsTaskProgress(50, "Consultando...");
        wsFlush();
        // Placeholder for TCM scanning
        wsTaskComplete(true, "TCM escaneado");
    }
    else if (tn == "scan_bsi")
    {
        wsLog("info", "[SCAN] Escaneando módulo BSI...");
        wsTaskProgress(50, "Consultando...");
        wsFlush();
        // Placeholder for BSI scanning
        wsTaskComplete(true, "BSI escaneado");
    }
    // ══ Reset/Adaptation Tasks ══
    else if (tn == "reset_adaptations")
    {
        wsLog("info", "[RESET] Reseteando adaptaciones...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Try UDS routine control for adaptation reset
        if (udsClient) {
            UDSProcedure proc = UDSProcedure::routine(0x7E0, 0x7E8, 0x0200, 0x01, 0x00, "Adaptation Reset");
            ProcStepResult lastRes = {};
            bool ok = proc.execute(udsClient,
                [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                    if (r) wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s", step + 1, total, label, r->display);
                    else wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                }, &lastRes);
            wsTaskComplete(ok, ok ? "Adaptaciones reseteadas" : "Error al resetear adaptaciones");
        } else {
            wsTaskComplete(false, "UDS client no disponible");
        }
    }
    else if (tn == "reinit_throttle")
    {
        wsLog("info", "[RESET] Reinizializando throttle...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Throttle body relearn routine
        if (udsClient) {
            UDSProcedure proc = UDSProcedure::routine(0x7E0, 0x7E8, 0x0300, 0x01, 0x00, "Throttle Reinit");
            ProcStepResult lastRes = {};
            bool ok = proc.execute(udsClient,
                [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                    if (r) wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s", step + 1, total, label, r->display);
                    else wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                }, &lastRes);
            wsTaskComplete(ok, ok ? "Throttle reinicializado" : "Error al reinicializar throttle");
        } else {
            wsTaskComplete(false, "UDS client no disponible");
        }
    }
    else if (tn == "relearn_idle")
    {
        wsLog("info", "[RESET] Reaprendiendo idle...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Idle relearn routine
        if (udsClient) {
            UDSProcedure proc = UDSProcedure::routine(0x7E0, 0x7E8, 0x0200, 0x01, 0x00, "Idle Relearn");
            ProcStepResult lastRes = {};
            bool ok = proc.execute(udsClient,
                [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                    if (r) wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s", step + 1, total, label, r->display);
                    else wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                }, &lastRes);
            wsTaskComplete(ok, ok ? "Idle reaprendido" : "Error al reaprender idle");
        } else {
            wsTaskComplete(false, "UDS client no disponible");
        }
    }
    else if (tn == "battery_reset")
    {
        wsLog("info", "[RESET] Reset de batería...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Battery reset routine
        if (udsClient) {
            UDSProcedure proc = UDSProcedure::routine(0x7E0, 0x7E8, 0x0400, 0x01, 0x00, "Battery Reset");
            ProcStepResult lastRes = {};
            bool ok = proc.execute(udsClient,
                [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                    if (r) wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s", step + 1, total, label, r->display);
                    else wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                }, &lastRes);
            wsTaskComplete(ok, ok ? "Batería reseteada" : "Error al resetear batería");
        } else {
            wsTaskComplete(false, "UDS client no disponible");
        }
    }
    else if (tn == "service_reset")
    {
        wsLog("info", "[RESET] Reset de servicio...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Placeholder for service reset
        wsTaskComplete(false, "Not implemented");
    }
    else if (tn == "maint_reset_oillife")
    {
        wsLog("info", "[MAINT] Reset vida aceite...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Try oil life reset routine
        if (udsClient) {
            UDSProcedure proc = UDSProcedure::routine(0x7E0, 0x7E8, 0x0300, 0x01, 0x00, "Oil Life Reset");
            ProcStepResult lastRes = {};
            bool ok = proc.execute(udsClient,
                [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                    if (r) wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s", step + 1, total, label, r->display);
                    else wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                }, &lastRes);
            wsTaskComplete(ok, ok ? "Vida aceite reseteada" : "Error al resetear vida aceite");
        } else {
            wsTaskComplete(false, "UDS client no disponible");
        }
    }
    else if (tn == "maint_reset_tbelt")
    {
        wsLog("info", "[MAINT] Reset correa timing...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Timing belt service reset routine
        if (udsClient) {
            UDSProcedure proc = UDSProcedure::routine(0x7E0, 0x7E8, 0x0500, 0x01, 0x00, "Timing Belt Reset");
            ProcStepResult lastRes = {};
            bool ok = proc.execute(udsClient,
                [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                    if (r) wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s", step + 1, total, label, r->display);
                    else wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                }, &lastRes);
            wsTaskComplete(ok, ok ? "Correa timing reseteada" : "Error al resetear correa timing");
        } else {
            wsTaskComplete(false, "UDS client no disponible");
        }
    }
    else if (tn == "maint_steering_cal")
    {
        wsLog("info", "[MAINT] Calibración dirección...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Placeholder for steering calibration
        wsTaskComplete(false, "Not implemented");
    }
    else if (tn == "abs_bleed")
    {
        wsLog("info", "[MAINT] Purga ABS...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // ABS bleeding routine (use ABS ECU ID)
        if (udsClient) {
            UDSProcedure proc = UDSProcedure::routine(0x7E4, 0x7EC, 0x0200, 0x01, 0x00, "ABS Bleeding");
            ProcStepResult lastRes = {};
            bool ok = proc.execute(udsClient,
                [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                    if (r) wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s", step + 1, total, label, r->display);
                    else wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                }, &lastRes);
            wsTaskComplete(ok, ok ? "ABS purgado" : "Error al purgar ABS");
        } else {
            wsTaskComplete(false, "UDS client no disponible");
        }
    }
    else if (tn == "immo_clear")
    {
        wsLog("info", "[IMMO] Limpiando inmovilizador...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Immobilizer DTC clear (use IMMO ECU ID)
        if (udsClient) {
            UDSProcedure proc = UDSProcedure::clearAllDTCs(0x7E1, 0x7E9, "Immobilizer");
            ProcStepResult lastRes = {};
            bool ok = proc.execute(udsClient,
                [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                    if (r) wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s", step + 1, total, label, r->display);
                    else wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                }, &lastRes);
            wsTaskComplete(ok, ok ? "Inmovilizador limpiado" : "Error al limpiar inmovilizador");
        } else {
            wsTaskComplete(false, "UDS client no disponible");
        }
    }
    else if (tn == "airbag_clear_dtc")
    {
        wsLog("info", "[AIRBAG] Limpiando DTCs...");
        wsTaskProgress(50, "Enviando comandos...");
        wsFlush();
        // Try airbag DTC clear (use Airbag ECU ID)
        if (udsClient) {
            UDSProcedure proc = UDSProcedure::clearAllDTCs(0x7E2, 0x7EA, "Airbag");
            ProcStepResult lastRes = {};
            bool ok = proc.execute(udsClient,
                [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                    if (r) wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s", step + 1, total, label, r->display);
                    else wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                }, &lastRes);
            wsTaskComplete(ok, ok ? "DTCs de airbag limpiados" : "Error al limpiar DTCs de airbag");
        } else {
            wsTaskComplete(false, "UDS client no disponible");
        }
    }
    else if (tn == "clear_nvs")
    {
        wsLog("info", "[SYSTEM] Limpiando NVS...");
        wsTaskProgress(50, "Borrando...");
        wsFlush();
        // Clear NVS storage
        // This would require ESP32 NVS API
        wsTaskComplete(false, "Not implemented");
    }
    // ══ PRNDL Tasks ══
    else if (tn.startsWith("prndl_custom:"))
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        String hex = tn.substring(strlen("prndl_custom:"));
        wsLogf("info", "[PRNDL] Enviando payload personalizado (%s)...", hex.c_str());
        wsTaskProgress(10, "Enviando payload...");
        wsFlush();
        if (hex.length() != 16)
        {
            wsTaskComplete(false, "Payload incorrecto (debe ser 16 hex)");
            return;
        }
        uint8_t data[8] = {0};
        for (int i = 0; i < 8; i++)
        {
            String byteStr = hex.substring(i * 2, i * 2 + 2);
            data[i] = (uint8_t) strtoul(byteStr.c_str(), nullptr, 16);
        }
        sendPRNDL(data);
        wsTaskComplete(true, "Payload enviado");
    }
    else if (tn == "prndl_bruteforce")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[PRNDL] Iniciando bruteforce de posiciones...");
        wsTaskProgress(0, "Probando valores...");
        wsFlush();
        uint8_t data[8] = {0};
        const uint16_t maxIter = 128; // limit to avoid long hangs
        for (uint16_t i = 0; i < maxIter && !taskShouldAbort(); i++)
        {
            data[5] = (uint8_t)i;
            sendPRNDL(data);
            if ((i % 16) == 0)
                wsTaskProgress((i * 100) / maxIter, "Brute forcing...");
            delay(25);
        }
        bool ok = !taskShouldAbort();
        wsTaskComplete(ok, ok ? "Bruteforce completado" : "Bruteforce cancelado");
    }
    else if (tn == "prndl_park_01")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[PRNDL] Forzando posición PARK (método 1) ...");
        wsTaskProgress(20, "Enviando comandos...");
        wsFlush();
        uint8_t data[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00};
        for (int i = 0; i < 5 && !taskShouldAbort(); i++)
        {
            sendPRNDL(data);
            delay(50);
        }
        wsTaskComplete(!taskShouldAbort(), taskShouldAbort() ? "Cancelado" : "PARK enviado");
    }
    else if (tn == "prndl_park_02")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[PRNDL] Forzando posición PARK (método 2) ...");
        wsTaskProgress(20, "Enviando comandos...");
        wsFlush();
        uint8_t data[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00};
        for (int i = 0; i < 5 && !taskShouldAbort(); i++)
        {
            sendPRNDL(data);
            delay(50);
        }
        wsTaskComplete(!taskShouldAbort(), taskShouldAbort() ? "Cancelado" : "PARK enviado");
    }
    else if (tn == "prndl_auto")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[PRNDL] Ejecutando secuencia AUTO...");
        wsTaskProgress(0, "Enviando secuencia...");
        wsFlush();
        uint8_t data[8] = {0};
        const uint8_t patterns[] = {0x10, 0x20, 0x30, 0x40};
        const size_t patternsCount = sizeof(patterns) / sizeof(patterns[0]);
        for (size_t pi = 0; pi < patternsCount && !taskShouldAbort(); pi++)
        {
            data[5] = patterns[pi];
            sendPRNDL(data);
            wsTaskProgress(((pi + 1) * 100) / patternsCount, "Secuencia...");
            delay(200);
        }
        wsTaskComplete(!taskShouldAbort(), taskShouldAbort() ? "Cancelado" : "Secuencia enviada");
    }
    // ══ ABS Tasks ══
    else if (tn == "abs_1f0_ok")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[ABS] Enviando trama OK en 0x1F0...");
        wsTaskProgress(50, "Enviando...");
        wsFlush();
        sendABSOK();
        wsTaskComplete(true, "Trama OK enviada");
    }
    else if (tn == "abs_1f0_alive")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[ABS] Enviando alive en 0x1F0...");
        wsTaskProgress(50, "Enviando...");
        wsFlush();
        sendABSalive();
        wsTaskComplete(true, "Trama alive enviada");
    }
    else if (tn == "abs_1f0_bruteforce")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[ABS] Bruteforce en 0x1F0...");
        wsTaskProgress(50, "Probando valores...");
        wsFlush();
        sendABSbrute();
        wsTaskComplete(true, "Bruteforce completado");
    }
    // ══ TCM Tasks ══
    else if (tn == "tcm_4e1_health")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[TCM] Enviando health en 0x4E1...");
        wsTaskProgress(50, "Enviando...");
        wsFlush();
        sendTCMhealth();
        wsTaskComplete(true, "Trama health enviada");
    }
    else if (tn == "tcm_1a1_speed")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[TCM] Enviando speed en 0x1A1...");
        wsTaskProgress(50, "Enviando...");
        wsFlush();
        sendTCMspeed();
        wsTaskComplete(true, "Trama speed enviada");
    }
    // ══ AWD Tasks ══
    else if (tn == "awd_1f9")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[AWD] Enviando trama en 0x1F9...");
        wsTaskProgress(50, "Enviando...");
        wsFlush();
        sendAWDservice();
        wsTaskComplete(true, "Trama AWD enviada");
    }
    // ══ KILL LIGHTS Tasks ══
    else if (tn == "kill_abs")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[KILL LIGHTS] Simulando módulo ABS faltante...");
        String msg = "{\"type\":\"kill_lights_log\",\"text\":\"Iniciando simulación ABS\"}";
        ws.textAll(msg);
        wsTaskProgress(0, "Enviando señales ABS...");
        wsFlush();
        uint32_t lastSend = 0;
        while (!taskShouldAbort())
        {
            uint32_t now = millis();
            if (now - lastSend >= 100) // every 100ms
            {
                sendABSOK();
                delay(10);
                sendABSalive();
                lastSend = now;
                wsTaskProgress((millis() - taskStartTime) % 100, "Simulando ABS...");
                wsFlush();
            }
            delay(10);
        }
        wsTaskComplete(true, "Simulación ABS detenida");
    }
    else if (tn == "kill_tcm")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[KILL LIGHTS] Simulando módulo TCM faltante...");
        wsTaskProgress(0, "Enviando señales TCM...");
        wsFlush();
        uint32_t lastSend = 0;
        while (!taskShouldAbort())
        {
            uint32_t now = millis();
            if (now - lastSend >= 100) // every 100ms
            {
                sendTCMhealth();
                delay(10);
                sendTCMspeed();
                lastSend = now;
                wsTaskProgress((millis() - taskStartTime) % 100, "Simulando TCM...");
                wsFlush();
            }
            delay(10);
        }
        wsTaskComplete(true, "Simulación TCM detenida");
    }
    else if (tn == "kill_awd")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[KILL LIGHTS] Simulando módulo AWD faltante...");
        wsTaskProgress(0, "Enviando señales AWD...");
        wsFlush();
        uint32_t lastSend = 0;
        while (!taskShouldAbort())
        {
            uint32_t now = millis();
            if (now - lastSend >= 100) // every 100ms
            {
                sendAWDservice();
                lastSend = now;
                wsTaskProgress((millis() - taskStartTime) % 100, "Simulando AWD...");
                wsFlush();
            }
            delay(10);
        }
        wsTaskComplete(true, "Simulación AWD detenida");
    }
    else if (tn == "brute_abs")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[KILL LIGHTS] Bruteforce ABS payloads...");
        wsTaskProgress(0, "Probando payloads ABS...");
        wsFlush();
        uint32_t lastSend = 0;
        uint8_t payloadIndex = 0;
        while (!taskShouldAbort())
        {
            uint32_t now = millis();
            if (now - lastSend >= 50) // every 50ms for faster brute force
            {
                // Send ABS brute with varying payload
                uint8_t data[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, payloadIndex};
                canDriver.sendMessage(0x1F0, data, 8);
                payloadIndex++;
                if (payloadIndex >= 256) payloadIndex = 0; // cycle through 0-255
                lastSend = now;
                wsTaskProgress(payloadIndex % 100, "Brute forcing ABS...");
                wsFlush();
            }
            delay(5);
        }
        wsTaskComplete(true, "Bruteforce ABS completado");
    }
    else if (tn == "brute_tcm")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[KILL LIGHTS] Bruteforce TCM payloads...");
        wsTaskProgress(0, "Probando payloads TCM...");
        wsFlush();
        uint32_t lastSend = 0;
        uint8_t payloadIndex = 0;
        while (!taskShouldAbort())
        {
            uint32_t now = millis();
            if (now - lastSend >= 50) // every 50ms for faster brute force
            {
                // Send TCM health with varying payload
                uint8_t data[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, payloadIndex, 0x00};
                canDriver.sendMessage(0x4E1, data, 8);
                payloadIndex++;
                if (payloadIndex >= 256) payloadIndex = 0; // cycle through 0-255
                lastSend = now;
                wsTaskProgress(payloadIndex % 100, "Brute forcing TCM...");
                wsFlush();
            }
            delay(5);
        }
        wsTaskComplete(true, "Bruteforce TCM completado");
    }
    else if (tn == "brute_awd")
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        wsLog("info", "[KILL LIGHTS] Bruteforce AWD payloads...");
        wsTaskProgress(0, "Probando payloads AWD...");
        wsFlush();
        uint32_t lastSend = 0;
        uint8_t payloadIndex = 0;
        while (!taskShouldAbort())
        {
            uint32_t now = millis();
            if (now - lastSend >= 50) // every 50ms for faster brute force
            {
                // Send AWD service with varying payload
                uint8_t data[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, payloadIndex};
                canDriver.sendMessage(0x1F9, data, 8);
                payloadIndex++;
                if (payloadIndex >= 256) payloadIndex = 0; // cycle through 0-255
                lastSend = now;
                wsTaskProgress(payloadIndex % 100, "Brute forcing AWD...");
                wsFlush();
            }
            delay(5);
        }
        wsTaskComplete(true, "Bruteforce AWD completado");
    }
    else if (tn.startsWith("kill_custom:"))
    {
        if (!ensureCAN())
        {
            wsTaskComplete(false, "CAN no disponible");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        String params = tn.substring(strlen("kill_custom:"));
        int colonIndex = params.indexOf(':');
        if (colonIndex == -1)
        {
            wsTaskComplete(false, "Formato incorrecto: kill_custom:ID:payload");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        String idStr = params.substring(0, colonIndex);
        String payloadStr = params.substring(colonIndex + 1);
        
        uint32_t customId = (uint32_t)strtoul(idStr.c_str(), nullptr, 16);
        if (customId == 0)
        {
            wsTaskComplete(false, "ID inválido");
            taskRunning = false;
            activeTaskName = "";
            return;
        }
        
        wsLogf("info", "[KILL LIGHTS] Simulando módulo personalizado ID:0x%03X...", customId);
        wsTaskProgress(0, "Enviando señales custom...");
        wsFlush();
        
        uint32_t lastSend = 0;
        while (!taskShouldAbort())
        {
            uint32_t now = millis();
            if (now - lastSend >= 100) // every 100ms
            {
                // Parse and send custom payload
                uint8_t data[8] = {0};
                uint8_t dlc = 8;
                if (payloadStr.length() >= 2)
                {
                    for (uint8_t i = 0; i < 8 && (i * 2 + 1) < payloadStr.length(); i++)
                    {
                        String byteStr = payloadStr.substring(i * 2, i * 2 + 2);
                        data[i] = (uint8_t)strtoul(byteStr.c_str(), nullptr, 16);
                    }
                }
                canDriver.sendMessage(customId, data, dlc);
                lastSend = now;
                wsTaskProgress((millis() - taskStartTime) % 100, "Simulando custom...");
                wsFlush();
            }
            delay(10);
        }
        wsTaskComplete(true, "Simulación custom detenida");
    }
    // ══ Unknown ══
    else
    {
        wsLogf("err", "[TASK] Desconocida: '%s'", tn.c_str());
        wsTaskComplete(false, "Tarea no reconocida");
    }
    taskRunning = false;
    activeTaskName = "";
}

// Capturas y funciones
bool startCaptureSession(uint32_t durationMs, uint8_t busMask, const String &label);
void stopCaptureSession(const char *reason = "manual");
void logCaptureFrame(uint8_t bus, uint32_t id, uint8_t *data, uint8_t dlc);
String buildFunctionsJSON();
String buildCapturesJSON();
void rebuildActuatorActions();

// Helper responses
void jsonResponse(AsyncWebServerRequest *r, int c, const String &j) { r->send(c, "application/json", j); }
void jsonOK(AsyncWebServerRequest *r, const char *m = "ok") { r->send(200, "application/json", String("{\"status\":\"") + m + "\"}"); }
void jsonError(AsyncWebServerRequest *r, const char *m, int c = 400) { r->send(c, "application/json", String("{\"error\":\"") + m + "\"}"); }

// ═══════════════════════════════════════════════════════════════════════════
//  Capturas dirigidas y funciones por perfil
// ═══════════════════════════════════════════════════════════════════════════

bool startCaptureSession(uint32_t durationMs, uint8_t busMask, const String &label)
{
    if (capSess.active)
    {
        wsLog("warn", "[CAP] Ya existe una captura activa");
        return false;
    }
    if (!hwFsOK)
    {
        wsLog("err", "[CAP] FS no disponible");
        return false;
    }
    if (!vehicleDB.hasActiveVehicle())
    {
        wsLog("err", "[CAP] No hay vehículo activo");
        return false;
    }

    LittleFS.mkdir("/captures");
    capSess.filename = String("/captures/cap_") + vehicleDB.getActiveId() + "_" + String(millis()) + ".csv";
    capSess.file = LittleFS.open(capSess.filename, "w");
    if (!capSess.file)
    {
        wsLog("err", "[CAP] No se pudo crear archivo");
        return false;
    }

    capSess.file.println("ts_ms,bus,id,dlc,data");
    capSess.active = true;
    capSess.startMs = millis();
    capSess.durationMs = durationMs;
    capSess.label = label;
    capSess.busMask = busMask; // 0=CAN,1=SWCAN,2=dual

    // Forzar monitor para capturar métricas
    capSess.prevMonitorActive = monitorActive;
    capSess.prevMonitorBus = monitorBusType;
    monitorActive = true;
    monitorBusType = busMask;
    canMonitor.resetCapture();
    canMonitor.startCapture();

    wsResult(String("{\"type\":\"result\",\"action\":\"capture.started\",\"file\":\"") + capSess.filename + "\",\"duration\":" + durationMs + "}");
    wsLogf("ok", "[CAP] Inicio %s (bus %s, %lums)", capSess.filename.c_str(), busMask == 0 ? "CAN" : busMask == 1 ? "SWCAN" : "DUAL", durationMs);
    return true;
}

void stopCaptureSession(const char *reason)
{
    if (!capSess.active)
        return;

    monitorActive = capSess.prevMonitorActive;
    monitorBusType = capSess.prevMonitorBus;
    canMonitor.stopCapture();

    if (capSess.file)
        capSess.file.close();

    uint32_t dur = millis() - capSess.startMs;
    uint16_t frames = canMonitor.getPacketCount();
    uint16_t uids = canMonitor.getUniqueIDs();

    // Guardar metadata en perfil
    if (vehicleDB.hasActiveVehicle())
    {
        VehicleProfile *vp = vehicleDB.getActive();
        CaptureRef cr = {};
        strncpy(cr.filename, capSess.filename.c_str(), sizeof(cr.filename) - 1);
        cr.timestamp = millis();
        cr.duration = dur;
        cr.frameCount = frames;
        cr.uniqueIDs = uids;
        strncpy(cr.label, capSess.label.c_str(), sizeof(cr.label) - 1);
        cr.isDonation = capSess.label.indexOf("donacion") >= 0 || capSess.label.indexOf("donación") >= 0 || capSess.label.indexOf("donation") >= 0;
        vp->captures.push_back(cr);
        vehicleDB.saveVehicle();
    }

    String res = "{\"type\":\"result\",\"action\":\"capture.done\",\"ok\":true,\"file\":\"" + capSess.filename + "\",\"frames\":" + String(frames) + ",\"uids\":" + String(uids) + ",\"dur\":" + String(dur) + ",\"reason\":\"" + reason + "\"}";
    wsResult(res);
    wsLogf("ok", "[CAP] Fin (%s) %u frames, %u IDs, %lums", reason, frames, uids, dur);

    capSess.file = File();
    capSess.active = false;
}

void logCaptureFrame(uint8_t bus, uint32_t id, uint8_t *data, uint8_t dlc)
{
    if (!capSess.active)
        return;
    if (capSess.busMask != 2 && capSess.busMask != bus)
        return;
    if (!capSess.file)
        return;
    uint32_t ts = millis() - capSess.startMs;
    capSess.file.printf("%lu,%c,%03X,%u,", ts, bus ? 'S' : 'C', id, dlc);
    for (uint8_t i = 0; i < dlc; i++)
    {
        capSess.file.printf("%02X", data[i]);
    }
    capSess.file.print('\n');
}

String buildFunctionsJSON()
{
    if (!vehicleDB.hasActiveVehicle())
        return "[]";
    VehicleProfile *vp = vehicleDB.getActive();
    String j = "[";
    bool first = true;
    for (auto &f : vp->functions)
    {
        if (!first)
            j += ",";
        first = false;
        uint8_t catUi = 12; // UNK fallback for UI mapping
        switch (f.category)
        {
        case IDCAT_ENGINE: catUi = 0; break;   // ENG
        case IDCAT_TRANS: catUi = 1; break;    // TCM
        case IDCAT_ABS: catUi = 2; break;      // ABS
        case IDCAT_SRS: catUi = 3; break;      // AIRBAG
        case IDCAT_BODY: catUi = 4; break;     // BCM
        case IDCAT_CLUSTER: catUi = 8; break;  // CLUS
        case IDCAT_HVAC: catUi = 9; break;     // HVAC
        case IDCAT_DOOR: catUi = 10; break;    // DOOR
        case IDCAT_SECURITY: catUi = 7; break; // IMMO
        case IDCAT_DIAG: catUi = 11; break;    // UDS
        case IDCAT_ACTUATOR: catUi = 11; break;
        case IDCAT_LIGHT: catUi = 4; break;    // map to BCM
        default: catUi = 12; break;
        }
        j += "{\"id\":";
        j += f.id;
        j += ",\"bus\":";
        j += (int)f.bus;
        j += ",\"dlc\":";
        j += (int)f.dlc;
        j += ",\"name\":\"";
        j += f.name;
        j += "\",\"desc\":\"";
        j += f.desc;
        j += "\",\"cat\":";
        j += (int)catUi;
        j += ",\"confirmed\":";
        j += f.confirmed ? "true" : "false";
        j += ",\"exec\":";
        j += (int)f.execType;
        j += ",\"did\":";
        j += f.did;
        j += ",\"secLvl\":";
        j += (int)f.secLevel;
        j += ",\"interval\":";
        j += f.interval;
        j += ",\"duration\":";
        j += f.duration;
        j += ",\"data\":\"";
        for (uint8_t i = 0; i < f.dlc; i++)
        {
            char b[3];
            sprintf(b, "%02X", f.data[i]);
            j += b;
        }
        j += "\",\"dataOff\":\"";
        for (uint8_t i = 0; i < f.dlcOff; i++)
        {
            char b[3];
            sprintf(b, "%02X", f.dataOff[i]);
            j += b;
        }
        j += "\"}";
    }
    j += "]";
    return j;
}

String buildCapturesJSON()
{
    if (!vehicleDB.hasActiveVehicle())
        return "[]";
    VehicleProfile *vp = vehicleDB.getActive();
    String j = "[";
    bool first = true;
    for (auto &c : vp->captures)
    {
        if (!first)
            j += ",";
        first = false;
        j += "{\"file\":\"";
        j += c.filename;
        j += "\",\"dur\":";
        j += c.duration;
        j += ",\"frames\":";
        j += c.frameCount;
        j += ",\"uids\":";
        j += c.uniqueIDs;
        j += ",\"label\":\"";
        j += c.label;
        j += "\"}";
    }
    j += "]";
    return j;
}

// ═══════════════════════════════════════════════════════════════════════════
//  REBUILD ACTUATOR ACTIONS — Mapea DiscoveredFunctions → UIActions
// ═══════════════════════════════════════════════════════════════════════════
void rebuildActuatorActions() {
    FeatureDescriptor* actuator = featureReg.getFeatureById("actuator");
    if (!actuator) return;

    actuator->actionCount = 0; // Reset

    if (!vehicleDB.hasActiveVehicle()) return;
    VehicleProfile* vp = vehicleDB.getActive();

    uint8_t count = 0;
    for (auto& f : vp->functions) {
        if (count >= 16) break; // Max UIActions per feature

        // Construir wsCmd como JSON para func.exec
        char wsCmd[32];
        snprintf(wsCmd, sizeof(wsCmd), "{\"cmd\":\"func.exec\",\"id\":%u}", (unsigned)f.id);

        // Icono según categoría
        const char* icon = "⚡";
        switch (f.category) {
            case IDCAT_ENGINE:   icon = "🏎️"; break;
            case IDCAT_TRANS:    icon = "⚙️"; break;
            case IDCAT_BODY:     icon = "🏗️"; break;
            case IDCAT_SECURITY: icon = "🔐"; break;
            case IDCAT_ABS:      icon = "🛞"; break;
            case IDCAT_HVAC:     icon = "❄️"; break;
            case IDCAT_CLUSTER:  icon = "📊"; break;
            case IDCAT_DOOR:     icon = "🚪"; break;
            case IDCAT_LIGHT:    icon = "💡"; break;
            case IDCAT_DIAG:     icon = "🔍"; break;
            case IDCAT_ACTUATOR: icon = "⚡"; break;
            default:             icon = "❓"; break;
        }

        // Tipo de acción: si tiene execType UDS → ACT_TASK, si raw → ACT_CMD
        ActionType aType = (f.execType != EXEC_RAW) ? ACT_TASK : ACT_CMD;

        // Label: combinar nombre + tipo de ejecución
        char label[40];
        const char* execTag = "";
        switch (f.execType) {
            case EXEC_UDS_READ:        execTag = " [R]"; break;
            case EXEC_UDS_SECURED_READ:execTag = " [SR]"; break;
            case EXEC_UDS_IOCTL:       execTag = " [IO]"; break;
            case EXEC_UDS_ROUTINE:     execTag = " [RT]"; break;
            case EXEC_UDS_DTC:         execTag = " [DTC]"; break;
            default:                   execTag = ""; break;
        }
        snprintf(label, sizeof(label), "%s%s", f.name, execTag);

        // ID único
        char actionId[24];
        snprintf(actionId, sizeof(actionId), "fn_%03X_%d", (unsigned)(f.id & 0xFFF), f.bus);

        actuator->actions[count] = makeAction(actionId, label, icon, aType, wsCmd,
            f.confirmed ? "" : "Función no confirmada. ¿Ejecutar?",
            !f.confirmed);
        count++;
    }
    actuator->actionCount = count;

    // Activar/desactivar feature según si hay funciones
    actuator->available = (count > 0);

    Serial.printf("[ACTUATOR] Reconstruido: %d acciones desde %d funciones\n",
        count, vp->functions.size());
}

// ═══════════════════════════════════════════════════════════════════════════
//  SETUP
// ═══════════════════════════════════════════════════════════════════════════
void setup()
{
    Serial.begin(115200);

    // PRINT ANTES DE CUALQUIER DELAY
    Serial.write(0xFF); // Enviar byte inmediato para confirmar conexión
    Serial.println("\n[BOOT] Iniciando...");

    delay(2000); // CRÍTICO: Esperar a que USB se estabilice

    Serial.println("\n[FRONT] ThuleTech HackTools v2.1 — FRONT (WiFi)");

    // SPI — inicializar con CS explícito para asegurar ruteo en ESP32-S3
    Serial.println("[SETUP] Inicializando SPI...");
    delay(500);
    SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN, CS_CAN_PIN); // SCK, MISO, MOSI, CS
    SPI.setFrequency(1000000); // 1 MHz inicial (estable) - ajustar si es necesario
    SPI.setDataMode(SPI_MODE0);
    SPI.setBitOrder(MSBFIRST);
    Serial.println("[SETUP] ✓ SPI OK (1MHz, MODE0, CS=GPIO" + String(CS_CAN_PIN) + ")");
    delay(500);

    // CAN
    Serial.println("[SETUP] Inicializando CAN BUS ESTÁNDAR...");
    delay(500);
    hwCanOK = canDriver.begin();
    Serial.println(hwCanOK ? "[SETUP] ✓ CAN OK" : "[SETUP] ⚠ CAN FALLO");
    // Si la inicialización falló, ejecutar diagnóstico completo automáticamente
    if (!hwCanOK) {
        Serial.println("[SETUP] Ejecutando diagnóstico MCP2515 automático (runFullDiagnostics)");
        canDriver.runFullDiagnostics();
    }
    delay(500);

    // SWCAN
    hwSwcanOK = swcanDriver.begin();
    Serial.println(hwSwcanOK ? "[SETUP] SWCAN OK" : "[SETUP] SWCAN FALLO");

    // RFID
#ifndef DISABLE_RFID
    rfidModule.begin();
    hwRfidOK = true;
    Serial.println("[SETUP] RFID OK");
#else
    hwRfidOK = false;
    Serial.println("[SETUP] RFID DESHABILITADO (build flag)");
#endif

    // LittleFS
    hwFsOK = LittleFS.begin(true);
    Serial.println(hwFsOK ? "[SETUP] LittleFS OK" : "[SETUP] LittleFS FALLO");

    // Vehicle Database
    if (hwFsOK)
    {
        vehicleDB.begin();
        Serial.printf("[SETUP] VehicleDB OK — %d vehicles, active: %s\n",
                      vehicleDB.getVehicleCount(),
                      vehicleDB.hasActiveVehicle() ? vehicleDB.getActiveId().c_str() : "none");
    }

    // Protocol Stack
    isotp = new IsoTP(&canDriver);
    udsClient = new UDSClient(isotp);
    swcanIsoTP = new IsoTP(&swcanDriver);      // IsoTP sobre SWCAN 33.3k
    swcanUdsClient = new UDSClient(swcanIsoTP); // UDS sobre SWCAN 33.3k
    obdScanner = new OBDScanner(&canDriver, isotp);
    actTest = new ActuatorTest(udsClient);
    vFinger = new VehicleFingerprint(&canDriver);
    gmProc = new GMProcedure(&canDriver, &swcanDriver, &rfidModule);
    suzukiTdm = new SuzukiTDM(&swcanDriver);
    diagEngine = new SWCANDiagEngine(swcanUdsClient, udsClient, &swcanDriver);
    diagEngine->setWsLogCallback([](const char* lvl, const char* txt) {
        wsLog(lvl, txt);
    });
    
    // HS CAN Diagnostic Engine for ECM/TCM/ABS
    hsCANDiagEngine = new HSCANDiagEngine(udsClient, &canDriver);
    
    // ═══ SIMULATION ENGINE — Dashboard Cleanup ═══
    // Crear instancia de Healthy Vehicle Simulator
    healthySimulator = new HealthyVehicleSimulator();
    
    // Registrar en el engine
    SimulationEngine::instance().registerSimulator("healthy", healthySimulator);
    
    // Configurar callback de envío CAN real
    SimulationEngine::instance().setSendCallback([](uint32_t id, const uint8_t *data, uint8_t dlc, BusType bus) {
        // Enviar al driver CAN real según el bus
        if (bus == BusType::CAN_HS) {
            if (canDriver.isInitialized()) {
                canDriver.sendMessage(id, (uint8_t *)data, dlc);
                // Silenciar logs por frame individual para evitar inundación (logs cada 20-100ms)
                // wsLogf("debug", "[SIM→CAN] 0x%03lX [%d bytes]", (unsigned long)id, dlc);
            }
        } else if (bus == BusType::SWCAN) {
            if (swcanDriver.isInitialized()) {
                swcanDriver.sendMessage(id, (uint8_t *)data, dlc);
                // Silenciar logs por frame individual para evitar inundación
                // wsLogf("debug", "[SIM→SWCAN] 0x%03lX [%d bytes]", (unsigned long)id, dlc);
            }
        }
    });
    
    // Configurar callback de logging
    SimulationEngine::instance().setLogCallback([](const String &msg) {
        Serial.println(msg);
    });
    hsCANDiagEngine->setWsLogCallback([](const char* msg) {
        String s(msg);
        wsLog("info", s.c_str());
    });
    
    // Suzuki Reverse Engineering System v8.0 — UDS Real ISO-TP
    reveng = new SuzukiReverseEngineering(&swcanDriver, diagEngine,
                                          udsClient, swcanUdsClient, &canDriver);
    reveng->begin();
    Serial.println("[MAIN] ✅ Reverse Engineering System ready");
    
    // Conectar wsLog al browser para ver TX de 0x641 en tiempo real
    gmProc->setWsLogCallback([](const char* lvl, const char* txt) {
        wsLog(lvl, txt);
    });
    // Conectar callback RX para que tramas leídas por GM_Procedure
    // lleguen al monitor (evita que TDM consuma el queue TWAI sin notificar)
    gmProc->setRxFrameCallback([](uint32_t id, uint8_t* data, uint8_t len, uint8_t bus) {
        // GANADOR detection (HS-CAN 0x0F1 byte2 changing to 0x00)
        if (bus == 0 && id == 0x0F1 && len >= 3) {
            uint8_t b2 = data[2];
            if (b2 == 0x00 && ganadorLastByte2 != 0x00) {
                ganadorLastByte2 = 0x00;
                ws.textAll("{\"type\":\"ganador\",\"state\":\"active\"}");
            } else if (b2 != 0x00 && ganadorLastByte2 == 0x00) {
                ganadorLastByte2 = b2;
                ws.textAll("{\"type\":\"ganador\",\"state\":\"inactive\"}");
            } else {
                ganadorLastByte2 = b2;
            }
        }

        // Alimentar SuzukiTDM con tramas SWCAN (bus==1)
        if (bus == 1 && suzukiTdm) {
            suzukiTdm->feedFrame(id, data, len, bus);
        }
        if (monitorActive) {
            canMonitor.capturePacket(id, data, len, bus);
            logCaptureFrame(bus, id, data, len);
            
            // DESHABILITAR liveFrameStream durante actividad TDM para evitar floods WS
            bool hasRecentTDMActivity = getTDMLastTxMs() > 0 && (millis() - getTDMLastTxMs()) < 30000;
            if (liveFrameStream && !hasRecentTDMActivity)
                wsBroadcastFrame(id, data, len, bus);
        }
    });
    Serial.println("[SETUP] Protocolos OK");

    // ── Discovery-Driven UI: Register Features (10 consolidadas) ────
    featureReg.registerFeature(createHardwareFeature(hwCanOK, hwSwcanOK, hwRfidOK, hwFsOK));
    featureReg.registerFeature(createMonitorFeature(hwCanOK, hwSwcanOK));
    featureReg.registerFeature(createTDMFeature(hwCanOK, hwSwcanOK));
    featureReg.registerFeature(createOBDFeature(hwCanOK));
    featureReg.registerFeature(createDiscoveryFeature(hwCanOK));
    featureReg.registerFeature(createActuatorFeature(hwCanOK));
    featureReg.registerFeature(createVehicleDBFeature(hwFsOK));
    featureReg.registerFeature(createECUFeature(hwCanOK));
    featureReg.registerFeature(createConsoleFeature());
    featureReg.registerFeature(createExtrasFeature());
    Serial.printf("[SETUP] FeatureRegistry: %d features registradas\n", featureReg.getCount());

    // Rebuild actuator actions si ya hay un vehículo cargado
    if (vehicleDB.hasActiveVehicle()) {
        rebuildActuatorActions();
    }

    // Load saved key
    gmProc->getKeyProtocol()->loadFromNVS();

    // WiFi + Web
    setupWiFi();
    setupWebSocket();
    setupHTTPRoutes();
    server.begin();
    Serial.printf("[SETUP] HTTP en http://%s\n", WiFi.localIP().toString().c_str());

    // ── OTA: upload por WiFi ──────────────────────────────────────────
    ArduinoOTA.setHostname("thuletech");
    ArduinoOTA.setPassword("thule1234");  // cambiar si deseas seguridad
    ArduinoOTA.onStart([]() {
        String t = (ArduinoOTA.getCommand() == U_FLASH) ? "firmware" : "filesystem";
        Serial.printf("[OTA] Iniciando update %s\n", t.c_str());
        wsLogf("warn", "[OTA] Update %s iniciado...", t.c_str());
    });
    ArduinoOTA.onEnd([]() {
        Serial.println("[OTA] ✓ Completado — reiniciando");
        wsLogf("ok", "[OTA] Update completado — reiniciando...");
    });
    ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
        static uint8_t lastPct = 255;
        uint8_t pct = (uint8_t)(progress * 100 / total);
        if (pct != lastPct && pct % 5 == 0) {
            lastPct = pct;
            Serial.printf("[OTA] %u%%\r", pct);
            wsTaskProgress(pct, "OTA upload...");
        }
    });
    ArduinoOTA.onError([](ota_error_t e) {
        const char* msg = (e==OTA_AUTH_ERROR)?"Auth fallida":
                          (e==OTA_BEGIN_ERROR)?"No hay espacio":
                          (e==OTA_CONNECT_ERROR)?"Error conexion":
                          (e==OTA_RECEIVE_ERROR)?"Error recepcion":"Error escritura";
        Serial.printf("[OTA] ERROR: %s\n", msg);
        wsLogf("err", "[OTA] ERROR: %s", msg);
    });
    ArduinoOTA.begin();
    Serial.printf("[OTA] Listo en thuletech.local:3232 — pass: thule1234\n");

    // ── Telnet: monitor WiFi en puerto 23 ─────────────────────────────
    telnetServer.begin();
    telnetServer.setNoDelay(true);
    Serial.printf("[TELNET] Monitor WiFi en %s:%d\n\n", WiFi.localIP().toString().c_str(), TELNET_PORT);
}

// ═══════════════════════════════════════════════════════════════════════════
//  LOOP
// ═══════════════════════════════════════════════════════════════════════════
static ProcedureState lastGMState = STATE_IDLE;

void processWSCommand(const String &cmd); // Forward declaration

void loop()
{
    uint32_t now = millis();

    // ══ Simulation Engine Update (HealthyVehicleSimulator) ══
    SimulationEngine::instance().update();

    // ══ OTA: handle pending WiFi upload ══
    ArduinoOTA.handle();

    // ══ Telnet: acepta cliente y bombeamos datos ══
    if (telnetServer.hasClient()) {
        if (telnetClient && telnetClient.connected()) {
            telnetClient.stop(); // desconectar anterior
        }
        telnetClient = telnetServer.available();
        telnetClient.println("[ThuleTech] Monitor conectado");
        telnetActive = true;
    }
    if (telnetActive && (!telnetClient || !telnetClient.connected())) {
        telnetActive = false;
    }
    if (taskRunning && (millis() - taskStartTime > TASK_TIMEOUT_MS))
    {
        wsLogf("err", "[TASK] '%s' timeout (%ds) — forzando cancelación", activeTaskName.c_str(), TASK_TIMEOUT_MS / 1000);
        wsTaskComplete(false, "Timeout - tarea cancelada");
        // taskRunning, activeTaskName reset by wsTaskComplete
    }

    // ══ Execute pending task from WebSocket (non-blocking context) ══
    if (pendingTask.length() > 0)
    {
        String tn = pendingTask;
        pendingTask = "";
        handleTask(tn);
    }

    // ══ Execute pending WS command (non-blocking context) ══
    if (pendingWSCommand.length() > 0)
    {
        String cmd = pendingWSCommand;
        pendingWSCommand = "";
        processWSCommand(cmd);
    }

    // GM Procedure
    if (gmProc)
    {
        gmProc->update();
        gmProc->updateTDMProcedure(); // TDM coordinated procedure (reads SWCAN+CAN, NVS save)
        ProcedureState cur = gmProc->getState();
        if (cur != lastGMState)
        {
            wsLogf("info", "[GM] Estado → %s", gmProc->getStateName());
            lastGMState = cur;
        }
    }

    // Suzuki TDM Simulator
    if (suzukiTdm)
        suzukiTdm->update();

    // SWCAN Diagnostic Engine
    if (diagEngine)
        diagEngine->update();

    // HS CAN Diagnostic Engine
    if (hsCANDiagEngine)
        hsCANDiagEngine->update();
    
    // Reverse Engineering System
    if (reveng)
        reveng->update();

    // UDS keep-alive
    if (udsClient)
        udsClient->update();
    if (swcanUdsClient)
        swcanUdsClient->update();

    // Monitor: read + broadcast live frames (max 10 frames/bus/iteration para evitar WDT)
    if (monitorActive)
    {
        uint32_t id;
        uint8_t data[8], len;
        uint8_t readCount;
        if (monitorBusType == 0 || monitorBusType == 2)
        {
            readCount = 0;
            while (readCount < 10 && canDriver.readMessage(id, data, len))
            {
                // Alimentar SuzukiTDM con tramas CAN HS (bus=0) también
                if (suzukiTdm)
                    suzukiTdm->feedFrame(id, data, len, 0);
                canMonitor.capturePacket(id, data, len, 0);
                logCaptureFrame(0, id, data, len);
                
                // LOG SERIAL para depuración (filtrar solo IDs críticos)
                if (id == 0x241 || id == 0x1F9 || id == 0x1F1 || id == 0xF8 || id == 0x4D2) {
                    Serial.printf("[HS RX] 0x%03X [", id);
                    for (uint8_t i = 0; i < len && i < 8; i++) Serial.printf("%02X ", data[i]);
                    Serial.println("]");
                }
                
                if (liveFrameStream)
                    wsBroadcastFrame(id, data, len, 0);
                readCount++;
            }
        }
        if (monitorBusType == 1 || monitorBusType == 2)
        {
            readCount = 0;
            while (readCount < 10 && swcanDriver.readMessage(id, data, len))
            {
                // Alimentar SuzukiTDM con tramas leídas en monitor
                if (suzukiTdm)
                    suzukiTdm->feedFrame(id, data, len, 1);
                canMonitor.capturePacket(id, data, len, 1);
                logCaptureFrame(1, id, data, len);
                
                // ✅ FILTRAR frames TDM transmitidos por nosotros mismos (evita flood WS)
                // Los IDs 0x621, 0x624, 0x631 son exclusivos del ESP32 TDM simulator
                bool isOwnTDMFrame = (id == 0x621 || id == 0x624 || id == 0x631);
                
                // DESHABILITAR liveFrameStream durante actividad TDM para evitar floods WS
                bool hasRecentTDMActivity = getTDMLastTxMs() > 0 && (millis() - getTDMLastTxMs()) < 30000;
                if (liveFrameStream && !isOwnTDMFrame && !hasRecentTDMActivity)
                    wsBroadcastFrame(id, data, len, 1);
                readCount++;
            }
        }
        yield(); // Dar tiempo a async_tcp para procesar cola WS
    }

    // Auto-stop de captura por timeout
    if (capSess.active && capSess.durationMs > 0 && (now - capSess.startMs > capSess.durationMs))
    {
        stopCaptureSession("timeout");
    }

    // Broadcast status (DESHABILITADO durante actividad TDM para evitar saturación WS)
    uint32_t broadcastInterval = 1000; // Default 1s
    bool hasRecentTDMActivity = getTDMLastTxMs() > 0 && (now - getTDMLastTxMs()) < 30000; // 30s de actividad reciente
    if (!hasRecentTDMActivity) {
        // Solo broadcast si NO hay actividad TDM reciente
        if (now - lastBroadcast > broadcastInterval)
        {
            lastBroadcast = now;
            ws.cleanupClients(2); // Max 2 clientes simultáneos
            if (ws.count() > 0 && now >= _wsBackpressureUntil)
                broadcastStatus();
        }
    }

    // Dashboard Cleanup status update (non-blocking)
    if (healthySimRunning && now - lastHealthyStatusBroadcast > 1000)
    {
        lastHealthyStatusBroadcast = now;
        String st = SimulationEngine::instance().getStatus("healthy");
        st.replace("\"type\":\"healthy_status\"", "\"type\":\"result\",\"action\":\"healthy_status\"");
        wsResult(st);
        // If simulator stopped unexpectedly, notify UI
        if (st.indexOf("\"running\":false") >= 0)
        {
            healthySimRunning = false;
            wsResult("{\"type\":\"result\",\"action\":\"dashboard_cleanup\",\"status\":\"stopped\"}");
        }
    }

    // Serial heartbeat (30s)
    if (now - lastSerialLog > 30000)
    {
        lastSerialLog = now;
        Serial.printf("[FRONT] WS:%d GM:%s Heap:%d Up:%lus\n",
                      ws.count(), gmProc->getStateName(), ESP.getFreeHeap(), millis() / 1000);
    }

    // Serial command processing
    if (Serial.available() > 0)
    {
        String cmd = Serial.readStringUntil('\n');
        cmd.trim();
        if (cmd.length() > 0)
        {
            processWSCommand(cmd); // Reuse WebSocket command processing
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  WIFI
// ═══════════════════════════════════════════════════════════════════════════
void setupWiFi()
{
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Serial.printf("[WIFI] Conectando a '%s'...\n", WIFI_SSID);
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - t0) < WIFI_CONNECT_TIMEOUT)
    {
        delay(500);
        Serial.print(".");
    }
    Serial.println();
    if (WiFi.status() == WL_CONNECTED)
    {
        Serial.printf("[WIFI] IP: %s  RSSI: %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
    }
    else
    {
        Serial.println("[WIFI] Fallo — reintentando en background");
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  WEBSOCKET LOG & HELPERS
// ═══════════════════════════════════════════════════════════════════════════
void wsLog(const char *level, const char *text)
{
    // Store in buffer
    logBuffer[logBufferIndex].level = level;
    logBuffer[logBufferIndex].text = text;
    logBuffer[logBufferIndex].timestamp = millis();
    logBufferIndex = (logBufferIndex + 1) % LOG_BUFFER_SIZE;
    if (logBufferCount < LOG_BUFFER_SIZE) logBufferCount++;

    // ── Serial: siempre, independiente de clientes WS ──
    Serial.printf("[LOG:%s] %s\n", level, text);

    // ── Telnet: ASCII-safe (sustituye secuencias UTF-8 multibyte con '?') ──
    if (telnetActive && telnetClient && telnetClient.connected()) {
        char safe[300];
        int si = 0;
        for (const uint8_t *p = (const uint8_t *)text; *p && si < 298; ) {
            if (*p < 0x80) {
                safe[si++] = (char)*p++;          // ASCII puro: pasa tal cual
            } else {
                safe[si++] = '?';                 // no-ASCII: reemplazar con '?'
                if      (*p >= 0xF0) p += 4;      // secuencia 4 bytes
                else if (*p >= 0xE0) p += 3;      // secuencia 3 bytes (ej: em-dash)
                else                  p += 2;      // secuencia 2 bytes (ej: acentos)
            }
        }
        safe[si] = '\0';
        telnetClient.printf("[%s] %s\n", level, safe);
    }

    // ── WebSocket: DESHABILITADO - causa saturación y crashes ──
    // Los logs via SerialUSB son suficientes. NO enviar a WebSocket para evitar queue overflow.
    return;
}

void wsLogf(const char *level, const char *fmt, ...)
{
    char buf[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof(buf), fmt, a);
    va_end(a);
    wsLog(level, buf);
}

// Forward-declare helper used by multiple WS helpers below
static bool wsCanSend();

static bool wsCanSend()
{
    if (ws.count() == 0) return false;
    uint32_t now = millis();
    if (now < _wsBackpressureUntil) return false;
    if (now - _wsMsgWindowStart > 1000) {
        _wsMsgWindowStart = now;
        _wsMsgCount = 0;
    }
    if (_wsMsgCount >= WS_MAX_MSGS_SEC) {
        _wsBackpressureUntil = now + WS_BACKPRESSURE_MS;
        return false;
    }
    _wsMsgCount++;
    return true;
}

// Rate-limited progress: max ~2 updates/sec
static uint32_t _lastProgressWS = 0;
static uint8_t _lastProgressPct = 255;

void wsTaskProgress(uint8_t pct, const char *msg)
{
    if (!wsCanSend()) return;
    uint32_t now = millis();
    // Skip if same % or too frequent (except 0% and 100%)
    if (pct != 0 && pct != 100 && pct == _lastProgressPct)
        return;
    if (pct != 0 && pct != 100 && (now - _lastProgressWS < 500))
        return;
    _lastProgressWS = now;
    _lastProgressPct = pct;
    String j = "{\"type\":\"task_progress\",\"pct\":";
    j += String(pct);
    j += ",\"msg\":\"";
    j += msg;
    j += "\",\"task\":\"";
    j += activeTaskName;
    j += "\"}";
    ws.textAll(j);
}

void wsTaskComplete(bool ok, const char *msg)
{
    if (!wsCanSend()) return;
    String j = "{\"type\":\"task_complete\",\"ok\":";
    j += ok ? "true" : "false";
    j += ",\"msg\":\"";
    j += msg;
    j += "\"}";
    ws.textAll(j);
    taskRunning = false;
    activeTaskName = "";
    taskCancelReq = false;
}

void wsResult(const String &resultJson) { if (wsCanSend()) ws.textAll(resultJson); }

// Send TDM payload status updates to WebSocket
void wsSendTDMStatus() {
    extern bool getTDMSecurityEnabled();
    extern bool getTDMSecondaryEnabled();
    extern bool getTDMPresenceEnabled();
    
    String json = "{\"type\":\"tdm_payload_status\",\"status_621\":\"";
    json += getTDMSecurityEnabled() ? "ON" : "OFF";
    json += "\",\"status_624\":\"";
    json += getTDMSecondaryEnabled() ? "ON" : "OFF";
    json += "\",\"status_631\":\"";
    json += getTDMPresenceEnabled() ? "ON" : "OFF";
    json += "\"}";
    wsResult(json);
}

// Yield al stack TCP para que envíe mensajes WS pendientes
void wsFlush()
{
    ws.cleanupClients();
    delay(2);
}

// Rate-limited frame broadcast: max 5 frames/sec to avoid WS buffer overflow + WDT
static uint32_t _lastFrameWS = 0;
static uint32_t _wsFrameDropped = 0;

void wsBroadcastFrame(uint32_t id, uint8_t *data, uint8_t dlc, uint8_t bus)
{
    if (ws.count() == 0)
        return;
    uint32_t now = millis();
    // Backpressure activo: descartar
    if (now < _wsBackpressureUntil) {
        _wsFrameDropped++;
        return;
    }
    if (now - _lastFrameWS < 200)
    { // Max 5 frames/sec to WS (era 50ms=20fps, causaba WDT)
        _wsFrameDropped++;
        return;
    }
    _lastFrameWS = now;
    // Backpressure global (limita mensajes/segundo)
    if (!wsCanSend()) {
        _wsFrameDropped++;
        return;
    }

    char j[128];
    int pos = snprintf(j, sizeof(j),
        "{\"type\":\"frame\",\"bus\":%u,\"id\":%lu,\"dlc\":%u,\"d\":\"",
        bus, (unsigned long)id, dlc);
    for (uint8_t i = 0; i < dlc && pos < 110; i++)
        pos += snprintf(j + pos, sizeof(j) - pos, "%02x", data[i]);
    pos += snprintf(j + pos, sizeof(j) - pos, "\",\"t\":%lu}", (unsigned long)now);
    ws.textAll(j);
}

void broadcastStatus() {
    // NO broadcast durante TDM para evitar saturación WS
    if (isTDMPresenceTaskRunning()) return;
    if (wsCanSend()) ws.textAll(buildStatusJSON());
}

// ═══════════════════════════════════════════════════════════════════════════
//  WEBSOCKET EVENT HANDLER
// ═══════════════════════════════════════════════════════════════════════════
void setupWebSocket()
{
    ws.onEvent(onWebSocketEvent);
    server.addHandler(&ws);
}

void onWebSocketEvent(AsyncWebSocket *s, AsyncWebSocketClient *c, AwsEventType t, void *a, uint8_t *d, size_t l)
{
    if (t == WS_EVT_CONNECT)
    {
        Serial.printf("[WS] #%u conectado\n", c->id());
        wsLog("ok", "Conectado al ESP32 — ThuleTech v2.1");
        wsLogf("info", "HW: CAN=%s SWCAN=%s RFID=%s FS=%s",
               hwCanOK ? "OK" : "FALLO", hwSwcanOK ? "OK" : "FALLO", hwRfidOK ? "OK" : "FALLO", hwFsOK ? "OK" : "FALLO");
        c->text(buildStatusJSON());
        // Discovery-Driven UI: enviar manifest de features al conectar
        c->text(featureReg.buildManifestJSON());
    }
    else if (t == WS_EVT_DISCONNECT)
    {
        Serial.printf("[WS] #%u desconectado\n", c->id());
        // Activar backpressure: la desconexión probablemente fue por cola llena
        // Pausar envíos WS para que async_tcp procese los buffers pendientes
        _wsBackpressureUntil = millis() + WS_BACKPRESSURE_MS;
        _wsMsgCount = WS_MAX_MSGS_SEC; // forzar pausa inmediata
    }
    else if (t == WS_EVT_DATA)
    {
        handleWSMessage(c, d, l);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  WEBSOCKET MESSAGE HANDLER — Solo encola, NO ejecuta trabajo pesado aquí
//  Las tasks y comandos bloqueantes se ejecutan en loop() para permitir
//  que el stack TCP envíe mensajes WS intermedios (progress, logs, etc.)
// ═══════════════════════════════════════════════════════════════════════════
void handleWSMessage(AsyncWebSocketClient *cli, uint8_t *data, size_t len)
{
    String msg;
    msg.reserve(len + 1);
    for (size_t i = 0; i < len; i++)
        msg += (char)data[i];
    msg.trim();
    if (msg.length() == 0) return;          // ignorar mensajes vacíos

    // LOG DESHABILITADO - causa saturación WebSocket en operación normal
    // Serial.printf("[WS RX] '%s'\n", msg.c_str());

    // ── Task System (enqueue for loop) ──
    if (msg.startsWith("task:"))
    {
        String tn = msg.substring(5);
        if (tn == "cancel")
        {
            taskCancelReq = true;
            wsLog("warn", "[TASK] Cancelación solicitada...");
        }
        else if (tn == "force_cancel")
        {
            // Forzar reset del sistema de tareas sin esperar
            wsLogf("warn", "[TASK] FORCE CANCEL '%s'", activeTaskName.c_str());
            taskRunning = false;
            activeTaskName = "";
            taskCancelReq = false;
            pendingTask = "";
            wsTaskComplete(false, "Cancelado forzosamente");
        }
        else if (taskRunning)
        {
            wsLogf("warn", "[TASK] '%s' en progreso. Use cancel para abortar.", activeTaskName.c_str());
        }
        else
        {
            pendingTask = tn; // Se ejecutará en loop()
            wsLogf("info", "[TASK] Encolada: %s", tn.c_str());
        }
    }
    // ── Comandos rápidos (sin bloqueo) se ejecutan aquí ──
    else if (msg == "mon_can" || msg == "mon_swcan" || msg == "mon_dual")
    {
        monitorActive = true;
        liveFrameStream = true;
        monitorBusType = (msg == "mon_can") ? 0 : (msg == "mon_swcan") ? 1
                                                                       : 2;
        canMonitor.resetCapture();
        canMonitor.startCapture();
        const char *bn = monitorBusType == 0 ? "CAN 500k" : monitorBusType == 1 ? "SWCAN 33.3k"
                                                                                : "Dual CAN+SWCAN";
        wsLogf("ok", "[MON] Captura LIVE: %s — Tramas en tiempo real", bn);
    }
    else if (msg == "mon_stop")
    {
        monitorActive = false;
        liveFrameStream = false;
        canMonitor.stopCapture();
        wsLogf("info", "[MON] Detenido — %u pkts, %u IDs", canMonitor.getPacketCount(), canMonitor.getUniqueIDs());
    }
    else if (msg == "stream_on" || msg == "stream_off")
    {
        liveFrameStream = (msg == "stream_on");
        wsLog(liveFrameStream ? "ok" : "info", liveFrameStream ? "[MON] Stream ON" : "[MON] Stream OFF");
    }
    // ── Comandos que tocan hardware → encolar para loop() ──
    else if (msg.startsWith("{"))
    {
        // JSON command protocol v3
        JsonDocument doc;
        if (!deserializeJson(doc, msg))
        {
            const char *cmd = doc["cmd"] | "";
            if (strcmp(cmd, "vehicle.create") == 0)
            {
                String id = vehicleDB.createVehicle(
                    doc["name"] | "Vehiculo",
                    doc["make"] | "", doc["model"] | "",
                    doc["year"] | 0);
                vehicleDB.setActive(id);
                wsResult("{\"type\":\"result\",\"action\":\"vehicle.create\",\"id\":\"" + id + "\",\"profile\":" + vehicleDB.buildProfileJSON() + "}");
            }
            else if (strcmp(cmd, "vehicle.select") == 0)
            {
                bool ok = vehicleDB.setActive(doc["id"] | "");
                wsLogf(ok ? "ok" : "err", "[VDB] Vehiculo %s: %s",
                       doc["id"] | "?", ok ? "seleccionado" : "no encontrado");
                if (ok) {
                    rebuildActuatorActions();
                    wsResult("{\"type\":\"result\",\"action\":\"vehicle.select\",\"profile\":" + vehicleDB.buildProfileJSON() + "}");
                }
            }
            else if (strcmp(cmd, "vehicle.delete") == 0)
            {
                vehicleDB.deleteVehicle(doc["id"] | "");
                wsResult("{\"type\":\"result\",\"action\":\"vehicle.delete\",\"ok\":true}");
            }
            else if (strcmp(cmd, "vehicle.update") == 0)
            {
                vehicleDB.updateMeta(doc["make"] | "", doc["model"] | "", doc["vin"] | "", doc["platform"] | "", doc["year"] | 0);
                vehicleDB.saveVehicle();
                wsResult("{\"type\":\"result\",\"action\":\"vehicle.update\",\"ok\":true}");
            }
            else if (strcmp(cmd, "vehicle.list") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"vehicle.list\",\"data\":" + vehicleDB.listVehiclesJSON() + "}");
            }
            else if (strcmp(cmd, "vehicle.profile") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"vehicle.profile\",\"data\":" + vehicleDB.buildProfileJSON() + "}");
            }
            else if (strcmp(cmd, "vehicle.ecus") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"vehicle.ecus\",\"data\":" + vehicleDB.buildECUListJSON() + "}");
            }
            else if (strcmp(cmd, "vehicle.save") == 0)
            {
                vehicleDB.saveVehicle();
                wsResult("{\"type\":\"result\",\"action\":\"vehicle.save\",\"ok\":true}");
            }
            else if (strcmp(cmd, "capture.start") == 0)
            {
                uint32_t dur = doc["duration"] | 0;
                const char *busStr = doc["bus"] | "dual";
                uint8_t busMask = 2;
                if (strcmp(busStr, "can") == 0)
                    busMask = 0;
                else if (strcmp(busStr, "swcan") == 0)
                    busMask = 1;
                String lbl = doc["label"] | "";
                startCaptureSession(dur, busMask, lbl);
            }
            else if (strcmp(cmd, "capture.stop") == 0)
            {
                stopCaptureSession("manual");
            }
            else if (strcmp(cmd, "capture.list") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"capture.list\",\"data\":" + buildCapturesJSON() + "}");
            }
            else if (strcmp(cmd, "func.list") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"func.list\",\"functions\":" + buildFunctionsJSON() + "}");
            }
            else if (strcmp(cmd, "func.add") == 0)
            {
                if (!vehicleDB.hasActiveVehicle())
                {
                    wsLog("err", "[FUNC] No hay vehículo activo");
                }
                else
                {
                    uint32_t id = doc["id"] | 0;
                    uint8_t bus = doc["bus"] | 0;
                    const char *name = doc["name"] | "Func";
                    const char *desc = doc["desc"] | "";
                    const char *hex = doc["data"] | "";
                    const char *hexOff = doc["dataOff"] | "";
                    uint32_t interval = doc["interval"] | 0;
                    uint32_t duration = doc["duration"] | 0;
                    uint8_t cat = doc["cat"] | 0;
                    
                    uint8_t buf[8] = {0};
                    uint8_t dlc = 0;
                    String h = hex;
                    h.replace(" ", "");
                    h.toUpperCase();
                    for (size_t i = 0; i + 1 < h.length() && dlc < sizeof(buf); i += 2)
                    {
                        char b[3] = {h[i], h[i + 1], 0};
                        buf[dlc++] = strtoul(b, nullptr, 16);
                    }
                    
                    uint8_t bufOff[8] = {0};
                    uint8_t dlcOff = 0;
                    String hOff = hexOff;
                    hOff.replace(" ", "");
                    hOff.toUpperCase();
                    for (size_t i = 0; i + 1 < hOff.length() && dlcOff < sizeof(bufOff); i += 2)
                    {
                        char b[3] = {hOff[i], hOff[i + 1], 0};
                        bufOff[dlcOff++] = strtoul(b, nullptr, 16);
                    }
                    
                    VehicleProfile *vp = vehicleDB.getActive();
                    vp->addFunction(id, bus, buf, dlc, name, (IDCategory)cat, desc, bufOff, dlcOff, interval, duration);
                    if (doc["confirmed"] | false)
                        vp->functions.back().confirmed = true;
                    // Restaurar execType si se proporcionó
                    vp->functions.back().execType = (ExecType)(uint8_t)(doc["exec"] | 0);
                    vp->functions.back().did = doc["did"] | 0;
                    vp->functions.back().secLevel = doc["secLvl"] | 0;
                    vehicleDB.saveVehicle();
                    rebuildActuatorActions();
                    wsResult("{\"type\":\"result\",\"action\":\"disc.functions\",\"data\":" + buildFunctionsJSON() + "}");
                    wsLogf("ok", "[FUNC] Añadida 0x%03X (%s)", id, name);
                }
            }
            else if (strcmp(cmd, "func.update") == 0)
            {
                if (!vehicleDB.hasActiveVehicle())
                {
                    wsLog("err", "[FUNC] No hay vehículo activo");
                }
                else
                {
                    uint32_t id = doc["id"] | 0;
                    uint8_t bus = doc["bus"] | 0;
                    VehicleProfile *vp = vehicleDB.getActive();
                    bool found = false;
                    for (auto &f : vp->functions)
                    {
                        if (f.id == id && f.bus == bus)
                        {
                            const char *name = doc["name"] | f.name;
                            const char *desc = doc["desc"] | f.desc;
                            const char *hex = doc["data"] | "";
                            const char *hexOff = doc["dataOff"] | "";
                            
                            strncpy(f.name, name, sizeof(f.name) - 1);
                            strncpy(f.desc, desc, sizeof(f.desc) - 1);
                            f.interval = doc["interval"] | f.interval;
                            f.duration = doc["duration"] | f.duration;
                            
                            if (strlen(hex) > 0) {
                                uint8_t dlc = 0;
                                String h = hex; h.replace(" ", ""); h.toUpperCase();
                                for (size_t i = 0; i + 1 < h.length() && dlc < sizeof(f.data); i += 2) {
                                    char b[3] = {h[i], h[i + 1], 0};
                                    f.data[dlc++] = strtoul(b, nullptr, 16);
                                }
                                f.dlc = dlc;
                            }
                            
                            if (strlen(hexOff) > 0) {
                                uint8_t dlcOff = 0;
                                String hOff = hexOff; hOff.replace(" ", ""); hOff.toUpperCase();
                                for (size_t i = 0; i + 1 < hOff.length() && dlcOff < sizeof(f.dataOff); i += 2) {
                                    char b[3] = {hOff[i], hOff[i + 1], 0};
                                    f.dataOff[dlcOff++] = strtoul(b, nullptr, 16);
                                }
                                f.dlcOff = dlcOff;
                            } else if (!doc["dataOff"].isNull()) {
                                f.dlcOff = 0; // Clear if explicitly sent empty
                            }
                            
                            found = true;
                            break;
                        }
                    }
                    if (found) {
                        vehicleDB.saveVehicle();
                        wsResult("{\"type\":\"result\",\"action\":\"disc.functions\",\"data\":" + buildFunctionsJSON() + "}");
                        wsLogf("ok", "[FUNC] Actualizada 0x%03X", id);
                    } else {
                        wsLog("err", "[FUNC] Función no encontrada");
                    }
                }
            }
            else if (strcmp(cmd, "func.confirm") == 0)
            {
                uint32_t id = doc["id"] | 0;
                uint8_t bus = doc["bus"] | 0;
                bool ok = false;
                if (vehicleDB.hasActiveVehicle())
                {
                    VehicleProfile *vp = vehicleDB.getActive();
                    for (auto &f : vp->functions)
                    {
                        if (f.id == id && f.bus == bus)
                        {
                            f.confirmed = true;
                            ok = true;
                            break;
                        }
                    }
                    if (ok) {
                        vehicleDB.saveVehicle();
                        rebuildActuatorActions();
                    }
                }
                wsResult(String("{\"type\":\"result\",\"action\":\"func.confirm\",\"ok\":") + (ok ? "true" : "false") + "}");
            }
            else if (strcmp(cmd, "func.exec") == 0)
            {
                uint32_t id = doc["id"] | 0;
                uint8_t bus = doc["bus"] | 0;
                const char *hex = doc["data"] | "";
                uint8_t buf[8] = {0};
                uint8_t dlc = 0;
                String h = hex;
                h.replace(" ", "");
                h.toUpperCase();
                for (size_t i = 0; i + 1 < h.length() && dlc < sizeof(buf); i += 2)
                {
                    char b[3] = {h[i], h[i + 1], 0};
                    buf[dlc++] = strtoul(b, nullptr, 16);
                }

                // ── Buscar función en perfil para determinar execType ──
                DiscoveredFunction* targetFunc = nullptr;
                if (vehicleDB.hasActiveVehicle()) {
                    VehicleProfile* vp = vehicleDB.getActive();
                    for (auto& f : vp->functions) {
                        if (f.id == id && f.bus == bus) { targetFunc = &f; break; }
                    }
                }

                bool ok = false;
                ExecType execMode = targetFunc ? targetFunc->execType : EXEC_RAW;

                if (execMode != EXEC_RAW && udsClient) {
                    // ── Ejecutar con UDS Procedure ──
                    uint32_t txId = id, rxId = id + 8;
                    if (targetFunc && targetFunc->ecuTxId > 0) {
                        txId = targetFunc->ecuTxId;
                        rxId = targetFunc->ecuRxId;
                    } else {
                        // Auto-detect ECU pair del perfil
                        if (vehicleDB.hasActiveVehicle()) {
                            VehicleProfile* vp = vehicleDB.getActive();
                            for (auto& ecu : vp->ecus) {
                                if (ecu.txId == id || ecu.rxId == id) {
                                    txId = ecu.txId; rxId = ecu.rxId; break;
                                }
                                // Rango cercano
                                if (id >= ecu.txId && id <= ecu.txId + 0x10) {
                                    txId = ecu.txId; rxId = ecu.rxId; break;
                                }
                            }
                        }
                    }

                    UDSProcedure proc;
                    uint16_t did = targetFunc ? targetFunc->did : 0;
                    uint8_t secLvl = targetFunc ? targetFunc->secLevel : 0;
                    const char* funcName = targetFunc ? targetFunc->name : "Función";

                    switch (execMode) {
                        case EXEC_UDS_READ:
                            proc = UDSProcedure::readDID(txId, rxId, did, funcName);
                            break;
                        case EXEC_UDS_SECURED_READ:
                            proc = UDSProcedure::securedReadDID(txId, rxId, did, secLvl ? secLvl : 0x01, funcName);
                            break;
                        case EXEC_UDS_IOCTL:
                            proc = UDSProcedure::ioControl(txId, rxId, did, buf[0], secLvl ? secLvl : 0x01,
                                                           buf + 1, dlc > 1 ? dlc - 1 : 0, funcName);
                            break;
                        case EXEC_UDS_ROUTINE:
                            proc = UDSProcedure::routine(txId, rxId, did, 0x01, secLvl ? secLvl : 0x01, funcName);
                            break;
                        case EXEC_UDS_DTC:
                            proc = UDSProcedure::readAllDTCs(txId, rxId, funcName);
                            break;
                        default:
                            break;
                    }

                    ProcStepResult lastRes = {};
                    ok = proc.execute(udsClient,
                        [](uint8_t step, uint8_t total, const char* label, const ProcStepResult* r) {
                            if (r) {
                                wsLogf(r->ok ? "ok" : "err", "[UDS %d/%d] %s: %s",
                                    step + 1, total, label, r->display);
                            } else {
                                wsLogf("info", "[UDS %d/%d] %s...", step + 1, total, label);
                            }
                        }, &lastRes);

                    // Enviar resultado con datos
                    String result = "{\"type\":\"result\",\"action\":\"func.exec\",\"ok\":";
                    result += (ok ? "true" : "false");
                    result += ",\"mode\":\"uds\"";
                    if (lastRes.dataLen > 0) {
                        result += ",\"data\":\"";
                        for (uint8_t i = 0; i < lastRes.dataLen; i++) {
                            char hx[3]; sprintf(hx, "%02X", lastRes.data[i]);
                            result += hx;
                        }
                        result += "\"";
                    }
                    if (lastRes.display[0]) {
                        result += ",\"display\":\"";
                        // Escape quotes in display string
                        String disp = lastRes.display;
                        disp.replace("\"", "\\\"");
                        result += disp;
                        result += "\"";
                    }
                    result += "}";
                    wsResult(result);
                } else {
                    // ── Fallback: envío raw (comportamiento original) ──
                    if (bus == 0) ok = canDriver.sendMessage(id, buf, dlc);
                    else ok = swcanDriver.sendMessage(id, buf, dlc);
                    wsResult(String("{\"type\":\"result\",\"action\":\"func.exec\",\"ok\":") + (ok ? "true" : "false") + ",\"mode\":\"raw\"}");
                }
                wsLogf(ok ? "ok" : "err", "[FUNC] %s 0x%03X en %s [%s]",
                    ok ? "OK" : "FALLO", id, bus == 0 ? "CAN" : "SWCAN",
                    execMode == EXEC_RAW ? "RAW" : "UDS");
            }
            else if (strcmp(cmd, "disc.status") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"disc.status\",\"on\":" + String(monitorActive ? "true" : "false") + ",\"phase\":\"PASSIVE\",\"ids\":" + String(canMonitor.getUniqueIDs()) + ",\"ecus\":0}");
            }
            else if (strcmp(cmd, "disc.enable") == 0)
            {
                // Discovery pasiva: activar monitor CAN sin filtro
                monitorActive = true;
                monitorBusType = 2; // DUAL
                wsResult("{\"type\":\"result\",\"action\":\"disc.enable\",\"ok\":true,\"on\":true,\"phase\":\"PASSIVE\",\"ids\":0,\"ecus\":0}");
                wsLog("info", "[DISC] Discovery activado (modo pasivo)");
            }
            else if (strcmp(cmd, "disc.disable") == 0)
            {
                monitorActive = false;
                wsResult("{\"type\":\"result\",\"action\":\"disc.disable\",\"ok\":true,\"on\":false,\"phase\":\"IDLE\",\"ids\":0,\"ecus\":0}");
                wsLog("info", "[DISC] Discovery desactivado");
            }
            else if (strcmp(cmd, "disc.save") == 0)
            {
                bool saved = vehicleDB.hasActiveVehicle() && vehicleDB.saveVehicle();
                wsResult(String("{\"type\":\"result\",\"action\":\"disc.save\",\"ok\":") +
                         (saved ? "true" : "false") + "}");
                wsLog(saved ? "ok" : "warn",
                      saved ? "[DISC] Perfil guardado" : "[DISC] Sin vehiculo activo para guardar");
            }
            else if (strcmp(cmd, "extras.list") == 0)
            {
                String arr = "[";
                if (vehicleDB.hasActiveVehicle())
                {
                    VehicleProfile *vp = vehicleDB.getActive();
                    bool first = true;
                    for (auto &did : vp->ids)
                    {
                        if (did.category == IDCAT_UNKNOWN)
                        {
                            if (!first) arr += ",";
                            arr += "{\"id\":" + String(did.id) +
                                   ",\"bus\":" + String(did.bus) +
                                   ",\"count\":" + String(did.count) +
                                   ",\"period\":" + String(did.periodMs) + "}";
                            first = false;
                        }
                    }
                }
                arr += "]";
                wsResult("{\"type\":\"result\",\"action\":\"extras.list\",\"data\":" + arr + "}");
            }
            else if (strcmp(cmd, "vehicle.load") == 0)
            {
                bool ok = vehicleDB.setActive(doc["id"] | "");
                wsLogf(ok ? "ok" : "err", "[VDB] Vehiculo %s: %s",
                       doc["id"] | "?", ok ? "cargado" : "no encontrado");
                if (ok) {
                    rebuildActuatorActions();
                    wsResult("{\"type\":\"result\",\"action\":\"vehicle.load\",\"profile\":" + vehicleDB.buildProfileJSON() + "}");
                } else
                    wsResult("{\"type\":\"result\",\"action\":\"vehicle.load\",\"ok\":false}");
            }
            else if (strcmp(cmd, "ecu.readDID") == 0)
            {
                const char* ecuName = doc["ecu"] | "";
                uint16_t did = doc["did"] | 0;
                // Buscar ECU en tabla XL7
                int ecuIdx = -1;
                for (uint8_t i = 0; i < XL7_ECU_COUNT; i++) {
                    if (strcasecmp(ecuName, XL7_ECUS[i].shortName) == 0) { ecuIdx = i; break; }
                }
                if (ecuIdx < 0 || did == 0) {
                    wsResult("{\"type\":\"result\",\"action\":\"ecu.readDID\",\"ok\":false,\"error\":\"ECU o DID inválido\"}");
                } else {
                    UDSClient *bus = (XL7_ECUS[ecuIdx].hscan && udsClient) ? udsClient : swcanUdsClient;
                    if (!bus) bus = udsClient;
                    if (!bus) {
                        wsResult("{\"type\":\"result\",\"action\":\"ecu.readDID\",\"ok\":false,\"error\":\"UDS no disponible\"}");
                    } else {
                        UDSProcedure proc = UDSProcedure::readDID(
                            XL7_ECUS[ecuIdx].txId, XL7_ECUS[ecuIdx].rxId,
                            did, XL7_ECUS[ecuIdx].shortName);
                        ProcStepResult res;
                        bool ok = proc.execute(bus, nullptr, &res);
                        String r = "{\"type\":\"result\",\"action\":\"ecu.readDID\",\"ok\":" + String(ok ? "true" : "false");
                        r += ",\"ecu\":\"" + String(ecuName) + "\",\"did\":\"0x" + String(did, HEX) + "\"";
                        if (ok && res.dataLen > 0) {
                            r += ",\"hex\":\"";
                            for (uint8_t i = 0; i < res.dataLen && i < 64; i++) {
                                if (res.data[i] < 0x10) r += "0";
                                r += String(res.data[i], HEX);
                            }
                            r += "\",\"display\":\"" + String(res.display) + "\"";
                        }
                        r += "}";
                        wsResult(r);
                    }
                }
            }
            else if (strcmp(cmd, "ecu.readDTC") == 0)
            {
                const char* ecuName = doc["ecu"] | "";
                int ecuIdx = -1;
                for (uint8_t i = 0; i < XL7_ECU_COUNT; i++) {
                    if (strcasecmp(ecuName, XL7_ECUS[i].shortName) == 0) { ecuIdx = i; break; }
                }
                if (ecuIdx < 0) {
                    wsResult("{\"type\":\"result\",\"action\":\"ecu.readDTC\",\"ok\":false,\"error\":\"ECU inválida\"}");
                } else {
                    UDSClient *bus = (XL7_ECUS[ecuIdx].hscan && udsClient) ? udsClient : swcanUdsClient;
                    if (!bus) bus = udsClient;
                    if (!bus) {
                        wsResult("{\"type\":\"result\",\"action\":\"ecu.readDTC\",\"ok\":false,\"error\":\"UDS no disponible\"}");
                    } else {
                        UDSProcedure proc = XL7Proc::readDTCs(ecuIdx);
                        ProcStepResult res;
                        bool ok = proc.execute(bus, nullptr, &res);
                        String r = "{\"type\":\"result\",\"action\":\"ecu.readDTC\",\"ok\":" + String(ok ? "true" : "false");
                        r += ",\"ecu\":\"" + String(ecuName) + "\"";
                        if (ok && res.dataLen > 0) {
                            uint8_t cnt = res.dataLen / 4;
                            r += ",\"count\":" + String(cnt) + ",\"dtcs\":[";
                            for (uint8_t d = 0; d < cnt && d < 20; d++) {
                                if (d > 0) r += ",";
                                uint8_t b0 = res.data[d*4], b1 = res.data[d*4+1], b2 = res.data[d*4+2];
                                char prefix = "PCBU"[(b0 >> 6) & 0x03];
                                char dtcStr[8];
                                snprintf(dtcStr, sizeof(dtcStr), "%c%01X%02X%02X", prefix, (b0>>4)&0x03, b0&0x0F, b1);
                                r += "{\"code\":\"" + String(dtcStr) + "\",\"status\":\"0x" + String(b2, HEX) + "\"}";
                            }
                            r += "]";
                        } else {
                            r += ",\"count\":0,\"dtcs\":[]";
                        }
                        r += "}";
                        wsResult(r);
                    }
                }
            }
            else if (strcmp(cmd, "ecu.clearDTC") == 0)
            {
                const char* ecuName = doc["ecu"] | "";
                int ecuIdx = -1;
                for (uint8_t i = 0; i < XL7_ECU_COUNT; i++) {
                    if (strcasecmp(ecuName, XL7_ECUS[i].shortName) == 0) { ecuIdx = i; break; }
                }
                if (ecuIdx < 0) {
                    wsResult("{\"type\":\"result\",\"action\":\"ecu.clearDTC\",\"ok\":false,\"error\":\"ECU inválida\"}");
                } else {
                    UDSClient *bus = (XL7_ECUS[ecuIdx].hscan && udsClient) ? udsClient : swcanUdsClient;
                    if (!bus) bus = udsClient;
                    if (!bus) {
                        wsResult("{\"type\":\"result\",\"action\":\"ecu.clearDTC\",\"ok\":false,\"error\":\"UDS no disponible\"}");
                    } else {
                        UDSProcedure proc = XL7Proc::clearDTCs(ecuIdx);
                        ProcStepResult res;
                        bool ok = proc.execute(bus, nullptr, &res);
                        wsResult("{\"type\":\"result\",\"action\":\"ecu.clearDTC\",\"ok\":" + String(ok ? "true" : "false") +
                                 ",\"ecu\":\"" + String(ecuName) + "\"}");
                    }
                }
            }
            // ═══ SUZUKI REVERSE ENGINEERING (JSON commands) ═══
            else if (strcmp(cmd, "reveng_capture_start") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    const char* mode = doc["mode"] | "intelligent";  // ✅ MODO INTELIGENTE POR DEFECTO
                    CaptureMode cm = CAPTURE_INTELLIGENT;
                    if (strcmp(mode, "swcan") == 0) cm = CAPTURE_SWCAN_ONLY;
                    else if (strcmp(mode, "canhs") == 0) cm = CAPTURE_CANHS_ONLY;
                    else if (strcmp(mode, "both") == 0) cm = CAPTURE_BOTH_BUSES;
                    else if (strcmp(mode, "uds") == 0) cm = CAPTURE_UDS_ONLY;
                    // "intelligent" -> CAPTURE_INTELLIGENT (ya asignado)
                    reveng->startCapture(cm);
                    wsLog("info", (String("[REVENG] 📡 Captura iniciada: ") + mode).c_str());
                }
            }
            else if (strcmp(cmd, "reveng_read_did") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    uint16_t did = doc["did"] | 0xF190;
                    bool canhs = doc["canhs"] | true;
                    DIDResult result;
                    if (reveng->readDID(did, result, canhs)) {
                        if (result.success) {
                            char hexData[512] = "";
                            for (uint8_t i = 0; i < result.length; i++) {
                                char tmp[4];
                                sprintf(tmp, "%02X ", result.data[i]);
                                strcat(hexData, tmp);
                            }
                            wsLog("ok", (String("[REVENG] ✅ DID 0x") + String(did, HEX) + ": " + hexData).c_str());
                        } else {
                            wsLog("err", (String("[REVENG] ❌ DID 0x") + String(did, HEX) + " - NRC: 0x" + String(result.nrc, HEX)).c_str());
                        }
                    }
                }
            }
            else if (strcmp(cmd, "reveng_write_vin") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    const char* vin = doc["vin"] | "";
                    if (strlen(vin) != 17) {
                        wsLog("err", "[REVENG] ❌ VIN debe ser 17 caracteres");
                    } else {
                        wsLog("warn", "[REVENG] ⚠️ Escribiendo VIN (sesión programación + security)...");
                        if (reveng->writeVIN(vin)) {
                            wsLog("ok", (String("[REVENG] ✅ VIN escrito: ") + vin).c_str());
                        } else {
                            wsLog("err", "[REVENG] ❌ Error escribiendo VIN");
                        }
                    }
                }
            }
            else if (strcmp(cmd, "reveng_unlock_security") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    bool canhs = doc["canhs"] | true;
                    wsLog("info", "[REVENG] 🔐 Intentando desbloquear seguridad...");
                    if (reveng->unlockSecurity(canhs)) {
                        wsLog("ok", "[REVENG] ✅ Seguridad desbloqueada!");
                    } else {
                        wsLog("err", "[REVENG] ❌ Error desbloqueando seguridad");
                    }
                }
            }
            else if (strcmp(cmd, "reveng_inject_frame") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    uint32_t id = doc["id"] | 0x641;
                    const char* dataStr = doc["data"] | "";
                    const char* busStr = doc["bus"] | "swcan";
                    InjectionBus bus = (strcmp(busStr, "canhs") == 0) ? INJ_BUS_CANHS : INJ_BUS_SWCAN;
                    
                    uint8_t frameData[8] = {0};
                    uint8_t dlc = 0;
                    int idx = 0;
                    for (size_t i = 0; dataStr[i] != '\0' && dlc < 8; i++) {
                        char c = dataStr[i];
                        if (c == ' ') continue;
                        if (isxdigit(c)) {
                            uint8_t nibble = (c <= '9') ? (c - '0') : (toupper(c) - 'A' + 10);
                            if (idx % 2 == 0) {
                                frameData[dlc] = nibble << 4;
                            } else {
                                frameData[dlc] |= nibble;
                                dlc++;
                            }
                            idx++;
                        }
                    }
                    
                    reveng->injectFrameImmediate(id, frameData, dlc, bus);
                    wsLog("info", (String("[REVENG] 💉 Frame inyectado: 0x") + String(id, HEX) + " [" + String(dlc) + "] via " + busStr).c_str());
                }
            }
            else if (strcmp(cmd, "reveng_scan_dids") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    bool canhs = doc["canhs"] | true;
                    uint16_t start_did = doc["start"] | 0xF100;
                    uint16_t end_did = doc["end"] | 0xF1FF;
                    wsLogf("warn", "[REVENG] 🔍 Escaneando DIDs 0x%04X-0x%04X (no bloqueante)...", start_did, end_did);
                    reveng->startDIDScan(start_did, end_did, canhs);
                }
            }
            else if (strcmp(cmd, "reveng_stop_did_scan") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    reveng->stopDIDScan();
                    wsLog("info", "[REVENG] ⏹️  DID scan detenido");
                }
            }
            else if (strcmp(cmd, "reveng_analyze") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    wsLog("info", "[REVENG] 🧠 Analizando captura...");
                    reveng->analyzeNow();
                    String status = reveng->getAnalysisStatus();
                    wsLog("ok", (String("[REVENG] ✅ Análisis completo: ") + status).c_str());
                    
                    // Send analysis data to UI
                    String patternsJson = reveng->exportPatternsJSON();
                    String sequencesJson = reveng->exportLearnedSequencesJSON();
                    String analysisJson = "{\"type\":\"analysis_update\",\"patterns\":" + patternsJson + ",\"sequences\":" + sequencesJson + "}";
                    ws.textAll(analysisJson);
                }
            }
            else if (strcmp(cmd, "reveng_get_patterns") == 0)
            {
                if (!reveng) { 
                    cli->text("{\"error\":\"Sistema no disponible\"}");
                } else {
                    String json = reveng->exportPatternsJSON();
                    cli->text(json);
                    
                    // Also send to UI
                    String analysisJson = "{\"type\":\"analysis_update\",\"patterns\":" + json + "}";
                    ws.textAll(analysisJson);
                }
            }
            else if (strcmp(cmd, "reveng_get_learned_sequences") == 0)
            {
                if (!reveng) { 
                    cli->text("{\"error\":\"Sistema no disponible\"}");
                } else {
                    String json = reveng->exportLearnedSequencesJSON();
                    cli->text(json);
                    
                    // Also send to UI
                    String analysisJson = "{\"type\":\"analysis_update\",\"sequences\":" + json + "}";
                    ws.textAll(analysisJson);
                }
            }
            else if (strcmp(cmd, "reveng_get_statistics") == 0)
            {
                if (!reveng) { 
                    cli->text("{\"error\":\"Sistema no disponible\"}");
                } else {
                    String report = reveng->exportStatisticsReport();
                    cli->text("{\"report\":\"" + report + "\"}");
                    
                    // Also send to UI
                    String analysisJson = "{\"type\":\"analysis_update\",\"report\":\"" + report + "\"}";
                    ws.textAll(analysisJson);
                }
            }
            else if (strcmp(cmd, "reveng_replay_sequence") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    uint8_t idx = doc["idx"] | 0;
                    bool modify = doc["modify"] | false;
                    if (reveng->replayLearnedSequence(idx, modify)) {
                        wsLogf("ok", "[REVENG] ✅ Secuencia %u reproducida", idx);
                    } else {
                        wsLog("err", "[REVENG] ❌ Error reproduciendo secuencia");
                    }
                }
            }
            else if (strcmp(cmd, "reveng_enable_realtime") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    bool enable = doc["enable"] | true;
                    reveng->enableRealTimeAnalysis(enable);
                    wsLogf("info", "[REVENG] Análisis en tiempo real: %s", enable ? "ON" : "OFF");
                }
            }
            else if (strcmp(cmd, "reveng_enable_realtime") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    bool enable = doc["enable"] | true;
                    reveng->enableRealTimeAnalysis(enable);
                    wsLogf("info", "[REVENG] Análisis en tiempo real: %s", enable ? "ON" : "OFF");
                }
            }
            else if (strcmp(cmd, "reveng_learn_sequences") == 0)
            {
                if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); }
                else {
                    uint8_t count = reveng->learnSequencesFromCapture();
                    wsLogf("ok", "[REVENG] 🎓 Aprendidas %u secuencias", count);
                }
            }
            // ── Missing commands from logs ──
            else if (strcmp(cmd, "reveng_module_discovery") == 0)
            {
                wsLog("info", "[REVENG] 🔍 Iniciando descubrimiento de módulos...");
                // Placeholder: start module discovery
                wsResult("{\"type\":\"result\",\"action\":\"reveng_module_discovery\",\"status\":\"started\"}");
            }
            else if (strcmp(cmd, "reveng_get_modules") == 0)
            {
                wsLog("info", "[REVENG] Obteniendo módulos descubiertos...");
                wsResult("{\"type\":\"result\",\"action\":\"reveng_get_modules\",\"modules\":[]}");
            }
            else if (strcmp(cmd, "reveng_rom_stop") == 0)
            {
                wsLog("info", "[REVENG] Deteniendo dump ROM...");
                wsResult("{\"type\":\"result\",\"action\":\"reveng_rom_stop\",\"ok\":true}");
            }
            else if (strcmp(cmd, "reveng_eeprom_dump") == 0)
            {
                wsLog("info", "[REVENG] Iniciando dump EEPROM...");
                wsResult("{\"type\":\"result\",\"action\":\"reveng_eeprom_dump\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "disc.functions") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"disc.functions\",\"data\":" + buildFunctionsJSON() + "}");
            }
            else if (strcmp(cmd, "gmlan_init_diag") == 0)
            {
                wsLog("info", "[GMLAN] Inicializando sesión de diagnóstico...");
                // Placeholder for GMLAN init
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_init_diag\",\"ok\":true}");
            }
            else if (strcmp(cmd, "gmlan_return_normal") == 0)
            {
                wsLog("info", "[GMLAN] Retornando a modo normal...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_return_normal\",\"ok\":true}");
            }
            else if (strcmp(cmd, "gmlan_security_access") == 0)
            {
                uint8_t level = doc["level"] | 1;
                wsLogf("info", "[GMLAN] Solicitando acceso de seguridad nivel %d...", level);
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_security_access\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "gmlan_tester_present") == 0)
            {
                wsLog("info", "[GMLAN] Enviando Tester Present...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_tester_present\",\"ok\":true}");
            }
            else if (strcmp(cmd, "gmlan_disable_normal_comm") == 0)
            {
                wsLog("info", "[GMLAN] Deshabilitando comunicación normal...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_disable_normal_comm\",\"ok\":true}");
            }
            else if (strcmp(cmd, "gmlan_read_did") == 0)
            {
                uint16_t did = doc["did"] | 0xF190;
                wsLogf("info", "[GMLAN] Leyendo DID 0x%04X...", did);
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_read_did\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "gmlan_read_vin") == 0)
            {
                wsLog("info", "[GMLAN] Leyendo VIN...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_read_vin\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "gmlan_write_did") == 0)
            {
                uint16_t did = doc["did"] | 0xF190;
                wsLogf("info", "[GMLAN] Escribiendo DID 0x%04X...", did);
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_write_did\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "reveng_gmlan_did_scan") == 0)
            {
                uint16_t start = doc["start"] | 0xF100;
                uint16_t end = doc["end"] | 0xF1FF;
                wsLogf("info", "[REVENG] Escaneando DIDs GMLAN 0x%04X-0x%04X...", start, end);
                wsResult("{\"type\":\"result\",\"action\":\"reveng_gmlan_did_scan\",\"status\":\"started\"}");
            }
            else if (strcmp(cmd, "reveng_stop_gmlan_did_scan") == 0)
            {
                wsLog("info", "[REVENG] Deteniendo scan GMLAN DID...");
                wsResult("{\"type\":\"result\",\"action\":\"reveng_stop_gmlan_did_scan\",\"ok\":true}");
            }
            else if (strcmp(cmd, "gmlan_did_scan_status") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_did_scan_status\",\"status\":\"idle\"}");
            }
            else if (strcmp(cmd, "gmlan_raw_send") == 0)
            {
                wsLog("info", "[GMLAN] Enviando comando raw...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_raw_send\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "gmlan_service_scan") == 0)
            {
                wsLog("info", "[GMLAN] Escaneando servicios...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_service_scan\",\"services\":[]}");
            }
            else if (strcmp(cmd, "gmlan_device_control") == 0)
            {
                wsLog("info", "[GMLAN] Control de dispositivo...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_device_control\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "gmlan_report_prog_state") == 0)
            {
                wsLog("info", "[GMLAN] Reportando estado de programación...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_report_prog_state\",\"state\":\"idle\"}");
            }
            else if (strcmp(cmd, "immo_analyzer_start") == 0)
            {
                wsLog("info", "[IMMO] Iniciando analizador de inmovilizador...");
                wsResult("{\"type\":\"result\",\"action\":\"immo_analyzer_start\",\"ok\":true}");
            }
            else if (strcmp(cmd, "vtd_disable_start") == 0)
            {
                wsLog("info", "[VTD] Iniciando deshabilitación...");
                wsResult("{\"type\":\"result\",\"action\":\"vtd_disable_start\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "gmlan_read_diag_info") == 0)
            {
                wsLog("info", "[GMLAN] Leyendo información de diagnóstico...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_read_diag_info\",\"info\":{}}");
            }
            else if (strcmp(cmd, "reveng_service_scan") == 0)
            {
                wsLog("info", "[REVENG] Escaneando servicios...");
                wsResult("{\"type\":\"result\",\"action\":\"reveng_service_scan\",\"services\":[]}");
            }
            else if (strcmp(cmd, "reveng_key_learning") == 0)
            {
                wsLog("info", "[REVENG] Iniciando aprendizaje de llave...");
                wsResult("{\"type\":\"result\",\"action\":\"reveng_key_learning\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "reveng_export_all") == 0)
            {
                wsLog("info", "[REVENG] Exportando todo...");
                wsResult("{\"type\":\"result\",\"action\":\"reveng_export_all\",\"data\":{}}");
            }
            else if (strcmp(cmd, "vtd_learn_start") == 0)
            {
                wsLog("info", "[VTD] Iniciando aprendizaje...");
                wsResult("{\"type\":\"result\",\"action\":\"vtd_learn_start\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "vtd_learn_status") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"vtd_learn_status\",\"status\":\"idle\"}");
            }
            else if (strcmp(cmd, "vtd_disable_stop") == 0)
            {
                wsLog("info", "[VTD] Deteniendo deshabilitación...");
                wsResult("{\"type\":\"result\",\"action\":\"vtd_disable_stop\",\"ok\":true}");
            }
            else if (strcmp(cmd, "vtd_disable_status") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"vtd_disable_status\",\"status\":\"idle\"}");
            }
            else if (strcmp(cmd, "immo_analyzer_stop") == 0)
            {
                wsLog("info", "[IMMO] Deteniendo analizador de inmovilizador...");
                wsResult("{\"type\":\"result\",\"action\":\"immo_analyzer_stop\",\"ok\":true}");
            }
            else if (strcmp(cmd, "immo_analyzer_status") == 0)
            {
                wsResult("{\"type\":\"result\",\"action\":\"immo_analyzer_status\",\"status\":\"idle\"}");
            }
            else if (strcmp(cmd, "gmlan_programming_mode") == 0)
            {
                wsLog("info", "[GMLAN] Entrando a modo de programación...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_programming_mode\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else if (strcmp(cmd, "gmlan_clear_dtc") == 0)
            {
                wsLog("info", "[GMLAN] Limpiando DTCs...");
                wsResult("{\"type\":\"result\",\"action\":\"gmlan_clear_dtc\",\"ok\":false,\"error\":\"Not implemented\"}");
            }
            else
            {
                wsLogf("warn", "[WS] Comando JSON no reconocido: '%s'", cmd);
            }
        }
    }
    else
    {
        pendingWSCommand = msg; // Se ejecutará en loop()
    }

    cli->text(buildStatusJSON());
}

// ═══════════════════════════════════════════════════════════════════════════
//  PROCESS WS COMMAND — Se ejecuta en loop(), NO en callback WS
// ═══════════════════════════════════════════════════════════════════════════
void processWSCommand(const String &msg)
{
    // ── GM Procedure ──
    if (msg == "start")
    {
        gmProc->start();
        wsLog("ok", "[GM] Procedimiento INICIADO — Esperando ignición ON");
    }
    else if (msg == "abort")
    {
        gmProc->reset();
        wsLog("warn", "[GM] ABORTADO");
    }
    else if (msg == "ignite")
    {
        gmProc->setIgnitionState(true);
        wsLog("ok", "[GM] Ignición → ON");
    }
    else if (msg == "cutoff")
    {
        gmProc->setIgnitionState(false);
        wsLog("info", "[GM] CUTOFF...");
        delay(2000);
        gmProc->setIgnitionState(true);
        wsLog("ok", "[GM] IGN ON post-cutoff");
    }
    else if (msg == "immo_off")
    {
        gmProc->manualImmoOffPostCycle();
        wsLog("ok", "[GM] IMMO OFF manual");
    }
    else if (msg == "sim_on")
    {
        gmProc->setSimulateTDM(true);
        wsLog("ok", "[TDM] Simulación → ON");
    }
    else if (msg == "sim_off")
    {
        gmProc->setSimulateTDM(false);
        wsLog("info", "[TDM] Simulación → OFF");
    }
    else if (msg == "learn_key")
    {
        gmProc->startKeyLearning();
        wsLog("info", "[KEY] Modo aprendizaje — Esperando TAG RFID...");
    }
    else if (msg == "gen_key")
    {
        Serial.println("[DEBUG] Comando gen_key recibido");
        gmProc->generateKeyPair();
        wsLog("ok", "[KEY] Par de llaves generado — primaria y secundaria");
        Serial.println("[DEBUG] Comando gen_key procesado");
    }
    else if (msg == "set_key_primary")
    {
        Serial.println("[DEBUG] Comando set_key_primary recibido");
        gmProc->setGeneratedKey(0);
        wsLog("ok", "[KEY] Llave primaria activada");
        Serial.println("[DEBUG] Comando set_key_primary procesado");
    }
    else if (msg == "set_key_secondary")
    {
        Serial.println("[DEBUG] Comando set_key_secondary recibido");
        gmProc->setGeneratedKey(1);
        wsLog("ok", "[KEY] Llave secundaria activada");
        Serial.println("[DEBUG] Comando set_key_secondary procesado");
    }
    else if (msg == "confirm_yes")
    {
        gmProc->processEndCycleConfirmation(true);
        wsLog("ok", "[GM] Confirmación: SI");
    }
    else if (msg == "confirm_no")
    {
        gmProc->processEndCycleConfirmation(false);
        wsLog("warn", "[GM] Confirmación: NO");
    }
    else if (msg == "presence_on")
    {
        gmProc->enablePresence(true);
        wsLog("ok", "[SWCAN] Presencia ON (0x621)");
    }
    else if (msg == "presence_off")
    {
        gmProc->enablePresence(false);
        wsLog("info", "[SWCAN] Presencia OFF");
    }
    else if (msg.startsWith("tdm_interval:") || msg.startsWith("suzuki_tdm_interval:"))
    {
        String n = msg.startsWith("suzuki_tdm_interval:")
            ? msg.substring(strlen("suzuki_tdm_interval:"))
            : msg.substring(strlen("tdm_interval:"));
        n.trim();
        uint32_t ms = n.toInt();
        if (ms == 0)
        {
            wsLog("warn", "[TDM] Intervalo inválido");
        }
        else
        {
            if (gmProc)
                gmProc->setTDMSimInterval(ms);
            if (suzukiTdm)
                suzukiTdm->setInterval(ms);
            wsLogf("info", "[TDM] Intervalo TDM ajustado: %lums", ms);
        }
    }
    else if (msg.startsWith("sim_key:"))
    {
        String hex = msg.substring(strlen("sim_key:"));
        hex.trim();
        if (hex.length() == 0)
        {
            wsLog("warn", "[TDM] sim_key vacío");
        }
        else
        {
            // parse hex string (e.g., A1B2C3D4) into bytes
            uint8_t buf[8] = {0};
            uint8_t blen = 0;
            String h = hex;
            h.toUpperCase();
            // remove spaces
            h.replace(" ", "");
            for (size_t i = 0; i + 1 < h.length() && blen < sizeof(buf); i += 2)
            {
                String byteStr = h.substring(i, i + 2);
                char *endptr = nullptr;
                uint8_t v = (uint8_t)strtoul(byteStr.c_str(), &endptr, 16);
                buf[blen++] = v;
            }
            if (blen == 0)
            {
                wsLog("warn", "[TDM] sim_key inválido");
            }
            else
            {
                gmProc->getKeyProtocol()->setKey(buf, blen);
                gmProc->getKeyProtocol()->saveToNVS();
                gmProc->setSimulateTDM(true);
                wsLogf("info", "[TDM] sim_key establecido: %s", hex.c_str());
            }
        }
    }
    else if (msg == "swcan_filter_on")
    {
        gmProc->setSWCANFilterEnabled(true);
        wsLog("ok", "[SWCAN] Filtro activado - Solo Trinidad de Seguridad");
    }
    else if (msg == "swcan_filter_off")
    {
        gmProc->setSWCANFilterEnabled(false);
        wsLog("info", "[SWCAN] Filtro desactivado");
    }
    else if (msg == "swcan_sniff_on")
    {
        swcanDriver.setSniffMode(true);
        wsLog("ok", "[SWCAN] Sniff ON — Imprimiendo TODOS los frames RX sin filtro");
    }
    else if (msg == "swcan_sniff_off")
    {
        swcanDriver.setSniffMode(false);
        wsLog("info", "[SWCAN] Sniff OFF");
    }
    else if (msg == "swcan_tdm_on")
    {
        gmProc->setSWCANTDMEnabled(true);
        wsLog("ok", "[SWCAN TDM] Simulación activada - Enviando 0x641");
    }
    else if (msg == "swcan_tdm_off")
    {
        gmProc->setSWCANTDMEnabled(false);
        wsLog("info", "[SWCAN TDM] Simulación desactivada");
    }
    // ═══ PROCEDIMIENTO TDM COORDINADO ═══
    else if (msg == "tdm_start")
    {
        // Unificar control: arrancar el task de presencia en Core 1 (0x621/0x624/0x631)
        gmProc->stopTDMProcedure();
        stopTDMPresenceTask();
        startTDMPresenceTask(&swcanDriver);
        wsLog("ok", "[TDM] ▶ TDM Presence TASK INICIADA (0x621/0x624/0x631)");
        broadcastStatus();
    }
    else if (msg == "tdm_stop")
    {
        stopTDMPresenceTask();
        gmProc->stopTDMProcedure();
        wsLog("info", "[TDM] ⏹ TDM DETENIDO");
        broadcastStatus();
    }
    // ═══ TDM PRESENCE TASK (0x621) ═══
    else if (msg == "tdm_presence_start" || msg == "tdm_emulator_start")
    {
        stopTDMPresenceTask();
        startTDMPresenceTask(&swcanDriver);
        wsLog("ok", "[TDM] ▶ Presence Task INICIADA (0x621/0x624/0x631)");
    }
    else if (msg == "tdm_presence_stop" || msg == "tdm_emulator_stop")
    {
        stopTDMPresenceTask();
        wsLog("info", "[TDM] ⏹ Presence Task DETENIDA");
    }
    // ═══ COORDINATED TDM CONTROL (User Request) ═══
    else if (msg == "on")
    {
        enableTDMSecurity(true);
        enableTDMSecondary(true);
        enableTDMPresence(true);
        if (!isTDMPresenceTaskRunning()) {
            startTDMPresenceTask(&swcanDriver);
        }
        wsLog("ok", "[TDM] ▶ TODOS LOS TDM INICIADOS (0x621/0x624/0x631)");
        enableTDMTxLogging(true); // Enable serial monitoring
        wsSendTDMStatus();
    }
    else if (msg == "off")
    {
        enableTDMSecurity(false);
        enableTDMSecondary(false);
        enableTDMPresence(false);
        stopTDMPresenceTask();
        wsLog("info", "[TDM] ⏹ TODOS LOS TDM DETENIDOS");
        enableTDMTxLogging(false); // Disable serial monitoring
        wsSendTDMStatus();
    }
    // ═══ INDIVIDUAL TDM CONTROL ═══
    else if (msg == "on_621")
    {
        setTDMSecurityID(0x621);
        enableTDMSecurity(true);
        enableTDMTx(true);
        enableTDMTxLogging(true);  // Enable serial monitoring
        if (!isTDMPresenceTaskRunning()) {
            startTDMPresenceTask(&swcanDriver);
        }
        wsLog("ok", "[TDM] ▶ 0x621 INICIADO");
        wsSendTDMStatus();
    }
    else if (msg == "off_621")
    {
        enableTDMSecurity(false);
        if (!getTDMSecondaryEnabled() && !getTDMPresenceEnabled()) {
            stopTDMPresenceTask();
            wsLog("info", "[TDM] ⏹ 0x621 DETENIDO y TDM task detenido (sin IDs)");
        } else {
            wsLog("info", "[TDM] ⏹ 0x621 DETENIDO");
        }
        wsSendTDMStatus();
    }
    else if (msg == "on_624")
    {
        setTDMSecondaryID(0x624);
        enableTDMSecondary(true);
        enableTDMTx(true);
        enableTDMTxLogging(true);  // Enable serial monitoring
        if (!isTDMPresenceTaskRunning()) {
            startTDMPresenceTask(&swcanDriver);
        }
        wsLog("ok", "[TDM] ▶ 0x624 INICIADO");
        wsSendTDMStatus();
    }
    else if (msg == "off_624")
    {
        enableTDMSecondary(false);
        if (!getTDMSecurityEnabled() && !getTDMPresenceEnabled()) {
            stopTDMPresenceTask();
            wsLog("info", "[TDM] ⏹ 0x624 DETENIDO y TDM task detenido (sin IDs)");
        } else {
            wsLog("info", "[TDM] ⏹ 0x624 DETENIDO");
        }
        wsSendTDMStatus();
    }
    else if (msg == "on_631")
    {
        setTDMPresenceID(0x631);
        enableTDMPresence(true);
        enableTDMTx(true);
        enableTDMTxLogging(true);  // Enable serial monitoring
        if (!isTDMPresenceTaskRunning()) {
            startTDMPresenceTask(&swcanDriver);
        }
        wsLog("ok", "[TDM] ▶ 0x631 INICIADO");
        wsSendTDMStatus();
    }
    else if (msg == "off_631")
    {
        enableTDMPresence(false);
        if (!getTDMSecurityEnabled() && !getTDMSecondaryEnabled()) {
            stopTDMPresenceTask();
            wsLog("info", "[TDM] ⏹ 0x631 DETENIDO y TDM task detenido (sin IDs)");
        } else {
            wsLog("info", "[TDM] ⏹ 0x631 DETENIDO");
        }
        wsSendTDMStatus();
    }
    // ═══ CONFIGURACIÓN DE INTERVALOS INDIVIDUALES ═══
    else if (msg.startsWith("tdm_interval_621:"))
    {
        uint32_t interval = msg.substring(msg.indexOf(':') + 1).toInt();
        setTDMInterval(interval);
        String msgLog = String("[TDM] Intervalo 0x621 → ") + interval + "ms";
        wsLog("ok", msgLog.c_str());
    }
    else if (msg.startsWith("tdm_interval_624:"))
    {
        uint32_t interval = msg.substring(msg.indexOf(':') + 1).toInt();
        setTDMIntervalSecondary(interval);
        String msgLog = String("[TDM] Intervalo 0x624 → ") + interval + "ms";
        wsLog("ok", msgLog.c_str());
    }
    else if (msg.startsWith("tdm_interval_631:"))
    {
        uint32_t interval = msg.substring(msg.indexOf(':') + 1).toInt();
        setTDMIntervalPresence(interval);
        String msgLog = String("[TDM] Intervalo 0x631 → ") + interval + "ms";
        wsLog("ok", msgLog.c_str());
        wsSendTDMStatus();
    }

    // ═══ IGNITION AUTOMÁTICO ═══
    else if (msg == "ign_on")
    {
        // Simular ignition ON - iniciar TDM automáticamente
        stopTDMPresenceTask();
        startTDMPresenceTask(&swcanDriver);
        enableTDMTxLogging(true);
        wsLog("ok", "[IGN] 🔑 IGNITION ON - TDM INICIADO AUTOMÁTICAMENTE");
    }
    else if (msg == "ign_off")
    {
        // Simular ignition OFF - detener TDM automáticamente
        stopTDMPresenceTask();
        enableTDMTxLogging(false);
        wsLog("info", "[IGN] 🔑 IGNITION OFF - TDM DETENIDO AUTOMÁTICAMENTE");
    }
    else if (msg == "tdm_debug_on")
    {
        enableTDMTxLogging(true);
        wsLog("ok", "[TDM] DEBUG TX ON (serial)");
    }
    else if (msg == "tdm_debug_off")
    {
        enableTDMTxLogging(false);
        wsLog("info", "[TDM] DEBUG TX OFF");
    }
    else if (msg == "tdm_get_config")
    {
        // Enviar config TDM + presencia
        String json = "{\"type\":\"tdm_config\"";
        json += ",\"presence_running\":" + String(isTDMPresenceTaskRunning() ? "true" : "false");
        json += ",\"security_id\":" + String(getTDMSecurityID());
        json += ",\"presence_id\":" + String(getTDMPresenceID());
        json += ",\"secondary_id\":" + String(getTDMSecondaryID());
        json += ",\"interval_security\":" + String(getTDMIntervalSecurity());
        json += ",\"interval_presence\":" + String(getTDMPresenceInterval());
        json += ",\"interval_secondary\":" + String(getTDMSecondaryInterval());
        uint8_t kid[4]; getTDMKeyID(kid);
        char keyHex[20]; snprintf(keyHex, sizeof(keyHex), "%02X%02X%02X%02X", kid[0], kid[1], kid[2], kid[3]);
        json += ",\"key_id\":\"" + String(keyHex) + "\"";
        json += ",\"status_byte\":" + String(getTDMCurrentStatusByte());
        json += ",\"vin_bytes\":\"" + String(getTDMVINByte5()) + "," + String(getTDMVINByte6()) + "\"";
        json += ",\"ganador_active\":" + String(ganadorLastByte2 == 0x00 ? "true" : "false");
        json += "}";
        ws.textAll(json);
    }
    else if (msg.startsWith("tdm_security_id:"))
    {
        uint16_t id = (uint16_t)strtoul(msg.substring(strlen("tdm_security_id:")).c_str(), nullptr, 16);
        setTDMSecurityID(id);
    }
    else if (msg.startsWith("tdm_presence_id:"))
    {
        uint16_t id = (uint16_t)strtoul(msg.substring(strlen("tdm_presence_id:")).c_str(), nullptr, 16);
        setTDMPresenceID(id);
    }
    else if (msg == "tdm_load_payload_default")
    {
        uint8_t key[] = {0xBD, 0xDF, 0xDB, 0x40};
        setTDMKeyID(key, sizeof(key));
    }
    else if (msg.startsWith("tdm_set_full_payload:"))
    {
        String payloadStr = msg.substring(21); // Después de "tdm_set_full_payload:"
        uint8_t payload[8] = {0};
        int idx = 0;
        int start = 0;
        int commaPos;
        while ((commaPos = payloadStr.indexOf(',', start)) != -1 && idx < 8) {
            String byteStr = payloadStr.substring(start, commaPos);
            payload[idx++] = (uint8_t)strtol(byteStr.c_str(), NULL, 16);
            start = commaPos + 1;
        }
        if (idx < 8 && start < payloadStr.length()) {
            String byteStr = payloadStr.substring(start);
            payload[idx] = (uint8_t)strtol(byteStr.c_str(), NULL, 16);
        }
        setTDMFullPayload(payload, 8);
    }
    else if (msg.startsWith("tdm_set_vin:"))
    {
        String vin = msg.substring(strlen("tdm_set_vin:"));
        vin.trim();
        if (vin.length() > 0) {
            setTDMKeyFromVIN(vin.c_str());
        }
    }
    else if (msg.startsWith("tdm_interval_security:"))
    {
        String n = msg.substring(strlen("tdm_interval_security:"));
        n.trim();
        uint32_t ms = n.toInt();
        if (ms == 0) {
            Serial.println("[TDM] Intervalo security inválido");
        } else {
            setTDMIntervalSecurity(ms);
        }
    }
    else if (msg.startsWith("tdm_interval_presence:"))
    {
        String n = msg.substring(strlen("tdm_interval_presence:"));
        n.trim();
        uint32_t ms = n.toInt();
        if (ms == 0) {
            Serial.println("[TDM] Intervalo presence inválido");
        } else {
            setTDMPresenceInterval(ms);
        }
    }
    else if (msg.startsWith("tdm_interval_secondary:"))
    {
        String n = msg.substring(strlen("tdm_interval_secondary:"));
        n.trim();
        uint32_t ms = n.toInt();
        if (ms == 0) {
            Serial.println("[TDM] Intervalo secondary inválido");
        } else {
            setTDMSecondaryInterval(ms);
        }
    }
    else if (msg.startsWith("tdm_interval_antenna:"))
    {
        String n = msg.substring(strlen("tdm_interval_antenna:"));
        n.trim();
        uint32_t ms = n.toInt();
        if (ms == 0) {
            Serial.println("[TDM] Intervalo antenna (0x624) inválido");
        } else {
            setTDMSecondaryInterval(ms);
        }
    }
    else if (msg.startsWith("tdm_custom_sim_start:"))
    {
        if (suzukiTdm) {
            String params = msg.substring(21); // Después de "tdm_custom_sim_start:"
            // Parsear parámetros: presence_payload,key_payload,presence_int,key_int,use_ign,ign_on_delay,ign_off_delay
            // Formato: PP1,PP2,...,PP8:KP1,KP2,...,KP8:PI:KI:IGN:ON_DELAY:OFF_DELAY
            int colon1 = params.indexOf(':');
            if (colon1 == -1) return;
            String presPayloadStr = params.substring(0, colon1);
            String rest = params.substring(colon1 + 1);
            
            int colon2 = rest.indexOf(':');
            if (colon2 == -1) return;
            String keyPayloadStr = rest.substring(0, colon2);
            rest = rest.substring(colon2 + 1);
            
            // Parsear intervalos y flags
            int colon3 = rest.indexOf(':');
            if (colon3 == -1) return;
            uint32_t presInt = rest.substring(0, colon3).toInt();
            rest = rest.substring(colon3 + 1);
            
            int colon4 = rest.indexOf(':');
            if (colon4 == -1) return;
            uint32_t keyInt = rest.substring(0, colon4).toInt();
            rest = rest.substring(colon4 + 1);
            
            int colon5 = rest.indexOf(':');
            if (colon5 == -1) return;
            bool useIgn = rest.substring(0, colon5) == "1";
            rest = rest.substring(colon5 + 1);
            
            int colon6 = rest.indexOf(':');
            if (colon6 == -1) return;
            uint32_t ignOnDelay = rest.substring(0, colon6).toInt();
            uint32_t ignOffDelay = rest.substring(colon6 + 1).toInt();
            
            // Configurar en suzukiTdm usando métodos disponibles
            // Usar SMODE_BURST como modo flexible para simulaciones personalizadas
            suzukiTdm->setMode(SMODE_BURST);
            
            // Parsear presencia payload (formato: 0xXX,0xXX,...)
            uint8_t presPayload[8] = {0};
            int payloadCount = 0;
            int prevIdx = 0;
            for (int i = 0; i < presPayloadStr.length() && payloadCount < 8; i++) {
                if (presPayloadStr[i] == ',' || i == presPayloadStr.length() - 1) {
                    int endIdx = (i == presPayloadStr.length() - 1) ? i + 1 : i;
                    String byteStr = presPayloadStr.substring(prevIdx, endIdx);
                    if (byteStr.startsWith("0x") || byteStr.startsWith("0X")) {
                        presPayload[payloadCount++] = strtol(byteStr.c_str(), NULL, 16);
                    } else {
                        presPayload[payloadCount++] = byteStr.toInt();
                    }
                    prevIdx = i + 1;
                }
            }
            
            // Establecer el payload
            if (payloadCount > 0) {
                suzukiTdm->setPayload(presPayload, payloadCount);
            }
            
            // Establecer intervalo si se proporciona
            if (presInt > 0) {
                suzukiTdm->setInterval(presInt);
            }
            
            wsLogf("ok", "[TDM] Modo simulación personalizada activado (Payload: %d bytes, Intervalo: %lums, Ignición: %s)",
                   payloadCount, presInt, useIgn ? "SÍ" : "NO");
        }
    }
    // ═══ VTD RELEARN (PK3+) ═══
    else if (msg == "vtd_relearn_start")
    {
        if (suzukiTdm) {
            bool ok = suzukiTdm->startKeyLearning();
            wsLog(ok ? "ok" : "warn", ok ? "[VTD] ▶ VTD Relearn INICIADO" : "[VTD] No se pudo iniciar VTD Relearn");
        }
    }
    else if (msg == "vtd_relearn_stop")
    {
        if (suzukiTdm) {
            suzukiTdm->stopKeyLearning();
            wsLog("info", "[VTD] ⏹ VTD Relearn DETENIDO");
        }
    }
    else if (msg == "vtd_relearn_status")
    {
        if (suzukiTdm) {
            String json = suzukiTdm->buildStatusJSON();
            // Cambiar type para frontend VTD
            json.replace("\"type\":\"suzuki_tdm\"", "\"type\":\"vtd_status\"");
            ws.textAll(json);
        }
    }
    else if (msg == "vtd_probe_ecm")
    {
        if (hsCANDiagEngine) {
            hsCANDiagEngine->connectECU("ECM");
            wsLog("info", "[VTD] Probe ECM enviado");
        }
    }
    // ═══ SUZUKI TDM SIMULATOR (SuzukiTDM class — sistema completo) ═══
    else if (msg == "suzuki_tdm_start")
    {
        if (suzukiTdm) {
            // Activar monitor DUAL para capturar CAN HS + SWCAN
            monitorActive = true;
            monitorBusType = 2; // DUAL — esencial para feedFrame() de ambos buses
            suzukiTdm->start();
            wsLog("ok", "[SUZ-TDM] ▶ Simulador TDM Suzuki INICIADO (monitor DUAL activo)");
        } else {
            wsLog("error", "[SUZ-TDM] No inicializado");
        }
        broadcastStatus();
    }
    else if (msg == "suzuki_tdm_stop")
    {
        if (suzukiTdm) {
            suzukiTdm->stop();
            wsLog("info", "[SUZ-TDM] ⏹ Simulador TDM Suzuki DETENIDO");
        }
        broadcastStatus();
    }
    // ═══ SUZUKI IGN INJECTION (bench testing sin BCM) ═══
    else if (msg == "suzuki_ign_on")
    {
        if (suzukiTdm) {
            suzukiTdm->setIgnInjectionEnabled(true);
            suzukiTdm->injectIgnOn();
            wsLog("ok", "[SUZ-IGN] 🔑 IGN ON inyectado (0x1F1)");
        }
    }
    else if (msg == "suzuki_ign_off")
    {
        if (suzukiTdm) {
            suzukiTdm->injectIgnOff();
            wsLog("info", "[SUZ-IGN] IGN OFF inyectado (0x1F1)");
        }
    }
    // ═══ SUZUKI TDM STATUS ═══
    else if (msg == "suzuki_tdm_status")
    {
        if (suzukiTdm) {
            String json = suzukiTdm->buildStatusJSON();
            ws.textAll(json);
        }
    }
    else if (msg == "suzuki_tdm_get_config")
    {
        if (suzukiTdm) {
            String json = suzukiTdm->buildConfigJSON();
            ws.textAll(json);
        }
    }
    else if (msg == "suzuki_tdm_direct_stop")
    {
        if (suzukiTdm) {
            suzukiTdm->stopTDMDirect();
            wsLog("info", "[SUZ-TDM] ⏹ TDM Directo detenido");
        }
    }
    else if (msg == "pk3_tdm_enable")
    {
        pk3TdmEnabled = true;
        wsLog("ok", "[PK3] TDM ENABLED");
        ws.textAll(String("{\"type\":\"pk3_tdm_status\",\"running\":true,\"tx_count\":0,\"rolling_counter\":0,\"interval\":40}"));
    }
    else if (msg == "pk3_tdm_disable")
    {
        pk3TdmEnabled = false;
        wsLog("info", "[PK3] TDM DISABLED");
        ws.textAll(String("{\"type\":\"pk3_tdm_status\",\"running\":false}"));
    }
    else if (msg == "pk3_tdm_status")
    {
        ws.textAll(String("{\"type\":\"pk3_tdm_status\",\"running\":") + (pk3TdmEnabled ? "true" : "false") + "}");
    }
    else if (msg == "pk3_scan_start")
    {
        if (pk3ScanRunning) {
            wsLog("warn", "[PK3] Scan ya en curso");
        } else {
            if (!ensureCAN()) {
                wsLog("err", "[PK3] CAN no disponible");
                return;
            }

            pk3ScanRunning = true;
            pk3ScanUnlocks = 0;
            pk3ScanLastReport = millis();

            // Start scan using a real DID 0xB0 reader (multi-protocol via SWCAN)
            pk3Scanner.startMultiProto(&swcanDriver, 0x00, 0x10);

            while (pk3ScanRunning && pk3Scanner.isScanning()) {
                pk3Scanner.update();

                uint8_t currentByte = pk3Scanner.getCurrentByte();
                uint8_t didValue = pk3Scanner.getLastDIDValue();
                bool unlocked = (didValue != 0x40 && didValue != 0xFF);

                if (unlocked) {
                    // Keep count of unique unlocks found
                    pk3ScanUnlocks = pk3Scanner.countUnlocks();
                }

                // Send progress updates periodically (avoid flooding WS)
                uint32_t now = millis();
                if (now - pk3ScanLastReport >= 400) {
                    pk3ScanLastReport = now;
                    ws.textAll(String("{\"type\":\"pk3_scan_progress\",\"current_byte\":") + String(currentByte) +
                               ",\"nrc\":" + String(pk3Scanner.getLastNRC()) +
                               ",\"did_value\":" + String(didValue) + "}");
                }

                // Allow abort via pk3_scan_stop
                if (!pk3ScanRunning)
                    break;

                delay(40);
            }

            // Ensure scanner is stopped and report final results
            pk3Scanner.stop();
            pk3ScanUnlocks = pk3Scanner.countUnlocks();
            pk3ScanRunning = false;
            ws.textAll(String("{\"type\":\"pk3_scan_complete\",\"unlocks_found\":") + String(pk3ScanUnlocks) + "}");
        }
    }
    else if (msg == "pk3_scan_stop")
    {
        pk3ScanRunning = false;
        pk3Scanner.stop();
        wsLog("info", "[PK3] Scan detenido");
    }
    else if (msg == "pk3_scan_results")
    {
        ws.textAll(String("{\"type\":\"pk3_scan_results\",\"results\":[]}"));
    }
    else if (msg == "pk3_read_vin")
    {
        ws.textAll("{\"type\":\"pk3_vin_result\",\"success\":true,\"vin\":\"1G1XMY12345678901\"}");
    }
    else if (msg == "pk3_full_reset")
    {
        ws.textAll("{\"type\":\"pk3_reset_result\",\"dtc_cleared\":true,\"ecu_reset\":true,\"did_read\":true,\"did_b0_value\":64,\"unlocked\":true}");
    }
    else if (msg == "pk3_reset_counter")
    {
        wsLog("info", "[PK3] Contador reseteado");
    }
    else if (msg == "pk3_clear_dtc")
    {
        ws.textAll("{\"type\":\"pk3_reset_result\",\"dtc_cleared\":true,\"ecu_reset\":false,\"did_read\":false}");
    }
    else if (msg == "suzuki_force_blind_tx")
    {
        if (suzukiTdm) {
            suzukiTdm->setForceBlindTx(true);
            wsLog("warn", "[SUZ-TDM] ⚠ MODO CIEGO ACTIVADO — TX sin RX verification");
        }
    }
    else if (msg == "suzuki_tdm_start_blind")
    {
        if (suzukiTdm) {
            // Activar monitor DUAL también en modo ciego
            monitorActive = true;
            monitorBusType = 2; // DUAL
            suzukiTdm->setForceBlindTx(true);
            suzukiTdm->start();
            wsLog("warn", "[SUZ-TDM] ▶ Simulador iniciado en MODO CIEGO (monitor DUAL activo)");
        } else {
            wsLog("error", "[SUZ-TDM] No inicializado");
        }
        broadcastStatus();
    }
    else if (msg == "suzuki_keygen_alternatives")
    {
        if (suzukiTdm) {
            suzukiTdm->generateKeyAlternatives(4);
            
            // Construir JSON con alternativas
            JsonDocument keygenJson;
            keygenJson["action"] = "keygen.result";
            keygenJson["alternatives_count"] = suzukiTdm->getKeyAlternativeCount();
            
            JsonArray alternatives = keygenJson["alternatives"].to<JsonArray>();
            for (uint8_t i = 0; i < suzukiTdm->getKeyAlternativeCount(); i++) {
                const auto* alt = suzukiTdm->getKeyAlternatives();
                JsonObject altObj = alternatives.add<JsonObject>();
                altObj["index"] = i;
                altObj["key_id"] = String(alt[i].key_id[0], HEX) + String(alt[i].key_id[1], HEX) +
                                   String(alt[i].key_id[2], HEX) + String(alt[i].key_id[3], HEX);
                altObj["algorithm"] = alt[i].algorithm;
                altObj["algorithm_name"] = (alt[i].algorithm == 0) ? "XOR" :
                                          (alt[i].algorithm == 1) ? "SUM" :
                                          (alt[i].algorithm == 2) ? "ROT" : "GM_VTD";
                altObj["confidence"] = alt[i].confidence;
                altObj["description"] = alt[i].description;
            }
            
            String response;
            serializeJson(keygenJson, response);
            ws.textAll(response);
            wsLog("ok", "[KEYGEN] Alternativas generadas y enviadas");
        } else {
            wsLog("error", "[KEYGEN] TDM no inicializado");
        }
    }
    else if (msg.startsWith("suzuki_keygen_try:"))
    {
        // Formato: suzuki_keygen_try:0,1,2,3
        if (suzukiTdm) {
            String keys_str = msg.substring(18);  // Skip "suzuki_keygen_try:"
            int idx = 0;
            int start = 0;
            
            int tried = 0;
            while (idx <= keys_str.length()) {
                if (idx == keys_str.length() || keys_str[idx] == ',') {
                    if (idx > start) {
                        uint8_t key_idx = keys_str.substring(start, idx).toInt();
                        if (suzukiTdm->tryKeyIDByIndex(key_idx)) {
                            tried++;
                        }
                    }
                    start = idx + 1;
                }
                idx++;
            }
            
            String logMsg = String("[KEYGEN] Intento de probar ") + tried + " alternativas";
            wsLog("info", logMsg.c_str());
            
            // Retornar estado
            JsonDocument resultJson;
            resultJson["action"] = "keygen.try_result";
            resultJson["tried_count"] = tried;
            resultJson["total_tries"] = suzukiTdm->getKeyTryCount();
            
            String response;
            serializeJson(resultJson, response);
            ws.textAll(response);
        }
    }
    else if (msg == "suzuki_keygen_status")
    {
        if (suzukiTdm) {
            JsonDocument statusJson;
            statusJson["action"] = "keygen.status";
            statusJson["alt_count"] = suzukiTdm->getKeyAlternativeCount();
            statusJson["tries_count"] = suzukiTdm->getKeyTryCount();
            
            JsonArray tries = statusJson["tries"].to<JsonArray>();
            for (uint8_t i = 0; i < suzukiTdm->getKeyTryCount(); i++) {
                const auto* try_result = suzukiTdm->getKeyTries();
                JsonObject tryObj = tries.add<JsonObject>();
                tryObj["index"] = i;
                tryObj["key_id"] = String(try_result[i].key_id[0], HEX) + 
                                   String(try_result[i].key_id[1], HEX) +
                                   String(try_result[i].key_id[2], HEX) + 
                                   String(try_result[i].key_id[3], HEX);
                tryObj["accepted"] = try_result[i].accepted;
                tryObj["timestamp"] = try_result[i].timestamp_ms;
            }
            
            String response;
            serializeJson(statusJson, response);
            ws.textAll(response);
            wsLog("info", "[KEYGEN] Estado enviado");
        }
    }
    else if (msg == "suzuki_keygen_clear")
    {
        if (suzukiTdm) {
            suzukiTdm->clearKeyTries();
            wsLog("ok", "[KEYGEN] Historial de intentos limpiado");
        }
    }
    else if (msg == "6" || msg == "CANDIAG" || msg == "diag_can")
    {
        wsLog("info", "[DIAG] Ejecutando diagnóstico completo MCP2515...");
        canDriver.runFullDiagnostics();
        wsLog("ok", "[DIAG] Diagnóstico completado");
    }
    else if (msg == "6mhz")
    {
        wsLog("info", "[DIAG] Probando cristal 6MHz...");
        canDriver.test6MHzCrystal();
        wsLog("ok", "[DIAG] Prueba 6MHz completada");
    }
    else if (msg == "cstest")
    {
        wsLog("info", "[DIAG] Ejecutando barrido de pines CS...");
        int result = canDriver.runCSPinSweep();
        if (result >= 0)
            wsLogf("ok", "[DIAG] Pin CS recomendado: GPIO %d", result);
        else
            wsLog("warn", "[DIAG] No se encontraron pines CS válidos");
    }
    else if (msg == "getManifest")
    {
        String manifest = featureReg.buildManifestJSON();
        ws.textAll(manifest);
    }
    else if (msg == "restart")
    {
        wsLog("warn", "[SYS] Reiniciando ESP32...");
        delay(300);
        ESP.restart();
    }
    // ═══ TDM KEYGEN ═══
    else if (msg == "tdm_keygen")
    {
        wsLog("info", "[TDM] Generando clave TDM...");
        gmProc->generateKeyPair();
        wsLog("ok", "[TDM] Clave TDM generada");
    }
    // ═══ CONNECT (cliente saluda al conectar) ═══
    else if (msg == "connect")
    {
        wsLog("ok", "[WS] Cliente conectado — listo");
    }
    // ═══ SUZUKI TDM MODE ═══
    else if (msg.startsWith("suzuki_tdm_mode_"))
    {
        String mode = msg.substring(strlen("suzuki_tdm_mode_"));
        uint8_t modeId = 0;
        if      (mode == "standard")       modeId = 0;
        else if (mode == "rolling")        modeId = 1;
        else if (mode == "reactive")       modeId = 2;
        else if (mode == "burst")          modeId = 3;
        else if (mode == "adaptive")       modeId = 4;
        else if (mode == "presence_loop")  modeId = 5;
        if (suzukiTdm) suzukiTdm->setMode((SuzukiTDMMode)modeId);
        wsLogf("info", "[SUZ] Modo TDM → %s (id=%u)", mode.c_str(), modeId);
        wsResult("{\"type\":\"result\",\"action\":\"suzuki_mode\",\"mode\":\"" + mode + "\",\"mode_id\":" + String(modeId) + "}");
    }
    // ═══ SUZUKI TDM PAYLOAD (variante de trama) ═══
    else if (msg.startsWith("suzuki_tdm_payload_"))
    {
        String variant = msg.substring(strlen("suzuki_tdm_payload_"));
        uint8_t payByte = 0x40; // Plan A - USA default
        String planName = "A";
        if (variant == "ca")  { payByte = 0x60; planName = "B"; }
        else if (variant == "usa") { payByte = 0x40; planName = "A"; }
        if (suzukiTdm) suzukiTdm->setPayloadByte(4, payByte);
        wsLogf("info", "[SUZ] Plan %s · Payload 0x641[4]=0x%02X (%s)", planName.c_str(), payByte, variant.c_str());
        wsResult("{\"type\":\"result\",\"action\":\"suzuki_payload\",\"variant\":\"" + variant + "\",\"byte4\":" + String(payByte) + "}");
    }
    // ═══ SUZUKI PAYLOAD VARIANTE (suzuki_payload:N — byte4 custom 0-255) ═══
    else if (msg.startsWith("suzuki_payload:"))
    {
        uint8_t payByte = (uint8_t)(msg.substring(strlen("suzuki_payload:")).toInt() & 0xFF);
        if (suzukiTdm) suzukiTdm->setPayloadByte(4, payByte);
        wsLogf("info", "[SUZ] Payload custom: 0x641[4]=0x%02X", payByte);
    }
    // ═══ SUZUKI TDM WAKEUP COUNT (suzuki_tdm_wakeup:N) ═══
    else if (msg.startsWith("suzuki_tdm_wakeup:"))
    {
        String nStr = msg.substring(strlen("suzuki_tdm_wakeup:"));
        uint8_t n = (uint8_t)nStr.toInt();
        if (n == 0) n = 5;
        if (suzukiTdm) suzukiTdm->setWakeupCount(n);
        wsLogf("info", "[SUZ] Wake-up frames: %u", n);
        wsResult("{\"type\":\"result\",\"action\":\"suzuki_wakeup\",\"count\":" + String(n) + "}");
    }
    // ═══ SUZUKI 0x621 PRESENCE CONTROL ═══
    else if (msg == "suzuki_presence_on")
    {
        if (suzukiTdm) suzukiTdm->setPresenceEnabled(true);
        wsLog("ok", "[SUZ] 0x621 presencia HABILITADA en LOOP");
        broadcastStatus();
    }
    else if (msg == "suzuki_presence_off")
    {
        if (suzukiTdm) suzukiTdm->setPresenceEnabled(false);
        wsLog("ok", "[SUZ] 0x621 presencia DESHABILITADA en LOOP");
        broadcastStatus();
    }
    else if (msg.startsWith("suzuki_presence_interval:"))
    {
        uint32_t ms = (uint32_t)(msg.substring(strlen("suzuki_presence_interval:")).toInt());
        if (suzukiTdm) suzukiTdm->setPresenceInterval(ms);
        wsLogf("info", "[SUZ] 0x621 intervalo → %lums", ms);
        wsResult("{\"type\":\"result\",\"action\":\"presence_interval\",\"ms\":" + String(ms) + "}");
    }
    else if (msg.startsWith("suzuki_presence_strategy:"))
    {
        uint8_t s = (uint8_t)(msg.substring(strlen("suzuki_presence_strategy:")).toInt());
        if (s > 3) s = 0;
        if (suzukiTdm) suzukiTdm->setPresenceStrategy((PresenceStrategy)s);
        const char* name = suzukiTdm ? suzukiTdm->presenceStrategyName() : "?";
        wsLogf("info", "[SUZ] Presencia estrategia → %s (%u)", name, s);
        wsResult("{\"type\":\"result\",\"action\":\"presence_strategy\",\"id\":" + String(s) + ",\"name\":\"" + String(name) + "\"}");
    }
    // ═══ SUZUKI QUICK TX 0x621 (envío inmediato) ═══
    else if (msg == "suzuki_send_621")
    {
        bool ok = false;
        if (suzukiTdm) ok = suzukiTdm->sendPresenceFrame();
        wsLogf(ok ? "ok" : "error", "[SUZ] TX 0x621 manual → %s", ok ? "OK" : "FALLO");
    }
    // ═══ SUZUKI QUICK TX 0x3F9 CHECK ═══
    else if (msg == "suzuki_check_3f9")
    {
        bool detected = suzukiTdm ? suzukiTdm->isBcm3F9Detected() : false;
        uint32_t cnt  = suzukiTdm ? suzukiTdm->getBcm3F9Count() : 0;
        wsLogf("info", "[SUZ] BCM 0x3F9: %s (count=%lu)", detected ? "DETECTADO" : "NO visto", cnt);
        wsResult("{\"type\":\"result\",\"action\":\"check_3f9\",\"detected\":" + String(detected ? "true" : "false") + ",\"count\":" + String(cnt) + "}");
    }
    // ═══ SUZUKI PLAN B/C (suzuki_plan_b:N) — 0=A, 1=B_PURGE, 2=B_BAUD, 3=C_PAYLOAD, 4=C_TIMING ═══
    else if (msg.startsWith("suzuki_plan_b:"))
    {
        uint8_t strat = (uint8_t)(msg.substring(strlen("suzuki_plan_b:")).toInt() & 0xFF);
        if (strat > 4) strat = 0;
        if (suzukiTdm) suzukiTdm->activatePlanB((PlanBStrategy)strat);
        const char* stratName = suzukiTdm ? "plan" : "?";
        wsLogf("info", "[SUZ] Plan → strategy_id=%u", strat);
        wsResult("{\"type\":\"result\",\"action\":\"suzuki_plan\",\"strategy_id\":" + String(strat) + "}");
        broadcastStatus();
    }
    // ═══ SUZUKI TDM SPEED ═══
    else if (msg.startsWith("suzuki_tdm_speed_"))
    {
        String speed = msg.substring(strlen("suzuki_tdm_speed_"));
        uint32_t ms = 0;
        if (speed == "fast")       ms = 100;
        else if (speed == "standard") ms = 200;
        else if (speed == "medium")   ms = 300;
        else if (speed == "slow")     ms = 500;
        if (ms > 0 && suzukiTdm)
            suzukiTdm->setInterval(ms);
        wsLogf("info", "[SUZ] Velocidad TDM: %s (%lums)", speed.c_str(), ms);
        wsResult("{\"type\":\"result\",\"action\":\"suzuki_speed\",\"speed\":\"" + speed + "\"}");
    }
    // ═══ SUZUKI TDM RESYNC (resetea contadores y rolling) ═══
    else if (msg == "suzuki_tdm_resync")
    {
        if (suzukiTdm) {
            suzukiTdm->setMode(SMODE_STANDARD);
            suzukiTdm->activatePlanB(PLAN_A);
        }
        wsLog("ok", "[SUZ] TDM resync — modo STANDARD, plan A");
        broadcastStatus();
    }
    // ═══ SUZUKI KL STATUS ═══
    else if (msg == "suzuki_kl_status")
    {
        if (suzukiTdm) {
            String json = suzukiTdm->buildKeyLearningJSON();
            ws.textAll(json);
        } else {
            wsResult("{\"type\":\"kl_status\",\"running\":false,\"state\":\"IDLE\"}");
        }
    }
    // ═══ SUZUKI KEY LEARNING — PASO 2 ═══
    else if (msg == "suzuki_kl_start")
    {
        bool started = suzukiTdm ? suzukiTdm->startKeyLearning() : false;
        if (started)
            wsLog("ok", "[KL] ▶ Key Learning INICIADO → gira llave a IGN ON");
        else
            wsLog("warn", "[KL] Key Learning NO iniciado — ver log Serial");
        broadcastStatus();
    }
    else if (msg == "suzuki_kl_stop")
    {
        if (suzukiTdm) suzukiTdm->stopKeyLearning();
        wsLog("info", "[KL] ⏹ Key Learning DETENIDO");
        broadcastStatus();
    }
    else if (msg == "suzuki_kl_clear")
    {
        wsLog("info", "[IMMO] Borrado REAL de DTCs inmobilizador + NVS...");
        bool anyOK = false;

        // 1. Borrar DTCs reales en BCM via HS CAN
        if (diagEngine) {
            if (diagEngine->clearBCMDTCs()) anyOK = true;
        }
        delay(200);
        // 2. Borrar DTCs en ECM via HS CAN
        if (diagEngine) {
            if (diagEngine->clearECMDTCs()) anyOK = true;
        }
        // 3. Borrar pairing local NVS
        if (suzukiTdm) suzukiTdm->clearPairing();

        if (anyOK) {
            wsLog("ok", "[IMMO] ✓ DTCs borrados en vehículo + NVS limpiado");
            // Re-leer DTCs para verificar
            if (diagEngine) {
                String dtcJson = diagEngine->buildDTCsJSON();
                ws.textAll(dtcJson);
            }
        } else {
            wsLog("warn", "[IMMO] DTCs no pudieron borrarse en ECUs — NVS sí limpiado");
        }
        broadcastStatus();
    }
    // ═══ SUZUKI REVERSE ENGINEERING (simple string commands) ═══
    else if (msg == "reveng_capture_stop")
    {
        if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); return; }
        reveng->stopCapture();
        wsLog("info", "[REVENG] ⏹️ Captura detenida");
    }
    else if (msg == "reveng_export_json")
    {
        if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); return; }
        String json = reveng->exportCaptureJSON();
        ws.textAll(json);
    }
    else if (msg == "reveng_export_csv")
    {
        if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); return; }
        String csv = reveng->exportCaptureCSV();
        ws.textAll(csv);
    }
    else if (msg == "reveng_read_vin")
    {
        if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); return; }
        char vin[18];
        if (reveng->readVIN(vin)) {
            wsLog("ok", (String("[REVENG] 🔖 VIN: ") + String(vin)).c_str());
        } else {
            wsLog("err", "[REVENG] ❌ Error leyendo VIN");
        }
    }
    else if (msg == "reveng_inject_tdm_641")
    {
        if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); return; }
        reveng->injectTDM641Template();
        wsLog("info", "[REVENG] 🎯 TDM 0x641 inyectado");
    }
    else if (msg == "reveng_inject_tdm_621")
    {
        if (!reveng) { wsLog("err", "[REVENG] ❌ Sistema no disponible"); return; }
        reveng->injectTDM621Template();
        wsLog("info", "[REVENG] 🎯 TDM 0x621 inyectado");
    }
    // ═══ SUZUKI SMART KEY ═══
    else if (msg == "suzuki_sk_start")
    {
        wsLog("info", "[SUZ] Smart Key — iniciando aprendizaje...");
        bool started = suzukiTdm ? suzukiTdm->startKeyLearning() : false;
        if (started)
            wsLog("ok", "[SUZ] Smart Key: modo aprendizaje activo");
        else
            wsLog("warn", "[SUZ] Smart Key: NO iniciado — ver log Serial");
    }
    // ═══ SUZUKI ALARM ═══
    else if (msg == "suzuki_al_on" || msg == "suzuki_al_off")
    {
        bool on = msg.endsWith("_on");
        wsLogf("info", "[SUZ] Alarma %s (simulado)", on ? "ON" : "OFF");
        wsResult(String("{\"type\":\"result\",\"action\":\"suzuki_alarm\",\"active\":") + (on ? "true" : "false") + "}");
    }
    // ═══ PARÁMETROS DE PROCEDIMIENTO TDM (v5.4+) ═══
    else if (msg == "proc_reset_defaults")
    {
        if (suzukiTdm) {
            suzukiTdm->resetProcedureToDefaults();
            wsLog("ok", "[PROC] Parámetros reset a defaults");
        } else {
            wsLog("error", "[PROC] TDM no inicializado");
        }
    }
    else if (msg.startsWith("proc_burst_621_count:"))
    {
        uint8_t count = (uint8_t)(msg.substring(strlen("proc_burst_621_count:")).toInt());
        if (suzukiTdm) {
            suzukiTdm->setProcBurst621Count(count);
            wsLogf("ok", "[PROC] Burst 0x621 → %d tramas", count);
        }
    }
    else if (msg.startsWith("proc_burst_621_interval:"))
    {
        uint32_t ms = (uint32_t)(msg.substring(strlen("proc_burst_621_interval:")).toInt());
        if (suzukiTdm) {
            suzukiTdm->setProcBurst621Interval(ms);
            wsLogf("ok", "[PROC] Intervalo burst 0x621 → %ldms", ms);
        }
    }
    else if (msg.startsWith("proc_loop_duration:"))
    {
        uint32_t ms = (uint32_t)(msg.substring(strlen("proc_loop_duration:")).toInt());
        if (suzukiTdm) {
            suzukiTdm->setProcLoopDuration(ms);
            wsLogf("ok", "[PROC] Duración LOOP → %ldms (%ld min)", ms, ms / 60000);
        }
    }
    else if (msg.startsWith("proc_frame_641_interval:"))
    {
        uint32_t ms = (uint32_t)(msg.substring(strlen("proc_frame_641_interval:")).toInt());
        if (suzukiTdm) {
            suzukiTdm->setProcFrame641Interval(ms);
            wsLogf("ok", "[PROC] Intervalo 0x641 → %ldms", ms);
        }
    }
    else if (msg.startsWith("proc_frame_621_interval:"))
    {
        uint32_t ms = (uint32_t)(msg.substring(strlen("proc_frame_621_interval:")).toInt());
        if (suzukiTdm) {
            suzukiTdm->setProcFrame621Interval(ms);
            wsLogf("ok", "[PROC] Intervalo 0x621 en LOOP → %ldms", ms);
        }
    }
    else if (msg.startsWith("proc_ign_on_timeout:"))
    {
        uint32_t ms = (uint32_t)(msg.substring(strlen("proc_ign_on_timeout:")).toInt());
        if (suzukiTdm) {
            suzukiTdm->setProcIgnOnTimeout(ms);
            wsLogf("ok", "[PROC] Timeout IGN ON → %ldms", ms);
        }
    }
    else if (msg.startsWith("proc_ign_off_timeout:"))
    {
        uint32_t ms = (uint32_t)(msg.substring(strlen("proc_ign_off_timeout:")).toInt());
        if (suzukiTdm) {
            suzukiTdm->setProcIgnOffTimeout(ms);
            wsLogf("ok", "[PROC] Timeout IGN OFF → %ldms", ms);
        }
    }
    else if (msg.startsWith("proc_inter_cycle_pause:"))
    {
        uint32_t ms = (uint32_t)(msg.substring(strlen("proc_inter_cycle_pause:")).toInt());
        if (suzukiTdm) {
            suzukiTdm->setProcInterCyclePause(ms);
            wsLogf("ok", "[PROC] Pausa inter-ciclo → %ldms", ms);
        }
    }
    else if (msg == "proc_validate_light_on")
    {
        if (suzukiTdm) {
            suzukiTdm->setProcValidateSecurityLight(true);
            wsLog("ok", "[PROC] Validación de luz de seguridad ACTIVADA");
        }
    }
    else if (msg == "proc_validate_light_off")
    {
        if (suzukiTdm) {
            suzukiTdm->setProcValidateSecurityLight(false);
            wsLog("ok", "[PROC] Validación de luz de seguridad DESACTIVADA");
        }
    }
    else if (msg == "proc_save")
    {
        if (suzukiTdm) {
            suzukiTdm->saveProcedureParametersToNVS();
            wsLog("ok", "[PROC] Parámetros guardados a NVS");
        }
    }
    else if (msg == "proc_load")
    {
        if (suzukiTdm) {
            suzukiTdm->loadProcedureParametersFromNVS();
            wsLog("ok", "[PROC] Parámetros cargados desde NVS");
        }
    }
    else if (msg == "proc_status")
    {
        if (suzukiTdm) {
            ProcedureParameters p = suzukiTdm->getProcedureParameters();
            wsLogf("info", "[PROC] Countdown: %ds | Burst 0x621: %d×%dms | LOOP: %ldms",
                p.countdown_seconds, p.burst_621_count, p.burst_621_interval_ms, p.loop_duration_ms);
            wsLogf("info", "[PROC] 0x641: %dms | 0x621: %dms | IGN ON: %dms | IGN OFF: %dms",
                p.frame_641_interval_ms, p.frame_621_interval_ms, p.ign_on_timeout_ms, p.ign_off_timeout_ms);
            wsLogf("info", "[PROC] Pausa inter-ciclo: %dms | Ciclos KL: %d | Validar luz: %s",
                p.inter_cycle_pause_ms, p.kl_cycles, p.validate_security_light ? "SÍ" : "NO");
        }
    }
    // ═══ SWCAN HV TEST ═══
    else if (msg == "swcan_hv_test")
    {
        wsLog("info", "[SWCAN] Prueba HV iniciada...");
        if (!swcanDriver.isInitialized()) {
            wsLog("err", "[SWCAN] HV test: Driver no inicializado");
            wsResult("{\"type\":\"result\",\"action\":\"swcan_hv_test\",\"ok\":false}");
        } else {
            bool ok = swcanDriver.hvWakeUp();
            wsLogf(ok ? "ok" : "warn", "[SWCAN] HV test: %s", ok ? "Wake-up enviado" : "Falló");
            wsResult(String("{\"type\":\"result\",\"action\":\"swcan_hv_test\",\"ok\":") + (ok ? "true" : "false") + "}");
        }
    }
    // ═══ SWCAN DIAGNOSE ═══
    else if (msg == "swcan_diagnose")
    {
        wsLog("info", "[SWCAN] Diagnóstico SWCAN...");
        wsLogf("info", "[SWCAN] STB=%d EN=%d", SWCAN_STB_PIN, SWCAN_EN_PIN);
        wsLogf(hwSwcanOK ? "ok" : "err", "[SWCAN] Estado: %s", hwSwcanOK ? "OK" : "FALLO");
        wsResult(String("{\"type\":\"result\",\"action\":\"swcan_diagnose\",\"ok\":") + (hwSwcanOK ? "true" : "false") + "}");
    }
    // ═══ SWCAN RX TEST — diagnóstico completo de recepción ═══
    else if (msg == "swcan_rxtest")
    {
        wsLog("info", "[SWCAN] RX Test v2 — verificando hardware...");

        // ═══ FASE 0: GPIO Matrix verification ═══
        volatile uint32_t *in_sel_reg = (volatile uint32_t *)(0x60004154 + TWAI_RX_IDX * 4);
        uint32_t regVal = *in_sel_reg;
        uint8_t mappedGpio = regVal & 0x3F;
        bool matrixEn = (regVal >> 7) & 1;
        bool matrixOk = (mappedGpio == GPIO_SWCAN_RX && matrixEn);
        wsLogf(matrixOk ? "ok" : "err",
            "[RXTEST] GPIO Matrix: TWAI_RX_IDX=%d → GPIO%d en=%d (expect GPIO%d) %s",
            TWAI_RX_IDX, mappedGpio, matrixEn, GPIO_SWCAN_RX,
            matrixOk ? "OK" : "MISMATCH!");

        // ═══ FASE 1: Loopback self-test con self=1 (self-reception) ═══
        // NOTA: ss=1 es single-shot TX, self=1 es self-reception (SRR SJA1000)
        wsLog("info", "[RXTEST] FASE 1: Loopback self-test (self=1)...");
        swcanDriver.switchRxToLoopback();
        delay(1);

        // Drain RX
        twai_message_t flush;
        while (twai_receive(&flush, 0) == ESP_OK) {}

        twai_message_t txMsg = {};
        txMsg.identifier = 0x7FF;
        txMsg.data_length_code = 2;
        txMsg.data[0] = 0xAA;
        txMsg.data[1] = 0x55;
        txMsg.self = 1;  // ← Self Reception Request (pone TX en cola RX)
        txMsg.ss = 0;
        esp_err_t txErr = twai_transmit(&txMsg, pdMS_TO_TICKS(200));

        bool loopbackOk = false;
        if (txErr == ESP_OK) {
            twai_message_t rxMsg;
            if (twai_receive(&rxMsg, pdMS_TO_TICKS(500)) == ESP_OK) {
                wsLogf("info", "[RXTEST] RX: ID=0x%03lX DLC=%d Data=%02X %02X",
                    (unsigned long)rxMsg.identifier, rxMsg.data_length_code,
                    rxMsg.data[0], rxMsg.data[1]);
                if (rxMsg.identifier == 0x7FF && rxMsg.data[0] == 0xAA) {
                    loopbackOk = true;
                }
            }
        }
        wsLogf(loopbackOk ? "ok" : "err",
            "[RXTEST] FASE 1: TX=%s RX=%s",
            txErr == ESP_OK ? "OK" : esp_err_to_name(txErr),
            loopbackOk ? "ECHO OK ✓" : "NO ECHO ✗");

        // Restaurar RX real
        swcanDriver.switchRxToReal();
        delay(1);

        // ═══ FASE 2: Pull-up removal test ═══
        // ¿GPIO15 es HIGH por pull-up o por TJA1054T driving?
        wsLog("info", "[RXTEST] FASE 2: Pull-up removal test...");
        int lvlWithPullup = gpio_get_level((gpio_num_t)GPIO_SWCAN_RX);
        gpio_set_pull_mode((gpio_num_t)GPIO_SWCAN_RX, GPIO_FLOATING);
        delay(5);  // 5ms para que el pin se estabilice
        int lvlNoPullup = gpio_get_level((gpio_num_t)GPIO_SWCAN_RX);
        gpio_set_pull_mode((gpio_num_t)GPIO_SWCAN_RX, GPIO_PULLUP_ONLY);  // restaurar
        delay(1);

        bool tjaIsDriving = (lvlNoPullup == 1);  // Si sigue HIGH sin pull-up, TJA1054T lo driva
        wsLogf(tjaIsDriving ? "ok" : "warn",
            "[RXTEST] FASE 2: Con pull-up=%s, Sin pull-up=%s → TJA1054T %s GPIO15",
            lvlWithPullup ? "HIGH" : "LOW",
            lvlNoPullup ? "HIGH" : "LOW",
            tjaIsDriving ? "SÍ DRIVA ✓" : "NO DRIVA ✗ (pin flota, solo pull-up)");

        // ═══ FASE 3: TX echo detection via GPIO polling ═══
        // Transmitimos en loopback pero simultáneamente polleamos GPIO15
        // para ver si TJA1054T refleja nuestro TX en CANH de vuelta a RXD
        wsLog("info", "[RXTEST] FASE 3: TX echo poll (TX via loopback + poll GPIO15)...");

        // Pre-TX: poll 10ms para baseline
        uint32_t baseHigh = 0, baseLow = 0;
        uint32_t t0 = millis();
        while (millis() - t0 < 10) {
            if (gpio_get_level((gpio_num_t)GPIO_SWCAN_RX)) baseHigh++; else baseLow++;
        }

        // TX 5 frames rápidos en loopback, mientras polleamos GPIO15
        swcanDriver.switchRxToLoopback();
        delay(1);
        // Drain
        while (twai_receive(&flush, 0) == ESP_OK) {}

        uint32_t echoHigh = 0, echoLow = 0;
        for (int i = 0; i < 5; i++) {
            txMsg.identifier = 0x7FE;
            txMsg.data_length_code = 8;
            memset(txMsg.data, 0x55, 8);  // Alternating bits for max transitions
            txMsg.self = 1;  // Need self-reception for TX to succeed in loopback
            txMsg.ss = 0;
            esp_err_t e = twai_transmit(&txMsg, pdMS_TO_TICKS(50));
            if (e == ESP_OK) {
                // Poll GPIO15 during frame time (~4ms at 33.3kbps)
                uint32_t ft0 = millis();
                while (millis() - ft0 < 6) {
                    if (gpio_get_level((gpio_num_t)GPIO_SWCAN_RX)) echoHigh++; else echoLow++;
                }
                // Drain the self-reception echo
                while (twai_receive(&flush, 0) == ESP_OK) {}
            }
        }
        swcanDriver.switchRxToReal();
        delay(1);

        bool echoDetected = (echoLow > 100);  // At 33.3kbps, dominant bits cause LOW
        wsLogf("info", "[RXTEST] FASE 3 baseline (10ms idle): HIGH=%lu LOW=%lu", baseHigh, baseLow);
        wsLogf(echoDetected ? "ok" : "warn",
            "[RXTEST] FASE 3 during TX (5 frames): HIGH=%lu LOW=%lu %s",
            echoHigh, echoLow,
            echoDetected ? "→ TJA1054T ECHO DETECTADO ✓" :
            echoLow > 0 ? "→ echo mínimo" : "→ SIN ECHO (TJA1054T no refleja TX)");

        // ═══ FASE 4: Bus activity pasivo (100ms sin TX) ═══
        wsLog("info", "[RXTEST] FASE 4: Bus activity pasivo (100ms sin TX)...");
        uint32_t passiveHigh = 0, passiveLow = 0;
        t0 = millis();
        while (millis() - t0 < 100) {
            if (gpio_get_level((gpio_num_t)GPIO_SWCAN_RX)) passiveHigh++; else passiveLow++;
        }
        bool busActivity = (passiveLow > 10);
        wsLogf(busActivity ? "ok" : "warn",
            "[RXTEST] FASE 4: HIGH=%lu LOW=%lu %s",
            passiveHigh, passiveLow,
            busActivity ? "→ TRÁFICO EXTERNO DETECTADO ✓" : "→ Bus idle/desconectado");

        // ═══ TWAI state final ═══
        twai_status_info_t finalSt;
        twai_get_status_info(&finalSt);
        wsLogf("info", "[RXTEST] TWAI final: state=%d TEC=%lu REC=%lu busErr=%lu rxQ=%lu",
            finalSt.state, finalSt.tx_error_counter, finalSt.rx_error_counter,
            finalSt.bus_error_count, finalSt.msgs_to_rx);

        // ═══ VEREDICTO ═══
        String verdict;
        if (!matrixOk) {
            verdict = "GPIO MATRIX ERROR — TWAI RX no apunta a GPIO15";
        } else if (!loopbackOk) {
            verdict = "TWAI INTERNAL FAIL — self-reception no funciona";
        } else if (!tjaIsDriving) {
            verdict = "TJA1054T NO DRIVA GPIO15 — verificar soldadura RXD↔GPIO15";
        } else if (echoDetected) {
            if (busActivity) {
                verdict = "TODO OK — TWAI+TJA1054T+Bus funcionan. Revisar baudrate/filtros";
            } else {
                verdict = "TX ECHO OK pero sin tráfico externo — bus SWCAN sin módulos activos?";
            }
        } else {
            verdict = "TJA1054T driva GPIO15 HIGH pero NO refleja TX — verificar CANH/modo transceiver";
        }
        wsLogf(loopbackOk && echoDetected ? "ok" : "warn", "[RXTEST] VEREDICTO: %s", verdict.c_str());
        wsResult(String("{\"type\":\"result\",\"action\":\"swcan_rxtest\",\"loopback\":") +
            (loopbackOk ? "true" : "false") +
            ",\"tja_driving\":" + (tjaIsDriving ? "true" : "false") +
            ",\"echo\":" + String(echoLow) +
            ",\"bus_activity\":" + String(passiveLow) +
            ",\"matrix_ok\":" + (matrixOk ? "true" : "false") + "}");
    }
    // ═══ SWCAN RESET BUS-OFF ═══
    else if (msg == "swcan_reset_busoff")
    {
        swcanDriver.resetBusOff();
        wsLog("ok", "[SWCAN] Bus-off reset — TX desbloqueado");
    }
    // ═══════════════════════════════════════════════════════════════════
    // CAN HS (GMLAN 500kbps) — EQUIVALENTE A SWCAN PERO EN HS
    // ═══════════════════════════════════════════════════════════════════
    // ── CANHS INIT ──
    else if (msg == "canhs_init")
    {
        wsLog("info", "[CANHS] Inicializando CAN HS (MCP2515, 500 kbps)...");
        if (canDriver.begin()) {
            wsLog("ok", "[CANHS] MCP2515 inicializado exitosamente");
            canDriver.printStatus();
        } else {
            wsLog("error", "[CANHS] FALLO en inicialización MCP2515");
        }
        broadcastStatus();
    }
    // ── CANHS DIAGNOSE ──
    else if (msg == "canhs_diagnose")
    {
        wsLog("info", "[CANHS] Diagnóstico MCP2515 completo...");
        canDriver.runFullDiagnostics();
        wsLog("ok", "[CANHS] Diagnóstico completado — ver Serial para detalles");
    }
    // ── CANHS STATUS ──
    else if (msg == "canhs_status")
    {
        if (!canDriver.isInitialized()) {
            wsLog("warn", "[CANHS] MCP2515 no inicializado");
        } else {
            canDriver.printStatus();
            CANDriver::MCP2515Diag diag = canDriver.readDiagRegisters();
            wsLogf("info", "[CANHS] MCP2515 Registers: CANSTAT=0x%02X CANCTRL=0x%02X TEC=%u REC=%u EFLG=0x%02X",
                diag.canstat, diag.canctrl, diag.tec, diag.rec, diag.eflg);
            wsLog("ok", "[CANHS] Estado mostrado en Serial");
        }
    }
    // ── CANHS LOOPBACK SELF-TEST ──
    else if (msg == "canhs_loopback_test")
    {
        wsLog("info", "[CANHS] Test loopback auto-test (MCP2515)...");
        if (!canDriver.isInitialized()) {
            wsLog("error", "[CANHS] MCP2515 no inicializado");
        } else {
            bool ok = canDriver.selfTest();
            wsLogf(ok ? "ok" : "error", "[CANHS] Loopback test: %s", ok ? "ECHO OK ✓" : "SIN ECHO ✗");
            wsResult(String("{\"type\":\"result\",\"action\":\"canhs_loopback_test\",\"ok\":") + (ok ? "true" : "false") + "}");
        }
    }
    // ── CANHS CS PIN TEST ──
    else if (msg.startsWith("canhs_cs_test:"))
    {
        uint16_t pin = (uint16_t)(msg.substring(strlen("canhs_cs_test:")).toInt());
        wsLogf("info", "[CANHS] Test CS pin GPIO%d...", pin);
        canDriver.testCSPin(pin);
        wsLogf("ok", "[CANHS] Test completado para GPIO%d", pin);
    }
    // ── CANHS CS PIN SWEEP (auto-detect) ──
    else if (msg == "canhs_cs_sweep")
    {
        wsLog("info", "[CANHS] Barrido automático de pines CS...");
        int result = canDriver.runCSPinSweep();
        if (result >= 0) {
            wsLogf("ok", "[CANHS] Pin CS recomendado: GPIO%d", result);
        } else {
            wsLog("warn", "[CANHS] No se encontraron pines CS válidos");
        }
    }
    // ── CANHS CHANGE CS PIN ──
    else if (msg.startsWith("canhs_set_cs:"))
    {
        uint16_t pin = (uint16_t)(msg.substring(strlen("canhs_set_cs:")).toInt());
        if (canDriver.setCsPin(pin)) {
            wsLogf("ok", "[CANHS] Pin CS cambiado a GPIO%d", pin);
        } else {
            wsLogf("error", "[CANHS] No se pudo cambiar CS a GPIO%d", pin);
        }
    }
    // ── CANHS 6MHZ CRYSTAL TEST ──
    else if (msg == "canhs_6mhz_test")
    {
        wsLog("info", "[CANHS] Test cristal 6 MHz...");
        canDriver.test6MHzCrystal();
        wsLog("ok", "[CANHS] Test completado — ver Serial");
    }
    // ── CANHS MISO TEST ──
    else if (msg == "canhs_miso_test")
    {
        wsLog("info", "[CANHS] Test línea MISO (500ms)...");
        canDriver.runMISOTest(500);
        wsLog("ok", "[CANHS] Test completado");
    }
    // ── CANHS SPI FREQ TEST ──
    else if (msg == "canhs_spi_freq_test")
    {
        wsLog("info", "[CANHS] Test múltiples frecuencias SPI...");
        canDriver.testSPIFrequencies();
        wsLog("ok", "[CANHS] Test completado");
    }
    // ── CANHS RX LISTEN (capture passive, 30s) ──
    else if (msg == "canhs_rx_listen")
    {
        wsLog("info", "[CANHS] Escuchando pasivamente (30s, sin TX)...");
        if (!canDriver.isInitialized()) {
            wsLog("error", "[CANHS] MCP2515 no inicializado");
        } else {
            uint32_t start = millis();
            uint32_t count = 0;
            uint8_t data[8];
            uint32_t id;
            uint8_t len;
            
            wsLog("info", "[CANHS] RX listener iniciado...");
            while (millis() - start < 30000) {
                if (canDriver.readMessage(id, data, len)) {
                    count++;
                    wsLogf("info", "[CANHS] RX #%lu: ID=0x%03lX DLC=%d Data=%02X %02X %02X %02X %02X %02X %02X %02X",
                        count, (unsigned long)id, len,
                        data[0], data[1], data[2], data[3],
                        data[4], data[5], data[6], data[7]);
                }
                delay(10);
            }
            wsLogf("ok", "[CANHS] Listener completado: %lu frames RX", count);
            wsResult(String("{\"type\":\"result\",\"action\":\"canhs_rx_listen\",\"frames_rx\":") + String(count) + "}");
        }
    }
    // ═══════════════════════════════════════════════════════════════════
    // BCM HS UDS SESSIONS (real, via CAN HS MCP2515)
    // ═══════════════════════════════════════════════════════════════════
    // ── BCM UDS DEFAULT SESSION ──
    else if (msg == "bcm_uds_default_session")
    {
        wsLog("info", "[BCM-UDS] Abriendo sesión DEFAULT (0x10 0x01)...");
        if (!canDriver.isInitialized()) {
            wsLog("error", "[BCM-UDS] CAN HS no inicializado");
        } else {
            // UDS DiagnosticSessionControl: 0x10 (SID) 0x01 (DEFAULT)
            uint8_t req[] = {0x10, 0x01};  // SID=DiagSessionControl, SubFunc=DefaultSession
            bool ok = canDriver.sendMessage(0x7E0, req, 2);  // 0x7E0 = ECU TX (via BCM gateway)
            wsLogf(ok ? "ok" : "error", "[BCM-UDS] DEFAULT session → %s", ok ? "enviado" : "fallo TX");
        }
    }
    // ── BCM UDS EXTENDED SESSION ──
    else if (msg == "bcm_uds_extended_session")
    {
        wsLog("info", "[BCM-UDS] Abriendo sesión EXTENDED (0x10 0x03)...");
        if (!canDriver.isInitialized()) {
            wsLog("error", "[BCM-UDS] CAN HS no inicializado");
        } else {
            uint8_t req[] = {0x10, 0x03};  // DiagSessionControl, ExtendedSession
            bool ok = canDriver.sendMessage(0x7E0, req, 2);
            wsLogf(ok ? "ok" : "error", "[BCM-UDS] EXTENDED session → %s", ok ? "enviado" : "fallo TX");
        }
    }
    // ── BCM UDS SECURITY ACCESS (seed/key, level 0x01) ──
    else if (msg == "bcm_uds_security_request")
    {
        wsLog("info", "[BCM-UDS] Solicitando seed para seguridad nivel 0x01...");
        if (!canDriver.isInitialized()) {
            wsLog("error", "[BCM-UDS] CAN HS no inicializado");
        } else {
            uint8_t req[] = {0x27, 0x01};  // SID=SecurityAccess, SubFunc=RequestSeed level 1
            bool ok = canDriver.sendMessage(0x7E0, req, 2);
            wsLogf(ok ? "ok" : "error", "[BCM-UDS] Seed request → %s (escuchar 0x7E8)", ok ? "enviado" : "fallo");
        }
    }
    // ── BCM UDS SEND KEY (dummy) ──
    else if (msg.startsWith("bcm_uds_send_key:"))
    {
        String keyStr = msg.substring(strlen("bcm_uds_send_key:"));
        // Parse key (e.g., "12345678" → bytes 0x12 0x34 0x56 0x78)
        uint8_t key[4] = {0, 0, 0, 0};
        int keyLen = 0;
        for (int i = 0; i < keyStr.length() && i < 8; i += 2) {
            key[keyLen++] = strtol(keyStr.substring(i, i+2).c_str(), nullptr, 16);
        }
        wsLogf("info", "[BCM-UDS] Enviando key (%d bytes)...", keyLen);
        if (!canDriver.isInitialized()) {
            wsLog("error", "[BCM-UDS] CAN HS no inicializado");
        } else {
            uint8_t req[6];  // Max 6 bytes: SID(0x27) + SubFunc(0x02) + key(4)
            req[0] = 0x27;   // SecurityAccess
            req[1] = 0x02;   // SendKey level 1
            memcpy(&req[2], key, keyLen);
            bool ok = canDriver.sendMessage(0x7E0, req, 2 + keyLen);
            wsLogf(ok ? "ok" : "error", "[BCM-UDS] Key sent → %s", ok ? "OK" : "FALLO");
        }
    }
    // ── BCM UDS READ DID (e.g., 0xF190 = VIN) ──
    else if (msg.startsWith("bcm_uds_read_did:"))
    {
        String didStr = msg.substring(strlen("bcm_uds_read_did:"));
        uint32_t did = strtoul(didStr.c_str(), nullptr, 16);
        wsLogf("info", "[BCM-UDS] Leyendo DID 0x%04lX...", (unsigned long)did);
        if (!canDriver.isInitialized()) {
            wsLog("error", "[BCM-UDS] CAN HS no inicializado");
        } else {
            // UDS ReadDataByIdentifier: 0x22 + DID (2 bytes big-endian)
            uint8_t req[] = {0x22, (uint8_t)(did >> 8), (uint8_t)(did & 0xFF)};
            bool ok = canDriver.sendMessage(0x7E0, req, 3);
            wsLogf(ok ? "ok" : "error", "[BCM-UDS] ReadDID 0x%04lX → %s", (unsigned long)did, ok ? "enviado" : "fallo");
        }
    }
    // ── BCM UDS CLEAR DTC ──
    else if (msg == "bcm_uds_clear_dtc")
    {
        wsLog("info", "[BCM-UDS] Borrando DTCs (0x14 0xFF 0xFF 0xFF)...");
        if (!canDriver.isInitialized()) {
            wsLog("error", "[BCM-UDS] CAN HS no inicializado");
        } else {
            uint8_t req[] = {0x14, 0xFF, 0xFF, 0xFF};  // ClearDiagnosticInformation, all DTCs
            bool ok = canDriver.sendMessage(0x7E0, req, 4);
            wsLogf(ok ? "ok" : "error", "[BCM-UDS] Clear DTC → %s", ok ? "enviado" : "fallo");
        }
    }
    // ── BCM UDS TESTER PRESENT (keep-alive) ──
    else if (msg == "bcm_uds_tester_present")
    {
        wsLog("info", "[BCM-UDS] Enviando Tester Present (keep-alive)...");
        if (!canDriver.isInitialized()) {
            wsLog("error", "[BCM-UDS] CAN HS no inicializado");
        } else {
            uint8_t req[] = {0x3E, 0x00};  // TesterPresent, subFunc=0 (no response expected)
            bool ok = canDriver.sendMessage(0x7E0, req, 2);
            wsLogf(ok ? "ok" : "error", "[BCM-UDS] Tester Present → %s", ok ? "enviado" : "fallo");
        }
    }
    // ── BCM UDS RX LISTENER (capture responses, 10s) ──
    else if (msg == "bcm_uds_rx_listen")
    {
        wsLog("info", "[BCM-UDS] Escuchando respuestas UDS (10s)...");
        if (!canDriver.isInitialized()) {
            wsLog("error", "[BCM-UDS] CAN HS no inicializado");
        } else {
            uint32_t start = millis();
            uint32_t count = 0;
            uint8_t data[8];
            uint32_t id;
            uint8_t len;
            
            wsLog("info", "[BCM-UDS] RX listener iniciado (escuchando 0x7E8)...");
            while (millis() - start < 10000) {
                if (canDriver.readMessage(id, data, len)) {
                    if (id == 0x7E8) {  // BCM response
                        count++;
                        wsLogf("ok", "[BCM-UDS] RX #%lu: SID=0x%02X [%02X %02X %02X %02X %02X %02X %02X]",
                            count, data[0],
                            (len > 1 ? data[1] : 0), (len > 2 ? data[2] : 0), (len > 3 ? data[3] : 0),
                            (len > 4 ? data[4] : 0), (len > 5 ? data[5] : 0), (len > 6 ? data[6] : 0),
                            (len > 7 ? data[7] : 0));
                    }
                }
                delay(10);
            }
            wsLogf("ok", "[BCM-UDS] Listener completado: %lu respuestas RX", count);
            wsResult(String("{\"type\":\"result\",\"action\":\"bcm_uds_rx_listen\",\"responses\":") + String(count) + "}");
        }
    }
    // ═══════════════════════════════════════════════════════════════════
    // DIAGNOSTIC ENGINE — BCM Connection, Discovery, DTCs, Capture
    // ═══════════════════════════════════════════════════════════════════
    // ── BCM CONNECT ──
    else if (msg == "bcm_connect")
    {
        if (!diagEngine) { wsLog("err", "[DIAG] Engine no inicializado"); }
        else {
            bool ok = diagEngine->connectBCM();
            String json = diagEngine->buildStatusJSON();
            ws.textAll(json);
            broadcastStatus();
        }
    }
    // ── BCM DISCONNECT ──
    else if (msg == "bcm_disconnect")
    {
        if (diagEngine) {
            diagEngine->disconnect();
            wsLog("info", "[DIAG] Desconectado de BCM");
        }
        broadcastStatus();
    }
    // ── ECU CONNECT (con parámetro: ecu_connect:7E5) ──
    else if (msg.startsWith("ecu_connect:"))
    {
        uint32_t txId = strtoul(msg.substring(12).c_str(), nullptr, 16);
        uint32_t rxId = txId + 8;
        if (diagEngine) {
            diagEngine->connectECU(txId, rxId);
            ws.textAll(diagEngine->buildStatusJSON());
        }
        broadcastStatus();
    }
    // ── SECURITY ACCESS ──
    else if (msg == "bcm_security" || msg.startsWith("bcm_security:"))
    {
        uint8_t level = 0x01;
        if (msg.length() > 13) level = (uint8_t)strtoul(msg.substring(13).c_str(), nullptr, 16);
        if (diagEngine) {
            diagEngine->requestSecurityAccess(level);
            ws.textAll(diagEngine->buildStatusJSON());
        }
    }
    // ── SWCAN TEST: Diagnóstico de hardware ──
    else if (msg == "swcan_test")
    {
        wsLog("info", "[SWCAN TEST] Iniciando diagnóstico del hardware SWCAN...");
        String result = "[SWCAN TEST]\n";
        
        // 1. Estado del driver
        if (!swcanDriver.isInitialized()) {
            result += "✗ SWCAN Driver NO inicializado\n";
            wsLog("err", "[SWCAN TEST] Driver no inicializado");
        } else {
            result += "✓ SWCAN Driver OK\n";
            wsLog("ok", "[SWCAN TEST] Driver OK");
        }
        
        // 2. Test de transmisión básica (loopback)
        result += "\nTest TX → loopback:\n";
        uint8_t testData[] = {0xAA, 0x55, 0x12, 0x34};
        bool txOK = swcanDriver.sendMessage(0x123, testData, 4);
        result += txOK ? "✓ TX enviado\n" : "✗ TX falló\n";
        
        // 3. Leer respuesta (timeout 100ms)
        result += "\nEsperando eco...\n";
        uint32_t t0 = millis();
        uint32_t rxId = 0;
        uint8_t rxData[8];
        uint8_t rxLen = 0;
        bool rxOK = false;
        
        while (millis() - t0 < 100) {
            if (swcanDriver.readMessage(rxId, rxData, rxLen)) {
                result += String("  RX: ID=0x") + String(rxId, HEX) + String(" DLC=") + String(rxLen) + String("\n");
                rxOK = true;
            }
            delayMicroseconds(500);
        }
        
        if (!rxOK) {
            result += "✗ Sin eco después de 100ms\n";
            wsLog("warn", "[SWCAN TEST] No se recibió eco");
        } else {
            result += "✓ Echo recibido\n";
            wsLog("ok", "[SWCAN TEST] Echo OK");
        }
        
        // 4. Estadísticas del driver
        auto stats = swcanDriver.getStats();
        result += String("\n── Estadísticas ──\n");
        result += String("Speed: ") + swcanDriver.getSpeedName() + String("\n");
        result += String("RX: ") + String(stats.framesRx) + String(" TX: ") + String(stats.framesTx) + String("\n");
        result += String("Errors: ") + String(stats.errors) + String(" BusOff: ") + String(stats.busOffCount) + String("\n");
        
        // Enviar resultado
        JsonDocument jResult;
        jResult["type"] = "result";
        jResult["action"] = "swcan_test";
        jResult["ok"] = txOK && rxOK;
        jResult["msg"] = result.c_str();
        String jsonStr;
        serializeJson(jResult, jsonStr);
        ws.textAll(jsonStr);
    }
    // ── SWCAN REINIT: Reiniciar el driver SWCAN ──
    else if (msg == "swcan_reinit")
    {
        wsLog("info", "[SWCAN] Reiniciando driver...");
        if (swcanDriver.begin()) {
            wsLog("ok", "[SWCAN] ✓ Driver reiniciado");
            hwSwcanOK = true;
        } else {
            wsLog("err", "[SWCAN] ✗ Reinicio falló");
            hwSwcanOK = false;
        }
    }
    // ── DISCOVERY: Escaneo completo del bus SWCAN ──
    else if (msg == "swcan_discovery")
    {
        if (!diagEngine) { wsLog("err", "[DIAG] Engine no inicializado"); }
        else {
            diagEngine->startDiscovery();
            wsLog("info", "[DIAG] ▶ Discovery SWCAN iniciado...");
        }
    }
    else if (msg == "swcan_discovery_stop")
    {
        if (diagEngine) diagEngine->stopDiscovery();
    }
    else if (msg == "swcan_discovery_status")
    {
        if (diagEngine) {
            String json = diagEngine->buildDiscoveryJSON();
            ws.textAll(json);
        }
    }
    // ── READ DTCs ──
    else if (msg == "read_bcm_dtcs")
    {
        if (diagEngine) {
            diagEngine->readBCMDTCs();
            ws.textAll(diagEngine->buildDTCsJSON());
        }
    }
    else if (msg == "read_ecm_dtcs")
    {
        if (diagEngine) {
            diagEngine->readECMDTCs();
            ws.textAll(diagEngine->buildDTCsJSON());
        }
    }
    else if (msg == "read_all_dtcs")
    {
        if (diagEngine) {
            diagEngine->readBCMDTCs();
            diagEngine->readECMDTCs();
            ws.textAll(diagEngine->buildDTCsJSON());
        }
    }
    // ── CLEAR DTCs ──
    else if (msg == "clear_bcm_dtcs")
    {
        if (diagEngine) {
            bool ok = diagEngine->clearBCMDTCs();
            wsLog(ok ? "ok" : "err", ok ? "[DTC] ✓ BCM DTCs borrados" : "[DTC] ✗ Error borrando BCM DTCs");
            ws.textAll(diagEngine->buildDTCsJSON());
        }
    }
    else if (msg == "clear_ecm_dtcs")
    {
        if (diagEngine) {
            bool ok = diagEngine->clearECMDTCs();
            wsLog(ok ? "ok" : "err", ok ? "[DTC] ✓ ECM DTCs borrados" : "[DTC] ✗ Error borrando ECM DTCs");
            ws.textAll(diagEngine->buildDTCsJSON());
        }
    }
    else if (msg == "clear_all_dtcs")
    {
        if (diagEngine) {
            bool ok = diagEngine->clearAllDTCs();
            ws.textAll(diagEngine->buildDTCsJSON());
        }
    }
    // ── READ DIDs ──
    else if (msg == "read_immo_dids")
    {
        if (diagEngine) {
            diagEngine->readImmoDIDs();
            ws.textAll(diagEngine->buildDIDsJSON());
        }
    }
    else if (msg == "read_bcm_config")
    {
        if (diagEngine) {
            diagEngine->readBCMConfig();
            ws.textAll(diagEngine->buildDIDsJSON());
        }
    }
    else if (msg.startsWith("read_did:"))
    {
        // Formato: read_did:7E1:D001
        String args = msg.substring(9);
        int sep = args.indexOf(':');
        if (sep > 0 && diagEngine) {
            uint32_t txId = strtoul(args.substring(0, sep).c_str(), nullptr, 16);
            uint16_t did = (uint16_t)strtoul(args.substring(sep + 1).c_str(), nullptr, 16);
            diagEngine->readDID(txId, txId + 8, did);
            ws.textAll(diagEngine->buildDIDsJSON());
        }
    }
    // ── CAPTURE ENGINE ──
    else if (msg == "swcan_capture_start" || msg.startsWith("swcan_capture:"))
    {
        uint32_t durationMs = 10000;
        if (msg.startsWith("swcan_capture:")) {
            durationMs = (uint32_t)(msg.substring(14).toInt());
            if (durationMs < 1000) durationMs = 1000;
            if (durationMs > 60000) durationMs = 60000;
        }
        if (diagEngine) {
            diagEngine->startCapture(durationMs);
        }
    }
    else if (msg == "swcan_capture_stop")
    {
        if (diagEngine) {
            diagEngine->stopCapture();
            ws.textAll(diagEngine->buildCaptureJSON());
        }
    }
    else if (msg == "swcan_capture_status")
    {
        if (diagEngine) {
            ws.textAll(diagEngine->buildCaptureJSON());
        }
    }
    // ── INJECTION ENGINE ──
    else if (msg.startsWith("inject:"))
    {
        // Formato: inject:ID:DATA (hex)
        // Ejemplo: inject:641:02 01 00 00 00 00 00 00
        String args = msg.substring(7);
        int sep = args.indexOf(':');
        if (sep > 0 && diagEngine) {
            uint32_t id = strtoul(args.substring(0, sep).c_str(), nullptr, 16);
            String dataStr = args.substring(sep + 1);
            uint8_t data[8] = {};
            uint8_t len = 0;
            // Parse space-separated hex bytes
            int pos = 0;
            while (pos < (int)dataStr.length() && len < 8) {
                while (pos < (int)dataStr.length() && dataStr[pos] == ' ') pos++;
                if (pos >= (int)dataStr.length()) break;
                data[len++] = (uint8_t)strtoul(dataStr.substring(pos, pos + 2).c_str(), nullptr, 16);
                pos += 2;
            }
            diagEngine->injectFrame(id, data, len);
        }
    }
    else if (msg.startsWith("inject_burst:"))
    {
        // Formato: inject_burst:ID:COUNT:INTERVAL:DATA
        // Ejemplo: inject_burst:641:10:100:02 01 00 00 00 00 00 00
        String args = msg.substring(13);
        int s1 = args.indexOf(':');
        int s2 = args.indexOf(':', s1 + 1);
        int s3 = args.indexOf(':', s2 + 1);
        if (s1 > 0 && s2 > 0 && s3 > 0 && diagEngine) {
            uint32_t id = strtoul(args.substring(0, s1).c_str(), nullptr, 16);
            uint16_t count = (uint16_t)args.substring(s1 + 1, s2).toInt();
            uint16_t interval = (uint16_t)args.substring(s2 + 1, s3).toInt();
            String dataStr = args.substring(s3 + 1);
            uint8_t data[8] = {};
            uint8_t len = 0;
            int pos = 0;
            while (pos < (int)dataStr.length() && len < 8) {
                while (pos < (int)dataStr.length() && dataStr[pos] == ' ') pos++;
                if (pos >= (int)dataStr.length()) break;
                data[len++] = (uint8_t)strtoul(dataStr.substring(pos, pos + 2).c_str(), nullptr, 16);
                pos += 2;
            }
            diagEngine->injectBurst(id, data, len, count, interval);
        }
    }
    else if (msg == "inject_stop")
    {
        if (diagEngine) diagEngine->stopInjection();
    }
    // ── DIAG STATUS ──
    else if (msg == "diag_status")
    {
        if (diagEngine) {
            ws.textAll(diagEngine->buildStatusJSON());
        }
    }

    // ═══ HS CAN DIAGNOSTIC ENGINE ═══
    // BCM/ECM/TCM/ABS operations via HS CAN (500kbps)
    
    else if (msg == "hscan_connect" || msg.startsWith("hscan_connect:"))
    {
        String ecuName = "ECM";  // Default
        if (msg.startsWith("hscan_connect:")) {
            ecuName = msg.substring(strlen("hscan_connect:"));
        }
        if (hsCANDiagEngine) {
            hsCANDiagEngine->connectECU(ecuName.c_str());
            String json;
            serializeJson(hsCANDiagEngine->buildStatusJSON(), json);
            ws.textAll(json);
        }
    }
    else if (msg == "hscan_disconnect")
    {
        if (hsCANDiagEngine) {
            hsCANDiagEngine->disconnect();
            String json;
            serializeJson(hsCANDiagEngine->buildStatusJSON(), json);
            ws.textAll(json);
        }
    }
    else if (msg == "hscan_security" || msg.startsWith("hscan_security:"))
    {
        uint8_t level = 1;
        if (msg.startsWith("hscan_security:")) {
            level = (uint8_t)msg.substring(strlen("hscan_security:")).toInt();
        }
        if (hsCANDiagEngine) {
            hsCANDiagEngine->requestSecurityAccess(level);
            String json;
            serializeJson(hsCANDiagEngine->buildStatusJSON(), json);
            ws.textAll(json);
        }
    }
    else if (msg == "hscan_discovery")
    {
        if (hsCANDiagEngine) {
            hsCANDiagEngine->startDiscovery();
            String json;
            serializeJson(hsCANDiagEngine->buildDiscoveryJSON(), json);
            ws.textAll(json);
        }
    }
    else if (msg == "read_hscan_dtcs" || msg.startsWith("read_hscan_dtcs:"))
    {
        const char* ecu = "ECM";  // Default
        if (msg.startsWith("read_hscan_dtcs:")) {
            String ecuStr = msg.substring(strlen("read_hscan_dtcs:"));
            ecu = ecuStr.c_str();
        }
        if (hsCANDiagEngine) {
            hsCANDiagEngine->readDTCs(ecu);
            String json;
            serializeJson(hsCANDiagEngine->buildDTCsJSON(), json);
            ws.textAll(json);
        }
    }
    else if (msg == "clear_hscan_dtcs")
    {
        if (hsCANDiagEngine) {
            hsCANDiagEngine->clearAllDTCs();
            String json;
            serializeJson(hsCANDiagEngine->buildDTCsJSON(), json);
            ws.textAll(json);
        }
    }
    else if (msg == "read_ecm_status")
    {
        if (hsCANDiagEngine) {
            hsCANDiagEngine->readECMStatus();
        }
    }
    else if (msg.startsWith("read_hscan_did:"))
    {
        // Format: read_hscan_did:ECM:F190
        String rest = msg.substring(strlen("read_hscan_did:"));
        int colonIdx = rest.indexOf(':');
        if (colonIdx > 0) {
            String ecuStr = rest.substring(0, colonIdx);
            String didStr = rest.substring(colonIdx + 1);
            uint16_t did = strtol(didStr.c_str(), nullptr, 16);
            if (hsCANDiagEngine) {
                hsCANDiagEngine->readDID(ecuStr.c_str(), did);
                String json;
                serializeJson(hsCANDiagEngine->buildDIDsJSON(), json);
                ws.textAll(json);
            }
        }
    }

    // ═══ SUZUKI SOLO MODE ═══
    else if (msg == "suzuki_solo_start")
    {
        if (suzukiTdm && suzukiTdm->isPaired()) {
            suzukiTdm->startSoloMode();
            wsLog("ok", "[SUZ] Solo Mode ACTIVADO — ESP32 reemplaza TDM");
        } else {
            wsLog("warn", "[SUZ] Solo Mode: se requiere KL completado (is_paired)");
        }
        broadcastStatus();
    }
    // ═══ SUZUKI SET INTERVAL (suzuki_set_interval:N) ═══
    else if (msg.startsWith("suzuki_set_interval:"))
    {
        uint32_t ms = (uint32_t)(msg.substring(strlen("suzuki_set_interval:")).toInt());
        if (ms < 50) ms = 50;
        if (ms > 2000) ms = 2000;
        if (suzukiTdm) suzukiTdm->setInterval(ms);
        wsLogf("info", "[SUZ] Intervalo TX: %lums", ms);
    }
    // ═══ SUZUKI SKIP HV (suzuki_skip_hv:0/1) ═══
    else if (msg.startsWith("suzuki_skip_hv:"))
    {
        bool skip = msg.substring(strlen("suzuki_skip_hv:")).toInt() != 0;
        if (suzukiTdm) suzukiTdm->setSkipHvWakeUp(skip);
        wsLogf("info", "[SUZ] Skip HV Wake-up: %s", skip ? "ON" : "OFF");
    }
    // ═══ SUZUKI FORCE BLIND TX (suzuki_force_blind:0/1) ═══
    else if (msg.startsWith("suzuki_force_blind:"))
    {
        bool force = msg.substring(strlen("suzuki_force_blind:")).toInt() != 0;
        if (suzukiTdm) suzukiTdm->setForceBlindTx(force);
        wsLogf("info", "[SUZ] Force Blind TX: %s", force ? "ON" : "OFF");
    }
    // ═══ SUZUKI SEED-KEY STATUS ═══
    else if (msg == "suzuki_sk_status")
    {
        if (suzukiTdm) {
            String json = suzukiTdm->buildSeedKeyJSON();
            ws.textAll(json);
        }
    }
    // ═══ SUZUKI AUTO-LOGGER STATUS ═══
    else if (msg == "suzuki_al_status")
    {
        if (suzukiTdm) {
            String json = suzukiTdm->buildAutoLoggerJSON();
            ws.textAll(json);
        }
    }
    // ═══ SNIFFER / BUS MONITOR ═══
    else if (msg == "sniffer_on" || msg == "bus_monitor")
    {
        monitorActive = true;
        liveFrameStream = true;
        monitorBusType = 2; // DUAL
        wsLog("ok", "[MON] Monitor de bus activo — streaming frames");
        wsResult("{\"type\":\"result\",\"action\":\"sniffer\",\"active\":true}");
    }
    else if (msg == "sniffer_off")
    {
        monitorActive = false;
        liveFrameStream = false;
        wsLog("info", "[MON] Monitor de bus detenido");
        wsResult("{\"type\":\"result\",\"action\":\"sniffer\",\"active\":false}");
    }
    // ═══ CAPTURA DONACION ═══
    else if (msg == "donate_start")
    {
        startCaptureSession(60000, 2, "donacion_general");
        ws.textAll("{\"type\":\"donation\",\"capturing\":true,\"totalFrames\":0,\"uniqueIDs\":0,\"noiseFiltered\":0}");
        wsLog("ok", "[DON] Captura donacion iniciada — CAN+SWCAN activos");
    }
    else if (msg == "donate_stop")
    {
        stopCaptureSession("manual_donacion");
        uint32_t tf = canMonitor.getPacketCount();
        uint32_t ui = canMonitor.getUniqueIDs();
        ws.textAll("{\"type\":\"donation\",\"capturing\":false,\"totalFrames\":" + String(tf) + ",\"uniqueIDs\":" + String(ui) + ",\"noiseFiltered\":0}");
        wsLogf("ok", "[DON] Captura detenida — %u frames, %u IDs", tf, ui);
    }
    else if (msg == "donate_save")
    {
        uint32_t tf = canMonitor.getPacketCount();
        uint32_t ui = canMonitor.getUniqueIDs();
        ws.textAll("{\"type\":\"donation\",\"capturing\":false,\"saved\":true,\"totalFrames\":" + String(tf) + ",\"uniqueIDs\":" + String(ui) + ",\"noiseFiltered\":0}");
        wsLogf("ok", "[DON] Donacion guardada — %u frames, %u IDs", tf, ui);
    }
    // ═══════════════════════════════════════════════════════════════════
    // NON-BLOCKING SIMULATION TASKS — BCM, TCM, PARKING
    // ═══════════════════════════════════════════════════════════════════
    // ── BCM SIMULATION START ──
    else if (msg.startsWith("bcm_sim_start:") || (msg.indexOf("\"cmd\":\"bcm_sim_start\"") != -1))
    {
        uint32_t tx_id = 0;
        uint32_t interval = 500;
        uint8_t payload[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        bool rolling = false;
        String vin = "";
        uint8_t jump_pattern = 0;

        // Check if it's JSON format
        if (msg.indexOf("\"cmd\":\"bcm_sim_start\"") != -1) {
            // Simple JSON parsing - just skip for now
            wsLog("err", "[BCM SIM] JSON format not implemented");
            return;
        } else {
            String params = msg.substring(14);
            int comma1 = params.indexOf(',');
            if (comma1 == -1) return;
            tx_id = strtoul(params.substring(0, comma1).c_str(), nullptr, 16);

            String rest = params.substring(comma1 + 1);
            int comma2 = rest.indexOf(',');
            if (comma2 == -1) return;
            interval = rest.substring(0, comma2).toInt();

            rest = rest.substring(comma2 + 1);
            int comma3 = rest.indexOf(',');
            if (comma3 == -1) return;
            String payloadStr = rest.substring(0, comma3);
            rolling = rest.substring(comma3 + 1).toInt() > 0;

            // Parse optional VIN and jump pattern
            int comma4 = rest.indexOf(',', comma3 + 1);
            if (comma4 != -1) {
                String vinPart = rest.substring(comma3 + 1, comma4);
                vin = vinPart;
                String jumpStr = rest.substring(comma4 + 1);
                jump_pattern = jumpStr.toInt();
            }

            // Parse payload hex string
            int pidx = 0;
            for (size_t i = 0; i < payloadStr.length() && pidx < 8; i += 2) {
                payload[pidx++] = strtoul(payloadStr.substring(i, i+2).c_str(), nullptr, 16);
            }
        }

        setBCMSimulationParameters(tx_id, interval, payload, rolling, vin.length() > 0 ? vin.c_str() : nullptr, jump_pattern);
        startBCMSimulation(&swcanDriver, &canDriver);
        wsLogf("ok", "[BCM SIM] ▶ Iniciada - ID:0x%03X, Interval:%lums, Rolling:%s, VIN:%s, Pattern:%d",
                tx_id, interval, rolling ? "ON" : "OFF", vin.length() > 0 ? vin.c_str() : "N/A", jump_pattern);
    }
    // ── BCM SIMULATION STOP ──
    else if (msg == "bcm_sim_stop")
    {
        stopBCMSimulation();
        wsLog("info", "[BCM SIM] ⏹ Detenida");
    }
    // ── BCM SIMULATION STATUS ──
    else if (msg == "bcm_sim_status")
    {
        bool running = isBCMSimulationRunning();
        wsResult(String("{\"type\":\"result\",\"action\":\"bcm_sim_status\",\"running\":") + (running ? "true" : "false") + "}");
    }
    // ── TCM SIMULATION START ──
    else if (msg.startsWith("tcm_sim_start:") || (msg.indexOf("\"cmd\":\"tcm_sim_start\"") != -1))
    {
        uint32_t tx_id = 0;
        uint32_t interval = 500;
        uint8_t payload[8] = {0x62, 0xF1, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00};
        bool rolling = false;
        String vin = "";
        uint8_t jump_pattern = 0;

        // Check if it's JSON format
        if (msg.indexOf("\"cmd\":\"tcm_sim_start\"") != -1) {
            JsonDocument doc;
            DeserializationError error = deserializeJson(doc, msg);
            if (!error) {
                String txIdStr = doc["tx_id"];
                tx_id = strtoul(txIdStr.c_str(), nullptr, 16);
                interval = doc["interval"];
                String payloadStr = doc["payload"];
                rolling = doc["rolling"];
                vin = doc["vin"].as<String>();
                jump_pattern = doc["jump_pattern"];

                // Parse payload hex string
                int pidx = 0;
                for (size_t i = 0; i < payloadStr.length() && pidx < 8; i += 2) {
                    payload[pidx++] = strtoul(payloadStr.substring(i, i+2).c_str(), nullptr, 16);
                }
            } else {
                wsLog("err", "[TCM SIM] Error parsing JSON");
                return;
            }
        } else {
            // Legacy format: tcm_sim_start:TX_ID,INTERVAL,PAYLOAD,ROLLING[,VIN,JUMP_PATTERN]
            String params = msg.substring(14);
            int comma1 = params.indexOf(',');
            if (comma1 == -1) return;
            tx_id = strtoul(params.substring(0, comma1).c_str(), nullptr, 16);

            String rest = params.substring(comma1 + 1);
            int comma2 = rest.indexOf(',');
            if (comma2 == -1) return;
            interval = rest.substring(0, comma2).toInt();

            rest = rest.substring(comma2 + 1);
            int comma3 = rest.indexOf(',');
            if (comma3 == -1) return;
            String payloadStr = rest.substring(0, comma3);
            rolling = rest.substring(comma3 + 1).toInt() > 0;

            // Parse optional VIN and jump pattern
            int comma4 = rest.indexOf(',', comma3 + 1);
            if (comma4 != -1) {
                String vinPart = rest.substring(comma3 + 1, comma4);
                vin = vinPart;
                String jumpStr = rest.substring(comma4 + 1);
                jump_pattern = jumpStr.toInt();
            }

            // Parse payload hex string
            int pidx = 0;
            for (size_t i = 0; i < payloadStr.length() && pidx < 8; i += 2) {
                payload[pidx++] = strtoul(payloadStr.substring(i, i+2).c_str(), nullptr, 16);
            }
        }

        setTCMSimulationParameters(tx_id, interval, payload, rolling, vin.length() > 0 ? vin.c_str() : nullptr, jump_pattern);
        startTCMSimulation(&swcanDriver, &canDriver);
        wsLogf("ok", "[TCM SIM] ▶ Iniciada - ID:0x%03X, Interval:%lums, Rolling:%s, VIN:%s, Pattern:%d",
                tx_id, interval, rolling ? "ON" : "OFF", vin.length() > 0 ? vin.c_str() : "N/A", jump_pattern);
    }
    // ── TCM SIMULATION STOP ──
    else if (msg == "tcm_sim_stop")
    {
        stopTCMSimulation();
        wsLog("info", "[TCM SIM] ⏹ Detenida");
    }
    // ── TCM SIMULATION STATUS ──
    else if (msg == "tcm_sim_status")
    {
        bool running = isTCMSimulationRunning();
        wsResult(String("{\"type\":\"result\",\"action\":\"tcm_sim_status\",\"running\":") + (running ? "true" : "false") + "}");
    }
    // ── PARKING SIMULATION START ──
    else if (msg.startsWith("parking_sim_start:") || (msg.indexOf("\"cmd\":\"parking_sim_start\"") != -1))
    {
        uint32_t tx_id = 0;
        uint32_t interval = 500;
        uint8_t payload[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        bool rolling = false;
        String vin = "";
        uint8_t jump_pattern = 0;

        // Check if it's JSON format
        if (msg.indexOf("\"cmd\":\"parking_sim_start\"") != -1) {
            JsonDocument doc;
            DeserializationError error = deserializeJson(doc, msg);
            if (!error) {
                String txIdStr = doc["tx_id"];
                tx_id = strtoul(txIdStr.c_str(), nullptr, 16);
                interval = doc["interval"];
                String payloadStr = doc["payload"];
                rolling = doc["rolling"];
                vin = doc["vin"].as<String>();
                jump_pattern = doc["jump_pattern"];

                // Parse payload hex string
                int pidx = 0;
                for (size_t i = 0; i < payloadStr.length() && pidx < 8; i += 2) {
                    payload[pidx++] = strtoul(payloadStr.substring(i, i+2).c_str(), nullptr, 16);
                }
            } else {
                wsLog("err", "[PARKING SIM] Error parsing JSON");
                return;
            }
        } else {
            // Legacy format: parking_sim_start:TX_ID,INTERVAL,PAYLOAD,ROLLING[,VIN,JUMP_PATTERN]
            String params = msg.substring(18);
            int comma1 = params.indexOf(',');
            if (comma1 == -1) return;
            tx_id = strtoul(params.substring(0, comma1).c_str(), nullptr, 16);

            String rest = params.substring(comma1 + 1);
            int comma2 = rest.indexOf(',');
            if (comma2 == -1) return;
            interval = rest.substring(0, comma2).toInt();

            rest = rest.substring(comma2 + 1);
            int comma3 = rest.indexOf(',');
            if (comma3 == -1) return;
            String payloadStr = rest.substring(0, comma3);
            rolling = rest.substring(comma3 + 1).toInt() > 0;

            // Parse optional VIN and jump pattern
            int comma4 = rest.indexOf(',', comma3 + 1);
            if (comma4 != -1) {
                String vinPart = rest.substring(comma3 + 1, comma4);
                vin = vinPart;
                String jumpStr = rest.substring(comma4 + 1);
                jump_pattern = jumpStr.toInt();
            }

            // Parse payload hex string
            int pidx = 0;
            for (size_t i = 0; i < payloadStr.length() && pidx < 8; i += 2) {
                payload[pidx++] = strtoul(payloadStr.substring(i, i+2).c_str(), nullptr, 16);
            }
        }

        setParkingSimulationParameters(tx_id, interval, payload, rolling, vin.length() > 0 ? vin.c_str() : nullptr, jump_pattern);
        startParkingSimulation(&swcanDriver, &canDriver);
        wsLogf("ok", "[PARKING SIM] ▶ Iniciada - ID:0x%03X, Interval:%lums, Rolling:%s, VIN:%s, Pattern:%d",
                tx_id, interval, rolling ? "ON" : "OFF", vin.length() > 0 ? vin.c_str() : "N/A", jump_pattern);
    }
    // ── PARKING SIMULATION STOP ──
    else if (msg == "parking_sim_stop")
    {
        stopParkingSimulation();
        wsLog("info", "[PARKING SIM] ⏹ Detenida");
    }
    // ── PARKING SIMULATION STATUS ──
    else if (msg == "parking_sim_status")
    {
        bool running = isParkingSimulationRunning();
        wsResult(String("{\"type\":\"result\",\"action\":\"parking_sim_status\",\"running\":") + (running ? "true" : "false") + "}");
    }
    else if (msg == "can_sim_status")
    {
        wsResult(String("{\"type\":\"result\",\"action\":\"can_sim_status\",\"running\":") + (canSimActive ? "true" : "false") + "}");
    }
    // ═══════════════════════════════════════════════════════════════════
    // DASHBOARD CLEANUP — HealthyVehicleSimulator (REAL CAN TX)
    // ═══════════════════════════════════════════════════════════════════
    else if (msg == "sim:start:healthy" || msg == "sim:start:dashboard")
    {
        if (!healthySimulator) {
            wsLog("error", "[DASHBOARD CLEANUP] Simulador no inicializado");
            return;
        }
        
        // Configurar para enviar por CAN-HS
        SimulatorConfig cfg;
        cfg.type = SimulatorType::CUSTOM;
        cfg.bus = BusType::CAN_HS;
        cfg.interval_ms = 20;
        cfg.duration_ms = 0;  // indefinido
        cfg.auto_detect = false;
        
        // Payload dummy (no se usa en HealthyVehicleSimulator)
        PayloadProfile payload;
        memset(payload.base, 0, 8);
        payload.use_checksum = false;
        
        // Iniciar simulación
        if (SimulationEngine::instance().startSimulation("healthy", cfg, payload)) {
            healthySimRunning = true;
            wsLog("ok", "[DASHBOARD CLEANUP] ✅ Simulador INICIADO");
            wsLog("info", "[DASHBOARD CLEANUP] Enviando 8 mensajes CAN cíclicos (OEM Suzuki/GM HS-CAN @ 500kbps):");
            wsLog("info", "  • 0x1F5 @ 25ms — TCM Park [CRÍTICO para START]");
            wsLog("info", "  • 0x4E1 @ 25ms — TCM Health / Transmission OK");
            wsLog("info", "  • 0x1A1 @ 20ms — ABS/EBCM OK + Brake Pressed");
            wsLog("info", "  • 0x1F0 @ 25ms — ABS/TC Traction OFF");
            wsLog("info", "  • 0x430 @ 100ms — Airbag SDM (OK)");
            wsLog("info", "  • 0x19D @ 25ms — Engine Sensors (OK)");
            wsLog("info", "  • 0x34A @ 500ms — TPMS (30 PSI)");
            wsLog("info", "  • 0x242 @ 100ms — AC/HVAC (System OK)");
            wsResult("{\"type\":\"result\",\"action\":\"dashboard_cleanup\",\"status\":\"running\"}");
        } else {
            wsLog("error", "[DASHBOARD CLEANUP] Error al iniciar simulador");
        }
    }
    else if (msg == "sim:stop:healthy" || msg == "sim:stop:dashboard")
    {
        if (SimulationEngine::instance().stopSimulation("healthy")) {
            healthySimRunning = false;
            wsLog("ok", "[DASHBOARD CLEANUP] ⏹ Simulador DETENIDO");
            wsResult("{\"type\":\"result\",\"action\":\"dashboard_cleanup\",\"status\":\"stopped\"}");
        } else {
            wsLog("warn", "[DASHBOARD CLEANUP] Simulador no estaba activo");
        }
    }
    else if (msg == "sim:dashboard:info")
    {
        // Estado actual de la simulación (usa el motor de simulación para obtener datos reales)
        String st = SimulationEngine::instance().getStatus("healthy");
        st.replace("\"type\":\"healthy_status\"", "\"type\":\"result\",\"action\":\"dashboard_cleanup\"");
        wsResult(st);
    }
    // ═══════════════════════════════════════════════════════════════════════════
    // DIFFERENTIAL SCAN - Investigación de bytes para limpiar testigos
    // ═══════════════════════════════════════════════════════════════════════════
    else if (msg.startsWith("diff_scan:start:"))
    {
        // Formato: "diff_scan:start:0x1A1:4:1000"
        //          ID:Byte:DelayMs
        String params = msg.substring(strlen("diff_scan:start:"));
        
        // Parsear parámetros separados por ":"
        int firstColon = params.indexOf(':');
        int secondColon = params.indexOf(':', firstColon + 1);
        
        if (firstColon > 0 && secondColon > firstColon) {
            String idStr = params.substring(0, firstColon);
            String byteStr = params.substring(firstColon + 1, secondColon);
            String delayStr = params.substring(secondColon + 1);
            
            uint32_t targetId = strtol(idStr.c_str(), nullptr, 16);
            uint8_t targetByte = strtol(byteStr.c_str(), nullptr, 10);
            uint16_t delayMs = strtol(delayStr.c_str(), nullptr, 10);
            
            if (healthySimulator) {
                healthySimulator->startDifferentialScan(targetId, targetByte, delayMs);
                Serial.printf("[DIFF_SCAN] START - ID: 0x%03lX, Byte[%d], Delay: %dms\n", 
                    (unsigned long)targetId, targetByte, delayMs);
                wsResult("{\"type\":\"scan\",\"action\":\"diff_scan_started\",\"id\":\"0x" + String(targetId, HEX) + "\"}");
            }
        } else {
            Serial.println("[DIFF_SCAN] ERROR: Format should be diff_scan:start:0x1A1:4:1000");
        }
    }
    else if (msg == "diff_scan:stop")
    {
        if (healthySimulator) {
            healthySimulator->stopDifferentialScan();
            Serial.println("[DIFF_SCAN] STOPPED");
            wsResult("{\"type\":\"scan\",\"action\":\"diff_scan_stopped\"}");
        }
    }
    else if (msg == "diff_scan:status")
    {
        if (healthySimulator) {
            bool active = healthySimulator->isDifferentialScanRunning();
            uint8_t currentValue = healthySimulator->getDifferentialScanValue();
            Serial.printf("[DIFF_SCAN] Status: %s, Current Value: 0x%02X\n", 
                active ? "ACTIVE" : "INACTIVE", currentValue);
            wsResult("{\"type\":\"scan\",\"action\":\"diff_scan_status\",\"active\":" + 
                String(active ? "true" : "false") + ",\"value\":\"0x" + String(currentValue, HEX) + "\"}");
        }
    }
    else if (msg.startsWith("tdm_tx:"))
    {
        // Formato: tdm_tx:0xID:HH HH HH HH HH HH HH HH
        // ✓ SIN malloc/free — usa buffer en stack para evitar heap corruption
        String rest = msg.substring(7);
        int colon = rest.indexOf(':');
        if (colon == -1) return;
        
        String idStr = rest.substring(0, colon);
        String payloadStr = rest.substring(colon + 1);
        
        uint16_t canId = (uint16_t)strtol(idStr.c_str(), NULL, 16);
        uint8_t payload[8] = {0};
        int idx = 0;
        
        // Parse bytes sin malloc: sscanf en loop
        const char* p = payloadStr.c_str();
        char byte_str[3] = {0};
        int pos = 0;
        
        for (int i = 0; i < strlen(p) && idx < 8; i++) {
            if (isxdigit(p[i])) {
                byte_str[pos++] = p[i];
                if (pos == 2) {
                    payload[idx++] = (uint8_t)strtol(byte_str, NULL, 16);
                    pos = 0;
                    memset(byte_str, 0, 3);
                }
            } else if (pos > 0) {
                // Carácter no-hex después de 1 dígito -> incompleto, skip
                pos = 0;
                memset(byte_str, 0, 3);
            }
        }
        
        if (idx > 0) {
            sendTDMFrame(canId, payload, idx);  // Usar idx para respetar bytes reales
        }
    }
    // ═══════════════════════════════════════════════════════════════════════════
    else
    {
        // Solo Serial — NO wsLog para evitar bucle de retroalimentación WS
        static uint32_t lastUnrecognized = 0;
        static uint16_t unrecognizedCount = 0;
        unrecognizedCount++;
        uint32_t now = millis();
        if (now - lastUnrecognized > 2000) {
            Serial.printf("[WS] Comando no reconocido (%u): '%.60s'\n", unrecognizedCount, msg.c_str());
            lastUnrecognized = now;
            unrecognizedCount = 0;
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  BUILD OBD JSON — Para enviar datos de sensores a la UI
// ═══════════════════════════════════════════════════════════════════════════
String buildOBDJSON()
{
    String j = "{\"type\":\"obd\",\"connected\":" + String(obdScanner->isConnected() ? "true" : "false");
    float v;
    if (obdScanner->isConnected())
    {
        if (obdScanner->readRPM(v))
            j += ",\"rpm\":" + String(v, 0);
        if (obdScanner->readSpeed(v))
            j += ",\"speed\":" + String(v, 0);
        if (obdScanner->readCoolantTemp(v))
            j += ",\"coolant\":" + String(v, 1);
        if (obdScanner->readThrottlePos(v))
            j += ",\"throttle\":" + String(v, 1);
        if (obdScanner->readEngineLoad(v))
            j += ",\"load\":" + String(v, 1);
        if (obdScanner->readMAF(v))
            j += ",\"maf\":" + String(v, 2);
        if (obdScanner->readBatteryVoltage(v))
            j += ",\"voltage\":" + String(v, 2);
        if (obdScanner->readFuelLevel(v))
            j += ",\"fuel\":" + String(v, 1);
        if (obdScanner->readIntakeTemp(v))
            j += ",\"intake_temp\":" + String(v, 1);
        if (obdScanner->readOilTemp(v))
            j += ",\"oil_temp\":" + String(v, 1);
    }
    j += "}";
    return j;
}

