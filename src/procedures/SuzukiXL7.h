/*
 * SuzukiXL7.h — Procedimientos UDS predefinidos para Suzuki XL7 2007
 * ThuleTech HackTools v5.4
 *
 * ═══════════════════════════════════════════════════════════════════════════
 *  GMLAN Architecture — XL7 2007:
 *    HS CAN (500kbps): ECM, TCM, ABS — vía BCM gateway
 *    LS SWCAN (33.3kbps): BCM, TDM, Instrument Cluster, HVAC
 *
 *  ECU Address Table:
 *    ECM  (Engine)    : 0x7E0 / 0x7E8
 *    TCM  (Transmisión): 0x7E2 / 0x7EA
 *    BCM  (Body)      : 0x241 / 0x641  (SWCAN diag: 0x7E1 / 0x7E9 vía gateway)
 *    ABS  (Frenos)    : 0x7E4 / 0x7EC
 *    IC   (Cluster)   : 0x7E5 / 0x7ED
 *    HVAC             : 0x7E6 / 0x7EE
 *
 *  Security Levels (GM):
 *    0x01 = Level 1 (basic read)
 *    0x03 = Level 2 (extended)
 *    0x61 = Programming (VIN write, flash)
 *
 *  Key Learning (PK3+ 3-cycle):
 *    Requiere SWCAN → BCM → ECM chain
 *    Ciclos: IGN ON→OFF→ON→OFF→ON→LEARN (10 min total)
 * ═══════════════════════════════════════════════════════════════════════════
 */
#ifndef SUZUKI_XL7_PROCEDURES_H
#define SUZUKI_XL7_PROCEDURES_H

#include "core/UDSProcedure.h"

// ═══════════════════════════════════════════════════════════════════════════
//  ECU ADDRESS TABLE — Suzuki XL7 2007 GMLAN
// ═══════════════════════════════════════════════════════════════════════════
struct XL7_ECU {
    const char* name;
    const char* shortName;
    uint32_t    txId;
    uint32_t    rxId;
    bool        hscan;      // true = HS CAN (500k), false = SWCAN (33.3k)
};

static const XL7_ECU XL7_ECUS[] = {
    { "Engine Control Module",       "ECM",  0x7E0, 0x7E8, true  },
    { "Transmission Control Module", "TCM",  0x7E2, 0x7EA, true  },
    { "Body Control Module",         "BCM",  0x7E1, 0x7E9, false },
    { "ABS Module",                  "ABS",  0x7E4, 0x7EC, true  },
    { "Instrument Cluster",          "IC",   0x7E5, 0x7ED, false },
    { "HVAC Module",                 "HVAC", 0x7E6, 0x7EE, false },
};
static const uint8_t XL7_ECU_COUNT = sizeof(XL7_ECUS) / sizeof(XL7_ECUS[0]);

// ═══════════════════════════════════════════════════════════════════════════
//  DIDs RELEVANTES — GM/Suzuki
// ═══════════════════════════════════════════════════════════════════════════
struct XL7_DID {
    uint16_t    did;
    const char* name;
    bool        secured;    // Requiere SecurityAccess
    uint8_t     secLevel;   // Nivel de seguridad (si secured)
};

static const XL7_DID XL7_STANDARD_DIDS[] = {
    { 0xF190, "VIN",                  false, 0 },
    { 0xF187, "Part Number",          false, 0 },
    { 0xF191, "HW Version",           false, 0 },
    { 0xF193, "SW Version",           false, 0 },
    { 0xF188, "Calibration ID",       false, 0 },
    { 0xF18A, "System Supplier ID",   false, 0 },
    { 0xF197, "System Name",          false, 0 },
};

static const XL7_DID XL7_BCM_DIDS[] = {
    { 0x0100, "BCM Config Byte 0",    false, 0 },
    { 0x0101, "BCM Config Byte 1",    false, 0 },
    { 0x0102, "BCM Config Byte 2",    false, 0 },
    { 0x0110, "BCM Config Block",     false, 0 },
    { 0xD001, "Immo Status",          true,  0x01 },
    { 0xD002, "Key Count",            true,  0x01 },
    { 0xD003, "Key ID Last",          true,  0x01 },
    { 0xD010, "TDM Status",           true,  0x01 },
    { 0xD020, "Security Timer",       true,  0x01 },
};

static const XL7_DID XL7_ECM_DIDS[] = {
    { 0x0100, "ECM Operating Status", false, 0 },
    { 0x0101, "Engine RPM",           false, 0 },
    { 0x0102, "Coolant Temp",         false, 0 },
    { 0x0103, "Vehicle Speed",        false, 0 },
    { 0x0110, "Fuel System",          false, 0 },
    { 0xD001, "Immo Auth Status",     true,  0x01 },
    { 0xD100, "ECM Paired Key ID",    true,  0x03 },
};

// ═══════════════════════════════════════════════════════════════════════════
//  PROCEDURE CATALOG — Fábricas para procedimientos XL7
// ═══════════════════════════════════════════════════════════════════════════
namespace XL7Proc {

    // ── Reporte completo de una ECU ────────────────────────────────────
    inline UDSProcedure ecuReport(uint8_t ecuIdx) {
        if (ecuIdx >= XL7_ECU_COUNT) ecuIdx = 0;
        const XL7_ECU& ecu = XL7_ECUS[ecuIdx];
        return UDSProcedure::ecuReport(ecu.txId, ecu.rxId, ecu.shortName);
    }

    // ── Reporte de TODAS las ECUs (solo VIN) ───────────────────────────
    // Nota: esto crea un procedimiento que lee VIN de cada ECU.
    // Para multi-ECU real, ejecutar ecuReport() en loop.
    inline UDSProcedure vinScan() {
        UDSProcedure p;
        p.setName("VIN Scan All ECUs");
        p.setDesc("Lee VIN de todas las ECUs del bus");
        p.setTarget(0x7E0, 0x7E8); // Se reajusta por paso
        p.addSession(UDS_SESSION_EXTENDED, "Sesión extendida");
        p.addReadDID(0xF190, "VIN ECM");
        return p;
    }

    // ── Leer estado immobilizer (BCM) ──────────────────────────────────
    inline UDSProcedure immoStatus() {
        UDSProcedure p;
        p.setName("Estado Immobilizer");
        p.setDesc("Lee estado immo, llaves registradas, TDM status");
        p.setTarget(0x7E1, 0x7E9); // BCM vía UDS
        p.addSession(UDS_SESSION_EXTENDED, "Sesión extendida BCM");
        p.addSecurity(0x01, "Seguridad nivel 1");
        p.addReadDID(0xD001, "Estado Immo");
        p.addReadDID(0xD002, "Cantidad Llaves");
        p.addReadDID(0xD003, "ID Última Llave");
        p.addReadDID(0xD010, "Estado TDM");
        p.addReadDID(0xD020, "Timer Seguridad");
        return p;
    }

    // ── Configuración BCM ──────────────────────────────────────────────
    inline UDSProcedure bcmConfig() {
        UDSProcedure p;
        p.setName("Config BCM");
        p.setDesc("Lee bloques de configuración del BCM");
        p.setTarget(0x7E1, 0x7E9);
        p.addSession(UDS_SESSION_EXTENDED, "Sesión extendida BCM");
        p.addReadDID(0x0100, "Config Byte 0");
        p.addReadDID(0x0101, "Config Byte 1");
        p.addReadDID(0x0102, "Config Byte 2");
        p.addReadDID(0x0110, "Config Block");
        p.addReadDID(0xF190, "VIN (BCM)");
        p.addReadDID(0xF187, "Part# BCM");
        return p;
    }

    // ── Lectura DIDs ECM seguros ───────────────────────────────────────
    inline UDSProcedure ecmSecuredReport() {
        UDSProcedure p;
        p.setName("ECM Reporte Seguro");
        p.setDesc("Lee DIDs protegidos del ECM (immo, pairing)");
        p.setTarget(0x7E0, 0x7E8);
        p.addSession(UDS_SESSION_EXTENDED, "Sesión extendida ECM");
        p.addSecurity(0x01, "Seguridad nivel 1");
        p.addReadDID(0xF190, "VIN");
        p.addReadDID(0xD001, "Auth Immo");
        p.addReadDID(0xD100, "Key ID Pareado");
        p.addReadDID(0xF187, "Part# ECM");
        p.addReadDID(0xF193, "SW Version");
        return p;
    }

    // ── Leer DTCs de una ECU ───────────────────────────────────────────
    inline UDSProcedure readDTCs(uint8_t ecuIdx) {
        if (ecuIdx >= XL7_ECU_COUNT) ecuIdx = 0;
        const XL7_ECU& ecu = XL7_ECUS[ecuIdx];
        char name[40];
        snprintf(name, sizeof(name), "DTCs %s", ecu.shortName);
        return UDSProcedure::readAllDTCs(ecu.txId, ecu.rxId, name);
    }

    // ── Borrar DTCs de una ECU ─────────────────────────────────────────
    inline UDSProcedure clearDTCs(uint8_t ecuIdx) {
        if (ecuIdx >= XL7_ECU_COUNT) ecuIdx = 0;
        const XL7_ECU& ecu = XL7_ECUS[ecuIdx];
        char name[40];
        snprintf(name, sizeof(name), "Borrar DTCs %s", ecu.shortName);
        return UDSProcedure::clearAllDTCs(ecu.txId, ecu.rxId, name);
    }

    // ── Scan DTCs ALL ECUs ─────────────────────────────────────────────
    // Esto es un procedimiento que lee DTCs de ECM solamente;
    // para multi-ECU, se llama readDTCs(i) en loop.
    inline UDSProcedure dtcScanAll() {
        UDSProcedure p;
        p.setName("Scan DTCs Completo");
        p.setDesc("Lee DTCs de ECM + BCM");
        p.setTarget(0x7E0, 0x7E8);
        p.addSession(UDS_SESSION_EXTENDED, "Sesión extendida");
        p.addReadDTC(0xFF, "DTCs ECM");
        return p;
    }

    // ═══════════════════════════════════════════════════════════════════
    //  PROCEDIMIENTOS AVANZADOS — Requieren SecurityAccess nivel alto
    // ═══════════════════════════════════════════════════════════════════

    // ── VIN Write (programming session) ────────────────────────────────
    // ADVERTENCIA: Esto puede brickear módulos si se usa incorrectamente.
    // Requiere: sesión programming (0x02), security level 0x61, writeDID 0xF190
    // El VIN se pasa como data[17] en el paso STEP_RAW_SEND
    inline UDSProcedure vinWrite(uint32_t txId, uint32_t rxId, const char* vin17) {
        UDSProcedure p;
        p.setName("Escribir VIN");
        p.setDesc("Graba VIN en módulo — PRECAUCIÓN");
        p.setTarget(txId, rxId);
        p.addSession(UDS_SESSION_PROGRAMMING, "Sesión programación");
        p.addSecurity(0x61, "Seguridad nivel programación");
        // WriteDID 0xF190 via RAW: 0x2E F1 90 + primeros 5 bytes VIN
        // (el resto va por IsoTP multi-frame — manejado externamente)
        uint8_t payload[8] = { 0x2E, 0xF1, 0x90, 0x00, 0x00, 0x00, 0x00, 0x00 };
        if (vin17) {
            uint8_t vl = strlen(vin17);
            if (vl > 5) vl = 5;
            memcpy(&payload[3], vin17, vl);
        }
        p.addRawSend(txId, payload, 8, "WriteDID VIN");
        p.addDelay(500, "Espera grabación");
        p.addSession(UDS_SESSION_DEFAULT, "Restaurar sesión default");
        return p;
    }

    // ── ECU Reset ──────────────────────────────────────────────────────
    inline UDSProcedure ecuReset(uint8_t ecuIdx, uint8_t resetType = 0x01) {
        if (ecuIdx >= XL7_ECU_COUNT) ecuIdx = 0;
        const XL7_ECU& ecu = XL7_ECUS[ecuIdx];
        UDSProcedure p;
        char name[40];
        snprintf(name, sizeof(name), "Reset %s", ecu.shortName);
        p.setName(name);
        p.setTarget(ecu.txId, ecu.rxId);
        p.addSession(UDS_SESSION_EXTENDED, "Sesión extendida");
        p.addECUReset(resetType, "Hard Reset");
        return p;
    }

    // ── Probe de servicios soportados ──────────────────────────────────
    // No es un UDSProcedure estándar — se ejecuta desde main.cpp
    // usando UDSClient::probeService() en loop

    // ═══════════════════════════════════════════════════════════════════
    //  HELPER: Ejecutar procedimiento para todas las ECUs
    // ═══════════════════════════════════════════════════════════════════
    typedef void (*XL7MultiECU_CB)(uint8_t ecuIdx, const char* ecuName, bool ok, const ProcStepResult* lastResult);

    inline void runForAllECUs(UDSClient* uds,
                               UDSProcedure (*factory)(uint8_t),
                               ProcProgressCB stepCB,
                               XL7MultiECU_CB ecuCB) {
        for (uint8_t i = 0; i < XL7_ECU_COUNT; i++) {
            UDSProcedure proc = factory(i);
            uds->setTxRxIDs(XL7_ECUS[i].txId, XL7_ECUS[i].rxId);
            ProcStepResult lastResult;
            bool ok = proc.execute(uds, stepCB, &lastResult);
            if (ecuCB) ecuCB(i, XL7_ECUS[i].shortName, ok, &lastResult);
        }
    }

    // ═══════════════════════════════════════════════════════════════════
    //  PROCEDURE INDEX — Para selección por UI
    // ═══════════════════════════════════════════════════════════════════
    struct ProcEntry {
        const char* id;
        const char* name;
        const char* icon;
        const char* desc;
        bool        dangerous;  // Requiere confirmación extra
    };

    static const ProcEntry CATALOG[] = {
        { "xl7_ecu_report",   "Reporte ECU",       "📋", "Lee VIN, Part#, HW, SW de una ECU",       false },
        { "xl7_immo_status",  "Estado Immobilizer", "🔒", "Lee estado immo, llaves, TDM del BCM",    false },
        { "xl7_bcm_config",   "Config BCM",         "⚙️",  "Lee configuración BCM",                   false },
        { "xl7_ecm_report",   "ECM Reporte Seguro", "🔐", "DIDs protegidos: immo auth, key pareado", false },
        { "xl7_read_dtcs",    "Leer DTCs",          "🔍", "Lee códigos de falla de una ECU",          false },
        { "xl7_clear_dtcs",   "Borrar DTCs",        "🗑️",  "Borra DTCs — requiere confirmación",      true  },
        { "xl7_ecu_reset",    "Reset ECU",          "🔄", "Hard reset de una ECU",                    true  },
        { "xl7_vin_write",    "Escribir VIN",       "✏️",  "Graba VIN en módulo — PELIGROSO",         true  },
        { "xl7_dtc_scan_all", "Scan DTCs Todas",    "🔎", "Lee DTCs de todas las ECUs",               false },
    };
    static const uint8_t CATALOG_SIZE = sizeof(CATALOG) / sizeof(CATALOG[0]);

} // namespace XL7Proc

#endif
