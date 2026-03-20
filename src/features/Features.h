/*
 * Features.h — Definición de todos los Features del sistema
 * ThuleTech HackTools v3.0
 *
 * Cada función retorna un FeatureDescriptor completamente configurado.
 * Se registran en main.cpp según el hardware detectado.
 */
#ifndef FEATURES_H
#define FEATURES_H

#include "server/Feature.h"

// ═══════════════════════════════════════════════════════════════════════════
//  HARDWARE FEATURE — Siempre disponible
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createHardwareFeature(bool canOK, bool swcanOK, bool rfidOK, bool fsOK) {
    FeatureDescriptor f = {};
    strcpy(f.id, "hardware");
    strcpy(f.name, "Hardware");
    strcpy(f.icon, "🔧");
    strcpy(f.desc, "Test y diagnóstico de hardware");
    f.category = CAT_HARDWARE;
    f.available = true; // Siempre disponible

    uint8_t a = 0;
    f.actions[a++] = makeAction("hw_test", "Test Completo", "🔍", ACT_TASK, "task:hw_test");
    f.actions[a++] = makeAction("diag_can", "Diag CAN", "📡", ACT_TASK, "task:diag_can");
    f.actions[a++] = makeAction("diag_swcan", "Diag SWCAN", "📡", ACT_TASK, "task:diag_swcan");
    f.actions[a++] = makeAction("reinit_can", "Reinit CAN", "🔄", ACT_TASK, "task:reinit_can");
    f.actions[a++] = makeAction("reinit_swcan", "Reinit SWCAN", "🔄", ACT_TASK, "task:reinit_swcan");
    // Conexión (antes feature separado)
    f.actions[a++] = makeAction("connect", "Conectar", "▶️", ACT_CMD, "connect");
    f.actions[a++] = makeAction("restart", "Reiniciar ESP", "🔄", ACT_CMD, "restart",
                                "Reiniciar el ESP32?", true);
    f.actionCount = a;

    uint8_t w = 0;
    f.widgets[w++] = makeWidget("hw_status", "Estado HW", WDG_STATUS, "hw");
    f.widgets[w++] = makeWidget("sys_info", "Sistema", WDG_TABLE, "sys");
    f.widgets[w++] = makeWidget("conn_status", "Pipeline", WDG_PROGRESS, "pipeline");
    f.widgetCount = w;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  MONITOR FEATURE — Requiere CAN o SWCAN
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createMonitorFeature(bool canOK, bool swcanOK) {
    FeatureDescriptor f = {};
    strcpy(f.id, "monitor");
    strcpy(f.name, "Captura & Análisis");
    strcpy(f.icon, "📡");
    strcpy(f.desc, "Captura CAN/SWCAN en PSRAM + análisis automático");
    f.category = CAT_MONITOR;
    f.available = canOK || swcanOK;
    f.requiresCAN = true;

    uint8_t a = 0;
    // Monitor live
    f.actions[a++] = makeAction("mon_can", "Monitor CAN", "📡", ACT_CMD, "mon_can");
    f.actions[a++] = makeAction("mon_swcan", "Monitor SWCAN", "📡", ACT_CMD, "mon_swcan");
    f.actions[a++] = makeAction("mon_dual", "Monitor Dual", "📡", ACT_CMD, "mon_dual");
    f.actions[a++] = makeAction("mon_stop", "Detener", "⏹", ACT_CMD, "mon_stop");
    // Capturas cronometradas (auto-analizan al terminar)
    f.actions[a++] = makeAction("cap_5s", "Captura 5s", "📸", ACT_TASK, "task:capture_5s");
    f.actions[a++] = makeAction("cap_30s", "Captura 30s", "📸", ACT_TASK, "task:capture_30s");
    f.actions[a++] = makeAction("cap_60s", "Captura 60s", "📸", ACT_TASK, "task:capture_60s");
    // Análisis manual del buffer
    f.actions[a++] = makeAction("analyze", "Analizar Buffer", "🧠", ACT_CMD, "{\"cmd\":\"capture.analyze\"}");
    f.actions[a++] = makeAction("buf_status", "Estado Buffer", "📊", ACT_CMD, "{\"cmd\":\"capture.buffer_status\"}");
    f.actions[a++] = makeAction("buf_clear", "Limpiar Buffer", "🗑️", ACT_CMD, "{\"cmd\":\"capture.clear\"}");
    f.actions[a++] = makeAction("buf_export", "Exportar Frames", "💾", ACT_CMD, "{\"cmd\":\"capture.export\",\"max\":200}");
    // Donación
    f.actions[a++] = makeAction("don_start", "Donar Captura", "🎁", ACT_CMD, "donate_start");
    f.actionCount = a;

    uint8_t w = 0;
    f.widgets[w++] = makeWidget("mon_frames", "Tramas Live", WDG_FRAMES, "monitor");
    f.widgets[w++] = makeWidget("analysis_result", "Análisis", WDG_TABLE, "analysis");
    f.widgets[w++] = makeWidget("mon_stats", "Estadísticas", WDG_TABLE, "monitor");
    f.widgetCount = w;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  TDM FEATURE — Solo requiere SWCAN (Suzuki TDM opera en Single-Wire CAN)
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createTDMFeature(bool canOK, bool swcanOK) {
    FeatureDescriptor f = {};
    strcpy(f.id, "tdm");
    strcpy(f.name, "TDM Simulator");
    strcpy(f.icon, "🔑");
    strcpy(f.desc, "Simulador TDM Suzuki XL7 — SWCAN 33.3kbps via TJA1054T");
    f.category = CAT_TDM;
    f.available = swcanOK;
    f.requiresCAN = false;
    f.requiresSWCAN = true;

    uint8_t a = 0;
    // ── Simulación TDM principal ──
    f.actions[a++] = makeAction("suzuki_tdm_start", "Iniciar TDM", "🚗", ACT_CMD, "suzuki_tdm_start");
    f.actions[a++] = makeAction("suzuki_tdm_stop", "Detener TDM", "⏹", ACT_CMD, "suzuki_tdm_stop",
                                "Detener simulador TDM?", true);
    f.actions[a++] = makeAction("suzuki_tdm_resync", "Resync", "🔄", ACT_CMD, "suzuki_tdm_resync");
    // ── Key Learning (3 ciclos IGN ON/OFF) ──
    f.actions[a++] = makeAction("suzuki_kl_start", "Key Learning", "🔐", ACT_CMD, "suzuki_kl_start");
    f.actions[a++] = makeAction("suzuki_kl_stop", "Stop KL", "⏹", ACT_CMD, "suzuki_kl_stop");
    f.actions[a++] = makeAction("suzuki_kl_clear", "Borrar Pairing", "🗑️", ACT_CMD, "suzuki_kl_clear",
                                "Borrar emparejamiento NVS?", true);
    // ── Solo Mode ──
    f.actions[a++] = makeAction("suzuki_solo_start", "Solo Mode", "🌱", ACT_CMD, "suzuki_solo_start");
    // ── IGN Injection (bench testing sin BCM) ──
    f.actions[a++] = makeAction("suzuki_ign_on", "IGN ON", "🔑", ACT_CMD, "suzuki_ign_on");
    f.actions[a++] = makeAction("suzuki_ign_off", "IGN OFF", "⭕", ACT_CMD, "suzuki_ign_off");
    // ── SWCAN Diagnóstico ──
    f.actions[a++] = makeAction("swcan_diagnose", "SWCAN Diag", "🩺", ACT_CMD, "swcan_diagnose");
    f.actions[a++] = makeAction("swcan_hv_test", "HV Wake", "⚡", ACT_CMD, "swcan_hv_test");
    f.actions[a++] = makeAction("swcan_reset_busoff", "Bus-Off Reset", "🔧", ACT_CMD, "swcan_reset_busoff");
    // ── Estado / Status ──
    f.actions[a++] = makeAction("suzuki_tdm_status", "Status", "📊", ACT_CMD, "suzuki_tdm_status");
    f.actionCount = a;

    uint8_t w = 0;
    f.widgets[w++] = makeWidget("tdm_status", "Estado TDM", WDG_STATUS, "tdm_proc");
    f.widgets[w++] = makeWidget("tdm_progress", "Progreso", WDG_PROGRESS, "tdm_proc");
    f.widgets[w++] = makeWidget("tdm_events", "Eventos", WDG_LOG, "tdm_events");
    f.widgetCount = w;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  OBD FEATURE — Requiere CAN
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createOBDFeature(bool canOK) {
    FeatureDescriptor f = {};
    strcpy(f.id, "obd");
    strcpy(f.name, "OBD-II");
    strcpy(f.icon, "🏎️");
    strcpy(f.desc, "Diagnóstico OBD-II — Sensores, DTCs, VIN");
    f.category = CAT_OBD;
    f.available = canOK;
    f.requiresCAN = true;

    uint8_t a = 0;
    f.actions[a++] = makeAction("obd_connect", "Conectar", "🔌", ACT_TASK, "task:obd_connect");
    f.actions[a++] = makeAction("obd_dash", "Dashboard", "📊", ACT_TASK, "task:obd_dash");
    f.actions[a++] = makeAction("obd_vin", "Leer VIN", "🔖", ACT_TASK, "task:obd_vin");
    f.actions[a++] = makeAction("obd_dtc", "Leer DTCs", "⚠️", ACT_TASK, "task:obd_dtc");
    f.actions[a++] = makeAction("obd_clear", "Borrar DTCs", "🗑️", ACT_TASK, "task:obd_clear",
                                "Borrar códigos de falla?", true);
    f.actions[a++] = makeAction("obd_full", "Reporte Completo", "📋", ACT_TASK, "task:obd_full");
    f.actions[a++] = makeAction("scan_pids", "Scan PIDs", "🔎", ACT_TASK, "task:scan_pids");
    // Sensor Ranges (antes feature separado)
    f.actions[a++] = makeAction("sensor_eval", "Evaluar Sensores", "🌡️", ACT_TASK, "task:sensor_ranges");
    f.actionCount = a;

    uint8_t w = 0;
    f.widgets[w++] = makeWidget("obd_gauges", "Sensores", WDG_GAUGE, "obd");
    f.widgets[w++] = makeWidget("obd_dtcs", "Códigos DTC", WDG_TABLE, "dtc");
    f.widgets[w++] = makeWidget("sensor_table", "Rangos Sensores", WDG_TABLE, "sensors");
    f.widgetCount = w;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  DISCOVERY FEATURE — Requiere CAN (deep scan, fingerprint, ECU scan)
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createDiscoveryFeature(bool canOK) {
    FeatureDescriptor f = {};
    strcpy(f.id, "discovery");
    strcpy(f.name, "Descubrimiento & Scanner");
    strcpy(f.icon, "🔍");
    strcpy(f.desc, "Fingerprint, ECU scan, DID Scanner unificado, scan por módulo");
    f.category = CAT_DISCOVERY;
    f.available = canOK;
    f.requiresCAN = true;

    uint8_t a = 0;
    // Descubrimiento pasivo (con auto-análisis al detener)
    f.actions[a++] = makeAction("disc_on", "Discovery ON", "▶️", ACT_CMD, "{\"cmd\":\"disc.enable\"}");
    f.actions[a++] = makeAction("disc_off", "Discovery OFF", "⏸", ACT_CMD, "{\"cmd\":\"disc.disable\"}");
    // Escaneo activo
    f.actions[a++] = makeAction("fingerprint", "Fingerprint", "🧬", ACT_TASK, "task:fingerprint");
    f.actions[a++] = makeAction("scan_ecu", "Scan ECUs", "🧠", ACT_TASK, "task:scan_ecu");
    f.actions[a++] = makeAction("deep_scan", "Deep Scan", "🔬", ACT_TASK, "task:deep_scan");
    // DID Scanner Unificado (UDS + GMLAN)
    f.actions[a++] = makeAction("did_scan_auto", "DID Scan Auto", "🔎", ACT_CMD, 
                                "{\"cmd\":\"did_scan\",\"bus\":\"auto\"}");
    f.actions[a++] = makeAction("did_scan_can", "DID Scan CAN", "🔎", ACT_CMD,
                                "{\"cmd\":\"did_scan\",\"bus\":\"hscan\"}");
    f.actions[a++] = makeAction("did_scan_swcan", "DID Scan SWCAN", "🔎", ACT_CMD,
                                "{\"cmd\":\"did_scan\",\"bus\":\"swcan\"}");
    f.actions[a++] = makeAction("did_scan_stop", "Stop DID Scan", "⏹", ACT_CMD,
                                "{\"cmd\":\"did_scan_stop\"}");
    // Módulos
    f.actions[a++] = makeAction("disc_status", "Estado", "📊", ACT_CMD, "{\"cmd\":\"disc.status\"}");
    f.actions[a++] = makeAction("disc_modules", "Listar ECUs", "📋", ACT_CMD, "{\"cmd\":\"vehicle.ecus\"}");
    f.actions[a++] = makeAction("disc_save", "Guardar", "💾", ACT_CMD, "{\"cmd\":\"disc.save\"}");
    f.actionCount = a;

    uint8_t w = 0;
    f.widgets[w++] = makeWidget("disc_result", "Resultado", WDG_TABLE, "discovery");
    f.widgets[w++] = makeWidget("disc_modules", "Módulos", WDG_TABLE, "modules");
    f.widgets[w++] = makeWidget("disc_dids", "DIDs Encontrados", WDG_TABLE, "dids");
    f.widgets[w++] = makeWidget("disc_events", "Eventos", WDG_LOG, "disc_events");
    f.widgetCount = w;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  ACTUATOR FEATURE — DINÁMICO desde VehicleProfile (Saiyan)
//  NO tiene botones estáticos. Las funciones se descubren y aparecen
//  en la UI dinámicamente desde el perfil del vehículo.
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createActuatorFeature(bool canOK) {
    FeatureDescriptor f = {};
    strcpy(f.id, "actuator");
    strcpy(f.name, "Funciones Descubiertas");
    strcpy(f.icon, "⚡");
    strcpy(f.desc, "Funciones dinámicas del perfil del vehículo (Saiyan)");
    f.category = CAT_ACTUATOR;
    f.available = canOK;
    f.requiresCAN = true;

    // Sin acciones estáticas — todo viene del descubrimiento
    f.actionCount = 0;
    f.widgetCount = 0;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  VEHICLE DB FEATURE — Siempre disponible si FS OK
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createVehicleDBFeature(bool fsOK) {
    FeatureDescriptor f = {};
    strcpy(f.id, "vehicledb");
    strcpy(f.name, "Vehículos");
    strcpy(f.icon, "🚗");
    strcpy(f.desc, "Base de datos de vehículos y perfiles");
    f.category = CAT_VEHICLE;
    f.available = fsOK;

    uint8_t a = 0;
    f.actions[a++] = makeAction("veh_list", "Listar", "📋", ACT_CMD, "{\"cmd\":\"vehicle.list\"}");
    f.actions[a++] = makeAction("veh_create", "Crear", "➕", ACT_INPUT, "{\"cmd\":\"vehicle.create\"}");
    f.actions[a++] = makeAction("veh_profile", "Perfil Activo", "📊", ACT_CMD, "{\"cmd\":\"vehicle.profile\"}");
    f.actions[a++] = makeAction("veh_save", "Guardar", "💾", ACT_CMD, "{\"cmd\":\"vehicle.save\"}");
    f.actionCount = a;

    uint8_t w = 0;
    f.widgets[w++] = makeWidget("veh_list", "Vehículos", WDG_TABLE, "vehicles");
    f.widgetCount = w;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  ECU OPERATIONS FEATURE — Requiere CAN
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createECUFeature(bool canOK) {
    FeatureDescriptor f = {};
    strcpy(f.id, "ecu");
    strcpy(f.name, "ECU & Módulos");
    strcpy(f.icon, "🧠");
    strcpy(f.desc, "Scan individual de módulos, UDS avanzado, Security Access, XL7");
    f.category = CAT_ECU;
    f.available = canOK;
    f.requiresCAN = true;

    uint8_t a = 0;
    // Scan individual de módulo (requiere tx/rx del módulo descubierto)
    f.actions[a++] = makeAction("scan_module", "Scan Módulo", "🔎", ACT_INPUT, "scan_module");
    f.actions[a++] = makeAction("ecu_read_did", "Leer DID", "📖", ACT_INPUT, "ecu_read_did");
    f.actions[a++] = makeAction("ecu_read_dtc", "Leer DTC", "⚠️", ACT_INPUT, "ecu_read_dtc");
    f.actions[a++] = makeAction("ecu_clear_dtc", "Borrar DTC", "🗑️", ACT_INPUT, "ecu_clear_dtc",
                                "Borrar DTCs de esta ECU?", true);
    f.actions[a++] = makeAction("ecu_io_ctrl", "IO Control", "🎮", ACT_INPUT, "ecu_io_ctrl",
                                "Enviar control a ECU?", true);
    // Scan por sistema
    f.actions[a++] = makeAction("scan_bcm",   "Scan BCM", "⚙️", ACT_TASK, "task:scan_bcm");
    f.actions[a++] = makeAction("scan_ecm",   "Scan ECM", "🏎️", ACT_TASK, "task:scan_ecm");
    f.actions[a++] = makeAction("scan_abs",   "Scan ABS", "🛞", ACT_TASK, "task:scan_abs");
    // XL7 Procedures
    f.actions[a++] = makeAction("xl7_report",  "Reporte ECM",    "📋", ACT_TASK, "task:xl7_ecu_report");
    f.actions[a++] = makeAction("xl7_immo",    "Estado Immo",    "🔒", ACT_TASK, "task:xl7_immo_status");
    f.actions[a++] = makeAction("xl7_bcm",     "Config BCM",     "⚙️",  ACT_TASK, "task:xl7_bcm_config");
    f.actions[a++] = makeAction("xl7_dtcs",    "DTCs Todas ECU", "🔎", ACT_TASK, "task:xl7_dtc_scan_all");
    f.actions[a++] = makeAction("xl7_clear",   "Borrar DTCs",    "🗑️",  ACT_TASK, "task:xl7_clear_dtcs",
                                "Borrar todos los DTCs del ECM?", true);
    // ROM / Flash Extraction
    f.actions[a++] = makeAction("rom_extract", "Extraer ROM",   "🧲", ACT_INPUT, "reveng_rom_extract",
                                "Extraer ROM/Flash del ECM?", true);
    f.actions[a++] = makeAction("rom_status",  "Estado ROM",    "📊", ACT_CMD, "{\"cmd\":\"reveng_rom_status\"}");
    f.actions[a++] = makeAction("rom_stop",    "Detener ROM",   "⏹", ACT_CMD, "{\"cmd\":\"reveng_rom_stop\"}");
    f.actionCount = a;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  CONSOLE FEATURE — Siempre disponible
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createConsoleFeature() {
    FeatureDescriptor f = {};
    strcpy(f.id, "console");
    strcpy(f.name, "Consola");
    strcpy(f.icon, "💻");
    strcpy(f.desc, "Log del sistema y envío de tramas raw");
    f.category = CAT_CONSOLE;
    f.available = true;

    uint8_t a = 0;
    f.actions[a++] = makeAction("send_can", "Enviar CAN", "📤", ACT_INPUT, "send_can");
    f.actions[a++] = makeAction("send_swcan", "Enviar SWCAN", "📤", ACT_INPUT, "send_swcan");
    f.actionCount = a;

    uint8_t w = 0;
    f.widgets[w++] = makeWidget("console_log", "Log", WDG_LOG, "log");
    f.widgetCount = w;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  EXTRAS FEATURE — IDs sin categorizar
// ═══════════════════════════════════════════════════════════════════════════
inline FeatureDescriptor createExtrasFeature() {
    FeatureDescriptor f = {};
    strcpy(f.id, "extras");
    strcpy(f.name, "Extras");
    strcpy(f.icon, "❓");
    strcpy(f.desc, "IDs descubiertos sin categorizar — Asignar manualmente");
    f.category = CAT_EXTRAS;
    f.available = false;

    uint8_t a = 0;
    f.actions[a++] = makeAction("ext_list", "Ver IDs", "📋", ACT_CMD, "{\"cmd\":\"extras.list\"}");
    f.actions[a++] = makeAction("ext_categorize", "Categorizar", "🏷️", ACT_INPUT, "{\"cmd\":\"extras.categorize\"}");
    f.actions[a++] = makeAction("ext_test", "Test ID", "⚡", ACT_INPUT, "{\"cmd\":\"extras.test\"}");
    f.actions[a++] = makeAction("ext_donate", "Donar Captura", "🎁", ACT_CMD, "{\"cmd\":\"extras.donate\"}");
    f.actionCount = a;

    uint8_t w = 0;
    f.widgets[w++] = makeWidget("ext_ids", "IDs Desconocidos", WDG_TABLE, "extras");
    f.widgets[w++] = makeWidget("ext_breakdown", "Por Categoría", WDG_TABLE, "breakdown");
    f.widgetCount = w;

    return f;
}

// ═══════════════════════════════════════════════════════════════════════════
//  REMOVED: SensorFeature → merged into OBD
//  REMOVED: ConnectionFeature → merged into Hardware
//  REMOVED: DonationFeature → merged into Monitor
//  REMOVED: SaiyanFeature → merged into Discovery
// ═══════════════════════════════════════════════════════════════════════════

#endif
