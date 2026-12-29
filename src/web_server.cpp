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
    cJSON_AddBoolToObject(o, "audioOn", audioOn());
    cJSON_AddBoolToObject(o, "usbPowered", usbPowered());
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
    cJSON_AddNumberToObject(alarm, "onceAt", a.onceAt);
    auto *behavior = cJSON_AddObjectToObject(o, "behavior");
    cJSON_AddBoolToObject(behavior, "snoozeEnabled", a.snoozeEnabled);
    cJSON_AddNumberToObject(behavior, "snoozeMinutes", a.snoozeMinutes);
    cJSON_AddNumberToObject(behavior, "ringMinutes", a.ringMinutes);
    auto *audio = cJSON_AddObjectToObject(o, "audio");
    cJSON_AddBoolToObject(audio, "enabled", a.audioEnabled);
    cJSON_AddNumberToObject(audio, "pattern", static_cast<int>(a.audio));
    cJSON_AddNumberToObject(audio, "volume", a.volume);
    cJSON_AddBoolToObject(audio, "preEnabled", a.audioPreEnabled);
    cJSON_AddNumberToObject(audio, "preMinutes", a.audioPreMinutes);
    auto *led = cJSON_AddObjectToObject(o, "led");
    cJSON_AddBoolToObject(led, "enabled", a.ledEnabled);
    cJSON_AddNumberToObject(led, "brightness", a.brightness);
    cJSON_AddBoolToObject(led, "preEnabled", a.preEnabled);
    cJSON_AddNumberToObject(led, "preMinutes", a.preMinutes);
    auto *display = cJSON_AddObjectToObject(o, "display");
    cJSON_AddBoolToObject(display, "enabled", s.displayEnabled);
    cJSON_AddNumberToObject(display, "brightness", s.displayBrightness);
    cJSON_AddNumberToObject(o, "maxIntensity", kMaxIntensity);
    auto *wifi = cJSON_AddObjectToObject(o, "wifi");
    cJSON_AddStringToObject(wifi, "ssid", s.ssid);
    cJSON_AddBoolToObject(wifi, "hasPassword", s.password[0]);
    cJSON_AddStringToObject(wifi, "ntp", s.ntp);
    jsonReply(std::move(doc));
}

bool jsonContentType(const char *type) {
    constexpr char kJsonType[] = "application/json";
    constexpr size_t kLength = sizeof kJsonType - 1;
    return type && strncmp(type, kJsonType, kLength) == 0 &&
        (!type[kLength] || type[kLength] == ';');
}

void writeConfig(Endpoint id, Fields &fields, Settings &s) {
    Settings candidate = s;
    auto &a = candidate.alarm;
    bool valid = false;
    uint8_t pattern = 0;
    switch (id) {
        case Endpoint::Audio:
            valid = fields.boolean("enabled", a.audioEnabled) && fields.integer("pattern", pattern, 2) &&
                fields.integer("volume", a.volume, 100) && fields.boolean("preEnabled", a.audioPreEnabled) &&
                fields.integer("preMinutes", a.audioPreMinutes, 30);
            a.audio = static_cast<AudioPattern>(pattern);
            break;
        case Endpoint::Led:
            valid = fields.boolean("enabled", a.ledEnabled) &&
                fields.integer("brightness", a.brightness, kMaxIntensity) &&
                fields.boolean("preEnabled", a.preEnabled) && fields.integer("preMinutes", a.preMinutes, 30);
            break;
        case Endpoint::Display:
            valid = fields.boolean("enabled", candidate.displayEnabled) &&
                fields.integer("brightness", candidate.displayBrightness, kMaxIntensity);
            break;
        case Endpoint::Behavior:
            valid = fields.boolean("snoozeEnabled", a.snoozeEnabled) &&
                fields.integer("snoozeMinutes", a.snoozeMinutes, 15) &&
                fields.integer("ringMinutes", a.ringMinutes, 10);
            break;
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
    if (id == Endpoint::Audio || id == Endpoint::Led || id == Endpoint::Display ||
        id == Endpoint::Behavior || id == Endpoint::Wifi) {
        writeConfig(id, fields, s);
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
        case Endpoint::TestAudio:
            if (state != AlarmState::Idle) { error(409, "alarm_active"); return; }
            testAudio(s.alarm, ms);
            break;
        case Endpoint::TestLed:
            if (state != AlarmState::Idle) { error(409, "alarm_active"); return; }
            testLed(s.alarm, ms);
            break;
        case Endpoint::TestStop: stopTests(); break;
        case Endpoint::Sync: requestSync(); break;
        case Endpoint::Reset: {
            const auto defaults = resetWebSettings(s, defaultSettings());
            if (!saveSettings(defaults)) { error(500, "save_failed"); return; }
            s = defaults;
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
    if (!usbPowered() || wifiState != WifiState::Config) { stopWeb(); return; }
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
