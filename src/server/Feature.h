/*
 * Feature.h — Descriptor de Feature para Discovery-Driven UI
 * ThuleTech HackTools v3.0
 * 
 * Cada feature declara qué acciones y widgets expone al frontend.
 * El FeatureRegistry construye el manifest JSON dinámicamente.
 */
#ifndef FEATURE_H
#define FEATURE_H

#include <Arduino.h>

// ─── Categorías de Features ────────────────────────────────────────────────
enum FeatureCategory : uint8_t {
    CAT_HARDWARE   = 0,  // Hardware Management
    CAT_DISCOVERY  = 1,  // Discovery & Protocol
    CAT_MONITOR    = 2,  // Bus Monitor
    CAT_OBD        = 3,  // OBD-II Diagnostics
    CAT_TDM        = 4,  // TDM Simulator
    CAT_ACTUATOR   = 5,  // Actuator Testing
    CAT_VEHICLE    = 6,  // Vehicle Database
    CAT_ECU        = 7,  // ECU Operations
    CAT_CONSOLE    = 8,  // Console / Raw
    CAT_SYSTEM     = 9,  // System
    CAT_EXTRAS     = 10, // IDs sin categorizar (Limbo Saiyan)
    CAT_COUNT      = 11
};

static const char* CATEGORY_NAMES[] = {
    "hardware", "discovery", "monitor", "obd", "tdm",
    "actuator", "vehicle", "ecu", "console", "system", "extras"
};

static const char* CATEGORY_LABELS[] = {
    "Hardware", "Descubrimiento", "Monitor CAN", "OBD-II", "TDM Simulator",
    "Actuadores", "Vehículos", "ECU", "Consola", "Sistema", "Extras"
};

static const char* CATEGORY_ICONS[] = {
    "🔧", "🔍", "📡", "🏎️", "🔑", "⚡", "🚗", "🧠", "💻", "⚙️", "❓"
};

// ─── Tipo de acción UI ─────────────────────────────────────────────────────
enum ActionType : uint8_t {
    ACT_TASK   = 0,  // Ejecuta una tarea (task:xxx) — muestra progreso
    ACT_CMD    = 1,  // Comando WS rápido (sin bloqueo)
    ACT_TOGGLE = 2,  // Toggle on/off
    ACT_INPUT  = 3,  // Requiere input del usuario (modal)
};

// ─── Descriptor de Acción UI ───────────────────────────────────────────────
struct UIAction {
    char id[24];          // "hw_test", "obd_connect", etc.
    char label[40];       // "Test Hardware", "Conectar OBD"
    char icon[8];         // Emoji icon
    ActionType type;      // task, cmd, toggle, input
    char wsCmd[32];       // Comando WS a enviar (e.g., "task:hw_test")
    char confirm[64];     // Texto de confirmación (vacío = sin confirmación)
    bool dangerous;       // Requiere confirmación visual (rojo)
};

// ─── Descriptor de Widget UI ───────────────────────────────────────────────
enum WidgetType : uint8_t {
    WDG_STATUS   = 0,  // Indicador de estado (led + texto)
    WDG_GAUGE    = 1,  // Gauge con valor numérico
    WDG_LOG      = 2,  // Log de texto
    WDG_TABLE    = 3,  // Tabla de datos
    WDG_PROGRESS = 4,  // Barra de progreso
    WDG_FRAMES   = 5,  // Frame viewer (CAN frames live)
    WDG_CHART    = 6,  // Chart/timeline
};

struct UIWidget {
    char id[24];          // "hw_status", "obd_gauges", etc.
    char label[40];       // "Estado HW", "Sensores OBD"
    WidgetType type;
    char dataKey[32];     // Key en status JSON para data binding
};

// ─── Descriptor de Feature ─────────────────────────────────────────────────
struct FeatureDescriptor {
    char id[24];          // "hardware", "obd", "tdm", etc.
    char name[40];        // "Hardware Test", "OBD-II Diagnostics"
    char icon[8];         // Emoji
    char desc[80];        // Descripción corta
    FeatureCategory category;
    
    // Flags de disponibilidad
    bool available;       // ¿El hardware necesario está presente?
    bool requiresCAN;     // Necesita CAN bus
    bool requiresSWCAN;   // Necesita SWCAN bus
    bool requiresOBD;     // Necesita conexión OBD activa
    
    // Acciones y Widgets
    UIAction actions[16];
    uint8_t actionCount;
    
    UIWidget widgets[8];
    uint8_t widgetCount;
};

// ─── Helper: Crear acción ──────────────────────────────────────────────────
inline UIAction makeAction(const char* id, const char* label, const char* icon,
                           ActionType type, const char* wsCmd,
                           const char* confirm = "", bool dangerous = false) {
    UIAction a = {};
    strncpy(a.id, id, sizeof(a.id) - 1);
    strncpy(a.label, label, sizeof(a.label) - 1);
    strncpy(a.icon, icon, sizeof(a.icon) - 1);
    a.type = type;
    strncpy(a.wsCmd, wsCmd, sizeof(a.wsCmd) - 1);
    strncpy(a.confirm, confirm, sizeof(a.confirm) - 1);
    a.dangerous = dangerous;
    return a;
}

// ─── Helper: Crear widget ──────────────────────────────────────────────────
inline UIWidget makeWidget(const char* id, const char* label, WidgetType type,
                           const char* dataKey = "") {
    UIWidget w = {};
    strncpy(w.id, id, sizeof(w.id) - 1);
    strncpy(w.label, label, sizeof(w.label) - 1);
    w.type = type;
    strncpy(w.dataKey, dataKey, sizeof(w.dataKey) - 1);
    return w;
}

#endif
