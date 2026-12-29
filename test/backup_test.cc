// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.json;

#include "tests.h"

namespace {

using namespace pradio;

PRADIO_TEST(backup, full_backup_roundtrip_preserves_settings_fx_library_alarms_and_schedules) {
  AppSettings s;
  s.audio.volume = 0.62;
  s.audio.record_duration_sec = 900;
  s.audio.fx.eq_enabled = true;
  s.audio.fx.eq_preset = EqPreset::custom;
  s.audio.fx.eq_bands_db = {4.5, 1.5, -2.0, 3.0, 5.5};
  s.audio.fx.loudness_normalization = true;
  s.audio.fx.drc_mode = DrcMode::night_strong;
  s.audio.fx.station_gain_db["st-alpha"] = -3.5;
  s.translation.enabled = true;
  s.translation.target_language = "de";
  s.translation.translate_stream = true;
  s.last_station_id = "st-alpha";

  LibraryState lib;
  Station st;
  st.id = "st-alpha";
  st.name = "Alpha FM";
  st.stream_url = "https://alpha.example/live.mp3";
  st.country = "Germany";
  st.codec = "MP3";
  st.bitrate = 192;
  lib.saved_stations.push_back(st);
  lib.folders.push_back(FavoriteFolder{.id = "f-main", .name = "Morning", .station_ids = {"st-alpha"}});
  lib.history.push_back(HistoryEntry{
      .station_id = "st-alpha",
      .station_name = "Alpha FM",
      .track_title = "Artist - Song",
      .played_epoch_ms = 1760000000000LL,
      .duration_sec = 215,
      .novelty_score = 0.91,
      .was_auto_switched = false,
  });
  lib.alarms.push_back(AlarmItem{
      .id = "al-1",
      .enabled = true,
      .label = "Wake Up",
      .station_id = "st-alpha",
      .hour = 7,
      .minute = 15,
      .weekdays_mask = 0x3Eu,
      .fade_in_sec = 30,
      .snooze_minutes = 9,
      .last_fired_date = "2026-05-01",
  });
  lib.scheduled_recordings.push_back(ScheduledRecordingItem{
      .id = "sr-1",
      .enabled = true,
      .label = "Late Jazz",
      .station_id = "st-alpha",
      .hour = 22,
      .minute = 30,
      .duration_sec = 3600,
      .weekdays_mask = 0x7Fu,
      .last_fired_date = "",
  });

  const std::string archive = json::serialize_backup(s, lib);
  const auto restored = json::parse_backup(archive);
  EXPECT_TRUE(restored.has_value());
  if (!restored) return;

  EXPECT_EQ(restored->schema_version, 1);
  EXPECT_NEAR(restored->settings.audio.volume, 0.62, 1e-6);
  EXPECT_EQ(restored->settings.audio.record_duration_sec, 900);
  EXPECT_TRUE(restored->settings.audio.fx.eq_enabled);
  EXPECT_EQ(restored->settings.audio.fx.eq_preset, EqPreset::custom);
  EXPECT_NEAR(restored->settings.audio.fx.eq_bands_db[0], 4.5, 1e-6);
  EXPECT_NEAR(restored->settings.audio.fx.eq_bands_db[4], 5.5, 1e-6);
  EXPECT_TRUE(restored->settings.audio.fx.loudness_normalization);
  EXPECT_EQ(restored->settings.audio.fx.drc_mode, DrcMode::night_strong);
  EXPECT_NEAR(restored->settings.audio.fx.station_gain_db.at("st-alpha"), -3.5, 1e-6);
  EXPECT_TRUE(restored->settings.translation.enabled);
  EXPECT_EQ(restored->settings.translation.target_language, "de");
  EXPECT_EQ(restored->library.saved_stations.size(), 1u);
  EXPECT_EQ(restored->library.folders.size(), 1u);
  EXPECT_EQ(restored->library.folders[0].name, "Morning");
  EXPECT_EQ(restored->library.history.size(), 1u);
  EXPECT_EQ(restored->library.alarms.size(), 1u);
  EXPECT_EQ(restored->library.alarms[0].hour, 7);
  EXPECT_EQ(restored->library.alarms[0].minute, 15);
  EXPECT_EQ(restored->library.alarms[0].weekdays_mask, 0x3Eu);
  EXPECT_EQ(restored->library.alarms[0].snooze_minutes, 9);
  EXPECT_EQ(restored->library.scheduled_recordings.size(), 1u);
  EXPECT_EQ(restored->library.scheduled_recordings[0].duration_sec, 3600);
}

PRADIO_TEST(backup, rejects_corrupted_unrecognized_and_unsupported_archives) {
  EXPECT_FALSE(json::parse_backup("not valid json").has_value());
  EXPECT_FALSE(json::parse_backup("[]").has_value());
  EXPECT_FALSE(json::parse_backup(R"({"app":"other-app","schema_version":1,"settings":{},"library":{}})").has_value());
  EXPECT_FALSE(json::parse_backup(R"({"app":"progressive-radio","schema_version":99,"settings":{},"library":{}})").has_value());
  EXPECT_FALSE(json::parse_backup(R"({"app":"progressive-radio","schema_version":1,"settings":{}})").has_value());
}

}  // namespace

int main() { return pradio::tests::run(); }
