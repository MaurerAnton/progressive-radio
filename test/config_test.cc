// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.config;

import std;
import pradio.core;
import pradio.json;
import pradio.config;

using namespace pradio;

PRADIO_TEST(config, default_settings_baseline) {
  const AppSettings defaults = config::default_settings();
  const AppSettings baseline{};
  EXPECT_TRUE(defaults == baseline);

  EXPECT_NEAR(defaults.audio.volume, 0.85, 1e-6);
  EXPECT_EQ(defaults.audio.muted, false);
  EXPECT_EQ(defaults.audio.volume_mode, VolumeControlMode::system);
  EXPECT_EQ(defaults.audio.sleep_timer_minutes, 0);
  EXPECT_EQ(defaults.audio.buffer_ms, 450);
  EXPECT_EQ(defaults.audio.background_playback, true);
  EXPECT_EQ(defaults.audio.keep_screen_on, false);

  EXPECT_EQ(defaults.uniqueness.mode, UniquenessMode::algorithmic);
  EXPECT_EQ(defaults.uniqueness.active_folder_id, "default");

  EXPECT_EQ(defaults.llm.provider, LlmProviderKind::openai_compatible);
  EXPECT_EQ(defaults.llm.local_ai_profile, LocalAiProfile::off);

  EXPECT_EQ(defaults.audio_id.provider, AudioIdProviderKind::off);
  EXPECT_EQ(defaults.audio_id.endpoint_url, "https://api.audd.io/");
  EXPECT_EQ(defaults.audio_id.sample_seconds, 6);

  EXPECT_EQ(defaults.appearance.theme_mode, ThemeMode::dark);
  EXPECT_EQ(defaults.appearance.palette_style, PaletteStyle::tonal_spot);
}

PRADIO_TEST(config, starter_library_expanded_and_balanced) {
  const LibraryState lib = config::default_starter_library();

  // At least 20 curated, international stations.
  EXPECT_GE(lib.saved_stations.size(), 20u);

  // Five well-balanced folders with expected IDs and display names.
  EXPECT_EQ(lib.folders.size(), 5u);

  std::map<std::string, std::string> folder_names;
  std::map<std::string, std::vector<std::string>> folder_stations;
  for (const FavoriteFolder& f : lib.folders) {
    folder_names[f.id] = f.name;
    folder_stations[f.id] = f.station_ids;
    EXPECT_GE(f.station_ids.size(), 5u);
  }

  EXPECT_EQ(folder_names["default"], "Favorites");
  EXPECT_EQ(folder_names["electronic"], "Electronic & Chill");
  EXPECT_EQ(folder_names["jazz_classical"], "Jazz & Classical");
  EXPECT_EQ(folder_names["indie_rock"], "Indie & Eclectic");
  EXPECT_EQ(folder_names["news_world"], "News & World");

  // Every saved station must have a unique ID, HTTPS stream URL, and metadata.
  std::map<std::string, Station> by_id;
  std::set<std::string> countries;
  for (const Station& st : lib.saved_stations) {
    EXPECT_FALSE(st.id.empty());
    EXPECT_FALSE(st.name.empty());
    EXPECT_FALSE(st.country.empty());
    EXPECT_FALSE(st.language.empty());
    EXPECT_TRUE(st.stream_url.starts_with("https://"));
    EXPECT_EQ(by_id.count(st.id), 0u);
    by_id[st.id] = st;
    countries.insert(st.country);
  }
  EXPECT_GE(countries.size(), 10u);

  // Every station ID referenced by a folder must exist in saved_stations.
  for (const FavoriteFolder& f : lib.folders) {
    for (const std::string& sid : f.station_ids) {
      EXPECT_TRUE(by_id.contains(sid));
    }
  }

  // Favorites must be geographically diverse across continents.
  const auto& favs = folder_stations["default"];
  EXPECT_GE(favs.size(), 8u);
  EXPECT_LE(favs.size(), 10u);
  std::set<std::string> favorite_countries;
  for (const std::string& sid : favs) {
    if (by_id.contains(sid)) {
      favorite_countries.insert(by_id.at(sid).country);
    }
  }
  EXPECT_GE(favorite_countries.size(), 6u);
  EXPECT_TRUE(favorite_countries.contains("France"));
  EXPECT_TRUE(favorite_countries.contains("Switzerland"));
  EXPECT_TRUE(favorite_countries.contains("United Kingdom"));
  EXPECT_TRUE(favorite_countries.contains("Germany"));
  EXPECT_TRUE(favorite_countries.contains("Japan"));
  EXPECT_TRUE(favorite_countries.contains("United States"));
}

PRADIO_TEST(config, sleep_timer_settings_clamp_and_default) {
  // Default sleep timer is off (0) and defaults volume mode to system.
  const AppSettings defaults = config::default_settings();
  EXPECT_EQ(defaults.audio.sleep_timer_minutes, 0);
  EXPECT_EQ(defaults.audio.volume_mode, VolumeControlMode::system);

  // Valid alarm-clock durations round-trip through settings JSON.
  for (const std::int32_t mins : {0, 15, 45, 330, 690, 720}) {
    AppSettings s = defaults;
    s.audio.sleep_timer_minutes = mins;
    s.audio.volume_mode = VolumeControlMode::app;
    const std::string encoded = json::serialize_settings(s);
    const auto parsed = json::parse_settings(encoded);
    EXPECT_TRUE(parsed.has_value());
    if (parsed) {
      EXPECT_EQ(parsed->audio.sleep_timer_minutes, mins);
      EXPECT_EQ(parsed->audio.volume_mode, VolumeControlMode::app);
    }
  }

  // Negative sleep_timer_minutes clamps to 0; absent field defaults to 0.
  const auto negative = json::parse_settings(R"({"audio":{"sleep_timer_minutes":-30}})");
  EXPECT_TRUE(negative.has_value());
  if (negative) {
    EXPECT_EQ(negative->audio.sleep_timer_minutes, 0);
  }

  const auto absent = json::parse_settings(R"({"audio":{"volume":0.75}})");
  EXPECT_TRUE(absent.has_value());
  if (absent) {
    EXPECT_EQ(absent->audio.sleep_timer_minutes, 0);
    EXPECT_EQ(absent->audio.volume_mode, VolumeControlMode::system);
  }
}

PRADIO_TEST(config, starter_library_json_round_trip) {
  const LibraryState lib = config::default_starter_library();
  const std::string encoded = json::serialize_library(lib);
  const auto decoded = json::parse_library(encoded);
  EXPECT_TRUE(decoded.has_value());
  if (!decoded) return;
  EXPECT_EQ(decoded->saved_stations.size(), lib.saved_stations.size());
  EXPECT_EQ(decoded->folders.size(), lib.folders.size());
  for (std::size_t i = 0; i < lib.folders.size(); ++i) {
    EXPECT_EQ(decoded->folders[i].id, lib.folders[i].id);
    EXPECT_EQ(decoded->folders[i].name, lib.folders[i].name);
    EXPECT_EQ(decoded->folders[i].station_ids, lib.folders[i].station_ids);
  }
}

PRADIO_TEST(config, atomic_write_and_read) {
  const auto dir = std::filesystem::temp_directory_path() / "pradio_test_config_atomic";
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  const auto file = dir / "library.json";
  const auto wrote = config::write_file_atomic(file, "{\"ok\":true}");
  EXPECT_TRUE(wrote.has_value());
  const auto read_back = config::read_file_text(file);
  EXPECT_TRUE(read_back.has_value());
  if (read_back) {
    EXPECT_EQ(*read_back, "{\"ok\":true}");
  }
  EXPECT_FALSE(config::write_file_atomic("", "x").has_value());
  std::filesystem::remove_all(dir, ec);
}

int main() { return pradio::tests::run(); }
