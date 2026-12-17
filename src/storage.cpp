#include "storage.h"
#include "wifi_config.h"
#include <Arduino.h>
#include <Preferences.h>

namespace {
Preferences prefs;
bool ready = false;
constexpr const char *kKey = "settings";
}

Settings defaultSettings() {
    Settings s;
    strlcpy(s.ntp, validNtpHost(kNtpServer) ? kNtpServer : "pool.ntp.org", sizeof s.ntp);
    return s;
}

Settings loadSettings() {
    Settings s = defaultSettings();
    ready = prefs.begin("alarm-clock");
    if (!ready) {
        Serial.println("NVS: settings namespace unavailable");
        return s;
    }
    if (!prefs.isKey(kKey)) {
        if (strlen(kWifiSsid) < sizeof s.ssid && strlen(kWifiPassword) < sizeof s.password &&
            *kWifiSsid && validWifiPassword(kWifiPassword)) {
            strlcpy(s.ssid, kWifiSsid, sizeof s.ssid);
            strlcpy(s.password, kWifiPassword, sizeof s.password);
        }
        if (saveSettings(s)) return s;
        Serial.println("NVS: could not initialize settings");
        return defaultSettings();
    }

    const size_t length = prefs.getBytesLength(kKey);
    if (length == sizeof(Settings)) {
        Settings saved;
        if (prefs.getBytes(kKey, &saved, sizeof saved) == sizeof saved && validSettings(saved)) return saved;
    } else if (length == sizeof(LegacySettings)) {
        LegacySettings legacy;
        Settings upgraded;
        bool saved = false;
        if (prefs.getBytes(kKey, &legacy, sizeof legacy) == sizeof legacy &&
            migrateLegacySettings(legacy, upgraded, saveSettings, saved)) {
            if (!saved) Serial.println("NVS: could not save upgraded settings; keeping legacy record for retry");
            return upgraded;
        }
    }
    Serial.println("NVS: invalid settings or unsupported version; using defaults");
    saveSettings(s);
    return s;
}

bool saveSettings(const Settings &s) {
    return ready && validSettings(s) && prefs.putBytes(kKey, &s, sizeof s) == sizeof s;
}
