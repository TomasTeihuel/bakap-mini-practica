#pragma once
#include "config.h"
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>

struct BakapStatus {
    bool wifiConnected = false;
    bool apiOk = false;
    bool sdOk = false;
    float sdTotalGb = 0;
    float sdFreeGb = 0;
    char serverName[32] = "???";
    char serverStatus[16] = "???";
    char serverOS[32] = "???";
    char agentVersion[12] = "???";
    int cpuCores = 0;
    float ramGb = 0;
    float diskGb = 0;
    int totalBackups = 0;
    int completedBackups = 0;
    int failedBackups = 0;
    int runningBackups = 0;
    int queueItems = 0;
    int scheduledItems = 0;
    int onlineServers = 0;
    int totalServers = 0;
    char latestBackupDatabase[32] = "--";
    char latestBackupStatus[16] = "esperando";
    char latestBackupId[40] = "";
    char latestBackupChecksum[65] = "";
    int latestBackupServerId = 0;
    int latestBackupProgress = 0;
    uint64_t latestBackupBytes = 0;
    bool latestBackupLocalAvailable = false;
    bool miniDownloading = false;
    bool miniFileVerified = false;
    uint32_t miniFileBytes = 0;
    unsigned long lastUpdate = 0;
};

class DisplayManager {
public:
    DisplayManager();
    bool init();
    void showMessage(const char* line1, const char* line2 = nullptr, const char* line3 = nullptr);
    void showError(const char* msg);
    void showWiFi(BakapStatus& s, const char* ip);
    void showServer(BakapStatus& s);
    void showBackups(BakapStatus& s);
    void showBackupProgress(BakapStatus& s);
    void showPairingCode(const char* code, int secondsLeft);
    void showDashboard(BakapStatus& s);
    void clear();

private:
    Adafruit_SSD1306* oled;
};
