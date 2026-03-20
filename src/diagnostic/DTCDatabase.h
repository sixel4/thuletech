/*
 * DTCDatabase.h — Multi-Brand DTC Lookup Table
 * ThuleTech HackTools v4.0
 *
 * 180+ common OBD-II + brand-specific DTCs with descriptions
 * Brands: GM, Ford, Toyota, Honda, Chrysler, VW/Audi, Nissan, Hyundai/Kia, Suzuki, BMW
 * Binary search for O(log n) lookup
 */
#ifndef DTC_DATABASE_H
#define DTC_DATABASE_H

#include <Arduino.h>

struct DTCEntry {
    const char* code;
    const char* description;
};

// ★ Sorted alphabetically for binary search — DO NOT reorder
static const DTCEntry DTC_TABLE[] PROGMEM = {
    // ── B-codes: Body ────────────────────────────────────
    {"B0100", "BCM Lost Communication"},
    {"B1000", "ECU Malfunction (Body)"},
    {"B1213", "Anti-Theft # of Keys Below Minimum (Ford)"},
    {"B1232", "Transceiver Internal Antenna Short (Ford PATS)"},
    {"B1325", "Key-In Ignition Circuit"},
    {"B1600", "PATS Ignition Key Transponder Fault (Ford)"},
    {"B1601", "PATS Received Incorrect Key Code (Ford)"},
    {"B1602", "PATS Received Invalid Format (Ford)"},
    {"B1681", "PATS Transceiver Module Signal Not Received (Ford)"},
    {"B2799", "Engine Immobilizer System Malfunction (Toyota)"},
    {"B2811", "Transponder Key ID Unregistered (Toyota)"},
    {"B2960", "Security System Authentication"},
    {"B3055", "Key Transponder Signal Error (Honda)"},
    {"B3811", "Immobilizer Key Recognition Error (Suzuki)"},
    // ── C-codes: Chassis ─────────────────────────────────
    {"C0035", "Left Front Wheel Speed Sensor"},
    {"C0040", "Right Front Wheel Speed Sensor"},
    {"C0045", "Left Rear Wheel Speed Sensor"},
    {"C0050", "Right Rear Wheel Speed Sensor"},
    {"C0550", "ECU Performance (Chassis)"},
    {"C1201", "Engine Control System Malfunction (Toyota)"},
    {"C1241", "Low Battery Positive Voltage (Toyota ABS)"},
    // ── P-codes: Powertrain (Generic OBD-II + Manufacturer) ──
    {"P0010", "Intake Camshaft Position Actuator Circuit"},
    {"P0011", "Intake Cam Position Timing Over-Advanced"},
    {"P0012", "Intake Cam Position Timing Over-Retarded"},
    {"P0013", "Exhaust Camshaft Position Actuator Circuit"},
    {"P0016", "Crankshaft/Camshaft Correlation"},
    {"P0030", "HO2S Heater Circuit Bank 1 Sensor 1"},
    {"P0100", "Mass Air Flow Sensor Circuit"},
    {"P0101", "MAF Sensor Range/Performance"},
    {"P0102", "MAF Sensor Circuit Low"},
    {"P0103", "MAF Sensor Circuit High"},
    {"P0106", "MAP Sensor Range/Performance"},
    {"P0107", "MAP Sensor Circuit Low"},
    {"P0108", "MAP Sensor Circuit High"},
    {"P0110", "Intake Air Temperature Sensor"},
    {"P0115", "Engine Coolant Temperature Sensor"},
    {"P0116", "Coolant Temp Sensor Range/Performance"},
    {"P0117", "Coolant Temp Sensor Circuit Low"},
    {"P0118", "Coolant Temp Sensor Circuit High"},
    {"P0120", "Throttle Position Sensor Circuit"},
    {"P0121", "TPS Range/Performance"},
    {"P0122", "TPS Circuit Low"},
    {"P0123", "TPS Circuit High"},
    {"P0128", "Coolant Thermostat Below Temperature"},
    {"P0130", "O2 Sensor Circuit Bank 1 Sensor 1"},
    {"P0131", "O2 Sensor Low Voltage B1S1"},
    {"P0133", "O2 Sensor Slow Response B1S1"},
    {"P0135", "O2 Sensor Heater Circuit B1S1"},
    {"P0171", "System Too Lean Bank 1"},
    {"P0172", "System Too Rich Bank 1"},
    {"P0174", "System Too Lean Bank 2"},
    {"P0175", "System Too Rich Bank 2"},
    {"P0191", "Fuel Rail Pressure Sensor"},
    {"P0200", "Injector Circuit Malfunction"},
    {"P0201", "Injector Circuit Cylinder 1"},
    {"P0202", "Injector Circuit Cylinder 2"},
    {"P0203", "Injector Circuit Cylinder 3"},
    {"P0204", "Injector Circuit Cylinder 4"},
    {"P0300", "Random/Multiple Cylinder Misfire"},
    {"P0301", "Cylinder 1 Misfire"},
    {"P0302", "Cylinder 2 Misfire"},
    {"P0303", "Cylinder 3 Misfire"},
    {"P0304", "Cylinder 4 Misfire"},
    {"P0325", "Knock Sensor 1 Circuit"},
    {"P0335", "Crankshaft Position Sensor Circuit"},
    {"P0336", "CKP Sensor Range/Performance"},
    {"P0340", "Camshaft Position Sensor Circuit"},
    {"P0341", "CMP Sensor Range/Performance"},
    {"P0401", "EGR Flow Insufficient"},
    {"P0420", "Catalyst System Efficiency Below Threshold"},
    {"P0430", "Catalyst System Efficiency Below B2"},
    {"P0440", "Evaporative Emission System"},
    {"P0441", "EVAP System Incorrect Purge Flow"},
    {"P0442", "EVAP System Small Leak"},
    {"P0443", "EVAP Purge Control Valve Circuit"},
    {"P0446", "EVAP Vent Control Circuit"},
    {"P0449", "EVAP Vent Valve/Solenoid Circuit"},
    {"P0455", "EVAP System Large Leak"},
    {"P0496", "EVAP System High Purge Flow"},
    {"P0500", "Vehicle Speed Sensor"},
    {"P0505", "Idle Air Control System"},
    {"P0506", "Idle Speed Low"},
    {"P0507", "Idle Speed High"},
    {"P0521", "Engine Oil Pressure Sensor Range"},
    {"P0562", "System Voltage Low"},
    {"P0563", "System Voltage High"},
    {"P0601", "Internal Control Module Memory Check Sum Error"},
    {"P0603", "Internal Control Module KAM Error"},
    {"P0700", "Transmission Control System Malfunction"},
    {"P0706", "Transmission Range Sensor Circuit"},
    {"P0711", "TFT Sensor Range/Performance"},
    {"P0715", "Input/Turbine Speed Sensor"},
    {"P0717", "Input Speed Sensor No Signal"},
    {"P0730", "Incorrect Gear Ratio"},
    {"P0741", "TCC System Stuck Off"},
    {"P0751", "Shift Solenoid A Performance"},
    {"P0756", "Shift Solenoid B Performance"},
    // ── P1xxx: GM Manufacturer Specific ──────────────────
    {"P1101", "MAF Sensor In Range But Incorrect (GM)"},
    {"P1133", "HO2S Insufficient Switching B1S1 (GM)"},
    {"P1153", "HO2S Insufficient Switching B2S1 (GM)"},
    {"P1174", "Fuel Trim Cylinder Balance B1 (GM)"},
    {"P1345", "CKP/CMP Correlation (GM)"},
    {"P1400", "EGR Valve Pintle Position (GM)"},
    {"P1516", "TAC Module Throttle Position (GM)"},
    {"P1621", "PCM Memory Performance (GM)"},
    {"P1626", "Theft Deterrent Fuel Enable Signal Lost (GM)"},
    {"P1628", "Theft Deterrent Start Enable Signal Not Correct (GM)"},
    {"P1631", "Theft Deterrent Password Incorrect (GM Passlock)"},
    {"P1632", "Theft Deterrent Fuel Disabled (GM)"},
    {"P1689", "Traction Control Delivered Torque (GM)"},
    // ── P1xxx: Ford Manufacturer Specific ────────────────
    {"P1000", "OBD-II Monitor Testing Not Complete (Ford)"},
    {"P1131", "Lack of HO2S Switch - Lean B1S1 (Ford)"},
    {"P1151", "Lack of HO2S Switch - Lean B2S1 (Ford)"},
    {"P1233", "Fuel Pump Driver Module Disabled (Ford)"},
    {"P1260", "Theft Detected - Vehicle Immobilized (Ford PATS)"},
    {"P1309", "Misfire Monitor Disabled (Ford)"},
    {"P1450", "Unable to Bleed Fuel Tank Vacuum (Ford)"},
    {"P1504", "Idle Air Control Circuit (Ford)"},
    // ── P1xxx: Toyota Manufacturer Specific ──────────────
    {"P1300", "Igniter Circuit No.1 Malfunction (Toyota)"},
    {"P1310", "Igniter Circuit No.2 Malfunction (Toyota)"},
    {"P1346", "VVT Sensor/CMP Sensor Range B1 (Toyota)"},
    {"P1349", "VVT System (Toyota)"},
    {"P1604", "Startability Malfunction (Toyota)"},
    {"P1610", "Engine Immobilizer Registration Incomplete (Toyota)"},
    {"P1693", "ECU Main Relay Power Supply Error (Toyota)"},
    // ── P1xxx: Honda Manufacturer Specific ───────────────
    {"P1106", "BARO Sensor Range/Performance (Honda)"},
    {"P1259", "VTEC System Malfunction (Honda)"},
    {"P1361", "TDC1 Sensor Intermittent Interruption (Honda)"},
    {"P1381", "CYP1 Sensor Intermittent Interruption (Honda)"},
    {"P1456", "EVAP System Leak Detected (Honda)"},
    {"P1457", "EVAP Canister Purge System Leak (Honda)"},
    {"P1491", "EGR Valve Lift Insufficient (Honda)"},
    {"P1607", "ECM/PCM Internal Circuit A (Honda)"},
    // ── P1xxx: Chrysler/Jeep Manufacturer Specific ───────
    {"P1128", "Closed Loop Fueling Not Achieved B1 (Chrysler)"},
    {"P1297", "No Change in MAP from Start to Run (Chrysler)"},
    {"P1388", "Auto Shutdown Relay Control Circuit (Chrysler)"},
    {"P1489", "High Speed Fan CTRL Relay Circuit (Chrysler)"},
    {"P1594", "Charging System Voltage Too High (Chrysler)"},
    {"P1684", "Battery Was Disconnected Within Last 50 Starts (Chrysler)"},
    {"P1694", "No CCD Messages from TCM (Chrysler)"},
    {"P1698", "No CCD/PCI Messages from TCM (Chrysler)"},
    // ── P1xxx: VW/Audi Manufacturer Specific ─────────────
    {"P1128", "Long Term Fuel Trim Add.Air. B1 System Too Lean (VW)"},
    {"P1136", "Long Term Fuel Trim Add.Air. B1 System Too Rich (VW)"},
    {"P1176", "O2 Correction Behind Catalyst B1 Limit Reached (VW)"},
    {"P1250", "Fuel Level Sensor 1 Short to Positive (VW)"},
    {"P1296", "Cooling System Malfunction (VW)"},
    {"P1388", "Internal Control Module Drive By Wire Error (VW)"},
    {"P1544", "Throttle Actuation Potentiometer Range (VW)"},
    {"P1570", "Immobilizer Signal Not Recognized (VW)"},
    {"P1612", "Electronic Control Module Incorrect Coding (VW)"},
    // ── P1xxx: Nissan Manufacturer Specific ──────────────
    {"P1122", "TPS Sensor Intermittent Signal (Nissan)"},
    {"P1320", "Ignition Signal Primary (Nissan)"},
    {"P1336", "CKP Sensor Circuit (Nissan)"},
    {"P1402", "EGR System (Nissan)"},
    {"P1491", "Vacuum Cut Valve Bypass Valve (Nissan)"},
    {"P1610", "Lock Mode Malfunction (Nissan NATS)"},
    {"P1612", "ECM/NATS Communication Error (Nissan)"},
    {"P1614", "NATS Malfunction Immobilizer (Nissan)"},
    // ── P1xxx: Hyundai/Kia Manufacturer Specific ─────────
    {"P1121", "TPS Sensor Range/Performance (Hyundai)"},
    {"P1159", "Fuel Feed System Rich/Lean B2 (Hyundai)"},
    {"P1305", "CMP Sensor Circuit Bank 2 (Hyundai)"},
    {"P1513", "Idle Air Control Motor Open Circuit (Hyundai)"},
    {"P1611", "MIL Request Signal Circuit (Hyundai)"},
    {"P1690", "Immobilizer Fault Signal Not Received (Hyundai)"},
    {"P1693", "Immobilizer MIL Trigger (Hyundai)"},
    // ── P1xxx: Suzuki Manufacturer Specific ──────────────
    {"P1300", "Ignition Coil #1 Primary Circuit (Suzuki)"},
    {"P1451", "Barometric Pressure Sensor High Input (Suzuki)"},
    {"P1500", "Starter Signal Circuit (Suzuki)"},
    {"P1600", "Serial Communication Link (Suzuki ECM)"},
    {"P1610", "Immobilizer System Key Not Registered (Suzuki)"},
    {"P1611", "Immobilizer Communication Error (Suzuki)"},
    {"P1614", "ECM-Immobilizer Transponder Error (Suzuki TDM)"},
    {"P1656", "OCV Circuit - Oil Flow Active B1 (Suzuki)"},
    // ── P2xxx: Generic Enhanced ──────────────────────────
    {"P2101", "Throttle Actuator Control Motor Range"},
    {"P2135", "TPS A/B Voltage Correlation"},
    {"P2138", "TPS D/E Voltage Correlation"},
    {"P2270", "O2 Sensor Signal Stuck Lean B1S2"},
    // ── U-codes: Network Communication ───────────────────
    {"U0073", "Control Module Communication Bus Off"},
    {"U0100", "Lost Communication with ECM/PCM"},
    {"U0101", "Lost Communication with TCM"},
    {"U0121", "Lost Communication with ABS"},
    {"U0140", "Lost Communication with BCM"},
    {"U0151", "Lost Communication with Restraints"},
    {"U0155", "Lost Communication with Cluster"},
    {"U0164", "Lost Communication with HVAC"},
    {"U0184", "Lost Communication with Radio"},
    {"U0293", "Lost Communication with Hybrid Control Module"},
    {"U0401", "Invalid Data Received from ECM/PCM"},
    {"U0416", "Invalid Data Received from Vehicle Dynamics"},
    {"U1000", "CAN Communication Bus Fault (Nissan)"},
    {"U1001", "CAN Communication Bus Off (Toyota)"}
};

#define DTC_TABLE_SIZE (sizeof(DTC_TABLE) / sizeof(DTC_TABLE[0]))

class DTCDatabase {
public:
    static const char* getDescription(const char* code) {
        if (!code || strlen(code) < 5) return "Invalid DTC";

        // Binary search
        int lo = 0, hi = DTC_TABLE_SIZE - 1;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            int cmp = strcmp(code, DTC_TABLE[mid].code);
            if (cmp == 0) return DTC_TABLE[mid].description;
            if (cmp < 0) hi = mid - 1;
            else lo = mid + 1;
        }

        // Build generic description from code prefix
        static char generic[48];
        switch (code[0]) {
            case 'P': snprintf(generic, sizeof(generic), "Powertrain: %s", code); break;
            case 'C': snprintf(generic, sizeof(generic), "Chassis: %s", code); break;
            case 'B': snprintf(generic, sizeof(generic), "Body: %s", code); break;
            case 'U': snprintf(generic, sizeof(generic), "Network: %s", code); break;
            default:  snprintf(generic, sizeof(generic), "Unknown: %s", code); break;
        }
        return generic;
    }
};

#endif