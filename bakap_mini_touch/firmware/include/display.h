#pragma once
#include "config.h"
#include "touch_hold.h"
#include <Arduino.h>
#include <TFT_eSPI.h>
#include <lvgl.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <freertos/queue.h>

struct BakapStatus {
    bool wifiConnected = false, apiOk = false, sdOk = false;
    float sdTotalGb = 0, sdFreeGb = 0;
    char serverName[32] = "???", serverStatus[16] = "???", serverOS[32] = "???", agentVersion[12] = "???";
    int cpuCores = 0; float ramGb = 0, diskGb = 0;
    int totalBackups = 0, completedBackups = 0, failedBackups = 0, runningBackups = 0;
    int queueItems = 0, scheduledItems = 0, onlineServers = 0, totalServers = 0;
    char latestBackupDatabase[32] = "--", latestBackupStatus[16] = "esperando";
    char latestBackupId[40] = "", latestBackupChecksum[65] = "";
    int latestBackupServerId = 0, latestBackupProgress = 0;
    uint64_t latestBackupBytes = 0;
    bool latestBackupLocalAvailable = false, miniDownloading = false, miniFileVerified = false;
    uint32_t miniFileBytes = 0; unsigned long lastUpdate = 0;
};

enum class TouchAction { NONE, PREVIOUS, NEXT, PAIR, CANCEL_PAIRING, CANCEL_DOWNLOAD };

class DisplayManager {
public:
    DisplayManager();
    bool init();
    void tick();
    TouchAction takeAction();
    Screen visibleScreen();
    void updateStatus(const BakapStatus& status);
    void showStatus(BakapStatus& status, const char* ip);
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
    SemaphoreHandle_t uiMutex = nullptr;
    TaskHandle_t uiTask = nullptr;
    uint32_t lastValidTouchAt = 0, lastContactAt = 0;
    TFT_eSPI tft;
    lv_disp_draw_buf_t drawBuffer;
    lv_color_t* drawPixels;
    lv_disp_drv_t displayDriver;
    lv_indev_drv_t inputDriver;
    lv_obj_t *title, *body, *progress, *progressLabel, *actionButton, *actionLabel;
    Screen activeScreen;
    bool specialView, touchActive;
    uint16_t lastTouchX, lastTouchY;
    QueueHandle_t actionQueue = nullptr, navigationQueue = nullptr;
    BakapStatus cachedStatus;
    char cachedIp[20] = "--";
    TouchHold cancelHold;
    TouchAction configuredAction = TouchAction::NONE;
    void navigate(TouchAction action);
    uint32_t lastLvTick;
    void buildBase(const char* heading, Screen screen);
    void buildSpecial(const char* heading);
    void setBody(const String& text);
    void setAction(const char* text, TouchAction action, bool visible);
    bool readTouch(uint16_t& x, uint16_t& y);
    uint16_t touchCommand(uint8_t command);
    static void flush(lv_disp_drv_t*, const lv_area_t*, lv_color_t*);
    static void readInput(lv_indev_drv_t*, lv_indev_data_t*);
    static void navEvent(lv_event_t*);
    static void actionEvent(lv_event_t*);
};
