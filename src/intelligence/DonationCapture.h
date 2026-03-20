/*
 * DonationCapture.h — Intelligent CAN Frame Capture & Donation System
 * ThuleTech HackTools v4.0
 *
 * Features:
 *  - PSRAM-backed circular buffer for captures
 *  - Auto-tagging: assigns categories based on known ID ranges
 *  - Noise filtering: removes periodic/repetitive frames
 *  - Donation export: save captures to LittleFS as JSON
 *  - Context tracking: what menu/action triggered the capture
 */
#ifndef DONATION_CAPTURE_H
#define DONATION_CAPTURE_H

#include <Arduino.h>
#include <LittleFS.h>

#define MAX_CAPTURE_FRAMES 2000  // In PSRAM, ~32KB
#define NOISE_THRESHOLD    50    // Frames with same ID+data seen > N = noise

struct DonatedFrame {
    uint32_t timestamp;   // millis()
    uint32_t id;
    uint8_t  data[8];
    uint8_t  dlc;
    uint8_t  bus;         // 0=CAN, 1=SWCAN
    uint8_t  tag;         // IDCategory enum
};

// Noise filter entry
struct NoiseEntry {
    uint32_t canId;
    uint32_t hash;        // simple data hash
    uint16_t count;
};

class DonationCapture {
public:
    bool begin() {
        // Allocate in PSRAM if available
        if (psramFound()) {
            frames_ = (DonatedFrame*)ps_malloc(sizeof(DonatedFrame) * MAX_CAPTURE_FRAMES);
            noiseTable_ = (NoiseEntry*)ps_malloc(sizeof(NoiseEntry) * 256);
        } else {
            frames_ = (DonatedFrame*)malloc(sizeof(DonatedFrame) * 500); // fallback
            noiseTable_ = (NoiseEntry*)malloc(sizeof(NoiseEntry) * 64);
            maxFrames_ = 500;
            maxNoise_ = 64;
        }

        if (!frames_ || !noiseTable_) return false;
        memset(noiseTable_, 0, sizeof(NoiseEntry) * maxNoise_);
        return true;
    }

    // ── Recording Control ──────────────────────────────────
    void startCapture(const char* context = "manual") {
        capturing_ = true;
        count_ = 0;
        noiseCount_ = 0;  // ← FIX: Reset noise counter entre capturas
        startTime_ = millis();
        strlcpy(context_, context, sizeof(context_));
        memset(noiseTable_, 0, sizeof(NoiseEntry) * maxNoise_);
    }

    void stopCapture() {
        capturing_ = false;
        duration_ = millis() - startTime_;
    }

    bool isCapturing() const { return capturing_; }

    // ── Feed frames (call from CAN read loop) ─────────────
    void feedFrame(uint32_t id, const uint8_t* data, uint8_t len, uint8_t bus = 0) {
        if (!capturing_ || count_ >= maxFrames_) return;

        // Noise filter check
        uint32_t hash = hashData(data, len);
        if (isNoise(id, hash)) return;
        updateNoise(id, hash);

        // Auto-tag based on ID range
        uint8_t tag = autoTag(id);

        // Store
        DonatedFrame& f = frames_[count_++];
        f.timestamp = millis() - startTime_;
        f.id = id;
        memcpy(f.data, data, len);
        f.dlc = len;
        f.bus = bus;
        f.tag = tag;
    }

    // ── Access ─────────────────────────────────────────────
    uint32_t getCount() const { return count_; }
    uint32_t getDuration() const { return capturing_ ? (millis() - startTime_) : duration_; }
    const char* getContext() const { return context_; }

    const DonatedFrame* getFrame(uint32_t idx) const {
        if (idx >= count_) return nullptr;
        return &frames_[idx];
    }

    // ── Export to LittleFS ─────────────────────────────────
    bool saveDonation(const char* filename) {
        char path[64];
        snprintf(path, sizeof(path), "/donations/%s", filename);

        // ← FIX: Crear directorio si no existe
        LittleFS.mkdir("/donations");

        File f = LittleFS.open(path, "w");
        if (!f) return false;

        // ← FIX: Usar getDuration() que calcula dinámicamente si aún capturando
        uint32_t dur = getDuration();
        f.printf("{\"context\":\"%s\",\"duration\":%lu,\"frames\":%lu,\"data\":[\n",
                 context_, dur, count_);

        for (uint32_t i = 0; i < count_; i++) {
            const DonatedFrame& fr = frames_[i];
            f.printf("{\"t\":%lu,\"id\":%lu,\"d\":\"", fr.timestamp, fr.id);
            for (uint8_t j = 0; j < fr.dlc; j++) {
                f.printf("%02X", fr.data[j]);
            }
            f.printf("\",\"b\":%d,\"tag\":%d}", fr.bus, fr.tag);
            if (i < count_ - 1) f.print(",\n");
        }

        f.print("\n]}");
        f.close();
        return true;
    }

    // ── Stats ──────────────────────────────────────────────
    void getStats(uint32_t& totalFrames, uint32_t& uniqueIDs, uint32_t& noiseFiltered) const {
        totalFrames = count_;
        noiseFiltered = noiseCount_;

        // Count unique IDs
        uint32_t seen[128]; uint8_t seenCount = 0;
        uniqueIDs = 0;
        for (uint32_t i = 0; i < count_ && seenCount < 128; i++) {
            bool found = false;
            for (uint8_t j = 0; j < seenCount; j++) {
                if (seen[j] == frames_[i].id) { found = true; break; }
            }
            if (!found) { seen[seenCount++] = frames_[i].id; uniqueIDs++; }
        }
    }

    // ── Build JSON summary for WebSocket ───────────────────
    void buildJSON(char* buf, size_t bufLen) const {
        uint32_t total, unique, noise;
        getStats(total, unique, noise);
        snprintf(buf, bufLen,
            "{\"type\":\"capture\",\"capturing\":%s,\"frames\":%lu,"
            "\"unique\":%lu,\"noise\":%lu,\"duration\":%lu,\"ctx\":\"%s\"}",
            capturing_ ? "true" : "false",
            total, unique, noise, getDuration(), context_);
    }

private:
    DonatedFrame *frames_ = nullptr;
    NoiseEntry    *noiseTable_ = nullptr;
    uint32_t maxFrames_ = MAX_CAPTURE_FRAMES;
    uint16_t maxNoise_ = 256;
    uint32_t count_ = 0;
    uint32_t startTime_ = 0;
    uint32_t duration_ = 0;
    uint32_t noiseCount_ = 0;
    bool     capturing_ = false;
    char     context_[32] = "manual";

    uint32_t hashData(const uint8_t* data, uint8_t len) const {
        uint32_t h = 0x811c9dc5; // FNV-1a
        for (uint8_t i = 0; i < len; i++) {
            h ^= data[i];
            h *= 0x01000193;
        }
        return h;
    }

    bool isNoise(uint32_t id, uint32_t hash) {
        for (uint16_t i = 0; i < maxNoise_; i++) {
            if (noiseTable_[i].canId == id && noiseTable_[i].hash == hash) {
                return noiseTable_[i].count >= NOISE_THRESHOLD;
            }
            if (noiseTable_[i].count == 0) break;
        }
        return false;
    }

    void updateNoise(uint32_t id, uint32_t hash) {
        for (uint16_t i = 0; i < maxNoise_; i++) {
            if (noiseTable_[i].canId == id && noiseTable_[i].hash == hash) {
                if (noiseTable_[i].count < 0xFFFF) noiseTable_[i].count++;
                if (noiseTable_[i].count == NOISE_THRESHOLD) noiseCount_++;
                return;
            }
            if (noiseTable_[i].count == 0) {
                noiseTable_[i].canId = id;
                noiseTable_[i].hash = hash;
                noiseTable_[i].count = 1;
                return;
            }
        }
    }

    // Auto-tag by CAN ID range (GM-specific heuristics)
    uint8_t autoTag(uint32_t id) const {
        if (id >= 0x7E0 && id <= 0x7EF) return 1;  // OBD/Diagnostics
        if (id >= 0x7DF && id < 0x7E0) return 1;    // OBD broadcast
        if (id >= 0x100 && id <= 0x1FF) return 2;    // Powertrain
        if (id >= 0x200 && id <= 0x2FF) return 3;    // Chassis
        if (id >= 0x300 && id <= 0x3FF) return 4;    // Body
        if (id >= 0x400 && id <= 0x4FF) return 5;    // Infotainment
        if (id >= 0x500 && id <= 0x5FF) return 6;    // Climate
        if (id >= 0x600 && id <= 0x6FF) return 7;    // Network Management
        if (id >= 0x700 && id <= 0x7FF) return 8;    // Diagnostic extended
        return 0; // Uncategorized ("El Limbo")
    }
};

#endif
