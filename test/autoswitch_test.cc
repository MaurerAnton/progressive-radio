// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.autoswitch;

import std;
import pradio.core;
import pradio.autoswitch;

using namespace pradio;
using namespace pradio::autoswitch;

PRADIO_TEST(autoswitch, respects_gates_and_pin_lock) {
  AutoSwitchPolicy policy;
  UniquenessConfig cfg;
  cfg.mode = UniquenessMode::hybrid;
  cfg.auto_switch_enabled = true;
  cfg.min_listen_sec = 20;
  cfg.switch_cooldown_sec = 60;
  cfg.confirm_checks = 2;
  cfg.novelty_threshold = 0.65;
  cfg.hysteresis_margin = 0.10;

  const std::vector<ProbeResult> cands = {
      ProbeResult{.station_id = "st-b", .station_name = "Beta FM", .novelty_score = 0.92, .reachable = true},
      ProbeResult{.station_id = "st-c", .station_name = "Dead FM", .novelty_score = 0.99, .reachable = false},
  };
  UniquenessDecision repeat_dec{
      .is_unique = false,
      .confidence = 0.72,
      .content_type = ContentType::repeat,
      .reason = "Repeated track",
      .source = "algorithmic",
  };

  policy.on_station_started("st-a", true, 10000);

  // Too early (min_listen_sec = 20s).
  const auto early = policy.evaluate(cfg, "st-a", "Track 1", repeat_dec, cands, 20000);
  EXPECT_FALSE(early.should_switch);

  // Pin lock blocks switch even after min_listen_sec.
  policy.pin_current_track("st-a", "track 1", 25000, 600000);
  EXPECT_TRUE(policy.is_track_pinned("st-a", "track 1", 35000));
  const auto pinned = policy.evaluate(cfg, "st-a", "Track 1", repeat_dec, cands, 40000);
  EXPECT_FALSE(pinned.should_switch);
  policy.unpin_track();

  // First non-unique check increments confirmation counter (confirm_checks = 2).
  const auto first_check = policy.evaluate(cfg, "st-a", "Track 1", repeat_dec, cands, 45000);
  EXPECT_FALSE(first_check.should_switch);

  // Second non-unique check switches to reachable st-b (ignoring unreachable st-c).
  const auto second_check = policy.evaluate(cfg, "st-a", "Track 1", repeat_dec, cands, 50000);
  EXPECT_TRUE(second_check.should_switch);
  EXPECT_TRUE(second_check.target_station_id.has_value());
  if (second_check.target_station_id) {
    EXPECT_EQ(*second_check.target_station_id, "st-b");
  }
}

PRADIO_TEST(autoswitch, high_confidence_ad_and_anti_flip_flop_ban) {
  AutoSwitchPolicy policy;
  UniquenessConfig cfg;
  cfg.mode = UniquenessMode::hybrid;
  cfg.auto_switch_enabled = true;
  cfg.min_listen_sec = 10;
  cfg.switch_cooldown_sec = 30;
  cfg.recent_ban_sec = 300;
  cfg.confirm_checks = 3;
  cfg.novelty_threshold = 0.65;
  cfg.hysteresis_margin = 0.05;

  policy.on_station_started("st-a", true, 1000);
  const std::vector<ProbeResult> cands_ab = {
      ProbeResult{.station_id = "st-b", .station_name = "Beta", .novelty_score = 0.85, .reachable = true},
      ProbeResult{.station_id = "st-c", .station_name = "Gamma", .novelty_score = 0.80, .reachable = true},
  };

  // High-confidence explicit ad with LLM recommendation switches immediately.
  UniquenessDecision ad_dec{
      .is_unique = false,
      .confidence = 0.92,
      .content_type = ContentType::ad,
      .reason = "Ad break",
      .recommended_station_id = std::string{"st-c"},
      .source = "llm",
  };
  const auto sw = policy.evaluate(cfg, "st-a", "Commercial", ad_dec, cands_ab, 20000);
  EXPECT_TRUE(sw.should_switch);
  EXPECT_TRUE(sw.target_station_id.has_value());
  if (sw.target_station_id) {
    EXPECT_EQ(*sw.target_station_id, "st-c");
  }

  // Record switch from st-a -> st-c: st-a is now banned for 300s!
  policy.record_switch("st-a", "st-c", 20000);
  const std::vector<ProbeResult> cands_back = {
      ProbeResult{.station_id = "st-a", .station_name = "Alpha", .novelty_score = 0.99, .reachable = true},
      ProbeResult{.station_id = "st-b", .station_name = "Beta", .novelty_score = 0.82, .reachable = true},
  };
  UniquenessDecision ad_dec2 = ad_dec;
  ad_dec2.recommended_station_id = std::nullopt;
  const auto sw2 = policy.evaluate(cfg, "st-c", "Ad", ad_dec2, cands_back, 70000);
  EXPECT_TRUE(sw2.should_switch);
  EXPECT_TRUE(sw2.target_station_id.has_value());
  if (sw2.target_station_id) {
    EXPECT_EQ(*sw2.target_station_id, "st-b");
  }
}

int main() { return pradio::tests::run(); }
