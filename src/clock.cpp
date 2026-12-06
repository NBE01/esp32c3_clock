#include "clock.h"
#include "config.h"
#include "settings.h"
#include <Arduino.h>
#include <sys/time.h>

bool clockValid = false;

namespace {
char input[64];
size_t inputLength = 0;
bool inputOverflow = false;
}

void beginClock() {
    setenv("TZ", kTimezone, 1);
    tzset();
    if (time(nullptr) < kMinManualEpoch) {
        timeval initial = {static_cast<time_t>(BUILD_EPOCH), 0};
        settimeofday(&initial, nullptr);
    }
    Serial.println("XIAO ESP32-C3 clock / JST. Type help for time setting.");
}

bool setClock(int64_t epoch) {
    if (epoch < kMinManualEpoch || epoch >= kEndManualEpoch) return false;
    timeval value = {static_cast<time_t>(epoch), 0};
    if (settimeofday(&value, nullptr) != 0) return false;
    clockValid = true;
    return true;
}
static void handleCommand(const char *line) {
    if (strcmp(line, "help") == 0) {
        Serial.println("Set JST: set YYYY-MM-DD HH:MM:SS (then Enter)");
        return;
    }
    int y, m, d, h, min, s;
    char extra;
    if (sscanf(line, "set %4d-%2d-%2d %2d:%2d:%2d %c", &y, &m, &d, &h, &min, &s, &extra) != 6 ||
        y < 2024 || y > 2037 || m < 1 || m > 12 || d < 1 || d > 31 ||
        h < 0 || h > 23 || min < 0 || min > 59 || s < 0 || s > 59) {
        Serial.println("Invalid command/date. Use: set YYYY-MM-DD HH:MM:SS (2024-2037, JST)");
        return;
    }
    tm requested = {};
    requested.tm_year = y - 1900;
    requested.tm_mon = m - 1;
    requested.tm_mday = d;
    requested.tm_hour = h;
    requested.tm_min = min;
    requested.tm_sec = s;
    requested.tm_isdst = -1;
    const time_t epoch = mktime(&requested);
    tm checked = {};
    localtime_r(&epoch, &checked);
    if (epoch < 0 || checked.tm_year != y - 1900 || checked.tm_mon != m - 1 ||
        checked.tm_mday != d || checked.tm_hour != h || checked.tm_min != min || checked.tm_sec != s) {
        Serial.println("Invalid calendar date.");
        return;
    }

    if (setClock(epoch)) {
        Serial.println("Clock set (JST).");
    } else {
        Serial.println("Clock update failed.");
    }
}

void readCommands() {
    for (unsigned count = 0; count < 64 && Serial.available(); ++count) {
        const char c = Serial.read();
        if (c == '\r' || c == '\n') {
            if (inputOverflow) Serial.println("Command too long; discarded.");
            else if (inputLength) {
                input[inputLength] = '\0';
                handleCommand(input);
            }
            inputLength = 0;
            inputOverflow = false;
        } else if (!inputOverflow) {
            if (inputLength < sizeof(input) - 1) input[inputLength++] = c;
            else inputOverflow = true;
        }
    }
}
