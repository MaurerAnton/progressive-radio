// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.core_json;

import std;
import pradio.core;
import pradio.json;
import pradio.config;

using namespace pradio;

PRADIO_TEST(core, enum_round_trips) {
  EXPECT_EQ(uniqueness_mode_from_string(to_string(UniquenessMode::off)), UniquenessMode::off);
  EXPECT_EQ(uniqueness_mode_from_string(to_string(UniquenessMode::algorithmic)), UniquenessMode::algorithmic);
  EXPECT_EQ(uniqueness_mode_from_string(to_string(UniquenessMode::llm)), UniquenessMode::llm);
  EXPECT_EQ(uniqueness_mode_from_string(to_string(UniquenessMode::hybrid)), UniquenessMode::hybrid);

  EXPECT_EQ(llm_provider_kind_from_string(to_string(LlmProviderKind::openai_compatible)),
            LlmProviderKind::openai_compatible);
  EXPECT_EQ(llm_provider_kind_from_string(to_string(LlmProviderKind::anthropic)),
            LlmProviderKind::anthropic);

  EXPECT_EQ(content_type_from_string(to_string(ContentType::music)), ContentType::music);
  EXPECT_EQ(content_type_from_string(to_string(ContentType::jingle)), ContentType::jingle);
  EXPECT_EQ(content_type_from_string(to_string(ContentType::ad)), ContentType::ad);
  EXPECT_EQ(content_type_from_string(to_string(ContentType::repeat)), ContentType::repeat);

  EXPECT_EQ(tts_backend_kind_from_string(to_string(TtsBackendKind::system)), TtsBackendKind::system);
  EXPECT_EQ(tts_backend_kind_from_string(to_string(TtsBackendKind::remote_openai)),
            TtsBackendKind::remote_openai);
  EXPECT_EQ(theme_mode_from_string(to_string(ThemeMode::light)), ThemeMode::light);
  EXPECT_EQ(palette_style_from_string(to_string(PaletteStyle::expressive)), PaletteStyle::expressive);
}

PRADIO_TEST(core, station_id_and_string_helpers) {
  const std::string id1 = make_station_id("https://stream.example.org/radio.mp3");
  const std::string id2 = make_station_id("https://stream.example.org/radio.mp3");
  const std::string id3 = make_station_id("https://stream.example.org/other.aac");
  EXPECT_FALSE(id1.empty());
  EXPECT_EQ(id1, id2);
  EXPECT_NE(id1, id3);
  EXPECT_EQ(trim("  hello world \r\n\t "), "hello world");
  EXPECT_EQ(to_lower_ascii("Audio/MPEG"), "audio/mpeg");
}

PRADIO_TEST(json, settings_round_trip) {
  AppSettings s;
  s.audio.volume = 0.72;
  s.audio.muted = true;
  s.audio.buffer_ms = 800;
  s.audio.sleep_timer_minutes = 30;
  s.uniqueness.mode = UniquenessMode::hybrid;
  s.uniqueness.auto_switch_enabled = true;
  s.uniqueness.active_folder_id = "discovery";
  s.uniqueness.novelty_threshold = 0.75;
  s.uniqueness.ad_keywords = {"sponsor", "commercial"};
  s.llm.provider = LlmProviderKind::anthropic;
  s.llm.base_url = "https://api.anthropic.com/v1";
  s.llm.api_key = "test-key-123";
  s.llm.model = "claude-3-5-haiku-latest";
  s.llm.custom_headers["X-Trace"] = "unit";
  s.tts.enabled = true;
  s.tts.backend = TtsBackendKind::remote_openai;
  s.tts.quiet_hours_enabled = true;
  s.tts.quiet_start = "22:30";
  s.tts.quiet_end = "06:45";
  s.appearance.theme_mode = ThemeMode::light;
  s.appearance.palette_style = PaletteStyle::vibrant;
  s.appearance.seed_preset = 3;
  s.last_station_id = "st-42";

  const std::string raw = json::serialize_settings(s);
  const auto parsed = json::parse_settings(raw);
  EXPECT_TRUE(parsed.has_value());
  if (!parsed) return;
  EXPECT_NEAR(parsed->audio.volume, 0.72, 1e-6);
  EXPECT_EQ(parsed->audio.muted, true);
  EXPECT_EQ(parsed->audio.sleep_timer_minutes, 30);
  EXPECT_EQ(parsed->uniqueness.mode, UniquenessMode::hybrid);
  EXPECT_EQ(parsed->uniqueness.auto_switch_enabled, true);
  EXPECT_EQ(parsed->uniqueness.active_folder_id, "discovery");
  EXPECT_EQ(parsed->uniqueness.ad_keywords.size(), 2u);
  EXPECT_EQ(parsed->llm.provider, LlmProviderKind::anthropic);
  EXPECT_EQ(parsed->llm.model, "claude-3-5-haiku-latest");
  EXPECT_EQ(parsed->llm.custom_headers.at("X-Trace"), "unit");
  EXPECT_EQ(parsed->tts.enabled, true);
  EXPECT_EQ(parsed->tts.backend, TtsBackendKind::remote_openai);
  EXPECT_EQ(parsed->tts.quiet_start, "22:30");
  EXPECT_EQ(parsed->appearance.theme_mode, ThemeMode::light);
  EXPECT_EQ(parsed->appearance.palette_style, PaletteStyle::vibrant);
  EXPECT_EQ(parsed->appearance.seed_preset, 3);
  EXPECT_EQ(parsed->last_station_id, "st-42");
}

PRADIO_TEST(json, library_round_trip) {
  LibraryState lib = config::default_starter_library();
  EXPECT_GE(lib.folders.size(), 3u);
  EXPECT_GE(lib.saved_stations.size(), 6u);

  lib.history.push_back(HistoryEntry{
      .station_id = lib.saved_stations.front().id,
      .station_name = lib.saved_stations.front().name,
      .track_title = "Boards of Canada - Dayvan Cowboy",
      .played_epoch_ms = 1700000000000LL,
      .duration_sec = 210,
      .novelty_score = 0.91,
      .was_auto_switched = true,
  });

  const std::string encoded = json::serialize_library(lib);
  const auto decoded = json::parse_library(encoded);
  EXPECT_TRUE(decoded.has_value());
  if (!decoded) return;
  EXPECT_EQ(decoded->folders.size(), lib.folders.size());
  EXPECT_EQ(decoded->saved_stations.size(), lib.saved_stations.size());
  EXPECT_EQ(decoded->history.size(), 1u);
  EXPECT_EQ(decoded->history[0].track_title, "Boards of Canada - Dayvan Cowboy");
  EXPECT_TRUE(decoded->history[0].was_auto_switched);
}

PRADIO_TEST(json, extract_object_with_fences_and_prose) {
  const std::string fenced =
      "Here is the analysis:\n```json\n{\"is_unique\": true, \"reason\": \"ok {nested}\"}\n```\nDone.";
  const auto extracted = json::extract_json_object(fenced);
  EXPECT_TRUE(extracted.has_value());
  if (!extracted) return;
  EXPECT_EQ(*extracted, "{\"is_unique\": true, \"reason\": \"ok {nested}\"}");
  EXPECT_FALSE(json::extract_json_object("no json here").has_value());
}

PRADIO_TEST(json, parse_radio_browser_payload) {
  const std::string payload = R"([
    {
      "stationuuid": "uuid-1",
      "name": "  Ambient Radio  ",
      "url": "http://fallback.example/stream",
      "url_resolved": "https://cdn.example/live.mp3",
      "homepage": "https://ambient.example",
      "favicon": "https://ambient.example/icon.png",
      "country": "Germany",
      "language": "english",
      "tags": "ambient, electronic, chillout ",
      "codec": "MP3",
      "bitrate": 192,
      "votes": 420
    }
  ])";
  const auto stations = json::parse_radio_browser_stations(payload);
  EXPECT_TRUE(stations.has_value());
  if (!stations) return;
  EXPECT_EQ(stations->size(), 1u);
  EXPECT_EQ((*stations)[0].id, "uuid-1");
  EXPECT_EQ((*stations)[0].name, "Ambient Radio");
  EXPECT_EQ((*stations)[0].stream_url, "https://cdn.example/live.mp3");
  EXPECT_EQ((*stations)[0].tags.size(), 3u);
  EXPECT_EQ((*stations)[0].bitrate, 192);
  EXPECT_EQ((*stations)[0].votes, 420);
}

PRADIO_TEST(config, atomic_write_and_read) {
  const auto dir = std::filesystem::temp_directory_path() / "pradio_test_atomic_cfg";
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  const auto file = dir / "settings.json";
  const auto wrote = config::write_file_atomic(file, "{\"ok\":true}");
  EXPECT_TRUE(wrote.has_value());
  const auto read_back = config::read_file_text(file);
  EXPECT_TRUE(read_back.has_value());
  if (read_back) {
    EXPECT_EQ(*read_back, "{\"ok\":true}");
  }
  std::filesystem::remove_all(dir, ec);
}

int main() { return pradio::tests::run(); }
