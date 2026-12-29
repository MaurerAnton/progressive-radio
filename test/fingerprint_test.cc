// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.dsp;
import pradio.fingerprint;

#include "tests.h"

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

PRADIO_TEST(fingerprint, concurrent_readers_and_writer_thread_safety) {
  FingerprintVault vault;
  vault.set_max_blocks(16);
  const std::vector<std::string> kws = {"commercial", "advertisement"};

  std::vector<AnalysisWindow> windows;
  for (int i = 0; i < 6; ++i) {
    windows.push_back(make_synth_window(260.0f + static_cast<float>(i) * 75.0f,
                                        0.8f + static_cast<float>(i) * 0.3f));
  }

  std::atomic<bool> stop{false};
  std::atomic<int> read_evals{0};
  const auto snap_path = std::filesystem::temp_directory_path() / "pradio_fp_mt_test.bin";
  std::error_code ec;
  std::filesystem::remove(snap_path, ec);

  std::vector<std::jthread> readers;
  for (int t = 0; t < 4; ++t) {
    readers.emplace_back([&, t]() {
      int iter = 0;
      while (!stop.load(std::memory_order_relaxed)) {
        const auto& w = windows[static_cast<std::size_t>((t + iter) % windows.size())];
        const auto res = vault.evaluate(w, "Artist - Title", kws);
        (void)res.novelty_score;
        (void)vault.block_count();
        (void)vault.landmark_count();
        read_evals.fetch_add(1, std::memory_order_relaxed);
        ++iter;
      }
    });
  }

  for (int i = 0; i < 60; ++i) {
    const auto& w = windows[static_cast<std::size_t>(i % windows.size())];
    (void)vault.record(w, "st-" + std::to_string(i % 4), "Track " + std::to_string(i), false);
    if (i % 15 == 0) {
      vault.record_title("st-t", "Title " + std::to_string(i));
      vault.set_max_blocks(12 + static_cast<std::size_t>(i % 5));
      (void)vault.save_binary(snap_path);
    }
  }

  stop.store(true, std::memory_order_relaxed);
  readers.clear();
  std::filesystem::remove(snap_path, ec);

  EXPECT_GT(read_evals.load(), 0);
  EXPECT_GT(vault.block_count(), 0u);
}

int main() { return pradio::tests::run(); }
