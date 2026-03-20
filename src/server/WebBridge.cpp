/*
 * WebBridge.cpp — Implementación del puente web
 * ThuleTech HackTools v3.0
 */
#include "WebBridge.h"
#include <LittleFS.h>
#include <ArduinoJson.h>

// Singleton
WebBridge webBridge;

WebBridge::WebBridge()
    : server_(80), ws_("/ws") {
    task_.running = false;
    task_.cancelReq = false;
    task_.startTime = 0;
}

void WebBridge::begin(uint16_t port) {
    // WebSocket
    ws_.onEvent([this](AsyncWebSocket* s, AsyncWebSocketClient* c,
                       AwsEventType t, void* arg, uint8_t* data, size_t len) {
        this->onEvent(s, c, t, arg, data, len);
    });
    server_.addHandler(&ws_);

    // Built-in routes
    setupBuiltinRoutes();

    server_.begin();
    Serial.printf("[WEB] Server en puerto %d\n", port);
}

// ═══════════════════════════════════════════════════════════════════════════
//  WS LOG HELPERS — misma API que el monolito
// ═══════════════════════════════════════════════════════════════════════════
void WebBridge::wsLog(const char* level, const char* text) {
    if (ws_.count() == 0) return;
    String j = "{\"type\":\"log\",\"level\":\"";
    j += level;
    j += "\",\"text\":\"";
    for (const char* p = text; *p; p++) {
        if (*p == '"') j += "\\\"";
        else if (*p == '\\') j += "\\\\";
        else j += *p;
    }
    j += "\",\"t\":";
    j += String(millis());
    j += "}";
    ws_.textAll(j);
    Serial.printf("[LOG:%s] %s\n", level, text);
}

void WebBridge::wsLogf(const char* level, const char* fmt, ...) {
    char buf[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof(buf), fmt, a);
    va_end(a);
    wsLog(level, buf);
}

void WebBridge::wsTaskProgress(uint8_t pct, const char* msg) {
    uint32_t now = millis();
    if (pct != 0 && pct != 100 && pct == lastProgressPct_) return;
    if (pct != 0 && pct != 100 && (now - lastProgressWS_ < 500)) return;
    lastProgressWS_ = now;
    lastProgressPct_ = pct;
    String j = "{\"type\":\"task_progress\",\"pct\":";
    j += String(pct);
    j += ",\"msg\":\"";
    j += msg;
    j += "\"}";
    ws_.textAll(j);
}

void WebBridge::wsTaskComplete(bool ok, const char* msg) {
    String j = "{\"type\":\"task_complete\",\"ok\":";
    j += ok ? "true" : "false";
    j += ",\"msg\":\"";
    j += msg;
    j += "\"}";
    ws_.textAll(j);
    task_.running = false;
    task_.name = "";
    task_.cancelReq = false;
}

void WebBridge::wsResult(const String& json) { ws_.textAll(json); }

void WebBridge::wsFlush() {
    // FIX v5.2: cleanupClients() durante tareas activas expulsa clientes válidos
    // y genera el reconnect storm. Solo limpiar cuando NO hay tarea en progreso.
    if (!task_.running) {
        ws_.cleanupClients();
    }
    delay(2);
}

void WebBridge::wsBroadcastFrame(uint32_t id, uint8_t* data, uint8_t dlc, uint8_t bus) {
    if (ws_.count() == 0) return;
    uint32_t now = millis();
    if (now - lastFrameWS_ < 50) return; // Max 20 fps
    lastFrameWS_ = now;
    String j = "{\"type\":\"frame\",\"bus\":";
    j += String(bus);
    j += ",\"id\":";
    j += String(id);
    j += ",\"dlc\":";
    j += String(dlc);
    j += ",\"d\":\"";
    for (uint8_t i = 0; i < dlc; i++) {
        if (data[i] < 0x10) j += "0";
        j += String(data[i], HEX);
    }
    j += "\",\"t\":";
    j += String(now);
    j += "}";
    ws_.textAll(j);
}

void WebBridge::broadcastStatus(const String& statusJson) {
    ws_.textAll(statusJson);
}

void WebBridge::textAll(const String& msg) {
    ws_.textAll(msg);
}

bool WebBridge::taskShouldAbort() const {
    if (task_.cancelReq) return true;
    if (task_.running && (millis() - task_.startTime > TASK_TIMEOUT_MS)) return true;
    return false;
}

// ═══════════════════════════════════════════════════════════════════════════
//  UPDATE — Procesa tasks/commands pendientes desde loop()
// ═══════════════════════════════════════════════════════════════════════════
void WebBridge::update() {
    // Task watchdog
    if (task_.running && (millis() - task_.startTime > TASK_TIMEOUT_MS)) {
        wsLogf("err", "[TASK] '%s' timeout - cancelando", task_.name.c_str());
        wsTaskComplete(false, "Timeout");
    }

    // Execute pending task
    if (pendingTask_.length() > 0) {
        String tn = pendingTask_;
        pendingTask_ = "";
        task_.running = true;
        task_.cancelReq = false;
        task_.startTime = millis();
        task_.name = tn;
        if (taskHandler_) taskHandler_(tn);
    }

    // Execute pending command
    if (pendingCommand_.length() > 0) {
        String cmd = pendingCommand_;
        pendingCommand_ = "";
        if (cmdHandler_) cmdHandler_(cmd);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  WS EVENT HANDLER
// ═══════════════════════════════════════════════════════════════════════════
void WebBridge::onEvent(AsyncWebSocket* s, AsyncWebSocketClient* c,
                        AwsEventType t, void* arg, uint8_t* data, size_t len) {
    if (t == WS_EVT_CONNECT) {
        Serial.printf("[WS] #%u conectado (total: %u)\n", c->id(), s->count());
        // Manifest will be sent when client requests it via 'getManifest'
        if (connectCb_) connectCb_(c);
    }
    else if (t == WS_EVT_DISCONNECT) {
        Serial.printf("[WS] #%u desconectado\n", c->id());
    }
    else if (t == WS_EVT_DATA) {
        handleMessage(c, data, len);
    }
}

void WebBridge::handleMessage(AsyncWebSocketClient* cli, uint8_t* data, size_t len) {
    String msg;
    msg.reserve(len + 1);
    for (size_t i = 0; i < len; i++) msg += (char)data[i];
    msg.trim();

    // LOG DESHABILITADO - causa saturación WebSocket en operación normal
    // Serial.printf("[WS RX] '%s'\n", msg.c_str());

    // ── Manifest Request ──
    if (msg == "getManifest") {
        String m = registry_.buildManifestJSON();
        cli->text(m);
        Serial.printf("[WS] Manifest enviado a #%u (%u bytes)\n", cli->id(), m.length());
        return;
    }

    // ── Task System ──
    if (msg.startsWith("task:")) {
        String tn = msg.substring(5);
        if (tn == "cancel") {
            task_.cancelReq = true;
            wsLog("warn", "[TASK] Cancelación solicitada...");
        }
        else if (tn == "force_cancel") {
            wsLogf("warn", "[TASK] FORCE CANCEL '%s'", task_.name.c_str());
            task_.running = false;
            task_.name = "";
            task_.cancelReq = false;
            pendingTask_ = "";
            wsTaskComplete(false, "Cancelado forzosamente");
        }
        else if (task_.running) {
            wsLogf("warn", "[TASK] '%s' en progreso. Use cancel.", task_.name.c_str());
        }
        else {
            pendingTask_ = tn;
            wsLogf("info", "[TASK] Encolada: %s", tn.c_str());
        }
    }
    // ── TDM TX command (direct, no blocking) ──
    else if (msg.startsWith("tdm_tx:")) {
        if (cmdHandler_) cmdHandler_(msg);
    }
    // ── Monitor commands (rápidos, sin bloqueo) ──
    else if (msg == "mon_can" || msg == "mon_swcan" || msg == "mon_dual" ||
             msg == "mon_stop" || msg == "stream_on" || msg == "stream_off") {
        if (cmdHandler_) cmdHandler_(msg);
    }
    // ── JSON command protocol ──
    else if (msg.startsWith("{")) {
        if (cmdHandler_) cmdHandler_(msg);
    }
    // ── Simple commands → enqueue for loop ──
    else {
        pendingCommand_ = msg;
    }

    // Send updated status
    if (statusBuilder_) cli->text(statusBuilder_());
}

// ═══════════════════════════════════════════════════════════════════════════
//  BUILT-IN ROUTES
// ═══════════════════════════════════════════════════════════════════════════
void WebBridge::setupBuiltinRoutes() {
    // Manifest endpoint
    server_.on("/api/manifest", HTTP_GET, [this](AsyncWebServerRequest* r) {
        jsonResponse(r, 200, registry_.buildManifestJSON());
    });

    // System
    server_.on("/api/reboot", HTTP_POST, [](AsyncWebServerRequest* r) {
        r->send(200, "application/json", "{\"status\":\"rebooting\"}");
        delay(500);
        ESP.restart();
    });

    server_.on("/api/system", HTTP_GET, [](AsyncWebServerRequest* r) {
        String j = "{\"heap\":"; j += ESP.getFreeHeap();
        j += ",\"min_heap\":"; j += ESP.getMinFreeHeap();
        j += ",\"psram\":"; j += ESP.getFreePsram();
        j += ",\"psram_total\":"; j += ESP.getPsramSize();
        j += ",\"uptime\":"; j += millis() / 1000;
        j += ",\"chip\":\""; j += ESP.getChipModel();
        j += "\",\"flash\":"; j += ESP.getFlashChipSize();
        j += ",\"sdk\":\""; j += ESP.getSdkVersion();
        j += "\"}";
        r->send(200, "application/json", j);
    });

    // Serve static files from LittleFS (no-cache para forzar recarga en desarrollo)
    server_.serveStatic("/", LittleFS, "/www/").setDefaultFile("index.html").setCacheControl("no-cache");

    // 404
    server_.onNotFound([](AsyncWebServerRequest* r) {
        r->send(404, "application/json", "{\"error\":\"not_found\"}");
    });
}
