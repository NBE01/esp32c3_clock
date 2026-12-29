#pragma once

#include <cstdint>

class MD_MAX72XX {
public:
    enum moduleType_t { FC16_HW };
    enum controlRequest_t { SHUTDOWN, TEST, DECODE, SCANLIMIT, INTENSITY };
    enum controlValue_t { OFF, ON };

    MD_MAX72XX(moduleType_t type, int data, int clock, int cs, unsigned count);
    bool begin();
    void control(controlRequest_t mode, int value);
    void clear();
    void update() {}
    void update(controlValue_t) {}
    void setColumn(int column, uint8_t bits);
    unsigned getChar(char, unsigned, uint8_t *glyph) {
        *glyph = 1;
        return 1;
    }
};
