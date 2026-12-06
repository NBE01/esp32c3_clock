#include "alarm.h"
#include "http_request.h"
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
    s.version = 2;
    assert(!validSettings(s));
    assert(validWifiPassword("") && validWifiPassword("password123") && !validWifiPassword("short"));
    assert(validNtpHost("ntp.example.org") && validNtpHost("192.168.1.1") &&
        !validNtpHost("192.168.1.999") && !validNtpHost("http://example.org") && !validNtpHost("-bad.host"));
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
