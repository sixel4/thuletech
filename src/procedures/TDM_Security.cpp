#include "TDM_Security.h"
#include <LittleFS.h>

// ============================================================================
// TDM Security Implementation — Suzuki XL7 GMLAN SWCAN
// ============================================================================

TDMSecurity::TDMSecurity()
    : head_(0), count_(0),
      has_prev_1F9_(false), has_prev_F8_(false),
      active_key_(0)
{
    memset(ring_, 0, sizeof(ring_));
    memset(prev_1F9_, 0, sizeof(prev_1F9_));
    memset(prev_F8_, 0, sizeof(prev_F8_));
    memset(keys_, 0, sizeof(keys_));
    memset(key_lens_, 0, sizeof(key_lens_));

    // Default TDM response template (XL7): B0=01 B1=BD B2=DF B3=DB B4=40
    default_resp_[0] = 0x01;
    default_resp_[1] = 0xBD;
    default_resp_[2] = 0xDF;
    default_resp_[3] = 0xDB;
    default_resp_[4] = 0x40;
    default_resp_[5] = 0x00;
    default_resp_[6] = 0x00;
    default_resp_[7] = 0x00;

    loadKeysFromNVS();
}

// ── Whitelist ──
bool TDMSecurity::isWhitelisted(uint32_t id) {
    for (uint8_t i = 0; i < TDM_WHITELIST_COUNT; i++) {
        if (id == TDM_WHITELIST[i]) return true;
    }
    return false;
}

// ── Circular buffer (20 frames, RAM interna) ──
void TDMSecurity::pushEvent(uint32_t id, uint8_t* data, uint8_t dlc, uint8_t bus, TDMEvent evt) {
    CriticalFrame& f = ring_[head_];
    f.id = id;
    f.dlc = (dlc > 8) ? 8 : dlc;
    memset(f.data, 0, 8);
    memcpy(f.data, data, f.dlc);
    f.ms = millis();
    f.bus = bus;
    f.event = evt;
    head_ = (head_ + 1) % RING_SIZE;
    if (count_ < RING_SIZE) count_++;
}

void TDMSecurity::printEventLog() {
    Serial.println("\n[TDM] ═══ EVENT LOG (últimos 20) ═══");
    Serial.println("  ms       | Bus   | ID     | Evt | Data");
    Serial.println("  ---------|-------|--------|-----|--------------------");

    uint8_t n = getEventCount();
    uint8_t start = (count_ < RING_SIZE) ? 0 : head_;
    
    for (uint8_t i = 0; i < n; i++) {
        uint8_t idx = (start + i) % RING_SIZE;
        const CriticalFrame& f = ring_[idx];
        if (f.ms == 0 && f.id == 0) continue;

        Serial.printf("  %8lu | %s | 0x%03X |  %2d | ",
                       f.ms,
                       f.bus == 0 ? "CAN  " : "SWCAN",
                       f.id,
                       f.event);
        for (uint8_t j = 0; j < f.dlc; j++)
            Serial.printf("%02X ", f.data[j]);
        Serial.println();
    }
    Serial.println("  ═══════════════════════════════════");
}

// ── Delta logging ──
bool TDMSecurity::deltaCheck_1F9(uint8_t* data, uint8_t dlc) {
    if (dlc == 0) return false;
    if (!has_prev_1F9_) {
        has_prev_1F9_ = true;
        memcpy(prev_1F9_, data, (dlc > 8) ? 8 : dlc);
        return true;  // First frame is always "changed"
    }
    uint8_t cmpLen = (dlc > 8) ? 8 : dlc;
    if (memcmp(prev_1F9_, data, cmpLen) != 0) {
        memcpy(prev_1F9_, data, cmpLen);
        return true;
    }
    return false;
}

bool TDMSecurity::deltaCheck_F8(uint8_t* data, uint8_t dlc) {
    if (dlc == 0) return false;
    if (!has_prev_F8_) {
        has_prev_F8_ = true;
        memcpy(prev_F8_, data, (dlc > 8) ? 8 : dlc);
        return true;
    }
    uint8_t cmpLen = (dlc > 8) ? 8 : dlc;
    if (memcmp(prev_F8_, data, cmpLen) != 0) {
        memcpy(prev_F8_, data, cmpLen);
        return true;
    }
    return false;
}

void TDMSecurity::printDelta(uint32_t id, uint8_t* data, uint8_t dlc) {
    if (dlc == 0) return;
    // Anti-saturation: if serial buffer is near full, drop log
    if (Serial.availableForWrite() < 80) return;

    bool changed = false;
    if (id == TDM_ID_SECURITY_STS)
        changed = deltaCheck_1F9(data, dlc);
    else if (id == TDM_ID_IMMOBILIZER)
        changed = deltaCheck_F8(data, dlc);
    else
        return;  // Not a delta-tracked ID

    if (!changed) return;

    Serial.printf("[DELTA] 0x%03X DLC:%d →", id, dlc);
    for (uint8_t i = 0; i < dlc && i < 8; i++)
        Serial.printf(" %02X", data[i]);
    Serial.println();
}

// ── Handshake detection ──
bool TDMSecurity::checkHandshake_F8(uint8_t* data, uint8_t dlc) {
    if (dlc < 4) return false;
    // Previous byte3 was 0x58, now is 0x00
    if (has_prev_F8_ && prev_F8_[3] == 0x58 && data[3] == 0x00) {
        Serial.println("[HANDSHAKE] ✅ HANDSHAKE OK — 0xF8 byte3: 58→00");
        return true;
    }
    return false;
}

bool TDMSecurity::checkSecurityLight(uint8_t* data, uint8_t dlc) {
    if (dlc < 1) return false;
    if (has_prev_1F9_ && prev_1F9_[0] != data[0]) {
        Serial.printf("[SECURITY] 🔔 Luz de seguridad cambió: %02X → %02X\n",
                       prev_1F9_[0], data[0]);
        return true;
    }
    return false;
}

bool TDMSecurity::checkIgnition(uint8_t* data, uint8_t dlc) {
    if (dlc < 1) return false;
    return (data[0] & 0x10) != 0;
}

bool TDMSecurity::checkECUUnlock(uint8_t* data, uint8_t dlc) {
    // 0x7E2: si data[1]==0x6F y data[2]==0x2F → motor desbloqueado
    if (dlc < 3) return false;
    return (data[1] == 0x6F && data[2] == 0x2F);
}

bool TDMSecurity::checkECUBusy(uint8_t* data, uint8_t dlc) {
    // NRC 0x21 = Busy Repeat Request
    if (dlc < 3) return false;
    return (data[1] == 0x7F && data[2] == 0x21);
}

// ── Mirroring ──
void TDMSecurity::buildMirrorResponse(uint8_t* req_data, uint8_t req_dlc,
                                       uint8_t* resp_out, uint8_t& resp_dlc) {
    resp_dlc = 8;
    // Start from default template
    memcpy(resp_out, default_resp_, 8);
    
    // If we have an active key, use it
    if (key_lens_[active_key_] > 0) {
        // Place key bytes at positions 1-4 (after status byte)
        uint8_t kl = key_lens_[active_key_];
        if (kl > 4) kl = 4;
        for (uint8_t i = 0; i < kl; i++)
            resp_out[1 + i] = keys_[active_key_][i];
    }
    
    // Mirror specific bytes from request as BCM requires
    // XL7 pattern: copy req byte[1] into resp byte[5] (challenge-response)
    if (req_dlc >= 2)
        resp_out[5] = req_data[1];
    if (req_dlc >= 3)
        resp_out[6] = req_data[2];
}

// ── Key generation & storage ──
void TDMSecurity::generateKeyPair() {
    // Generate cryptographically-useful key using ESP32 HW RNG
    uint32_t rng1 = esp_random();
    uint32_t rng2 = esp_random();
    
    // Primary key: 4 bytes from RNG
    keys_[0][0] = (rng1 >> 24) & 0xFF;
    keys_[0][1] = (rng1 >> 16) & 0xFF;
    keys_[0][2] = (rng1 >> 8) & 0xFF;
    keys_[0][3] = rng1 & 0xFF;
    key_lens_[0] = 4;
    
    // Secondary key: 4 bytes from second RNG
    keys_[1][0] = (rng2 >> 24) & 0xFF;
    keys_[1][1] = (rng2 >> 16) & 0xFF;
    keys_[1][2] = (rng2 >> 8) & 0xFF;
    keys_[1][3] = rng2 & 0xFF;
    key_lens_[1] = 4;
    
    active_key_ = 0;
    
    // Save both keys immediately
    saveKeyToNVS(0);
    saveKeyToNVS(1);
    
    Serial.printf("[KEY_GEN] Primary:   %02X %02X %02X %02X\n",
                   keys_[0][0], keys_[0][1], keys_[0][2], keys_[0][3]);
    Serial.printf("[KEY_GEN] Secondary: %02X %02X %02X %02X\n",
                   keys_[1][0], keys_[1][1], keys_[1][2], keys_[1][3]);
    Serial.println("[KEY_GEN] ✅ Ambas llaves guardadas en NVS");
}

bool TDMSecurity::saveKeyToNVS(uint8_t index) {
    if (index >= 2) return false;
    if (!prefs_.begin("tdm_keys", false)) return false;
    char kname[8], lname[8];
    snprintf(kname, sizeof(kname), "k%d", index);
    snprintf(lname, sizeof(lname), "l%d", index);
    prefs_.putBytes(kname, keys_[index], key_lens_[index]);
    prefs_.putUChar(lname, key_lens_[index]);
    prefs_.putUChar("active", active_key_);
    prefs_.end();
    return true;
}

bool TDMSecurity::loadKeysFromNVS() {
    if (!prefs_.begin("tdm_keys", true)) return false;
    for (uint8_t i = 0; i < 2; i++) {
        char kname[8], lname[8];
        snprintf(kname, sizeof(kname), "k%d", i);
        snprintf(lname, sizeof(lname), "l%d", i);
        key_lens_[i] = prefs_.getUChar(lname, 0);
        if (key_lens_[i] > 0 && key_lens_[i] <= 6) {
            prefs_.getBytes(kname, keys_[i], key_lens_[i]);
        } else {
            key_lens_[i] = 0;
        }
    }
    active_key_ = prefs_.getUChar("active", 0);
    if (active_key_ >= 2) active_key_ = 0;
    prefs_.end();
    return true;
}

void TDMSecurity::getKey(uint8_t index, uint8_t* out, uint8_t& len) {
    if (index >= 2) { len = 0; return; }
    len = key_lens_[index];
    memcpy(out, keys_[index], len);
}

bool TDMSecurity::hasKey(uint8_t index) {
    return (index < 2) && (key_lens_[index] > 0);
}

void TDMSecurity::printKeys() {
    for (uint8_t i = 0; i < 2; i++) {
        const char* label = (i == 0) ? "Primary" : "Secondary";
        Serial.printf("[KEY] %s (%s): ", label,
                       (i == active_key_) ? "ACTIVE" : "backup");
        if (key_lens_[i] > 0) {
            for (uint8_t j = 0; j < key_lens_[i]; j++)
                Serial.printf("%02X ", keys_[i][j]);
            Serial.println();
        } else {
            Serial.println("(empty)");
        }
    }
}

// ── NVS Cycle counter ──
void TDMSecurity::saveCycleState(uint8_t cycle, uint32_t elapsed_sec) {
    if (!prefs_.begin("tdm_cycle", false)) return;
    prefs_.putUChar("cycle", cycle);
    prefs_.putUInt("elapsed", elapsed_sec);
    prefs_.putUInt("total", prefs_.getUInt("total", 0) + 1); // Increment total each save
    prefs_.end();
}

CycleState TDMSecurity::loadCycleState() {
    CycleState cs = {0, 0, 0, 0, false};
    if (!prefs_.begin("tdm_cycle", true)) return cs;
    cs.current_cycle = prefs_.getUChar("cycle", 0);
    cs.elapsed_seconds = prefs_.getUInt("elapsed", 0);
    cs.total_seconds = prefs_.getUInt("total", 0);
    cs.locked = prefs_.getBool("locked", false);
    cs.keys_learned = prefs_.getUChar("nkeys", 0);
    prefs_.end();
    return cs;
}

void TDMSecurity::clearCycleState() {
    if (!prefs_.begin("tdm_cycle", false)) return;
    prefs_.clear();
    prefs_.end();
    Serial.println("[TDM] Cycle state cleared from NVS");
}

void TDMSecurity::markLocked() {
    if (!prefs_.begin("tdm_cycle", false)) return;
    prefs_.putBool("locked", true);
    prefs_.end();
    Serial.println("[TDM] ✅ Procedure LOCKED — Key learned successfully");
}

bool TDMSecurity::isLocked() {
    if (!prefs_.begin("tdm_cycle", true)) return false;
    bool l = prefs_.getBool("locked", false);
    prefs_.end();
    return l;
}

// ── Cycle end validation ──
bool TDMSecurity::shouldStopTX(uint32_t cycle_elapsed_ms) {
    return (cycle_elapsed_ms >= 600000UL);  // 600 seconds = 10 min
}

void TDMSecurity::buildFinalStatusFrame(uint8_t* out_data, uint8_t& dlc) {
    dlc = 8;
    memset(out_data, 0, 8);
    out_data[0] = 0x02;  // Status: Locked/Learned
    out_data[1] = 0x00;  // No more requests needed
    if (key_lens_[active_key_] >= 4) {
        out_data[2] = keys_[active_key_][0];
        out_data[3] = keys_[active_key_][1];
        out_data[4] = keys_[active_key_][2];
        out_data[5] = keys_[active_key_][3];
    }
    out_data[6] = 0xFF;  // End marker
    out_data[7] = 0x00;
}

// ── Captures to LittleFS /captures/ ──
bool TDMSecurity::saveCapture(const char* label, const CriticalFrame* frames, uint8_t count) {
    if (!LittleFS.begin()) return false;
    if (!LittleFS.exists("/captures"))
        LittleFS.mkdir("/captures");

    char fname[64];
    snprintf(fname, sizeof(fname), "/captures/%s_%lu.csv", label, millis());

    File f = LittleFS.open(fname, FILE_WRITE);
    if (!f) return false;

    f.println("ms,bus,id,dlc,event,data");
    for (uint8_t i = 0; i < count; i++) {
        const CriticalFrame& fr = frames[i];
        f.printf("%lu,%s,0x%03X,%d,%d,",
                  fr.ms,
                  fr.bus == 0 ? "CAN" : "SWCAN",
                  fr.id, fr.dlc, fr.event);
        for (uint8_t j = 0; j < fr.dlc; j++) {
            f.printf("%02X", fr.data[j]);
            if (j < fr.dlc - 1) f.print(' ');
        }
        f.println();
    }
    f.close();
    Serial.printf("[TDM] ✅ Capture saved: %s (%d frames)\n", fname, count);
    return true;
}

bool TDMSecurity::saveSingleFrame(uint32_t id, uint8_t* data, uint8_t dlc, const char* prefix) {
    if (dlc == 0) return false;
    if (!LittleFS.begin()) return false;
    if (!LittleFS.exists("/captures"))
        LittleFS.mkdir("/captures");

    char fname[64];
    snprintf(fname, sizeof(fname), "/captures/%s_%lu.csv", prefix, millis());

    File f = LittleFS.open(fname, FILE_WRITE);
    if (!f) return false;

    f.printf("ms,id,dlc,data\n");
    f.printf("%lu,0x%03X,%d,", millis(), id, dlc);
    for (uint8_t i = 0; i < dlc; i++) {
        f.printf("%02X", data[i]);
        if (i < dlc - 1) f.print(' ');
    }
    f.println();
    f.close();
    return true;
}

String TDMSecurity::listCaptures() {
    String json = "[";
    if (!LittleFS.begin()) return "[]";
    
    File dir = LittleFS.open("/captures");
    if (!dir || !dir.isDirectory()) return "[]";
    
    File f = dir.openNextFile();
    bool first = true;
    while (f) {
        if (!f.isDirectory()) {
            if (!first) json += ",";
            json += "{\"name\":\"";
            json += f.name();
            json += "\",\"size\":";
            json += String(f.size());
            json += "}";
            first = false;
        }
        f = dir.openNextFile();
    }
    json += "]";
    return json;
}

bool TDMSecurity::deleteCapture(const char* filename) {
    if (!LittleFS.begin()) return false;
    char path[80];
    snprintf(path, sizeof(path), "/captures/%s", filename);
    return LittleFS.remove(path);
}

bool TDMSecurity::formatCaptures() {
    if (!LittleFS.begin()) return false;
    File dir = LittleFS.open("/captures");
    if (!dir || !dir.isDirectory()) return true;
    
    File f = dir.openNextFile();
    while (f) {
        char path[80];
        snprintf(path, sizeof(path), "/captures/%s", f.name());
        f = dir.openNextFile();
        LittleFS.remove(path);
    }
    return true;
}
