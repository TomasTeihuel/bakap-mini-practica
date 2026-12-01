#pragma once
#include <Arduino.h>

// === Device ===
#define BAKAP_MINI_DEVICE_NAME "bakap-mini"

// === OLED I2C (SSD1306/SSD1315 128x64) ===
#define BAKAP_MINI_OLED_SDA 21
#define BAKAP_MINI_OLED_SCL 22
#define BAKAP_MINI_OLED_ADDR 0x3C
#define BAKAP_OLED_WIDTH 128
#define BAKAP_OLED_HEIGHT 64

// === SD Card SPI ===
#define BAKAP_MINI_SD_CS   5
#define BAKAP_MINI_SD_MOSI 23
#define BAKAP_MINI_SD_MISO 19
#define BAKAP_MINI_SD_CLK  18

// === Timing ===
#define BAKAP_POLL_INTERVAL_MS 3000
#define BAKAP_WIFI_TIMEOUT_MS  15000
#define BAKAP_API_TIMEOUT_MS   10000
#define BAKAP_BUTTON_PIN       4

// === Display Screens ===
enum class Screen {
    WIFI,
    SERVER,
    BACKUPS,
    PROGRESS,
    DASHBOARD,
    COUNT
};
