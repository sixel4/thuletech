#include "KeyProtocol.h"

KeyProtocol::KeyProtocol() : key_len_(0), request_id_(0x241), response_id_(0x641) {
    memset(key_, 0, sizeof(key_));
    // NVS load se hace explícitamente desde main.cpp después de init
}

KeyProtocol::~KeyProtocol() {
    prefs_.end();
}

void KeyProtocol::setKey(const uint8_t *key, uint8_t len) {
    if (len > sizeof(key_)) len = sizeof(key_);
    memcpy(key_, key, len);
    key_len_ = len;
}

bool KeyProtocol::getKey(uint8_t *out_key, uint8_t &len) {
    if (!hasKey()) return false;
    memcpy(out_key, key_, key_len_);
    len = key_len_;
    return true;
}

bool KeyProtocol::hasKey() {
    return key_len_ > 0;
}

void KeyProtocol::setMapping(uint32_t request_id, uint32_t response_id) {
    request_id_ = request_id;
    response_id_ = response_id;
}

void KeyProtocol::getMapping(uint32_t &request_id, uint32_t &response_id) {
    request_id = request_id_;
    response_id = response_id_;
}

bool KeyProtocol::saveToNVS() {
    if (!prefs_.begin("tdm", false)) return false;
    prefs_.putBytes("key", key_, key_len_);
    prefs_.putUShort("klen", key_len_);
    prefs_.putUInt("req", request_id_);
    prefs_.putUInt("resp", response_id_);
    prefs_.end();
    return true;
}

bool KeyProtocol::loadFromNVS() {
    if (!prefs_.begin("tdm", true)) return false;
    uint16_t klen = prefs_.getUShort("klen", 0);
    if (klen > 0 && klen <= (int)sizeof(key_)) {
        prefs_.getBytes("key", key_, klen);
        key_len_ = klen;
    } else {
        key_len_ = 0;
    }
    request_id_ = prefs_.getUInt("req", request_id_);
    response_id_ = prefs_.getUInt("resp", response_id_);
    prefs_.end();
    return true;
}

void KeyProtocol::clear() {
    memset(key_, 0, sizeof(key_));
    key_len_ = 0;
    if (prefs_.begin("tdm", false)) {
        prefs_.clear();
        prefs_.end();
    }
}

void KeyProtocol::buildResponse(uint8_t *out_payload, uint8_t out_len) {
    // Default: place key at beginning and zero the rest
    memset(out_payload, 0x00, out_len);
    if (key_len_ == 0) return;
    uint8_t copy_len = (key_len_ > out_len) ? out_len : key_len_;
    memcpy(out_payload, key_, copy_len);
}
