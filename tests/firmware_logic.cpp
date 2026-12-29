#include "alarm.h"
#include "controls.h"
#include "http_request.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <string>

void hardwareLogic();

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
    s.alarm.preEnabled = 0;
    s.alarm.audioPreEnabled = 0;
    s.alarm.enabled = 1;
    s.alarm.hour = hour;
    s.alarm.onceAt = at;
    return s;
}

Settings weekly(uint8_t days = 1 << 4) {
    auto s = defaults();
    s.alarm.preEnabled = 0;
    s.alarm.audioPreEnabled = 0;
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
    settings.alarm.brightness = 3;
    settings.alarm.audioPreEnabled = 1;
    settings.alarm.audioPreMinutes = 5;
    settings.alarm.volume = 80;
    Alarm alarm(settings, save);
    alarm.update(kMidnight - 601, true, 1);
    assert(alarm.state() == AlarmState::Idle);
    alarm.update(kMidnight - 600, true, 2);
    assert(alarm.state() == AlarmState::PreAlarm && alarm.brightness(kMidnight - 600) == -1 &&
        alarm.volumeLevel(kMidnight - 600) == 0);
    alarm.update(kMidnight - 300, true, 3);
    assert(alarm.brightness(kMidnight - 300) == 1 && alarm.volumeLevel(kMidnight - 300) == 0);
    alarm.update(kMidnight - 150, true, 3);
    assert(alarm.brightness(kMidnight - 150) == 2 && alarm.volumeLevel(kMidnight - 150) == 4000);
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
    assert(another.brightness(kMidnight) == one.alarm.brightness &&
        another.volumeLevel(kMidnight) == one.alarm.volume * kAudioLevelPerPercent);

    auto noLed = single(kMidnight, 0);
    noLed.alarm.ledEnabled = 0;
    noLed.alarm.preEnabled = 1;
    noLed.alarm.preMinutes = 5;
    Alarm silentPre(noLed, save);
    silentPre.update(kMidnight - 120, true, 0);
    assert(silentPre.state() == AlarmState::Idle);
    noLed.alarm.audioPreEnabled = 1;
    noLed.alarm.audioPreMinutes = 5;
    noLed.alarm.volume = 0;
    silentPre.update(kMidnight - 120, true, 6);
    assert(silentPre.state() == AlarmState::Idle);
    noLed.alarm.volume = 100;
    silentPre.update(kMidnight - 120, true, 7);
    assert(silentPre.state() == AlarmState::PreAlarm && silentPre.brightness(kMidnight - 120) == -1);
    assert(silentPre.volumeLevel(kMidnight - 120) == 6000 && silentPre.preElapsedMs(kMidnight - 120) == 180000);
    assert(silentPre.snooze(8));
    assert(silentPre.state() == AlarmState::Snooze && !noLed.alarm.enabled);
}

void defaultAndMaximumRamps() {
    for (uint8_t intensity : {uint8_t(0), uint8_t(1), uint8_t(kMaxIntensity)}) {
        auto s = defaults();
        assert(s.alarm.preEnabled && s.alarm.preMinutes == 10);
        assert(s.alarm.audioPreEnabled && s.alarm.audioPreMinutes == 5 && s.alarm.volume == 25);
        s.alarm.enabled = 1;
        s.alarm.onceAt = kAt;
        s.alarm.brightness = intensity;
        Alarm alarm(s, save);
        int previousLight = -1;
        uint16_t previousAudio = 0;
        uint32_t ms = UINT32_MAX - 500;
        for (int remaining = 600; remaining >= 0; --remaining, ms += 1000) {
            const auto now = kAt - remaining;
            alarm.update(now, true, ms);
            const auto light = alarm.brightness(now);
            const auto audio = alarm.volumeLevel(now);
            if (remaining > 540) assert(light == -1);
            if (remaining == 540) assert(light == 0);
            if (remaining >= 300) assert(!audio);
            if (remaining == 299) assert(audio == 8);  // First step is below 1%.
            if (remaining && intensity) assert(light < intensity);
            assert(light >= previousLight && light <= intensity);
            assert(audio >= previousAudio && audio <= 2500);
            previousLight = light;
            previousAudio = audio;
        }
        assert(previousLight == intensity && previousAudio == 2500);
        assert(alarm.state() == AlarmState::Ringing && !s.alarm.enabled);
        alarm.stop();
        alarm.update(kAt + 1, true, ms);
        assert(alarm.state() == AlarmState::Idle);
    }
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
    settings.alarm.audio = AudioPattern::Rising;
    alarm.settingsChanged(false, false);
    alarm.update(kAt - kDay, true, ms + 59999);
    assert(alarm.state() == AlarmState::Ringing && alarm.active().audio == AudioPattern::Pulse);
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
    persisted = settings;
    Alarm alarm(settings, save);
    rejectSave = true;
    alarm.update(kAt, true, 0);
    assert(alarm.state() == AlarmState::Idle && alarm.storageError() && writes == 1);
    assert(settings.alarm.enabled && settings.alarm.onceAt == kAt && settings.handledThrough == 0);
    assert(persisted.alarm.enabled && persisted.alarm.onceAt == kAt && persisted.handledThrough == 0);
    alarm.update(kAt + 1, true, 1);
    assert(writes == 1);
    rejectSave = false;
    settings = single(kAt + kDay);
    alarm.settingsChanged(true, false);
    alarm.update(kAt + kDay, true, 2);
    assert(!alarm.storageError() && alarm.state() == AlarmState::Ringing && writes == 2);
}

void settingsValidation() {
    const auto good = defaults();
    assert(validSettings(good));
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
    assert(validWifiPassword("") && validWifiPassword("password123") && !validWifiPassword("short"));
    assert(validNtpHost("ntp.example.org") && validNtpHost("192.168.1.1") &&
        !validNtpHost("192.168.1.999") && !validNtpHost("http://example.org") && !validNtpHost("-bad.host"));
}

void physicalControls() {
    Buttons buttons;
    buttons.begin(1);
    assert(buttons.poll(1, 4000).press == Press::None);
    buttons.poll(0, 4010);
    assert(buttons.poll(0, 4040).press == Press::None);
    buttons.poll(1, 4100);
    buttons.poll(0, 4110);
    assert(buttons.poll(0, 4140).press == Press::None);
    buttons.poll(1, 4150);
    buttons.poll(1, 4180);
    assert(buttons.poll(1, 7179).press == Press::None);
    assert(buttons.poll(1, 7180).press == Press::Long);
    buttons.poll(0, 7190);
    assert(buttons.poll(0, 7220).press == Press::None);
    buttons.poll(3, 7300);
    buttons.poll(3, 7330);
    buttons.poll(2, 7340);
    buttons.poll(2, 7370);
    buttons.poll(0, 7380);
    assert(buttons.poll(0, 7410).press == Press::None);
    buttons.poll(4, 7500, true);
    assert(buttons.poll(4, 7530, true).button == Button::Minus);
    buttons.poll(0, 7540);
    assert(buttons.poll(0, 7570).press == Press::None);
    buttons.poll(2, UINT32_MAX - 20);
    buttons.poll(2, 9);
    buttons.poll(0, 20);
    assert(buttons.poll(0, 50).button == Button::Plus);

    auto settings = defaults();
    Alarm alarm(settings, save);
    AlarmEditor editor;
    editor.begin(settings.alarm);
    editor.adjust(-1);
    assert(editor.draft().hour == 6);
    editor.advance();
    editor.adjust(-1);
    assert(editor.draft().minute == 59);
    editor.advance();
    editor.adjust(1);
    editor.advance();
    editor.adjust(1);  // Sunday
    assert(editor.open() && editor.field() == 3 && editor.draft().weekly && (editor.draft().days & 1));
    auto registration = editor.draft();
    registration.enabled = 1;
    rejectSave = true;
    assert(!saveRegistration(settings, alarm, registration, true, kAt, save) && !settings.alarm.enabled);
    rejectSave = false;
    assert(saveRegistration(settings, alarm, registration, false, kAt, save));
    assert(settings.alarm.enabled && settings.alarm.weekly && settings.alarm.minute == 59);
    registration.weekly = 0;
    assert(!saveRegistration(settings, alarm, registration, false, kAt, save));
    assert(saveRegistration(settings, alarm, registration, true, kAt, save));
    assert(settings.alarm.onceAt == kMidnight + kDay + 6 * 3600 + 59 * 60);
    const auto reserved = settings.alarm.onceAt;
    assert(saveRegistration(settings, alarm, registration, false, kAt, save));
    assert(settings.alarm.onceAt == reserved);
    editor.close();
    assert(!editor.open());
}

void settingsMigration() {
    // Captured byte layout for version 1. Offsets match the ESP32-C3 ABI.
    uint8_t legacy[392] = {};
    legacy[0] = 1;
    memcpy(legacy + 8, &kAt, sizeof kAt);
    const uint8_t oldAlarm[] = {1, 7, 0, 0, 0x3e, 1, 10, 3, 2, 1, 70, 2, 1, 15};
    memcpy(legacy + 16, oldAlarm, sizeof oldAlarm);
    const int64_t handled = kAt - kDay;
    memcpy(legacy + 32, &handled, sizeof handled);
    memcpy(legacy + 40, "test-network", sizeof "test-network");
    memcpy(legacy + 73, "test-password", sizeof "test-password");
    memcpy(legacy + 138, "pool.ntp.org", sizeof "pool.ntp.org");
    Settings s;
    assert(decodeSettings(legacy, sizeof legacy, s));
    assert(s.version == kSettingsVersion && s.alarm.onceAt == kAt && s.handledThrough == handled);
    assert(s.alarm.enabled && !s.alarm.weekly && s.alarm.snoozeMinutes == 10 && s.alarm.ringMinutes == 3);
    assert(s.alarm.preEnabled && s.alarm.preMinutes == 15 && s.alarm.brightness == 1);
    assert(s.alarm.audio == AudioPattern::Pulse && s.alarm.volume == 25 && s.alarm.audioPreEnabled &&
        s.alarm.audioPreMinutes == 5 && !s.displayEnabled);
    assert(strcmp(s.ssid, "test-network") == 0 && strcmp(s.password, "test-password") == 0);
    assert(strcmp(s.ntp, "pool.ntp.org") == 0);
    const auto reset = resetWebSettings(s, defaults());
    assert(reset.alarm.enabled && reset.alarm.onceAt == kAt && reset.handledThrough == handled);
    assert(!reset.ssid[0] && reset.alarm.snoozeMinutes == 5);
    s.alarm.audioPreEnabled = 0;    // A v2 record saved with the previous default or selected off.
    s.alarm.audioPreMinutes = 15;
    s.alarm.volume = 37;
    s.alarm.preEnabled = 0;
    StoredSettings stored{};
    encodeSettings(s, stored);
    assert(decodeSettings(&stored, sizeof stored, s));
    assert(!s.alarm.audioPreEnabled && s.alarm.audioPreMinutes == 15 && s.alarm.volume == 37 &&
        !s.alarm.preEnabled && s.alarm.preMinutes == 15);
    stored.settings.alarm.minute ^= 1;
    assert(!decodeSettings(&stored, sizeof stored, s) && s.alarm.minute == 0);
    auto higherCeiling = s;
    higherCeiling.alarm.brightness = 15;
    encodeSettings(higherCeiling, stored);
    assert(decodeSettings(&stored, sizeof stored, s));
    assert(s.alarm.brightness == kMaxIntensity && s.alarm.onceAt == kAt);
    legacy[0] = 9;
    assert(!decodeSettings(legacy, sizeof legacy, s));
}

void batteryTimeline() {
    UsbPower power;
    assert(!power.update(true, UINT32_MAX - 99));
    assert(!power.update(false, UINT32_MAX - 40));
    assert(!power.update(true, UINT32_MAX - 30));
    assert(!power.update(true, 218));
    assert(power.update(true, 219) && power.present());
    assert(power.update(false, 220) && !power.present());

    auto s = single();
    s.alarm.ringMinutes = 1;
    Alarm alarm(s, save);
    alarm.update(kAt, true, 1000);
    assert(alarm.state() == AlarmState::Ringing && alarm.brightness(kAt) == s.alarm.brightness);
    alarm.update(kAt + 60, true, 61000);
    assert(alarm.state() == AlarmState::Idle && !s.alarm.enabled);
    power.update(true, 65000);
    power.update(true, 65250);
    alarm.update(kAt + 64, true, 65250);
    assert(power.present() && alarm.brightness(kAt + 64) == -1 && writes == 1);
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

void webRoutesKeepRegistrationReadOnly() {
    for (const char *path : {"/api/alarm", "/api/alarm/stop", "/api/alarm/snooze"}) {
        for (const char *method : {"GET", "PUT", "POST"}) {
            HttpRequest r;
            feed(r, std::string(method) + " " + path + " HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n");
            assert(r.complete() && endpoint(r) == Endpoint::Unknown);
        }
    }
    HttpRequest r;
    feed(r, "PUT /api/audio HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n");
    assert(endpoint(r) == Endpoint::Audio);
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
        {"default lead times and monotonic ramps through rollover", defaultAndMaximumRamps},
        {"single snooze, five retries and rollover", singleSnoozeAndRollover},
        {"ring timeout and settings snapshot", durationAndSnapshot},
        {"storage failure", storageFailure},
        {"settings range and shape", settingsValidation},
        {"physical controls and registration", physicalControls},
        {"NVS migration, validation and web reset", settingsMigration},
        {"USB stability and battery alarm timeline", batteryTimeline},
        {"mocked USB, FC16 reinitialization and PWM audio", hardwareLogic},
        {"HTTP framing, API boundary and origin", framingAndOrigin},
        {"read-only web alarm registration", webRoutesKeepRegistrationReadOnly},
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
