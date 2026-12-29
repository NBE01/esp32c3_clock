#include "network.h"
#include "clock.h"
#include "config.h"
#include "wifi_config.h"
#include <Arduino.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <esp_sntp.h>

WifiState wifiState = WifiState::Off;
const char *ntpResult = "NOT_ATTEMPTED";
int64_t lastNtpSync = 0;
char apSsid[15] = {};
char apPassword[13] = {};
char csrfToken[33] = {};

namespace {
const IPAddress kApIp(192, 168, 4, 1);
DNSServer dns;
bool pending = true;
bool waitingForNtp = false;
uint32_t lastAttempt = 0, stageStarted = 0, lastActivity = 0;

void stopNtp(const char *result) {
    if (waitingForNtp) esp_sntp_stop();
    waitingForNtp = false;
    WiFi.disconnect(true);
    wifiState = WifiState::Off;
    ntpResult = result;
    Serial.printf("NTP: %s\n", result);
}
}

void beginNetwork() {
    WiFi.persistent(false);
    WiFi.mode(WIFI_OFF);
}

void requestSync() { pending = true; }

void tickNetwork(const Settings &s, uint32_t ms) {
    if (wifiState == WifiState::Config) {
        if (!configSeconds(ms)) endConfig();
        else dns.processNextRequest();
        return;
    }
    if (wifiState == WifiState::Off) {
        if (!pending && ms - lastAttempt < kNtpIntervalMs) return;
        pending = false;
        lastAttempt = ms;
        if (!s.ssid[0]) {
            ntpResult = "NO_WIFI_CONFIG";
            return;
        }
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(false);
        WiFi.begin(s.ssid, s.password);
        wifiState = WifiState::NtpSync;
        stageStarted = millis();
        return;
    }
    if (!waitingForNtp) {
        if (WiFi.status() == WL_CONNECTED) {
            sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
            sntp_set_sync_mode(SNTP_SYNC_MODE_IMMED);
            sntp_set_sync_interval(kNtpIntervalMs);
            configTzTime(kTimezone, s.ntp);
            stageStarted = millis();
            waitingForNtp = true;
        } else if (ms - stageStarted >= kWifiTimeoutMs) {
            stopNtp("WIFI_TIMEOUT");
        }
    } else if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
        clockValid = true;
        lastNtpSync = time(nullptr);
        stopNtp("SYNCHRONIZED");
    } else if (WiFi.status() != WL_CONNECTED) {
        stopNtp("WIFI_DISCONNECTED");
    } else if (ms - stageStarted >= kNtpTimeoutMs) {
        stopNtp("NTP_TIMEOUT");
    }
}

bool beginConfig() {
    if (wifiState == WifiState::Config) return true;
    if (wifiState == WifiState::NtpSync) {
        pending = true;
        stopNtp("DEFERRED");
    }
    if (!WiFi.mode(WIFI_AP)) return false;
    snprintf(apSsid, sizeof apSsid, "ESP-Clock-%04X", unsigned(ESP.getEfuseMac() >> 32) & 0xffff);
    uint8_t random[16];
#ifdef CLOCK_WEBUI_TEST
    constexpr char testPassword[] = "ClockTest123";
    static_assert(sizeof testPassword <= sizeof apPassword, "Test password must fit in apPassword");
    memcpy(apPassword, testPassword, sizeof testPassword);
#else
    constexpr char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    esp_fill_random(random, sizeof random);
    for (size_t i = 0; i < sizeof apPassword - 1; ++i) apPassword[i] = alphabet[random[i] & 31];
#endif
    esp_fill_random(random, sizeof random);
    for (size_t i = 0; i < sizeof random; ++i) snprintf(csrfToken + 2 * i, 3, "%02x", random[i]);

    if (!WiFi.softAPConfig(kApIp, kApIp, IPAddress(255, 255, 255, 0)) ||
        !WiFi.softAP(apSsid, apPassword, 1, false, 1) || !dns.start(53, "*", kApIp)) {
        WiFi.mode(WIFI_OFF);
        memset(apPassword, 0, sizeof apPassword);
        memset(csrfToken, 0, sizeof csrfToken);
        Serial.println("Config: could not start SoftAP/DNS");
        return false;
    }
    lastActivity = millis();
    wifiState = WifiState::Config;
    Serial.printf("Config: SSID %s / password %s / http://192.168.4.1\n", apSsid, apPassword);
    return true;
}

void endConfig() {
    if (wifiState != WifiState::Config) return;
    dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    wifiState = WifiState::Off;
    memset(apPassword, 0, sizeof apPassword);
    memset(csrfToken, 0, sizeof csrfToken);
}

void configActivity(uint32_t ms) { lastActivity = ms; }

void suspendNetwork() {
    if (wifiState == WifiState::Config) endConfig();
    else if (wifiState == WifiState::NtpSync) stopNtp("DEFERRED");
}

uint32_t configSeconds(uint32_t ms) {
    const auto elapsed = ms - lastActivity;
    return wifiState == WifiState::Config && elapsed < kConfigTimeoutMs ?
        (kConfigTimeoutMs - elapsed + 999) / 1000 : 0;
}
