#include "alarm.h"
#include <algorithm>

namespace {
constexpr int64_t kDay = 86400;
constexpr int64_t kJst = 9 * 3600;
constexpr int64_t kGrace = 60;

int64_t localDay(int64_t epoch) { return (epoch + kJst) / kDay; }

int64_t onDay(const AlarmSettings &a, int64_t day) {
    return day * kDay - kJst + a.hour * 3600 + a.minute * 60;
}

bool runsOn(const AlarmSettings &a, int64_t day) {
    return (a.days & (1U << ((day + 4) % 7))) != 0;  // Epoch day was Thursday.
}

bool inLead(bool enabled, bool preEnabled, uint8_t minutes, int64_t remaining) {
    return enabled && preEnabled && remaining > 0 && remaining <= minutes * 60;
}

int64_t latestWeekly(const AlarmSettings &a, int64_t now) {
    const auto day = localDay(now);
    for (int offset = 0; offset <= 7; ++offset) {
        const auto candidate = onDay(a, day - offset);
        if (candidate <= now && runsOn(a, day - offset)) return candidate;
    }
    return 0;
}
}

int64_t nextDaily(int64_t now, uint8_t hour, uint8_t minute) {
    AlarmSettings a;
    a.hour = hour;
    a.minute = minute;
    const auto at = onDay(a, localDay(now));
    return at > now ? at : at + kDay;
}

int64_t Alarm::next(int64_t now, bool valid) const {
    const auto &a = settings_.alarm;
    if (!valid || !a.enabled) return 0;
    const auto consumed = std::max(settings_.handledThrough, failedAt_);
    if (!a.weekly) return a.onceAt >= now - kGrace && a.onceAt > consumed ? a.onceAt : 0;
    const auto after = std::max(now - kGrace, consumed + 1);
    for (int offset = 0; offset <= 7; ++offset) {
        const auto day = localDay(after) + offset;
        const auto at = onDay(a, day);
        if (at >= after && runsOn(a, day)) return at;
    }
    return 0;
}

bool Alarm::consume(int64_t at) {
    Settings candidate = settings_;
    candidate.handledThrough = std::max(at, settings_.handledThrough);
    if (!candidate.alarm.weekly) {
        candidate.alarm.enabled = 0;
        candidate.alarm.onceAt = 0;
    }
    if (!save_(candidate)) {
        // Fail silent when the occurrence cannot be reserved across a reboot.
        failedAt_ = std::max(failedAt_, at);
        storageError_ = true;
        return false;
    }
    settings_ = candidate;
    storageError_ = false;
    return true;
}

void Alarm::update(int64_t now, bool valid, uint32_t ms) {
    if (state_ == AlarmState::Ringing) {
        if (elapsed(ms) >= active_.ringMinutes * kMinuteMs) clear();
        return;
    }
    if (state_ == AlarmState::Snooze) {
        if (elapsed(ms) >= active_.snoozeMinutes * kMinuteMs) {
            state_ = AlarmState::Ringing;
            started_ = ms;
        }
        return;
    }
    if (!valid || !settings_.alarm.enabled) {
        previous_ = 0;
        clear();
        return;
    }
    const auto &a = settings_.alarm;
    const auto due = a.weekly ? latestWeekly(a, now) : a.onceAt;
    const auto consumed = std::max(settings_.handledThrough, failedAt_);
    const auto previous = previous_;
    previous_ = now;
    if (due > consumed && due <= now) {
        if (now - due <= kGrace) {
            active_ = a;
            if (consume(due)) {
                preAt_ = 0;
                snoozes_ = 0;
                const auto lateMs = static_cast<uint32_t>(now - due) * 1000;
                if (lateMs < active_.ringMinutes * kMinuteMs) {
                    started_ = ms - lateMs;
                    state_ = AlarmState::Ringing;
                } else {
                    clear();
                }
                return;
            }
        } else if (!a.weekly || (previous && due > previous)) {
            consume(due);  // Expired single or occurrence skipped by a forward correction.
        }
    }
    const auto at = next(now, valid);
    const auto remaining = at - now;
    if (inLead(a.ledEnabled, a.preEnabled, a.preMinutes, remaining) ||
        inLead(a.audioEnabled && a.volume, a.audioPreEnabled, a.audioPreMinutes, remaining)) {
        active_ = a;
        preAt_ = at;
        state_ = AlarmState::PreAlarm;
    } else {
        clear();
    }
}

bool Alarm::stop() {
    const bool saved = state_ != AlarmState::PreAlarm || consume(preAt_);
    clear();
    return saved;
}

bool Alarm::snooze(uint32_t ms) {
    if (state_ != AlarmState::Ringing && state_ != AlarmState::PreAlarm) return true;
    if (state_ == AlarmState::PreAlarm && !consume(preAt_)) {
        clear();
        return false;
    }
    if (!active_.snoozeEnabled || !active_.snoozeMinutes || snoozes_ >= kMaxSnoozes) {
        clear();
        return true;
    }
    ++snoozes_;
    started_ = ms;
    state_ = AlarmState::Snooze;
    preAt_ = 0;
    return true;
}

void Alarm::clear() {
    state_ = AlarmState::Idle;
    snoozes_ = 0;
    preAt_ = 0;
}

void Alarm::settingsChanged(bool scheduleChanged, bool explicitlyDisabled) {
    if (scheduleChanged) previous_ = 0;
    if (explicitlyDisabled || (scheduleChanged && state_ == AlarmState::PreAlarm)) clear();
}

int Alarm::brightness(int64_t now) const {
    if (!active_.ledEnabled) return -1;
    if (state_ == AlarmState::Ringing) return active_.brightness;
    const auto remaining = preAt_ - now;
    if (state_ != AlarmState::PreAlarm ||
        !inLead(true, active_.preEnabled, active_.preMinutes, remaining)) return -1;
    const auto duration = active_.preMinutes * 60;
    const auto darkSeconds = duration / 10;
    const auto elapsed = duration - remaining;
    if (elapsed < darkSeconds) return -1;
    return static_cast<int>(active_.brightness * (elapsed - darkSeconds) / (duration - darkSeconds));
}

uint16_t Alarm::volumeLevel(int64_t now) const {
    if (!active_.audioEnabled) return 0;
    const auto level = active_.volume * kAudioLevelPerPercent;
    if (state_ == AlarmState::Ringing) return static_cast<uint16_t>(level);
    const auto remaining = preAt_ - now;
    if (state_ != AlarmState::PreAlarm ||
        !inLead(true, active_.audioPreEnabled, active_.audioPreMinutes, remaining)) return 0;
    const auto duration = active_.audioPreMinutes * 60;
    return static_cast<uint16_t>(level * (duration - remaining) / duration);
}

uint32_t Alarm::preElapsedMs(int64_t now) const {
    const auto remaining = preAt_ - now;
    if (state_ != AlarmState::PreAlarm ||
        !inLead(true, active_.audioPreEnabled, active_.audioPreMinutes, remaining)) return 0;
    return static_cast<uint32_t>((active_.audioPreMinutes * 60 - remaining) * 1000);
}

uint32_t Alarm::snoozeSeconds(uint32_t ms) const {
    if (state_ != AlarmState::Snooze) return 0;
    const auto duration = active_.snoozeMinutes * kMinuteMs;
    const auto spent = elapsed(ms);
    return spent >= duration ? 0 : (duration - spent + 999) / 1000;
}
