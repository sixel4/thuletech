/*
 * ICanBus.h — Abstract CAN Bus Interface
 * ThuleTech HackTools v5.5
 *
 * Permite que IsoTP y UDSClient trabajen con cualquier driver CAN
 * (MCP2515 HS CAN 500k o TJA1054T SWCAN 33.3k).
 */
#ifndef ICAN_BUS_H
#define ICAN_BUS_H

#include <Arduino.h>

class ICanBus {
public:
    virtual bool sendMessage(uint32_t id, uint8_t *data, uint8_t len) = 0;
    virtual bool readMessage(uint32_t &id, uint8_t *data, uint8_t &len) = 0;
    virtual bool isInitialized() = 0;
    // Suppress per-frame RX logging during IsoTP operations (default no-op)
    virtual void setSuppressLog(bool) {}
    virtual ~ICanBus() = default;
};

#endif
