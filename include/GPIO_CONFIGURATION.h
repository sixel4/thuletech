#ifndef GPIO_CONFIGURATION_H
#define GPIO_CONFIGURATION_H

// Minimal GPIO configuration for this project:
// Only MCP2515 (CAN HS) and TJA1054T (SWCAN) pins as requested.

// MCP2515 (CAN 500 kbps)
#define GPIO_CAN_SCK   12    // SCK - SPI Clock
#define GPIO_CAN_MOSI  11    // MOSI - SPI Master Out
#define GPIO_CAN_MISO  13    // MISO - SPI Master In
#define GPIO_CAN_CS    10    // CS   - Chip Select MCP2515
#define GPIO_CAN_INT   2     // INT  - MCP2515 interrupt

// TJA1054T (SWCAN 33.3 kbps)
#define GPIO_SWCAN_STB 7     // Standby
#define GPIO_SWCAN_EN  42    // Enable
#define GPIO_SWCAN_TX  17    // TX
#define GPIO_SWCAN_RX  16    // RX — GPIO16 (original, probado. PSRAM OPI usa GPIO33-37, NO 16)
#define GPIO_SWCAN_ERR 5     // Error (era GPIO36, movido a GPIO5 por conflicto PSRAM OPI)
#define GPIO_SWCAN_WAKE 4    // Wake Up

// SWCAN RX MODE EXPERIMENTAL (comentar/descomentar para probar)
// Descomentar UNA de estas opciones para cambiar estrategia RX:
//#define SWCAN_RX_MODE_LISTEN_ONLY    // TWAI listen-only ultra-permisivo (SOLO RX, NO TX) 
//#define SWCAN_RX_MODE_BITBANG        // RX por muestreo directo GPIO (como V7)
//#define SWCAN_RX_MODE_RELAXED_TIMING // TWAI con timing más tolerante (TX+RX)
// Si ninguna está activa: usa modo NO_ACK estándar (TX habilitado, no espera ACK)

#endif // GPIO_CONFIGURATION_H

// Backwards-compatible fallback definitions for other modules that
// still reference legacy GPIO_* macros. Use 255 (invalid GPIO) so
// code can compile and drivers can check for "no pin" where needed.
#ifndef GPIO_KLINE_TX
#define GPIO_KLINE_TX 255
#endif
#ifndef GPIO_KLINE_RX
#define GPIO_KLINE_RX 255
#endif
#ifndef GPIO_RFID_TX
#define GPIO_RFID_TX 255
#endif
#ifndef GPIO_LED
#define GPIO_LED 255
#endif
