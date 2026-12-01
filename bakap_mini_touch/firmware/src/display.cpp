#include "display.h"
#include <esp_heap_caps.h>

namespace {
constexpr uint16_t BUFFER_LINES = 24;
class UiLock {
public:
    explicit UiLock(SemaphoreHandle_t mutex) : mutex_(mutex) {
        if (mutex_) xSemaphoreTakeRecursive(mutex_, portMAX_DELAY);
    }
    ~UiLock() { if (mutex_) xSemaphoreGiveRecursive(mutex_); }
private:
    SemaphoreHandle_t mutex_;
};
DisplayManager* instance = nullptr;
#ifdef BAKAP_TOUCH_DIAGNOSTIC
lv_obj_t* diagnosticLabel = nullptr;
uint32_t physicalPresses = 0, acceptedSamples = 0, rejectedSamples = 0;
uint16_t diagnosticRawX = 0, diagnosticRawY = 0;
bool diagnosticIrq = false;
#endif

lv_obj_t* makeButton(lv_obj_t* parent, const char* text, lv_align_t align, int x, int y,
                     lv_event_cb_t callback, TouchAction action) {
    lv_obj_t* button = lv_btn_create(parent);
    lv_obj_set_size(button, 64, 48);
    lv_obj_set_ext_click_area(button, 2);
    lv_obj_align(button, align, x, y);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<uintptr_t>(action)));
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return button;
}
}

DisplayManager::DisplayManager()
    : drawPixels(nullptr), title(nullptr), body(nullptr), progress(nullptr), progressLabel(nullptr),
      actionButton(nullptr), actionLabel(nullptr), activeScreen(Screen::COUNT), specialView(false), touchActive(false),
      lastTouchX(0), lastTouchY(0),
      lastLvTick(0) {}

bool DisplayManager::init() {
    uiMutex = xSemaphoreCreateRecursiveMutex();
    if (!uiMutex) return false;
    actionQueue = xQueueCreate(8, sizeof(TouchAction));
    navigationQueue = xQueueCreate(8, sizeof(TouchAction));
    if (!actionQueue || !navigationQueue) return false;
    instance = this;
    pinMode(BAKAP_TFT_BL, OUTPUT);
    digitalWrite(BAKAP_TFT_BL, LOW);
    pinMode(BAKAP_TOUCH_CS, OUTPUT); digitalWrite(BAKAP_TOUCH_CS, HIGH);
    pinMode(BAKAP_TOUCH_CLK, OUTPUT); digitalWrite(BAKAP_TOUCH_CLK, LOW);
    pinMode(BAKAP_TOUCH_MOSI, OUTPUT);
    pinMode(BAKAP_TOUCH_MISO, INPUT);
    pinMode(BAKAP_TOUCH_IRQ, INPUT_PULLUP);
    tft.init(); tft.setRotation(BAKAP_TFT_ROTATION); tft.setSwapBytes(true);
    tft.fillScreen(TFT_BLACK); digitalWrite(BAKAP_TFT_BL, HIGH);

    lv_init();
    drawPixels = static_cast<lv_color_t*>(heap_caps_malloc(
        BAKAP_TFT_WIDTH * BUFFER_LINES * sizeof(lv_color_t), MALLOC_CAP_DMA));
    if (!drawPixels) return false;
    lv_disp_draw_buf_init(&drawBuffer, drawPixels, nullptr, BAKAP_TFT_WIDTH * BUFFER_LINES);
    lv_disp_drv_init(&displayDriver);
    displayDriver.hor_res = BAKAP_TFT_WIDTH; displayDriver.ver_res = BAKAP_TFT_HEIGHT;
    displayDriver.flush_cb = flush; displayDriver.draw_buf = &drawBuffer; displayDriver.user_data = this;
    lv_disp_drv_register(&displayDriver);
    lv_indev_drv_init(&inputDriver);
    inputDriver.type = LV_INDEV_TYPE_POINTER; inputDriver.read_cb = readInput; inputDriver.user_data = this;
    lv_indev_drv_register(&inputDriver);
    lastLvTick = millis();
    buildSpecial("BAKAP Mini Touch"); setBody("Iniciando...\nPantalla tactil 240x320"); tick();
    if (xTaskCreatePinnedToCore([](void* context) {
            auto* self = static_cast<DisplayManager*>(context);
            for (;;) { self->tick(); vTaskDelay(pdMS_TO_TICKS(5)); }
        }, "touch-ui", 6144, this, 1, &uiTask, 1) != pdPASS) {
        Serial.println("[Display] ERROR: touch UI task");
        return false;
    }
    Serial.println("[Display] ST7789 + LVGL + XPT2046 OK (independent UI task)");
    return true;
}

void DisplayManager::tick() {
    UiLock lock(uiMutex);
    const uint32_t now = millis(); lv_tick_inc(now - lastLvTick); lastLvTick = now; lv_timer_handler();
    // Rebuild only after LVGL has finished dispatching the button callback.
    TouchAction action;
    while (xQueueReceive(navigationQueue, &action, 0) == pdTRUE) navigate(action);
}
TouchAction DisplayManager::takeAction() {
    UiLock lock(uiMutex);
    TouchAction action = TouchAction::NONE;
    xQueueReceive(actionQueue, &action, 0);
    return action;
}

Screen DisplayManager::visibleScreen() {
    UiLock lock(uiMutex);
    return activeScreen;
}

void DisplayManager::updateStatus(const BakapStatus& status) {
    UiLock lock(uiMutex);
    cachedStatus = status;
}

void DisplayManager::showStatus(BakapStatus& status, const char* ip) {
    UiLock lock(uiMutex);
    cachedStatus = status;
    strlcpy(cachedIp, ip, sizeof(cachedIp));
    switch (activeScreen) {
        case Screen::SERVER: showServer(cachedStatus); break;
        case Screen::BACKUPS: showBackups(cachedStatus); break;
        case Screen::PROGRESS: showBackupProgress(cachedStatus); break;
        case Screen::DASHBOARD: showDashboard(cachedStatus); break;
        default: showWiFi(cachedStatus, cachedIp); break;
    }
}

void DisplayManager::navigate(TouchAction action) {
    if (specialView || activeScreen == Screen::COUNT) return;
    const int count = static_cast<int>(Screen::COUNT);
    const int delta = action == TouchAction::NEXT ? 1 : -1;
    const Screen next = static_cast<Screen>((static_cast<int>(activeScreen) + delta + count) % count);
    switch (next) {
        case Screen::WIFI: showWiFi(cachedStatus, cachedIp); break;
        case Screen::SERVER: showServer(cachedStatus); break;
        case Screen::BACKUPS: showBackups(cachedStatus); break;
        case Screen::PROGRESS: showBackupProgress(cachedStatus); break;
        case Screen::DASHBOARD: showDashboard(cachedStatus); break;
        case Screen::COUNT: break;
    }
    Serial.printf("{\"event\":\"touch-action\",\"screen\":%d}\n", static_cast<int>(next));
}

void DisplayManager::flush(lv_disp_drv_t* drv, const lv_area_t* area, lv_color_t* colors) {
    auto* self = static_cast<DisplayManager*>(drv->user_data);
    const uint32_t w = area->x2 - area->x1 + 1, h = area->y2 - area->y1 + 1;
    self->tft.startWrite(); self->tft.setAddrWindow(area->x1, area->y1, w, h);
    self->tft.pushColors(reinterpret_cast<uint16_t*>(colors), w * h, true);
    self->tft.endWrite(); lv_disp_flush_ready(drv);
}

uint16_t DisplayManager::touchCommand(uint8_t command) {
    digitalWrite(BAKAP_TOUCH_CS, LOW);
    for (int bit = 7; bit >= 0; --bit) {
        digitalWrite(BAKAP_TOUCH_MOSI, (command >> bit) & 1);
        digitalWrite(BAKAP_TOUCH_CLK, HIGH); delayMicroseconds(1);
        digitalWrite(BAKAP_TOUCH_CLK, LOW); delayMicroseconds(1);
    }
    uint16_t value = 0;
    for (int bit = 0; bit < 16; ++bit) {
        digitalWrite(BAKAP_TOUCH_CLK, HIGH); delayMicroseconds(1);
        value = (value << 1) | digitalRead(BAKAP_TOUCH_MISO);
        digitalWrite(BAKAP_TOUCH_CLK, LOW); delayMicroseconds(1);
    }
    digitalWrite(BAKAP_TOUCH_CS, HIGH); return (value >> 3) & 0x0fff;
}

bool DisplayManager::readTouch(uint16_t& x, uint16_t& y) {
    // Report physical contact independently of coordinate filtering and UI clicks.
    static bool reportedPressed = false;
    static uint32_t pressedAt = 0;
    const bool physicalPressed = digitalRead(BAKAP_TOUCH_IRQ) == LOW;
    const uint32_t sampledAt = millis();
    if (physicalPressed != reportedPressed) {
        reportedPressed = physicalPressed;
        if (physicalPressed) pressedAt = sampledAt;
        Serial.printf("{\"event\":\"touch\",\"state\":\"%s\",\"heldMs\":%lu}\n",
            physicalPressed ? "pressed" : "released",
            physicalPressed ? 0UL : (unsigned long)(sampledAt - pressedAt));
    }
#ifdef BAKAP_TOUCH_DIAGNOSTIC
    const bool pressed = digitalRead(BAKAP_TOUCH_IRQ) == LOW;
    if (pressed && !diagnosticIrq) ++physicalPresses;
    diagnosticIrq = pressed;
#endif
    if (digitalRead(BAKAP_TOUCH_IRQ) != LOW) return false;
    constexpr uint8_t samples = 7;
    uint16_t rawXs[samples], rawYs[samples];
    // Discard the first conversions after pen-down; they are commonly noisy.
    touchCommand(0xD0); touchCommand(0x90);
    for (uint8_t sample = 0; sample < samples; ++sample) {
        rawXs[sample] = touchCommand(0xD0);
        rawYs[sample] = touchCommand(0x90);
    }
    for (uint8_t i = 1; i < samples; ++i) {
        const uint16_t xValue = rawXs[i], yValue = rawYs[i];
        int8_t j = i - 1;
        while (j >= 0 && rawXs[j] > xValue) { rawXs[j + 1] = rawXs[j]; --j; }
        rawXs[j + 1] = xValue;
        j = i - 1;
        while (j >= 0 && rawYs[j] > yValue) { rawYs[j + 1] = rawYs[j]; --j; }
        rawYs[j + 1] = yValue;
    }
    // Ignore electrically unstable touches instead of generating false clicks.
#ifdef BAKAP_TOUCH_DIAGNOSTIC
    diagnosticRawX = rawXs[samples / 2]; diagnosticRawY = rawYs[samples / 2];
#endif
    auto reportSample = [&](bool valid, int px, int py) {
        static uint32_t lastSampleReport = 0;
        if (millis() - lastSampleReport < 100) return;
        lastSampleReport = millis();
        Serial.printf("{\"event\":\"touch-sample\",\"valid\":%s,\"rawX\":%u,\"rawY\":%u,\"x\":%d,\"y\":%d}\n",
            valid ? "true" : "false", rawXs[samples / 2], rawYs[samples / 2], px, py);
    };
    if (rawXs[5] - rawXs[1] > 450 || rawYs[5] - rawYs[1] > 450) {
#ifdef BAKAP_TOUCH_DIAGNOSTIC
        ++rejectedSamples;
#endif
        reportSample(false, -1, -1);
        return false;
    }
#ifdef BAKAP_TOUCH_DIAGNOSTIC
    ++acceptedSamples;
#endif
    uint32_t rawX = rawXs[samples / 2], rawY = rawYs[samples / 2];
#if BAKAP_TOUCH_SWAP_XY
    const uint32_t swap = rawX; rawX = rawY; rawY = swap;
#endif
    int32_t mappedX = map(constrain(rawX, BAKAP_TOUCH_X_MIN, BAKAP_TOUCH_X_MAX),
                          BAKAP_TOUCH_X_MIN, BAKAP_TOUCH_X_MAX, 0, BAKAP_TFT_WIDTH - 1);
    int32_t mappedY = map(constrain(rawY, BAKAP_TOUCH_Y_MIN, BAKAP_TOUCH_Y_MAX),
                          BAKAP_TOUCH_Y_MIN, BAKAP_TOUCH_Y_MAX, 0, BAKAP_TFT_HEIGHT - 1);
#if BAKAP_TOUCH_INVERT_X
    mappedX = BAKAP_TFT_WIDTH - 1 - mappedX;
#endif
#if BAKAP_TOUCH_INVERT_Y
    mappedY = BAKAP_TFT_HEIGHT - 1 - mappedY;
#endif
    x = mappedX; y = mappedY; reportSample(true, x, y); return true;
}

void DisplayManager::readInput(lv_indev_drv_t* drv, lv_indev_data_t* data) {
    auto* self = static_cast<DisplayManager*>(drv->user_data); uint16_t x = 0, y = 0;
    const bool valid = self->readTouch(x, y);
#ifdef BAKAP_TOUCH_DIAGNOSTIC
    static uint32_t lastReport = 0;
    if (millis() - lastReport >= 100) {
        lastReport = millis();
        if (!diagnosticLabel) {
            diagnosticLabel = lv_label_create(lv_layer_top());
            lv_obj_set_width(diagnosticLabel, 220);
            lv_obj_align(diagnosticLabel, LV_ALIGN_TOP_LEFT, 10, 65);
            lv_obj_set_style_text_font(diagnosticLabel, &lv_font_montserrat_16, 0);
        }
        lv_obj_set_style_text_color(diagnosticLabel,
            lv_color_hex(diagnosticIrq ? (valid ? 0x55FF88 : 0xFFBB44) : 0xEEEEEE), 0);
        char report[300];
        snprintf(report, sizeof(report),
            "Fisico IRQ: %s\nFiltro: %s\n\nPulsaciones: %lu\nMuestras OK: %lu\nRechazadas: %lu\n\nRaw: %u, %u\nXY: %u, %u\n\nToca y suelta en\nvarias zonas.\nVerde: aceptado\nNaranja: inestable",
            diagnosticIrq ? "PULSADO" : "libre", valid ? "ACEPTADO" : (diagnosticIrq ? "RECHAZADO" : "sin toque"),
            (unsigned long)physicalPresses, (unsigned long)acceptedSamples,
            (unsigned long)rejectedSamples, diagnosticRawX, diagnosticRawY, x, y);
        lv_label_set_text(diagnosticLabel, report);
        Serial.printf("[TOUCH] irq=%d valid=%d presses=%lu ok=%lu rejected=%lu raw=%u,%u xy=%u,%u\n",
            diagnosticIrq, valid, (unsigned long)physicalPresses, (unsigned long)acceptedSamples,
            (unsigned long)rejectedSamples, diagnosticRawX, diagnosticRawY, x, y);
    }
#endif
    const uint32_t now = millis();
    if (digitalRead(BAKAP_TOUCH_IRQ) == LOW) self->lastContactAt = now;
    if (valid) {
        self->lastValidTouchAt = now;
        if (self->touchActive) {
            x = (self->lastTouchX * 2U + x) / 3U;
            y = (self->lastTouchY * 2U + y) / 3U;
        }
        self->lastTouchX = x; self->lastTouchY = y; self->touchActive = true;
        data->state = LV_INDEV_STATE_PRESSED; data->point.x = x; data->point.y = y;
    } else if (self->touchActive && now - self->lastValidTouchAt <= 100 &&
               now - self->lastContactAt <= 45) {
        // Bridge a noisy sample or brief IRQ bounce without inventing a new touch.
        data->state = LV_INDEV_STATE_PRESSED;
        data->point.x = self->lastTouchX; data->point.y = self->lastTouchY;
    } else {
        self->touchActive = false;
        data->state = LV_INDEV_STATE_RELEASED;
        data->point.x = self->lastTouchX; data->point.y = self->lastTouchY;
    }
}

void DisplayManager::navEvent(lv_event_t* event) {
    if (!instance || (lv_event_get_code(event) != LV_EVENT_CLICKED &&
                      lv_event_get_code(event) != LV_EVENT_SHORT_CLICKED)) return;
    const TouchAction action = static_cast<TouchAction>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    Serial.printf("{\"event\":\"touch-button\",\"action\":%d}\n", static_cast<int>(action));
    const bool navigation = action == TouchAction::NEXT || action == TouchAction::PREVIOUS;
    if (xQueueSend(navigation ? instance->navigationQueue : instance->actionQueue, &action, 0) != pdTRUE)
        Serial.println("[Touch] Action queue full");
}
void DisplayManager::actionEvent(lv_event_t* event) {
    if (!instance) return;
    auto* self = instance;
    const auto action = static_cast<TouchAction>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    const lv_event_code_t code = lv_event_get_code(event);
    if (action != TouchAction::CANCEL_DOWNLOAD) {
        if ((action == TouchAction::PAIR && code == LV_EVENT_SHORT_CLICKED) ||
            (action == TouchAction::CANCEL_PAIRING && code == LV_EVENT_CLICKED)) navEvent(event);
        return;
    }
    if (self->activeScreen != Screen::PROGRESS || !self->cachedStatus.miniDownloading) {
        self->cancelHold.reset();
        return;
    }
    if (code == LV_EVENT_PRESSED) self->cancelHold.begin(millis());
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        self->cancelHold.reset();
        if (self->actionLabel) lv_label_set_text(self->actionLabel, "Cancelar\n5 s");
        return;
    }
    if (code != LV_EVENT_PRESSING || !self->cancelHold.holding()) return;
    char label[32];
    const uint32_t remaining = self->cancelHold.remainingSeconds(millis());
    if (remaining == 0) strlcpy(label, "Cancelando", sizeof(label));
    else snprintf(label, sizeof(label), "Cancelar\n%lu s", (unsigned long)remaining);
    lv_label_set_text(self->actionLabel, label);
    if (self->cancelHold.trigger(millis())) {
        if (xQueueSend(self->actionQueue, &action, 0) == pdTRUE) {
            lv_label_set_text(self->actionLabel, "Cancelando");
            Serial.println("{\"event\":\"touch-button\",\"action\":5}");
        } else {
            lv_label_set_text(self->actionLabel, "Reintenta");
        }
    }
}

void DisplayManager::buildBase(const char* heading, Screen screen) {
    if (!specialView && activeScreen == screen) return;
    cancelHold.reset(); configuredAction = TouchAction::NONE;
    lv_obj_t* root = lv_scr_act(); lv_obj_clean(root);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x0B101A), 0);
    title = lv_label_create(root); lv_label_set_text(title, heading);
    lv_obj_set_style_text_color(title, lv_color_hex(0xF4F7FB), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_18, 0); lv_obj_align(title, LV_ALIGN_TOP_LEFT, 14, 10);
    body = lv_label_create(root); lv_obj_set_width(body, 212); lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(body, lv_color_hex(0xCFD8E6), 0);
    lv_obj_set_style_text_font(body, &lv_font_montserrat_14, 0); lv_obj_align(body, LV_ALIGN_TOP_LEFT, 14, 42);
    makeButton(root, "<", LV_ALIGN_BOTTOM_LEFT, 8, -8, navEvent, TouchAction::PREVIOUS);
    makeButton(root, ">", LV_ALIGN_BOTTOM_RIGHT, -8, -8, navEvent, TouchAction::NEXT);
    actionButton = lv_btn_create(root); lv_obj_set_size(actionButton, 88, 48);
    lv_obj_set_ext_click_area(actionButton, 2);
    lv_obj_align(actionButton, LV_ALIGN_BOTTOM_MID, 0, -8);
    actionLabel = lv_label_create(actionButton); lv_label_set_text(actionLabel, "Parear"); lv_obj_center(actionLabel);
    progress = nullptr; progressLabel = nullptr; activeScreen = screen; specialView = false;
}

void DisplayManager::buildSpecial(const char* heading) {
    cancelHold.reset(); configuredAction = TouchAction::NONE;
    lv_obj_t* root = lv_scr_act(); lv_obj_clean(root); lv_obj_set_style_bg_color(root, lv_color_hex(0x0B101A), 0);
    title = lv_label_create(root); lv_label_set_text(title, heading);
    lv_obj_set_style_text_color(title, lv_color_hex(0xF4F7FB), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0); lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 18);
    body = lv_label_create(root); lv_obj_set_width(body, 212); lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(body, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(body, lv_color_hex(0xCFD8E6), 0);
    lv_obj_set_style_text_font(body, &lv_font_montserrat_16, 0); lv_obj_align(body, LV_ALIGN_CENTER, 0, -4);
    actionButton = nullptr; actionLabel = nullptr; progress = nullptr; progressLabel = nullptr;
    activeScreen = Screen::COUNT; specialView = true;
}

void DisplayManager::setBody(const String& text) { if (body) lv_label_set_text(body, text.c_str()); }
void DisplayManager::setAction(const char* text, TouchAction action, bool visible) {
    if (!actionButton) return;
    visible ? lv_obj_clear_flag(actionButton, LV_OBJ_FLAG_HIDDEN) : lv_obj_add_flag(actionButton, LV_OBJ_FLAG_HIDDEN);
    if (!visible) { cancelHold.reset(); configuredAction = TouchAction::NONE; return; }
    if (configuredAction != action) cancelHold.reset();
    configuredAction = action;
    if (!cancelHold.holding()) lv_label_set_text(actionLabel, text);
    lv_obj_remove_event_cb(actionButton, actionEvent);
    lv_obj_add_event_cb(actionButton, actionEvent, LV_EVENT_ALL,
                        reinterpret_cast<void*>(static_cast<uintptr_t>(action)));
}

void DisplayManager::showMessage(const char* a, const char* b, const char* c) {
    UiLock lock(uiMutex);
    buildSpecial(a ? a : "BAKAP Mini"); String text = b ? b : ""; if (c) text += String("\n") + c; setBody(text);
}
void DisplayManager::showError(const char* msg) {
    UiLock lock(uiMutex); showMessage("Error", msg); }

void DisplayManager::showWiFi(BakapStatus& s, const char* ip) {
    UiLock lock(uiMutex);
    if (&s != &cachedStatus) cachedStatus = s;
    if (ip != cachedIp) strlcpy(cachedIp, ip, sizeof(cachedIp));
    buildBase("Conexion", Screen::WIFI); char text[240];
    snprintf(text, sizeof(text), "WiFi     %s\nIP       %s\nAPI      %s\nServidor %s\n\nmicroSD  %s\nLibre    %.1f / %.1f GB",
             s.wifiConnected ? "Conectado" : "Buscando", ip, s.apiOk ? "Disponible" : "Esperando",
             s.serverStatus, s.sdOk ? "Lista" : "No detectada", s.sdFreeGb, s.sdTotalGb);
    setBody(text); setAction("Parear", TouchAction::PAIR, !s.miniDownloading);
}
void DisplayManager::showServer(BakapStatus& s) {
    UiLock lock(uiMutex);
    if (&s != &cachedStatus) cachedStatus = s;
    buildBase("Servidor", Screen::SERVER); char text[250];
    snprintf(text, sizeof(text), "%s\nEstado   %s\nSistema  %s\nAgente   v%s\n\nCPU      %d cores\nRAM      %.1f GB\nDisco    %.0f GB",
             s.serverName, s.serverStatus, s.serverOS, s.agentVersion, s.cpuCores, s.ramGb, s.diskGb);
    setBody(text); setAction("Parear", TouchAction::PAIR, !s.miniDownloading);
}
void DisplayManager::showBackups(BakapStatus& s) {
    UiLock lock(uiMutex);
    if (&s != &cachedStatus) cachedStatus = s;
    buildBase("Respaldos", Screen::BACKUPS); char text[230];
    snprintf(text, sizeof(text), "Total       %d\nCompletados %d\nFallidos    %d\nEn curso    %d\n\nEn cola     %d\nProgramados %d\nMini SD     %s",
             s.totalBackups, s.completedBackups, s.failedBackups, s.runningBackups,
             s.queueItems, s.scheduledItems, s.miniFileVerified ? "Verificada" : "Lista");
    setBody(text); setAction("Parear", TouchAction::PAIR, !s.miniDownloading);
}
void DisplayManager::showBackupProgress(BakapStatus& s) {
    UiLock lock(uiMutex);
    if (&s != &cachedStatus) cachedStatus = s;
    const bool rebuild = specialView || activeScreen != Screen::PROGRESS; buildBase("Progreso", Screen::PROGRESS);
    if (rebuild) {
        progress = lv_bar_create(lv_scr_act()); lv_obj_set_size(progress, 206, 20);
        lv_obj_align(progress, LV_ALIGN_CENTER, 0, 0); lv_bar_set_range(progress, 0, 100);
        progressLabel = lv_label_create(lv_scr_act()); lv_obj_set_style_text_color(progressLabel, lv_color_hex(0xFFFFFF), 0);
        lv_obj_align(progressLabel, LV_ALIGN_CENTER, 0, 28);
    }
    char text[150]; snprintf(text, sizeof(text), "%s\nEstado: %s", s.latestBackupDatabase, s.latestBackupStatus);
    setBody(text); const int pct = constrain(s.latestBackupProgress, 0, 100);
    if (progress) lv_bar_set_value(progress, pct, LV_ANIM_OFF);
    if (progressLabel) { char value[70]; snprintf(value, sizeof(value), "%d%%   %.1f MB", pct,
        s.latestBackupBytes / (1024.0 * 1024.0)); lv_label_set_text(progressLabel, value); }
    setAction(s.miniDownloading ? "Cancelar\n5 s" : "Parear",
              s.miniDownloading ? TouchAction::CANCEL_DOWNLOAD : TouchAction::PAIR, true);
}
void DisplayManager::showDashboard(BakapStatus& s) {
    UiLock lock(uiMutex);
    if (&s != &cachedStatus) cachedStatus = s;
    buildBase("BAKAP Mini", Screen::DASHBOARD); char text[220];
    snprintf(text, sizeof(text), "Servidores   %d / %d\nRespaldos    %d / %d\nFallidos     %d\n\nUltimo\n%s\n%s",
             s.onlineServers, s.totalServers, s.completedBackups, s.totalBackups,
             s.failedBackups, s.latestBackupDatabase, s.latestBackupStatus);
    setBody(text); setAction("Parear", TouchAction::PAIR, !s.miniDownloading);
}
void DisplayManager::showPairingCode(const char* code, int secondsLeft) {
    UiLock lock(uiMutex);
    if (!specialView || !title || strcmp(lv_label_get_text(title), "Parear Mini") != 0) {
        buildSpecial("Parear Mini"); actionButton = lv_btn_create(lv_scr_act()); lv_obj_set_size(actionButton, 130, 44);
        lv_obj_set_ext_click_area(actionButton, 12);
        lv_obj_align(actionButton, LV_ALIGN_BOTTOM_MID, 0, -18);
        lv_obj_add_event_cb(actionButton, actionEvent, LV_EVENT_CLICKED,
                            reinterpret_cast<void*>(static_cast<uintptr_t>(TouchAction::CANCEL_PAIRING)));
        actionLabel = lv_label_create(actionButton); lv_label_set_text(actionLabel, "Cancelar"); lv_obj_center(actionLabel);
    }
    char text[120]; snprintf(text, sizeof(text), "Codigo\n\n%s\n\nExpira en %d s", code, secondsLeft); setBody(text);
}
void DisplayManager::clear() {
    UiLock lock(uiMutex); cancelHold.reset(); configuredAction = TouchAction::NONE; lv_obj_clean(lv_scr_act()); activeScreen = Screen::COUNT; specialView = true; }
