#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include "config.h"
#include "api_client.h"
#include "device_settings.h"
#include "display.h"
#include "sd_logger.h"

namespace {
DeviceSettings settings;
SettingsStore settingsStore;
BakapStatus status;
Screen currentScreen = Screen::WIFI;
ApiClient api;
DisplayManager display;
SdLogger sdlog;
String serialLine;
unsigned long lastPoll = 0, lastWifiAttempt = 0;
unsigned long wifiDisconnectedAt = 0, lastUsbWifiRequest = 0;
bool downloadAttempted = false;
unsigned long nextDownloadRetryAt = 0;
uint8_t downloadRetryCount = 0;
bool initialBackupObserved = false;
String observedBackupId;
bool pairingActive = false;
bool pairingRequested = false;
bool cancelDownloadRequested = false;
uint64_t downloadStartFreeBytes = 0;
char pairingCode[7] = "";
unsigned long pairingExpiresAt = 0, lastPairingPoll = 0;
String restoreBackupId;
int restoreServerId = 0;
uint64_t restoreSizeBytes = 0;
String restoreAttemptedId;
unsigned long restoreLastAttempt = 0;

void showCurrentScreen();
void updateSdStatus();

void beginPairingMode() {
    if (WiFi.status() != WL_CONNECTED || settings.apiUrl.isEmpty()) {
        display.showMessage("SIN CONEXION", "Conecta WiFi");
        return;
    }
    snprintf(pairingCode, sizeof(pairingCode), "%06u", esp_random() % 1000000);
    DynamicJsonDocument doc(256);
    doc["deviceUuid"] = settings.deviceUuid;
    doc["pairingCode"] = pairingCode;
    String body; serializeJson(doc, body);
    ApiResult result = api.post("/mini-devices/pairing/start", body.c_str());
    if (!result.success) {
        display.showMessage("ERROR PAREO", "Reintenta");
        return;
    }
    pairingActive = true;
    pairingExpiresAt = millis() + 300000UL;
    lastPairingPoll = 0;
    Serial.printf("[PAIR] Codigo %s activo por 5 minutos\n", pairingCode);
}

void pollScreenButton() {
    const Screen visible = display.visibleScreen();
    if (visible != Screen::COUNT) currentScreen = visible;
    const TouchAction action = display.takeAction();
    if (action == TouchAction::NONE) return;
    if (action == TouchAction::CANCEL_PAIRING) {
        pairingActive = false;
        pairingCode[0] = '\0';
        display.showMessage("PAREO CANCELADO", "Modo normal");
        Serial.println("[PAIR] Cancelado por el usuario");
    } else if (action == TouchAction::CANCEL_DOWNLOAD && status.miniDownloading && currentScreen == Screen::PROGRESS) {
        cancelDownloadRequested = true;
    } else if (action == TouchAction::PAIR && !status.miniDownloading) {
        pairingRequested = true;
    } else if (!pairingActive && (action == TouchAction::NEXT || action == TouchAction::PREVIOUS)) {
        const int count = static_cast<int>(Screen::COUNT);
        const int delta = action == TouchAction::NEXT ? 1 : -1;
        currentScreen = static_cast<Screen>((static_cast<int>(currentScreen) + delta + count) % count);
        showCurrentScreen();
    }
}

void pollPairingMode() {
    if (!pairingActive) return;
    const long remainingMs = static_cast<long>(pairingExpiresAt - millis());
    if (remainingMs <= 0) {
        pairingActive = false;
        display.showMessage("CODIGO EXPIRADO", "Manten 3 segundos");
        return;
    }
    display.showPairingCode(pairingCode, (remainingMs + 999) / 1000);
    if (millis() - lastPairingPoll < 3000) return;
    lastPairingPoll = millis();
    DynamicJsonDocument request(256);
    request["deviceUuid"] = settings.deviceUuid;
    request["pairingCode"] = pairingCode;
    String body; serializeJson(request, body);
    ApiResult result = api.post("/mini-devices/pairing/result", body.c_str());
    if (!result.success) return;
    DynamicJsonDocument response(512);
    if (deserializeJson(response, result.body) != DeserializationError::Ok || response["state"] != "paired") return;
    settings.deviceToken = response["deviceToken"].as<String>();
    settings.serverId = response["serverId"] | 0;
    if (!settingsStore.save(settings)) {
        display.showMessage("ERROR GUARDANDO", "Reintenta pareo");
        pairingActive = false;
        return;
    }
    api.configure(settings.apiUrl, settings.deviceToken);
    pairingActive = false;
    display.showMessage("MINI PAREADO", "Servidor guardado");
    Serial.println("[PAIR] Credenciales recibidas y guardadas");
}

bool showDownloadProgress(uint8_t progress) {
    static uint8_t lastRenderedProgress = 255;
    status.miniDownloading = true;
    status.latestBackupProgress = progress;
    if (downloadStartFreeBytes && status.latestBackupBytes) {
        const uint64_t projected = status.latestBackupBytes * progress / 100ULL;
        const uint64_t freeNow = downloadStartFreeBytes > projected
            ? downloadStartFreeBytes - projected : 0;
        status.sdFreeGb = freeNow / (1024.0f * 1024.0f * 1024.0f);
    }
    strlcpy(status.latestBackupStatus, "descargando", sizeof(status.latestBackupStatus));
    display.updateStatus(status);
    pollScreenButton();
    if (cancelDownloadRequested || pairingRequested) return false;
    if (progress == lastRenderedProgress) return true;
    lastRenderedProgress = progress;
    if (progress % 5 == 0) Serial.printf("[SD] Descarga %u%%\n", progress);
    if (currentScreen == Screen::PROGRESS) display.showBackupProgress(status);
    return true;
}

void emitStatus() {
    DynamicJsonDocument doc(512);
    doc["event"] = "status";
    doc["configured"] = settings.configured;
    doc["deviceUuid"] = settings.deviceUuid;
    doc["serverId"] = settings.serverId;
    doc["wifiConnected"] = WiFi.status() == WL_CONNECTED;
    doc["ip"] = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "";
    doc["sdReady"] = sdlog.isOk();
    doc["fileVerified"] = status.miniFileVerified;
    doc["apiOk"] = status.apiOk;
    doc["miniDownloading"] = status.miniDownloading;
    doc["initialBackupObserved"] = initialBackupObserved;
    doc["downloadAttempted"] = downloadAttempted;
    doc["latestBackupId"] = status.latestBackupId;
    doc["latestBackupStatus"] = status.latestBackupStatus;
    doc["latestBackupProgress"] = status.latestBackupProgress;
    doc["miniStoredBytes"] = status.miniFileBytes;
    serializeJson(doc, Serial);
    Serial.println();
}

void reportMiniBackup(const char* miniStatus, uint64_t sizeBytes = 0) {
    if (!status.apiOk || strlen(status.latestBackupId) == 0) return;
    DynamicJsonDocument doc(256);
    doc["status"] = miniStatus;
    if (sizeBytes) doc["sizeBytes"] = sizeBytes;
    String body; serializeJson(doc, body);
    const String path = String("/mini-devices/device/") + settings.deviceUuid +
        "/backups/" + status.latestBackupId + "/report";
    ApiResult response = api.post(path.c_str(), body.c_str());
    if (!response.success) Serial.printf("[MINI] No se pudo reportar %s\n", miniStatus);
}

void applyRuntimeSettings() {
    api.configure(settings.apiUrl, settings.deviceToken);
    WiFi.disconnect(true, false);
    delay(100);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.setHostname(BAKAP_MINI_DEVICE_NAME);
    WiFi.begin(settings.wifiSsid.c_str(), settings.wifiPassword.c_str());
    lastWifiAttempt = millis();
    wifiDisconnectedAt = millis();
}

void handleUsbCommand(const String& line) {
    DynamicJsonDocument doc(1024);
    if (deserializeJson(doc, line) != DeserializationError::Ok) {
        Serial.println("{\"event\":\"error\",\"reason\":\"json_invalid\"}"); return;
    }
    const String command = doc["cmd"] | "";
    if (command == "hello") {
        DynamicJsonDocument response(256);
        response["event"] = "bakap-mini";
        response["protocol"] = 2;
        response["deviceUuid"] = settings.deviceUuid;
        response["configured"] = settings.configured;
        response["wifiConnected"] = WiFi.status() == WL_CONNECTED;
        serializeJson(response, Serial); Serial.println();
        return;
    }
    if (command == "status") { emitStatus(); return; }
    if (command == "retry-download") {
        const String requestedId = doc["backupId"] | "";
        if (!settings.configured || !status.apiOk || !status.sdOk || status.miniDownloading || pairingActive ||
            requestedId.isEmpty() || requestedId != status.latestBackupId || !status.latestBackupLocalAvailable ||
            strcmp(status.latestBackupStatus, "completed") != 0) {
            Serial.println("{\"event\":\"retry-download\",\"accepted\":false}"); return;
        }
        // Explicit USB retry of the current assigned job; normal authentication,
        // file handling and reporting still apply in downloadLatestBackupIfNeeded.
        initialBackupObserved = true; observedBackupId = requestedId;
        downloadAttempted = false; nextDownloadRetryAt = 0; downloadRetryCount = 0;
        Serial.println("{\"event\":\"retry-download\",\"accepted\":true}"); return;
    }
    if (command == "benchmark") {
        if (status.miniDownloading || pairingActive) {
            Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"device_busy\"}"); return;
        }
        const String mode = doc["mode"] | "";
        if (mode == "space") {
            const uint32_t firstStart = millis(); const uint64_t firstFree = sdlog.freeBytes();
            const uint32_t firstMs = millis() - firstStart;
            const uint32_t secondStart = millis(); const uint64_t secondFree = sdlog.freeBytes();
            Serial.printf("{\"event\":\"benchmark-space\",\"firstMs\":%lu,\"secondMs\":%lu,\"same\":%s}\n",
                (unsigned long)firstMs, (unsigned long)(millis() - secondStart), firstFree == secondFree ? "true" : "false");
        } else if (mode == "cleanup") {
            const String path = doc["path"] | "";
            bool valid = path.length() == 22 && path.startsWith("/touch-dl-") && path.endsWith(".tmp");
            for (size_t i = 10; i < 18 && valid; ++i) valid = isxdigit(path[i]);
            const bool cleaned = valid && (!sdlog.exists(path.c_str()) || sdlog.remove(path.c_str()));
            Serial.printf("{\"event\":\"benchmark-cleaned\",\"ok\":%s}\n", cleaned ? "true" : "false");
        } else if (mode == "sd") {
            sdlog.benchmarkSd(doc["bytes"] | 23228863UL, doc["blockBytes"] | 65536UL, doc["dedicated"] | false);
        } else if ((mode == "network" || mode == "download") && WiFi.status() == WL_CONNECTED) {
            const String backupId = doc["backupId"].is<const char*>() ? doc["backupId"].as<String>() : String(status.latestBackupId);
            const uint32_t bytes = doc["bytes"] | uint32_t(status.latestBackupBytes);
            bool valid = backupId.length() == 36 && bytes > 0 && bytes <= 32UL * 1024 * 1024;
            for (size_t i = 0; i < backupId.length(); ++i)
                if (backupId[i] != '-' && !isxdigit(backupId[i])) valid = false;
            if (!valid) {
                Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"invalid_backup\"}"); return;
            }
            const String url = settings.apiUrl + "/api/mini-devices/device/" + settings.deviceUuid +
                "/backups/" + backupId + "/download";
            if (mode == "download") sdlog.benchmarkDownload(url, settings.deviceToken, bytes, doc["pipeline"] | true, doc["cancelAt"] | uint8_t(101));
            else sdlog.benchmarkNetwork(url, settings.deviceToken, bytes);
        } else Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"invalid_mode_or_backup\"}");
        return;
    }
    if (command == "sd-list") {
        Serial.println("{\"event\":\"sd-list-start\"}");
        sdlog.printTree();
        Serial.println("{\"event\":\"sd-list-end\"}");
        return;
    }
    if (command == "sd-clean") {
        const uint16_t removed = sdlog.cleanupIncomplete();
        Serial.printf("{\"event\":\"sd-clean-complete\",\"removed\":%u}\n", removed);
        updateSdStatus();
        return;
    }
    if (command == "sd-sha256") {
        const String path = doc["path"] | "";
        String checksum;
        uint64_t size = 0;
        if (path.isEmpty() || !sdlog.sha256File(path.c_str(), checksum, size)) {
            Serial.println("{\"event\":\"error\",\"reason\":\"hash_failed\"}"); return;
        }
        DynamicJsonDocument response(256);
        response["event"] = "sd-sha256";
        response["path"] = path;
        response["size"] = size;
        response["sha256"] = checksum;
        serializeJson(response, Serial); Serial.println();
        return;
    }
    if (command == "configure") {
        DeviceSettings proposed = settings;
        proposed.wifiSsid = doc["wifiSsid"] | "";
        proposed.wifiPassword = doc["wifiPassword"] | "";
        proposed.apiUrl = doc["apiUrl"] | "";
        proposed.deviceToken = doc["deviceToken"] | "";
        proposed.agentUuid = doc["agentUuid"] | "";
        proposed.serverId = doc["serverId"] | 0;
        proposed.deviceUuid = settings.deviceUuid.isEmpty() ? SettingsStore::hardwareUuid() : settings.deviceUuid;
        if (!settingsStore.save(proposed)) {
            Serial.println("{\"event\":\"error\",\"reason\":\"config_invalid\"}"); return;
        }
        settings = proposed; settings.configured = true;
        applyRuntimeSettings();
        display.showMessage("CONFIG GUARDADA", "Probando WiFi...");
        Serial.println("{\"event\":\"configured\",\"saved\":true}"); return;
    }
    if (command == "credentials") {
        DeviceSettings proposed = settings;
        proposed.deviceToken = doc["deviceToken"] | "";
        if (doc["serverId"].is<int>()) proposed.serverId = doc["serverId"].as<int>();
        if (proposed.deviceToken.isEmpty() || !settingsStore.save(proposed)) {
            Serial.println("{\"event\":\"error\",\"reason\":\"credentials_invalid\"}"); return;
        }
        settings = proposed; settings.configured = true; api.configure(settings.apiUrl, settings.deviceToken);
        Serial.println("{\"event\":\"credentials_saved\",\"saved\":true}"); return;
    }
    if (command == "network") {
        DeviceSettings proposed = settings;
        proposed.wifiSsid = doc["wifiSsid"] | "";
        proposed.wifiPassword = doc["wifiPassword"] | "";
        proposed.apiUrl = doc["apiUrl"] | "";
        if (proposed.wifiSsid.isEmpty() || proposed.apiUrl.isEmpty() ||
            !settingsStore.save(proposed)) {
            Serial.println("{\"event\":\"error\",\"reason\":\"network_invalid\"}"); return;
        }
        settings = proposed; settings.configured = true;
        applyRuntimeSettings();
        display.showMessage("RED GUARDADA", "Conectando WiFi...");
        Serial.println("{\"event\":\"network_saved\",\"saved\":true}"); return;
    }
    if (command == "api") {
        DeviceSettings proposed = settings;
        proposed.apiUrl = doc["apiUrl"] | "";
        if (proposed.apiUrl.isEmpty() || !settingsStore.save(proposed)) {
            Serial.println("{\"event\":\"error\",\"reason\":\"api_invalid\"}"); return;
        }
        settings = proposed; settings.configured = true;
        api.configure(settings.apiUrl, settings.deviceToken);
        Serial.println("{\"event\":\"api_saved\",\"saved\":true}"); return;
    }
    if (command == "wifi") {
        DeviceSettings proposed = settings;
        proposed.wifiSsid = doc["wifiSsid"] | "";
        proposed.wifiPassword = doc["wifiPassword"] | "";
        if (proposed.wifiSsid.isEmpty() || proposed.apiUrl.isEmpty() ||
            !settingsStore.save(proposed)) {
            Serial.println("{\"event\":\"error\",\"reason\":\"wifi_invalid\"}"); return;
        }
        settings = proposed; settings.configured = true;
        applyRuntimeSettings();
        display.showMessage("WIFI RECIBIDA", "Conectando...");
        Serial.println("{\"event\":\"wifi_saved\",\"saved\":true}"); return;
    }
    if (command == "clear" && doc["confirm"] == "CLEAR") {
        settingsStore.clear();
        Serial.println("{\"event\":\"cleared\",\"restartRequired\":true}");
        display.showMessage("CONFIG BORRADA", "Reinicia por USB"); return;
    }
    Serial.println("{\"event\":\"error\",\"reason\":\"command_unknown\"}");
}

void pollUsb() {
    while (Serial.available()) {
        const char c = char(Serial.read());
        if (c == '\n') {
            serialLine.trim(); if (!serialLine.isEmpty()) handleUsbCommand(serialLine); serialLine = "";
        } else if (c != '\r' && serialLine.length() < 1000) serialLine += c;
    }
}

void connectWifiIfNeeded() {
    if (!settings.configured || WiFi.status() == WL_CONNECTED || millis() - lastWifiAttempt < 15000) return;
    Serial.println("[WiFi] Reintentando conexion");
    WiFi.disconnect(false, false);
    WiFi.setSleep(false);
    WiFi.begin(settings.wifiSsid.c_str(), settings.wifiPassword.c_str());
    lastWifiAttempt = millis();
}

// When the saved network is unavailable, keep the normal reconnect loop but
// also advertise a recovery request over USB. A desktop bridge can answer with
// the currently active WiFi without erasing pairing or API credentials.
void requestWifiFromUsbIfOffline() {
    if (!settings.configured || WiFi.status() == WL_CONNECTED) {
        wifiDisconnectedAt = 0;
        return;
    }
    const unsigned long now = millis();
    if (wifiDisconnectedAt == 0) wifiDisconnectedAt = now;
    if (now - wifiDisconnectedAt < 15000UL || now - lastUsbWifiRequest < 3000UL) return;
    lastUsbWifiRequest = now;
    DynamicJsonDocument request(256);
    request["event"] = "wifi-config-request";
    request["protocol"] = 2;
    request["deviceUuid"] = settings.deviceUuid;
    serializeJson(request, Serial); Serial.println();
    display.showMessage("SIN INTERNET", "Buscando WiFi USB");
}

void updateSdStatus() {
    status.sdOk = sdlog.isOk();
    if (!status.sdOk) return;
    const float bytesPerGb = 1024.0f * 1024.0f * 1024.0f;
    const uint64_t total = sdlog.totalBytes();
    status.sdTotalGb = total / bytesPerGb;
    // Read the filesystem itself so files from previous boots, incomplete
    // transfers and manually copied backups are all reflected on screen.
    const uint64_t free = sdlog.freeBytes();
    status.sdFreeGb = min(free, total) / bytesPerGb;
}

void fetchData() {
    status.apiOk = false;
    if (WiFi.status() != WL_CONNECTED || settings.apiUrl.isEmpty()) return;
    const String statusPath = String("/mini-devices/device/") + settings.deviceUuid + "/status";
    ApiResult response = api.get(statusPath.c_str());
    if (response.success) {
        status.apiOk = true; DynamicJsonDocument doc(2048);
        if (deserializeJson(doc, response.body) == DeserializationError::Ok) {
            const char* serverState = doc["server"]["status"] | "???";
            strlcpy(status.serverName, doc["server"]["name"] | "???", sizeof(status.serverName));
            strlcpy(status.serverStatus, serverState, sizeof(status.serverStatus));
            strlcpy(status.serverOS, doc["server"]["os"] | "???", sizeof(status.serverOS));
            strlcpy(status.agentVersion, doc["server"]["agent_version"] | "???", sizeof(status.agentVersion));
            status.cpuCores = doc["server"]["cpu_cores"] | 0;
            status.ramGb = doc["server"]["ram_gb"] | 0.0f;
            status.diskGb = doc["server"]["disk_gb"] | 0.0f;
            status.onlineServers = doc["server"]["onlineCount"] | (strcmp(serverState, "online") == 0 ? 1 : 0);
            status.totalServers = doc["server"]["count"] | 1;
            status.totalBackups = doc["backups"]["total"] | 0;
            status.completedBackups = doc["backups"]["completed"] | 0;
            status.failedBackups = doc["backups"]["failed"] | 0;
            status.runningBackups = doc["backups"]["running"] | 0;
            status.queueItems = doc["backups"]["queue"] | 0;
            status.scheduledItems = doc["backups"]["scheduled"] | 0;
            JsonObject latest = doc["backups"]["latest"];
            if (!latest.isNull()) {
                strlcpy(status.latestBackupDatabase, latest["database"] | "--", sizeof(status.latestBackupDatabase));
                strlcpy(status.latestBackupStatus, latest["status"] | "esperando", sizeof(status.latestBackupStatus));
                strlcpy(status.latestBackupId, latest["id"] | "", sizeof(status.latestBackupId));
                strlcpy(status.latestBackupChecksum, latest["checksumSha256"] | "", sizeof(status.latestBackupChecksum));
                status.latestBackupServerId = latest["serverId"] | settings.serverId;
                status.latestBackupProgress = latest["progress"] | 0;
                status.latestBackupBytes = latest["downloadSizeBytes"] | 0ULL;
                status.latestBackupLocalAvailable = latest["localAvailable"] | false;
                const String incomingBackupId = status.latestBackupId;
                if (!initialBackupObserved) {
                    // On startup, observe the current backup without
                    // automatically downloading or resuming it.
                    observedBackupId = incomingBackupId;
                    initialBackupObserved = true;
                    downloadAttempted = true;
                } else if (!incomingBackupId.isEmpty() && incomingBackupId != observedBackupId) {
                    observedBackupId = incomingBackupId;
                    downloadAttempted = false;
                    nextDownloadRetryAt = 0;
                    downloadRetryCount = 0;
                }
            } else if (!initialBackupObserved) {
                // An empty queue is still a valid initial observation. This
                // lets the first backup created after boot be recognized as
                // new, while preserving the rule that an already pending
                // backup is not resumed automatically on startup.
                observedBackupId = "";
                initialBackupObserved = true;
                downloadAttempted = false;
                nextDownloadRetryAt = 0;
                downloadRetryCount = 0;
            }
            JsonObject restore = doc["restore"];
            if (!restore.isNull()) {
                restoreBackupId = restore["backupId"].as<String>();
                restoreServerId = restore["serverId"] | 0;
                restoreSizeBytes = restore["sizeBytes"] | 0ULL;
            } else {
                restoreBackupId = "";
                restoreServerId = 0;
                restoreSizeBytes = 0;
            }
        }
    }
    status.lastUpdate = millis();
}

void uploadRestoreIfNeeded() {
    if (!status.apiOk || !status.sdOk || status.miniDownloading || restoreBackupId.isEmpty() || restoreServerId <= 0) return;
    if (restoreAttemptedId == restoreBackupId && millis() - restoreLastAttempt < 30000UL) return;
    restoreAttemptedId = restoreBackupId;
    restoreLastAttempt = millis();
    const String filePath = String("/servers/") + restoreServerId + "/v2-" + restoreBackupId.substring(0, 8) + ".enc";
    if (!sdlog.exists(filePath.c_str()) || (restoreSizeBytes && sdlog.fileSize(filePath.c_str()) != restoreSizeBytes)) {
        Serial.printf("[RESTORE] Archivo Mini ausente o con tamaño incorrecto: %s\n", filePath.c_str());
        return;
    }
    display.showMessage("RESTAURANDO", "Enviando respaldo");
    const String url = settings.apiUrl + "/api/mini-devices/device/" + settings.deviceUuid +
        "/backups/" + restoreBackupId + "/restore-upload";
    const bool ok = sdlog.uploadFile(url, settings.deviceToken, filePath.c_str());
    display.showMessage(ok ? "ARCHIVO ENVIADO" : "ERROR RESTAURAR", ok ? "Agente trabajando" : "Reintentando luego");
    Serial.println(ok ? "[RESTORE] Archivo enviado desde microSD" : "[RESTORE] Fallo al enviar archivo");
}

void downloadLatestBackupIfNeeded() {
    if (!status.apiOk || !status.sdOk || !status.latestBackupLocalAvailable ||
        strcmp(status.latestBackupStatus, "completed") != 0 || strlen(status.latestBackupId) == 0) return;
    // Each assigned server has an independent directory. Transfers are queued
    // by the API and processed one at a time because the ESP32 has one SD bus.
    const int backupServerId = status.latestBackupServerId > 0
        ? status.latestBackupServerId : settings.serverId;
    const String serverDir = String("/servers/") + backupServerId;
    if (!sdlog.ensureDir(serverDir.c_str())) return;
    const String checksumIndex = serverDir + "/checksums.idx";
    // v2 uses an atomic temporary-file flow. The final name exists only after
    // every expected byte was written successfully.
    const String sdPath = serverDir + "/v2-" + String(status.latestBackupId).substring(0, 8) + ".enc";
    const String tempPath = serverDir + "/v2-" + String(status.latestBackupId).substring(0, 8) + ".part";
    if (sdlog.exists(sdPath.c_str())) {
        const uint64_t stored = sdlog.fileSize(sdPath.c_str());
        if (stored > 0 && (!status.latestBackupBytes || stored == status.latestBackupBytes)) {
            status.miniFileBytes = stored;
            status.miniFileVerified = true;
            status.latestBackupProgress = 100;
            strlcpy(status.latestBackupStatus, "en microSD", sizeof(status.latestBackupStatus));
            updateSdStatus();
            reportMiniBackup("completed", stored);
            return;
        }
        sdlog.remove(sdPath.c_str());
    }
    if (sdlog.exists(tempPath.c_str())) sdlog.remove(tempPath.c_str());
    if (strlen(status.latestBackupChecksum) == 64 &&
        sdlog.hasChecksum(checksumIndex.c_str(), status.latestBackupChecksum)) {
        status.latestBackupProgress = 100;
        status.miniFileVerified = true;
        strlcpy(status.latestBackupStatus, "duplicado", sizeof(status.latestBackupStatus));
        downloadAttempted = true;
        reportMiniBackup("skipped");
        return;
    }
    if (downloadAttempted) return;
    if (nextDownloadRetryAt && static_cast<long>(millis() - nextDownloadRetryAt) < 0) return;
    downloadAttempted = true;
    reportMiniBackup("syncing");
    const String url = settings.apiUrl + "/api/mini-devices/device/" + settings.deviceUuid +
        "/backups/" + status.latestBackupId + "/download";
    status.latestBackupProgress = 0;
    downloadStartFreeBytes = sdlog.freeBytes();
    cancelDownloadRequested = false;
    const uint32_t transferStartedAt = millis();
    bool ok = sdlog.downloadFile(url, settings.deviceToken, tempPath.c_str(),
                                 status.latestBackupBytes, showDownloadProgress);
    const uint32_t downloadMs = millis() - transferStartedAt;
    if (ok && strlen(status.latestBackupChecksum) == 64) {
        ok = sdlog.verifyFile(tempPath.c_str(), status.latestBackupBytes,
                              status.latestBackupChecksum);
        if (!ok) Serial.println("[DOWNLOAD] SHA-256 no coincide; archivo descartado");
    }
    const uint32_t verifyMs = millis() - transferStartedAt - downloadMs;
    Serial.printf("{\"event\":\"transfer-timing\",\"bytes\":%llu,\"downloadMs\":%lu,\"verifyMs\":%lu,\"ok\":%s}\n",
        (unsigned long long)status.latestBackupBytes, (unsigned long)downloadMs,
        (unsigned long)verifyMs, ok ? "true" : "false");
    if (ok) ok = sdlog.rename(tempPath.c_str(), sdPath.c_str());
    if (ok && strlen(status.latestBackupChecksum) == 64) {
        sdlog.rememberChecksum(checksumIndex.c_str(), status.latestBackupChecksum,
                               sdPath.c_str(), status.latestBackupBytes);
    }
    if (!ok && sdlog.exists(tempPath.c_str())) sdlog.remove(tempPath.c_str());
    const bool cancelled = cancelDownloadRequested;
    if (!ok && !cancelDownloadRequested) {
        downloadAttempted = false;
        const uint8_t exponent = min<uint8_t>(downloadRetryCount, 5);
        const unsigned long retryDelay = min<unsigned long>(60000UL << exponent, 1800000UL);
        nextDownloadRetryAt = millis() + retryDelay;
        if (downloadRetryCount < 6) ++downloadRetryCount;
        Serial.printf("[DOWNLOAD] Reintento en %lu segundos\n", retryDelay / 1000UL);
    }
    if (!ok && pairingRequested) downloadAttempted = false;
    status.miniDownloading = false;
    display.updateStatus(status);
    strlcpy(status.latestBackupStatus, ok ? "en microSD" : cancelled ? "cancelado" : "error descarga", sizeof(status.latestBackupStatus));
    status.latestBackupProgress = ok ? 100 : 0;
    cancelDownloadRequested = false;
    downloadStartFreeBytes = 0;
    if (ok) { status.miniFileBytes += status.latestBackupBytes; status.miniFileVerified = true; downloadRetryCount = 0; nextDownloadRetryAt = 0; }
    reportMiniBackup(ok ? "completed" : cancelled ? "skipped" : "failed",
                     ok ? status.latestBackupBytes : 0);
    updateSdStatus();
}

void showCurrentScreen() {
    const Screen visible = display.visibleScreen();
    if (visible != Screen::COUNT) currentScreen = visible;
    String ip = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "--";
    display.showStatus(status, ip.c_str());
}
}

void setup() {
    Serial.begin(115200); delay(500); Serial.println("\n=== BAKAP Mini Touch v1.0 ===");
    display.init();
    settingsStore.load(settings);
    if (!settings.configured) {
        settings.deviceUuid = SettingsStore::hardwareUuid();
        display.showMessage("CONFIGURAR USB", "Esperando equipo..."); emitStatus();
    } else {
        applyRuntimeSettings(); display.showMessage("CONFIG CARGADA", "Conectando WiFi...");
    }
    status.sdOk = sdlog.init();
    updateSdStatus();
    lastPoll = millis() - BAKAP_POLL_INTERVAL_MS;
}

void loop() {
    display.tick();
    pollUsb(); connectWifiIfNeeded(); status.wifiConnected = WiFi.status() == WL_CONNECTED;
    requestWifiFromUsbIfOffline();
    pollScreenButton();
    if (pairingRequested && !pairingActive) {
        pairingRequested = false;
        beginPairingMode();
    }
    pollPairingMode();
    if (!pairingActive && settings.configured && millis() - lastPoll >= BAKAP_POLL_INTERVAL_MS) {
        updateSdStatus(); fetchData(); downloadLatestBackupIfNeeded(); uploadRestoreIfNeeded(); lastPoll = millis();
    }
    const bool usbWifiRecovery = wifiDisconnectedAt != 0 && millis() - wifiDisconnectedAt >= 15000UL;
    if (!pairingActive && settings.configured && !usbWifiRecovery) showCurrentScreen();
    delay(100);
}
