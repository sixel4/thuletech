/*
 * CANDatabase.h — Base de Datos Multi-Marca de Referencia CAN
 * ThuleTech HackTools v5.0
 *
 * Contiene:
 *  A) CAN IDs conocidos por marca (GM, Ford, Toyota, Honda, Suzuki, Chrysler, VW, Nissan, Hyundai/Kia)
 *  B) ECUs conocidas por dirección UDS
 *  C) DIDs UDS estándar y propietarios
 *  D) Protocolos de seguridad/inmovilizador por marca
 *  E) Mensajes de broadcast comunes
 *  F) Firmas de plataforma multi-marca
 *
 * TODO en PROGMEM (Flash) — no consume RAM
 */
#ifndef CAN_DATABASE_H
#define CAN_DATABASE_H

#include <Arduino.h>

// ═══════════════════════════════════════════════════════════════════════════
//  SECCIÓN A: Marcas soportadas
// ═══════════════════════════════════════════════════════════════════════════
enum VehicleBrand : uint8_t {
    BRAND_UNKNOWN   = 0,
    BRAND_GM        = 1,   // General Motors (Chevrolet, GMC, Buick, Cadillac)
    BRAND_FORD      = 2,   // Ford, Lincoln, Mercury
    BRAND_TOYOTA    = 3,   // Toyota, Lexus
    BRAND_HONDA     = 4,   // Honda, Acura
    BRAND_SUZUKI    = 5,   // Suzuki
    BRAND_CHRYSLER  = 6,   // Chrysler, Dodge, Jeep, RAM (FCA/Stellantis)
    BRAND_VW        = 7,   // VW, Audi, Seat, Skoda (VAG)
    BRAND_NISSAN    = 8,   // Nissan, Infiniti
    BRAND_HYUNDAI   = 9,   // Hyundai, Kia
    BRAND_BMW       = 10,  // BMW, Mini
    BRAND_MERCEDES  = 11,  // Mercedes-Benz
    BRAND_SUBARU    = 12,
    BRAND_MAZDA     = 13,
    BRAND_MITSUBISHI= 14,
    BRAND_COUNT     = 15
};

static const char* BRAND_NAMES[] = {
    "Unknown", "GM", "Ford", "Toyota", "Honda", "Suzuki",
    "Chrysler/FCA", "VW/VAG", "Nissan", "Hyundai/Kia",
    "BMW", "Mercedes", "Subaru", "Mazda", "Mitsubishi"
};

// ═══════════════════════════════════════════════════════════════════════════
//  SECCIÓN B: CAN IDs Conocidos por Marca — Funciones de broadcast
// ═══════════════════════════════════════════════════════════════════════════
// Cada entrada mapea un CAN ID → descripción + categoría + marca
struct KnownCANID {
    uint32_t id;
    uint8_t  brand;       // VehicleBrand
    uint8_t  bus;          // 0=HS-CAN, 1=MS-CAN/SWCAN, 2=ambos
    const char* module;    // Módulo origen
    const char* desc;      // Descripción del mensaje
    uint16_t periodMs;     // Período típico (0=event-driven)
};

// ── GM (General Motors) ────────────────────────────────────────────────────
static const KnownCANID GM_CAN_IDS[] PROGMEM = {
    // HS-CAN (500 kbps) — Motor / Tren motriz
    {0x0C1, BRAND_GM, 0, "ECM",  "Engine Torque/RPM",           10},
    {0x0C5, BRAND_GM, 0, "ECM",  "Engine RPM/Status",           10},
    {0x0C9, BRAND_GM, 0, "ECM",  "Throttle Position",           10},
    {0x0F1, BRAND_GM, 0, "ECM",  "Transmission Gear/Temp",      20},
    {0x0F9, BRAND_GM, 0, "TCM",  "Transmission Output Speed",   20},
    {0x100, BRAND_GM, 0, "ECM",  "Engine Data 1 (Load/MAP)",    20},
    {0x108, BRAND_GM, 0, "ECM",  "Engine Data 2 (IAT/Baro)",    100},
    {0x120, BRAND_GM, 0, "ECM",  "Engine Coolant Temp",         500},
    {0x130, BRAND_GM, 0, "ECM",  "Fuel System Status",          200},
    {0x140, BRAND_GM, 0, "TCM",  "Trans Oil Temp/Pressure",     500},
    {0x17D, BRAND_GM, 0, "ECM",  "Engine Speed/Accel",          10},
    {0x1E1, BRAND_GM, 0, "ECM",  "Fuel Trim STFT/LTFT",        100},
    {0x1E5, BRAND_GM, 0, "ECM",  "O2 Sensor Data",             100},
    {0x1E9, BRAND_GM, 0, "ECM",  "Misfire Counters",           200},
    {0x1F1, BRAND_GM, 0, "BCM",  "Vehicle Speed",               20},
    {0x1F5, BRAND_GM, 0, "IPC",  "Odometer/Trip",              1000},
    {0x1F9, BRAND_GM, 0, "BCM",  "Security/THEFT Status",       500},
    {0x230, BRAND_GM, 0, "BCM",  "Door/Lock Status",            100},
    {0x244, BRAND_GM, 0, "BCM",  "Body Control Module",         100},
    {0x243, BRAND_GM, 0, "EBCM", "ABS/ESP Module",              50},
    {0x24A, BRAND_GM, 0, "SDM",  "SRS/Airbag Module",          500},
    {0x2F1, BRAND_GM, 0, "IPC",  "Cluster Illumination",       200},
    {0x3C7, BRAND_GM, 0, "IPC",  "Instrument Panel Cluster",    50},
    {0x350, BRAND_GM, 0, "HVAC", "HVAC Control Head",          200},
    {0x4C1, BRAND_GM, 0, "ECM",  "Engine Oil Life %",          1000},
    {0x4C9, BRAND_GM, 0, "TPMS", "Tire Pressure Front",        1000},
    {0x4D1, BRAND_GM, 0, "TPMS", "Tire Pressure Rear",         1000},
    {0x640, BRAND_GM, 0, "IOS",  "Radio/Infotainment",         100},
    {0x710, BRAND_GM, 0, "PSCM", "Power Steering",             100},
    {0x740, BRAND_GM, 0, "PDM",  "Power Distribution Module",  200},
    // SWCAN (33.3 kbps) — Seguridad / Confort
    {0x0F8, BRAND_GM, 1, "BCM",  "Immobilizer/Passlock",       500},
    {0x241, BRAND_GM, 1, "BCM",  "TDM Request (BCM→TDM)",        0},
    {0x621, BRAND_GM, 1, "TDM",  "TDM Presence/Wake-up",       200},
    {0x641, BRAND_GM, 1, "TDM",  "TDM Response (TDM→BCM)",       0},
    {0x1F1, BRAND_GM, 1, "BCM",  "SWCAN Security Light",       500},
};
static const uint8_t GM_CAN_ID_COUNT = sizeof(GM_CAN_IDS) / sizeof(GM_CAN_IDS[0]);

// ── FORD ───────────────────────────────────────────────────────────────────
static const KnownCANID FORD_CAN_IDS[] PROGMEM = {
    // HS-CAN (500 kbps)
    {0x080, BRAND_FORD, 0, "PCM",  "Engine RPM",                10},
    {0x081, BRAND_FORD, 0, "PCM",  "Throttle/Pedal",            10},
    {0x090, BRAND_FORD, 0, "PCM",  "Vehicle Speed",             20},
    {0x091, BRAND_FORD, 0, "PCM",  "Coolant/Oil Temp",         500},
    {0x0A0, BRAND_FORD, 0, "PCM",  "Fuel Level/Status",        1000},
    {0x0B0, BRAND_FORD, 0, "ABS",  "Wheel Speeds",              20},
    {0x0B5, BRAND_FORD, 0, "ABS",  "Brake Pedal/Pressure",      20},
    {0x164, BRAND_FORD, 0, "PCM",  "Engine Torque Actual",      10},
    {0x167, BRAND_FORD, 0, "PCM",  "Trans Gear/Shift",          50},
    {0x176, BRAND_FORD, 0, "PCM",  "Engine RPM (Alternate)",    10},
    {0x201, BRAND_FORD, 0, "BCM",  "Door/Trunk/Hood Status",   100},
    {0x202, BRAND_FORD, 0, "BCM",  "Lock/Unlock Command",        0},
    {0x215, BRAND_FORD, 0, "BCM",  "Exterior Lights Status",   100},
    {0x3B3, BRAND_FORD, 0, "IPC",  "Odometer/Trip Computer",  1000},
    {0x3D0, BRAND_FORD, 0, "ACM",  "Airbag/SRS Status",        500},
    {0x420, BRAND_FORD, 0, "APIM", "SYNC Infotainment",        100},
    // MS-CAN (125 kbps) — Confort
    {0x3B0, BRAND_FORD, 1, "BCM",  "Climate Control Status",   200},
    {0x3C0, BRAND_FORD, 1, "PATS", "Passive Anti-Theft System",500},
    {0x3E0, BRAND_FORD, 1, "BCM",  "Power Windows/Mirrors",    100},
    {0x400, BRAND_FORD, 1, "DDM",  "Driver Door Module",       100},
    {0x410, BRAND_FORD, 1, "PDM",  "Passenger Door Module",    100},
};
static const uint8_t FORD_CAN_ID_COUNT = sizeof(FORD_CAN_IDS) / sizeof(FORD_CAN_IDS[0]);

// ── TOYOTA / LEXUS ─────────────────────────────────────────────────────────
static const KnownCANID TOYOTA_CAN_IDS[] PROGMEM = {
    {0x020, BRAND_TOYOTA, 0, "ECU",  "Steering Angle",           10},
    {0x024, BRAND_TOYOTA, 0, "ECU",  "Steering Torque",          10},
    {0x025, BRAND_TOYOTA, 0, "ECU",  "Speed/RPM Primary",        10},
    {0x0AA, BRAND_TOYOTA, 0, "ECU",  "Wheel Speed FL/FR",        20},
    {0x0B0, BRAND_TOYOTA, 0, "ECU",  "Wheel Speed RL/RR",        20},
    {0x0B4, BRAND_TOYOTA, 0, "ECU",  "Brake Pressure/Status",    20},
    {0x0D1, BRAND_TOYOTA, 0, "ECU",  "Accelerator Pedal",        20},
    {0x0D3, BRAND_TOYOTA, 0, "ECU",  "Brake Pedal Position",     20},
    {0x120, BRAND_TOYOTA, 0, "ECU",  "Engine RPM",               20},
    {0x127, BRAND_TOYOTA, 0, "ECU",  "Vehicle Speed (Cluster)",  20},
    {0x1C4, BRAND_TOYOTA, 0, "ECU",  "Engine Coolant Temp",     500},
    {0x1D0, BRAND_TOYOTA, 0, "HV",   "Hybrid Battery SOC",      200},
    {0x224, BRAND_TOYOTA, 0, "ECU",  "Throttle Position",        20},
    {0x2C1, BRAND_TOYOTA, 0, "BCM",  "Door/Lock Status",        100},
    {0x2C4, BRAND_TOYOTA, 0, "BCM",  "Light/Turn Signal",       100},
    {0x3B0, BRAND_TOYOTA, 0, "A/C",  "HVAC Climate Status",     500},
    {0x3B7, BRAND_TOYOTA, 0, "ECU",  "Fuel Level Sensor",      1000},
    {0x3CB, BRAND_TOYOTA, 0, "ECU",  "Oil Temp/Pressure",      1000},
    {0x620, BRAND_TOYOTA, 0, "IMMO", "Immobilizer Challenge",      0},
    {0x621, BRAND_TOYOTA, 0, "IMMO", "Immobilizer Response",       0},
    {0x750, BRAND_TOYOTA, 0, "DIAG", "Gateway Module",            0},
};
static const uint8_t TOYOTA_CAN_ID_COUNT = sizeof(TOYOTA_CAN_IDS) / sizeof(TOYOTA_CAN_IDS[0]);

// ── HONDA / ACURA ──────────────────────────────────────────────────────────
static const KnownCANID HONDA_CAN_IDS[] PROGMEM = {
    {0x13C, BRAND_HONDA, 0, "ECU",  "Engine RPM/Status",         20},
    {0x158, BRAND_HONDA, 0, "ECU",  "Vehicle Speed",             20},
    {0x17C, BRAND_HONDA, 0, "ECU",  "Throttle Position",         20},
    {0x191, BRAND_HONDA, 0, "ECU",  "Coolant Temp/IAT",         500},
    {0x1A4, BRAND_HONDA, 0, "VSA",  "Wheel Speed FL/FR",         20},
    {0x1A6, BRAND_HONDA, 0, "VSA",  "Wheel Speed RL/RR",         20},
    {0x1B0, BRAND_HONDA, 0, "VSA",  "Brake Pressure",            20},
    {0x1BE, BRAND_HONDA, 0, "EPS",  "Steering Angle",            10},
    {0x1D0, BRAND_HONDA, 0, "ECU",  "Gear Position/Trans",       50},
    {0x294, BRAND_HONDA, 0, "ECU",  "Fuel Level/Economy",      1000},
    {0x305, BRAND_HONDA, 0, "BCM",  "Door/Trunk Status",        100},
    {0x324, BRAND_HONDA, 0, "BCM",  "Lock/Unlock Status",       100},
    {0x33A, BRAND_HONDA, 0, "BCM",  "Exterior Lights",          100},
    {0x39F, BRAND_HONDA, 0, "IPC",  "Odometer",                1000},
    {0x405, BRAND_HONDA, 0, "SRS",  "Airbag Status",            500},
    {0x432, BRAND_HONDA, 0, "IMMO", "Immobilizer (HISS)",         0},
    {0x44D, BRAND_HONDA, 0, "A/C",  "Climate Control",          200},
};
static const uint8_t HONDA_CAN_ID_COUNT = sizeof(HONDA_CAN_IDS) / sizeof(HONDA_CAN_IDS[0]);

// ── SUZUKI ─────────────────────────────────────────────────────────────────
// ★ ESPECIALMENTE RELEVANTE para nuestro proyecto TDM
static const KnownCANID SUZUKI_CAN_IDS[] PROGMEM = {
    // HS-CAN (500 kbps)
    {0x110, BRAND_SUZUKI, 0, "ECM",  "Engine RPM/Load",           20},
    {0x118, BRAND_SUZUKI, 0, "ECM",  "Throttle Position",         20},
    {0x120, BRAND_SUZUKI, 0, "ECM",  "Coolant Temp/IAT",         500},
    {0x128, BRAND_SUZUKI, 0, "ECM",  "Vehicle Speed",             20},
    {0x130, BRAND_SUZUKI, 0, "ECM",  "Fuel System Status",       500},
    {0x138, BRAND_SUZUKI, 0, "ECM",  "Engine Oil Temp",         1000},
    {0x200, BRAND_SUZUKI, 0, "ABS",  "Wheel Speeds",              20},
    {0x210, BRAND_SUZUKI, 0, "ABS",  "Brake Pedal/ESC Status",    50},
    {0x230, BRAND_SUZUKI, 0, "BCM",  "Door/Key Status",          100},
    {0x238, BRAND_SUZUKI, 0, "BCM",  "Light Control",            100},
    {0x250, BRAND_SUZUKI, 0, "SRS",  "Airbag Module",            500},
    {0x2C0, BRAND_SUZUKI, 0, "IPC",  "Cluster Display Data",     100},
    {0x300, BRAND_SUZUKI, 0, "TCM",  "Transmission Data",         50},
    {0x350, BRAND_SUZUKI, 0, "A/C",  "Climate Control",          200},
    {0x380, BRAND_SUZUKI, 0, "EPS",  "Electric Power Steering",   20},
    // SWCAN (33.3 kbps) — Seguridad / IMMO / TDM
    // ★ Suzuki usa protocolo similar a GM para variantes norteamericanas/canadienses
    {0x0F8, BRAND_SUZUKI, 1, "BCM",  "Immobilizer/Passlock",     500},
    {0x1F9, BRAND_SUZUKI, 1, "BCM",  "Security Light Status",    500},
    {0x241, BRAND_SUZUKI, 1, "BCM",  "TDM Request (BCM→TDM)",      0},
    {0x621, BRAND_SUZUKI, 1, "TDM",  "TDM Presence/Wake-up",     200},
    {0x641, BRAND_SUZUKI, 1, "TDM",  "TDM Response (TDM→BCM)",     0},
};
static const uint8_t SUZUKI_CAN_ID_COUNT = sizeof(SUZUKI_CAN_IDS) / sizeof(SUZUKI_CAN_IDS[0]);

// ── CHRYSLER / FCA / STELLANTIS ────────────────────────────────────────────
static const KnownCANID CHRYSLER_CAN_IDS[] PROGMEM = {
    {0x108, BRAND_CHRYSLER, 0, "PCM",  "Engine RPM/Torque",       10},
    {0x10C, BRAND_CHRYSLER, 0, "PCM",  "Throttle Position",       10},
    {0x11C, BRAND_CHRYSLER, 0, "PCM",  "Coolant Temp",           500},
    {0x128, BRAND_CHRYSLER, 0, "PCM",  "Vehicle Speed",           20},
    {0x130, BRAND_CHRYSLER, 0, "PCM",  "Fuel Status/Level",     1000},
    {0x140, BRAND_CHRYSLER, 0, "TCM",  "Trans Gear/Temp",         50},
    {0x1E0, BRAND_CHRYSLER, 0, "ABS",  "Wheel Speeds",            20},
    {0x1F0, BRAND_CHRYSLER, 0, "ABS",  "Brake Pedal",             20},
    {0x210, BRAND_CHRYSLER, 0, "BCM",  "Door/Lock Status",       100},
    {0x250, BRAND_CHRYSLER, 0, "IPC",  "Cluster Data",            50},
    {0x292, BRAND_CHRYSLER, 0, "SKIM", "SKIM Immobilizer Req",     0},
    {0x295, BRAND_CHRYSLER, 0, "SKIM", "SKIM Immobilizer Resp",    0},
    {0x2D0, BRAND_CHRYSLER, 0, "SRS",  "Airbag/ORC Module",      500},
    {0x2E0, BRAND_CHRYSLER, 0, "HVAC", "Climate Control",        200},
    {0x320, BRAND_CHRYSLER, 0, "RFH",  "Radio/Uconnect",         100},
    {0x402, BRAND_CHRYSLER, 0, "TPMS", "Tire Pressure",         1000},
};
static const uint8_t CHRYSLER_CAN_ID_COUNT = sizeof(CHRYSLER_CAN_IDS) / sizeof(CHRYSLER_CAN_IDS[0]);

// ── VW / VAG (Audi, Seat, Skoda) ──────────────────────────────────────────
static const KnownCANID VW_CAN_IDS[] PROGMEM = {
    {0x080, BRAND_VW, 0, "ECU",  "Engine RPM",                  10},
    {0x086, BRAND_VW, 0, "ECU",  "Throttle Position",           10},
    {0x0B2, BRAND_VW, 0, "ECU",  "Coolant Temperature",        500},
    {0x0DA, BRAND_VW, 0, "ABS",  "Wheel Speed Front",           20},
    {0x0DD, BRAND_VW, 0, "ABS",  "Wheel Speed Rear",            20},
    {0x0FD, BRAND_VW, 0, "ABS",  "Brake Pedal/Pressure",        20},
    {0x0E2, BRAND_VW, 0, "ECU",  "Vehicle Speed (Gateway)",     20},
    {0x1A0, BRAND_VW, 0, "Gway", "Gateway Status",             100},
    {0x2C0, BRAND_VW, 0, "BCM",  "Door/Lock/Window Status",    100},
    {0x320, BRAND_VW, 0, "IPC",  "Cluster Display Data",        50},
    {0x3B0, BRAND_VW, 0, "IMMO", "Immobilizer (IMMO3/4)",        0},
    {0x3D0, BRAND_VW, 0, "SRS",  "Airbag Module",              500},
    {0x470, BRAND_VW, 0, "MMI",  "Infotainment/MMI",           100},
    {0x520, BRAND_VW, 0, "EPS",  "Electric Power Steering",     20},
    {0x621, BRAND_VW, 0, "A/C",  "Climate Control",            200},
};
static const uint8_t VW_CAN_ID_COUNT = sizeof(VW_CAN_IDS) / sizeof(VW_CAN_IDS[0]);

// ── NISSAN / INFINITI ──────────────────────────────────────────────────────
static const KnownCANID NISSAN_CAN_IDS[] PROGMEM = {
    {0x160, BRAND_NISSAN, 0, "ECM",  "Engine RPM",                20},
    {0x176, BRAND_NISSAN, 0, "ECM",  "Throttle Position",         20},
    {0x180, BRAND_NISSAN, 0, "ECM",  "Coolant Temp",             500},
    {0x1F9, BRAND_NISSAN, 0, "ECM",  "Vehicle Speed",             20},
    {0x215, BRAND_NISSAN, 0, "ABS",  "Wheel Speeds",              20},
    {0x245, BRAND_NISSAN, 0, "ABS",  "Brake/ESC Status",          50},
    {0x280, BRAND_NISSAN, 0, "BCM",  "Door/Lock Status",         100},
    {0x285, BRAND_NISSAN, 0, "BCM",  "Exterior Lights",          100},
    {0x292, BRAND_NISSAN, 0, "NATS", "NATS Immobilizer Req",       0},
    {0x293, BRAND_NISSAN, 0, "NATS", "NATS Immobilizer Resp",      0},
    {0x350, BRAND_NISSAN, 0, "IPC",  "Cluster/Odometer",        1000},
    {0x385, BRAND_NISSAN, 0, "SRS",  "Airbag Module",            500},
    {0x421, BRAND_NISSAN, 0, "A/C",  "Climate Control",          200},
    {0x551, BRAND_NISSAN, 0, "CVT",  "CVT Transmission",          50},
};
static const uint8_t NISSAN_CAN_ID_COUNT = sizeof(NISSAN_CAN_IDS) / sizeof(NISSAN_CAN_IDS[0]);

// ── HYUNDAI / KIA ──────────────────────────────────────────────────────────
static const KnownCANID HYUNDAI_CAN_IDS[] PROGMEM = {
    {0x080, BRAND_HYUNDAI, 0, "ECU",  "Engine RPM/Torque",        10},
    {0x0C0, BRAND_HYUNDAI, 0, "ECU",  "Throttle/Pedal",           10},
    {0x0D0, BRAND_HYUNDAI, 0, "ECU",  "Vehicle Speed",            20},
    {0x130, BRAND_HYUNDAI, 0, "ECU",  "Coolant Temperature",     500},
    {0x1B0, BRAND_HYUNDAI, 0, "ABS",  "Wheel Speeds",             20},
    {0x220, BRAND_HYUNDAI, 0, "BCM",  "Door/Lock/Trunk",         100},
    {0x260, BRAND_HYUNDAI, 0, "BCM",  "Exterior Lights",         100},
    {0x2B0, BRAND_HYUNDAI, 0, "IPC",  "Cluster Data",             50},
    {0x316, BRAND_HYUNDAI, 0, "IMMO", "SmartKey Immobilizer",      0},
    {0x345, BRAND_HYUNDAI, 0, "SRS",  "Airbag Module",           500},
    {0x371, BRAND_HYUNDAI, 0, "A/C",  "Climate Control",         200},
    {0x430, BRAND_HYUNDAI, 0, "MDPS", "Motor-Driven P/S",         20},
    {0x507, BRAND_HYUNDAI, 0, "AVN",  "Head Unit/NAV",           100},
    {0x545, BRAND_HYUNDAI, 0, "TPMS", "Tire Pressure",          1000},
};
static const uint8_t HYUNDAI_CAN_ID_COUNT = sizeof(HYUNDAI_CAN_IDS) / sizeof(HYUNDAI_CAN_IDS[0]);

// ═══════════════════════════════════════════════════════════════════════════
//  SECCIÓN C: UDS Diagnostic IDs (DIDs) — Estándar + Propietarios
// ═══════════════════════════════════════════════════════════════════════════
struct UDSDIDEntry {
    uint16_t did;
    const char* name;
    const char* desc;
    uint8_t  expectedLen;  // Longitud esperada de respuesta (0=variable)
};

// DIDs ISO 14229 estándar (aplican a TODAS las marcas)
static const UDSDIDEntry UDS_STANDARD_DIDS[] PROGMEM = {
    // Identification
    {0xF180, "Boot SW ID",        "Boot Software Identification",         0},
    {0xF186, "Active Session",    "Active Diagnostic Session",            1},
    {0xF187, "Part Number",       "Vehicle Manufacturer Spare Part Number",0},
    {0xF188, "SW Version",        "Vehicle Manufacturer ECU Software Number",0},
    {0xF189, "SW Version Date",   "Vehicle Manufacturer ECU Software Version Number",0},
    {0xF18A, "Supplier ID",       "System Supplier Identifier",           0},
    {0xF18B, "Manuf Date",        "ECU Manufacturing Date",               4},
    {0xF18C, "Serial Number",     "ECU Serial Number",                    0},
    {0xF190, "VIN",               "Vehicle Identification Number",       17},
    {0xF191, "HW Version",        "Vehicle Manufacturer ECU Hardware Number",0},
    {0xF192, "HW Supplier",       "System Supplier ECU Hardware Number",  0},
    {0xF193, "HW Version Num",    "System Supplier ECU Hardware Version", 0},
    {0xF194, "SW Supplier",       "System Supplier ECU Software Number",  0},
    {0xF195, "SW Version Num",    "System Supplier ECU Software Version", 0},
    {0xF197, "System Name",       "System Name or Engine Type",           0},
    {0xF199, "Program Date",      "Programming Date",                     4},
    {0xF19E, "ASAM/ODX File",     "ASAM/ODX File Identifier",            0},
    // Security
    {0xF100, "Diagnostic Info",   "Module Diagnostic Information",        0},
    {0xF110, "ECU Config",        "ECU Configuration/Variant",            0},
};
static const uint8_t UDS_STD_DID_COUNT = sizeof(UDS_STANDARD_DIDS) / sizeof(UDS_STANDARD_DIDS[0]);

// DIDs propietarios GM
static const UDSDIDEntry GM_DIDS[] PROGMEM = {
    {0x0100, "DTC Info",       "DTC Information (Count/Status)",      0},
    {0x0408, "Passlock Stat",  "Passlock Learning Status",            1},
    {0x040F, "Immo Status",    "Immobilizer Module Status",           1},
    {0x0410, "TDM Key Count",  "TDM Key Count Learned",              1},
    {0x0902, "CalID",          "Calibration Identification",          0},
    {0x0904, "CalVerNum",      "Calibration Verification Numbers",    0},
    {0x1001, "Fuel Corr",      "Fuel Correction Factor",              2},
    {0x1100, "EVAP Status",    "EVAP System Monitor Status",          1},
    {0x2000, "BCM Config",     "BCM Configuration Word",              4},
    {0xDB00, "Key Status",     "Transponder Key Status",              1},
    {0xDB01, "Key Code",       "Learned Key Identification",          0},
    {0xFD01, "ECU Name GM",    "GM ECU Name String",                  0},
    {0xFD09, "Prod Options",   "Production Options (RPO)",            0},
};
static const uint8_t GM_DID_COUNT = sizeof(GM_DIDS) / sizeof(GM_DIDS[0]);

// ═══════════════════════════════════════════════════════════════════════════
//  SECCIÓN D: Protocolos de Seguridad / Inmovilizador por Marca
// ═══════════════════════════════════════════════════════════════════════════
struct SecurityProtocol {
    uint8_t  brand;
    const char* name;          // Nombre del sistema
    const char* busType;       // "HS-CAN", "SWCAN", "K-Line", etc.
    uint32_t requestId;        // CAN ID de request (0 si N/A)
    uint32_t responseId;       // CAN ID de response
    uint32_t presenceId;       // CAN ID de presencia (0 si N/A)
    uint32_t statusId;         // CAN ID de status de seguridad
    uint16_t baudRate;         // Baudrate del bus (en kbps)
    const char* authMethod;    // Método de autenticación
    const char* notes;         // Notas de implementación
};

static const SecurityProtocol SECURITY_PROTOCOLS[] PROGMEM = {
    // GM Passlock / TDM
    {BRAND_GM,       "Passlock II/III",    "SWCAN",  0x241, 0x641, 0x621, 0x1F9, 33,
     "Challenge-Response + Timer 10min",
     "BCM envía 0x241, TDM responde 0x641. Presencia 0x621 cada 200ms. Luz THEFT en 0x1F9"},

    {BRAND_GM,       "PK3/PK3+",          "SWCAN",  0x241, 0x641, 0x621, 0xF8,  33,
     "Transponder 128-bit AES",
     "Requiere transponder en llave. Handshake via 0xF8"},

    // Suzuki (variantes GM)
    {BRAND_SUZUKI,   "TDM Suzuki",        "SWCAN",  0x241, 0x641, 0x621, 0x1F9, 33,
     "Challenge-Response (derivado GM)",
     "★ Protocolo similar a GM Passlock. Variante canadiense puede diferir en byte 4"},

    // Ford PATS
    {BRAND_FORD,     "PATS",              "HS-CAN", 0x7E0, 0x7E8, 0,     0x3C0, 500,
     "Transponder ID + PCM Programming",
     "Passive Anti-Theft via PCM. Necesita 2 llaves para programación"},

    {BRAND_FORD,     "SecuriLock",        "MS-CAN", 0x726, 0x72E, 0,     0x3C0, 125,
     "Challenge-Response PCM",
     "Versión avanzada de PATS con encriptación mejorada"},

    // Toyota/Lexus
    {BRAND_TOYOTA,   "Toyota IMMO",       "HS-CAN", 0x620, 0x621, 0,     0,     500,
     "Transponder + Challenge Seed/Key",
     "ECU 0x620↔0x621. Requiere transponder Texas Instruments 4D/8A/4A"},

    {BRAND_TOYOTA,   "Smart Key",         "HS-CAN", 0x750, 0x758, 0,     0x621, 500,
     "Proximity + Push-button Start",
     "Via Gateway 0x750. Usa UDS $27 Security Access"},

    // Honda HISS
    {BRAND_HONDA,    "HISS",              "HS-CAN", 0x432, 0x433, 0,     0,     500,
     "Honda Ignition Security System",
     "Transponder en llave. ECU verifica vía 0x432/0x433"},

    // Chrysler SKIM/SKIS
    {BRAND_CHRYSLER, "SKIM",              "HS-CAN", 0x292, 0x295, 0,     0,     500,
     "Sentry Key Immobilizer Module",
     "PCM + SKIM + Transponder. Necesita PIN + 2 llaves para programar"},

    // VW IMMO3/4
    {BRAND_VW,       "IMMO3/4",           "HS-CAN", 0x3B0, 0x3B1, 0,     0,     500,
     "Crypto Transponder Megamos/Hitag",
     "Requiere adaptación entre ECU y cluster. Usa UDS $27 + $2E"},

    {BRAND_VW,       "IMMO5 (MQB)",       "HS-CAN", 0x7E0, 0x7E8, 0,     0x3B0, 500,
     "Online Authentication",
     "Verificación online obligatoria. Gateway centralizado"},

    // Nissan NATS
    {BRAND_NISSAN,   "NATS5/6",           "HS-CAN", 0x292, 0x293, 0,     0,     500,
     "Nissan Anti-Theft System",
     "BCM verifica transponder. PIN de 4 dígitos para programación"},

    // Hyundai/Kia SmartKey
    {BRAND_HYUNDAI,  "SmartKey",          "HS-CAN", 0x316, 0x317, 0,     0,     500,
     "Proximity Smart Key",
     "SMK module. Usa UDS $27 con PIN de 6 dígitos o OEM tool"},
};
static const uint8_t SECURITY_PROTOCOL_COUNT = sizeof(SECURITY_PROTOCOLS) / sizeof(SECURITY_PROTOCOLS[0]);

// ═══════════════════════════════════════════════════════════════════════════
//  SECCIÓN E: ECU Addresses por Marca (UDS Tx/Rx)
// ═══════════════════════════════════════════════════════════════════════════
struct BrandECUAddr {
    uint8_t  brand;
    uint32_t txId;
    uint32_t rxId;
    const char* name;
    const char* module;    // Módulo funcional
};

static const BrandECUAddr BRAND_ECU_ADDRS[] PROGMEM = {
    // ── GM ──
    {BRAND_GM, 0x7E0, 0x7E8, "ECM",    "Engine Control Module"},
    {BRAND_GM, 0x7E1, 0x7E9, "TCM",    "Transmission Control Module"},
    {BRAND_GM, 0x7E2, 0x7EA, "HPCM",   "Hybrid Powertrain Control"},
    {BRAND_GM, 0x241, 0x641, "BCM",    "Body Control Module (SWCAN)"},
    {BRAND_GM, 0x243, 0x643, "EBCM",   "Electronic Brake Control"},
    {BRAND_GM, 0x244, 0x644, "BCM2",   "Body Control Module 2"},
    {BRAND_GM, 0x24A, 0x64A, "SDM",    "Sensing Diagnostic Module (SRS)"},
    {BRAND_GM, 0x350, 0x750, "HVAC",   "HVAC Control Module"},
    {BRAND_GM, 0x3C7, 0x7C7, "IPC",    "Instrument Panel Cluster"},
    {BRAND_GM, 0x740, 0x748, "PDM",    "Power Distribution Module"},
    {BRAND_GM, 0x750, 0x758, "PSCM",   "Power Steering Control"},
    // ── Ford ──
    {BRAND_FORD, 0x7E0, 0x7E8, "PCM",    "Powertrain Control Module"},
    {BRAND_FORD, 0x7E1, 0x7E9, "TCM",    "Transmission Control Module"},
    {BRAND_FORD, 0x726, 0x72E, "BCM",    "Body Control Module"},
    {BRAND_FORD, 0x720, 0x728, "ABS",    "Anti-Lock Brake System"},
    {BRAND_FORD, 0x727, 0x72F, "ACM",    "Airbag Control Module"},
    {BRAND_FORD, 0x760, 0x768, "APIM",   "Accessory Protocol Interface"},
    {BRAND_FORD, 0x764, 0x76C, "IPC",    "Instrument Panel Cluster"},
    {BRAND_FORD, 0x7A0, 0x7A8, "PATS",   "Passive Anti-Theft System"},
    // ── Toyota ──
    {BRAND_TOYOTA, 0x7E0, 0x7E8, "ECU",   "Engine Control Unit"},
    {BRAND_TOYOTA, 0x7E1, 0x7E9, "AT",    "Auto Transmission ECU"},
    {BRAND_TOYOTA, 0x7E2, 0x7EA, "HV",    "Hybrid Vehicle ECU"},
    {BRAND_TOYOTA, 0x750, 0x758, "CGW",   "Central Gateway"},
    {BRAND_TOYOTA, 0x7C0, 0x7C8, "BCM",   "Body Control Module"},
    {BRAND_TOYOTA, 0x7B0, 0x7B8, "SRS",   "Airbag ECU"},
    {BRAND_TOYOTA, 0x7C4, 0x7CC, "A/C",   "Air Conditioning ECU"},
    // ── Honda ──
    {BRAND_HONDA, 0x7E0, 0x7E8, "ECU/PCM", "Engine/Powertrain"},
    {BRAND_HONDA, 0x7E1, 0x7E9, "AT",      "Auto Transmission"},
    {BRAND_HONDA, 0x7E2, 0x7EA, "VSA",     "Vehicle Stability Assist"},
    {BRAND_HONDA, 0x7D0, 0x7D8, "BCM",     "Body Control Module"},
    {BRAND_HONDA, 0x7D1, 0x7D9, "SRS",     "Airbag Module"},
    {BRAND_HONDA, 0x7D2, 0x7DA, "EPS",     "Electric Power Steering"},
    // ── Suzuki ──
    {BRAND_SUZUKI, 0x7E0, 0x7E8, "ECM",   "Engine Control Module"},
    {BRAND_SUZUKI, 0x7E1, 0x7E9, "TCM",   "Transmission Control"},
    {BRAND_SUZUKI, 0x7D0, 0x7D8, "BCM",   "Body Control Module"},
    {BRAND_SUZUKI, 0x7D1, 0x7D9, "ABS",   "ABS Module"},
    {BRAND_SUZUKI, 0x7D2, 0x7DA, "SRS",   "Airbag Module"},
    {BRAND_SUZUKI, 0x7D3, 0x7DB, "EPS",   "Power Steering"},
    // ── Chrysler ──
    {BRAND_CHRYSLER, 0x7E0, 0x7E8, "PCM",   "Powertrain Control"},
    {BRAND_CHRYSLER, 0x7E1, 0x7E9, "TCM",   "Transmission Control"},
    {BRAND_CHRYSLER, 0x7E2, 0x7EA, "BCM",   "Body Control Module"},
    {BRAND_CHRYSLER, 0x760, 0x768, "ABS",   "Anti-Lock Brake"},
    {BRAND_CHRYSLER, 0x744, 0x74C, "SKIM",  "Sentry Key Module"},
    {BRAND_CHRYSLER, 0x7C0, 0x7C8, "IPC",   "Instrument Cluster"},
    // ── VW/VAG ──
    {BRAND_VW, 0x7E0, 0x7E8, "ECU",   "Engine Control Unit"},
    {BRAND_VW, 0x7E1, 0x7E9, "TCU",   "Transmission Control"},
    {BRAND_VW, 0x7E5, 0x7ED, "BCM",   "Body Control Module"},
    {BRAND_VW, 0x710, 0x77A, "Gate",  "Gateway (Central)"},
    {BRAND_VW, 0x714, 0x77E, "IPC",   "Instrument Cluster"},
    {BRAND_VW, 0x745, 0x7AD, "SRS",   "Airbag Module"},
    // ── Nissan ──
    {BRAND_NISSAN, 0x7E0, 0x7E8, "ECM",   "Engine Control Module"},
    {BRAND_NISSAN, 0x7E1, 0x7E9, "TCM",   "Transmission Control"},
    {BRAND_NISSAN, 0x7E2, 0x7EA, "BCM",   "Body Control Module"},
    {BRAND_NISSAN, 0x745, 0x74D, "ABS",   "Anti-Lock Brake"},
    {BRAND_NISSAN, 0x743, 0x74B, "SRS",   "Airbag Module"},
    // ── Hyundai/Kia ──
    {BRAND_HYUNDAI, 0x7E0, 0x7E8, "ECU",   "Engine Control Module"},
    {BRAND_HYUNDAI, 0x7E1, 0x7E9, "TCM",   "Transmission Control"},
    {BRAND_HYUNDAI, 0x7A0, 0x7A8, "BCM",   "Body Control Module"},
    {BRAND_HYUNDAI, 0x7D1, 0x7D9, "ABS",   "Anti-Lock Brake"},
    {BRAND_HYUNDAI, 0x7D4, 0x7DC, "SRS",   "Airbag Module"},
    {BRAND_HYUNDAI, 0x7D5, 0x7DD, "MDPS",  "Motor-Driven P/S"},
};
static const uint8_t BRAND_ECU_ADDR_COUNT = sizeof(BRAND_ECU_ADDRS) / sizeof(BRAND_ECU_ADDRS[0]);

// ═══════════════════════════════════════════════════════════════════════════
//  SECCIÓN F: Firmas de Plataforma Multi-Marca
// ═══════════════════════════════════════════════════════════════════════════
struct PlatformSig {
    uint8_t     brand;
    const char* platform;
    const char* models;       // Modelos conocidos (comma-separated)
    uint32_t    signatureIDs[8];  // IDs clave para identificar
    uint8_t     sigCount;
    uint16_t    yearMin;
    uint16_t    yearMax;
};

static const PlatformSig PLATFORM_SIGNATURES[] PROGMEM = {
    // ── GM ──
    {BRAND_GM, "Global B",     "Silverado,Tahoe,Suburban,Sierra",
     {0x7E0,0x7E1,0x244,0x3C7,0x640,0x241,0x24A,0}, 7, 2014, 2025},
    {BRAND_GM, "Global Alpha", "Camaro,ATS,CT4,CT5,CTS",
     {0x7E0,0x244,0x243,0x241,0x640,0,0,0}, 5, 2013, 2025},
    {BRAND_GM, "P2XX",         "Equinox,Terrain",
     {0x7E0,0x244,0x350,0x241,0,0,0,0}, 4, 2018, 2025},
    {BRAND_GM, "D2XX",         "Cruze,Volt,Trax",
     {0x7E0,0x244,0x7E1,0x350,0,0,0,0}, 4, 2016, 2022},
    {BRAND_GM, "C1XX",         "Traverse,Acadia,Enclave,XT5",
     {0x7E0,0x7E1,0x244,0x640,0x241,0x24A,0,0}, 6, 2017, 2025},

    // ── Ford ──
    {BRAND_FORD, "CD6",        "Explorer,Aviator",
     {0x7E0,0x726,0x164,0x420,0x3D0,0,0,0}, 5, 2020, 2025},
    {BRAND_FORD, "P702",       "F-150 (14th gen)",
     {0x7E0,0x726,0x080,0x090,0x420,0x764,0,0}, 6, 2021, 2025},
    {BRAND_FORD, "C2/CD4",     "Escape,Bronco Sport,Maverick",
     {0x7E0,0x726,0x420,0x080,0x090,0,0,0}, 5, 2020, 2025},
    {BRAND_FORD, "CD3/S197",   "Fusion,Mustang (5th)",
     {0x7E0,0x726,0x3B3,0x164,0,0,0,0}, 4, 2005, 2020},

    // ── Toyota ──
    {BRAND_TOYOTA, "TNGA-K",   "Camry,RAV4,Highlander,Corolla Cross",
     {0x7E0,0x750,0x025,0x0AA,0x120,0x2C1,0,0}, 6, 2018, 2025},
    {BRAND_TOYOTA, "TNGA-C",   "Corolla,C-HR,Prius",
     {0x7E0,0x025,0x0AA,0x120,0x2C1,0,0,0}, 5, 2019, 2025},
    {BRAND_TOYOTA, "TNGA-L",   "Lexus LS,LC",
     {0x7E0,0x750,0x025,0x0AA,0x1D0,0,0,0}, 5, 2018, 2025},

    // ── Honda ──
    {BRAND_HONDA, "Honda Sensing", "Civic,Accord,CR-V,HR-V (10th+)",
     {0x7E0,0x13C,0x158,0x17C,0x1A4,0x1BE,0,0}, 6, 2016, 2025},
    {BRAND_HONDA, "Honda Legacy", "Civic,Accord,CR-V (older)",
     {0x7E0,0x13C,0x158,0x17C,0x305,0,0,0}, 5, 2006, 2015},

    // ── Suzuki ──
    {BRAND_SUZUKI, "Suzuki Global", "Swift,Vitara,S-Cross,Jimny",
     {0x7E0,0x110,0x128,0x200,0x230,0x250,0,0}, 6, 2015, 2025},
    {BRAND_SUZUKI, "Suzuki GM",    "Grand Vitara,SX4,Kizashi,XL7",
     {0x7E0,0x241,0x641,0x621,0x1F9,0x0F8,0,0}, 6, 2006, 2018},

    // ── Chrysler/FCA ──
    {BRAND_CHRYSLER, "CUSW",   "Wrangler JL,Gladiator",
     {0x7E0,0x108,0x128,0x292,0x2D0,0x320,0,0}, 6, 2018, 2025},
    {BRAND_CHRYSLER, "STLA Medium", "Charger,300,Durango",
     {0x7E0,0x108,0x128,0x292,0x210,0x250,0,0}, 6, 2011, 2025},

    // ── VW/VAG ──
    {BRAND_VW, "MQB",         "Golf,Tiguan,Passat,A3,Q3",
     {0x7E0,0x710,0x080,0x0DA,0x1A0,0x2C0,0,0}, 6, 2012, 2025},
    {BRAND_VW, "MLB-Evo",     "A4,A6,Q5,Q7,Touareg",
     {0x7E0,0x710,0x080,0x0DA,0x1A0,0x470,0,0}, 6, 2016, 2025},

    // ── Nissan ──
    {BRAND_NISSAN, "CMF-C/D",  "Rogue,Altima,Sentra,Kicks",
     {0x7E0,0x160,0x1F9,0x215,0x280,0x551,0,0}, 6, 2018, 2025},
    {BRAND_NISSAN, "F-Alpha",  "Frontier,Titan,Pathfinder",
     {0x7E0,0x160,0x1F9,0x215,0x280,0,0,0}, 5, 2005, 2025},

    // ── Hyundai/Kia ──
    {BRAND_HYUNDAI, "N3",      "Tucson,Sportage,Santa Fe,Sorento",
     {0x7E0,0x080,0x0D0,0x1B0,0x220,0x316,0,0}, 6, 2021, 2025},
    {BRAND_HYUNDAI, "K3",      "Elantra,Forte,Seltos",
     {0x7E0,0x080,0x0D0,0x1B0,0x220,0,0,0}, 5, 2019, 2025},
};
static const uint8_t PLATFORM_SIG_COUNT = sizeof(PLATFORM_SIGNATURES) / sizeof(PLATFORM_SIGNATURES[0]);

// ═══════════════════════════════════════════════════════════════════════════
//  SECCIÓN G: OBD-II PIDs de Consulta Activa — Referencia completa
// ═══════════════════════════════════════════════════════════════════════════
struct OBDPIDRef {
    uint8_t     service;     // 01=current, 02=freeze, 09=vehicle info
    uint8_t     pid;
    const char* name;
    const char* formula;     // Fórmula de decodificación
    const char* unit;
    float       minVal;
    float       maxVal;
    uint8_t     dataBytes;   // Bytes de datos en respuesta
};

static const OBDPIDRef OBD_PID_REFERENCE[] PROGMEM = {
    // Service 01 — Current Data
    {0x01, 0x00, "PIDs Supported [01-20]",     "Bitmask",             "",       0,     0,      4},
    {0x01, 0x01, "Monitor Status (MIL)",        "Bit-encoded",        "",       0,     0,      4},
    {0x01, 0x03, "Fuel System Status",          "Bit-encoded",        "",       0,     0,      2},
    {0x01, 0x04, "Engine Load",                 "A*100/255",          "%",      0,   100,      1},
    {0x01, 0x05, "Coolant Temperature",         "A-40",               "°C",   -40,   215,      1},
    {0x01, 0x06, "STFT Bank 1",                 "(A-128)*100/128",    "%",    -100,  99.2f,    1},
    {0x01, 0x07, "LTFT Bank 1",                 "(A-128)*100/128",    "%",    -100,  99.2f,    1},
    {0x01, 0x08, "STFT Bank 2",                 "(A-128)*100/128",    "%",    -100,  99.2f,    1},
    {0x01, 0x09, "LTFT Bank 2",                 "(A-128)*100/128",    "%",    -100,  99.2f,    1},
    {0x01, 0x0A, "Fuel Pressure",               "A*3",                "kPa",    0,   765,      1},
    {0x01, 0x0B, "Intake MAP",                  "A",                  "kPa",    0,   255,      1},
    {0x01, 0x0C, "Engine RPM",                  "(A*256+B)/4",        "rpm",    0,  16383.75f, 2},
    {0x01, 0x0D, "Vehicle Speed",               "A",                  "km/h",   0,   255,      1},
    {0x01, 0x0E, "Timing Advance",              "A/2 - 64",           "°",    -64,  63.5f,     1},
    {0x01, 0x0F, "Intake Air Temp",             "A-40",               "°C",   -40,   215,      1},
    {0x01, 0x10, "MAF Rate",                    "(A*256+B)/100",      "g/s",    0,   655.35f,  2},
    {0x01, 0x11, "Throttle Position",           "A*100/255",          "%",      0,   100,      1},
    {0x01, 0x14, "O2 B1S1 Voltage",             "A/200",              "V",      0,   1.275f,   2},
    {0x01, 0x1C, "OBD Standard",                "Enum",               "",       0,     0,      1},
    {0x01, 0x1F, "Run Time Since Start",        "A*256+B",            "sec",    0, 65535,      2},
    {0x01, 0x20, "PIDs Supported [21-40]",      "Bitmask",            "",       0,     0,      4},
    {0x01, 0x21, "Distance w/ MIL",             "A*256+B",            "km",     0, 65535,      2},
    {0x01, 0x2F, "Fuel Tank Level",             "A*100/255",          "%",      0,   100,      1},
    {0x01, 0x31, "Distance Since Clear",        "A*256+B",            "km",     0, 65535,      2},
    {0x01, 0x33, "Barometric Pressure",         "A",                  "kPa",    0,   255,      1},
    {0x01, 0x40, "PIDs Supported [41-60]",      "Bitmask",            "",       0,     0,      4},
    {0x01, 0x42, "Control Module Voltage",      "(A*256+B)/1000",     "V",      0,  65.535f,   2},
    {0x01, 0x43, "Absolute Load Value",         "(A*256+B)*100/255",  "%",      0, 25700,      2},
    {0x01, 0x45, "Relative Throttle Position",  "A*100/255",          "%",      0,   100,      1},
    {0x01, 0x46, "Ambient Air Temp",            "A-40",               "°C",   -40,   215,      1},
    {0x01, 0x49, "Accelerator Pedal D",         "A*100/255",          "%",      0,   100,      1},
    {0x01, 0x4A, "Accelerator Pedal E",         "A*100/255",          "%",      0,   100,      1},
    {0x01, 0x51, "Fuel Type",                   "Enum",               "",       0,     0,      1},
    {0x01, 0x5C, "Engine Oil Temp",             "A-40",               "°C",   -40,   210,      1},
    {0x01, 0x5E, "Engine Fuel Rate",            "(A*256+B)/20",       "L/h",    0,  3212.75f,  2},
    {0x01, 0x60, "PIDs Supported [61-80]",      "Bitmask",            "",       0,     0,      4},
    {0x01, 0x67, "Engine Coolant Temp2",        "A-40",               "°C",   -40,   215,      1},
    // Service 09 — Vehicle Information
    {0x09, 0x02, "VIN",                         "ASCII 17 chars",     "",       0,     0,      0},
    {0x09, 0x04, "Calibration ID",              "ASCII",              "",       0,     0,      0},
    {0x09, 0x06, "Calibration Verif Number",    "Hex",                "",       0,     0,      0},
    {0x09, 0x0A, "ECU Name",                    "ASCII",              "",       0,     0,      0},
};
static const uint8_t OBD_PID_REF_COUNT = sizeof(OBD_PID_REFERENCE) / sizeof(OBD_PID_REFERENCE[0]);

// ═══════════════════════════════════════════════════════════════════════════
//  SECCIÓN H: Clase de Consulta — Motor de Búsqueda
// ═══════════════════════════════════════════════════════════════════════════
class CANDatabase {
public:
    // Buscar un CAN ID en todas las marcas, retorna primera coincidencia
    static const KnownCANID* lookupID(uint32_t canId, uint8_t bus = 0xFF) {
        // Buscar en cada base de marca
        const KnownCANID* tables[] = {
            GM_CAN_IDS, FORD_CAN_IDS, TOYOTA_CAN_IDS, HONDA_CAN_IDS,
            SUZUKI_CAN_IDS, CHRYSLER_CAN_IDS, VW_CAN_IDS, NISSAN_CAN_IDS,
            HYUNDAI_CAN_IDS
        };
        const uint8_t counts[] = {
            GM_CAN_ID_COUNT, FORD_CAN_ID_COUNT, TOYOTA_CAN_ID_COUNT,
            HONDA_CAN_ID_COUNT, SUZUKI_CAN_ID_COUNT, CHRYSLER_CAN_ID_COUNT,
            VW_CAN_ID_COUNT, NISSAN_CAN_ID_COUNT, HYUNDAI_CAN_ID_COUNT
        };
        for (uint8_t t = 0; t < 9; t++) {
            for (uint8_t i = 0; i < counts[t]; i++) {
                if (tables[t][i].id == canId) {
                    if (bus == 0xFF || tables[t][i].bus == bus || tables[t][i].bus == 2)
                        return &tables[t][i];
                }
            }
        }
        return nullptr;
    }

    // Buscar un CAN ID solo en una marca específica
    static const KnownCANID* lookupIDBrand(uint32_t canId, VehicleBrand brand, uint8_t bus = 0xFF) {
        const KnownCANID* table = nullptr;
        uint8_t count = 0;
        switch (brand) {
            case BRAND_GM:       table = GM_CAN_IDS;       count = GM_CAN_ID_COUNT;       break;
            case BRAND_FORD:     table = FORD_CAN_IDS;     count = FORD_CAN_ID_COUNT;     break;
            case BRAND_TOYOTA:   table = TOYOTA_CAN_IDS;   count = TOYOTA_CAN_ID_COUNT;   break;
            case BRAND_HONDA:    table = HONDA_CAN_IDS;    count = HONDA_CAN_ID_COUNT;    break;
            case BRAND_SUZUKI:   table = SUZUKI_CAN_IDS;   count = SUZUKI_CAN_ID_COUNT;   break;
            case BRAND_CHRYSLER: table = CHRYSLER_CAN_IDS; count = CHRYSLER_CAN_ID_COUNT; break;
            case BRAND_VW:       table = VW_CAN_IDS;       count = VW_CAN_ID_COUNT;       break;
            case BRAND_NISSAN:   table = NISSAN_CAN_IDS;   count = NISSAN_CAN_ID_COUNT;   break;
            case BRAND_HYUNDAI:  table = HYUNDAI_CAN_IDS;  count = HYUNDAI_CAN_ID_COUNT;  break;
            default: return nullptr;
        }
        if (!table) return nullptr;
        for (uint8_t i = 0; i < count; i++) {
            if (table[i].id == canId && (bus == 0xFF || table[i].bus == bus || table[i].bus == 2))
                return &table[i];
        }
        return nullptr;
    }

    // Buscar ECU por dirección UDS Tx
    static const BrandECUAddr* lookupECU(uint32_t txId, VehicleBrand brand = BRAND_UNKNOWN) {
        for (uint8_t i = 0; i < BRAND_ECU_ADDR_COUNT; i++) {
            if (BRAND_ECU_ADDRS[i].txId == txId) {
                if (brand == BRAND_UNKNOWN || BRAND_ECU_ADDRS[i].brand == brand)
                    return &BRAND_ECU_ADDRS[i];
            }
        }
        return nullptr;
    }

    // Buscar protocolo de seguridad por marca
    static const SecurityProtocol* lookupSecurity(VehicleBrand brand) {
        for (uint8_t i = 0; i < SECURITY_PROTOCOL_COUNT; i++) {
            if (SECURITY_PROTOCOLS[i].brand == brand)
                return &SECURITY_PROTOCOLS[i];
        }
        return nullptr;
    }

    // Buscar DID UDS estándar
    static const UDSDIDEntry* lookupDID(uint16_t did) {
        for (uint8_t i = 0; i < UDS_STD_DID_COUNT; i++) {
            if (UDS_STANDARD_DIDS[i].did == did) return &UDS_STANDARD_DIDS[i];
        }
        return nullptr;
    }

    // Buscar PID OBD-II
    static const OBDPIDRef* lookupPID(uint8_t service, uint8_t pid) {
        for (uint8_t i = 0; i < OBD_PID_REF_COUNT; i++) {
            if (OBD_PID_REFERENCE[i].service == service && OBD_PID_REFERENCE[i].pid == pid)
                return &OBD_PID_REFERENCE[i];
        }
        return nullptr;
    }

    // ── Identificación de marca por tráfico ───────────────────────────
    // Recibe un array de IDs observados y calcula scores por marca
    struct BrandScore {
        uint8_t brand;
        uint8_t score;        // 0-100
        uint8_t matchedIDs;
        const char* bestPlatform;
    };

    static BrandScore identifyBrand(const uint32_t* observedIDs, uint16_t idCount,
                                      uint8_t bus = 0) {
        BrandScore best = {BRAND_UNKNOWN, 0, 0, "Unknown"};

        for (uint8_t p = 0; p < PLATFORM_SIG_COUNT; p++) {
            const PlatformSig& sig = PLATFORM_SIGNATURES[p];
            uint8_t matched = 0;
            for (uint8_t s = 0; s < sig.sigCount; s++) {
                if (sig.signatureIDs[s] == 0) continue;
                for (uint16_t i = 0; i < idCount; i++) {
                    if (observedIDs[i] == sig.signatureIDs[s]) {
                        matched++;
                        break;
                    }
                }
            }
            if (sig.sigCount == 0) continue;
            uint8_t score = (uint8_t)((uint16_t)matched * 100 / sig.sigCount);
            if (score > best.score || (score == best.score && matched > best.matchedIDs)) {
                best.brand = sig.brand;
                best.score = score;
                best.matchedIDs = matched;
                best.bestPlatform = sig.platform;
            }
        }
        return best;
    }

    // Obtener nombre de marca
    static const char* brandName(VehicleBrand brand) {
        if (brand < BRAND_COUNT) return BRAND_NAMES[brand];
        return "Unknown";
    }

    // Contar IDs conocidos para una marca
    static uint8_t getKnownIDCount(VehicleBrand brand) {
        switch (brand) {
            case BRAND_GM:       return GM_CAN_ID_COUNT;
            case BRAND_FORD:     return FORD_CAN_ID_COUNT;
            case BRAND_TOYOTA:   return TOYOTA_CAN_ID_COUNT;
            case BRAND_HONDA:    return HONDA_CAN_ID_COUNT;
            case BRAND_SUZUKI:   return SUZUKI_CAN_ID_COUNT;
            case BRAND_CHRYSLER: return CHRYSLER_CAN_ID_COUNT;
            case BRAND_VW:       return VW_CAN_ID_COUNT;
            case BRAND_NISSAN:   return NISSAN_CAN_ID_COUNT;
            case BRAND_HYUNDAI:  return HYUNDAI_CAN_ID_COUNT;
            default: return 0;
        }
    }

    // Generar JSON resumen de la base de datos
    static String getSummaryJSON() {
        String j = "{\"candb\":{";
        j += "\"brands\":" + String(BRAND_COUNT);
        j += ",\"platforms\":" + String(PLATFORM_SIG_COUNT);
        j += ",\"security_protocols\":" + String(SECURITY_PROTOCOL_COUNT);
        j += ",\"ecu_addrs\":" + String(BRAND_ECU_ADDR_COUNT);
        j += ",\"obd_pids\":" + String(OBD_PID_REF_COUNT);
        j += ",\"uds_dids\":" + String(UDS_STD_DID_COUNT);
        j += ",\"gm_dids\":" + String(GM_DID_COUNT);
        // Count total CAN IDs across all brands
        uint16_t totalIDs = GM_CAN_ID_COUNT + FORD_CAN_ID_COUNT + TOYOTA_CAN_ID_COUNT +
            HONDA_CAN_ID_COUNT + SUZUKI_CAN_ID_COUNT + CHRYSLER_CAN_ID_COUNT +
            VW_CAN_ID_COUNT + NISSAN_CAN_ID_COUNT + HYUNDAI_CAN_ID_COUNT;
        j += ",\"total_known_ids\":" + String(totalIDs);
        j += "}}";
        return j;
    }
};

#endif
