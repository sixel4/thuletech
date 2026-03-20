/*
 * SensorRanges.h — Complete OBD-II Sensor Range Database
 * ThuleTech HackTools v4.0
 *
 * Defines normal/warning ranges for all supported PIDs.
 * Used by Motor Diagnostics for health assessment.
 */
#ifndef SENSOR_RANGES_H
#define SENSOR_RANGES_H

#include <Arduino.h>

struct SensorRange {
    uint8_t pid;
    const char* name;
    float normal_min;
    float normal_max;
    float warn_min;
    float warn_max;
    const char* unit;
    const char* category; // motor, transmission, body, etc.
};

#define SENSOR_RANGES_COUNT 14
static const SensorRange SENSOR_RANGES[SENSOR_RANGES_COUNT] = {
    {0x04, "Engine Load",      0,    100,    0,     85,  "%",    "motor"},
    {0x05, "Coolant Temp",   -40,    215,   70,    110,  "°C",   "motor"},
    {0x06, "STFT Bank 1",    -50,     50,  -25,     25,  "%",    "fuel"},
    {0x07, "LTFT Bank 1",    -50,     50,  -15,     15,  "%",    "fuel"},
    {0x0C, "RPM",              0,   8000,  600,   6500,  "rpm",  "motor"},
    {0x0D, "Speed",            0,    255,    0,    200,  "km/h", "motor"},
    {0x0F, "Intake Temp",    -40,    215,  -20,    100,  "°C",   "motor"},
    {0x10, "MAF",              0,    655,    0,    500,  "g/s",  "motor"},
    {0x11, "TPS",              0,    100,    0,     80,  "%",    "motor"},
    {0x2F, "Fuel Level",       0,    100,   10,    100,  "%",    "fuel"},
    {0x42, "Bat Voltage",      0,     65,  11.5f,  15,  "V",    "electrical"},
    {0x46, "Ambient Temp",   -40,    215,  -30,     60,  "°C",   "environment"},
    {0x5C, "Oil Temp",       -40,    210,   60,    130,  "°C",   "motor"},
    {0x67, "Coolant Temp 2", -40,    215,   70,    110,  "°C",   "motor"}
};

class SensorRanges {
public:
    // Find range info for a given PID
    static const SensorRange* find(uint8_t pid) {
        for (uint8_t i = 0; i < SENSOR_RANGES_COUNT; i++) {
            if (SENSOR_RANGES[i].pid == pid) return &SENSOR_RANGES[i];
        }
        return nullptr;
    }

    // Classify a value: 0=normal, 1=warning, 2=critical
    static uint8_t classify(uint8_t pid, float value) {
        const SensorRange* r = find(pid);
        if (!r) return 0;
        if (value < r->warn_min || value > r->warn_max) return 2; // critical
        if (value < r->normal_min || value > r->normal_max) return 1; // warning
        return 0; // normal
    }

    // Get status string
    static const char* statusString(uint8_t level) {
        switch (level) {
            case 0: return "OK";
            case 1: return "WARN";
            case 2: return "CRITICAL";
            default: return "UNKNOWN";
        }
    }
};

#endif