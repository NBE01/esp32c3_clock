#pragma once

#include "settings.h"

enum class AlarmState { Idle, PreAlarm, Ringing, Snooze };
constexpr uint16_t kAudioLevelPerPercent = 100;
constexpr uint16_t kMaxAudioLevel = 100 * kAudioLevelPerPercent;

int64_t nextDaily(int64_t now, uint8_t hour, uint8_t minute);

class Alarm {
public:
    using Save = bool (*)(const Settings &);
    Alarm(Settings &settings, Save save) : settings_(settings), save_(save) {}
    void update(int64_t now, bool valid, uint32_t ms);
    bool stop();
    bool snooze(uint32_t ms);
    void clear();
    void settingsChanged(bool scheduleChanged, bool explicitlyDisabled);
    int64_t next(int64_t now, bool valid) const;
    int brightness(int64_t now) const;  // -1 means shutdown.
    uint16_t volumeLevel(int64_t now) const;  // Hundredths of one percent.
    uint32_t preElapsedMs(int64_t now) const;
    uint32_t snoozeSeconds(uint32_t ms) const;

    AlarmState state() const { return state_; }
    const AlarmSettings &active() const { return active_; }
    uint32_t elapsed(uint32_t ms) const { return ms - started_; }
    uint8_t snoozeCount() const { return snoozes_; }
    bool storageError() const { return storageError_; }

private:
    bool consume(int64_t at);
    Settings &settings_;
    Save save_;
    AlarmState state_ = AlarmState::Idle;
    AlarmSettings active_;
    uint32_t started_ = 0;
    int64_t preAt_ = 0;
    int64_t failedAt_ = 0;
    int64_t previous_ = 0;
    uint8_t snoozes_ = 0;
    bool storageError_ = false;
};

