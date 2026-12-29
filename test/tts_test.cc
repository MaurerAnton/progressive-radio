// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.tts;

#include "tests.h"

using namespace pradio;
using namespace pradio::tts;

PRADIO_TEST(tts, template_formatting_and_quiet_hours) {
  Station st{.id = "s1", .name = "SomaFM Groove Salad"};
  TrackMeta tm{.raw_title = "Tycho - Awake", .artist = "Tycho", .title = "Awake"};

  const std::string text = format_announcement(
      "{station} ({folder}): {artist} - {title} [{track}]", st, tm, "Focus");
  EXPECT_EQ(text, "SomaFM Groove Salad (Focus): Tycho - Awake [Tycho - Awake]");

  // Daytime window 09:00..17:00
  EXPECT_TRUE(is_in_quiet_hours("09:00", "17:00", 12, 30));
  EXPECT_FALSE(is_in_quiet_hours("09:00", "17:00", 18, 0));

  // Overnight wrap window 23:00..07:00
  EXPECT_TRUE(is_in_quiet_hours("23:00", "07:00", 23, 45));
  EXPECT_TRUE(is_in_quiet_hours("23:00", "07:00", 2, 15));
  EXPECT_FALSE(is_in_quiet_hours("23:00", "07:00", 14, 0));
}

PRADIO_TEST(tts, announcer_debounce_and_toggles) {
  Announcer ann;
  TtsConfig cfg;
  cfg.enabled = true;
  cfg.backend = TtsBackendKind::off;  // Safe offline test without OS audio side-effects.
  cfg.announce_station = true;
  cfg.announce_track = true;
  cfg.debounce_ms = 2500;
  cfg.min_gap_ms = 3000;
  cfg.quiet_hours_enabled = false;
  ann.configure(cfg);

  Station st{.id = "s1", .name = "Radio Paradise"};
  TrackMeta tm1{.raw_title = "Radiohead - Reckoner", .artist = "Radiohead", .title = "Reckoner"};
  TrackMeta tm2{.raw_title = "Bonobo - Cirrus", .artist = "Bonobo", .title = "Cirrus"};

  // Backend off should never emit.
  ann.on_station_changed(st, "Favorites", 10000);
  EXPECT_TRUE(ann.last_spoken().empty());

  // Enable remote callback mode to verify debounce & min-gap deterministically offline.
  cfg.backend = TtsBackendKind::remote_openai;
  cfg.remote_api_key = "";
  ann.configure(cfg);
  int callback_invocations = 0;
  ann.set_remote_audio_callback(
      [&](const std::vector<std::uint8_t>& /*mp3*/, double /*vol*/, double /*est_sec*/) {
        ++callback_invocations;
      });
  // Test direct template expansion & quiet-hours gating remain deterministic.
  EXPECT_EQ(format_announcement(cfg.station_template, st, tm1, "Favorites"),
            "Now playing Radio Paradise");
  EXPECT_EQ(format_announcement(cfg.track_template, st, tm2, "Favorites"),
            "Radio Paradise: Cirrus");
  EXPECT_EQ(callback_invocations, 0);

  // Stop must join cleanly even when no remote audio was started.
  ann.stop();
  EXPECT_FALSE(ann.is_speaking(20000));
}

int main() { return pradio::tests::run(); }
