#pragma once

#include <Arduino.h>
#include <Preferences.h>

struct DeviceSettings {
    String wifiSsid;
    String wifiPassword;
    String apiUrl;
    String deviceToken;
    String deviceUuid;
    String agentUuid;
    int serverId = 0;
    bool configured = false;
};

class SettingsStore {
public:
    bool load(DeviceSettings& settings);
    bool save(const DeviceSettings& settings);
    bool clear();
    static String hardwareUuid();
};
