// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.dsp;

import std;
import pradio.core;
import pradio.dsp;

using namespace pradio;
using namespace pradio::dsp;

PRADIO_TEST(dsp, radix2_fft_sine_peak) {
  std::array<std::complex<float>, kFftSize> buf{};
  constexpr std::size_t target_bin = 64;
  constexpr float two_pi = 2.0f * std::numbers::pi_v<float>;
  for (std::size_t n = 0; n < kFftSize; ++n) {
    const float angle = two_pi * static_cast<float>(target_bin * n) / static_cast<float>(kFftSize);
    buf[n] = std::complex<float>(std::cos(angle), 0.0f);
  }
  radix2_fft(buf);
  std::size_t peak_bin = 0;
  float peak_mag = -1.0f;
  for (std::size_t k = 0; k < kFftSize / 2; ++k) {
    const float m = std::abs(buf[k]);
    if (m > peak_mag) {
      peak_mag = m;
      peak_bin = k;
    }
  }
  EXPECT_EQ(peak_bin, target_bin);
  EXPECT_GT(peak_mag, 400.0f);
}

PRADIO_TEST(dsp, analyzer_silence_vs_rich_audio_and_determinism) {
  AcousticAnalyzer silent_an;
  std::vector<float> zeros(44100 * 6 * 2, 0.0f);
  silent_an.push_pcm(zeros, 44100, 2);
  EXPECT_TRUE(silent_an.has_window());
  const auto swin = silent_an.take_window(false);
  EXPECT_LT(swin.features.rms_db, -50.0);
  EXPECT_GT(swin.features.silence_ratio, 0.9);

  auto make_signal = [](int sr) {
    const std::size_t samples = static_cast<std::size_t>(sr) * 6u;
    std::vector<float> pcm(samples);
    constexpr float two_pi = 2.0f * std::numbers::pi_v<float>;
    for (std::size_t i = 0; i < samples; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(sr);
      const float f1 = 280.0f + 180.0f * std::sin(two_pi * 0.7f * t);
      const float f2 = 940.0f + 260.0f * std::cos(two_pi * 1.3f * t);
      const float f3 = 1850.0f + 300.0f * std::sin(two_pi * 2.1f * t);
      pcm[i] = 0.25f * std::sin(two_pi * f1 * t) +
               0.25f * std::sin(two_pi * f2 * t) +
               0.20f * std::sin(two_pi * f3 * t);
    }
    return pcm;
  };

  const auto pcm = make_signal(48000);
  AcousticAnalyzer an1;
  AcousticAnalyzer an2;
  an1.push_pcm(pcm, 48000, 1);
  an2.push_pcm(pcm, 48000, 1);
  EXPECT_TRUE(an1.has_window());
  EXPECT_TRUE(an2.has_window());
  const auto w1 = an1.take_window(false);
  const auto w2 = an2.take_window(false);
  EXPECT_GT(w1.features.rms_db, -20.0);
  EXPECT_EQ(w1.sub_fps.size(), w2.sub_fps.size());
  EXPECT_FALSE(w1.sub_fps.empty());
  EXPECT_EQ(w1.sub_fps, w2.sub_fps);
  EXPECT_FALSE(w1.landmarks.empty());
}

int main() { return pradio::tests::run(); }
