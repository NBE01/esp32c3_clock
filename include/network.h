#pragma once

#include "settings.h"

enum class WifiState { Off, NtpSync, Config };
extern WifiState wifiState;
extern const char *ntpResult;
extern int64_t lastNtpSync;
extern char apSsid[15];
extern char apPassword[13];
extern char csrfToken[33];
constexpr const char *kPortalHost = "192.168.4.1";
constexpr const char *kPortalOrigin = "http://192.168.4.1";

void beginNetwork();
void tickNetwork(const Settings &settings, uint32_t ms);
bool beginConfig();
void endConfig();
void suspendNetwork();
void requestSync();
void configActivity(uint32_t ms);
uint32_t configSeconds(uint32_t ms);
