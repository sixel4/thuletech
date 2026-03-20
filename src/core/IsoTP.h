/*
 * IsoTP.h — ISO 15765-2 Transport Protocol (Real Implementation)
 * ThuleTech HackTools v4.0
 *
 * Segmentación/reensamblaje de mensajes UDS multi-frame sobre CAN (MCP2515).
 * SF (<=7B), FF+CF (multi-frame), FC (flow control)
 */
#ifndef ISOTP_H
#define ISOTP_H

#include <Arduino.h>
#include <functional>
#include "core/ICanBus.h"

// Callback para frames no-diagnósticos capturados durante IsoTP receive
typedef std::function<void(uint32_t id, const uint8_t* data, uint8_t len)> IsoTPPassthroughFn;

#define ISOTP_SF   0x00
#define ISOTP_FF   0x10
#define ISOTP_CF   0x20
#define ISOTP_FC   0x30

#define FC_CTS     0x00
#define FC_WAIT    0x01
#define FC_OVFLW   0x02

#define ISOTP_TIMEOUT_FC   1000
#define ISOTP_TIMEOUT_CF   1000
#define ISOTP_DEFAULT_BS   0
#define ISOTP_DEFAULT_STMIN 10
#define ISOTP_MAX_DATA     512

class IsoTP {
public:
    IsoTP(ICanBus *can) : can_(can) {
        memset(rxBuf_, 0, sizeof(rxBuf_));
    }

    // Callback para reenviar frames broadcast capturados durante receive()
    void setPassthroughCallback(IsoTPPassthroughFn fn) { passthroughFn_ = fn; }

    void update() {}

    // ── Enviar datos con segmentación automática ───────────────────────
    bool send(uint32_t txId, const uint8_t* data, uint16_t len, uint32_t rxId = 0) {
        if (!can_ || len == 0 || len > ISOTP_MAX_DATA) return false;

        // Single Frame
        if (len <= 7) {
            uint8_t frame[8] = {};
            frame[0] = (ISOTP_SF | (len & 0x0F));
            memcpy(&frame[1], data, len);
            return can_->sendMessage(txId, frame, 8);
        }

        // First Frame
        uint8_t ff[8] = {};
        ff[0] = (ISOTP_FF | ((len >> 8) & 0x0F));
        ff[1] = (len & 0xFF);
        memcpy(&ff[2], data, 6);
        if (!can_->sendMessage(txId, ff, 8)) return false;

        // Esperar Flow Control
        uint8_t blockSize = 0;
        uint8_t stMin = ISOTP_DEFAULT_STMIN;
        if (rxId != 0) {
            if (!waitFlowControl(rxId, blockSize, stMin)) return false;
        } else {
            delay(ISOTP_DEFAULT_STMIN);
        }

        // Consecutive Frames
        uint16_t offset = 6;
        uint8_t seqNum = 1;
        uint8_t blockCount = 0;

        while (offset < len) {
            uint8_t cf[8] = {};
            cf[0] = (ISOTP_CF | (seqNum & 0x0F));
            uint16_t remaining = len - offset;
            uint8_t copyLen = (remaining > 7) ? 7 : remaining;
            memcpy(&cf[1], &data[offset], copyLen);
            if (!can_->sendMessage(txId, cf, 8)) return false;

            offset += copyLen;
            seqNum = (seqNum + 1) & 0x0F;
            blockCount++;

            if (blockSize > 0 && blockCount >= blockSize && offset < len) {
                if (rxId != 0) {
                    if (!waitFlowControl(rxId, blockSize, stMin)) return false;
                }
                blockCount = 0;
            }
            if (stMin > 0 && offset < len) delay(stMin);
        }
        return true;
    }

    // ── Recibir datos con reensamblaje automático ──────────────────────
    bool receive(uint32_t rxId, uint8_t* buffer, uint16_t* bufLen,
                 uint32_t timeout = 2000, uint32_t txId = 0) {
        if (!can_ || !buffer || !bufLen) return false;
        uint16_t maxLen = *bufLen;
        *bufLen = 0;
        uint32_t t0 = millis();

        while ((millis() - t0) < timeout) {
            uint32_t id; uint8_t data[8], len;
            if (can_->readMessage(id, data, len)) {
                if (id != rxId) {
                    // Reenviar frame broadcast a feedFrame en vez de descartarlo
                    if (passthroughFn_) passthroughFn_(id, data, len);
                    continue;
                }
                uint8_t frameType = data[0] & 0xF0;

                // Single Frame
                if (frameType == ISOTP_SF) {
                    uint8_t sfLen = data[0] & 0x0F;
                    if (sfLen == 0 || sfLen > 7 || sfLen > maxLen) return false;
                    memcpy(buffer, &data[1], sfLen);
                    *bufLen = sfLen;
                    return true;
                }

                // First Frame → recibir CFs
                if (frameType == ISOTP_FF) {
                    uint16_t totalLen = ((data[0] & 0x0F) << 8) | data[1];
                    if (totalLen > maxLen || totalLen > ISOTP_MAX_DATA) return false;
                    memcpy(rxBuf_, &data[2], 6);
                    uint16_t received = 6;

                    if (txId != 0) sendFlowControl(txId, FC_CTS, ISOTP_DEFAULT_BS, ISOTP_DEFAULT_STMIN);

                    uint8_t expectedSeq = 1;
                    uint32_t cfStart = millis();
                    while (received < totalLen && (millis() - cfStart) < ISOTP_TIMEOUT_CF) {
                        if (can_->readMessage(id, data, len)) {
                            if (id != rxId) {
                                if (passthroughFn_) passthroughFn_(id, data, len);
                                continue;
                            }
                            if ((data[0] & 0xF0) != ISOTP_CF) continue;                            // Validar número de secuencia CF
                            uint8_t actualSeq = data[0] & 0x0F;
                            if (actualSeq != expectedSeq) continue;                            uint16_t remaining = totalLen - received;
                            uint8_t copyLen = (remaining > 7) ? 7 : remaining;
                            if ((received + copyLen) <= ISOTP_MAX_DATA)
                                memcpy(&rxBuf_[received], &data[1], copyLen);
                            received += copyLen;
                            expectedSeq = (expectedSeq + 1) & 0x0F;
                            cfStart = millis();
                        }
                    }
                    if (received >= totalLen) {
                        uint16_t copyLen = (totalLen > maxLen) ? maxLen : totalLen;
                        memcpy(buffer, rxBuf_, copyLen);
                        *bufLen = copyLen;
                        return true;
                    }
                    return false;
                }
            }
            delay(1);
        }
        return false;
    }

    // ── Send + Receive combinado ───────────────────────────────────────
    bool sendAndReceive(uint32_t txId, const uint8_t* txData, uint16_t txLen,
                        uint32_t rxId, uint8_t* rxData, uint16_t* rxLen,
                        uint32_t timeout = 2000) {
        // Suppress per-frame RX logging during IsoTP (avoid broadcast flood in serial)
        can_->setSuppressLog(true);
        flushRx(50);
        if (!send(txId, txData, txLen, rxId)) {
            Serial.printf("[IsoTP] ✗ send() falló → TX:0x%03X\n", txId);
            can_->setSuppressLog(false);
            return false;
        }
        Serial.printf("[IsoTP] ✓ send() OK → esperando RX:0x%03X (%lums)\n", rxId, timeout);
        // FC debe ir a la ECU física, NO al broadcast 0x7DF
        uint32_t fcTxId = (txId == 0x7DF) ? (rxId - 8) : txId;
        uint32_t t0 = millis();
        bool ok = receive(rxId, rxData, rxLen, timeout, fcTxId);
        uint32_t elapsed = millis() - t0;
        can_->setSuppressLog(false);
        if (!ok) {
            Serial.printf("[IsoTP] ✗ receive() timeout — 0 frames en %lums de RX:0x%03X\n",
                elapsed, rxId);
        } else {
            Serial.printf("[IsoTP] ✓ receive() OK — %u bytes en %lums de RX:0x%03X\n",
                *rxLen, elapsed, rxId);
        }
        return ok;
    }

    void setDefaultIDs(uint32_t tx, uint32_t rx) { defaultTxId_ = tx; defaultRxId_ = rx; }
    ICanBus* getCAN() { return can_; }

private:
    ICanBus *can_;
    uint8_t rxBuf_[ISOTP_MAX_DATA];
    uint32_t defaultTxId_ = 0x7E0;
    uint32_t defaultRxId_ = 0x7E8;
    IsoTPPassthroughFn passthroughFn_ = nullptr;

    bool waitFlowControl(uint32_t rxId, uint8_t &blockSize, uint8_t &stMin) {
        uint32_t t0 = millis();
        while ((millis() - t0) < ISOTP_TIMEOUT_FC) {
            uint32_t id; uint8_t data[8], len;
            if (can_->readMessage(id, data, len)) {
                if (id == rxId && (data[0] & 0xF0) == ISOTP_FC) {
                    uint8_t status = data[0] & 0x0F;
                    if (status == FC_OVFLW) return false;
                    if (status == FC_WAIT) { t0 = millis(); continue; }
                    blockSize = data[1];
                    stMin = data[2];
                    if (stMin > 127) stMin = 1;
                    if (stMin == 0) stMin = ISOTP_DEFAULT_STMIN;
                    return true;
                }
                // Frame no-FC: reenviar a feedFrame
                if (passthroughFn_) passthroughFn_(id, data, len);
            }
            delay(1);
        }
        return false;
    }

    bool sendFlowControl(uint32_t txId, uint8_t status, uint8_t bs, uint8_t stMin) {
        uint8_t fc[8] = {};
        fc[0] = (ISOTP_FC | (status & 0x0F));
        fc[1] = bs;
        fc[2] = stMin;
        return can_->sendMessage(txId, fc, 8);
    }

    void flushRx(uint32_t durationMs) {
        uint32_t t0 = millis();
        while ((millis() - t0) < durationMs) {
            uint32_t id; uint8_t data[8], len;
            if (!can_->readMessage(id, data, len)) {
                delay(1);
            } else {
                // Reenviar frames capturados durante flush
                if (passthroughFn_) passthroughFn_(id, data, len);
            }
        }
    }
};

#endif