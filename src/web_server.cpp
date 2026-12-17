#include "web_server.h"
#include "clock.h"
#include "config.h"
#include "controls.h"
#include "http_request.h"
#include "network.h"
#include "storage.h"
#include <Arduino.h>
#include <WiFi.h>
#include <cJSON.h>
#include <errno.h>
#include <lwip/sockets.h>
#include <algorithm>
#include <memory>

extern const char kWebPage[];

namespace {
constexpr uint32_t kRequestTimeoutMs = 2500;
constexpr uint32_t kResponseTimeoutMs = 1500;
constexpr uint32_t kExitGraceMs = 300;

WiFiServer server(80, 2);
WiFiClient client;
HttpRequest request;
bool listening, connected, responding, exitAfterResponse, exitPending;
uint32_t phaseStarted, exitStarted;
char header[512];
char *jsonResponse;
const char *payload;
size_t headerSize, payloadSize, sent;

using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

void reply(int code, const char *reason, const char *mime, const char *body, bool redirect = false) {
    cJSON_free(jsonResponse);
    jsonResponse = nullptr;
    payload = body;
    payloadSize = strlen(body);
    headerSize = snprintf(header, sizeof header,
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
        "Connection: close\r\nCache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
        "Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; "
        "style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'\r\n"
        "%s\r\n",
        code, reason, mime, unsigned(payloadSize),
        redirect ? "Location: http://192.168.4.1/\r\n" : "");
    responding = true;
    sent = 0;
    phaseStarted = millis();
}

void jsonReply(Json document) {
    char *encoded = cJSON_PrintUnformatted(document.get());
    if (!encoded) {
        reply(500, "Internal Server Error", "application/json", "{\"error\":\"encoding_failed\"}");
        return;
    }
    reply(200, "OK", "application/json", encoded);
    jsonResponse = encoded;
}

void error(int code, const char *message) {
    const char *reason = "Bad Request";
    switch (code) {
        case 403: reason = "Forbidden"; break;
        case 404: reason = "Not Found"; break;
        case 408: reason = "Request Timeout"; break;
        case 409: reason = "Conflict"; break;
        case 413: reason = "Content Too Large"; break;
        case 431: reason = "Request Header Fields Too Large"; break;
        case 500: reason = "Internal Server Error"; break;
    }
    static char errorBody[96];
    snprintf(errorBody, sizeof errorBody, "{\"error\":\"%s\"}", message);
    reply(code, reason, "application/json", errorBody);
}

void ok(uint32_t ms) {
    configActivity(ms);
    reply(200, "OK", "application/json", "{\"ok\":true}");
}

class Fields {
public:
    explicit Fields(const cJSON *root) : root_(root) {}

    bool boolean(const char *name, uint8_t &value) {
        const auto *item = get(name);
        if (!cJSON_IsBool(item)) return false;
        value = cJSON_IsTrue(item);
        return true;
    }

    bool integer(const char *name, uint8_t &value, unsigned limit) {
        const auto *item = get(name);
        if (!cJSON_IsNumber(item) || item->valuedouble < 0 || item->valuedouble > limit) return false;
        value = item->valueint;
        return true;
    }

    bool epoch(int64_t &value) {
        const auto *item = get("epoch");
        if (!cJSON_IsNumber(item) || item->valuedouble < kMinManualEpoch ||
            item->valuedouble >= kEndManualEpoch) return false;
        value = static_cast<int64_t>(item->valuedouble);
        return true;
    }

    template<size_t N>
    bool string(const char *name, char (&value)[N], bool optional = false) {
        const auto *item = get(name);
        if (!item) return optional;
        if (!cJSON_IsString(item) || strlen(item->valuestring) >= N) return false;
        strlcpy(value, item->valuestring, N);
        return true;
    }

    bool done() const {
        unsigned count = 0;
        for (const cJSON *item = root_->child; item; item = item->next) ++count;
        return count == read_;
    }

private:
    const cJSON *get(const char *name) {
        const cJSON *item = cJSON_GetObjectItemCaseSensitive(root_, name);
        if (item) ++read_;
        return item;
    }

    const cJSON *root_;
    unsigned read_ = 0;
};

const char *alarmState(AlarmState state) {
    switch (state) {
        case AlarmState::PreAlarm: return "PRE_ALARM";
        case AlarmState::Ringing: return "RINGING";
        case AlarmState::Snooze: return "SNOOZE";
        default: return "IDLE";
    }
}

void statusJson(const Settings &s, const Alarm &alarm, uint32_t ms) {
    Json doc(cJSON_CreateObject(), cJSON_Delete);
    auto *o = doc.get();
    const auto now = time(nullptr);
    cJSON_AddStringToObject(o, "version", kFirmwareVersion);
    cJSON_AddNumberToObject(o, "epoch", now);
    cJSON_AddBoolToObject(o, "timeValid", clockValid);
    cJSON_AddStringToObject(o, "alarmState", alarmState(alarm.state()));
    cJSON_AddBoolToObject(o, "alarmEnabled", s.alarm.enabled);
    cJSON_AddNumberToObject(o, "nextAlarm", alarm.next(now, clockValid));
    cJSON_AddNumberToObject(o, "snoozeSeconds", alarm.snoozeSeconds(ms));
    cJSON_AddNumberToObject(o, "snoozeCount", alarm.snoozeCount());
    cJSON_AddBoolToObject(o, "buzzerOn", buzzerOn());
    cJSON_AddBoolToObject(o, "ledOn", ledOn());
    cJSON_AddBoolToObject(o, "rgbOn", rgbOn());
    cJSON_AddStringToObject(o, "wifiState", "CONFIG_MODE");
    cJSON_AddStringToObject(o, "ntpResult", ntpResult);
    cJSON_AddNumberToObject(o, "lastNtpSync", lastNtpSync);
    cJSON_AddNumberToObject(o, "configSeconds", configSeconds(ms));
    cJSON_AddBoolToObject(o, "storageError", alarm.storageError());
    jsonReply(std::move(doc));
}

void configJson(const Settings &s) {
    Json doc(cJSON_CreateObject(), cJSON_Delete);
    auto *o = doc.get();
    const auto &a = s.alarm;
    cJSON_AddStringToObject(o, "csrfToken", csrfToken);
    auto *alarm = cJSON_AddObjectToObject(o, "alarm");
    cJSON_AddBoolToObject(alarm, "enabled", a.enabled);
    cJSON_AddNumberToObject(alarm, "hour", a.hour);
    cJSON_AddNumberToObject(alarm, "minute", a.minute);
    cJSON_AddBoolToObject(alarm, "weekly", a.weekly);
    cJSON_AddNumberToObject(alarm, "days", a.days);
    cJSON_AddBoolToObject(alarm, "snoozeEnabled", a.snoozeEnabled);
    cJSON_AddNumberToObject(alarm, "snoozeMinutes", a.snoozeMinutes);
    auto *buzz = cJSON_AddObjectToObject(o, "buzzer");
    cJSON_AddNumberToObject(buzz, "pattern", static_cast<int>(a.buzzer));
    cJSON_AddNumberToObject(buzz, "ringMinutes", a.ringMinutes);
    auto *led = cJSON_AddObjectToObject(o, "led");
    cJSON_AddBoolToObject(led, "enabled", a.ledEnabled);
    cJSON_AddNumberToObject(led, "brightness", a.brightness);
    cJSON_AddNumberToObject(led, "pattern", static_cast<int>(a.led));
    cJSON_AddBoolToObject(led, "preEnabled", a.preEnabled);
    cJSON_AddNumberToObject(led, "preMinutes", a.preMinutes);
    const auto &r = s.rgb;
    auto *rgb = cJSON_AddObjectToObject(o, "rgb");
    cJSON_AddBoolToObject(rgb, "enabled", r.enabled);
    cJSON_AddNumberToObject(rgb, "red", r.red);
    cJSON_AddNumberToObject(rgb, "green", r.green);
    cJSON_AddNumberToObject(rgb, "blue", r.blue);
    cJSON_AddNumberToObject(rgb, "brightness", r.brightness);
    cJSON_AddNumberToObject(rgb, "pattern", static_cast<int>(r.pattern));
    cJSON_AddBoolToObject(rgb, "preEnabled", r.preEnabled);
    cJSON_AddNumberToObject(rgb, "preMinutes", r.preMinutes);
    auto *wifi = cJSON_AddObjectToObject(o, "wifi");
    cJSON_AddStringToObject(wifi, "ssid", s.ssid);
    cJSON_AddBoolToObject(wifi, "hasPassword", s.password[0]);
    cJSON_AddStringToObject(wifi, "ntp", s.ntp);
    jsonReply(std::move(doc));
}

enum class Endpoint {
    Unknown, Status, Config, Alarm, Buzzer, Led, Rgb, Wifi, Time, TestBuzzer, TestLed,
    TestRgb, TestStop, Stop, Snooze, Sync, Reset, Exit
};

Endpoint endpoint(const HttpRequest &r) {
    static const struct { const char *path, *method; Endpoint id; } routes[] = {
        {"/api/status", "GET", Endpoint::Status}, {"/api/config", "GET", Endpoint::Config},
        {"/api/alarm", "PUT", Endpoint::Alarm}, {"/api/buzzer", "PUT", Endpoint::Buzzer},
        {"/api/led", "PUT", Endpoint::Led}, {"/api/rgb", "PUT", Endpoint::Rgb},
        {"/api/wifi", "PUT", Endpoint::Wifi},
        {"/api/time", "PUT", Endpoint::Time}, {"/api/test/buzzer", "POST", Endpoint::TestBuzzer},
        {"/api/test/led", "POST", Endpoint::TestLed}, {"/api/test/rgb", "POST", Endpoint::TestRgb},
        {"/api/test/stop", "POST", Endpoint::TestStop},
        {"/api/alarm/stop", "POST", Endpoint::Stop}, {"/api/alarm/snooze", "POST", Endpoint::Snooze},
        {"/api/ntp/sync", "POST", Endpoint::Sync}, {"/api/config/reset", "POST", Endpoint::Reset},
        {"/api/config/exit", "POST", Endpoint::Exit}
    };
    for (const auto &route : routes) {
        if (!strcmp(r.target, route.path) && !strcmp(r.method, route.method)) return route.id;
    }
    return Endpoint::Unknown;
}

bool jsonContentType(const char *type) {
    constexpr char kJsonType[] = "application/json";
    constexpr size_t kLength = sizeof kJsonType - 1;
    return type && strncmp(type, kJsonType, kLength) == 0 &&
        (!type[kLength] || type[kLength] == ';');
}

void writeConfig(Endpoint id, Fields &fields, Settings &s, Alarm &alarm) {
    Settings candidate = s;
    auto &a = candidate.alarm;
    bool scheduleChanged = false;
    bool valid = false;
    uint8_t pattern = 0;
    switch (id) {
        case Endpoint::Alarm:
            valid = fields.boolean("enabled", a.enabled) && fields.integer("hour", a.hour, 23) &&
                fields.integer("minute", a.minute, 59) && fields.boolean("weekly", a.weekly) &&
                fields.integer("days", a.days, 127) && fields.boolean("snoozeEnabled", a.snoozeEnabled) &&
                fields.integer("snoozeMinutes", a.snoozeMinutes, 15);
            scheduleChanged = a.enabled != s.alarm.enabled || a.hour != s.alarm.hour ||
                a.minute != s.alarm.minute || a.weekly != s.alarm.weekly ||
                (a.weekly && a.days != s.alarm.days);
            if (!a.enabled || a.weekly) a.onceAt = 0;
            else if (valid && fields.done() && scheduleChanged) {
                if (!clockValid) { error(409, "clock_unconfirmed"); return; }
                a.onceAt = nextDaily(std::max<int64_t>(time(nullptr), s.handledThrough), a.hour, a.minute);
            }
            break;
        case Endpoint::Buzzer:
            valid = fields.integer("pattern", pattern, 2) && fields.integer("ringMinutes", a.ringMinutes, 10);
            a.buzzer = static_cast<BuzzerPattern>(pattern);
            break;
        case Endpoint::Led:
            valid = fields.boolean("enabled", a.ledEnabled) && fields.integer("brightness", a.brightness, 100) &&
                fields.integer("pattern", pattern, 2) && fields.boolean("preEnabled", a.preEnabled) &&
                fields.integer("preMinutes", a.preMinutes, 30);
            a.led = static_cast<LedPattern>(pattern);
            break;
        case Endpoint::Rgb: {
            auto &r = candidate.rgb;
            valid = fields.boolean("enabled", r.enabled) && fields.integer("red", r.red, 255) &&
                fields.integer("green", r.green, 255) && fields.integer("blue", r.blue, 255) &&
                fields.integer("brightness", r.brightness, 100) && fields.integer("pattern", pattern, 2) &&
                fields.boolean("preEnabled", r.preEnabled) && fields.integer("preMinutes", r.preMinutes, 30);
            r.pattern = static_cast<LedPattern>(pattern);
            break;
        }
        case Endpoint::Wifi:
            valid = fields.string("ssid", candidate.ssid) && fields.string("ntp", candidate.ntp) &&
                fields.string("password", candidate.password, true) && validWifiPassword(candidate.password);
            if (!candidate.ssid[0]) candidate.password[0] = 0;
            break;
        default: break;
    }
    if (!valid || !fields.done() || !validSettings(candidate)) {
        error(400, "invalid_settings");
        return;
    }
    if (!saveSettings(candidate)) {
        error(500, "save_failed");
        return;
    }
    s = candidate;
    alarm.settingsChanged(scheduleChanged, id == Endpoint::Alarm && !a.enabled);
    ok(millis());
}

void dispatch(Settings &s, Alarm &alarm, uint32_t ms) {
    if (request.error) {
        const char *message = request.error == 413 ? "body_too_large" :
            request.error == 431 ? "headers_too_large" : "invalid_http";
        error(request.error, message);
        return;
    }
    if (!apiPath(request.target)) {
        if (strcmp(request.method, "GET") != 0) error(404, "not_found");
        else if (portalHost(request.host) && !strcmp(request.target, "/")) {
            reply(200, "OK", "text/html; charset=utf-8", kWebPage);
        } else {
            reply(302, "Found", "text/plain", "Open the clock settings.", true);
        }
        return;
    }
    const auto id = endpoint(request);
    if (id == Endpoint::Unknown) { error(404, "not_found"); return; }
    if (id == Endpoint::Status || id == Endpoint::Config) {
        if (!portalHost(request.host)) { error(403, "wrong_host"); return; }
        if (request.contentLength) { error(400, "unexpected_body"); return; }
        if (id == Endpoint::Status) statusJson(s, alarm, ms);
        else configJson(s);
        return;
    }
    if (!trustedMutation(request, csrfToken)) { error(403, "origin_or_token"); return; }

    const bool put = strcmp(request.method, "PUT") == 0;
    const char *body = request.contentLength ? request.body : "{}";
    if (((put || request.contentLength) && !jsonContentType(request.contentType)) || !flatJson(body)) {
        error(400, "invalid_json");
        return;
    }
    Json parsed(cJSON_ParseWithOpts(body, nullptr, true), cJSON_Delete);
    if (!parsed) { error(400, "invalid_json"); return; }
    Fields fields(parsed.get());
    if (id == Endpoint::Alarm || id == Endpoint::Buzzer || id == Endpoint::Led ||
        id == Endpoint::Rgb || id == Endpoint::Wifi) {
        writeConfig(id, fields, s, alarm);
        return;
    }
    if (id == Endpoint::Time) {
        int64_t epoch = 0;
        if (!fields.epoch(epoch) || !fields.done()) error(400, "invalid_epoch");
        else if (!setClock(epoch)) error(500, "clock_update_failed");
        else ok(ms);
        return;
    }
    if (!fields.done()) { error(400, "unexpected_fields"); return; }
    const auto state = alarm.state();
    switch (id) {
        case Endpoint::TestBuzzer:
            if (state != AlarmState::Idle) { error(409, "alarm_active"); return; }
            testBuzzer(s.alarm, ms);
            break;
        case Endpoint::TestLed:
            if (state != AlarmState::Idle) { error(409, "alarm_active"); return; }
            testLed(s.alarm, ms);
            break;
        case Endpoint::TestRgb:
            if (state != AlarmState::Idle) { error(409, "alarm_active"); return; }
            testRgb(s.rgb, ms);
            break;
        case Endpoint::TestStop: stopTests(); break;
        case Endpoint::Stop:
            if (state == AlarmState::Idle) { error(409, "alarm_inactive"); return; }
            if (!alarm.stop()) { error(500, "save_failed"); return; }
            break;
        case Endpoint::Snooze:
            if (state != AlarmState::Ringing) { error(409, "alarm_not_ringing"); return; }
            alarm.snooze(ms);
            break;
        case Endpoint::Sync: requestSync(); break;
        case Endpoint::Reset: {
            const auto defaults = defaultSettings();
            if (!saveSettings(defaults)) { error(500, "save_failed"); return; }
            s = defaults;
            alarm.reset();
            stopTests();
            break;
        }
        case Endpoint::Exit: exitAfterResponse = true; break;
        default: error(404, "not_found"); return;
    }
    ok(millis());
}

void closeClient() {
    client.stop();
    connected = responding = exitAfterResponse = false;
    cJSON_free(jsonResponse);
    jsonResponse = nullptr;
}
}

void stopWeb() {
    if (!listening) return;
    closeClient();
    server.stop();
    listening = exitPending = false;
    stopTests();
}

void tickWeb(Settings &settings, Alarm &alarm, uint32_t ms) {
    if (wifiState != WifiState::Config) { stopWeb(); return; }
    if (!listening) {
        server.begin();
        listening = true;
    }
    if (exitPending) {
        if (ms - exitStarted >= kExitGraceMs) {
            stopWeb();
            endConfig();
        }
        return;
    }
    if (!connected) {
        client = server.available();
        if (client.fd() < 0) return;
        connected = true;
        phaseStarted = ms;
        request.reset();
    }
    if (responding) {
        if (ms - phaseStarted >= kResponseTimeoutMs) {
            closeClient();
            return;
        }
        const bool inHeader = sent < headerSize;
        const size_t end = inHeader ? headerSize : headerSize + payloadSize;
        const char *data = inHeader ? header + sent : payload + sent - headerSize;
        const int count = send(client.fd(), data, std::min<size_t>(end - sent, 1024), MSG_DONTWAIT);
        if (count > 0) sent += count;
        else if (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK) { closeClient(); return; }
        if (sent == headerSize + payloadSize) {
            exitPending = exitAfterResponse;
            exitStarted = ms;
            closeClient();
        }
        return;
    }
    if (ms - phaseStarted >= kRequestTimeoutMs) {
        error(408, "request_timeout");
        return;
    }
    char chunk[384];
    const int count = recv(client.fd(), chunk, sizeof chunk, MSG_DONTWAIT);
    if (count == 0 || (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
        closeClient();
        return;
    }
    for (int i = 0; i < count && !request.complete(); ++i) request.push(chunk[i]);
    if (request.complete()) dispatch(settings, alarm, ms);
}
