/*
 * UDSClient.h — Unified Diagnostic Services (ISO 14229) Real Implementation
 * ThuleTech HackTools v4.0+
 *
 * Servicios implementados:
 *  0x10 DiagnosticSessionControl
 *  0x11 ECUReset
 *  0x14 ClearDiagnosticInformation
 *  0x19 ReadDTCInformation
 *  0x22 ReadDataByIdentifier
 *  0x23 ReadMemoryByAddress
 *  0x27 SecurityAccess
 *  0x2E WriteDataByIdentifier
 *  0x2F IOControlByIdentifier
 *  0x31 RoutineControl
 *  0x3D WriteMemoryByAddress
 *  0x3E TesterPresent
 *  0x85 ControlDTCSetting
 */
#ifndef UDS_CLIENT_H
#define UDS_CLIENT_H

#include <Arduino.h>
#include "core/IsoTP.h"

// UDS Session types
#define UDS_SESSION_DEFAULT    0x01
#define UDS_SESSION_PROGRAMMING 0x02
#define UDS_SESSION_EXTENDED   0x03

// UDS Service IDs
#define UDS_SID_DIAG_SESSION   0x10
#define UDS_SID_ECU_RESET      0x11
#define UDS_SID_CLEAR_DTC      0x14
#define UDS_SID_READ_DTC       0x19
#define UDS_SID_READ_DID       0x22
#define UDS_SID_READ_MEM_ADDR  0x23
#define UDS_SID_SEC_ACCESS     0x27
#define UDS_SID_WRITE_DID      0x2E
#define UDS_SID_IO_CTRL        0x2F
#define UDS_SID_ROUTINE_CTRL   0x31
#define UDS_SID_REQ_DOWNLOAD   0x34
#define UDS_SID_REQ_UPLOAD     0x35
#define UDS_SID_TRANSFER_DATA  0x36
#define UDS_SID_TRANSFER_EXIT  0x37
#define UDS_SID_WRITE_MEM_ADDR 0x3D
#define UDS_SID_TESTER_PRESENT 0x3E
#define UDS_SID_DTC_SETTING    0x85

// UDS Negative Response
#define UDS_NRC_GENERAL_REJECT         0x10
#define UDS_NRC_SERVICE_NOT_SUPPORTED  0x11
#define UDS_NRC_SUBFUNCTION_NOT_SUPPORTED 0x12
#define UDS_NRC_BUSY_REPEAT            0x21
#define UDS_NRC_CONDITIONS_NOT_CORRECT 0x22
#define UDS_NRC_REQUEST_OUT_OF_RANGE   0x31
#define UDS_NRC_SECURITY_ACCESS_DENIED 0x33
#define UDS_NRC_INVALID_KEY            0x35
#define UDS_NRC_EXCEEDED_ATTEMPTS      0x36
#define UDS_NRC_RESPONSE_PENDING       0x78

#define UDS_TIMEOUT  3000
#define UDS_RX_BUF   256

class UDSClient {
public:
    UDSClient(IsoTP *isotp) : isotp_(isotp) {}

    void update() {
        // TesterPresent keep-alive
        if (keepAlive_ && (millis() - lastTesterPresent_) > 2000) {
            testerPresent(true); // suppressPositiveResponse
            lastTesterPresent_ = millis();
        }
    }

    void setTxRxIDs(uint32_t tx, uint32_t rx) { txId_ = tx; rxId_ = rx; }
    void setTimeout(uint32_t timeout) { timeout_ = timeout; }
    void setKeepAlive(bool on) { keepAlive_ = on; }
    
    // ── Raw ISO-TP passthrough (for GMLAN / custom services) ──────────
    // Sends arbitrary request bytes and returns raw response.
    // Does NOT validate SID or NRC — caller is responsible.
    bool rawSendReceive(const uint8_t* req, uint16_t reqLen,
                        uint8_t* resp, uint16_t* respLen) {
        return isotp_->sendAndReceive(txId_, req, reqLen, rxId_, resp, respLen, timeout_);
    }

    // Access underlying IsoTP for advanced use cases
    IsoTP* getIsoTP() { return isotp_; }

    uint32_t getTxId() const { return txId_; }
    uint32_t getRxId() const { return rxId_; }

    // ── 0x10 DiagnosticSessionControl ──────────────────────────────────
    bool diagnosticSessionControl(uint8_t session) {
        uint8_t req[2] = { UDS_SID_DIAG_SESSION, session };
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 2, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 2 && resp[0] == (UDS_SID_DIAG_SESSION + 0x40) && resp[1] == session) {
            currentSession_ = session;
            return true;
        }

        if (rLen >= 3 && resp[0] == 0x7F) { lastNRC_ = resp[2]; }
        return false;
    }

    // ── 0x11 ECUReset ──────────────────────────────────────────────────
    bool ecuReset(uint8_t resetType = 0x01) {
        uint8_t req[2] = { UDS_SID_ECU_RESET, resetType };
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 2, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 2 && resp[0] == (UDS_SID_ECU_RESET + 0x40)) return true;
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x22 ReadDataByIdentifier ──────────────────────────────────────
    bool readDataByIdentifier(uint16_t did, uint8_t* data, uint8_t* len) {
        uint8_t req[3] = { UDS_SID_READ_DID, (uint8_t)(did >> 8), (uint8_t)(did & 0xFF) };
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 3, rxId_, resp, &rLen, timeout_))
            return false;

        // Positive response: 0x62 + DID(2) + data
        if (rLen >= 3 && resp[0] == (UDS_SID_READ_DID + 0x40)) {
            uint16_t respDid = (resp[1] << 8) | resp[2];
            if (respDid == did) {
                uint16_t dataLen = rLen - 3;
                if (dataLen > 255) dataLen = 255;
                memcpy(data, &resp[3], dataLen);
                *len = (uint8_t)dataLen;
                return true;
            }
        }

        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        *len = 0;
        return false;
    }

    // ── 0x27 SecurityAccess ────────────────────────────────────────────
    bool requestSeed(uint8_t level, uint8_t* seed, uint8_t* len) {
        uint8_t req[2] = { UDS_SID_SEC_ACCESS, level };
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 2, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 2 && resp[0] == (UDS_SID_SEC_ACCESS + 0x40) && resp[1] == level) {
            uint16_t seedLen = rLen - 2;
            if (seedLen > 255) seedLen = 255;
            memcpy(seed, &resp[2], seedLen);
            *len = (uint8_t)seedLen;
            return true;
        }

        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        *len = 0;
        return false;
    }

    bool sendKey(uint8_t level, const uint8_t* key, uint8_t keyLen) {
        uint8_t req[34] = { UDS_SID_SEC_ACCESS, (uint8_t)(level + 1) };
        if (keyLen > 32) return false;
        memcpy(&req[2], key, keyLen);
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 2 + keyLen, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 2 && resp[0] == (UDS_SID_SEC_ACCESS + 0x40)) return true;
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x19 ReadDTCInformation ────────────────────────────────────────
    bool readDTCByStatusMask(uint8_t mask, uint8_t* data, uint8_t* len) {
        uint8_t req[3] = { UDS_SID_READ_DTC, 0x02, mask }; // sub=reportDTCByStatusMask
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 3, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 3 && resp[0] == (UDS_SID_READ_DTC + 0x40)) {
            uint16_t dataLen = rLen - 3;
            if (dataLen > 255) dataLen = 255;
            memcpy(data, &resp[3], dataLen);
            *len = (uint8_t)dataLen;
            return true;
        }

        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        *len = 0;
        return false;
    }

    // ── 0x14 ClearDiagnosticInformation ────────────────────────────────
    bool clearDiagnosticInformation(uint32_t group = 0xFFFFFF) {
        uint8_t req[4] = { UDS_SID_CLEAR_DTC,
            (uint8_t)((group >> 16) & 0xFF),
            (uint8_t)((group >> 8) & 0xFF),
            (uint8_t)(group & 0xFF) };
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 4, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 1 && resp[0] == (UDS_SID_CLEAR_DTC + 0x40)) return true;
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x2F IOControlByIdentifier ─────────────────────────────────────
    bool ioControlByIdentifier(uint16_t did, uint8_t ctrl, uint8_t* data, uint8_t len) {
        uint8_t req[36] = { UDS_SID_IO_CTRL, (uint8_t)(did >> 8), (uint8_t)(did & 0xFF), ctrl };
        if (len > 32) return false;
        if (data && len > 0) memcpy(&req[4], data, len);
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 4 + len, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 4 && resp[0] == (UDS_SID_IO_CTRL + 0x40)) return true;
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x3E TesterPresent ─────────────────────────────────────────────
    bool testerPresent(bool suppressResponse = false) {
        uint8_t req[2] = { UDS_SID_TESTER_PRESENT, (uint8_t)(suppressResponse ? 0x80 : 0x00) };

        if (suppressResponse) {
            return isotp_->send(txId_, req, 2, 0);
        }

        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);
        if (!isotp_->sendAndReceive(txId_, req, 2, rxId_, resp, &rLen, 1000))
            return false;

        return (rLen >= 2 && resp[0] == (UDS_SID_TESTER_PRESENT + 0x40));
    }

    // ── 0x31 RoutineControl ────────────────────────────────────────────
    bool routineControl(uint8_t subFunc, uint16_t routineId,
                        const uint8_t* optionRecord = nullptr, uint8_t optLen = 0) {
        uint8_t req[36] = { 0x31, subFunc, (uint8_t)(routineId >> 8), (uint8_t)(routineId & 0xFF) };
        if (optionRecord && optLen > 0 && optLen <= 32)
            memcpy(&req[4], optionRecord, optLen);
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 4 + optLen, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 4 && resp[0] == 0x71) return true;
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x2E WriteDataByIdentifier ────────────────────────────────────
    bool writeDataByIdentifier(uint16_t did, const uint8_t* data, uint8_t dataLen) {
        if (dataLen > 250) return false;
        uint8_t req[256];
        req[0] = UDS_SID_WRITE_DID;
        req[1] = (uint8_t)(did >> 8);
        req[2] = (uint8_t)(did & 0xFF);
        memcpy(&req[3], data, dataLen);
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 3 + dataLen, rxId_, resp, &rLen, timeout_))
            return false;

        // Positive response: 0x6E + DID(2)
        if (rLen >= 3 && resp[0] == (UDS_SID_WRITE_DID + 0x40)) {
            uint16_t respDid = (resp[1] << 8) | resp[2];
            if (respDid == did) return true;
        }
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x23 ReadMemoryByAddress ───────────────────────────────────────
    // addressAndLengthFormatIdentifier encodes sizes:
    //   high nibble = memorySize byte count, low nibble = memoryAddress byte count
    bool readMemoryByAddress(uint32_t address, uint16_t memSize,
                             uint8_t* data, uint16_t* dataLen,
                             uint8_t addrBytes = 3, uint8_t sizeBytes = 2) {
        if (addrBytes > 4 || sizeBytes > 4) return false;
        uint8_t req[10]; // SID + ALFID + addr(max4) + size(max4)
        uint8_t idx = 0;
        req[idx++] = UDS_SID_READ_MEM_ADDR;
        req[idx++] = (sizeBytes << 4) | addrBytes;
        // Address bytes (MSB first)
        for (int8_t i = addrBytes - 1; i >= 0; i--)
            req[idx++] = (address >> (i * 8)) & 0xFF;
        // Size bytes (MSB first)
        for (int8_t i = sizeBytes - 1; i >= 0; i--)
            req[idx++] = (memSize >> (i * 8)) & 0xFF;

        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);
        if (!isotp_->sendAndReceive(txId_, req, idx, rxId_, resp, &rLen, timeout_))
            return false;

        // Positive response: 0x63 + ALFID + data
        if (rLen >= 2 && resp[0] == (UDS_SID_READ_MEM_ADDR + 0x40)) {
            uint8_t respALFID = resp[1];
            uint8_t headerLen = 2; // SID + ALFID
            uint16_t payloadLen = rLen - headerLen;
            if (payloadLen > *dataLen) payloadLen = *dataLen;
            memcpy(data, &resp[headerLen], payloadLen);
            *dataLen = payloadLen;
            return true;
        }
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        *dataLen = 0;
        return false;
    }

    // ── 0x3D WriteMemoryByAddress ──────────────────────────────────────
    bool writeMemoryByAddress(uint32_t address, const uint8_t* data, uint16_t memSize,
                              uint8_t addrBytes = 3, uint8_t sizeBytes = 2) {
        if (addrBytes > 4 || sizeBytes > 4 || memSize > 240) return false;
        uint8_t req[256];
        uint8_t idx = 0;
        req[idx++] = UDS_SID_WRITE_MEM_ADDR;
        req[idx++] = (sizeBytes << 4) | addrBytes;
        for (int8_t i = addrBytes - 1; i >= 0; i--)
            req[idx++] = (address >> (i * 8)) & 0xFF;
        for (int8_t i = sizeBytes - 1; i >= 0; i--)
            req[idx++] = (memSize >> (i * 8)) & 0xFF;
        memcpy(&req[idx], data, memSize);
        idx += memSize;

        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);
        if (!isotp_->sendAndReceive(txId_, req, idx, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 2 && resp[0] == (UDS_SID_WRITE_MEM_ADDR + 0x40)) return true;
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x85 ControlDTCSetting ─────────────────────────────────────────
    bool controlDTCSetting(uint8_t subFunc) {
        uint8_t req[2] = { UDS_SID_DTC_SETTING, subFunc };
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 2, rxId_, resp, &rLen, timeout_))
            return false;

        if (rLen >= 2 && resp[0] == (UDS_SID_DTC_SETTING + 0x40) && resp[1] == subFunc) return true;
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x34 RequestDownload (ECU ← tester, write firmware to ECU) ─────
    // Returns maxBlockLen (max bytes per TransferData) on success
    bool requestDownload(uint32_t address, uint32_t memSize,
                         uint16_t* maxBlockLen,
                         uint8_t addrBytes = 4, uint8_t sizeBytes = 4,
                         uint8_t compression = 0, uint8_t encrypting = 0) {
        uint8_t req[12];
        uint8_t idx = 0;
        req[idx++] = UDS_SID_REQ_DOWNLOAD;
        req[idx++] = (compression << 4) | encrypting; // dataFormatIdentifier
        req[idx++] = (sizeBytes << 4) | addrBytes;     // addressAndLengthFormatIdentifier
        for (int8_t i = addrBytes - 1; i >= 0; i--)
            req[idx++] = (address >> (i * 8)) & 0xFF;
        for (int8_t i = sizeBytes - 1; i >= 0; i--)
            req[idx++] = (memSize >> (i * 8)) & 0xFF;

        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);
        if (!isotp_->sendAndReceive(txId_, req, idx, rxId_, resp, &rLen, timeout_ * 2))
            return false;

        if (rLen >= 3 && resp[0] == (UDS_SID_REQ_DOWNLOAD + 0x40)) {
            uint8_t lenFmt = resp[1]; // high nibble = num bytes for maxBlockLen
            uint8_t nBytes = (lenFmt >> 4) & 0x0F;
            uint16_t mbl = 0;
            for (uint8_t i = 0; i < nBytes && (2 + i) < rLen; i++)
                mbl = (mbl << 8) | resp[2 + i];
            *maxBlockLen = mbl;
            return true;
        }
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x35 RequestUpload (ECU → tester, read firmware from ECU) ──────
    bool requestUpload(uint32_t address, uint32_t memSize,
                       uint16_t* maxBlockLen,
                       uint8_t addrBytes = 4, uint8_t sizeBytes = 4,
                       uint8_t compression = 0, uint8_t encrypting = 0) {
        uint8_t req[12];
        uint8_t idx = 0;
        req[idx++] = UDS_SID_REQ_UPLOAD;
        req[idx++] = (compression << 4) | encrypting;
        req[idx++] = (sizeBytes << 4) | addrBytes;
        for (int8_t i = addrBytes - 1; i >= 0; i--)
            req[idx++] = (address >> (i * 8)) & 0xFF;
        for (int8_t i = sizeBytes - 1; i >= 0; i--)
            req[idx++] = (memSize >> (i * 8)) & 0xFF;

        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);
        if (!isotp_->sendAndReceive(txId_, req, idx, rxId_, resp, &rLen, timeout_ * 2))
            return false;

        if (rLen >= 3 && resp[0] == (UDS_SID_REQ_UPLOAD + 0x40)) {
            uint8_t lenFmt = resp[1];
            uint8_t nBytes = (lenFmt >> 4) & 0x0F;
            uint16_t mbl = 0;
            for (uint8_t i = 0; i < nBytes && (2 + i) < rLen; i++)
                mbl = (mbl << 8) | resp[2 + i];
            *maxBlockLen = mbl;
            return true;
        }
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x36 TransferData ──────────────────────────────────────────────
    // blockSeqCounter starts at 1, wraps 0→255
    // For upload: data=nullptr, returns ECU data in outData/outLen
    // For download: data=payload to send, outData can be null
    bool transferData(uint8_t blockSeq,
                      const uint8_t* data = nullptr, uint16_t dataLen = 0,
                      uint8_t* outData = nullptr, uint16_t* outLen = nullptr) {
        uint8_t req[256];
        req[0] = UDS_SID_TRANSFER_DATA;
        req[1] = blockSeq;
        uint16_t reqLen = 2;
        if (data && dataLen > 0) {
            if (dataLen > 253) dataLen = 253;
            memcpy(&req[2], data, dataLen);
            reqLen += dataLen;
        }

        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);
        if (!isotp_->sendAndReceive(txId_, req, reqLen, rxId_, resp, &rLen, timeout_ * 2))
            return false;

        if (rLen >= 2 && resp[0] == (UDS_SID_TRANSFER_DATA + 0x40)) {
            if (outData && outLen && rLen > 2) {
                uint16_t payLen = rLen - 2;
                if (payLen > *outLen) payLen = *outLen;
                memcpy(outData, &resp[2], payLen);
                *outLen = payLen;
            }
            return true;
        }
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── 0x37 RequestTransferExit ───────────────────────────────────────
    bool requestTransferExit() {
        uint8_t req[1] = { UDS_SID_TRANSFER_EXIT };
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);
        if (!isotp_->sendAndReceive(txId_, req, 1, rxId_, resp, &rLen, timeout_))
            return false;
        if (rLen >= 1 && resp[0] == (UDS_SID_TRANSFER_EXIT + 0x40)) return true;
        if (rLen >= 3 && resp[0] == 0x7F) lastNRC_ = resp[2];
        return false;
    }

    // ── Probe: check if a service is supported ─────────────────────────
    bool probeService(uint8_t sid) {
        uint8_t req[2] = { sid, 0x00 };
        uint8_t resp[UDS_RX_BUF]; uint16_t rLen = sizeof(resp);

        if (!isotp_->sendAndReceive(txId_, req, 2, rxId_, resp, &rLen, 500))
            return false;

        // Positive response = supported
        if (rLen >= 1 && resp[0] == (sid + 0x40)) return true;
        // NRC but NOT "serviceNotSupported" = also supported
        if (rLen >= 3 && resp[0] == 0x7F) {
            lastNRC_ = resp[2];
            return (resp[2] != UDS_NRC_SERVICE_NOT_SUPPORTED &&
                    resp[2] != UDS_NRC_GENERAL_REJECT);
        }
        return false;
    }

    uint8_t getLastNRC() { return lastNRC_; }
    uint8_t getCurrentSession() { return currentSession_; }

    // NRC description helper
    static const char* nrcToString(uint8_t nrc) {
        switch (nrc) {
            case 0x10: return "General Reject";
            case 0x11: return "Service Not Supported";
            case 0x12: return "SubFunction Not Supported";
            case 0x13: return "Incorrect Message Length";
            case 0x14: return "Response Too Long";
            case 0x21: return "Busy Repeat";
            case 0x22: return "Conditions Not Correct";
            case 0x31: return "Request Out Of Range";
            case 0x33: return "Security Access Denied";
            case 0x35: return "Invalid Key";
            case 0x36: return "Exceeded Attempts";
            case 0x72: return "General Programming Failure";
            case 0x78: return "Response Pending";
            default:   return "Unknown NRC";
        }
    }

private:
    IsoTP *isotp_;
    uint32_t txId_ = 0x7E0;
    uint32_t rxId_ = 0x7E8;
    uint32_t timeout_ = UDS_TIMEOUT;
    uint8_t  lastNRC_ = 0;
    uint8_t  currentSession_ = UDS_SESSION_DEFAULT;
    bool     keepAlive_ = false;
    uint32_t lastTesterPresent_ = 0;
};

#endif