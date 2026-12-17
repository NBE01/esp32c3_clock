#include "settings.h"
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

bool validRgbSettings(const RgbSettings &r) {
    // red/green/blue are uint8_t, so they are inherently 0..255.
    return r.enabled <= 1 && r.brightness <= 100 &&
        static_cast<unsigned>(r.pattern) <= 2 && r.preEnabled <= 1 &&
        (r.preMinutes == 0 || r.preMinutes == 5 || r.preMinutes == 10 ||
        r.preMinutes == 15 || r.preMinutes == 30);
}

bool upgradeLegacySettings(const LegacySettings &legacy, Settings &out) {
    if (legacy.version != 1) return false;
    Settings candidate;
    candidate.version = 2;
    candidate.alarm = legacy.alarm;
    candidate.handledThrough = legacy.handledThrough;
    memcpy(candidate.ssid, legacy.ssid, sizeof candidate.ssid);
    memcpy(candidate.password, legacy.password, sizeof candidate.password);
    memcpy(candidate.ntp, legacy.ntp, sizeof candidate.ntp);
    candidate.rgb = RgbSettings();
    if (!validSettings(candidate)) return false;
    out = candidate;
    return true;
}

bool migrateLegacySettings(const LegacySettings &legacy, Settings &out,
                           bool (*save)(const Settings &), bool &saved) {
    Settings candidate;
    if (!upgradeLegacySettings(legacy, candidate)) return false;
    out = candidate;
    saved = save(candidate);
    return true;
}

bool validSettings(const Settings &s) {
    const auto &a = s.alarm;
    return s.version == 2 && a.enabled <= 1 && a.weekly <= 1 && a.hour <= 23 && a.minute <= 59 &&
        a.days <= 127 && (!a.weekly || a.days) &&
        (a.enabled && !a.weekly ? a.onceAt >= kMinManualEpoch && a.onceAt <= INT32_MAX &&
            (a.onceAt + 9 * 3600) % 86400 == a.hour * 3600 + a.minute * 60 : a.onceAt == 0) &&
        a.snoozeEnabled <= 1 && (a.snoozeMinutes == 0 || a.snoozeMinutes == 5 ||
        a.snoozeMinutes == 10 || a.snoozeMinutes == 15) &&
        (a.ringMinutes == 1 || a.ringMinutes == 3 || a.ringMinutes == 5 || a.ringMinutes == 10) &&
        static_cast<unsigned>(a.buzzer) <= 2 && a.ledEnabled <= 1 && a.brightness <= 100 &&
        static_cast<unsigned>(a.led) <= 2 && a.preEnabled <= 1 &&
        (a.preMinutes == 0 || a.preMinutes == 5 || a.preMinutes == 10 ||
        a.preMinutes == 15 || a.preMinutes == 30) &&
        (s.handledThrough == 0 || (s.handledThrough >= kMinManualEpoch &&
        s.handledThrough <= INT32_MAX && s.handledThrough % 60 == 0)) &&
        memchr(s.ssid, 0, sizeof s.ssid) && memchr(s.password, 0, sizeof s.password) &&
        (*s.ssid || !*s.password) && validWifiPassword(s.password) &&
        memchr(s.ntp, 0, sizeof s.ntp) && validNtpHost(s.ntp) &&
        validRgbSettings(s.rgb);
}
