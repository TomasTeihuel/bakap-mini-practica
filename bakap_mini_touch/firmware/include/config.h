#pragma once
#include <Arduino.h>

// === Device ===
#define BAKAP_MINI_DEVICE_NAME "bakap-mini"

// === ESP32-2432S028 dual USB / TPM408-2.8: ST7789 240x320 ===
#define BAKAP_TFT_WIDTH 240
#define BAKAP_TFT_HEIGHT 320
#define BAKAP_TFT_ROTATION 0
#define BAKAP_TFT_BL 21

// XPT2046 uses separate pins on this board. It is read by software SPI so
// the microSD can keep the ESP32 hardware SPI bus during backup transfers.
#define BAKAP_TOUCH_CLK 25
#define BAKAP_TOUCH_MOSI 32
#define BAKAP_TOUCH_MISO 39
#define BAKAP_TOUCH_CS 33
#define BAKAP_TOUCH_IRQ 36
#define BAKAP_TOUCH_X_MIN 280
#define BAKAP_TOUCH_X_MAX 3860
#define BAKAP_TOUCH_Y_MIN 280
#define BAKAP_TOUCH_Y_MAX 3860
#define BAKAP_TOUCH_SWAP_XY 0
#define BAKAP_TOUCH_INVERT_X 1
#define BAKAP_TOUCH_INVERT_Y 0

// === SD Card SPI ===
#define BAKAP_MINI_SD_CS   5
#define BAKAP_MINI_SD_MOSI 23
#define BAKAP_MINI_SD_MISO 19
#define BAKAP_MINI_SD_CLK  18

// === Timing ===
#define BAKAP_POLL_INTERVAL_MS 3000
#define BAKAP_WIFI_TIMEOUT_MS  15000
#define BAKAP_API_TIMEOUT_MS   10000

// === Display Screens ===
enum class Screen {
    WIFI,
    SERVER,
    BACKUPS,
    PROGRESS,
    DASHBOARD,
    COUNT
};
