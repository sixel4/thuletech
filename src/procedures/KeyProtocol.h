#ifndef KEY_PROTOCOL_H
#define KEY_PROTOCOL_H

#include <Arduino.h>
#include <Preferences.h>

class KeyProtocol {
public:
    KeyProtocol();
    ~KeyProtocol();

    // Key ID (arbitrariamente 4 bytes, pero puede ampliarse)
    void setKey(const uint8_t *key, uint8_t len = 4);
    bool getKey(uint8_t *out_key, uint8_t &len);
    bool hasKey();

    // Mapping request/response IDs
    void setMapping(uint32_t request_id, uint32_t response_id);
    void getMapping(uint32_t &request_id, uint32_t &response_id);

    // Persistencia
    bool saveToNVS();
    bool loadFromNVS();
    void clear();

    // Produce payload response (fill 8 bytes buffer with key inserted at offset)
    void buildResponse(uint8_t *out_payload, uint8_t out_len);

private:
    Preferences prefs_;
    uint8_t key_[8];
    uint8_t key_len_;
    uint32_t request_id_;
    uint32_t response_id_;
};

#endif
