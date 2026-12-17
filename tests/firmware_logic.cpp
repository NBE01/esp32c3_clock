#include "alarm.h"
#include "http_request.h"
#include "rgb_control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <string>

namespace {
constexpr int64_t kMidnight = 1767193200;  // 2026-01-01 Thu 00:00 JST.
constexpr int64_t kDay = 86400;
constexpr int64_t kAt = kMidnight + 7 * 3600;
Settings persisted;
bool rejectSave;
unsigned writes;

bool save(const Settings &settings) {
    ++writes;
    if (rejectSave || !validSettings(settings)) return false;
    persisted = settings;
    return true;
}

Settings defaults() {
    Settings s;
    memcpy(s.ntp, "pool.ntp.org", sizeof "pool.ntp.org");
    return s;
}

Settings single(int64_t at = kAt, uint8_t hour = 7) {
    auto s = defaults();
    s.alarm.enabled = 1;
    s.alarm.hour = hour;
    s.alarm.onceAt = at;
    return s;
}

Settings weekly(uint8_t days = 1 << 4) {
    auto s = defaults();
    s.alarm.enabled = 1;
    s.alarm.weekly = 1;
    s.alarm.days = days;
    return s;
}

void disabledAndUnconfirmed() {
    auto settings = defaults();
    Alarm alarm(settings, save);
    alarm.update(kAt, true, 0);
    assert(alarm.state() == AlarmState::Idle && writes == 0);
    settings = single();
    alarm.update(kAt, false, 1);
    assert(alarm.state() == AlarmState::Idle && !alarm.next(kAt, false) && writes == 0);
    alarm.update(kAt + 60, true, 2);
    assert(alarm.state() == AlarmState::Ringing && !settings.alarm.enabled && writes == 1);
}

void weeklyCalendar() {
    auto settings = weekly((1 << 0) | (1 << 4));
    Alarm alarm(settings, save);
    assert(alarm.next(kMidnight - 1, true) == kAt);
    alarm.update(kAt, true, 0);
    assert(alarm.state() == AlarmState::Ringing);
    alarm.stop();
    assert(alarm.next(kAt, true) == kAt + 3 * kDay);
    assert(nextDaily(kMidnight - 1, 0, 0) == kMidnight);
    assert(nextDaily(kMidnight, 0, 0) == kMidnight + kDay);
    const int64_t march = kMidnight + 59 * kDay;
    assert(nextDaily(march - 1, 0, 0) == march);
}

void duplicateAcrossUpdatesAndRestart() {
    auto settings = weekly();
    Alarm alarm(settings, save);
    alarm.update(kAt, true, 1);
    assert(alarm.state() == AlarmState::Ringing && writes == 1);
    alarm.update(kAt, true, 2);
    alarm.stop();
    alarm.update(kAt, true, 3);
    assert(alarm.state() == AlarmState::Idle && writes == 1);
    alarm.update(kAt - 120, true, 4);
    alarm.update(kAt + 5, true, 5);
    assert(alarm.state() == AlarmState::Idle && writes == 1);
    auto restored = persisted;
    Alarm rebooted(restored, save);
    rebooted.update(kAt, true, 1);
    assert(rebooted.state() == AlarmState::Idle && writes == 1 && restored.alarm.enabled);
    rebooted.update(kAt + 7 * kDay, true, 2);
    assert(rebooted.state() == AlarmState::Ringing && writes == 2);
}

void correctionsAndExpiry() {
    for (const auto offset : {59, 60, 61, 3600}) {
        auto settings = weekly();
        Alarm alarm(settings, save);
        alarm.update(kAt - 30, true, 0);
        alarm.update(kAt + offset, true, 1);
        assert(alarm.state() == (offset <= 60 ? AlarmState::Ringing : AlarmState::Idle));
        alarm.stop();
        alarm.update(kAt, true, 2);
        assert(alarm.state() == AlarmState::Idle);
    }
    auto settings = single();
    Alarm alarm(settings, save);
    alarm.update(kAt + kDay, true, 0);
    assert(!settings.alarm.enabled && alarm.state() == AlarmState::Idle);
    auto restored = persisted;
    Alarm rebooted(restored, save);
    assert(rebooted.next(kAt + kDay, true) == 0);
}

void preAlarmAcrossMidnight() {
    auto settings = weekly();
    settings.alarm.hour = 0;
    settings.alarm.preEnabled = 1;
    settings.alarm.preMinutes = 10;
    Alarm alarm(settings, save);
    alarm.update(kMidnight - 601, true, 1);
    assert(alarm.state() == AlarmState::Idle);
    alarm.update(kMidnight - 600, true, 2);
    assert(alarm.state() == AlarmState::PreAlarm && alarm.preBrightness(kMidnight - 600) == 0);
    alarm.update(kMidnight - 300, true, 3);
    assert(alarm.preBrightness(kMidnight - 300) == 35);
    assert(alarm.stop());
    alarm.update(kMidnight, true, 4);
    assert(alarm.state() == AlarmState::Idle && settings.alarm.enabled && writes == 1);

    auto one = single(kMidnight, 0);
    one.alarm.preEnabled = 1;
    one.alarm.preMinutes = 5;
    Alarm another(one, save);
    another.update(kMidnight - 120, true, 2);
    assert(another.state() == AlarmState::PreAlarm);
    another.update(kMidnight, true, 3);
    assert(another.state() == AlarmState::Ringing && !one.alarm.enabled);

    auto noLed = single(kMidnight, 0);
    noLed.alarm.ledEnabled = 0;
    noLed.alarm.preEnabled = 1;
    noLed.alarm.preMinutes = 5;
    Alarm silentPre(noLed, save);
    silentPre.update(kMidnight - 120, true, 0);
    assert(silentPre.state() == AlarmState::Idle);
}

void singleSnoozeAndRollover() {
    auto settings = single();
    Alarm alarm(settings, save);
    uint32_t ms = UINT32_MAX - 1000;
    alarm.update(kAt, true, ms);
    assert(alarm.state() == AlarmState::Ringing && !settings.alarm.enabled);
    for (unsigned i = 1; i <= kMaxSnoozes; ++i) {
        alarm.snooze(++ms);
        assert(alarm.state() == AlarmState::Snooze && alarm.snoozeCount() == i);
        assert(alarm.snoozeSeconds(ms) == 300);
        alarm.update(kAt + kDay, true, ms + 300000 - 1);
        assert(alarm.snoozeSeconds(ms + 300000 - 1) == 1);
        assert(alarm.state() == AlarmState::Snooze);
        ms += 300000;
        alarm.update(kAt - kDay, true, ms);
        assert(alarm.state() == AlarmState::Ringing);
    }
    alarm.snooze(++ms);
    assert(alarm.state() == AlarmState::Idle && writes == 1);
}

void durationAndSnapshot() {
    auto settings = weekly();
    settings.alarm.ringMinutes = 1;
    Alarm alarm(settings, save);
    uint32_t ms = UINT32_MAX - 500;
    alarm.update(kAt, true, ms);
    settings.alarm.ringMinutes = 10;
    settings.alarm.buzzer = BuzzerPattern::Escalating;
    alarm.settingsChanged(false, false);
    alarm.update(kAt - kDay, true, ms + 59999);
    assert(alarm.state() == AlarmState::Ringing && alarm.active().buzzer == BuzzerPattern::Normal);
    alarm.update(kAt + kDay, true, ms + 60000);
    assert(alarm.state() == AlarmState::Idle);

    settings = single();
    settings.alarm.snoozeMinutes = 0;
    Alarm zero(settings, save);
    zero.update(kAt, true, 0);
    zero.snooze(1);
    assert(zero.state() == AlarmState::Idle);

    settings = single();
    Alarm immediate(settings, save);
    immediate.update(kAt, true, 0);
    immediate.settingsChanged(true, true);
    assert(immediate.state() == AlarmState::Idle);
}

void storageFailure() {
    auto settings = single();
    Alarm alarm(settings, save);
    rejectSave = true;
    alarm.update(kAt, true, 0);
    assert(alarm.state() == AlarmState::Idle && alarm.storageError() && writes == 1);
    assert(settings.alarm.enabled && settings.alarm.onceAt == kAt && settings.handledThrough == 0);
    alarm.update(kAt + 1, true, 1);
    assert(writes == 1);
    rejectSave = false;
    alarm.reset();
    assert(!alarm.storageError());
}

void settingsValidation() {
    const auto good = defaults();
    assert(good.version == 2 && validSettings(good));
    auto s = good;
    s.alarm.hour = 24;
    assert(!validSettings(s));
    s = weekly(0);
    assert(!validSettings(s));
    s = good;
    s.alarm.brightness = 101;
    assert(!validSettings(s));
    s = good;
    s.alarm.preMinutes = 3;
    assert(!validSettings(s));
    s = good;
    s.alarm.ringMinutes = 2;
    assert(!validSettings(s));
    s = good;
    s.alarm.snoozeMinutes = 4;
    assert(!validSettings(s));
    s = single(kAt + 1);
    assert(!validSettings(s));
    s = good;
    s.version = 1;
    assert(!validSettings(s));
    s = good;
    s.version = 3;
    assert(!validSettings(s));
    assert(validWifiPassword("") && validWifiPassword("password123") && !validWifiPassword("short"));
    assert(validNtpHost("ntp.example.org") && validNtpHost("192.168.1.1") &&
        !validNtpHost("192.168.1.999") && !validNtpHost("http://example.org") && !validNtpHost("-bad.host"));
}

void rgbDutyConversion() {
    assert(rgbDuty(255, 100) == 255);
    assert(rgbDuty(255, 0) == 0);
    assert(rgbDuty(0, 100) == 0);
    assert(rgbDuty(0, 0) == 0);
    assert(rgbDuty(100, 100) == 100);
    assert(rgbDuty(1, 50) == 1);
    assert(rgbDuty(2, 25) == 1);
    assert(rgbDuty(3, 50) == 2);
    assert(rgbDuty(1, 25) == 0);
    assert(rgbDuty(200, 50) == 100);
    assert(rgbDuty(255, 50) == 128);
    assert(rgbDuty(255, 99) == 252);
    assert(rgbDuty(255, 255) == 255);
}

void rgbPatterns() {
    RgbSettings rgb;
    rgb.pattern = LedPattern::Steady;
    rgb.brightness = 37;
    assert(rgbPatternPercent(rgb, 0) == 37);
    assert(rgbPatternPercent(rgb, 123456) == 37);

    rgb.pattern = LedPattern::Blink;
    rgb.brightness = 60;
    assert(rgbPatternPercent(rgb, 0) == 60);
    assert(rgbPatternPercent(rgb, 499) == 60);
    assert(rgbPatternPercent(rgb, 500) == 0);
    assert(rgbPatternPercent(rgb, 999) == 0);
    assert(rgbPatternPercent(rgb, 1000) == 60);

    rgb.pattern = LedPattern::Fade;
    rgb.brightness = 80;
    assert(rgbPatternPercent(rgb, 0) == 0);
    assert(rgbPatternPercent(rgb, 500) == 40);
    assert(rgbPatternPercent(rgb, 1000) == 80);
    assert(rgbPatternPercent(rgb, 1500) == 40);
    assert(rgbPatternPercent(rgb, 1999) == 0);
    assert(rgbPatternPercent(rgb, 2000) == 0);
    assert(rgbPatternPercent(rgb, 2500) == 40);
}

void rgbPreLight() {
    RgbSettings rgb;
    const int64_t at = 100000;
    assert(rgbPrePercent(rgb, at - 300, at) == 0);
    rgb.enabled = 1;
    rgb.preEnabled = 0;
    rgb.preMinutes = 10;
    rgb.brightness = 80;
    assert(rgbPrePercent(rgb, at - 300, at) == 0);
    rgb.preEnabled = 1;
    rgb.preMinutes = 0;
    assert(rgbPrePercent(rgb, at - 300, at) == 0);
    rgb.enabled = 0;
    rgb.preMinutes = 10;
    assert(rgbPrePercent(rgb, at - 300, at) == 0);
    rgb.enabled = 1;
    assert(rgbPrePercent(rgb, at - 601, at) == 0);
    assert(rgbPrePercent(rgb, at - 600, at) == 0);
    assert(rgbPrePercent(rgb, at - 300, at) == 40);
    assert(rgbPrePercent(rgb, at - 60, at) == 72);
    assert(rgbPrePercent(rgb, at, at) == 80);
    assert(rgbPrePercent(rgb, at + 60, at) == 80);
}

void legacyUpgradeAndRgbValidation() {
    LegacySettings legacy = {};
    legacy.version = 1;
    legacy.alarm.enabled = 1;
    legacy.alarm.hour = 7;
    legacy.alarm.minute = 0;
    legacy.alarm.weekly = 0;
    legacy.alarm.onceAt = kAt;
    legacy.alarm.snoozeEnabled = 1;
    legacy.alarm.snoozeMinutes = 5;
    legacy.alarm.ringMinutes = 5;
    legacy.alarm.buzzer = BuzzerPattern::Normal;
    legacy.alarm.ledEnabled = 1;
    legacy.alarm.brightness = 70;
    legacy.alarm.led = LedPattern::Blink;
    legacy.alarm.preEnabled = 0;
    legacy.alarm.preMinutes = 0;
    legacy.handledThrough = 0;
    strcpy(legacy.ssid, "home");
    strcpy(legacy.password, "password123");
    strcpy(legacy.ntp, "pool.ntp.org");
    assert(sizeof(LegacySettings) != sizeof(Settings));

    Settings out = defaults();
    out.rgb.enabled = 1;
    out.rgb.red = 1;
    out.rgb.green = 2;
    out.rgb.blue = 3;
    out.rgb.brightness = 4;
    out.rgb.pattern = LedPattern::Blink;
    out.rgb.preEnabled = 1;
    out.rgb.preMinutes = 5;
    assert(upgradeLegacySettings(legacy, out));
    assert(out.version == 2 && out.alarm.enabled == 1 && out.alarm.hour == 7 &&
        out.alarm.minute == 0 && out.alarm.onceAt == kAt &&
        out.alarm.led == LedPattern::Blink);
    assert(out.handledThrough == 0 && !strcmp(out.ssid, "home") &&
        !strcmp(out.password, "password123") && !strcmp(out.ntp, "pool.ntp.org"));
    assert(!out.rgb.enabled && out.rgb.red == 255 && out.rgb.green == 255 &&
        out.rgb.blue == 255 && out.rgb.brightness == 100 &&
        out.rgb.pattern == LedPattern::Steady && !out.rgb.preEnabled &&
        out.rgb.preMinutes == 0);
    assert(validSettings(out));

    LegacySettings bad = legacy;
    bad.version = 2;
    Settings keep = defaults();
    assert(!upgradeLegacySettings(bad, keep));
    bad = legacy;
    bad.alarm.hour = 24;
    assert(!upgradeLegacySettings(bad, keep));
    bad = legacy;
    strcpy(bad.ntp, "-bad.host");
    assert(!upgradeLegacySettings(bad, keep));
    assert(!keep.rgb.enabled && keep.rgb.brightness == 100 &&
        !strcmp(keep.ntp, "pool.ntp.org"));

    Settings s = defaults();
    assert(validRgbSettings(s.rgb) && validSettings(s));
    s.rgb.enabled = 2;
    assert(!validSettings(s));
    s = defaults();
    s.rgb.brightness = 101;
    assert(!validSettings(s));
    s = defaults();
    s.rgb.pattern = static_cast<LedPattern>(3);
    assert(!validSettings(s));
    s = defaults();
    s.rgb.preEnabled = 2;
    assert(!validSettings(s));
    s = defaults();
    s.rgb.preMinutes = 3;
    assert(!validSettings(s));
    s = defaults();
    s.rgb.enabled = 1;
    s.rgb.red = 0;
    s.rgb.green = 128;
    s.rgb.blue = 255;
    s.rgb.brightness = 100;
    s.rgb.pattern = LedPattern::Fade;
    s.rgb.preEnabled = 1;
    s.rgb.preMinutes = 30;
    assert(validRgbSettings(s.rgb) && validSettings(s));
}

void rgbPreAlarm() {
    auto settings = single(kMidnight, 0);
    settings.alarm.ledEnabled = 0;
    settings.alarm.preEnabled = 0;
    settings.alarm.preMinutes = 0;
    settings.rgb.enabled = 1;
    settings.rgb.preEnabled = 1;
    settings.rgb.preMinutes = 10;
    settings.rgb.brightness = 80;
    Alarm alarm(settings, save);
    alarm.update(kMidnight - 601, true, 1);
    assert(alarm.state() == AlarmState::Idle);
    alarm.update(kMidnight - 600, true, 2);
    assert(alarm.state() == AlarmState::PreAlarm);
    assert(alarm.rgbPreBrightness(kMidnight - 600) == 0);
    assert(alarm.preBrightness(kMidnight - 600) == 0);
    alarm.update(kMidnight - 300, true, 3);
    assert(alarm.state() == AlarmState::PreAlarm);
    assert(alarm.rgbPreBrightness(kMidnight - 300) == 40);
    assert(alarm.preBrightness(kMidnight - 300) == 0);
    alarm.update(kMidnight, true, 4);
    assert(alarm.state() == AlarmState::Ringing && !settings.alarm.enabled);
    assert(alarm.rgbPreBrightness(kMidnight - 300) == 0);
    assert(alarm.rgb().enabled == 1 && alarm.rgb().brightness == 80);

    auto noRgb = single(kMidnight, 0);
    noRgb.alarm.ledEnabled = 0;
    noRgb.rgb.enabled = 0;
    noRgb.rgb.preEnabled = 1;
    noRgb.rgb.preMinutes = 10;
    Alarm silent(noRgb, save);
    silent.update(kMidnight - 120, true, 5);
    assert(silent.state() == AlarmState::Idle);

    auto cancel = single(kMidnight, 0);
    cancel.alarm.ledEnabled = 0;
    cancel.rgb.enabled = 1;
    cancel.rgb.preEnabled = 1;
    cancel.rgb.preMinutes = 5;
    Alarm canceller(cancel, save);
    canceller.update(kMidnight - 120, true, 6);
    assert(canceller.state() == AlarmState::PreAlarm);
    assert(canceller.stop());
    assert(canceller.state() == AlarmState::Idle);
}

void mixedPreLightIndependence() {
    auto ledDisabled = single(kMidnight, 0);
    ledDisabled.alarm.ledEnabled = 0;
    ledDisabled.alarm.preEnabled = 1;
    ledDisabled.alarm.preMinutes = 10;
    ledDisabled.alarm.brightness = 70;
    ledDisabled.rgb.enabled = 1;
    ledDisabled.rgb.preEnabled = 1;
    ledDisabled.rgb.preMinutes = 10;
    ledDisabled.rgb.brightness = 80;
    Alarm a(ledDisabled, save);
    a.update(kMidnight - 600, true, 1);
    assert(a.state() == AlarmState::PreAlarm);
    assert(a.preBrightness(kMidnight - 600) == 0);
    assert(a.rgbPreBrightness(kMidnight - 600) == 0);
    a.update(kMidnight - 300, true, 2);
    assert(a.preBrightness(kMidnight - 300) == 0);
    assert(a.rgbPreBrightness(kMidnight - 300) == 40);

    auto ledPreDisabled = single(kMidnight, 0);
    ledPreDisabled.alarm.ledEnabled = 1;
    ledPreDisabled.alarm.preEnabled = 0;
    ledPreDisabled.alarm.preMinutes = 10;
    ledPreDisabled.alarm.brightness = 70;
    ledPreDisabled.rgb.enabled = 1;
    ledPreDisabled.rgb.preEnabled = 1;
    ledPreDisabled.rgb.preMinutes = 10;
    ledPreDisabled.rgb.brightness = 80;
    Alarm b(ledPreDisabled, save);
    b.update(kMidnight - 300, true, 3);
    assert(b.state() == AlarmState::PreAlarm);
    assert(b.preBrightness(kMidnight - 300) == 0);
    assert(b.rgbPreBrightness(kMidnight - 300) == 40);

    auto rgbDisabled = single(kMidnight, 0);
    rgbDisabled.alarm.ledEnabled = 1;
    rgbDisabled.alarm.preEnabled = 1;
    rgbDisabled.alarm.preMinutes = 5;
    rgbDisabled.alarm.brightness = 70;
    rgbDisabled.rgb.enabled = 0;
    rgbDisabled.rgb.preEnabled = 1;
    rgbDisabled.rgb.preMinutes = 10;
    rgbDisabled.rgb.brightness = 80;
    Alarm c(rgbDisabled, save);
    c.update(kMidnight - 300, true, 4);
    assert(c.state() == AlarmState::PreAlarm);
    assert(c.preBrightness(kMidnight - 300) == 0);
    assert(c.rgbPreBrightness(kMidnight - 300) == 0);
    c.update(kMidnight - 150, true, 5);
    assert(c.preBrightness(kMidnight - 150) == 35);
    assert(c.rgbPreBrightness(kMidnight - 150) == 0);

    auto rgbPreDisabled = rgbDisabled;
    rgbPreDisabled.rgb.enabled = 1;
    rgbPreDisabled.rgb.preEnabled = 0;
    Alarm d(rgbPreDisabled, save);
    d.update(kMidnight - 150, true, 6);
    assert(d.state() == AlarmState::PreAlarm);
    assert(d.preBrightness(kMidnight - 150) == 35);
    assert(d.rgbPreBrightness(kMidnight - 150) == 0);

    auto mixed = single(kMidnight, 0);
    mixed.alarm.ledEnabled = 1;
    mixed.alarm.preEnabled = 1;
    mixed.alarm.preMinutes = 5;
    mixed.alarm.brightness = 70;
    mixed.rgb.enabled = 1;
    mixed.rgb.preEnabled = 1;
    mixed.rgb.preMinutes = 10;
    mixed.rgb.brightness = 80;
    Alarm e(mixed, save);
    e.update(kMidnight - 600, true, 7);
    assert(e.state() == AlarmState::PreAlarm);
    assert(e.preBrightness(kMidnight - 600) == 0);
    assert(e.rgbPreBrightness(kMidnight - 600) == 0);
    e.update(kMidnight - 301, true, 8);
    assert(e.preBrightness(kMidnight - 301) == 0);
    assert(e.rgbPreBrightness(kMidnight - 301) == 39);
    e.update(kMidnight - 300, true, 9);
    assert(e.preBrightness(kMidnight - 300) == 0);
    assert(e.rgbPreBrightness(kMidnight - 300) == 40);
    e.update(kMidnight - 150, true, 10);
    assert(e.preBrightness(kMidnight - 150) == 35);
    assert(e.rgbPreBrightness(kMidnight - 150) == 60);
    e.settingsChanged(false, false);
    assert(e.state() == AlarmState::PreAlarm && e.preBrightness(kMidnight - 150) == 35 &&
        e.rgbPreBrightness(kMidnight - 150) == 60);
    e.settingsChanged(true, false);
    assert(e.state() == AlarmState::Idle && e.preBrightness(kMidnight - 150) == 0 &&
        e.rgbPreBrightness(kMidnight - 150) == 0);
}

void legacyMigrationWriteFailure() {
    LegacySettings legacy = {};
    legacy.version = 1;
    legacy.alarm.enabled = 1;
    legacy.alarm.hour = 7;
    legacy.alarm.minute = 0;
    legacy.alarm.weekly = 0;
    legacy.alarm.days = 0x3e;
    legacy.alarm.onceAt = kAt;
    legacy.alarm.snoozeEnabled = 0;
    legacy.alarm.snoozeMinutes = 10;
    legacy.alarm.ringMinutes = 3;
    legacy.alarm.buzzer = BuzzerPattern::Escalating;
    legacy.alarm.ledEnabled = 1;
    legacy.alarm.brightness = 55;
    legacy.alarm.led = LedPattern::Fade;
    legacy.alarm.preEnabled = 1;
    legacy.alarm.preMinutes = 10;
    legacy.handledThrough = kAt;
    strcpy(legacy.ssid, "legacy-net");
    strcpy(legacy.password, "legacy-pass1");
    strcpy(legacy.ntp, "ntp.example.org");

    Settings upgraded = defaults();
    upgraded.rgb.enabled = 1;
    upgraded.rgb.red = 1;
    upgraded.rgb.green = 2;
    upgraded.rgb.blue = 3;
    upgraded.rgb.brightness = 4;
    upgraded.rgb.pattern = LedPattern::Blink;
    upgraded.rgb.preEnabled = 1;
    upgraded.rgb.preMinutes = 5;

    rejectSave = true;
    writes = 0;
    bool saved = true;
    assert(migrateLegacySettings(legacy, upgraded, save, saved));
    assert(writes == 1 && !saved);
    assert(upgraded.version == 2 && upgraded.alarm.enabled == 1 &&
        upgraded.alarm.hour == 7 && upgraded.alarm.minute == 0 &&
        upgraded.alarm.onceAt == kAt && !upgraded.alarm.snoozeEnabled &&
        upgraded.alarm.snoozeMinutes == 10 && upgraded.alarm.ringMinutes == 3 &&
        upgraded.alarm.buzzer == BuzzerPattern::Escalating &&
        upgraded.alarm.ledEnabled == 1 && upgraded.alarm.brightness == 55 &&
        upgraded.alarm.led == LedPattern::Fade && upgraded.alarm.preEnabled == 1 &&
        upgraded.alarm.preMinutes == 10 && upgraded.handledThrough == kAt &&
        !strcmp(upgraded.ssid, "legacy-net") && !strcmp(upgraded.password, "legacy-pass1") &&
        !strcmp(upgraded.ntp, "ntp.example.org"));
    assert(!upgraded.rgb.enabled && upgraded.rgb.red == 255 && upgraded.rgb.green == 255 &&
        upgraded.rgb.blue == 255 && upgraded.rgb.brightness == 100 &&
        upgraded.rgb.pattern == LedPattern::Steady && !upgraded.rgb.preEnabled &&
        upgraded.rgb.preMinutes == 0 && validSettings(upgraded));

    rejectSave = false;
    saved = false;
    assert(migrateLegacySettings(legacy, upgraded, save, saved));
    assert(writes == 2 && saved && validSettings(upgraded));
    assert(persisted.alarm.enabled == 1 && persisted.handledThrough == kAt &&
        !persisted.rgb.enabled);

    LegacySettings bad = legacy;
    bad.version = 2;
    Settings untouched = defaults();
    untouched.rgb.enabled = 1;
    untouched.rgb.brightness = 33;
    saved = true;
    const auto before = writes;
    assert(!migrateLegacySettings(bad, untouched, save, saved));
    assert(writes == before && saved && untouched.rgb.enabled == 1 &&
        untouched.rgb.brightness == 33);
}

void feed(HttpRequest &r, const std::string &bytes) {
    for (const char ch : bytes) r.push(ch);
}

void framingAndOrigin() {
    HttpRequest r;
    feed(r, "PUT /api/led HTTP/1.1\r\nHost: 192.168.4.1\r\nX-CSRF-Token: abc123\r\n");
    assert(!r.complete());
    feed(r, "Origin: http://192.168.4.1\r\nContent-Length: 2\r\n\r\n{");
    assert(!r.complete());
    feed(r, "}");
    assert(r.complete() && !r.error && strcmp(r.body, "{}") == 0);
    assert(trustedMutation(r, "abc123") && !trustedMutation(r, "abc124"));
    r.reset();
    feed(r, "POST /api/config/exit HTTP/1.1\r\nHost: 192.168.4.1\r\nX-CSRF-Token: abc123\r\n"
        "Origin: http://elsewhere.example\r\n\r\n");
    assert(!trustedMutation(r, "abc123"));
    r.reset();
    feed(r, "POST /api/config/exit HTTP/1.1\r\nHost: 192.168.4.1\r\nX-CSRF-Token: abc123\r\n"
        "Sec-Fetch-Site: cross-site\r\n\r\n");
    assert(!trustedMutation(r, "abc123"));
    assert(apiPath("/api/unknown") && apiPath("/api") && !apiPath("/generate_204"));
}

void rejectedHttp() {
    const struct { const char *fields; int code; } cases[] = {
        {"Content-Length: 1025\r\n", 413}, {"Content-Length: -1\r\n", 400},
        {"Content-Length: 1\r\nContent-Length: 1\r\n", 400},
        {"Transfer-Encoding: chunked\r\n", 400}, {"Expect: 100-continue\r\n", 400},
        {"Host: good\r\nHost: other\r\n", 400}
    };
    HttpRequest r;
    for (const auto &c : cases) {
        r.reset();
        feed(r, std::string("POST /api/led HTTP/1.1\r\n") + c.fields + "\r\n");
        assert(r.complete() && r.error == c.code);
    }
    r.reset();
    feed(r, std::string(HttpRequest::kHeaderLimit + 1, 'x'));
    assert(r.complete() && r.error == 431);
    r.reset();
    feed(r, "POST /api/led HTTP/1.1\r\nContent-Length: 1024\r\n\r\n");
    feed(r, std::string(HttpRequest::kBodyLimit, 'x'));
    assert(r.complete() && !r.error && strlen(r.body) == HttpRequest::kBodyLimit);
}

void jsonSyntax() {
    for (const char *ok : {"{}", " { \"number\": -10, \"bool\":true, \"str\":\"x\\u00ef\" } ",
                            "{\"ssid\":\"\xe6\x97\xa5\"}"}) assert(flatJson(ok));
    for (const char *bad : {"", "[]", "{}{}", "{\"x\":01}", "{\"x\":1.0}", "{\"x\":1e0}",
                             "{\"x\":true,}", "{\"x\":+1}", "{\"x\":\"\\u0000\"}",
                             "{\"x\":\"\\u00\"}", "{\"x\":\"\\a\"}", "{\"x\":\"\xc0\x80\"}"}) {
        assert(!flatJson(bad));
    }
}
}

int main() {
    const struct { const char *name; void (*run)(); } tests[] = {
        {"disabled and unconfirmed clock", disabledAndUnconfirmed},
        {"weekly and calendar boundaries", weeklyCalendar},
        {"duplicates, rewind and restart", duplicateAcrossUpdatesAndRestart},
        {"time corrections and one-shot expiry", correctionsAndExpiry},
        {"pre-alarm, midnight and cancellation", preAlarmAcrossMidnight},
        {"single snooze, five retries and rollover", singleSnoozeAndRollover},
        {"ring timeout and settings snapshot", durationAndSnapshot},
        {"storage failure", storageFailure},
        {"settings range and shape", settingsValidation},
        {"RGB duty scaling and rounding", rgbDutyConversion},
        {"RGB patterns steady, blink and fade", rgbPatterns},
        {"RGB pre-light ramp and disabled behavior", rgbPreLight},
        {"legacy settings upgrade and RGB validation", legacyUpgradeAndRgbValidation},
        {"RGB-triggered pre-alarm and ramp", rgbPreAlarm},
        {"mixed LED/RGB pre-light independence", mixedPreLightIndependence},
        {"legacy migration write failure retention", legacyMigrationWriteFailure},
        {"HTTP framing, API boundary and origin", framingAndOrigin},
        {"rejected HTTP framing and size", rejectedHttp},
        {"strict JSON syntax", jsonSyntax}
    };
    for (const auto &test : tests) {
        writes = 0;
        rejectSave = false;
        test.run();
        printf("PASS %s\n", test.name);
    }
    return 0;
}
