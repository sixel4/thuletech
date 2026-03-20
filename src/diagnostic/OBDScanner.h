/*
 * OBDScanner.h — Real OBD-II Scanner
 * ThuleTech HackTools v4.0
 *
 * Uses CAN (single frame) + IsoTP (multi-frame VIN/DTCs)
 */
#ifndef OBD_SCANNER_H
#define OBD_SCANNER_H

#include <Arduino.h>
#include "drivers/CAN_Driver.h"
#include "core/IsoTP.h"

class OBDScanner {
public:
    OBDScanner(CANDriver *can, IsoTP *isotp);

    // ── Sensor reads (single-frame OBD-II Mode 01) ─────────
    bool readRPM(float &value);            // PID 0x0C
    bool readSpeed(float &value);          // PID 0x0D
    bool readMAF(float &value);            // PID 0x10
    bool readBatteryVoltage(float &value); // PID 0x42 (real)
    bool readFuelLevel(float &value);      // PID 0x2F
    bool readIntakeTemp(float &value);     // PID 0x0F
    bool readOilTemp(float &value);        // PID 0x5C (real)
    bool readCoolantTemp(float &value);    // PID 0x05
    bool readThrottlePos(float &value);    // PID 0x11
    bool readEngineLoad(float &value);     // PID 0x04

    // ── Multi-frame operations (IsoTP) ─────────────────────
    bool readVIN(char* vin);                                    // Mode 09 PID 02
    uint8_t readDTCs(char dtcs[][6], uint8_t max);              // Mode 03
    bool clearDTCs();                                           // Mode 04

    // ── PID support (single frame + bitmap) ────────────────
    uint8_t querySupportedPIDs(uint32_t* b0, uint32_t* b2, uint32_t* b4);
    bool isPIDSupported(uint8_t pid);

    // ── Connection ─────────────────────────────────────────
    bool autoDetectProtocol();
    String getProtocolName();
    bool isConnected();       // Retorna estado cacheado (sin query CAN)
    bool liveCheck();         // Query real PID $00 — usar con BusQueue pausado

    // ── Cached data ────────────────────────────────────────
    uint32_t supportedPIDs_[3] = {0, 0, 0}; // 0x00, 0x20, 0x40
    bool     pidsQueried_ = false;

private:
    CANDriver *can_;
    IsoTP     *isotp_;
    String     protocolName_;
    bool       connected_ = false;

    // Generic single-frame PID read
    bool readPID(uint8_t pid, uint8_t* resp, uint8_t &respLen);
};

#endif