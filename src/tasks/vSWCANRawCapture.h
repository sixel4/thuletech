/*
 * vSWCANRawCapture.h — Captura RAW de SWCAN sin filtros
 */

#ifndef VSWCAN_RAW_CAPTURE_H
#define VSWCAN_RAW_CAPTURE_H

#include <stdint.h>

struct SWCANCapturedFrame {
    uint32_t timestamp_ms;
    uint16_t can_id;
    uint8_t dlc;
    uint8_t data[8];
};

// Control de captura
void startSWCANRawCapture(class SWCANDriver* swcan);
void stopSWCANRawCapture();
void enableSWCANCapture(bool enable);
bool isSWCANCaptureRunning();
uint32_t getSWCANCaptureFrameCount();
bool getSWCANCaptureFrame(uint16_t index, SWCANCapturedFrame& frame);
uint16_t getSWCANCaptureBufferSize();
void clearSWCANCapture();
void analyzeSWCANCapture();

#endif // VSWCAN_RAW_CAPTURE_H