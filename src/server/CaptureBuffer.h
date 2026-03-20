/*
 * CaptureBuffer.h — Ring buffer en PSRAM para captura CAN
 * ThuleTech HackTools v3.0
 */
#ifndef CAPTURE_BUFFER_H
#define CAPTURE_BUFFER_H

#include <Arduino.h>
#include <esp_heap_caps.h>

struct CapBufFrame {
    uint32_t timestamp;
    uint32_t id;
    uint8_t data[8];
    uint8_t dlc;
    uint8_t bus; // 0=CAN, 1=SWCAN
};

class CaptureBuffer {
public:
    CaptureBuffer() : buffer_(nullptr), capacity_(0), head_(0), count_(0), active_(false) {}
    ~CaptureBuffer() { release(); }
    typedef CapBufFrame FrameType;

    // Inicializar buffer en PSRAM (maxFrames * sizeof(CapturedFrame))
    bool init(size_t maxFrames = 8192) {
        release();
        size_t bytes = maxFrames * sizeof(CapBufFrame);
        buffer_ = (CapBufFrame*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buffer_) {
            // Fallback: intentar con menos frames
            maxFrames = 2048;
            bytes = maxFrames * sizeof(CapBufFrame);
            buffer_ = (CapBufFrame*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        }
        if (!buffer_) {
            // Último recurso: RAM interna
            maxFrames = 512;
            bytes = maxFrames * sizeof(CapBufFrame);
            buffer_ = (CapBufFrame*)heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
        }
        if (!buffer_) return false;
        capacity_ = maxFrames;
        head_ = 0;
        count_ = 0;
        Serial.printf("[CAPBUF] %u frames (%u KB) en %s\n", 
                      (unsigned)capacity_, (unsigned)(bytes/1024),
                      heap_caps_get_allocated_size(buffer_) > 0 ? "PSRAM" : "RAM");
        return true;
    }

    void release() {
        if (buffer_) { heap_caps_free(buffer_); buffer_ = nullptr; }
        capacity_ = 0; head_ = 0; count_ = 0;
    }

    // Agregar frame (circular — sobrescribe los más viejos)
    void push(uint32_t id, uint8_t* data, uint8_t dlc, uint8_t bus) {
        if (!buffer_ || !active_) return;
        CapBufFrame& f = buffer_[head_];
        f.timestamp = millis();
        f.id = id;
        f.dlc = dlc;
        f.bus = bus;
        memcpy(f.data, data, dlc);
        head_ = (head_ + 1) % capacity_;
        if (count_ < capacity_) count_++;
    }

    void clear() { head_ = 0; count_ = 0; }
    void start() { active_ = true; }
    void stop() { active_ = false; }
    bool isActive() const { return active_; }
    size_t count() const { return count_; }
    size_t capacity() const { return capacity_; }

    // Acceder al frame N (0 = más antiguo)
    const CapBufFrame* getFrame(size_t index) const {
        if (!buffer_ || index >= count_) return nullptr;
        size_t pos;
        if (count_ < capacity_) {
            pos = index;
        } else {
            pos = (head_ + index) % capacity_;
        }
        return &buffer_[pos];
    }

    // Exportar JSON de los últimos N frames
    String exportJSON(size_t maxFrames = 100) const {
        String j;
        j.reserve(maxFrames * 60);
        j = "[";
        size_t start = (count_ > maxFrames) ? count_ - maxFrames : 0;
        bool first = true;
        for (size_t i = start; i < count_; i++) {
            const CapBufFrame* f = getFrame(i);
            if (!f) continue;
            if (!first) j += ",";
            j += "{\"t\":"; j += f->timestamp;
            j += ",\"id\":"; j += f->id;
            j += ",\"bus\":"; j += f->bus;
            j += ",\"dlc\":"; j += f->dlc;
            j += ",\"d\":\"";
            for (uint8_t d = 0; d < f->dlc; d++) {
                if (f->data[d] < 0x10) j += "0";
                j += String(f->data[d], HEX);
            }
            j += "\"}";
            first = false;
        }
        j += "]";
        return j;
    }

private:
    CapBufFrame* buffer_;
    size_t capacity_;
    size_t head_;
    size_t count_;
    bool active_;
};

#endif
