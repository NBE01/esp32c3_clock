#pragma once

#include <stddef.h>

struct HttpRequest {
    static constexpr size_t kHeaderLimit = 2048;
    static constexpr size_t kBodyLimit = 1024;

    void reset();
    void push(char byte);
    bool complete() const { return error || (headersDone && used == contentLength); }

    const char *method = "";
    const char *target = "";
    const char *host = "";
    const char *origin = nullptr;
    const char *token = nullptr;
    const char *contentType = nullptr;
    const char *fetchSite = nullptr;
    char body[kBodyLimit + 1] = {};
    size_t contentLength = 0;
    int error = 0;

private:
    void parseHeaders();
    char headers[kHeaderLimit + 1] = {};
    bool headersDone = false;
    size_t used = 0;
};

bool trustedMutation(const HttpRequest &request, const char *token);
bool portalHost(const char *host);
bool apiPath(const char *target);
bool flatJson(const char *body);

enum class Endpoint {
    Unknown, Status, Config, Audio, Led, Display, Behavior, Wifi, Time, TestAudio, TestLed,
    TestStop, Sync, Reset, Exit
};

Endpoint endpoint(const HttpRequest &request);
