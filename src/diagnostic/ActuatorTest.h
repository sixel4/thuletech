/*
 * ActuatorTest.h — Real Actuator Control via UDS IOControlByIdentifier
 * ThuleTech HackTools v4.0
 *
 * Each method sends real UDS service 0x2F commands to the ECU.
 * Short-term control with automatic return-to-ECU after timeout.
 */
#ifndef ACTUATOR_TEST_H
#define ACTUATOR_TEST_H

#include <Arduino.h>
#include "core/UDSClient.h"

// IO Control Parameters (ISO 14229)
#define IOCP_RETURN_TO_ECU  0x00
#define IOCP_RESET           0x01
#define IOCP_FREEZE          0x02
#define IOCP_SHORT_TERM     0x03

// Common GM actuator DIDs
#define DID_COOLING_FAN   0x0100
#define DID_HORN          0x0101
#define DID_DOOR_LOCKS    0x0102
#define DID_FUEL_PUMP     0x0103
#define DID_INJECTOR_1    0x0110
#define DID_ABS_PUMP      0x0120
#define DID_STARTER       0x0130
#define DID_AC_CLUTCH     0x0140

struct ActuatorResult {
    bool success;
    uint8_t nrc;      // 0 = ok, else NRC code
    uint32_t duration; // actual test duration ms
};

class ActuatorTest {
public:
    ActuatorTest(UDSClient *uds) : uds_(uds) {}

    // Must be in extended session first!
    bool prepareSession() {
        return uds_->diagnosticSessionControl(UDS_SESSION_EXTENDED);
    }

    ActuatorResult testCoolingFan(uint8_t speed) {
        uint8_t data[1] = { speed };
        return runActuator(DID_COOLING_FAN, data, 1, 3000);
    }

    ActuatorResult testHorn(uint32_t durationSec) {
        uint8_t data[1] = { (uint8_t)durationSec };
        uint32_t ms = durationSec * 1000;
        if (ms > 5000) ms = 5000; // safety cap
        return runActuator(DID_HORN, data, 1, ms);
    }

    ActuatorResult testDoorLocks(bool lock) {
        uint8_t data[1] = { (uint8_t)(lock ? 0x01 : 0x02) };
        return runActuator(DID_DOOR_LOCKS, data, 1, 2000);
    }

    ActuatorResult testFuelPump(uint32_t durationSec) {
        uint8_t data[1] = { (uint8_t)durationSec };
        uint32_t ms = durationSec * 1000;
        if (ms > 10000) ms = 10000;
        return runActuator(DID_FUEL_PUMP, data, 1, ms);
    }

    ActuatorResult testInjector(uint8_t cylinder, uint8_t pulses) {
        uint16_t did = DID_INJECTOR_1 + (cylinder - 1);
        uint8_t data[1] = { pulses };
        return runActuator(did, data, 1, 3000);
    }

    ActuatorResult bleedABSPump(uint8_t durationSec) {
        uint8_t data[1] = { durationSec };
        uint32_t ms = (uint32_t)durationSec * 1000;
        if (ms > 30000) ms = 30000;
        return runActuator(DID_ABS_PUMP, data, 1, ms);
    }

    ActuatorResult testACClutch(bool engage) {
        uint8_t data[1] = { (uint8_t)(engage ? 0x01 : 0x00) };
        return runActuator(DID_AC_CLUTCH, data, 1, 5000);
    }

    // Return actuator to ECU control
    bool returnToECU(uint16_t did) {
        return uds_->ioControlByIdentifier(did, IOCP_RETURN_TO_ECU, nullptr, 0);
    }

    // Discover which actuator DIDs respond
    uint8_t discoverActuators(uint16_t* foundDIDs, uint8_t maxDIDs) {
        uint8_t count = 0;
        // Probe common GM actuator DID range
        uint16_t candidates[] = {
            DID_COOLING_FAN, DID_HORN, DID_DOOR_LOCKS, DID_FUEL_PUMP,
            DID_INJECTOR_1, DID_INJECTOR_1+1, DID_INJECTOR_1+2, DID_INJECTOR_1+3,
            DID_ABS_PUMP, DID_STARTER, DID_AC_CLUTCH
        };
        for (uint8_t i = 0; i < sizeof(candidates)/sizeof(candidates[0]) && count < maxDIDs; i++) {
            // Try to freeze (non-destructive probe)
            if (uds_->ioControlByIdentifier(candidates[i], IOCP_FREEZE, nullptr, 0)) {
                foundDIDs[count++] = candidates[i];
                uds_->ioControlByIdentifier(candidates[i], IOCP_RETURN_TO_ECU, nullptr, 0);
            } else if (uds_->getLastNRC() != 0x31 && uds_->getLastNRC() != 0x11) {
                // Got a response other than "out of range" or "not supported" → it exists
                foundDIDs[count++] = candidates[i];
            }
        }
        return count;
    }

private:
    UDSClient *uds_;

    ActuatorResult runActuator(uint16_t did, uint8_t* data, uint8_t len, uint32_t holdMs) {
        ActuatorResult r = {false, 0, 0};
        uint32_t start = millis();

        // Short-term adjustment
        if (!uds_->ioControlByIdentifier(did, IOCP_SHORT_TERM, data, len)) {
            r.nrc = uds_->getLastNRC();
            return r;
        }

        // Hold for specified duration
        r.success = true;
        delay(holdMs);

        // Return to ECU control
        uds_->ioControlByIdentifier(did, IOCP_RETURN_TO_ECU, nullptr, 0);

        r.duration = millis() - start;
        return r;
    }
};

#endif