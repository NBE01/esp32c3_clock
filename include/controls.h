#pragma once

#include "alarm.h"
#include "config.h"

enum class Press { None, Short, Long };
enum class Button { None, Set, Plus, Minus };
struct ButtonEvent {
    Button button;
    Press press;
};

class Buttons {
public:
    void begin(uint8_t held);
    ButtonEvent poll(uint8_t held, uint32_t ms, bool alarmActive = false);
private:
    uint8_t raw_ = 0, stable_ = 0;
    uint32_t changed_ = 0, started_ = 0;
    bool blocked_ = false, longReported_ = false;
};

class UsbPower {
public:
    bool update(bool high, uint32_t ms);
    bool present() const { return present_; }
private:
    uint32_t started_ = 0;
    bool timing_ = false, present_ = false;
};

class AlarmEditor {
public:
    void begin(const AlarmRegistration &registration);
    void advance();
    void adjust(int delta);
    void close() { open_ = false; }
    bool open() const { return open_; }
    uint8_t field() const { return field_; }  // Hour, minute, mode, then Sun through Sat.
    const AlarmRegistration &draft() const { return draft_; }
private:
    AlarmRegistration draft_;
    uint8_t field_ = 0;
    bool open_ = false;
};

bool saveRegistration(Settings &settings, Alarm &alarm, AlarmRegistration registration,
    bool timeValid, int64_t now, Alarm::Save save);

void beginButtons();
ButtonEvent pollButtons(uint32_t ms, bool alarmActive);
void beginPower();
void tickPower(uint32_t ms);
bool usbPowered();

void beginAudio();
void startAudioPower();
bool audioPowerLost();
void setAudio(AudioPattern pattern, uint16_t level, uint32_t elapsed);
void stopAudio();
bool audioOn();

void testAudio(const AlarmSettings &settings, uint32_t ms);
void testLed(const AlarmSettings &settings, uint32_t ms);
void stopTests();
void tickAudio(const Alarm &alarm, int64_t now, uint32_t ms);
int lightLevel(const Alarm &alarm, int64_t now, uint32_t ms);
