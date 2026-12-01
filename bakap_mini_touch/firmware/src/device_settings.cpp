#include "device_settings.h"
#include <WiFi.h>

namespace {
constexpr uint32_t SETTINGS_VERSION = 1;
}

bool SettingsStore::load(DeviceSettings& s) {
    Preferences prefs;
    if (!prefs.begin("bakap-mini", true)) return false;
    const uint32_t version = prefs.getUInt("version", 0);
    s.wifiSsid = prefs.getString("ssid", "");
    s.wifiPassword = prefs.getString("wifi-pass", "");
    s.apiUrl = prefs.getString("api-url", "");
    s.deviceToken = prefs.getString("dev-token", "");
    s.deviceUuid = prefs.getString("dev-uuid", "");
    s.agentUuid = prefs.getString("agent-uuid", "");
    s.serverId = prefs.getInt("server-id", 0);
    prefs.end();
    if (s.deviceUuid.isEmpty()) s.deviceUuid = hardwareUuid();
    s.configured = version == SETTINGS_VERSION && !s.wifiSsid.isEmpty() && !s.apiUrl.isEmpty();
    return s.configured;
}

bool SettingsStore::save(const DeviceSettings& s) {
    if (s.wifiSsid.isEmpty() || s.wifiSsid.length() > 32 ||
        s.wifiPassword.length() > 63 || s.apiUrl.length() > 160 ||
        (!s.apiUrl.startsWith("http://") && !s.apiUrl.startsWith("https://")) ||
        s.deviceToken.length() > 160 || s.agentUuid.length() > 64 ||
        s.serverId < 0) return false;
    Preferences prefs;
    if (!prefs.begin("bakap-mini", false)) return false;
    bool ok = prefs.putString("ssid", s.wifiSsid) > 0;
    ok = prefs.putString("wifi-pass", s.wifiPassword) >= 0 && ok;
    ok = prefs.putString("api-url", s.apiUrl) > 0 && ok;
    ok = prefs.putString("dev-token", s.deviceToken) >= 0 && ok;
    ok = prefs.putString("dev-uuid", s.deviceUuid.isEmpty() ? hardwareUuid() : s.deviceUuid) > 0 && ok;
    ok = prefs.putString("agent-uuid", s.agentUuid) >= 0 && ok;
    ok = prefs.putInt("server-id", s.serverId) > 0 && ok;
    ok = prefs.putUInt("version", SETTINGS_VERSION) > 0 && ok;
    prefs.end();
    return ok;
}

bool SettingsStore::clear() {
    Preferences prefs;
    if (!prefs.begin("bakap-mini", false)) return false;
    const bool ok = prefs.clear();
    prefs.end();
    return ok;
}

String SettingsStore::hardwareUuid() {
    const uint64_t mac = ESP.getEfuseMac();
    char out[37];
    snprintf(out, sizeof(out), "ba4a0000-%04x-4%03x-8%03x-%012llx",
             uint16_t(mac >> 32), uint16_t(mac >> 20) & 0x0fff,
             uint16_t(mac >> 8) & 0x0fff,
             static_cast<unsigned long long>(mac & 0xffffffffffffULL));
    return String(out).substring(0, 36);
}
