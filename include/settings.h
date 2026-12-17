#pragma once

#include <stdint.h>

enum class BuzzerPattern : uint8_t { Normal, Intermittent, Escalating };
enum class LedPattern : uint8_t { Steady, Blink, Fade };

constexpr int64_t kMinManualEpoch = 1704034800;  // 2024-01-01 00:00 JST
constexpr int64_t kEndManualEpoch = 2145884400;  // 2038-01-01 00:00 JST
constexpr uint32_t kMinuteMs = 60000;
constexpr uint8_t kMaxSnoozes = 5;

struct AlarmSettings {
    int64_t onceAt = 0;
    uint8_t enabled = 0;
    uint8_t hour = 7;
    uint8_t minute = 0;
    uint8_t weekly = 0;
    uint8_t days = 0x3e;  // Monday to Friday, Sunday is bit 0.
    uint8_t snoozeEnabled = 1;
    uint8_t snoozeMinutes = 5;
    uint8_t ringMinutes = 5;
    BuzzerPattern buzzer = BuzzerPattern::Normal;
    uint8_t ledEnabled = 1;
    uint8_t brightness = 70;
    LedPattern led = LedPattern::Blink;
    uint8_t preEnabled = 0;
    uint8_t preMinutes = 0;
};

struct RgbSettings {
    uint8_t enabled = 0;
    uint8_t red = 255;
    uint8_t green = 255;
    uint8_t blue = 255;
    uint8_t brightness = 100;
    LedPattern pattern = LedPattern::Steady;
    uint8_t preEnabled = 0;
    uint8_t preMinutes = 0;
};

struct Settings {
    uint32_t version = 2;
    AlarmSettings alarm;
    int64_t handledThrough = 0;
    char ssid[33] = {};
    char password[65] = {};
    char ntp[254] = {};
    RgbSettings rgb;
};

struct LegacySettings {
    uint32_t version;
    AlarmSettings alarm;
    int64_t handledThrough;
    char ssid[33];
    char password[65];
    char ntp[254];
};

static_assert(sizeof(LegacySettings) != sizeof(Settings),
              "Legacy and current Settings layouts must differ");

bool validSettings(const Settings &settings);
bool validRgbSettings(const RgbSettings &rgb);
bool upgradeLegacySettings(const LegacySettings &legacy, Settings &out);
bool migrateLegacySettings(const LegacySettings &legacy, Settings &out,
                           bool (*save)(const Settings &), bool &saved);
bool validNtpHost(const char *host);
bool validWifiPassword(const char *password);
