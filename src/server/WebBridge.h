/*
 * WebBridge.h — Puente WebSocket + HTTP + Task Runner
 * ThuleTech HackTools v3.0
 * 
 * Encapsula: AsyncWebServer, AsyncWebSocket, log helpers,
 * task system, y feature registry. Singleton global.
 */
#ifndef WEB_BRIDGE_H
#define WEB_BRIDGE_H

#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <AsyncTCP.h>
#include "FeatureRegistry.h"

// Callback type para command handlers
typedef void (*CommandHandler)(const String& args);
typedef void (*TaskHandler)(const String& taskName);

// ─── Task info ─────────────────────────────────────────────────────────────
struct TaskInfo {
    String name;
    bool running;
    bool cancelReq;
    uint32_t startTime;
};

class WebBridge {
public:
    WebBridge();

    // Inicialización
    void begin(uint16_t port = 80);

    // Registro de features
    FeatureRegistry& registry() { return registry_; }

    // Registrar handler de tareas (handleTask callback)
    void setTaskHandler(TaskHandler handler) { taskHandler_ = handler; }

    // Registrar handler de comandos WS rápidos
    void setCommandHandler(CommandHandler handler) { cmdHandler_ = handler; }

    // ─── WS Log Helpers (misma API que el monolito) ────────────────────────
    void wsLog(const char* level, const char* text);
    void wsLogf(const char* level, const char* fmt, ...);
    void wsTaskProgress(uint8_t pct, const char* msg);
    void wsTaskComplete(bool ok, const char* msg);
    void wsResult(const String& json);
    void wsFlush();
    void wsBroadcastFrame(uint32_t id, uint8_t* data, uint8_t dlc, uint8_t bus);
    void broadcastStatus(const String& statusJson);
    void textAll(const String& msg);

    // ─── Task System ───────────────────────────────────────────────────────
    bool isTaskRunning() const { return task_.running; }
    const String& activeTask() const { return task_.name; }
    bool taskShouldAbort() const;
    void requestCancel() { task_.cancelReq = true; }

    // ─── Loop update (procesa pending tasks/commands) ──────────────────────
    void update();

    // ─── HTTP Helpers ──────────────────────────────────────────────────────
    AsyncWebServer& server() { return server_; }
    AsyncWebSocket& ws() { return ws_; }
    uint8_t clientCount() const { return ws_.count(); }

    // Static helpers para responses
    static void jsonResponse(AsyncWebServerRequest* r, int c, const String& j) {
        r->send(c, "application/json", j);
    }
    static void jsonOK(AsyncWebServerRequest* r, const char* m = "ok") {
        r->send(200, "application/json", String("{\"status\":\"") + m + "\"}");
    }
    static void jsonError(AsyncWebServerRequest* r, const char* m, int c = 400) {
        r->send(c, "application/json", String("{\"error\":\"") + m + "\"}");
    }

    // Status JSON callback (el main lo setea)
    typedef String (*StatusBuilder)();
    void setStatusBuilder(StatusBuilder sb) { statusBuilder_ = sb; }

    // WS connect callback
    typedef void (*ConnectCallback)(AsyncWebSocketClient*);
    void setConnectCallback(ConnectCallback cb) { connectCb_ = cb; }

private:
    AsyncWebServer server_;
    AsyncWebSocket ws_;
    FeatureRegistry registry_;

    // Task system
    TaskInfo task_;
    String pendingTask_;
    String pendingCommand_;
    static const uint32_t TASK_TIMEOUT_MS = 120000;

    // Callbacks
    TaskHandler taskHandler_ = nullptr;
    CommandHandler cmdHandler_ = nullptr;
    StatusBuilder statusBuilder_ = nullptr;
    ConnectCallback connectCb_ = nullptr;

    // Rate limiters
    uint32_t lastProgressWS_ = 0;
    uint8_t lastProgressPct_ = 255;
    uint32_t lastFrameWS_ = 0;

    // WS event handler
    void onEvent(AsyncWebSocket* s, AsyncWebSocketClient* c,
                 AwsEventType t, void* arg, uint8_t* data, size_t len);
    void handleMessage(AsyncWebSocketClient* cli, uint8_t* data, size_t len);

    // Register built-in routes
    void setupBuiltinRoutes();
};

// Singleton global
extern WebBridge webBridge;

#endif
