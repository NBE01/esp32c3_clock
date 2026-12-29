#include "settings.h"
#include <algorithm>
#include <ctype.h>
#include <string.h>

bool validNtpHost(const char *host) {
    const size_t length = strlen(host);
    if (!length || length > 253) return false;
    size_t label = 0;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = host[i];
        if (c == '.') {
            if (!label || host[i - 1] == '-') return false;
            label = 0;
            continue;
        }
        if (c > 127 || (!isalnum(c) && !(c == '-' && label))) return false;
        if (++label > 63) return false;
    }
    if (host[length - 1] == '-') return false;

    // Four numeric labels are interpreted as an IPv4 literal.
    unsigned dots = 0;
    bool numeric = true;
    for (const char *p = host; *p; ++p) {
        if (*p == '.') ++dots;
        else if (*p < '0' || *p > '9') numeric = false;
    }
    if (!numeric || dots != 3) return true;
    unsigned octet = 0, digits = 0;
    for (const char *p = host;; ++p) {
        if (*p == '.' || !*p) {
            if (!digits || octet > 255) return false;
            if (!*p) return true;
            digits = octet = 0;
        } else {
            if (++digits > 3 || (digits > 1 && !octet)) return false;
            octet = octet * 10 + (*p - '0');
        }
    }
}

bool validWifiPassword(const char *password) {
    const size_t length = strlen(password);
    if (!length) return true;
    if (length < 8 || length > 64) return false;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(password); *p; ++p) {
        if (*p < 32 || *p > 126 || (length == 64 && !isxdigit(*p))) return false;
    }
    return true;
}

namespace {
bool validLead(uint8_t minutes) {
    return minutes == 0 || minutes == 5 || minutes == 10 || minutes == 15 || minutes == 30;
}

// Version 1 was a raw Arduino-ESP32 blob. Name discarded fields here to
// document and validate the original byte layout before importing it.
struct LegacyAlarm {
    int64_t onceAt;
    uint8_t enabled, hour, minute, weekly, days;
    uint8_t snoozeEnabled, snoozeMinutes, ringMinutes, buzzer, ledEnabled;
    uint8_t brightness, ledPattern, preEnabled, preMinutes;
};
struct LegacySettings {
    uint32_t version;
    alignas(8) LegacyAlarm alarm;
    alignas(8) int64_t handledThrough;
    char ssid[33], password[65], ntp[254];
};
static_assert(sizeof(LegacySettings) == 392 && offsetof(LegacySettings, handledThrough) == 32 &&
    offsetof(LegacySettings, ssid) == 40, "Version 1 NVS layout changed");

uint32_t checksum(const Settings &s) {
    // FNV-1a for accidental corruption detection. NVS also checks the blob.
    uint32_t hash = 2166136261U;
    const auto *bytes = reinterpret_cast<const uint8_t *>(&s);
    for (size_t i = 0; i < sizeof s; ++i) hash = (hash ^ bytes[i]) * 16777619U;
    return hash;
}
}

bool validSettings(const Settings &s) {
    const auto &a = s.alarm;
    return s.version == kSettingsVersion && a.enabled <= 1 && a.weekly <= 1 && a.hour <= 23 && a.minute <= 59 &&
        a.days <= 127 && (!a.weekly || a.days) &&
        (a.enabled && !a.weekly ? a.onceAt >= kMinManualEpoch && a.onceAt <= INT32_MAX &&
            (a.onceAt + 9 * 3600) % 86400 == a.hour * 3600 + a.minute * 60 : a.onceAt == 0) &&
        a.snoozeEnabled <= 1 && (a.snoozeMinutes == 0 || a.snoozeMinutes == 5 ||
        a.snoozeMinutes == 10 || a.snoozeMinutes == 15) &&
        (a.ringMinutes == 1 || a.ringMinutes == 3 || a.ringMinutes == 5 || a.ringMinutes == 10) &&
        a.ledEnabled <= 1 && a.brightness <= kMaxIntensity && a.preEnabled <= 1 &&
        validLead(a.preMinutes) && a.audioEnabled <= 1 && a.volume <= 100 &&
        static_cast<unsigned>(a.audio) <= 2 && a.audioPreEnabled <= 1 && validLead(a.audioPreMinutes) &&
        s.displayEnabled <= 1 && s.displayBrightness <= kMaxIntensity &&
        (s.handledThrough == 0 || (s.handledThrough >= kMinManualEpoch &&
        s.handledThrough <= INT32_MAX && s.handledThrough % 60 == 0)) &&
        memchr(s.ssid, 0, sizeof s.ssid) && memchr(s.password, 0, sizeof s.password) &&
        (*s.ssid || !*s.password) && validWifiPassword(s.password) &&
        memchr(s.ntp, 0, sizeof s.ntp) && validNtpHost(s.ntp);
}

void encodeSettings(const Settings &settings, StoredSettings &record) {
    memcpy(&record.settings, &settings, sizeof settings);
    record.checksum = checksum(record.settings);
}

bool decodeSettings(const void *data, size_t size, Settings &settings) {
    Settings candidate;
    if (size == sizeof(StoredSettings)) {
        StoredSettings record;
        memcpy(&record, data, sizeof record);
        if (record.checksum != checksum(record.settings)) return false;
        candidate = record.settings;
        if (candidate.alarm.brightness > 15 || candidate.displayBrightness > 15) return false;
        // A lower limit in a later build should not discard a valid clock schedule.
        candidate.alarm.brightness = std::min<uint8_t>(candidate.alarm.brightness, kMaxIntensity);
        candidate.displayBrightness = std::min<uint8_t>(candidate.displayBrightness, kMaxIntensity);
    } else if (size == sizeof(LegacySettings)) {
        LegacySettings old;
        memcpy(&old, data, sizeof old);
        const auto &from = old.alarm;
        if (old.version != 1 || from.buzzer > 2 || from.ledPattern > 2 || from.brightness > 100)
            return false;
        auto &a = candidate.alarm;
        a.onceAt = from.onceAt;
        a.enabled = from.enabled;
        a.hour = from.hour;
        a.minute = from.minute;
        a.weekly = from.weekly;
        a.days = from.days;
        a.snoozeEnabled = from.snoozeEnabled;
        a.snoozeMinutes = from.snoozeMinutes;
        a.ringMinutes = from.ringMinutes;
        a.ledEnabled = from.ledEnabled && from.brightness ? from.ledEnabled : 0;
        if (from.ledEnabled > 1) return false;
        a.preEnabled = from.preEnabled;
        a.preMinutes = from.preMinutes;
        candidate.handledThrough = old.handledThrough;
        memcpy(candidate.ssid, old.ssid, sizeof old.ssid);
        memcpy(candidate.password, old.password, sizeof old.password);
        memcpy(candidate.ntp, old.ntp, sizeof old.ntp);
    } else {
        return false;
    }
    if (!validSettings(candidate)) return false;
    settings = candidate;
    return true;
}

Settings resetWebSettings(const Settings &current, const Settings &defaults) {
    Settings reset = defaults;
    static_cast<AlarmRegistration &>(reset.alarm) = current.alarm;
    reset.handledThrough = current.handledThrough;
    return reset;
}
