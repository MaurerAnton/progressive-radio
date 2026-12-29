// SPDX-License-Identifier: AGPL-3.0-only
// pradio.scheduler -- Deterministic radio alarm clock, scheduled recording
// evaluator, gradual fade-in curve, and synthesized fallback alarm chime.
module;

#include <time.h>

export module pradio.scheduler;

import std;
import pradio.core;

export namespace pradio::scheduler {

inline constexpr std::uint32_t kWeekdaySun = 1u << 0;
inline constexpr std::uint32_t kWeekdayMon = 1u << 1;
inline constexpr std::uint32_t kWeekdayTue = 1u << 2;
inline constexpr std::uint32_t kWeekdayWed = 1u << 3;
inline constexpr std::uint32_t kWeekdayThu = 1u << 4;
inline constexpr std::uint32_t kWeekdayFri = 1u << 5;
inline constexpr std::uint32_t kWeekdaySat = 1u << 6;
inline constexpr std::uint32_t kWeekdaysWork =
    kWeekdayMon | kWeekdayTue | kWeekdayWed | kWeekdayThu | kWeekdayFri;
inline constexpr std::uint32_t kWeekdaysWeekend = kWeekdaySun | kWeekdaySat;
inline constexpr std::uint32_t kWeekdaysDaily = 0x7Fu;

struct LocalClockTime {
  std::int32_t year = 2026;
  std::int32_t month = 1;    // 1..12
  std::int32_t day = 1;      // 1..31
  std::int32_t weekday = 0;  // 0=Sun .. 6=Sat
  std::int32_t hour = 0;     // 0..23
  std::int32_t minute = 0;   // 0..59
  std::int32_t second = 0;   // 0..59

  friend bool operator==(const LocalClockTime&, const LocalClockTime&) = default;
};

struct SchedulerEvents {
  std::vector<AlarmItem> fired_alarms;
  std::vector<ScheduledRecordingItem> fired_recordings;
  bool state_modified = false;
};

[[nodiscard]] LocalClockTime current_local_clock() noexcept {
  const std::time_t now_t = std::time(nullptr);
  struct tm lt{};
#if defined(_WIN32)
  (void)::localtime_s(&lt, &now_t);
#else
  (void)::localtime_r(&now_t, &lt);
#endif
  LocalClockTime out;
  out.year = lt.tm_year + 1900;
  out.month = lt.tm_mon + 1;
  out.day = lt.tm_mday;
  out.weekday = std::clamp(lt.tm_wday, 0, 6);
  out.hour = std::clamp(lt.tm_hour, 0, 23);
  out.minute = std::clamp(lt.tm_min, 0, 59);
  out.second = std::clamp(lt.tm_sec, 0, 59);
  return out;
}

[[nodiscard]] std::string format_date_ymd(const LocalClockTime& t) {
  return std::format("{:04d}-{:02d}-{:02d}", t.year, t.month, t.day);
}

[[nodiscard]] std::string format_time_hm(std::int32_t hour, std::int32_t minute) {
  return std::format("{:02d}:{:02d}",
                     std::clamp<std::int32_t>(hour, 0, 23),
                     std::clamp<std::int32_t>(minute, 0, 59));
}

[[nodiscard]] constexpr bool matches_weekday(std::uint32_t weekdays_mask,
                                             std::int32_t weekday) noexcept {
  if (weekday < 0 || weekday > 6) return false;
  if ((weekdays_mask & 0x7Fu) == 0u) return true;  // one-shot fires on any day
  return (weekdays_mask & (1u << static_cast<std::uint32_t>(weekday))) != 0u;
}

[[nodiscard]] std::string format_weekdays(std::uint32_t mask) {
  const std::uint32_t m = mask & 0x7Fu;
  if (m == 0u) return "Once";
  if (m == kWeekdaysDaily) return "Daily";
  if (m == kWeekdaysWork) return "Weekdays";
  if (m == kWeekdaysWeekend) return "Weekends";
  constexpr std::array<std::string_view, 7> kNames = {
      "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  std::string out;
  for (std::uint32_t i = 0; i < 7u; ++i) {
    if ((m & (1u << i)) != 0u) {
      if (!out.empty()) out += ", ";
      out += kNames[i];
    }
  }
  return out;
}

// Evaluates all alarms and scheduled recordings against the supplied local clock.
// Prevents duplicate firing on the same calendar date and auto-disables one-shots.
[[nodiscard]] SchedulerEvents evaluate_schedules(
    std::vector<AlarmItem>& alarms,
    std::vector<ScheduledRecordingItem>& recordings,
    const LocalClockTime& now) {
  SchedulerEvents events;
  const std::string today = format_date_ymd(now);

  for (AlarmItem& alarm : alarms) {
    if (!alarm.enabled) continue;
    const std::int32_t h = std::clamp<std::int32_t>(alarm.hour, 0, 23);
    const std::int32_t m = std::clamp<std::int32_t>(alarm.minute, 0, 59);
    if (h != now.hour || m != now.minute) continue;
    if (!matches_weekday(alarm.weekdays_mask, now.weekday)) continue;
    if (alarm.last_fired_date == today) continue;

    alarm.last_fired_date = today;
    if ((alarm.weekdays_mask & 0x7Fu) == 0u) {
      alarm.enabled = false;
    }
    events.fired_alarms.push_back(alarm);
    events.state_modified = true;
  }

  for (ScheduledRecordingItem& rec : recordings) {
    if (!rec.enabled) continue;
    const std::int32_t h = std::clamp<std::int32_t>(rec.hour, 0, 23);
    const std::int32_t m = std::clamp<std::int32_t>(rec.minute, 0, 59);
    if (h != now.hour || m != now.minute) continue;
    if (!matches_weekday(rec.weekdays_mask, now.weekday)) continue;
    if (rec.last_fired_date == today) continue;

    rec.last_fired_date = today;
    if ((rec.weekdays_mask & 0x7Fu) == 0u) {
      rec.enabled = false;
    }
    events.fired_recordings.push_back(rec);
    events.state_modified = true;
  }

  return events;
}

// Smooth perceptual wake-up fade curve in [0.05, 1.0].
[[nodiscard]] double alarm_fade_factor(std::int64_t elapsed_ms,
                                       std::int32_t fade_in_sec) noexcept {
  if (fade_in_sec <= 0) return 1.0;
  const double total_ms = static_cast<double>(std::clamp<std::int32_t>(fade_in_sec, 1, 300)) * 1000.0;
  const double t = std::clamp(static_cast<double>(elapsed_ms) / total_ms, 0.0, 1.0);
  // Smooth ease-in curve starting at 5% so wake-up is gentle yet audible.
  return 0.05 + 0.95 * (t * t);
}

// Generates a pleasant 48 kHz interleaved stereo dual-tone harmonic chime
// (C5 523.25 Hz + E5 659.25 Hz with gentle 1.5 s rhythmic envelope) used as
// an offline fallback alarm when a radio stream fails to connect.
[[nodiscard]] std::vector<float> synthesize_alarm_chime_chunk(
    std::size_t frames, double& phase_sec, std::int32_t sample_rate = 48000) {
  std::vector<float> stereo(frames * 2u, 0.0f);
  const double sr = static_cast<double>(std::max<std::int32_t>(8000, sample_rate));
  const double dt = 1.0 / sr;
  constexpr double kF1 = 523.2511306;  // C5
  constexpr double kF2 = 659.2551138;  // E5
  constexpr double kF3 = 783.9908720;  // G5
  constexpr double kCycleSec = 1.5;

  for (std::size_t i = 0; i < frames; ++i) {
    const double t = phase_sec;
    const double cyc = std::fmod(t, kCycleSec);
    double env = 0.0;
    if (cyc < 0.75) {
      // Soft 25 ms attack + exponential bell decay across two gentle pulses.
      const double sub = std::fmod(cyc, 0.36);
      if (sub < 0.30) {
        const double attack = std::min(1.0, sub / 0.025);
        const double decay = std::exp(-sub * 7.5);
        env = attack * decay;
      }
    }
    const double w = 2.0 * std::numbers::pi * t;
    const double sample =
        0.42 * env * (0.55 * std::sin(kF1 * w) + 0.30 * std::sin(kF2 * w) + 0.15 * std::sin(kF3 * w));
    const float clamped = static_cast<float>(std::clamp(sample, -0.95, 0.95));
    stereo[i * 2u] = clamped;
    stereo[i * 2u + 1u] = clamped;
    phase_sec += dt;
  }
  return stereo;
}

}  // namespace pradio::scheduler
