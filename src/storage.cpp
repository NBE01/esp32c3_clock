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

    uint8_t buffer[sizeof(StoredSettings)];
    const auto length = prefs.getBytesLength(kKey);
    if (length <= sizeof buffer && length && prefs.getBytes(kKey, buffer, length) == length &&
        decodeSettings(buffer, length, s)) {
        if (length != sizeof(StoredSettings) && !saveSettings(s))
            Serial.println("NVS: migration could not be saved; using migrated settings in RAM");
        return s;
    }
    Serial.println("NVS: invalid settings or unsupported version; using defaults");
    return defaultSettings();
}

bool saveSettings(const Settings &s) {
    if (!ready || !validSettings(s)) return false;
    StoredSettings record{};
    encodeSettings(s, record);
    // Replace exactly one NVS blob. Keep the last record until NVS commits the replacement.
    return prefs.putBytes(kKey, &record, sizeof record) == sizeof record;
}
