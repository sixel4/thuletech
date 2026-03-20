/*
 * VehicleProfile.h — Perfil persistente de vehículo (LittleFS + PSRAM)
 * ThuleTech HackTools v3.0 — Sistema Saiyan
 *
 * Almacena todo lo descubierto sobre un vehículo:
 * - IDs de tráfico observados + categorización
 * - ECUs detectadas  
 * - Capturas de referencia ("donaciones")
 * - Funciones descubiertas (actuadores, seguridad, etc.)
 * - Metadata (VIN, Make, Model, Year, Platform)
 */
#ifndef VEHICLE_PROFILE_H
#define VEHICLE_PROFILE_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <vector>
#include "intelligence/CANDatabase.h"

// ─── Categoría de un ID descubierto ────────────────────────────────────
enum IDCategory : uint8_t {
    IDCAT_UNKNOWN    = 0,   // Sin categorizar ("Extras/Limbo")
    IDCAT_ENGINE     = 1,   // Motor / ECM
    IDCAT_TRANS      = 2,   // Transmisión / TCM
    IDCAT_BODY       = 3,   // Carrocería / BCM
    IDCAT_SECURITY   = 4,   // Seguridad / Inmovilizador / TDM
    IDCAT_ABS        = 5,   // ABS / ESP
    IDCAT_SRS        = 6,   // Airbags / SRS
    IDCAT_HVAC       = 7,   // Aire acondicionado
    IDCAT_CLUSTER    = 8,   // Tablero / Cluster
    IDCAT_DOOR       = 9,   // Puertas / Cerraduras
    IDCAT_LIGHT      = 10,  // Luces
    IDCAT_ACTUATOR   = 11,  // Actuador descubierto
    IDCAT_DIAG       = 12,  // Diagnóstico (0x7Dx, 0x7Ex)
    IDCAT_COUNT      = 13
};

static const char* IDCAT_NAMES[] = {
    "unknown", "engine", "trans", "body", "security", "abs",
    "srs", "hvac", "cluster", "door", "light", "actuator", "diag"
};

static const char* IDCAT_LABELS[] = {
    "❓ Sin categoría", "🏎️ Motor", "⚙️ Transmisión", "🏗️ Carrocería",
    "🔐 Seguridad", "🛞 ABS/ESP", "🛡️ SRS/Airbag", "❄️ A/C",
    "📊 Tablero", "🚪 Puertas", "💡 Luces", "⚡ Actuador", "🔍 Diagnóstico"
};

// ─── ID descubierto en el bus ──────────────────────────────────────────
struct DiscoveredID {
    uint32_t id;             // CAN Arbitration ID
    uint8_t  bus;            // 0=CAN, 1=SWCAN
    IDCategory category;     // Categoría asignada
    uint32_t firstSeen;      // millis() primera vez
    uint32_t lastSeen;       // millis() última vez
    uint32_t count;          // Cantidad de tramas
    uint16_t periodMs;       // Período estimado (ms)
    uint8_t  lastData[8];    // Últimos datos
    uint8_t  dlc;            // DLC
    char     userLabel[32];  // Etiqueta del usuario (si la categoriza manualmente)
    bool     isRecurring;    // ¿Aparece periódicamente?
    bool     userCategorized;// ¿Categorizado manualmente por el usuario?
};

// ─── ECU detectada ─────────────────────────────────────────────────────
struct DetectedECUInfo {
    uint32_t txId;           // ID de request (ej: 0x7E0)
    uint32_t rxId;           // ID de response (ej: 0x7E8)
    char     name[32];       // Nombre (ej: "ECM", "BCM")
    bool     isPrimary;      // ¿Es ECU principal?
    bool     supportsUDS;    // ¿Soporta UDS?
    uint8_t  supportedSvcs[8]; // Servicios UDS soportados
    uint8_t  svcCount;
};

// ─── Captura de referencia (Donación) ──────────────────────────────────
struct CaptureRef {
    char     filename[48];   // Ruta en LittleFS
    uint32_t timestamp;      // Epoch o millis
    uint32_t duration;       // Duración en ms
    uint32_t frameCount;     // Cantidad de tramas
    uint16_t uniqueIDs;      // IDs únicos
    char     label[40];      // Etiqueta (ej: "Motor idle sano")
    bool     isDonation;     // ¿Es donación de referencia?
};

// ─── Tipo de ejecución de función descubierta ─────────────────────────
enum ExecType : uint8_t {
    EXEC_RAW       = 0,  // Envío CAN raw (sin protocolo)
    EXEC_UDS_READ  = 1,  // UDS ReadDID (session + readDID)
    EXEC_UDS_IOCTL = 2,  // UDS IOControl (session + security + ioCtrl)
    EXEC_UDS_ROUTINE = 3,// UDS RoutineControl (session + security + routine)
    EXEC_UDS_DTC   = 4,  // UDS ReadDTC
    EXEC_UDS_SECURED_READ = 5, // UDS con security (session + sec + readDID)
};

// ─── Función descubierta (Saiyan: hexadecimal → botón ejecutable) ──────
struct DiscoveredFunction {
    uint32_t id;             // CAN ID que activa la función
    uint8_t  bus;            // 0=CAN, 1=SWCAN
    uint8_t  data[8];       // Payload para activar
    uint8_t  dlc;
    char     name[32];       // Nombre de la función (ej: "Electroventilador")
    char     desc[64];       // Descripción detallada
    uint8_t  dataOff[8];     // Payload para desactivar (opcional)
    uint8_t  dlcOff;         // DLC de desactivación (0 = no usar)
    uint32_t interval;       // Intervalo de repetición en ms (0 = una vez)
    uint32_t duration;       // Duración total en ms (0 = infinito)
    IDCategory category;     // A qué categoría pertenece
    bool     confirmed;      // ¿Confirmada por el usuario?
    ExecType execType;       // Cómo ejecutar (raw, UDS read, IOCtrl, etc.)
    uint16_t did;            // DID asociado (para UDS read/ioctl) — 0 = usar data[]
    uint32_t ecuTxId;        // ECU TX ID (0 = auto-detect del rango)
    uint32_t ecuRxId;        // ECU RX ID (0 = auto-detect)
    uint8_t  secLevel;       // Nivel de seguridad UDS (0 = sin security)
};

// ═══════════════════════════════════════════════════════════════════════════
//  VEHICLE PROFILE — Persistente en LittleFS
// ═══════════════════════════════════════════════════════════════════════════
class VehicleProfile {
public:
    // ── Meta ──
    char     profileId[24];
    char     name[40];
    char     make[24];       // Marca
    char     model[24];      // Modelo
    char     vin[20];        // VIN
    char     platform[16];   // Plataforma (ej: "GMT360")
    uint16_t year;
    
    // ── Estado de descubrimiento ──
    enum Phase : uint8_t {
        PHASE_NONE       = 0,  // Sin datos
        PHASE_ABSORBING  = 1,  // Fase de descubrimiento (capturando IDs)
        PHASE_IDENTIFIED = 2,  // Fase de transformación (IDs categorizados)
        PHASE_EVOLVED    = 3,  // Fase de evolución (funciones descubiertas)
    };
    Phase phase = PHASE_NONE;

    // ── Colecciones ──
    std::vector<DiscoveredID>       ids;
    std::vector<DetectedECUInfo>    ecus;
    std::vector<CaptureRef>         captures;
    std::vector<DiscoveredFunction> functions;

    // ── Métodos ──
    void clear() {
        memset(profileId, 0, sizeof(profileId));
        memset(name, 0, sizeof(name));
        memset(make, 0, sizeof(make));
        memset(model, 0, sizeof(model));
        memset(vin, 0, sizeof(vin));
        memset(platform, 0, sizeof(platform));
        year = 0;
        phase = PHASE_NONE;
        ids.clear();
        ecus.clear();
        captures.clear();
        functions.clear();
    }

    // Buscar ID en la lista de descubiertos
    DiscoveredID* findID(uint32_t canId, uint8_t bus = 0) {
        for (auto& d : ids) {
            if (d.id == canId && d.bus == bus) return &d;
        }
        return nullptr;
    }

    // Registrar una trama observada (el motor del Saiyan)
    bool observeFrame(uint32_t canId, uint8_t* data, uint8_t dlc, uint8_t bus) {
        DiscoveredID* existing = findID(canId, bus);
        if (existing) {
            // Actualizar existente
            uint32_t now = millis();
            if (existing->count > 2) {
                existing->periodMs = (now - existing->lastSeen + existing->periodMs) / 2;
            }
            existing->lastSeen = now;
            existing->count++;
            existing->dlc = dlc;
            memcpy(existing->lastData, data, dlc);
            existing->isRecurring = (existing->periodMs > 0 && existing->periodMs < 5000);
            return false; // No es nuevo
        }

        // Nuevo ID descubierto
        DiscoveredID d = {};
        d.id = canId;
        d.bus = bus;
        d.category = autoClassify(canId);
        d.firstSeen = millis();
        d.lastSeen = d.firstSeen;
        d.count = 1;
        d.dlc = dlc;
        memcpy(d.lastData, data, dlc);
        ids.push_back(d);

        if (phase == PHASE_NONE) phase = PHASE_ABSORBING;
        return true; // Nuevo ID encontrado
    }

    // Auto-clasificar un ID basado en CANDatabase multi-marca + rangos conocidos
    IDCategory autoClassify(uint32_t canId, uint8_t bus = 0) {
        // ★ Fase 1: Rangos de diagnóstico UDS (universal, todas las marcas)
        if (canId >= 0x7E0 && canId <= 0x7EF) return IDCAT_DIAG;
        if (canId >= 0x7D0 && canId <= 0x7DF) return IDCAT_DIAG;
        
        // ★ Fase 2: Consultar CANDatabase multi-marca
        const KnownCANID* entry = CANDatabase::lookupID(canId, bus);
        if (entry) {
            // Mapear la categoría textual de CANDatabase a IDCategory
            const char* mod = entry->module;
            if (strstr(mod, "ECM") || strstr(mod, "PCM") || strstr(mod, "Engine")
                || strstr(mod, "Motor")) return IDCAT_ENGINE;
            if (strstr(mod, "TCM") || strstr(mod, "Trans")) return IDCAT_TRANS;
            if (strstr(mod, "BCM") || strstr(mod, "Body")) return IDCAT_BODY;
            if (strstr(mod, "TDM") || strstr(mod, "Security") || strstr(mod, "Immob")
                || strstr(mod, "PATS") || strstr(mod, "SKIM") || strstr(mod, "IMMO")
                || strstr(mod, "Passlock") || strstr(mod, "Transponder")) return IDCAT_SECURITY;
            if (strstr(mod, "ABS") || strstr(mod, "EBCM") || strstr(mod, "ESP")
                || strstr(mod, "VSA") || strstr(mod, "Stability")) return IDCAT_ABS;
            if (strstr(mod, "SRS") || strstr(mod, "Airbag") || strstr(mod, "SDM")) return IDCAT_SRS;
            if (strstr(mod, "HVAC") || strstr(mod, "A/C") || strstr(mod, "Climate")) return IDCAT_HVAC;
            if (strstr(mod, "IPC") || strstr(mod, "Cluster") || strstr(mod, "Dash")
                || strstr(mod, "Gauge") || strstr(mod, "Meter")) return IDCAT_CLUSTER;
            if (strstr(mod, "Door") || strstr(mod, "DDM") || strstr(mod, "Lock")) return IDCAT_DOOR;
            if (strstr(mod, "Light") || strstr(mod, "Lamp") || strstr(mod, "Head")
                || strstr(mod, "Tail")) return IDCAT_LIGHT;
            // Si tiene entrada en DB pero no mapeamos categoría → BODY como default
            return IDCAT_BODY;
        }
        
        // ★ Fase 3: IDs de seguridad SWCAN conocidos (Suzuki TDM, GM Passlock)
        if (canId == 0x241 || canId == 0x641) return IDCAT_SECURITY;
        if (canId == 0x621 || canId == 0x1F9) return IDCAT_SECURITY;
        if (canId == 0x0F8) return IDCAT_SECURITY;
        
        // ★ Fase 4: Rangos genéricos GM (fallback legacy)
        if (canId >= 0x100 && canId <= 0x17F) return IDCAT_ENGINE;
        if (canId >= 0x180 && canId <= 0x1FF) return IDCAT_TRANS;
        if (canId >= 0x200 && canId <= 0x27F) return IDCAT_BODY;
        if (canId >= 0x280 && canId <= 0x2FF) return IDCAT_CLUSTER;
        if (canId >= 0x300 && canId <= 0x33F) return IDCAT_ABS;
        if (canId >= 0x340 && canId <= 0x37F) return IDCAT_SRS;
        if (canId >= 0x380 && canId <= 0x3BF) return IDCAT_HVAC;
        if (canId >= 0x3C0 && canId <= 0x3FF) return IDCAT_DOOR;
        if (canId >= 0x400 && canId <= 0x43F) return IDCAT_LIGHT;
        
        return IDCAT_UNKNOWN;
    }

    // Categorizar manualmente un ID
    bool categorizeID(uint32_t canId, uint8_t bus, IDCategory cat, const char* label = "") {
        DiscoveredID* d = findID(canId, bus);
        if (!d) return false;
        d->category = cat;
        d->userCategorized = true;
        if (label[0]) strncpy(d->userLabel, label, sizeof(d->userLabel) - 1);
        
        // Si tiene suficientes IDs categorizados, evolucionar
        uint16_t categorized = 0;
        for (auto& id : ids) {
            if (id.category != IDCAT_UNKNOWN) categorized++;
        }
        if (categorized > 5 && phase < PHASE_IDENTIFIED) phase = PHASE_IDENTIFIED;
        return true;
    }

    // Registrar una función descubierta (Saiyan: hex → botón)
    void addFunction(uint32_t canId, uint8_t bus, uint8_t* data, uint8_t dlc,
                     const char* name, IDCategory cat, const char* desc = "", 
                     uint8_t* dataOff = nullptr, uint8_t dlcOff = 0, 
                     uint32_t interval = 0, uint32_t duration = 0) {
        DiscoveredFunction f = {};
        f.id = canId;
        f.bus = bus;
        memcpy(f.data, data, dlc);
        f.dlc = dlc;
        strncpy(f.name, name, sizeof(f.name) - 1);
        strncpy(f.desc, desc, sizeof(f.desc) - 1);
        if (dataOff && dlcOff > 0) {
            memcpy(f.dataOff, dataOff, dlcOff);
            f.dlcOff = dlcOff;
        }
        f.interval = interval;
        f.duration = duration;
        f.category = cat;
        f.confirmed = false;
        functions.push_back(f);
        if (phase < PHASE_EVOLVED) phase = PHASE_EVOLVED;
    }

    // ── Estadísticas ──
    uint16_t getUniqueIDs() const { return ids.size(); }
    uint16_t getUnknownCount() const {
        uint16_t c = 0;
        for (auto& d : ids) if (d.category == IDCAT_UNKNOWN) c++;
        return c;
    }
    uint16_t getCategorizedCount() const {
        uint16_t c = 0;
        for (auto& d : ids) if (d.category != IDCAT_UNKNOWN) c++;
        return c;
    }
    uint16_t getIDsInCategory(IDCategory cat) const {
        uint16_t c = 0;
        for (auto& d : ids) if (d.category == cat) c++;
        return c;
    }
    const char* getPhaseName() const {
        switch (phase) {
            case PHASE_ABSORBING:  return "Absorbing";
            case PHASE_IDENTIFIED: return "Identified";
            case PHASE_EVOLVED:    return "Evolved";
            default:               return "None";
        }
    }

    // ── Persistencia (LittleFS) ──
    bool save() {
        String path = "/profiles/";
        path += profileId;
        path += ".json";
        
        JsonDocument doc;
        doc["id"] = profileId;
        doc["name"] = name;
        doc["make"] = make;
        doc["model"] = model;
        doc["vin"] = vin;
        doc["platform"] = platform;
        doc["year"] = year;
        doc["phase"] = (uint8_t)phase;

        // IDs descubiertos — priorizar user-categorized y diagnóstico, cap 200
        JsonArray jids = doc["ids"].to<JsonArray>();
        uint16_t saved = 0;
        // Primero: IDs categorizados por usuario y diagnósticos
        for (auto& d : ids) {
            if (saved >= 200) break;
            if (d.userCategorized || d.category == IDCAT_DIAG) {
                JsonObject o = jids.add<JsonObject>();
                o["id"] = d.id;
                o["bus"] = d.bus;
                o["cat"] = (uint8_t)d.category;
                o["cnt"] = d.count;
                o["per"] = d.periodMs;
                o["dlc"] = d.dlc;
                o["rec"] = d.isRecurring;
                o["fs"] = d.firstSeen;
                o["ls"] = d.lastSeen;
                // lastData como hex
                String dh;
                for (uint8_t i = 0; i < d.dlc; i++) {
                    char b[3]; sprintf(b, "%02X", d.lastData[i]);
                    dh += b;
                }
                if (dh.length() > 0) o["ld"] = dh;
                if (d.userCategorized) {
                    o["ucat"] = true;
                    if (d.userLabel[0]) o["lbl"] = d.userLabel;
                }
                saved++;
            }
        }
        // Luego: resto de IDs (mínimo 1 trama vista)
        for (auto& d : ids) {
            if (saved >= 200) break;
            if (d.userCategorized || d.category == IDCAT_DIAG) continue; // ya guardados
            JsonObject o = jids.add<JsonObject>();
            o["id"] = d.id;
            o["bus"] = d.bus;
            o["cat"] = (uint8_t)d.category;
            o["cnt"] = d.count;
            o["per"] = d.periodMs;
            o["dlc"] = d.dlc;
            o["rec"] = d.isRecurring;
            o["fs"] = d.firstSeen;
            o["ls"] = d.lastSeen;
            String dh;
            for (uint8_t i = 0; i < d.dlc; i++) {
                char b[3]; sprintf(b, "%02X", d.lastData[i]);
                dh += b;
            }
            if (dh.length() > 0) o["ld"] = dh;
            if (d.userCategorized) {
                o["ucat"] = true;
                if (d.userLabel[0]) o["lbl"] = d.userLabel;
            }
            saved++;
        }

        // ECUs
        JsonArray jecus = doc["ecus"].to<JsonArray>();
        for (auto& e : ecus) {
            JsonObject o = jecus.add<JsonObject>();
            o["tx"] = e.txId;
            o["rx"] = e.rxId;
            o["name"] = e.name;
            o["primary"] = e.isPrimary;
            o["uds"] = e.supportsUDS;
        }

        // Funciones descubiertas
        JsonArray jfuncs = doc["functions"].to<JsonArray>();
        for (auto& f : functions) {
            JsonObject o = jfuncs.add<JsonObject>();
            o["id"] = f.id;
            o["bus"] = f.bus;
            o["dlc"] = f.dlc;
            o["name"] = f.name;
            o["desc"] = f.desc;
            o["cat"] = (uint8_t)f.category;
            o["ok"] = f.confirmed;
            o["interval"] = f.interval;
            o["duration"] = f.duration;
            o["exec"] = (uint8_t)f.execType;
            if (f.did > 0) o["did"] = f.did;
            if (f.ecuTxId > 0) o["etx"] = f.ecuTxId;
            if (f.ecuRxId > 0) o["erx"] = f.ecuRxId;
            if (f.secLevel > 0) o["sec"] = f.secLevel;
            // Data como hex
            String hex;
            for (uint8_t i = 0; i < f.dlc; i++) {
                char b[3]; sprintf(b, "%02X", f.data[i]);
                hex += b;
            }
            o["data"] = hex;
            
            if (f.dlcOff > 0) {
                String hexOff;
                for (uint8_t i = 0; i < f.dlcOff; i++) {
                    char b[3]; sprintf(b, "%02X", f.dataOff[i]);
                    hexOff += b;
                }
                o["dataOff"] = hexOff;
            }
        }

        // Capturas
        JsonArray jcaps = doc["captures"].to<JsonArray>();
        for (auto& c : captures) {
            JsonObject o = jcaps.add<JsonObject>();
            o["file"] = c.filename;
            o["dur"] = c.duration;
            o["frames"] = c.frameCount;
            o["uids"] = c.uniqueIDs;
            o["label"] = c.label;
            o["donation"] = c.isDonation;
        }

        // Escribir
        LittleFS.mkdir("/profiles");
        File f = LittleFS.open(path, "w");
        if (!f) return false;
        serializeJson(doc, f);
        f.close();
        Serial.printf("[PROFILE] Guardado: %s (%d IDs, %d ECUs, %d funcs)\n",
            profileId, saved, ecus.size(), functions.size());
        return true;
    }

    bool load(const char* id) {
        String path = "/profiles/";
        path += id;
        path += ".json";

        File f = LittleFS.open(path, "r");
        if (!f) return false;

        // Guard: verificar heap antes de deserializar JSON (perfiles grandes >20KB)
        if (ESP.getFreeHeap() < 24000) {
            Serial.printf("[PROFILE] Heap insuficiente (%u bytes) para cargar %s\n",
                ESP.getFreeHeap(), id);
            f.close();
            return false;
        }

        JsonDocument doc;
        if (deserializeJson(doc, f)) { f.close(); return false; }
        f.close();

        clear();
        strncpy(profileId, doc["id"] | "", sizeof(profileId) - 1);
        strncpy(name, doc["name"] | "", sizeof(name) - 1);
        strncpy(make, doc["make"] | "", sizeof(make) - 1);
        strncpy(model, doc["model"] | "", sizeof(model) - 1);
        strncpy(vin, doc["vin"] | "", sizeof(vin) - 1);
        strncpy(platform, doc["platform"] | "", sizeof(platform) - 1);
        year = doc["year"] | 0;
        phase = (Phase)(doc["phase"] | 0);

        // IDs
        JsonArray jids = doc["ids"].as<JsonArray>();
        for (JsonObject o : jids) {
            DiscoveredID d = {};
            d.id = o["id"];
            d.bus = o["bus"] | 0;
            d.category = (IDCategory)(uint8_t)(o["cat"] | 0);
            d.count = o["cnt"] | 1;
            d.periodMs = o["per"] | 0;
            d.dlc = o["dlc"] | 0;
            d.isRecurring = o["rec"] | false;
            d.firstSeen = o["fs"] | 0;
            d.lastSeen = o["ls"] | 0;
            d.userCategorized = o["ucat"] | false;
            strncpy(d.userLabel, o["lbl"] | "", sizeof(d.userLabel) - 1);
            // Restaurar lastData desde hex
            const char* ldHex = o["ld"] | "";
            for (uint8_t i = 0; i < d.dlc && ldHex[i*2]; i++) {
                char b[3] = { ldHex[i*2], ldHex[i*2+1], 0 };
                d.lastData[i] = strtol(b, nullptr, 16);
            }
            ids.push_back(d);
        }

        // ECUs
        JsonArray jecus = doc["ecus"].as<JsonArray>();
        for (JsonObject o : jecus) {
            DetectedECUInfo e = {};
            e.txId = o["tx"];
            e.rxId = o["rx"];
            strncpy(e.name, o["name"] | "", sizeof(e.name) - 1);
            e.isPrimary = o["primary"] | false;
            e.supportsUDS = o["uds"] | false;
            ecus.push_back(e);
        }

        // Funciones
        JsonArray jfuncs = doc["functions"].as<JsonArray>();
        for (JsonObject o : jfuncs) {
            DiscoveredFunction fn = {};
            fn.id = o["id"];
            fn.bus = o["bus"] | 0;
            fn.dlc = o["dlc"] | 0;
            strncpy(fn.name, o["name"] | "", sizeof(fn.name) - 1);
            strncpy(fn.desc, o["desc"] | "", sizeof(fn.desc) - 1);
            fn.category = (IDCategory)(uint8_t)(o["cat"] | 0);
            fn.confirmed = o["ok"] | false;
            fn.interval = o["interval"] | 0;
            fn.duration = o["duration"] | 0;
            fn.execType = (ExecType)(uint8_t)(o["exec"] | 0);
            fn.did = o["did"] | 0;
            fn.ecuTxId = o["etx"] | 0;
            fn.ecuRxId = o["erx"] | 0;
            fn.secLevel = o["sec"] | 0;
            // Parse hex data
            const char* hex = o["data"] | "";
            for (uint8_t i = 0; i < fn.dlc && hex[i*2]; i++) {
                char b[3] = { hex[i*2], hex[i*2+1], 0 };
                fn.data[i] = strtol(b, nullptr, 16);
            }
            const char* hexOff = o["dataOff"] | "";
            fn.dlcOff = strlen(hexOff) / 2;
            for (uint8_t i = 0; i < fn.dlcOff && hexOff[i*2]; i++) {
                char b[3] = { hexOff[i*2], hexOff[i*2+1], 0 };
                fn.dataOff[i] = strtol(b, nullptr, 16);
            }
            functions.push_back(fn);
        }

        // Capturas
        JsonArray jcaps = doc["captures"].as<JsonArray>();
        for (JsonObject o : jcaps) {
            CaptureRef c = {};
            strncpy(c.filename, o["file"] | "", sizeof(c.filename) - 1);
            c.duration = o["dur"] | 0;
            c.frameCount = o["frames"] | 0;
            c.uniqueIDs = o["uids"] | 0;
            strncpy(c.label, o["label"] | "", sizeof(c.label) - 1);
            c.isDonation = o["donation"] | false;
            captures.push_back(c);
        }

        Serial.printf("[PROFILE] Cargado: %s %s %s %d (%d IDs, %d ECUs, Phase:%s)\n",
            profileId, make, model, year, ids.size(), ecus.size(), getPhaseName());
        return true;
    }

    // Listar perfiles disponibles
    static String listProfilesJSON() {
        String j = "[";
        File dir = LittleFS.open("/profiles");
        if (dir && dir.isDirectory()) {
            bool first = true;
            File f = dir.openNextFile();
            while (f) {
                if (!f.isDirectory() && String(f.name()).endsWith(".json")) {
                    if (!first) j += ",";
                    // Leer solo metadata
                    JsonDocument doc;
                    if (!deserializeJson(doc, f)) {
                        j += "{\"id\":\""; j += doc["id"].as<const char*>();
                        j += "\",\"name\":\""; j += doc["name"].as<const char*>();
                        j += "\",\"make\":\""; j += doc["make"].as<const char*>();
                        j += "\",\"model\":\""; j += doc["model"].as<const char*>();
                        j += "\",\"year\":"; j += doc["year"].as<int>();
                        j += ",\"phase\":"; j += doc["phase"].as<int>();
                        j += "}";
                        first = false;
                    }
                }
                f = dir.openNextFile();
            }
        }
        j += "]";
        return j;
    }
};

#endif
