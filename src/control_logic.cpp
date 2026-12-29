#include "controls.h"
#include <algorithm>

namespace {
constexpr ButtonEvent kNoEvent{Button::None, Press::None};
Button buttonFor(uint8_t mask) {
    if (mask == 1) return Button::Set;
    if (mask == 2) return Button::Plus;
    if (mask == 4) return Button::Minus;
    return Button::None;
}
}

void Buttons::begin(uint8_t held) {
    raw_ = stable_ = held;
    blocked_ = held != 0;
}

ButtonEvent Buttons::poll(uint8_t held, uint32_t ms, bool alarmActive) {
    if (held != raw_) {
        raw_ = held;
        changed_ = ms;
    }
    if (held && (buttonFor(held) == Button::None || (stable_ && held != stable_)))
        blocked_ = true;
    if (stable_ != raw_ && ms - changed_ >= kButtonDebounceMs) {
        const auto released = buttonFor(stable_);
        stable_ = raw_;
        if (!stable_) {
            const bool emit = !blocked_ && !longReported_;
            blocked_ = false;
            if (emit) return {released, Press::Short};
        } else {
            started_ = ms;
            longReported_ = false;
            if (!blocked_ && alarmActive && (stable_ == 1 || stable_ == 4)) {
                longReported_ = true;  // Stop at the debounced press; suppress the release.
                return {buttonFor(stable_), Press::Short};
            }
        }
    }
    if (!raw_ && !stable_ && ms - changed_ >= kButtonDebounceMs) blocked_ = false;
    if (stable_ && stable_ == raw_ && !blocked_ && !longReported_) {
        const auto button = buttonFor(stable_);
        if (button == Button::Set && ms - started_ >= kButtonLongMs) {
            longReported_ = true;
            return {button, Press::Long};
        }
    }
    return kNoEvent;
}

bool UsbPower::update(bool high, uint32_t ms) {
    const bool previous = present_;
    if (!high) {
        timing_ = present_ = false;
    } else if (!timing_) {
        timing_ = true;
        started_ = ms;
    } else if (ms - started_ >= kUsbStableMs) {
        present_ = true;
    }
    return present_ != previous;
}

void AlarmEditor::begin(const AlarmRegistration &registration) {
    draft_ = registration;
    field_ = 0;
    open_ = true;
}

void AlarmEditor::advance() {
    field_ = (field_ + 1) % (draft_.weekly ? 10 : 3);
}

void AlarmEditor::adjust(int delta) {
    switch (field_) {
        case 0: draft_.hour = (draft_.hour + 24 + delta) % 24; break;
        case 1: draft_.minute = (draft_.minute + 60 + delta) % 60; break;
        case 2: draft_.weekly = !draft_.weekly; break;
        default: draft_.days ^= 1U << (field_ - 3); break;
    }
}

bool saveRegistration(Settings &settings, Alarm &alarm, AlarmRegistration registration,
    bool timeValid, int64_t now, Alarm::Save save) {
    const auto &current = settings.alarm;
    registration.onceAt = 0;
    if (registration.enabled && !registration.weekly) {
        if (current.onceAt && current.hour == registration.hour && current.minute == registration.minute) {
            registration.onceAt = current.onceAt;
        } else {
            if (!timeValid) return false;
            registration.onceAt = nextDaily(std::max(now, settings.handledThrough),
                registration.hour, registration.minute);
        }
    }
    Settings candidate = settings;
    static_cast<AlarmRegistration &>(candidate.alarm) = registration;
    if (!validSettings(candidate) || !save(candidate)) return false;
    settings = candidate;
    alarm.settingsChanged(true, !registration.enabled);
    return true;
}
