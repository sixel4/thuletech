#ifndef RFID_MODULE_H
#define RFID_MODULE_H

#include <Arduino.h>

class RFIDModule {
public:
    RFIDModule();
    void begin();
    bool isDataAvailable();
    bool readTag(uint8_t *rfid_id, uint8_t id_len);
    bool parseFrame(uint8_t *frame_data, uint8_t *rfid_id);
    uint16_t calculateChecksum(uint8_t *data, uint8_t len);
    void printLastTag();
private:
    uint8_t last_tag_[4];
    unsigned long last_read_time_;
};

#endif