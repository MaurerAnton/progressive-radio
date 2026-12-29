// SPDX-License-Identifier: AGPL-3.0-only
// End-to-end integration tests verifying multi-module workflows:
// recent stations MRU + dedup, library multi-token search, full backup &
// restore persistence, scheduled recording -> streaming WavReader -> DSP FX
// mastering pipeline, and radio alarm -> offline fallback chime + fade curve.
import std;
import pradio.core;
import pradio.json;
import pradio.config;
import pradio.audio.fx;
import pradio.audio.engine;
import pradio.scheduler;
import pradio.recordings;

#include "tests.h"

namespace {

using namespace pradio;

PRADIO_TEST(app_workflow, recent_stations_mru_dedup_cap_and_backup_roundtrip) {
  LibraryState lib;
  for (int i = 0; i < 16; ++i) {
    Station st;
    st.id = std::format("st-{}", i);
    st.name = std::format("Station {}", i);
    st.stream_url = std::format("https://radio.example.org/stream-{}.mp3", i);
    st.country = (i % 2 == 0) ? "Germany" : "Japan";
    st.codec = "MP3";
    st.bitrate = 192;
    st.tags = {"jazz", (i % 2 == 0) ? "lounge" : "ambient"};
    record_recent_station(lib.recent_stations, st);
  }

  // Must clamp to kMaxRecentStations (12) in most-recently-played-first order.
  EXPECT_EQ(lib.recent_stations.size(), kMaxRecentStations);
  EXPECT_EQ(lib.recent_stations.front().id, "st-15");
  EXPECT_EQ(lib.recent_stations.back().id, "st-4");

  // Re-playing an existing URL (even with different ID casing/whitespace) moves
  // it to the front without duplicating.
  Station dup;
  dup.id = "st-duplicate-id";
  dup.name = "Station 10 Renamed";
  dup.stream_url = "  HTTPS://RADIO.EXAMPLE.ORG/STREAM-10.MP3  ";
  record_recent_station(lib.recent_stations, dup);
  EXPECT_EQ(lib.recent_stations.size(), kMaxRecentStations);
  EXPECT_EQ(lib.recent_stations.front().name, "Station 10 Renamed");

  int count_url10 = 0;
  for (const auto& s : lib.recent_stations) {
    if (to_lower_ascii(trim(s.stream_url)) == "https://radio.example.org/stream-10.mp3") {
      ++count_url10;
    }
  }
  EXPECT_EQ(count_url10, 1);

  // Full backup round-trip preserves recent_stations alongside alarms, schedules, and settings.
  AppSettings settings;
  settings.audio.fx.eq_enabled = true;
  settings.audio.fx.eq_preset = EqPreset::vocal_radio;
  settings.audio.fx.loudness_normalization = true;
  settings.audio.fx.drc_mode = DrcMode::night_strong;
  settings.audio.fx.station_gains_db["st-15"] = 4.5;

  const std::string backup_json = json::serialize_backup(settings, lib);
  const auto restored = json::parse_backup(backup_json);
  EXPECT_TRUE(restored.has_value());
  if (restored) {
    EXPECT_EQ(restored->library.recent_stations.size(), kMaxRecentStations);
    EXPECT_EQ(restored->library.recent_stations.front().name, "Station 10 Renamed");
    EXPECT_EQ(restored->settings.audio.fx.eq_preset, EqPreset::vocal_radio);
    EXPECT_EQ(restored->settings.audio.fx.drc_mode, DrcMode::night_strong);
    EXPECT_NEAR(restored->settings.audio.fx.station_gains_db.at("st-15"), 4.5, 1e-6);
  }
}

PRADIO_TEST(app_workflow, library_multi_token_search_filtering) {
  Station jazz;
  jazz.id = "st-jazz";
  jazz.name = "Berlin Smooth Jazz FM";
  jazz.country = "Germany";
  jazz.country_code = "DE";
  jazz.language = "German";
  jazz.codec = "AAC";
  jazz.stream_url = "https://jazz.berlin.example/live.aac";
  jazz.tags = {"smooth", "saxophone", "late-night"};

  Station rock;
  rock.id = "st-rock";
  rock.name = "Tokyo Classic Rock";
  rock.country = "Japan";
  rock.country_code = "JP";
  rock.language = "Japanese";
  rock.codec = "MP3";
  rock.stream_url = "https://rock.tokyo.example/stream.mp3";
  rock.tags = {"guitar", "80s"};

  EXPECT_TRUE(station_matches_query(jazz, ""));
  EXPECT_TRUE(station_matches_query(jazz, "   "));
  EXPECT_TRUE(station_matches_query(jazz, "berlin"));
  EXPECT_TRUE(station_matches_query(jazz, "GERMANY sax aac"));
  EXPECT_TRUE(station_matches_query(jazz, "live.aac"));
  EXPECT_FALSE(station_matches_query(jazz, "berlin tokyo"));
  EXPECT_FALSE(station_matches_query(jazz, "mp3"));

  EXPECT_TRUE(station_matches_query(rock, "tokyo 80s jp"));
  EXPECT_TRUE(station_matches_query(rock, "GUITAR mp3"));
  EXPECT_FALSE(station_matches_query(rock, "germany"));
}

PRADIO_TEST(app_workflow, scheduled_recording_to_streaming_replay_and_dsp_fx_pipeline) {
  // 1. Trigger a scheduled recording via deterministic scheduler clock.
  std::vector<AlarmItem> alarms;
  std::vector<ScheduledRecordingItem> schedules;
  ScheduledRecordingItem sched;
  sched.id = "sched-evening";
  sched.enabled = true;
  sched.label = "Evening Jazz Show";
  sched.station_id = "st-jazz";
  sched.hour = 21;
  sched.minute = 15;
  sched.duration_sec = 300;
  sched.weekdays_mask = scheduler::kWeekdayFri;
  schedules.push_back(sched);

  const scheduler::LocalClockTime fri_2115{
      .year = 2026, .month = 12, .day = 25, .weekday = 5, .hour = 21, .minute = 15, .second = 0};
  const auto ev = scheduler::evaluate_schedules(alarms, schedules, fri_2115);
  EXPECT_EQ(ev.fired_recordings.size(), 1u);
  EXPECT_TRUE(ev.state_modified);

  // 2. Record a real 2-second 48 kHz stereo PCM16 WAV file.
  const auto tmp_dir =
      std::filesystem::temp_directory_path() /
      std::format("pradio-workflow-test-{}",
                  std::chrono::steady_clock::now().time_since_epoch().count());
  std::error_code ec;
  std::filesystem::create_directories(tmp_dir, ec);
  const auto wav_path = tmp_dir / "evening-jazz.wav";

  {
    audio::WavRecorder rec;
    EXPECT_TRUE(rec.start(wav_path.string(), ev.fired_recordings.front().duration_sec, 48000, 2));
    std::vector<float> block(48000u * 2u, 0.0f);
    for (std::size_t i = 0; i < 48000u; ++i) {
      const float s = static_cast<float>(0.30 * std::sin(2.0 * std::numbers::pi * 1000.0 * i / 48000.0));
      block[i * 2u] = s;
      block[i * 2u + 1u] = s * 0.8f;
    }
    EXPECT_TRUE(rec.append(block));
    EXPECT_TRUE(rec.append(block));
    rec.stop();
  }

  // 3. Discover via recordings library scanner, stream back at 1.5x speed, and
  //    process through the full Pro Audio DSP FX chain (EQ + AGC + Night DRC + Limiter).
  const auto list = recordings::list_recordings(tmp_dir);
  EXPECT_EQ(list.size(), 1u);
  if (!list.empty()) {
    EXPECT_EQ(list[0].duration_sec, 2);
    EXPECT_EQ(list[0].sample_rate, 48000);
    EXPECT_EQ(list[0].channels, 2);
  }

  audio::fx::AudioFxProcessor dsp;
  AudioFxConfig fx_cfg;
  fx_cfg.eq_enabled = true;
  fx_cfg.eq_preset = EqPreset::bass_boost;
  fx_cfg.loudness_normalization = true;
  fx_cfg.drc_mode = DrcMode::night_strong;
  dsp.configure(fx_cfg, 3.0, 48000);

  recordings::WavReader reader;
  EXPECT_TRUE(reader.open(wav_path, 48000));
  std::vector<float> chunk;
  std::size_t total_frames = 0u;
  float max_abs = 0.0f;
  double sum_sq = 0.0;
  std::size_t total_samples = 0u;
  while (!reader.eof()) {
    const std::size_t n = reader.read_resampled_stereo(chunk, 1024u, 1.5);
    if (n == 0u) break;
    dsp.process_interleaved_stereo(chunk);
    for (float v : chunk) {
      EXPECT_TRUE(std::isfinite(v));
      const float av = std::fabs(v);
      if (av > max_abs) max_abs = av;
      sum_sq += static_cast<double>(v) * static_cast<double>(v);
      ++total_samples;
    }
    total_frames += n;
  }
  reader.close();

  // 2s * 48000 / 1.5x = 64000 frames.
  EXPECT_NEAR(static_cast<double>(total_frames), 64000.0, 8.0);
  // Limiter guarantees clean peak ceiling below 0.99f.
  EXPECT_LT(max_abs, 0.99f);
  // Non-silent, healthy mastered RMS.
  const double rms = std::sqrt(sum_sq / std::max<std::size_t>(1u, total_samples));
  EXPECT_GT(rms, 0.05);

  // 4. Clean deletion removes the recording from disk.
  EXPECT_TRUE(recordings::delete_recording(wav_path).has_value());
  EXPECT_TRUE(recordings::list_recordings(tmp_dir).empty());
  std::filesystem::remove_all(tmp_dir, ec);
}

PRADIO_TEST(app_workflow, alarm_fire_fade_curve_and_offline_chime_synthesis) {
  std::vector<AlarmItem> alarms;
  std::vector<ScheduledRecordingItem> schedules;
  AlarmItem wake;
  wake.id = "alarm-wake";
  wake.enabled = true;
  wake.label = "Morning News";
  wake.station_id = "st-news";
  wake.hour = 6;
  wake.minute = 30;
  wake.weekdays_mask = 0u;  // one-shot
  wake.fade_in_sec = 20;
  alarms.push_back(wake);

  const scheduler::LocalClockTime morning{
      .year = 2026, .month = 12, .day = 29, .weekday = 2, .hour = 6, .minute = 30, .second = 0};
  const auto ev1 = scheduler::evaluate_schedules(alarms, schedules, morning);
  EXPECT_EQ(ev1.fired_alarms.size(), 1u);
  EXPECT_FALSE(alarms[0].enabled);  // one-shot auto-disables after firing

  // Second tick in the same minute must NOT double-fire.
  const auto ev2 = scheduler::evaluate_schedules(alarms, schedules, morning);
  EXPECT_TRUE(ev2.fired_alarms.empty());

  // Offline fallback chime synthesis with gradual fade-in curve produces bounded,
  // smoothly rising audio energy.
  double phase = 0.0;
  auto early = scheduler::synthesize_alarm_chime_chunk(4800u, phase, 48000);
  const double g_early = scheduler::alarm_fade_factor(1000, wake.fade_in_sec);
  double early_sq = 0.0;
  for (float& s : early) {
    s = static_cast<float>(s * g_early);
    EXPECT_TRUE(std::isfinite(s));
    EXPECT_LT(std::fabs(s), 0.96f);
    early_sq += static_cast<double>(s) * static_cast<double>(s);
  }

  phase = 0.0;
  auto late = scheduler::synthesize_alarm_chime_chunk(4800u, phase, 48000);
  const double g_late = scheduler::alarm_fade_factor(20000, wake.fade_in_sec);
  double late_sq = 0.0;
  for (float& s : late) {
    s = static_cast<float>(s * g_late);
    EXPECT_TRUE(std::isfinite(s));
    EXPECT_LT(std::fabs(s), 0.96f);
    late_sq += static_cast<double>(s) * static_cast<double>(s);
  }
  EXPECT_GT(late_sq, early_sq * 25.0);
}

}  // namespace

int main() { return pradio::tests::run(); }
