#ifndef CAN_MONITOR_H
#define CAN_MONITOR_H

#include <Arduino.h>
#include <vector>
#include <string>

// Structs for CAN monitoring
struct CANPacket {
    uint32_t id;
    uint8_t dlc;
    uint32_t timestamp;
    uint8_t data[8];
    uint16_t count;
};

struct CANModule {
    uint32_t id;
    uint32_t first_seen;
    uint32_t last_seen;
    uint16_t packet_count;
    uint16_t period_ms;
    String name;
};

struct KnownModule {
    uint32_t id;
    const char* name;
    uint16_t period_ms;
};

// Known modules database
#define KNOWN_MODULES_COUNT 10
static const KnownModule KNOWN_MODULES[KNOWN_MODULES_COUNT] = {
    {0x241, "BCM Request", 100},
    {0x641, "TDM Response", 150},
    {0x621, "Presence/Wake-up", 1000},
    {0x1F9, "Security Status", 100},
    {0xF8, "Immobilizer", 200},
    {0x7E0, "Engine ECU", 10},
    {0x7E2, "Engine ECU Response", 10},
    {0x720, "ABS", 50},
    {0x745, "ESP", 50},
    {0x760, "SRS", 100}
};

class CANMonitor {
public:
    CANMonitor();
    void startCapture();
    void capturePacket(uint32_t id, uint8_t *data, uint8_t len, uint8_t bus);
    void resetCapture();
    void stopCapture();
    uint16_t getPacketCount();
    uint16_t getUniqueIDs();
    uint32_t getCaptureDuration();
    void identifyModuleByID(uint32_t id);
    void analyzePatterns();
    void identifyModules();
    uint16_t calculatePeriod(uint32_t id);
    bool isRecurringPattern(uint32_t id);
    void printCapturedPackets();
    void printIdentifiedModules();
    void printStatistics();
    void printSuggestedValidationMessage();
    void generateReport();

private:
    bool capturing_;
    uint32_t capture_start_;
    uint16_t packet_count_;
    uint16_t unique_ids_;
    std::vector<CANPacket> packets_;
    std::vector<CANModule> modules_;
};

#endif