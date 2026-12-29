#include "http_request.h"
#include "network.h"
#include <string.h>

namespace {
bool equalsHeader(const char *name, const char *lower) {
    while (*name && *lower) {
        char c = *name++;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != *lower++) return false;
    }
    return !*name && !*lower;
}

char *line(char *&cursor) {
    char *end = strstr(cursor, "\r\n");
    if (!end) return nullptr;
    *end = 0;
    char *start = cursor;
    cursor = end + 2;
    return start;
}

bool digit(char ch) { return ch >= '0' && ch <= '9'; }

bool tokenChar(unsigned char ch) {
    return digit(ch) || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
        (ch && strchr("!#$%&'*+-.^`_|~", ch));
}

bool jsonSpace(char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; }
void skipSpace(const char *&p) { while (jsonSpace(*p)) ++p; }

bool hexDigit(char ch) {
    return digit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

bool utf8(const char *&p) {
    const auto first = static_cast<unsigned char>(*p++);
    if (first < 0xc2 || first > 0xf4) return false;
    int remaining = first < 0xe0 ? 1 : (first < 0xf0 ? 2 : 3);
    const unsigned low = first == 0xe0 ? 0xa0 : (first == 0xf0 ? 0x90 : 0x80);
    const unsigned high = first == 0xed ? 0x9f : (first == 0xf4 ? 0x8f : 0xbf);
    const auto second = static_cast<unsigned char>(*p);
    if (second < low || second > high) return false;
    ++p;
    while (--remaining) {
        const auto ch = static_cast<unsigned char>(*p);
        if (ch < 0x80 || ch > 0xbf) return false;
        ++p;
    }
    return true;
}

bool jsonString(const char *&p) {
    if (*p++ != '"') return false;
    while (*p && *p != '"') {
        const auto ch = static_cast<unsigned char>(*p);
        if (ch < 32) return false;
        if (ch >= 128) {
            if (!utf8(p)) return false;
            continue;
        }
        ++p;
        if (ch != '\\') continue;
        if (!*p) return false;
        if (*p == 'u') {
            ++p;
            const char *start = p;
            for (int i = 0; i < 4; ++i) {
                if (!hexDigit(*p)) return false;
                ++p;
            }
            if (strncmp(start, "0000", 4) == 0) return false;
        } else {
            if (!strchr("\"\\/bfnrt", *p)) return false;
            ++p;
        }
    }
    if (*p != '"') return false;
    ++p;
    return true;
}

bool jsonValue(const char *&p) {
    if (*p == '"') return jsonString(p);
    if (strncmp(p, "true", 4) == 0) { p += 4; return true; }
    if (strncmp(p, "false", 5) == 0) { p += 5; return true; }
    if (*p == '-') ++p;
    if (*p == '0') { ++p; return true; }
    if (!digit(*p)) return false;
    size_t length = 0;
    while (digit(*p)) {
        if (++length > 15) return false;
        ++p;
    }
    return true;
}
}

void HttpRequest::reset() {
    method = target = host = "";
    origin = token = contentType = fetchSite = nullptr;
    contentLength = used = 0;
    error = 0;
    headersDone = false;
    body[0] = 0;
}

void HttpRequest::push(char byte) {
    if (complete()) return;
    if (!byte) { error = 400; return; }
    if (headersDone) {
        body[used++] = byte;
        body[used] = 0;
        return;
    }
    if (used == kHeaderLimit) { error = 431; return; }
    headers[used++] = byte;
    if (used < 4 || memcmp(headers + used - 4, "\r\n\r\n", 4)) return;
    headers[used] = 0;
    parseHeaders();
    used = 0;
    headersDone = true;
}

void HttpRequest::parseHeaders() {
    char *cursor = headers;
    char *start = line(cursor);
    char *url = strchr(start, ' ');
    if (!url) { error = 400; return; }
    *url++ = 0;
    char *version = strchr(url, ' ');
    if (!version) { error = 400; return; }
    *version++ = 0;
    if (!*start || *url != '/' || strlen(url) > 256 ||
        (strcmp(version, "HTTP/1.1") && strcmp(version, "HTTP/1.0"))) {
        error = 400;
        return;
    }
    for (const char *p = start; *p; ++p) {
        if (!tokenChar(*p)) { error = 400; return; }
    }
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(url); *p; ++p) {
        if (*p < 33 || *p > 126) { error = 400; return; }
    }
    method = start;
    target = url;
    bool sawLength = false;
    while (char *field = line(cursor)) {
        if (!*field) return;
        char *value = strchr(field, ':');
        if (!value || value == field) { error = 400; return; }
        *value++ = 0;
        for (const char *p = field; *p; ++p) {
            if (!tokenChar(*p)) { error = 400; return; }
        }
        while (*value == ' ' || *value == '\t') ++value;
        char *end = value + strlen(value);
        while (end > value && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(value); *p; ++p) {
            if ((*p < 32 && *p != '\t') || *p == 127) { error = 400; return; }
        }
        const char **destination = nullptr;
        if (equalsHeader(field, "host")) destination = &host;
        else if (equalsHeader(field, "origin")) destination = &origin;
        else if (equalsHeader(field, "x-csrf-token")) destination = &token;
        else if (equalsHeader(field, "content-type")) destination = &contentType;
        else if (equalsHeader(field, "sec-fetch-site")) destination = &fetchSite;
        else if (equalsHeader(field, "transfer-encoding") || equalsHeader(field, "expect")) {
            error = 400;
            return;
        } else if (equalsHeader(field, "content-length")) {
            if (sawLength || !*value) { error = 400; return; }
            sawLength = true;
            for (const char *p = value; *p; ++p) {
                if (!digit(*p)) { error = 400; return; }
                contentLength = contentLength * 10 + (*p - '0');
                if (contentLength > kBodyLimit) { error = 413; return; }
            }
        }
        if (destination) {
            if (!*value || (*destination && **destination)) { error = 400; return; }
            *destination = value;
        }
    }
    error = 400;
}

bool portalHost(const char *host) {
    return strcmp(host, kPortalHost) == 0 || strcmp(host, "192.168.4.1:80") == 0;
}

bool apiPath(const char *target) {
    return strcmp(target, "/api") == 0 || strncmp(target, "/api/", 5) == 0 ||
        strncmp(target, "/api?", 5) == 0;
}

bool trustedMutation(const HttpRequest &r, const char *token) {
    if (!portalHost(r.host) || !r.token || !*token || strlen(r.token) != strlen(token)) return false;
    if (r.origin && strcmp(r.origin, kPortalOrigin) != 0) return false;
    if (r.fetchSite && strcmp(r.fetchSite, "same-origin") != 0) return false;
    unsigned difference = 0;
    for (size_t i = 0; token[i]; ++i) difference |= token[i] ^ r.token[i];
    return difference == 0;
}

bool flatJson(const char *p) {
    skipSpace(p);
    if (*p++ != '{') return false;
    skipSpace(p);
    if (*p != '}') {
        for (;;) {
            if (!jsonString(p)) return false;
            skipSpace(p);
            if (*p++ != ':') return false;
            skipSpace(p);
            if (!jsonValue(p)) return false;
            skipSpace(p);
            if (*p != ',') break;
            ++p;
            skipSpace(p);
        }
    }
    if (*p++ != '}') return false;
    skipSpace(p);
    return !*p;
}

Endpoint endpoint(const HttpRequest &r) {
    static const struct { const char *path, *method; Endpoint id; } routes[] = {
        {"/api/status", "GET", Endpoint::Status}, {"/api/config", "GET", Endpoint::Config},
        {"/api/audio", "PUT", Endpoint::Audio}, {"/api/display", "PUT", Endpoint::Display},
        {"/api/behavior", "PUT", Endpoint::Behavior},
        {"/api/led", "PUT", Endpoint::Led}, {"/api/wifi", "PUT", Endpoint::Wifi},
        {"/api/time", "PUT", Endpoint::Time}, {"/api/test/audio", "POST", Endpoint::TestAudio},
        {"/api/test/led", "POST", Endpoint::TestLed}, {"/api/test/stop", "POST", Endpoint::TestStop},
        {"/api/ntp/sync", "POST", Endpoint::Sync}, {"/api/config/reset", "POST", Endpoint::Reset},
        {"/api/config/exit", "POST", Endpoint::Exit}
    };
    for (const auto &route : routes) {
        if (!strcmp(r.target, route.path) && !strcmp(r.method, route.method)) return route.id;
    }
    return Endpoint::Unknown;
}
