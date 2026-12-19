// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.json;

import std;
import pradio.core;
import pradio.json;

using namespace pradio;

PRADIO_TEST(json, v020_settings_round_trip) {
  AppSettings s;
  s.audio.volume = 0.68;
  s.audio.muted = false;
  s.audio.volume_mode = VolumeControlMode::app;
  s.audio.buffer_ms = 600;
  s.audio.sleep_timer_minutes = 45;
  s.audio.sleep_fade_out = false;
  s.audio.auto_reconnect = true;
  s.audio.keep_screen_on = true;
  s.audio.background_playback = false;

  s.llm.provider = LlmProviderKind::openai_compatible;
  s.llm.base_url = "http://127.0.0.1:11434/v1";
  s.llm.api_key = "local-key";
  s.llm.model = "qwen2.5-1.5b-instruct";
  s.llm.local_ai_profile = LocalAiProfile::embedded_llama;
  s.llm.local_model_path = "/data/local/llama/qwen2.5-1.5b-q4.gguf";
  s.llm.local_threads = 2;
  s.llm.local_context_tokens = 512;

  s.audio_id.provider = AudioIdProviderKind::audd;
  s.audio_id.endpoint_url = "https://api.audd.io/";
  s.audio_id.api_key = "audd-test-key";
  s.audio_id.auto_identify_on_unknown = true;
  s.audio_id.sample_seconds = 8;

  s.directory_mirror = "https://all.api.radio-browser.info";

  const std::string raw = json::serialize_settings(s);
  const auto parsed = json::parse_settings(raw);
  EXPECT_TRUE(parsed.has_value());
  if (!parsed) return;

  EXPECT_NEAR(parsed->audio.volume, 0.68, 1e-6);
  EXPECT_EQ(parsed->audio.muted, false);
  EXPECT_EQ(parsed->audio.volume_mode, VolumeControlMode::app);
  EXPECT_EQ(parsed->audio.buffer_ms, 600);
  EXPECT_EQ(parsed->audio.sleep_timer_minutes, 45);
  EXPECT_EQ(parsed->audio.sleep_fade_out, false);
  EXPECT_EQ(parsed->audio.auto_reconnect, true);
  EXPECT_EQ(parsed->audio.keep_screen_on, true);
  EXPECT_EQ(parsed->audio.background_playback, false);

  EXPECT_EQ(parsed->llm.provider, LlmProviderKind::openai_compatible);
  EXPECT_EQ(parsed->llm.base_url, "http://127.0.0.1:11434/v1");
  EXPECT_EQ(parsed->llm.model, "qwen2.5-1.5b-instruct");
  EXPECT_EQ(parsed->llm.local_ai_profile, LocalAiProfile::embedded_llama);
  EXPECT_EQ(parsed->llm.local_model_path, "/data/local/llama/qwen2.5-1.5b-q4.gguf");
  EXPECT_EQ(parsed->llm.local_threads, 2);
  EXPECT_EQ(parsed->llm.local_context_tokens, 512);

  EXPECT_EQ(parsed->audio_id.provider, AudioIdProviderKind::audd);
  EXPECT_EQ(parsed->audio_id.endpoint_url, "https://api.audd.io/");
  EXPECT_EQ(parsed->audio_id.api_key, "audd-test-key");
  EXPECT_EQ(parsed->audio_id.auto_identify_on_unknown, true);
  EXPECT_EQ(parsed->audio_id.sample_seconds, 8);
  EXPECT_EQ(parsed->directory_mirror, "https://all.api.radio-browser.info");

  // Verify clamping on audio_id.sample_seconds and local_context_tokens.
  const std::string extreme = R"({
    "audio_id": {"sample_seconds": 99},
    "llm": {"local_threads": 64, "local_context_tokens": 99999}
  })";
  const auto clamped = json::parse_settings(extreme);
  EXPECT_TRUE(clamped.has_value());
  if (clamped) {
    EXPECT_EQ(clamped->audio_id.sample_seconds, 15);
    EXPECT_EQ(clamped->llm.local_threads, 16);
    EXPECT_EQ(clamped->llm.local_context_tokens, 8192);
  }
}

PRADIO_TEST(json, settings_backward_compatible_v011) {
  // Classic v0.1.1 settings payload without audio_id, volume_mode,
  // background_playback, keep_screen_on, or local AI fields.
  const std::string v011_payload = R"({
    "audio": {
      "volume": 0.72,
      "muted": true,
      "buffer_ms": 600,
      "sleep_timer_minutes": 15,
      "sleep_fade_out": true,
      "auto_reconnect": true
    },
    "uniqueness": {
      "mode": "hybrid",
      "auto_switch_enabled": true,
      "active_folder_id": "discovery",
      "check_interval_sec": 30,
      "novelty_threshold": 0.7,
      "ad_keywords": ["sponsor", "commercial"]
    },
    "llm": {
      "provider": "anthropic",
      "base_url": "https://api.anthropic.com/v1",
      "api_key": "legacy-key",
      "model": "claude-3-5-haiku-latest",
      "custom_headers": {"X-Client": "v0.1.1"}
    },
    "tts": {
      "enabled": true,
      "backend": "system",
      "quiet_hours_enabled": true,
      "quiet_start": "23:00",
      "quiet_end": "07:00"
    },
    "appearance": {
      "theme_mode": "light",
      "palette_style": "vibrant",
      "seed_preset": 2
    },
    "last_station_id": "st-legacy"
  })";

  const auto parsed = json::parse_settings(v011_payload);
  EXPECT_TRUE(parsed.has_value());
  if (!parsed) return;

  // Legacy fields preserved.
  EXPECT_NEAR(parsed->audio.volume, 0.72, 1e-6);
  EXPECT_EQ(parsed->audio.muted, true);
  EXPECT_EQ(parsed->audio.sleep_timer_minutes, 15);
  EXPECT_EQ(parsed->uniqueness.mode, UniquenessMode::hybrid);
  EXPECT_EQ(parsed->uniqueness.active_folder_id, "discovery");
  EXPECT_EQ(parsed->llm.provider, LlmProviderKind::anthropic);
  EXPECT_EQ(parsed->llm.api_key, "legacy-key");
  EXPECT_EQ(parsed->llm.custom_headers.at("X-Client"), "v0.1.1");
  EXPECT_EQ(parsed->tts.enabled, true);
  EXPECT_EQ(parsed->tts.quiet_start, "23:00");
  EXPECT_EQ(parsed->appearance.theme_mode, ThemeMode::light);
  EXPECT_EQ(parsed->appearance.palette_style, PaletteStyle::vibrant);
  EXPECT_EQ(parsed->last_station_id, "st-legacy");

  // New v0.2.0 fields default cleanly when absent.
  EXPECT_EQ(parsed->audio.volume_mode, VolumeControlMode::system);
  EXPECT_EQ(parsed->audio.background_playback, true);
  EXPECT_EQ(parsed->audio.keep_screen_on, false);
  EXPECT_EQ(parsed->llm.local_ai_profile, LocalAiProfile::off);
  EXPECT_EQ(parsed->audio_id.provider, AudioIdProviderKind::off);
  EXPECT_EQ(parsed->audio_id.endpoint_url, "https://api.audd.io/");
  EXPECT_EQ(parsed->audio_id.sample_seconds, 6);
  EXPECT_EQ(parsed->audio.buffer_ms, 600);
  EXPECT_EQ(parsed->uniqueness.silence_skip_enabled, false);
}

PRADIO_TEST(json, v030_silence_skip_and_buffer_defaults) {
  // v0.3.0 defaults: silence skipping is disabled, 600 ms audio buffer.
  const UniquenessConfig uniqueness_defaults{};
  const AudioConfig audio_defaults{};
  EXPECT_EQ(uniqueness_defaults.silence_skip_enabled, false);
  EXPECT_EQ(audio_defaults.buffer_ms, 600);

  // Round-trip silence_skip_enabled = true.
  AppSettings enabled;
  enabled.uniqueness.silence_skip_enabled = true;
  const std::string enabled_raw = json::serialize_settings(enabled);
  const auto parsed_enabled = json::parse_settings(enabled_raw);
  EXPECT_TRUE(parsed_enabled.has_value());
  if (parsed_enabled) {
    EXPECT_EQ(parsed_enabled->uniqueness.silence_skip_enabled, true);
    EXPECT_EQ(parsed_enabled->audio.buffer_ms, 600);
  }

  // Round-trip silence_skip_enabled = false.
  AppSettings disabled;
  disabled.uniqueness.silence_skip_enabled = false;
  const std::string disabled_raw = json::serialize_settings(disabled);
  const auto parsed_disabled = json::parse_settings(disabled_raw);
  EXPECT_TRUE(parsed_disabled.has_value());
  if (parsed_disabled) {
    EXPECT_EQ(parsed_disabled->uniqueness.silence_skip_enabled, false);
    EXPECT_EQ(parsed_disabled->audio.buffer_ms, 600);
  }

  // Legacy v0.1/v0.2 JSON lacking silence_skip_enabled defaults it to false,
  // and defaults buffer_ms to 600 when absent.
  const std::string legacy_v02_payload = R"({
    "audio": {
      "volume": 0.5,
      "muted": false
    },
    "uniqueness": {
      "mode": "hybrid",
      "auto_switch_enabled": true,
      "novelty_threshold": 0.7
    }
  })";
  const auto parsed_v02 = json::parse_settings(legacy_v02_payload);
  EXPECT_TRUE(parsed_v02.has_value());
  if (parsed_v02) {
    EXPECT_EQ(parsed_v02->uniqueness.silence_skip_enabled, false);
    EXPECT_EQ(parsed_v02->audio.buffer_ms, 600);
  }

  // Legacy JSON with an explicit buffer_ms override is preserved cleanly.
  const std::string legacy_buffer_override = R"({
    "audio": {
      "volume": 0.5,
      "buffer_ms": 450
    },
    "uniqueness": {
      "mode": "algorithmic"
    }
  })";
  const auto parsed_override = json::parse_settings(legacy_buffer_override);
  EXPECT_TRUE(parsed_override.has_value());
  if (parsed_override) {
    EXPECT_EQ(parsed_override->audio.buffer_ms, 450);
    EXPECT_EQ(parsed_override->uniqueness.silence_skip_enabled, false);
  }
}

PRADIO_TEST(json, v020_enum_string_conversions) {
  EXPECT_EQ(std::string_view(to_string(LocalAiProfile::off)), "off");
  EXPECT_EQ(std::string_view(to_string(LocalAiProfile::embedded_llama)), "embedded_llama");
  EXPECT_EQ(std::string_view(to_string(LocalAiProfile::local_server)), "local_server");
  EXPECT_EQ(std::string_view(to_string(LocalAiProfile::low_ram_compat)), "low_ram_compat");
  EXPECT_EQ(local_ai_profile_from_string("embedded_llama"), LocalAiProfile::embedded_llama);
  EXPECT_EQ(local_ai_profile_from_string("llama_cpp"), LocalAiProfile::embedded_llama);
  EXPECT_EQ(local_ai_profile_from_string("ollama"), LocalAiProfile::local_server);
  EXPECT_EQ(local_ai_profile_from_string("low_ram_compat"), LocalAiProfile::low_ram_compat);
  EXPECT_EQ(local_ai_profile_from_string("low-ram"), LocalAiProfile::low_ram_compat);
  EXPECT_EQ(local_ai_profile_from_string("unknown"), LocalAiProfile::off);

  EXPECT_EQ(std::string_view(to_string(AudioIdProviderKind::off)), "off");
  EXPECT_EQ(std::string_view(to_string(AudioIdProviderKind::audd)), "audd");
  EXPECT_EQ(std::string_view(to_string(AudioIdProviderKind::acoustid)), "acoustid");
  EXPECT_EQ(std::string_view(to_string(AudioIdProviderKind::shazam_compatible)), "shazam_compatible");
  EXPECT_EQ(audio_id_provider_kind_from_string("audd"), AudioIdProviderKind::audd);
  EXPECT_EQ(audio_id_provider_kind_from_string("acoustid"), AudioIdProviderKind::acoustid);
  EXPECT_EQ(audio_id_provider_kind_from_string("shazam"), AudioIdProviderKind::shazam_compatible);
  EXPECT_EQ(audio_id_provider_kind_from_string("custom"), AudioIdProviderKind::shazam_compatible);
  EXPECT_EQ(audio_id_provider_kind_from_string("none"), AudioIdProviderKind::off);

  EXPECT_EQ(std::string_view(to_string(VolumeControlMode::system)), "system");
  EXPECT_EQ(std::string_view(to_string(VolumeControlMode::app)), "app");
  EXPECT_EQ(volume_control_mode_from_string("system"), VolumeControlMode::system);
  EXPECT_EQ(volume_control_mode_from_string("app"), VolumeControlMode::app);
  EXPECT_EQ(volume_control_mode_from_string("software"), VolumeControlMode::app);
}

PRADIO_TEST(json, reject_invalid_payload) {
  EXPECT_FALSE(json::parse_settings("{not valid json").has_value());
  EXPECT_FALSE(json::parse_library("[broken").has_value());
}

PRADIO_TEST(json, parse_radio_browser_stations_country_code_fallback_and_skip) {
  const std::string payload = R"([
    {
      "stationuuid": "uuid-full",
      "name": "Primary Stream",
      "url_resolved": "https://cdn.example/live.mp3",
      "url": "http://origin.example/stream.mp3",
      "homepage": "https://primary.example",
      "favicon": "https://primary.example/fav.ico",
      "country": "Germany",
      "countrycode": "DE",
      "language": "german,english",
      "tags": "ambient, chill",
      "codec": "MP3",
      "bitrate": 192,
      "votes": 510
    },
    {
      "stationuuid": "uuid-fallback",
      "name": "Fallback URL Stream",
      "url_resolved": "   ",
      "url": "https://fallback.example/stream.ogg",
      "country": "France",
      "countrycode": "FR",
      "language": "french",
      "tags": "jazz",
      "codec": "OGG",
      "bitrate": 128,
      "votes": 210
    },
    {
      "stationuuid": "uuid-no-url",
      "name": "Broken Entry",
      "url_resolved": "",
      "url": "",
      "country": "United States",
      "countrycode": "US",
      "language": "english",
      "tags": "rock",
      "codec": "MP3",
      "bitrate": 128,
      "votes": 99
    }
  ])";

  std::size_t raw_count = 0;
  const auto stations = json::parse_radio_browser_stations(payload, &raw_count);
  EXPECT_TRUE(stations.has_value());
  if (!stations) return;

  // Raw array size includes skipped entries without a stream URL.
  EXPECT_EQ(raw_count, 3u);
  EXPECT_EQ(stations->size(), 2u);

  EXPECT_EQ((*stations)[0].id, "uuid-full");
  EXPECT_EQ((*stations)[0].name, "Primary Stream");
  EXPECT_EQ((*stations)[0].stream_url, "https://cdn.example/live.mp3");
  EXPECT_EQ((*stations)[0].country, "Germany");
  EXPECT_EQ((*stations)[0].country_code, "DE");
  EXPECT_EQ((*stations)[0].language, "german,english");
  EXPECT_EQ((*stations)[0].tags.size(), 2u);
  EXPECT_EQ((*stations)[0].tags[0], "ambient");
  EXPECT_EQ((*stations)[0].tags[1], "chill");
  EXPECT_EQ((*stations)[0].codec, "MP3");
  EXPECT_EQ((*stations)[0].bitrate, 192);
  EXPECT_EQ((*stations)[0].votes, 510);
  EXPECT_FALSE((*stations)[0].is_custom);

  EXPECT_EQ((*stations)[1].id, "uuid-fallback");
  EXPECT_EQ((*stations)[1].name, "Fallback URL Stream");
  EXPECT_EQ((*stations)[1].stream_url, "https://fallback.example/stream.ogg");
  EXPECT_EQ((*stations)[1].country, "France");
  EXPECT_EQ((*stations)[1].country_code, "FR");
  EXPECT_EQ((*stations)[1].bitrate, 128);
  EXPECT_EQ((*stations)[1].votes, 210);
}

PRADIO_TEST(json, parse_radio_browser_countries_and_facets) {
  const std::string countries_payload = R"([
    {"name": " Germany ", "iso_3166_1": "DE", "stationcount": 3421},
    {"name": "United States", "iso_3166_1": "US", "stationcount": 9800},
    {"name": "", "iso_3166_1": "", "stationcount": 12},
    {"name": "Empty Code", "iso_3166_1": "", "stationcount": -5}
  ])";
  const auto countries = json::parse_radio_browser_countries(countries_payload);
  EXPECT_TRUE(countries.has_value());
  if (!countries) return;
  EXPECT_EQ(countries->size(), 3u);
  EXPECT_EQ((*countries)[0].name, "Germany");
  EXPECT_EQ((*countries)[0].iso_code, "DE");
  EXPECT_EQ((*countries)[0].station_count, 3421);
  EXPECT_EQ((*countries)[1].name, "United States");
  EXPECT_EQ((*countries)[1].iso_code, "US");
  EXPECT_EQ((*countries)[1].station_count, 9800);
  EXPECT_EQ((*countries)[2].name, "Empty Code");
  EXPECT_EQ((*countries)[2].iso_code, "");
  EXPECT_EQ((*countries)[2].station_count, 0);

  const std::string facets_payload = R"([
    {"name": "english", "stationcount": 14210},
    {"name": "  jazz  ", "stationcount": 5320},
    {"name": "   ", "stationcount": 1}
  ])";
  const auto languages = json::parse_radio_browser_facets(facets_payload);
  EXPECT_TRUE(languages.has_value());
  if (languages) {
    EXPECT_EQ(languages->size(), 2u);
    EXPECT_EQ((*languages)[0], (DirectoryFacet{"english", 14210}));
    EXPECT_EQ((*languages)[1], (DirectoryFacet{"jazz", 5320}));
  }

  const auto tags = json::parse_radio_browser_facets(R"([
    {"name": "ambient", "stationcount": 4100},
    {"name": "news", "stationcount": 3200}
  ])");
  EXPECT_TRUE(tags.has_value());
  if (tags) {
    EXPECT_EQ(tags->size(), 2u);
    EXPECT_EQ((*tags)[0], (DirectoryFacet{"ambient", 4100}));
    EXPECT_EQ((*tags)[1], (DirectoryFacet{"news", 3200}));
  }

  EXPECT_FALSE(json::parse_radio_browser_countries("{broken").has_value());
  EXPECT_FALSE(json::parse_radio_browser_facets("[broken").has_value());
}

PRADIO_TEST(json, parse_radio_browser_clickcount_and_bitrate_normalization) {
  const std::string payload = R"([
    {
      "stationuuid": "uuid-normalized",
      "name": "Normalized Bitrate Stream",
      "url_resolved": "https://cdn.example/normalized.mp3",
      "country": "Germany",
      "countrycode": "DE",
      "language": "german",
      "tags": "ambient,chill",
      "codec": "MP3",
      "bitrate": 128000,
      "votes": 510,
      "clickcount": 4521
    },
    {
      "stationuuid": "uuid-kbps",
      "name": "Kbps Stream",
      "url_resolved": "https://cdn.example/kbps.aac",
      "country": "France",
      "countrycode": "FR",
      "language": "french",
      "tags": "jazz",
      "codec": "AAC",
      "bitrate": 320,
      "votes": 210,
      "clickcount": 0
    },
    {
      "stationuuid": "uuid-zero",
      "name": "Zero Bitrate Stream",
      "url_resolved": "https://cdn.example/zero.ogg",
      "country": "Japan",
      "countrycode": "JP",
      "language": "japanese",
      "tags": "rock",
      "codec": "OGG",
      "bitrate": 0,
      "votes": 50
    }
  ])";

  const auto stations = json::parse_radio_browser_stations(payload);
  EXPECT_TRUE(stations.has_value());
  if (!stations) return;
  EXPECT_EQ(stations->size(), 3u);

  // Bitrates above 10000 are interpreted as bps and normalized to kbps.
  EXPECT_EQ((*stations)[0].bitrate, 128);
  EXPECT_EQ((*stations)[0].click_count, 4521);
  EXPECT_EQ((*stations)[1].bitrate, 320);
  EXPECT_EQ((*stations)[1].click_count, 0);
  EXPECT_EQ((*stations)[2].bitrate, 0);
  EXPECT_EQ((*stations)[2].click_count, 0);
}

PRADIO_TEST(json, catalog_round_trip_click_count) {
  Station st;
  st.id = "uuid-clicks";
  st.name = "Clicked Station";
  st.stream_url = "https://stream.example/clicks.mp3";
  st.homepage = "https://clicks.example";
  st.favicon_url = "";
  st.country = "Germany";
  st.country_code = "DE";
  st.language = "german";
  st.tags = {"jazz", "chill"};
  st.codec = "MP3";
  st.bitrate = 128;
  st.votes = 42;
  st.click_count = 9876;
  st.is_custom = false;

  const std::string encoded = json::serialize_catalog({st}, 1700000000456LL);
  const auto decoded = json::parse_catalog(encoded);
  EXPECT_TRUE(decoded.has_value());
  if (!decoded || decoded->size() != 1u) return;
  EXPECT_EQ((*decoded)[0].click_count, 9876);
  EXPECT_EQ((*decoded)[0], st);
}

PRADIO_TEST(json, catalog_round_trip) {
  std::vector<Station> input;
  Station first;
  first.id = "uuid-cat-1";
  first.name = "Ambient One";
  first.stream_url = "https://stream.example/one.mp3";
  first.homepage = "https://one.example";
  first.favicon_url = "https://one.example/icon.png";
  first.country = "Germany";
  first.country_code = "DE";
  first.language = "german,english";
  first.tags = {"ambient", "chill"};
  first.codec = "MP3";
  first.bitrate = 192;
  first.votes = 815;
  first.is_custom = false;

  Station second;
  second.id = "custom-1";
  second.name = "My Custom Station";
  second.stream_url = "https://custom.example/live.ogg";
  second.homepage = "https://custom.example";
  second.favicon_url = "";
  second.country = "Japan";
  second.country_code = "JP";
  second.language = "japanese";
  second.tags = {"synthwave"};
  second.codec = "OGG";
  second.bitrate = 128;
  second.votes = 12;
  second.is_custom = true;

  input.push_back(first);
  input.push_back(second);

  const std::string encoded = json::serialize_catalog(input, 1700000000123LL);
  const auto decoded = json::parse_catalog(encoded);
  EXPECT_TRUE(decoded.has_value());
  if (!decoded) return;
  EXPECT_EQ(decoded->size(), input.size());
  if (decoded->size() == input.size()) {
    EXPECT_EQ((*decoded)[0], input[0]);
    EXPECT_EQ((*decoded)[1], input[1]);
    EXPECT_EQ((*decoded)[0].country_code, "DE");
    EXPECT_EQ((*decoded)[1].country_code, "JP");
    EXPECT_EQ((*decoded)[0].tags.size(), 2u);
    EXPECT_EQ((*decoded)[0].votes, 815);
    EXPECT_EQ((*decoded)[0].bitrate, 192);
    EXPECT_EQ((*decoded)[0].codec, "MP3");
    EXPECT_EQ((*decoded)[0].language, "german,english");
    EXPECT_FALSE((*decoded)[0].is_custom);
    EXPECT_TRUE((*decoded)[1].is_custom);
  }

  // Empty catalog round-trip.
  const std::string empty_encoded = json::serialize_catalog({}, 0);
  const auto empty_decoded = json::parse_catalog(empty_encoded);
  EXPECT_TRUE(empty_decoded.has_value());
  if (empty_decoded) {
    EXPECT_TRUE(empty_decoded->empty());
  }

  // Invalid catalog JSON fails cleanly.
  EXPECT_FALSE(json::parse_catalog("{not valid json").has_value());
}


int main() { return pradio::tests::run(); }
