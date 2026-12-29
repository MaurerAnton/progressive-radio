// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.scheduler;

#include "tests.h"

namespace {

using namespace pradio;
using namespace pradio::scheduler;

PRADIO_TEST(scheduler, oneshot_alarm_fires_once_and_auto_disables) {
  std::vector<AlarmItem> alarms;
  AlarmItem a;
  a.id = "a1";
  a.enabled = true;
  a.label = "Morning Jazz";
  a.station_id = "st1";
  a.hour = 7;
  a.minute = 30;
  a.weekdays_mask = 0;  // one-shot
  alarms.push_back(a);

  std::vector<ScheduledRecordingItem> recs;

  LocalClockTime before{.year = 2026, .month = 5, .day = 12, .weekday = 2, .hour = 7, .minute = 29};
  auto ev0 = evaluate_schedules(alarms, recs, before);
  EXPECT_TRUE(ev0.fired_alarms.empty());
  EXPECT_FALSE(ev0.state_modified);
  EXPECT_TRUE(alarms[0].enabled);

  LocalClockTime exact{.year = 2026, .month = 5, .day = 12, .weekday = 2, .hour = 7, .minute = 30};
  auto ev1 = evaluate_schedules(alarms, recs, exact);
  EXPECT_EQ(ev1.fired_alarms.size(), 1u);
  EXPECT_EQ(ev1.fired_alarms[0].id, "a1");
  EXPECT_TRUE(ev1.state_modified);
  EXPECT_FALSE(alarms[0].enabled);
  EXPECT_EQ(alarms[0].last_fired_date, "2026-05-12");

  // Calling again in the same minute must never double-fire.
  auto ev2 = evaluate_schedules(alarms, recs, exact);
  EXPECT_TRUE(ev2.fired_alarms.empty());
  EXPECT_FALSE(ev2.state_modified);
}

PRADIO_TEST(scheduler, weekday_mask_and_midnight_rollover) {
  std::vector<AlarmItem> alarms;
  AlarmItem work;
  work.id = "work";
  work.enabled = true;
  work.hour = 6;
  work.minute = 45;
  work.weekdays_mask = kWeekdaysWork;  // Mon-Fri
  alarms.push_back(work);

  std::vector<ScheduledRecordingItem> recs;

  // Sunday (weekday 0) must NOT fire a weekday alarm.
  LocalClockTime sun{.year = 2026, .month = 5, .day = 10, .weekday = 0, .hour = 6, .minute = 45};
  EXPECT_TRUE(evaluate_schedules(alarms, recs, sun).fired_alarms.empty());

  // Monday (weekday 1) fires and stays enabled.
  LocalClockTime mon{.year = 2026, .month = 5, .day = 11, .weekday = 1, .hour = 6, .minute = 45};
  auto ev_mon = evaluate_schedules(alarms, recs, mon);
  EXPECT_EQ(ev_mon.fired_alarms.size(), 1u);
  EXPECT_TRUE(alarms[0].enabled);
  EXPECT_EQ(alarms[0].last_fired_date, "2026-05-11");

  // Same Monday minute does not fire twice.
  EXPECT_TRUE(evaluate_schedules(alarms, recs, mon).fired_alarms.empty());

  // Tuesday (next day after midnight rollover) fires again!
  LocalClockTime tue{.year = 2026, .month = 5, .day = 12, .weekday = 2, .hour = 6, .minute = 45};
  auto ev_tue = evaluate_schedules(alarms, recs, tue);
  EXPECT_EQ(ev_tue.fired_alarms.size(), 1u);
  EXPECT_EQ(alarms[0].last_fired_date, "2026-05-12");

  EXPECT_EQ(format_weekdays(0u), "Once");
  EXPECT_EQ(format_weekdays(kWeekdaysDaily), "Daily");
  EXPECT_EQ(format_weekdays(kWeekdaysWork), "Weekdays");
  EXPECT_EQ(format_weekdays(kWeekdaysWeekend), "Weekends");
  EXPECT_EQ(format_weekdays(kWeekdayMon | kWeekdayWed), "Mon, Wed");
}

PRADIO_TEST(scheduler, scheduled_recording_fires_and_prevents_duplicates) {
  std::vector<AlarmItem> alarms;
  std::vector<ScheduledRecordingItem> recs;
  ScheduledRecordingItem r;
  r.id = "rec-news";
  r.enabled = true;
  r.label = "Evening News";
  r.station_id = "st-bbc";
  r.hour = 20;
  r.minute = 0;
  r.duration_sec = 1800;
  r.weekdays_mask = kWeekdaysDaily;
  recs.push_back(r);

  LocalClockTime t{.year = 2026, .month = 6, .day = 1, .weekday = 1, .hour = 20, .minute = 0};
  auto ev1 = evaluate_schedules(alarms, recs, t);
  EXPECT_EQ(ev1.fired_recordings.size(), 1u);
  EXPECT_EQ(ev1.fired_recordings[0].duration_sec, 1800);
  EXPECT_TRUE(recs[0].enabled);

  auto ev2 = evaluate_schedules(alarms, recs, t);
  EXPECT_TRUE(ev2.fired_recordings.empty());
}

PRADIO_TEST(scheduler, fade_in_curve_and_fallback_chime_synthesis) {
  EXPECT_NEAR(alarm_fade_factor(0, 20), 0.05, 1e-6);
  EXPECT_NEAR(alarm_fade_factor(10000, 20), 0.05 + 0.95 * 0.25, 1e-6);
  EXPECT_NEAR(alarm_fade_factor(20000, 20), 1.0, 1e-6);
  EXPECT_NEAR(alarm_fade_factor(40000, 20), 1.0, 1e-6);
  EXPECT_NEAR(alarm_fade_factor(0, 0), 1.0, 1e-6);

  double phase = 0.0;
  double sum_sq = 0.0;
  float peak = 0.0f;
  bool all_finite = true;
  for (int i = 0; i < 48; ++i) {
    auto chunk = synthesize_alarm_chime_chunk(1024u, phase, 48000);
    EXPECT_EQ(chunk.size(), 2048u);
    for (float s : chunk) {
      if (!std::isfinite(s)) all_finite = false;
      peak = std::max(peak, std::fabs(s));
      sum_sq += static_cast<double>(s) * s;
    }
  }
  const double rms = std::sqrt(sum_sq / (48.0 * 2048.0));
  EXPECT_TRUE(all_finite);
  EXPECT_GT(rms, 0.02);
  EXPECT_LE(peak, 0.96f);
  EXPECT_NEAR(phase, (48.0 * 1024.0) / 48000.0, 1e-4);
}

}  // namespace

int main() { return pradio::tests::run(); }
