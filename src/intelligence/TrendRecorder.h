/*
 * TrendRecorder.h — Grabador de Tendencias
 * ThuleTech HackTools v4.0 — Ideología Saiyajin
 *
 * Graba valores de sensores descubiertos a intervalos de 100ms
 * durante un periodo configurable (default 3 minutos).
 * Salida: CSV en LittleFS, descargable para Chart.js en el frontend.
 *
 * Flujo:
 *   1. Usuario selecciona sensor(es) o IDs a grabar
 *   2. startRecording(durationMs, intervalMs)
 *   3. El Cerebro llama a feedFrame() con cada frame del Queue
 *   4. TrendRecorder filtra los IDs de interés y samplea a intervalMs
 *   5. Al terminar → CSV guardado en /trends/
 *   6. UI descarga y grafica con Chart.js
 */
#ifndef TREND_RECORDER_H
#define TREND_RECORDER_H

#include <Arduino.h>
#include <LittleFS.h>
#include <vector>
#include "core/BusQueue.h"

// ─── Configuración de un canal de grabación ────────────────────────────────
struct TrendChannel {
    uint32_t canId;        // CAN ID a monitorear
    uint8_t  bus;          // 0=CAN, 1=SWCAN
    uint8_t  byteIndex;    // Qué byte extraer como valor
    uint8_t  sensorType;   // 0=byte, 1=word(BE), 2=word(LE)
    float    factor;       // Multiplicador (raw * factor + offset)
    float    offset;
    char     label[24];    // Nombre del canal
    char     unit[8];      // Unidad (°C, km/h, %, etc.)
};

// ─── Estado de un canal durante grabación ──────────────────────────────────
struct ChannelState {
    float    lastValue;    // Último valor leído
    bool     updated;      // ¿Se actualizó desde el último sample?
    uint32_t frameCount;   // Frames totales recibidos
};

// ═══════════════════════════════════════════════════════════════════════════
class TrendRecorder {
public:
    TrendRecorder() {}

    // ── Agregar canal de grabación ──
    void addChannel(uint32_t canId, uint8_t bus, uint8_t byteIdx,
                    const char* label, const char* unit = "",
                    float factor = 1.0f, float offset = 0.0f,
                    uint8_t sensorType = 0) {
        if (channels_.size() >= MAX_CHANNELS) return;
        TrendChannel ch = {};
        ch.canId = canId;
        ch.bus = bus;
        ch.byteIndex = byteIdx;
        ch.sensorType = sensorType;
        ch.factor = factor;
        ch.offset = offset;
        strncpy(ch.label, label, sizeof(ch.label) - 1);
        strncpy(ch.unit, unit, sizeof(ch.unit) - 1);
        channels_.push_back(ch);
    }

    // ── Agregar canal desde DeltaSensor ──
    void addChannelFromDelta(uint32_t canId, uint8_t bus, uint8_t byteIdx, const char* label) {
        addChannel(canId, bus, byteIdx, label, "", 1.0f, 0.0f, 0);
    }

    // ── Limpiar canales ──
    void clearChannels() { channels_.clear(); }

    // ── Iniciar grabación ──
    bool startRecording(uint32_t durationMs = 180000, uint32_t intervalMs = 100) {
        if (recording_) return false;
        if (channels_.empty()) return false;

        durationMs_ = durationMs;
        intervalMs_ = intervalMs;
        startMs_ = millis();
        lastSampleMs_ = 0;
        sampleCount_ = 0;

        // Inicializar estados
        states_.clear();
        states_.resize(channels_.size());
        for (auto& s : states_) {
            s.lastValue = 0;
            s.updated = false;
            s.frameCount = 0;
        }

        // Crear directorio y archivo
        if (!LittleFS.exists("/trends")) LittleFS.mkdir("/trends");
        
        snprintf(filename_, sizeof(filename_), "/trends/trend_%lu.csv", millis() / 1000);
        file_ = LittleFS.open(filename_, "w");
        if (!file_) {
            Serial.println("[TREND] Error creando archivo CSV");
            return false;
        }

        // Header CSV
        file_.print("time_ms");
        for (auto& ch : channels_) {
            file_.print(",");
            file_.print(ch.label);
        }
        file_.println();

        recording_ = true;
        Serial.printf("[TREND] Grabando %d canales, %dms intervalo, %ds duración\n",
            (int)channels_.size(), (int)intervalMs, (int)(durationMs / 1000));
        return true;
    }

    // ── Detener grabación ──
    void stopRecording() {
        if (!recording_) return;
        recording_ = false;
        if (file_) {
            file_.close();
            Serial.printf("[TREND] Grabación guardada: %s (%d muestras)\n", 
                filename_, (int)sampleCount_);
        }
    }

    // ── Alimentar con frame del bus (llamado por SaiyanAnalyzer) ──
    void feedFrame(const BusFrame& frame) {
        if (!recording_) return;

        // Actualizar estados de los canales que coinciden
        for (size_t i = 0; i < channels_.size(); i++) {
            auto& ch = channels_[i];
            if (frame.id == ch.canId && frame.bus == ch.bus) {
                float rawVal = 0;
                switch (ch.sensorType) {
                    case 0:  // Byte
                        if (ch.byteIndex < frame.dlc)
                            rawVal = frame.data[ch.byteIndex];
                        break;
                    case 1:  // Word Big-Endian
                        if (ch.byteIndex + 1 < frame.dlc)
                            rawVal = (frame.data[ch.byteIndex] << 8) | frame.data[ch.byteIndex + 1];
                        break;
                    case 2:  // Word Little-Endian
                        if (ch.byteIndex + 1 < frame.dlc)
                            rawVal = frame.data[ch.byteIndex] | (frame.data[ch.byteIndex + 1] << 8);
                        break;
                }
                states_[i].lastValue = rawVal * ch.factor + ch.offset;
                states_[i].updated = true;
                states_[i].frameCount++;
            }
        }

        // Samplear a intervalos regulares
        uint32_t now = millis();
        if (now - lastSampleMs_ >= intervalMs_) {
            lastSampleMs_ = now;
            writeSample(now - startMs_);
        }

        // Auto-stop por duración
        if (now - startMs_ >= durationMs_) {
            stopRecording();
        }
    }

    // ── Estado ──
    bool     isRecording() const { return recording_; }
    uint32_t getSampleCount() const { return sampleCount_; }
    uint32_t getElapsedMs() const { return recording_ ? millis() - startMs_ : 0; }
    uint32_t getRemainingMs() const { 
        if (!recording_) return 0;
        uint32_t e = millis() - startMs_;
        return (e < durationMs_) ? durationMs_ - e : 0; 
    }
    const char* getFilename() const { return filename_; }
    uint8_t  getChannelCount() const { return channels_.size(); }

    // ── JSON con estado actual ──
    String buildStatusJSON() {
        String j = "{\"type\":\"trend\",\"recording\":";
        j += recording_ ? "true" : "false";
        j += ",\"samples\":"; j += sampleCount_;
        j += ",\"channels\":"; j += channels_.size();
        j += ",\"elapsed\":"; j += getElapsedMs();
        j += ",\"remaining\":"; j += getRemainingMs();
        if (recording_ || sampleCount_ > 0) {
            j += ",\"file\":\""; j += filename_; j += "\"";
        }
        // Últimos valores
        j += ",\"values\":[";
        for (size_t i = 0; i < channels_.size(); i++) {
            if (i > 0) j += ",";
            j += "{\"label\":\""; j += channels_[i].label;
            j += "\",\"val\":"; j += String(states_.size() > i ? states_[i].lastValue : 0, 2);
            j += ",\"unit\":\""; j += channels_[i].unit;
            j += "\",\"frames\":"; j += states_.size() > i ? states_[i].frameCount : 0;
            j += "}";
        }
        j += "]}";
        return j;
    }

    // ── Listar archivos de tendencia ──
    String listTrendsJSON() {
        String j = "{\"type\":\"trends\",\"files\":[";
        File dir = LittleFS.open("/trends");
        if (dir && dir.isDirectory()) {
            File f = dir.openNextFile();
            bool first = true;
            while (f) {
                if (!f.isDirectory()) {
                    if (!first) j += ",";
                    j += "{\"name\":\""; j += f.name();
                    j += "\",\"size\":"; j += f.size();
                    j += "}";
                    first = false;
                }
                f = dir.openNextFile();
            }
        }
        j += "]}";
        return j;
    }

    // ── Leer archivo CSV para enviar al UI ──
    String readCSV(const char* filename, uint32_t maxBytes = 8192) {
        File f = LittleFS.open(filename, "r");
        if (!f) return "";
        String content;
        content.reserve(min((uint32_t)f.size(), maxBytes));
        while (f.available() && content.length() < maxBytes) {
            content += (char)f.read();
        }
        f.close();
        return content;
    }

private:
    static const uint8_t MAX_CHANNELS = 8;

    std::vector<TrendChannel> channels_;
    std::vector<ChannelState> states_;

    bool recording_ = false;
    uint32_t durationMs_ = 180000;   // 3 minutos default
    uint32_t intervalMs_ = 100;       // 100ms = 10Hz
    uint32_t startMs_ = 0;
    uint32_t lastSampleMs_ = 0;
    uint32_t sampleCount_ = 0;

    File file_;
    char filename_[48] = {};

    void writeSample(uint32_t relativeMs) {
        if (!file_) return;
        file_.print(relativeMs);
        for (size_t i = 0; i < channels_.size(); i++) {
            file_.print(",");
            file_.print(states_[i].lastValue, 2);
        }
        file_.println();
        sampleCount_++;

        // Flush cada 50 muestras para no perder datos si se desconecta
        if (sampleCount_ % 50 == 0) {
            file_.flush();
        }
    }
};

#endif
