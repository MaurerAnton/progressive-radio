// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.fingerprint;

import std;
import pradio.core;
import pradio.dsp;
import pradio.fingerprint;

using namespace pradio;
using namespace pradio::dsp;
using namespace pradio::fingerprint;

static AnalysisWindow make_synth_window(float seed_freq, float mod_rate, float gain = 1.0f) {
  constexpr int sr = 8000;
  constexpr std::size_t n = sr * 6;
  std::vector<float> pcm(n);
  constexpr float two_pi = 2.0f * std::numbers::pi_v<float>;
  for (std::size_t i = 0; i < n; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(sr);
    const float f1 = seed_freq + 140.0f * std::sin(two_pi * mod_rate * t);
    const float f2 = seed_freq * 2.13f + 220.0f * std::cos(two_pi * (mod_rate * 1.7f) * t);
    const float f3 = 2100.0f + 400.0f * std::sin(two_pi * (mod_rate * 2.3f) * t);
    pcm[i] = gain * (0.30f * std::sin(two_pi * f1 * t) +
                     0.25f * std::sin(two_pi * f2 * t) +
                     0.20f * std::sin(two_pi * f3 * t));
  }
  AcousticAnalyzer an;
  an.push_pcm(pcm, sr, 1);
  return an.take_window(false);
}

PRADIO_TEST(fingerprint, title_normalization_similarity_and_ads) {
  EXPECT_EQ(normalize_track_title("Daft Punk - Get Lucky (Radio Edit) [Live]"),
            "daft punk get lucky");
  EXPECT_NEAR(title_similarity("Daft Punk - Get Lucky", "daft punk - get lucky (Remastered)"), 1.0, 1e-6);
  EXPECT_LT(title_similarity("Miles Davis - So What", "Aphex Twin - Windowlicker"), 0.4);

  const std::vector<std::string> kws = {"advertisement", "commercial", "sponsor"};
  EXPECT_TRUE(matches_ad_keywords("Special Sponsor Message", kws));
  EXPECT_FALSE(matches_ad_keywords("Pink Floyd - Time", kws));
}

PRADIO_TEST(fingerprint, novelty_repeat_persistence_and_lru) {
  FingerprintVault vault;
  vault.set_max_blocks(3);
  const std::vector<std::string> kws = {"commercial", "advertisement"};

  const AnalysisWindow song_a = make_synth_window(320.0f, 0.9f, 1.0f);
  const AnalysisWindow song_a_quieter = make_synth_window(320.0f, 0.9f, 0.55f);
  const AnalysisWindow song_b = make_synth_window(610.0f, 2.4f, 1.0f);

  const MatchResult first_eval = vault.evaluate(song_a, "Artist A - Track One", kws);
  EXPECT_GT(first_eval.novelty_score, 0.75);

  (void)vault.record(song_a, "st-a", "Artist A - Track One", false);
  EXPECT_EQ(vault.block_count(), 1u);

  const MatchResult repeat_eval = vault.evaluate(song_a_quieter, "", kws);
  EXPECT_LT(repeat_eval.novelty_score, 0.45);
  EXPECT_GT(repeat_eval.hamming_similarity_max, 0.70);

  const MatchResult novel_b = vault.evaluate(song_b, "Artist B - Fresh Tune", kws);
  EXPECT_GT(novel_b.novelty_score, 0.60);

  const auto bin_path = std::filesystem::temp_directory_path() / "pradio_fp_vault_test.bin";
  std::error_code ec;
  std::filesystem::remove(bin_path, ec);
  EXPECT_TRUE(vault.save_binary(bin_path).has_value());

  FingerprintVault reloaded;
  EXPECT_TRUE(reloaded.load_binary(bin_path).has_value());
  EXPECT_EQ(reloaded.block_count(), 1u);
  const MatchResult repeat_after_reload = reloaded.evaluate(song_a_quieter, "", kws);
  EXPECT_LT(repeat_after_reload.novelty_score, 0.45);
  std::filesystem::remove(bin_path, ec);

  // Verify LRU eviction cap (max_blocks = 3).
  (void)vault.record(song_b, "st-b", "Track B");
  (void)vault.record(make_synth_window(450.0f, 1.5f), "st-c", "Track C");
  (void)vault.record(make_synth_window(520.0f, 3.1f), "st-d", "Track D");
  EXPECT_EQ(vault.block_count(), 3u);
}

int main() { return pradio::tests::run(); }
