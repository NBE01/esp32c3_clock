#include "alarm.h"
#include "rgb_control.h"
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
                started_ = ms;
                state_ = AlarmState::Ringing;
                return;
            }
        } else if (!a.weekly || (previous && due > previous)) {
            consume(due);  // Expired single or occurrence skipped by a forward correction.
        }
    }
    const auto at = next(now, valid);
    const bool ledPre = a.ledEnabled && a.preEnabled && a.preMinutes;
    const bool rgbPre = settings_.rgb.enabled && settings_.rgb.preEnabled &&
        settings_.rgb.preMinutes > 0;
    if (at > now && ((ledPre && at - now <= a.preMinutes * 60) ||
        (rgbPre && at - now <= settings_.rgb.preMinutes * 60))) {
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

void Alarm::snooze(uint32_t ms) {
    if (state_ != AlarmState::Ringing) return;
    if (!active_.snoozeEnabled || !active_.snoozeMinutes || snoozes_ >= kMaxSnoozes) {
        clear();
        return;
    }
    ++snoozes_;
    started_ = ms;
    state_ = AlarmState::Snooze;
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

uint8_t Alarm::preBrightness(int64_t now) const {
    const auto &a = settings_.alarm;
    const int64_t duration = a.preMinutes * 60;
    if (state_ != AlarmState::PreAlarm || !duration || !a.ledEnabled || !a.preEnabled) return 0;
    const auto seconds = std::max<int64_t>(0, std::min(duration, duration - (preAt_ - now)));
    return static_cast<uint8_t>(a.brightness * seconds / duration);
}

uint8_t Alarm::rgbPreBrightness(int64_t now) const {
    if (state_ != AlarmState::PreAlarm) return 0;
    return rgbPrePercent(settings_.rgb, now, preAt_);
}

uint32_t Alarm::snoozeSeconds(uint32_t ms) const {
    if (state_ != AlarmState::Snooze) return 0;
    const auto duration = active_.snoozeMinutes * kMinuteMs;
    const auto spent = elapsed(ms);
    return spent >= duration ? 0 : (duration - spent + 999) / 1000;
}

void Alarm::reset() {
    clear();
    previous_ = 0;
    failedAt_ = 0;
    storageError_ = false;
}
