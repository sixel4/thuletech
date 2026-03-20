/*
 * SuzukiReverseEngineering.h — SISTEMA ULTRA-AVANZADO DE INGENIERÍA INVERSA
 * ThuleTech HackTools v8.0 "INDUSTRIAL GRADE ENGINE"
 *
 * ══════════════════════════════════════════════════════════════════════
 * v8.0 — CONEXIÓN REAL A ISO-TP/UDS via UDSClient (CANHS + SWCAN)
 *         Descubrimiento de módulos, CAN Matrix, Security real,
 *         Key Learning, ECM Pairing, BCM Config, Análisis potente
 * ══════════════════════════════════════════════════════════════════════
 */

#ifndef SUZUKI_REVERSE_ENGINEERING_H
#define SUZUKI_REVERSE_ENGINEERING_H

#include <Arduino.h>
#include "../drivers/SWCAN_Driver.h"
#include "../drivers/CAN_Driver.h"
#include "../diagnostic/SWCANDiagEngine.h"
#include "../core/UDSClient.h"

// Forward declaration — evitar dependencia circular
class SuzukiTDM;

// ═══════════════════════════════════════════════════════════════════════
//  CONSTANTES Y CONFIGURACIÓN
// ═══════════════════════════════════════════════════════════════════════

#define MAX_CAPTURE_FRAMES      10000
#define CAPTURE_CHUNK_SIZE      100
#define ANALYSIS_INTERVAL_MS    500
#define MAX_PATTERNS_DETECTED   200
#define MAX_SEQUENCES_LEARNED   100
#define MAX_CORRELATIONS        500
#define MIN_PATTERN_CONFIDENCE  0.75
#define MAX_DID_RESULTS         1000
#define STATISTICS_WINDOW_MS    60000
#define MAX_UNIQUE_IDS          256
#define ENTROPY_THRESHOLD       6.0
#define MAX_DISCOVERED_MODULES  32
#define MAX_SERVICE_SCAN_SIDS   48
#define MAX_EEPROM_DUMP_SIZE    4096

// ═══════════════════════════════════════════════════════════════════════
//  CAN MATRIX — BASE DE CONOCIMIENTO AUTOMOTRIZ GM/SUZUKI
// ═══════════════════════════════════════════════════════════════════════

// Direcciones ECU estándar GM/Suzuki (Tx → Rx)
struct ECUAddress {
    uint32_t tx_id;
    uint32_t rx_id;
    const char* name;
    const char* description;
    bool is_swcan;      // true = SWCAN 33.3k, false = CANHS 500k
};

// Tabla completa de módulos conocidos GM/Suzuki
static const ECUAddress KNOWN_ECUS[] = {
    // === CANHS 500k ===
    {0x7E0, 0x7E8, "ECM",   "Engine Control Module",           false},
    {0x7E1, 0x7E9, "TCM",   "Transmission Control Module",     false},
    {0x7E2, 0x7EA, "ABS",   "Anti-lock Brake System",          false},
    {0x7E3, 0x7EB, "SRS",   "Supplemental Restraint System",   false},
    {0x7E4, 0x7EC, "EBCM",  "Electronic Brake Control Module", false},
    {0x7E5, 0x7ED, "EPS",   "Electric Power Steering",         false},
    {0x7E6, 0x7EE, "ACM",   "A/C Control Module",              false},
    {0x7E7, 0x7EF, "PCM2",  "Powertrain Control (Secondary)",  false},
    // Direcciones extendidas GM
    {0x241, 0x641, "IC",    "Instrument Cluster",               false},
    {0x244, 0x644, "HVAC",  "Climate Control",                  false},
    // === SWCAN 33.3k (GM Single Wire CAN) ===
    {0x7E0, 0x7E8, "BCM",   "Body Control Module",             true},
    {0x7E1, 0x7E9, "BCM2",  "BCM Extended",                    true},
    {0x7E2, 0x7EA, "IPC",   "Instrument Panel Cluster",        true},
    {0x7E3, 0x7EB, "DIM",   "Driver Information Module",       true},
    {0x7E4, 0x7EC, "RFA",   "Remote Function Actuator",        true},
    {0x7E5, 0x7ED, "DDM",   "Driver Door Module",              true},
    {0x7E6, 0x7EE, "PDM",   "Passenger Door Module",           true},
    {0x7E7, 0x7EF, "RAP",   "Retained Acc Power",              true},
    {0x621, 0x629, "TDM",   "Theft Deterrent Module",          true},
    {0x641, 0x649, "KEYFOB","Key Fob Transponder",             true},
};
static const uint8_t KNOWN_ECU_COUNT = sizeof(KNOWN_ECUS) / sizeof(KNOWN_ECUS[0]);

// ═══════════════════════════════════════════════════════════════════════
//  PROTOCOLO DUAL: UDS (CANHS) + GMLAN (SWCAN)
// ═══════════════════════════════════════════════════════════════════════
// CANHS 500k = UDS estándar ISO 14229 (ECM, TCM, ABS, SRS)
// SWCAN 33.3k = GMLAN (GM-LAN proprietary protocol, Scapy reference)
// DIFERENCIAS CRÍTICAS:
//  - GMLAN ReadDID = SID 0x1A (1-byte DID), UDS ReadDID = SID 0x22 (2-byte DID)
//  - GMLAN WriteDID = SID 0x3B (1-byte DID), UDS WriteDID = SID 0x2E (2-byte DID)
//  - GMLAN 0x10 = InitiateDiagnosticOperation (NO DiagSessionControl!)
//  - GMLAN 0x20 = ReturnToNormalOperation
//  - GMLAN SecurityAccess key = 2 bytes SIEMPRE (XShortField)
//  - GMLAN tiene servicios exclusivos: 0xA2, 0xA5, 0xA9, 0xAA, 0xAE
// ═══════════════════════════════════════════════════════════════════════

enum BusProtocol : uint8_t {
    PROTO_UDS   = 0,   // ISO 14229 standard (CANHS 500k)
    PROTO_GMLAN = 1    // GMLAN proprietary (SWCAN 33.3k)
};

// ═══ GMLAN Service IDs (diferentes de UDS!) ═══
#define GMLAN_SID_CLEAR_DTC              0x04
#define GMLAN_SID_INITIATE_DIAG_OP       0x10  // != UDS DiagSessionControl
#define GMLAN_SID_READ_FAILURE_RECORD    0x12
#define GMLAN_SID_READ_DID_BY_ID         0x1A  // 1-byte DID!
#define GMLAN_SID_RETURN_TO_NORMAL       0x20
#define GMLAN_SID_READ_DID_BY_PID        0x22  // 2-byte PID (≠ UDS ReadDID)
#define GMLAN_SID_READ_MEMORY            0x23
#define GMLAN_SID_SECURITY_ACCESS        0x27
#define GMLAN_SID_DISABLE_NORMAL_COMM    0x28
#define GMLAN_SID_DYNAMICALLY_DEF_MSG    0x2C
#define GMLAN_SID_DEFINE_PID_BY_ADDR     0x2D
#define GMLAN_SID_REQUEST_DOWNLOAD       0x34
#define GMLAN_SID_TRANSFER_DATA          0x36
#define GMLAN_SID_WRITE_DID              0x3B  // != UDS 0x2E
#define GMLAN_SID_TESTER_PRESENT         0x3E
#define GMLAN_SID_REPORT_PROG_STATE      0xA2
#define GMLAN_SID_PROGRAMMING_MODE       0xA5
#define GMLAN_SID_READ_DIAG_INFO         0xA9
#define GMLAN_SID_READ_DATA_BY_PKT_ID    0xAA
#define GMLAN_SID_DEVICE_CONTROL         0xAE

// ═══ GMLAN subfunctions ═══
// InitiateDiagnosticOperation (0x10) subfunctions
#define GMLAN_IDO_DISABLE_ALL_DTCS       0x02
#define GMLAN_IDO_ENABLE_DTCS_DEVCTRL    0x03
#define GMLAN_IDO_WAKEUP_LINKS           0x04

// ProgrammingMode (0xA5) subfunctions
#define GMLAN_PM_REQUEST_PROG            0x01
#define GMLAN_PM_REQUEST_PROG_HIGHSPEED  0x02
#define GMLAN_PM_ENABLE_PROG             0x03

// ReadDiagnosticInformation (0xA9) subfunctions
#define GMLAN_RDI_BY_DTC_NUMBER          0x80
#define GMLAN_RDI_BY_STATUS_MASK         0x81
#define GMLAN_RDI_SEND_ON_CHANGE         0x82

// ReadDataByPacketIdentifier (0xAA) subfunctions
#define GMLAN_RDBPKTI_STOP               0x00
#define GMLAN_RDBPKTI_SEND_ONE           0x01
#define GMLAN_RDBPKTI_SLOW_RATE          0x02
#define GMLAN_RDBPKTI_MEDIUM_RATE        0x03
#define GMLAN_RDBPKTI_FAST_RATE          0x04

// SecurityAccess subfunctions (GMLAN specific)
#define GMLAN_SA_SPS_REQUEST_SEED        0x01
#define GMLAN_SA_SPS_SEND_KEY            0x02
#define GMLAN_SA_DEVCTRL_REQUEST_SEED    0x03
#define GMLAN_SA_DEVCTRL_SEND_KEY        0x04

// GMLAN Programming States (response to 0xA2)
#define GMLAN_PROG_FULLY_PROGRAMMED      0x00
#define GMLAN_PROG_NO_OP_SW_CAL          0x01
#define GMLAN_PROG_OP_SW_NO_CAL          0x02
#define GMLAN_PROG_DEFAULT_CAL           0x03
#define GMLAN_PROG_MEM_FAULT_GENERAL     0x50
#define GMLAN_PROG_MEM_FAULT_RAM         0x51
#define GMLAN_PROG_MEM_FAULT_NVRAM       0x52
#define GMLAN_PROG_MEM_FAULT_BOOT        0x53
#define GMLAN_PROG_MEM_FAULT_FLASH       0x54
#define GMLAN_PROG_MEM_FAULT_EEPROM      0x55

// ═══ GMLAN NRC Codes (adicionales a UDS) ═══
#define GMLAN_NRC_SCHEDULER_FULL              0x81
#define GMLAN_NRC_VOLTAGE_OUT_OF_RANGE        0x83
#define GMLAN_NRC_GENERAL_PROG_FAILURE        0x85
#define GMLAN_NRC_DEVICE_TYPE_ERROR           0x89
#define GMLAN_NRC_READY_FOR_DL_DTC_STORED     0x99
#define GMLAN_NRC_DEVICE_CTRL_LIMITS_EXCEEDED 0xE3

// ECU Addressing Scheme (affects ReadMemory, TransferData field sizes)
#define GMLAN_ADDR_SCHEME_2BYTE 2
#define GMLAN_ADDR_SCHEME_3BYTE 3
#define GMLAN_ADDR_SCHEME_4BYTE 4

// ═══ UDS DIDs (2-byte, para CANHS ISO 14229) ═══
struct KnownDID {
    uint16_t did;
    const char* name;
    const char* format;   // "ascii", "hex", "uint16", "uint32", "bcd_date"
    uint8_t expected_len; // 0 = variable
};

static const KnownDID KNOWN_DIDS[] = {
    {0xF180, "Boot SW ID",              "ascii",    0},
    {0xF187, "Vehicle Model",           "ascii",    0},
    {0xF188, "Vehicle Mfg ECU SW Num",  "ascii",    0},
    {0xF18A, "System Supplier ID",      "ascii",    0},
    {0xF18B, "ECU Mfg Date",            "bcd_date", 4},
    {0xF18C, "ECU Serial Number",       "ascii",    0},
    {0xF190, "VIN",                     "ascii",   17},
    {0xF191, "HW Version",             "ascii",    0},
    {0xF193, "HW Part Number",         "ascii",    0},
    {0xF194, "SW Part Number",         "ascii",    0},
    {0xF195, "SW Version",             "ascii",    0},
    {0xF197, "System Name",            "ascii",    0},
    {0xF199, "Programming Date",       "bcd_date", 4},
    {0xF19D, "Calibration SW ID",      "ascii",    0},
    {0xF19E, "Calibration Data ID",    "ascii",    0},
    {0xF1A0, "Immo Status",           "hex",      0},
    {0xF1A1, "Key Count",             "hex",      1},
    {0xF1A2, "Key ID Slot 1",         "hex",      0},
    {0xF1A3, "Key ID Slot 2",         "hex",      0},
    {0xF1A4, "Key ID Slot 3",         "hex",      0},
    {0xF1A5, "Key ID Slot 4",         "hex",      0},
    // Suzuki-specific
    {0x0100, "Active DTC Count",       "uint16",   2},
    {0x0200, "Freeze Frame DTC",       "hex",      0},
    {0xD000, "Coding Data",            "hex",      0},
    {0xD001, "Variant Coding",         "hex",      0},
    {0xD100, "BCM Configuration",      "hex",      0},
};
static const uint8_t KNOWN_DID_COUNT = sizeof(KNOWN_DIDS) / sizeof(KNOWN_DIDS[0]);

// ═══ GMLAN DIDs (1-byte, para SWCAN via servicio 0x1A) ═══
// Referencia: Scapy gmlan.py GMLAN_RDBI
struct GMLANKnownDID {
    uint8_t did;
    const char* name;
    const char* format;
    uint8_t expected_len;
};

static const GMLANKnownDID GMLAN_DIDS[] = {
    {0x90, "VIN",                           "ascii",  17},
    {0x92, "SystemSupplierId",              "ascii",   0},
    {0x97, "SystemName/EngineType",         "ascii",   0},
    {0x98, "RepairShopCode/TesterSN",       "hex",     0},
    {0x99, "ProgrammingDate",               "bcd_date",4},
    {0x9A, "DiagnosticDataIdentifier",      "hex",     0},
    {0x9B, "XMLConfigData_01",              "hex",     0},
    {0x9C, "XMLConfigData_02",              "hex",     0},
    {0x9D, "XMLDataFile_01",                "hex",     0},
    {0x9E, "XMLDataFile_02",                "hex",     0},
    {0x9F, "PreviousRepairShopCodes",       "hex",     0},
    {0xA0, "MEC (MfgEnableCounter)",        "hex",     1},
    {0xA1, "ECU Config/Custom Data 1",      "hex",     0},
    {0xA2, "ECU Config/Custom Data 2",      "hex",     0},
    {0xA3, "ECU Config/Custom Data 3",      "hex",     0},
    {0xA4, "ECU Config/Custom Data 4",      "hex",     0},
    {0xA5, "ECU Config/Custom Data 5",      "hex",     0},
    {0xA6, "ECU Config/Custom Data 6",      "hex",     0},
    {0xA7, "ECU Config/Custom Data 7",      "hex",     0},
    {0xA8, "ECU Config/Custom Data 8",      "hex",     0},
    {0xB0, "ECU DiagnosticAddress",         "hex",     2},
    {0xB1, "ECU FuncSystems & VirtualDevs", "hex",     0},
    {0xB2, "GM ManufacturingData",          "hex",     0},
    {0xB3, "DUNS Number",                   "hex",     0},
    {0xB4, "MTC (Mfg Traceability Chars)",  "hex",     0},
    {0xB5, "GM BroadcastCode",              "hex",     0},
    {0xB6, "GM TargetVehicle",              "hex",     0},
    {0xB7, "GM SW UsageDescription",        "hex",     0},
    {0xB8, "GM BenchVerificationInfo",      "hex",     0},
    {0xB9, "SubnetConfig_HighSpeed",        "hex",     0},
    {0xBA, "SubnetConfig_LowSpeed",         "hex",     0},
    {0xBB, "SubnetConfig_MidSpeed",         "hex",     0},
    {0xBC, "SubnetConfig_NonCan1",          "hex",     0},
    {0xBD, "SubnetConfig_LIN",             "hex",     0},
    {0xBE, "SubnetConfig_ChassisExp",      "hex",     0},
    {0xBF, "SubnetConfig_GMLAN2",          "hex",     0},
    {0xC0, "BootSoftwarePartNumber",        "ascii",   0},
    {0xC1, "SoftwareModule_01",             "ascii",   0},
    {0xC2, "SoftwareModule_02",             "ascii",   0},
    {0xC3, "SoftwareModule_03",             "ascii",   0},
    {0xC4, "SoftwareModule_04",             "ascii",   0},
    {0xC5, "SoftwareModule_05",             "ascii",   0},
    {0xC6, "SoftwareModule_06",             "ascii",   0},
    {0xC7, "SoftwareModule_07",             "ascii",   0},
    {0xC8, "SoftwareModule_08",             "ascii",   0},
    {0xC9, "SoftwareModule_09",             "ascii",   0},
    {0xCA, "SoftwareModule_10",             "ascii",   0},
    {0xCB, "EndModelPartNumber",            "ascii",   0},
    {0xCC, "BaseModelPartNumber",           "ascii",   0},
    {0xDD, "SW ModuleIdDataIdentifiers",    "hex",     0},
    {0xDE, "GMLANIdentificationData",       "hex",     0},
    {0xDF, "ECU OdometerValue",             "hex",     0},
};
static const uint8_t GMLAN_DID_COUNT = sizeof(GMLAN_DIDS) / sizeof(GMLAN_DIDS[0]);

// ═══ Servicios a escanear por protocolo ═══
// UDS services (CANHS)
static const uint8_t SCAN_SERVICES_UDS[] = {
    0x10, 0x11, 0x14, 0x19, 0x22, 0x23, 0x27, 0x28,
    0x2E, 0x2F, 0x31, 0x34, 0x35, 0x36, 0x37, 0x3D, 0x3E, 0x85
};
// GMLAN services (SWCAN)
static const uint8_t SCAN_SERVICES_GMLAN[] = {
    0x04, 0x10, 0x12, 0x1A, 0x20, 0x22, 0x23, 0x27, 0x28,
    0x2C, 0x2D, 0x34, 0x36, 0x3B, 0x3E, 0xA2, 0xA5, 0xA9, 0xAA, 0xAE
};
static const uint8_t SCAN_SERVICES_UDS_COUNT    = sizeof(SCAN_SERVICES_UDS);
static const uint8_t SCAN_SERVICES_GMLAN_COUNT  = sizeof(SCAN_SERVICES_GMLAN);
// Backward compat: default SCAN_SERVICE_COUNT = UDS count
static const uint8_t SCAN_SERVICE_COUNT = SCAN_SERVICES_UDS_COUNT;

// CAN Matrix — Señales periódicas conocidas GM/Suzuki
struct CANSignal {
    uint32_t can_id;
    const char* name;
    uint16_t cycle_ms;     // Periodo típico
    uint8_t  start_bit;
    uint8_t  length_bits;
    const char* unit;
    float    factor;
    float    offset;
    bool     is_swcan;
};

static const CANSignal CAN_MATRIX[] = {
    // === CANHS 500k signals ===
    {0x0C1, "Engine RPM",          25,  0, 16, "rpm",  0.25, 0,    false},
    {0x0C9, "Vehicle Speed",       25,  0, 16, "km/h", 0.01, 0,    false},
    {0x0F1, "Engine Torque",       50,  0, 16, "Nm",   0.5,  0,    false},
    {0x120, "Throttle Position",  100,  0,  8, "%",    0.39, 0,    false},
    {0x130, "Coolant Temp",       500,  0,  8, "C",    1.0, -40,   false},
    {0x1F1, "Brake Pedal",         50,  0,  8, "",     1.0, 0,     false},
    {0x1F5, "Steering Angle",      25,  0, 16, "deg",  0.1, -780,  false},
    {0x1F9, "Key Position",        50,  0,  8, "",     1.0, 0,     false},
    {0x4C1, "Odometer",          1000,  0, 24, "km",   0.1, 0,     false},
    // === SWCAN 33.3k standard 11-bit ===
    {0x0C9, "Speed (GW relay)",   100,  0, 16, "km/h", 0.01, 0,    true},
    {0x0F1, "Engine (GW relay)",  100,  0, 16, "",     1.0,  0,    true},
    {0x12A, "IPC Tach/Gauges",    200,  0, 16, "",     1.0, 0,     true},
    {0x134, "IPC Telltales",      200,  0,  8, "",     1.0, 0,     true},
    {0x138, "IPC Indicators",     500,  0,  8, "",     1.0, 0,     true},
    {0x160, "Exterior Lights",    200,  0,  8, "",     1.0, 0,     true},
    {0x191, "ABS/ESC Status",     200,  0,  8, "",     1.0, 0,     true},
    {0x1A1, "SRS Airbag",         500,  0,  8, "",     1.0, 0,     true},
    {0x1C3, "Climate Dial",       500,  0,  8, "",     1.0, 0,     true},
    {0x1E1, "BCM Interior",       200,  0,  8, "",     1.0, 0,     true},
    {0x1F1, "BCM/IPC Status",     200,  0,  8, "",     1.0, 0,     true},
    {0x1F3, "BCM Switch St",      200,  0,  8, "",     1.0, 0,     true},
    {0x2C3, "Radio Audio",        500,  0,  8, "",     1.0, 0,     true},
    {0x3C9, "HVAC Status",        500,  0,  8, "",     1.0, 0,     true},
    {0x3F1, "Gateway Status",     500,  0,  8, "",     1.0, 0,     true},
    {0x4E1, "BCM LS Body",        500,  0,  8, "",     1.0, 0,     true},
    {0x621, "TDM Presence",       100,  0, 32, "",     1.0, 0,     true},
    {0x641, "TDM KeyFob",         100,  0, 64, "",     1.0, 0,     true},
    {0x771, "GMLAN Diag Tool",    0,    0,  8, "",     1.0, 0,     true},
};
static const uint8_t CAN_MATRIX_COUNT = sizeof(CAN_MATRIX) / sizeof(CAN_MATRIX[0]);

// GMLAN Extended 29-bit ID table (SWCAN periodic module broadcasts)
struct GMLANExtID {
    uint32_t can_id;
    const char* module;
    const char* description;
};
static const GMLANExtID GMLAN_EXT_IDS[] = {
    {0x1001C040, "BCM",   "Body Control Periodic"},
    {0x10028040, "IPC",   "Instrument Panel Cluster"},
    {0x1004A040, "HVAC",  "Climate Control Module"},
    {0x1004C040, "HVAC2", "Climate Secondary"},
    {0x10064040, "RADIO", "Radio/Audio Module"},
    {0x1005C040, "DDM",   "Driver Door Module"},
    {0x1005E040, "PDM",   "Passenger Door Module"},
    {0x1009E040, "RAP",   "Retained Acc Power"},
    {0x100A2040, "RFA",   "Remote Function Actuator"},
    {0x100C4040, "BCM2",  "BCM Extended Status"},
    {0x104F0040, "TPMS",  "Tire Pressure Monitor"},
    {0x0C050040, "BCM_L", "BCM Low Priority"},
    {0x0C052040, "BCM_L2","BCM LP Secondary"},
    {0x0C06E040, "HVAC_L","Climate Low Priority"},
    {0x0C0B6040, "AUD_L", "Audio Low Priority"},
};
static const uint8_t GMLAN_EXT_ID_COUNT = sizeof(GMLAN_EXT_IDS) / sizeof(GMLAN_EXT_IDS[0]);

// Algoritmos Seed-to-Key conocidos (incluye GMLAN 2-byte key)
enum SecurityAlgo : uint8_t {
    ALGO_XOR_CONSTANT = 0,
    ALGO_SUZUKI_STD,
    ALGO_GM_LEVEL1,
    ALGO_GM_LEVEL3,
    ALGO_ROTATE_COMPLEMENT,
    ALGO_ARITHMETIC,
    ALGO_BRUTEFORCE_2BYTE,
    ALGO_GMLAN_SPS,       // GMLAN SPS seed-key (2-byte)
    ALGO_GMLAN_DEVCTRL,   // GMLAN DevCtrl seed-key (2-byte)
    ALGO_COUNT
};

// ═══════════════════════════════════════════════════════════════════════
//  ENUMS Y ESTRUCTURAS DE DATOS
// ═══════════════════════════════════════════════════════════════════════

enum CaptureMode : uint8_t {
    CAPTURE_OFF = 0,
    CAPTURE_SWCAN_ONLY,
    CAPTURE_CANHS_ONLY,
    CAPTURE_BOTH_BUSES,
    CAPTURE_UDS_ONLY,
    CAPTURE_INTELLIGENT
};

enum InjectionBus : uint8_t {
    INJ_BUS_SWCAN = 0,
    INJ_BUS_CANHS = 1
};

enum FrameCategory : uint8_t {
    CAT_UNKNOWN = 0,
    CAT_UDS_REQUEST,
    CAT_UDS_RESPONSE,
    CAT_UDS_NEGATIVE_RESPONSE,
    CAT_TDM_KEYFOB,
    CAT_TDM_PRESENCE,
    CAT_PERIODIC_HEARTBEAT,
    CAT_STATE_CHANGE,
    CAT_SECURITY_SEED,
    CAT_SECURITY_KEY,
    CAT_SESSION_CONTROL,
    CAT_MEMORY_OPERATION,
    CAT_DTC_OPERATION,
    CAT_DATA_TRANSFER,
    CAT_ENCRYPTED_DATA
};

// Módulo descubierto en el bus (con soporte GMLAN/UDS dual)
struct DiscoveredModule {
    uint32_t tx_id;
    uint32_t rx_id;
    char     name[24];
    char     sw_version[32];
    char     hw_version[32];
    char     vin[18];
    bool     is_swcan;
    BusProtocol protocol;       // PROTO_UDS o PROTO_GMLAN
    uint8_t  gmlan_addr_scheme; // 2, 3, o 4 bytes (para ReadMemory GMLAN)
    bool     supports_extended_session;
    bool     supports_programming_session;
    bool     supports_security_access;
    bool     security_unlocked;
    uint8_t  security_type;     // 0=SPS, 1=DevCtrl (GMLAN)
    uint8_t  programming_state; // GMLAN programming state (0xA2 response)
    uint8_t  supported_services[MAX_SERVICE_SCAN_SIDS];
    uint8_t  supported_service_count;
    uint16_t discovered_dids[64];     // UDS 2-byte DIDs
    uint8_t  discovered_gmlan_dids[64]; // GMLAN 1-byte DIDs
    uint8_t  discovered_did_count;
    uint8_t  discovered_gmlan_did_count;
    uint8_t  current_session;
    uint32_t last_contact_ms;
};

// Resultado de servicio escaneado
struct ServiceScanResult {
    uint8_t  sid;
    bool     supported;
    uint8_t  nrc;          // 0 si soportado
    char     name[32];
};

// Estado de operación avanzada (Key Learning, ECM Pairing, etc.)
enum AdvancedOpState : uint8_t {
    OP_IDLE = 0,
    OP_MODULE_SCAN,
    OP_SERVICE_SCAN,
    OP_DID_SCAN,
    OP_SECURITY_UNLOCK,
    OP_KEY_LEARNING,
    OP_ECM_PAIRING,
    OP_BCM_CONFIG,
    OP_EEPROM_DUMP,
    OP_ROM_EXTRACT,
    OP_VTD_LEARN,
    OP_VTD_DISABLE,
    OP_VTD_REINSERT,
    OP_IMMO_ANALYZER,
    OP_FUZZING,
    OP_COMPLETE,
    OP_ERROR
};

// ROM Extraction substeps
enum ROMExtractStep : uint8_t {
    ROM_IDLE = 0,
    ROM_SESSION_EXT,       // Switch to ExtendedDiag
    ROM_DISABLE_DTC,       // ControlDTCSetting OFF
    ROM_SESSION_PROG,      // Switch to Programming session
    ROM_SECURITY_UNLOCK,   // SecurityAccess
    ROM_PROBE_METHODS,     // Probe $35 and $23 support
    ROM_UPLOAD_REQUEST,    // $35 RequestUpload
    ROM_TRANSFER_DATA,     // $36 TransferData (block loop)
    ROM_TRANSFER_EXIT,     // $37 RequestTransferExit
    ROM_READMEM_LOOP,      // $23 ReadMemoryByAddress (fallback loop)
    ROM_SAVE_FILE,         // Save to LittleFS
    ROM_SEARCH_KEYS,       // Search for immobilizer keys in dump
    ROM_CLEANUP,           // Reset session
    ROM_DONE,
    ROM_FAIL
};

// ROM extraction result info
struct ROMExtractResult {
    uint32_t startAddr;
    uint32_t totalSize;
    uint32_t bytesRead;
    uint8_t  method;       // 0=none, 0x23=ReadMem, 0x35=Upload
    bool     savedToFile;
    bool     keysFound;
    char     filename[48];
    char     status[128];
    // Potential key locations found
    uint32_t keyOffsets[8];
    uint8_t  keyCount;
};

// VTD Learn (GMLAN SPS procedure) substeps
enum VTDLearnStep : uint8_t {
    VTD_PROBE_BCM = 0,     // Probe BCM diagnostic address
    VTD_INIT_DIAG,         // InitiateDiagnosticOperation (0x10 0x02)
    VTD_DISABLE_COMM,      // DisableNormalCommunication (0x28)
    VTD_SECURITY_SEED,     // SecurityAccess RequestSeed (0x27 0x01)
    VTD_SECURITY_KEY,      // SecurityAccess SendKey (0x27 0x02)
    VTD_PROG_REQUEST,      // ProgrammingMode (0xA5 0x01)
    VTD_PROG_ENABLE,       // ProgrammingMode (0xA5 0x03)
    VTD_START_LEARN,       // DeviceControl / WriteDID to start VTD Learn
    VTD_TIMER_ACTIVE,      // TesterPresent loop for 10 minutes
    VTD_RETURN_NORMAL,     // ReturnToNormal (0x20)
    VTD_CLEAR_DTCS,        // Clear DTCs post-learn
    VTD_COMPLETE,          // Success
    VTD_FAILED             // Failed
};

// IMMO Analyzer FSM — Análisis completo + anulación del inmovilizador
// Lee todos los DIDs relevantes (snapshot ANTES), intenta security + write, re-lee (snapshot DESPUÉS)
// y reporta diferencias para identificar exactamente qué bits controlan el IMMO
enum ImmoAnalyzerStep : uint8_t {
    IMMO_IDLE = 0,
    IMMO_PROBE_BCM,          // 1. Verificar BCM responde
    IMMO_INIT_DIAG,          // 2. InitDiagOp Programming
    IMMO_DISABLE_COMM,       // 3. DisableNormalComm (silenciar bus)
    IMMO_DID_SWEEP,          // 3.5. Barrido 0x00-0xFF para descubrir DIDs
    IMMO_SNAPSHOT_BEFORE,    // 4. Leer TODOS los DIDs descubiertos (estado ANTES)
    IMMO_SECURITY_UNLOCK,    // 5. SecurityAccess SPS + DevCtrl
    IMMO_WRITE_DISABLE,      // 6. WriteDID intentos de anulación
    IMMO_DEVCTRL_DISABLE,    // 7. DeviceControl intentos de anulación
    IMMO_SNAPSHOT_AFTER,     // 8. Re-leer DIDs (estado DESPUÉS)
    IMMO_COMPARE_REPORT,     // 9. Comparar ANTES/DESPUÉS y reportar cambios
    IMMO_CLEAR_DTCS,         // 10. Limpiar DTCs generados
    IMMO_RETURN_NORMAL,      // 11. ReturnToNormal
    IMMO_COMPLETE,
    IMMO_FAILED
};

// Estructura para un DID leído con snapshot
struct ImmoDIDSnapshot {
    uint8_t  did;           // GMLAN DID (1-byte)
    bool     readable;      // true si respondió positivamente
    uint8_t  data[32];      // Datos leídos
    uint8_t  len;           // Longitud
    uint8_t  nrc;           // NRC si falló (0 = ok)
};

// VTD Disable Scan FSM — Intenta desactivar inmobilizador via WriteDID/DeviceControl
enum VTDDisableStep : uint8_t {
    VTDD_IDLE = 0,
    VTDD_PROBE_BCM,        // Verify BCM responds
    VTDD_INIT_DIAG,        // InitDiagOp 0x02
    VTDD_DISABLE_COMM,     // DisableNormalCommunication (silencia broadcasts)
    VTDD_SECURITY_SEED,    // Request seed (SPS)
    VTDD_SECURITY_KEY,     // Send key
    VTDD_READ_VTD_STATE,   // Read VTD-related DIDs (0xA1-0xA8)
    VTDD_TRY_WRITE_DID,    // WriteDID to disable VTD
    VTDD_TRY_DEVCTRL,      // DeviceControl to disable VTD
    VTDD_VERIFY,           // Read back to confirm
    VTDD_RETURN_NORMAL,    // Return to normal
    VTDD_COMPLETE,
    VTDD_FAILED
};

// VTD Reinsert FSM — Re-pair BCM↔ECM (full VTD reinitialization)
enum VTDReinsertStep : uint8_t {
    VTDR_IDLE = 0,
    VTDR_PROBE_BCM,         // Verificar BCM responde
    VTDR_READ_BCM_VIN,      // Leer VIN del BCM via DID 0x90
    VTDR_CAPTURE_BROADCAST,  // Capturar VIN de broadcasts si DID falla
    VTDR_INIT_DIAG_BCM,     // InitDiagOp en BCM
    VTDR_SECURITY_BCM,      // SecurityAccess BCM
    VTDR_PROG_MODE_BCM,     // ProgrammingMode BCM
    VTDR_TIMER_BCM,         // 10-min TesterPresent en BCM
    VTDR_RETURN_BCM,        // ReturnToNormal BCM
    VTDR_PROBE_ECM,         // Probar ECM via CANHS
    VTDR_INIT_DIAG_ECM,     // Extended/Programming session ECM
    VTDR_SECURITY_ECM,      // SecurityAccess ECM
    VTDR_WRITE_VIN_ECM,     // Escribir VIN en ECM (0x2E DID 0xF190)
    VTDR_CLEAR_DTCS,        // Limpiar DTCs en ambos
    VTDR_COMPLETE,
    VTDR_FAILED
};

struct RevEngFrame {
    uint32_t timestamp_ms;
    uint32_t id;
    uint8_t  dlc;
    uint8_t  data[8];
    bool     is_swcan;
    FrameCategory category;
    bool     is_uds;
    uint8_t  uds_service;
    uint8_t  uds_subfunction;
    bool     is_positive_response;
    uint8_t  nrc_code;
    int16_t  correlated_idx;
    uint16_t response_time_ms;
    uint8_t  repeat_count;
    float    entropy;
    uint16_t pattern_id;
    char     decoded[96];
    char     notes[64];
};

struct DetectedPattern {
    uint16_t pattern_id;
    char     name[48];
    FrameCategory primary_category;
    uint16_t frame_indices[32];
    uint8_t  frame_count;
    uint16_t occurrence_count;
    uint32_t first_seen_ms;
    uint32_t last_seen_ms;
    uint16_t avg_interval_ms;
    float    confidence;
    bool     is_periodic;
    bool     is_request_response;
    bool     requires_security;
    bool     changes_state;
    char     description[128];
};

struct RequestResponsePair {
    uint16_t request_idx;
    uint16_t response_idx;
    uint16_t response_time_ms;
    bool     is_positive;
    uint8_t  service;
    uint8_t  nrc;
    float    confidence;
};

struct IDStatistics {
    uint32_t can_id;
    uint32_t frame_count;
    uint32_t first_seen_ms;
    uint32_t last_seen_ms;
    bool     is_periodic;
    uint16_t period_ms;
    float    period_variance;
    uint8_t  unique_payloads;
    float    avg_entropy;
    uint8_t  changing_bytes_mask;   // Bit mask de bytes que cambian
    FrameCategory primary_category;
    bool     is_swcan;
    const char* signal_name;        // Nombre de CAN Matrix si conocido
};

struct LearnedSequence {
    char     name[48];
    char     description[128];
    struct SequenceStep {
        uint32_t id;
        uint8_t  data[8];
        uint8_t  dlc;
        uint16_t delay_after_ms;
        bool     use_canhs;
        bool     wait_response;
        uint32_t expected_response_id;
    } steps[16];
    uint8_t  step_count;
    bool     requires_extended_session;
    bool     requires_security_unlock;
    bool     requires_engine_off;
    char     expected_outcome[64];
    uint32_t learned_at_ms;
    uint16_t replay_count;
    float    success_rate;
};

struct DIDResult {
    uint16_t did;
    uint8_t  data[255];
    uint8_t  length;
    bool     success;
    uint8_t  nrc;
    char     description[64];
    uint32_t read_time_ms;
    float    confidence;
};

struct SecurityState {
    bool     unlocked[MAX_DISCOVERED_MODULES];  // Por módulo descubierto
    uint32_t seeds[MAX_DISCOVERED_MODULES];
    uint8_t  attempts[MAX_DISCOVERED_MODULES];
    uint32_t locked_until_ms;
    SecurityAlgo working_algo;
    bool     algorithm_known;
    char     algorithm_name[32];
};

// ═══════════════════════════════════════════════════════════════════════
//  CLASE PRINCIPAL v8.0 — INDUSTRIAL GRADE
// ═══════════════════════════════════════════════════════════════════════

class SuzukiReverseEngineering {
public:
    // Constructor NUEVO: acepta UDSClient para comunicación REAL
    SuzukiReverseEngineering(SWCANDriver* swcan, SWCANDiagEngine* diag,
                              UDSClient* hsUds, UDSClient* swUds,
                              CANDriver* canHW);
    ~SuzukiReverseEngineering();

    void begin();
    void update();

    // ═══ TDM LINK — micro-pause during GMLAN diagnostic ═══
    void setTDM(SuzukiTDM* tdm) { tdm_ = tdm; }

    // ═══ CAPTURA INTELIGENTE ═══
    void startCapture(CaptureMode mode = CAPTURE_INTELLIGENT, uint32_t duration_sec = 600);
    void stopCapture();
    void pauseCapture();
    void resumeCapture();
    bool isCapturing() const { return captureActive_; }
    bool isPaused() const { return capturePaused_; }
    uint16_t getCaptureCount() const { return captureCount_; }
    uint32_t getElapsedTime() const { return millis() - captureStartMs_; }
    float getCaptureProgress() const;

    const RevEngFrame* getCapturedFrames() const { return capturedFrames_; }
    const DetectedPattern* getDetectedPatterns(uint8_t& count) const;
    const RequestResponsePair* getCorrelations(uint16_t& count) const;
    const IDStatistics* getIDStatistics(uint8_t& count) const;
    const LearnedSequence* getLearnedSequences(uint8_t& count) const;

    String exportCaptureJSON(bool include_analysis = true);
    String exportCaptureCSV();
    String exportPatternsJSON();
    String exportLearnedSequencesJSON();
    String exportStatisticsReport();
    void clearCapture();

    void onSWCANFrame(uint32_t id, const uint8_t* data, uint8_t dlc);
    void onCANHSFrame(uint32_t id, const uint8_t* data, uint8_t dlc);

    // ═══ ANÁLISIS AUTOMÁTICO ═══
    void analyzeNow();
    void enableRealTimeAnalysis(bool enable);
    uint8_t detectPatterns(float min_confidence = 0.75);
    uint8_t detectRequestResponsePairs();
    uint8_t detectPeriodicFrames();
    void categorizeFrames();
    uint8_t learnSequencesFromCapture();
    bool generateFunctionFromPattern(uint16_t pattern_id, const char* name);
    void calculateIDStatistics();
    float calculateEntropy(const uint8_t* data, uint8_t length);
    bool detectTDMPattern(const RevEngFrame& frame);
    bool detectKeyLearningPattern(uint16_t start_idx);

    // ═══ DESCUBRIMIENTO DE MÓDULOS (REAL) ═══
    void startModuleDiscovery();      // Escanea CANHS + SWCAN
    void stopModuleDiscovery();
    bool isDiscoveryRunning() const { return advancedOpState_ == OP_MODULE_SCAN; }
    uint8_t getDiscoveredModuleCount() const { return discoveredModuleCount_; }
    const DiscoveredModule* getDiscoveredModules() const { return discoveredModules_; }
    String exportDiscoveredModulesJSON();

    // ═══ OPERACIONES UDS REALES (via UDSClient ISO-TP) ═══
    bool readDID(uint16_t did, DIDResult& result, bool use_canhs = true);
    bool readDIDFromModule(uint8_t module_idx, uint16_t did, DIDResult& result);
    bool readVIN(char vin[18]);
    bool readECUSoftwareVersion(char version[32]);
    bool writeDID(uint16_t did, const uint8_t* data, uint8_t length, bool use_canhs = true);
    bool writeDIDToModule(uint8_t module_idx, uint16_t did, const uint8_t* data, uint8_t length);
    bool writeVIN(const char* vin);
    bool readMemory(uint32_t address, uint16_t length, uint8_t* buffer, bool use_canhs = true);
    bool writeMemory(uint32_t address, const uint8_t* data, uint16_t length, bool use_canhs = true);

    // ═══ GMLAN SPECIFIC OPERATIONS (SWCAN 33.3k) ═══
    // Raw GMLAN frame via IsoTP (bypasses UDS service IDs)
    bool gmlanSendRaw(uint32_t txId, uint32_t rxId, const uint8_t* req, uint8_t reqLen,
                      uint8_t* resp, uint16_t& respLen, uint32_t timeout = 3000);
    // GMLAN ReadDataByIdentifier (SID 0x1A, 1-byte DID)
    bool gmlanReadDID(uint8_t did, uint8_t* data, uint8_t& len, uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8, uint32_t timeout = 3000);
    bool gmlanReadDIDFromModule(uint8_t module_idx, uint8_t did, uint8_t* data, uint8_t& len);
    // GMLAN WriteDataByIdentifier (SID 0x3B, 1-byte DID)
    bool gmlanWriteDID(uint8_t did, const uint8_t* data, uint8_t len, uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN InitiateDiagnosticOperation (SID 0x10, ≠ UDS!)
    bool gmlanInitiateDiagOp(uint8_t subfunction, uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN ReturnToNormalOperation (SID 0x20)
    bool gmlanReturnToNormal(uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN DisableNormalCommunication (SID 0x28)
    bool gmlanDisableNormalComm(uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN SecurityAccess (2-byte key!)
    bool gmlanRequestSeed(uint8_t subfunc, uint8_t* seed, uint8_t& seedLen, uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    bool gmlanSendKey(uint8_t subfunc, uint16_t key, uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    bool gmlanUnlockSPS(uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    bool gmlanUnlockDevCtrl(uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN ProgrammingMode (SID 0xA5)
    bool gmlanProgrammingMode(uint8_t subfunc, uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN ReportProgrammingState (SID 0xA2)
    bool gmlanReportProgrammingState(uint8_t& state, uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN ReadDiagnosticInformation (SID 0xA9)
    bool gmlanReadDiagInfo(uint8_t subfunc, uint8_t* data, uint8_t& len, uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN DeviceControl (SID 0xAE)
    bool gmlanDeviceControl(uint16_t cpidNumber, const uint8_t* control, uint8_t ctrlLen,
                            uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN ReadDataByPacketIdentifier (SID 0xAA)
    bool gmlanReadByPacketId(uint8_t subfunc, const uint16_t* dpids, uint8_t count,
                             uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN ReadMemoryByAddress (SID 0x23, variable addressing)
    bool gmlanReadMemory(uint32_t address, uint16_t length, uint8_t* buffer, 
                         uint8_t addrScheme = 3, uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN TesterPresent (SID 0x3E)
    bool gmlanTesterPresent(uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN ClearDTC (SID 0x04)
    bool gmlanClearDTC(uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN VIN read (via service 0x1A DID 0x90)
    bool gmlanReadVIN(char vin[18], uint32_t txId = 0x7E0, uint32_t rxId = 0x7E8);
    // GMLAN DID scan (all 1-byte DIDs)
    void startGMLANDIDScan(uint8_t startDid = 0x80, uint8_t endDid = 0xFF,
                           uint32_t txId = 0x241, uint32_t rxId = 0x641);
    void stopGMLANDIDScan();
    bool isGMLANDIDScanRunning() const { return gmlanDIDScanActive_; }
    String buildGMLANDIDScanJSON() const;

    // ═══ SESIONES Y SEGURIDAD REAL ═══
    bool enterSession(uint8_t session, bool use_canhs = true);
    bool enterSessionOnModule(uint8_t module_idx, uint8_t session);
    bool enterExtendedSession(bool use_canhs = true);
    bool enterProgrammingSession(bool use_canhs = true);
    bool returnToDefaultSession(bool use_canhs = true);
    bool sendTesterPresent(bool use_canhs = true);

    bool unlockSecurity(bool use_canhs = true, uint8_t level = 0x01);
    bool unlockSecurityOnModule(uint8_t module_idx, uint8_t level = 0x01);
    bool unlockSecurityAdaptive();
    const SecurityState& getSecurityState() const { return securityState_; }

    bool clearAllDTCs(bool use_canhs = true);
    bool controlDTCSetting(bool enable, bool use_canhs = true);
    bool ecuReset(uint8_t resetType = 0x01, bool use_canhs = true);

    // ═══ KEY LEARNING / ECM PAIRING / BCM CONFIG (REAL) ═══
    bool startKeyLearning();
    bool startECMPairing(const char* vin);

    // ═══ FULL VIN PROGRAMMING (UDS + GMLAN) ═══
    // Write VIN to ECM via CANHS UDS: ExtSession → ProgSession → SecurityAccess → WriteDID 0xF190 → Verify → DefaultSession
    bool writeVINToECM(const char* vin);
    // Write VIN to BCM via SWCAN GMLAN: InitDiagOp → DisableNormalComm → SecurityAccess → WriteDID 0x3B/0x90 → Verify → ReturnToNormal
    bool writeVINToBCM(const char* vin);
    // Full pairing: Write VIN to both ECM and BCM, verify match
    bool fullVINPairing(const char* vin);
    // Generic UDS WriteDID with full session/security sequence on any target
    bool secureWriteDID(uint16_t did, const uint8_t* data, uint8_t len, bool use_canhs, uint32_t txId = 0, uint32_t rxId = 0);
    // Generic GMLAN WriteDID with full session/security sequence
    bool secureGmlanWriteDID(uint8_t did, const uint8_t* data, uint8_t len, uint32_t txId = 0x241, uint32_t rxId = 0x641);
    // UDS ECU Reset
    bool sendECUReset(uint8_t resetType, bool use_canhs);
    // UDS/GMLAN Clear DTCs
    bool clearAllDTCsOnBus(bool use_canhs);
    bool gmlanClearAllDTCs(uint32_t txId = 0x241, uint32_t rxId = 0x641);
    // GMLAN full security unlock with multi-algorithm bruteforce
    bool gmlanUnlockSecurityFull(uint32_t txId = 0x241, uint32_t rxId = 0x641);
    // Read DID (generic, selects bus)
    bool genericReadDID(uint16_t did, uint8_t* data, uint8_t& len, bool use_canhs, uint32_t txId = 0, uint32_t rxId = 0);

    // ═══ VTD LEARN (GMLAN SPS PROCEDURE — Type 3 PK3+) ═══
    bool startVTDLearn();
    void stopVTDLearn();
    VTDLearnStep getVTDLearnStep() const { return vtdStep_; }
    uint32_t getVTDLearnElapsed() const;
    String buildVTDLearnJSON() const;

    // ═══ VTD DISABLE SCAN (Automated immobilizer disable attempt) ═══
    bool startVTDDisableScan();
    void stopVTDDisableScan();
    VTDDisableStep getVTDDisableStep() const { return vtdDisableStep_; }
    bool isVTDDisableRunning() const { return vtdDisableStep_ > VTDD_IDLE && vtdDisableStep_ < VTDD_COMPLETE; }
    String buildVTDDisableJSON() const;

    // ═══ IMMO ANALYZER (Análisis completo + anulación del inmovilizador) ═══
    bool startImmoAnalyzer();
    void stopImmoAnalyzer();
    bool isImmoAnalyzerRunning() const { return immoStep_ > IMMO_IDLE && immoStep_ < IMMO_COMPLETE; }
    ImmoAnalyzerStep getImmoAnalyzerStep() const { return immoStep_; }
    String buildImmoAnalyzerJSON() const;

    // ═══ VTD REINSERT / REINITIALIZE (Re-pair BCM↔ECM) ═══
    bool startVTDReinsert();
    void stopVTDReinsert();
    bool isVTDReinsertRunning() const;
    VTDReinsertStep getVTDReinsertStep() const { return vtdReinsertStep_; }
    String buildVTDReinsertJSON() const;

    // ═══ VIN EXTRACTION FROM BROADCASTS ═══
    void feedBroadcastFrame(uint32_t id, const uint8_t* data, uint8_t len);
    bool hasBroadcastVIN() const { return broadcastVinLen_ > 0; }
    const char* getBroadcastVIN() const { return broadcastVin_; }
    const char* getBroadcastSerial() const { return broadcastSerial_; }
    String buildBroadcastInfoJSON() const;
    bool startBCMConfiguration(const uint8_t* config_data, uint8_t config_len);
    bool writeCodingData(uint16_t coding_did, const uint8_t* data, uint8_t len, bool use_canhs = true);
    AdvancedOpState getAdvancedOpState() const { return advancedOpState_; }
    const char* getAdvancedOpStatus() const;

    // ═══ SERVICE SCANNER (REAL) ═══
    void startServiceScan(bool use_canhs = true);
    void startServiceScanOnModule(uint8_t module_idx);
    void stopServiceScan();
    bool isServiceScanRunning() const { return advancedOpState_ == OP_SERVICE_SCAN; }
    const ServiceScanResult* getServiceScanResults(uint8_t& count) const;

    // ═══ DID SCANNER ═══
    void startDIDScan(uint16_t start_did, uint16_t end_did, bool use_canhs = true);
    void stopDIDScan();
    bool isDIDScanRunning() const { return didScanActive_; }
    uint16_t getDIDScanProgress() const;
    const DIDResult* getDIDResults(uint16_t& count) const;
    String buildDIDScanJSON() const;

    // ═══ MODULE DISCOVERY JSON ═══
    String buildModuleDiscoveryJSON() const;

    // ═══ EEPROM DUMP ═══
    void startEEPROMDump(uint32_t start_addr, uint32_t length, bool use_canhs = true);
    void stopEEPROMDump();

    // ═══ ROM / FLASH EXTRACTION ═══
    bool startROMExtraction(uint32_t start_addr, uint32_t length, bool use_canhs = true,
                            const char* filename = nullptr);
    void stopROMExtraction();
    bool isROMExtractionRunning() const { return romStep_ != ROM_IDLE; }
    float getROMExtractionProgress() const;
    const ROMExtractResult& getROMResult() const { return romResult_; }
    String buildROMResultJSON() const;

    // ═══ FUZZING INTELIGENTE ═══
    void startIntelligentFuzzing(uint8_t service, bool use_canhs = true);
    void stopFuzzing();

    // ═══ INYECCIÓN ═══
    void injectFrameImmediate(uint32_t id, const uint8_t* data, uint8_t dlc, InjectionBus bus);
    bool replayLearnedSequence(uint8_t sequence_idx, bool modify = false);
    bool replayPattern(uint16_t pattern_id);
    void injectTDM641Template();
    void injectTDM621Template();
    void injectKeyLearningSequence();

    // ═══ ESTADO ═══
    String getLastError() const { return lastError_; }
    uint32_t getLastResponseTime() const { return lastResponseTime_; }
    String getAnalysisStatus() const;

private:
    // ═══ COMPONENTES REALES ═══
    SWCANDriver*    swcan_;
    SWCANDiagEngine* diag_;
    UDSClient*      hsUds_;        // UDS sobre CANHS 500k (ISO-TP real)
    UDSClient*      swUds_;        // UDS sobre SWCAN 33.3k (ISO-TP real)
    CANDriver*      canHW_;        // Hardware CAN para inyección directa

    // ═══ CAPTURA ═══
    bool captureActive_;
    bool capturePaused_;
    CaptureMode captureMode_;
    uint32_t captureDurationMs_;
    RevEngFrame* capturedFrames_;
    uint16_t captureCount_;
    uint16_t captureCapacity_;
    uint32_t captureStartMs_;

    // ═══ ANÁLISIS ═══
    bool realTimeAnalysisEnabled_;
    uint32_t lastAnalysisMs_;
    uint16_t lastAnalyzedIdx_;
    DetectedPattern* detectedPatterns_;
    uint8_t patternCount_;
    RequestResponsePair* correlations_;
    uint16_t correlationCount_;
    IDStatistics* idStats_;
    uint8_t idStatsCount_;
    LearnedSequence* learnedSequences_;
    uint8_t learnedSeqCount_;

    // ═══ DESCUBRIMIENTO DE MÓDULOS ═══
    DiscoveredModule discoveredModules_[MAX_DISCOVERED_MODULES];
    uint8_t discoveredModuleCount_;
    uint8_t discoveryScanIdx_;         // Índice actual en KNOWN_ECUS
    bool    discoveryPhaseHS_;         // true=scanning CANHS, false=SWCAN
    uint32_t lastDiscoveryMs_;

    // ═══ SERVICE SCANNER ═══
    ServiceScanResult serviceScanResults_[MAX_SERVICE_SCAN_SIDS];
    uint8_t serviceScanCount_;
    uint8_t serviceScanIdx_;
    uint8_t serviceScanModuleIdx_;     // Módulo siendo escaneado
    bool    serviceScanUseCANHS_;
    uint32_t lastServiceScanMs_;

    // ═══ DID SCANNER ═══
    bool didScanActive_;
    uint16_t didScanCurrent_;
    uint16_t didScanStart_;
    uint16_t didScanEnd_;
    bool didScanUseCANHS_;
    uint32_t lastDIDScanMs_;
    DIDResult* didResults_;
    uint16_t didResultCount_;

    // ═══ EEPROM DUMP ═══
    bool     eepromDumpActive_;
    uint32_t eepromAddr_;
    uint32_t eepromEndAddr_;
    uint8_t* eepromBuffer_;
    uint16_t eepromBytesRead_;
    bool     eepromUseCANHS_;
    uint32_t lastEepromMs_;

    // ═══ ROM EXTRACTION ═══
    ROMExtractStep romStep_        = ROM_IDLE;
    uint32_t romStartAddr_         = 0;
    uint32_t romTotalSize_         = 0;
    uint32_t romBytesRead_         = 0;
    uint8_t* romBuffer_            = nullptr;
    bool     romUseCANHS_          = true;
    uint32_t lastRomMs_            = 0;
    uint16_t romMaxBlockLen_       = 0;   // From $35 response
    uint8_t  romBlockSeq_          = 0;   // $36 block counter
    uint8_t  romSecurityLevel_     = 0;   // Security level that worked
    uint8_t  romRetryCount_        = 0;
    bool     romSupports35_        = false;  // ECU supports $35
    bool     romSupports23_        = false;  // ECU supports $23
    ROMExtractResult romResult_    = {};
    char     romFilename_[48]      = {};

    // ═══ OPERACIÓN AVANZADA ═══
    AdvancedOpState advancedOpState_;
    uint8_t advancedOpStep_;
    uint32_t advancedOpLastMs_;
    char advancedOpStatus_[128];
    char pairingVin_[18] = {};  // VIN almacenado para procedimiento de emparejamiento ECM/BCM

    // ═══ SEGURIDAD ═══
    SecurityState securityState_;

    // ═══ GMLAN WAKE ═══
    bool gmlanWakeDone_ = false;     // HV wake-up enviado antes de primera operación GMLAN

    // ═══ ERROR ═══
    String lastError_;
    uint32_t lastResponseTime_;

    // ═══ INTERNALS — ANÁLISIS ═══
    void analyzeChunk(uint16_t start_idx, uint16_t end_idx);
    void classifyFrame(RevEngFrame& frame);
    bool correlateRequestResponse(uint16_t req_idx, uint16_t& resp_idx);
    float calculateFrameSimilarity(const RevEngFrame& f1, const RevEngFrame& f2);
    bool isUDSFrame(uint32_t id, const uint8_t* data, uint8_t dlc);
    void decodeUDSFrame(RevEngFrame& frame);
    void matchCANMatrix(RevEngFrame& frame);

    // ═══ INTERNALS — UDS REAL ═══
    UDSClient* selectUDS(bool use_canhs);
    void configureUDS(UDSClient* uds, uint32_t tx, uint32_t rx, uint32_t timeout = 3000);
    bool sendUDSRequest(uint32_t tx_id, uint32_t rx_id, const uint8_t* request, uint8_t req_len,
                       uint8_t* response, uint8_t& resp_len, bool use_canhs);

    // ═══ INTERNALS — SEGURIDAD ═══
    uint32_t calculateSeedToKey(uint32_t seed, uint8_t level, SecurityAlgo algo);
    bool trySeedToKeyAlgorithm(UDSClient* uds, uint8_t level, SecurityAlgo algo);

    // ═══ INTERNALS — MODULE DISCOVERY ═══
    void updateModuleDiscovery();
    bool probeECU(uint32_t tx, uint32_t rx, bool is_swcan, DiscoveredModule& mod);
    void readModuleInfo(DiscoveredModule& mod);
    void readModuleInfoGMLAN(DiscoveredModule& mod);     // GMLAN DID scan for module info

    // ═══ INTERNALS — SERVICE SCAN ═══
    void updateServiceScan();

    // ═══ INTERNALS — KEY LEARNING ═══
    void updateKeyLearning();
    void updateECMPairing();
    void updateBCMConfig();

    // ═══ INTERNALS — VTD LEARN (GMLAN SPS) ═══
    void updateVTDLearn();
    bool vtdGMLANSend(uint8_t sid, const uint8_t* payload, uint8_t payLen,
                      uint8_t* resp, uint16_t& respLen, uint32_t timeout = 500);
    bool vtdDirectTP();   // Direct CAN-level TesterPresent (bypass IsoTP/UDS)
    bool vtdTrySecurityAlgorithm(uint16_t seedVal, uint8_t algoIdx);
    void vtdPauseTDM();   // Micro-pause TDM TX before GMLAN exchange
    void vtdResumeTDM();  // Resume TDM TX after GMLAN exchange
    static const uint16_t VTD_TIMER_SECONDS = 630; // 10.5 min (10 learn + 30s margin)

    // VTD Learn state
    SuzukiTDM*   tdm_            = nullptr;  // TDM link for micro-pause during GMLAN
    VTDLearnStep vtdStep_        = VTD_PROBE_BCM;
    uint32_t vtdBcmTx_           = 0x241;
    uint32_t vtdBcmRx_           = 0x641;
    uint32_t vtdTimerStart_      = 0;
    uint32_t vtdLastTP_          = 0;
    uint16_t vtdTPok_            = 0;  // TesterPresent success counter
    uint16_t vtdTPfail_          = 0;  // TesterPresent fail counter
    uint16_t vtdSeedVal_         = 0;
    uint8_t  vtdSeedLen_         = 0;
    uint8_t  vtdAlgoIdx_         = 0;
    uint8_t  vtdAddrIdx_         = 0;
    uint8_t  vtdRetryCount_      = 0;
    uint8_t  vtdStartLearnSub_   = 0;  // sub-attempt for start learn command

    // VTD Disable Scan state
    VTDDisableStep vtdDisableStep_ = VTDD_IDLE;
    uint32_t vtdDisableLastMs_   = 0;
    uint8_t  vtdDisableRetry_    = 0;
    uint8_t  vtdDisableDidIdx_   = 0;  // Index into VTD-related DIDs being scanned
    uint8_t  vtdDisableFoundDIDs_[16]; // DIDs that returned VTD-relevant data
    uint8_t  vtdDisableFoundCount_ = 0;
    char     vtdDisableStatus_[128];
    // VTD state data read from BCM
    uint8_t  vtdStateData_[64];
    uint8_t  vtdStateLen_ = 0;

    // ═══ INTERNALS — IMMO ANALYZER ═══
    void updateImmoAnalyzer();
    static const uint8_t IMMO_DIDS[];
    static const uint8_t IMMO_DID_COUNT;
    ImmoAnalyzerStep immoStep_           = IMMO_IDLE;
    uint32_t immoLastMs_                 = 0;
    uint8_t  immoRetry_                  = 0;
    uint8_t  immoDidIdx_                 = 0;
    uint8_t  immoWriteIdx_               = 0;
    bool     immoSecurityOk_             = false;
    char     immoStatus_[128]            = {};
    // Snapshots ANTES y DESPUÉS
    static const uint8_t IMMO_MAX_DIDS   = 64;
    ImmoDIDSnapshot immoBefore_[64];     // Snapshot antes de modificar
    ImmoDIDSnapshot immoAfter_[64];      // Snapshot después de modificar
    uint8_t  immoBeforeCount_            = 0;
    uint8_t  immoAfterCount_             = 0;
    // DID Sweep — DIDs descubiertos por barrido 0x00-0xFF
    uint8_t  immoFoundDIDs_[64];         // DIDs que respondieron positivamente
    uint8_t  immoFoundCount_            = 0;
    uint16_t immoSweepIdx_              = 0;  // 0-255 sweep cursor
    // Write attempts log
    struct ImmoWriteAttempt {
        uint8_t did;
        uint8_t value;
        bool    success;
        uint8_t nrc;
    };
    ImmoWriteAttempt immoWriteLog_[16];
    uint8_t immoWriteLogCount_           = 0;

    // ═══ INTERNALS — VTD DISABLE ═══
    void updateVTDDisableScan();

    // ═══ INTERNALS — VTD REINSERT (Re-pair BCM↔ECM) ═══
    void updateVTDReinsert();
    VTDReinsertStep vtdReinsertStep_ = VTDR_IDLE;
    uint32_t vtdReinsertLastMs_      = 0;
    uint32_t vtdReinsertTimerStart_  = 0;
    uint32_t vtdReinsertLastTP_      = 0;
    uint8_t  vtdReinsertRetry_       = 0;
    char     vtdReinsertVin_[18]     = {};  // VIN leído del BCM o broadcasts
    char     vtdReinsertStatus_[128] = {};
    bool     vtdReinsertVinOk_       = false;

    // ═══ VIN / SERIAL FROM BROADCASTS ═══
    char broadcastVin_[18]        = {};  // VIN reconstruido de broadcasts
    uint8_t broadcastVinLen_      = 0;
    char broadcastSerial_[20]     = {};  // BCM serial from broadcasts
    uint8_t broadcastSerialLen_   = 0;
    uint32_t lastBroadcastMs_     = 0;
    // Fragments para reconstruir VIN multi-frame
    uint8_t vinFragment1_[8]      = {};
    uint8_t vinFragment2_[8]      = {};
    uint8_t vinFragment3_[8]      = {};
    bool vinFrag1Ok_              = false;
    bool vinFrag2Ok_              = false;
    bool vinFrag3Ok_              = false;

    // ═══ INTERNALS — EEPROM ═══
    void updateEEPROMDump();

    // ═══ INTERNALS — ROM EXTRACTION ═══
    void updateROMExtraction();
    bool romUnlockSecurity();
    bool romExtractViaUpload();     // $35/$36/$37 method
    bool romExtractViaReadMem();    // $23 method (fallback, slower)
    bool romSaveToFile();
    void romSearchKeys();

    // ═══ INTERNALS — GMLAN ═══
    void updateGMLANDIDScan();
    uint8_t gmlanDIDScanStart_;
    uint8_t gmlanDIDScanEnd_;
    uint8_t gmlanDIDScanCurrent_;
    uint32_t gmlanDIDScanTx_;
    uint32_t gmlanDIDScanRx_;
    bool gmlanDIDScanActive_;
    uint32_t lastGMLANDIDScanMs_;
    // Results for GMLAN DID scan
    struct GMLANDIDResult {
        uint8_t did;
        uint8_t data[64];
        uint8_t len;
        bool positive;
    };
    GMLANDIDResult gmlanDIDResults_[128];
    uint8_t gmlanDIDResultCount_;

    // ═══ HELPERS ═══
    void allocateCaptureBuffer();
    void deallocateCaptureBuffer();
    const char* nrcToString(uint8_t nrc);
    const char* serviceToString(uint8_t service);
    const char* didToString(uint16_t did);
    const char* categoryToString(FrameCategory cat);
    const char* algoToString(SecurityAlgo algo);
    // GMLAN-specific helpers
    const char* gmlanDidToString(uint8_t did) const;
    const char* gmlanServiceToString(uint8_t sid);
    const char* gmlanNrcToString(uint8_t nrc);
    const char* gmlanProgStateToString(uint8_t state);
    bool isGMLANFrame(uint32_t id, const uint8_t* data, uint8_t dlc);
    void decodeGMLANFrame(RevEngFrame& frame);
    void feedWatchdog();
};

#endif // SUZUKI_REVERSE_ENGINEERING_H
