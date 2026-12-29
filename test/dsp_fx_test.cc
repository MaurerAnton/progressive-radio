// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.json;
import pradio.audio.fx;

#include "tests.h"

namespace {

using namespace pradio;
using namespace pradio::audio::fx;

constexpr std::int32_t kSampleRate = 48000;

[[nodiscard]] std::vector<float> make_stereo_sine(double freq_hz, double amp,
                                                  std::size_t frames,
                                                  double sr = 48000.0) {
  std::vector<float> pcm(frames * 2u, 0.0f);
  const double step = 2.0 * std::numbers::pi * freq_hz / sr;
  for (std::size_t i = 0; i < frames; ++i) {
    const float s = static_cast<float>(amp * std::sin(step * static_cast<double>(i)));
    pcm[i * 2u] = s;
    pcm[i * 2u + 1u] = s;
  }
  return pcm;
}

[[nodiscard]] double stereo_rms(std::span<const float> pcm, std::size_t skip_frames) {
  const std::size_t frames = pcm.size() / 2u;
  if (frames <= skip_frames) return 0.0;
  double sum_sq = 0.0;
  std::size_t count = 0;
  for (std::size_t f = skip_frames; f < frames; ++f) {
    const double l = static_cast<double>(pcm[f * 2u]);
    const double r = static_cast<double>(pcm[f * 2u + 1u]);
    sum_sq += 0.5 * (l * l + r * r);
    ++count;
  }
  return std::sqrt(sum_sq / static_cast<double>(count));
}

[[nodiscard]] double rms_ratio_db(double out_rms, double in_rms) {
  return 20.0 * std::log10(std::max(1e-12, out_rms) / std::max(1e-12, in_rms));
}

PRADIO_TEST(dsp_fx, flat_is_transparent) {
  AudioFxConfig cfg;
  cfg.eq_enabled = false;
  cfg.loudness_normalization = false;
  cfg.drc_mode = DrcMode::off;
  cfg.limiter_enabled = false;

  AudioFxProcessor proc;
  proc.configure(cfg, 0.0, kSampleRate);

  const auto orig = make_stereo_sine(1000.0, 0.35, 9600);
  auto buf = orig;
  proc.process_interleaved_stereo(buf);

  double max_err = 0.0;
  for (std::size_t i = 0; i < orig.size(); ++i) {
    max_err = std::max(max_err, std::fabs(static_cast<double>(buf[i]) - static_cast<double>(orig[i])));
  }
  EXPECT_LT(max_err, 1e-6);
  EXPECT_NEAR(proc.eq_response_db(1000.0), 0.0, 1e-6);
}

PRADIO_TEST(dsp_fx, all_five_eq_bands_match_analytical_and_empirical_gain) {
  // For low-shelf (60 Hz) measure passband at 25 Hz and transition at 60 Hz.
  // For peaking bands (230, 910, 3600 Hz) measure center frequency.
  // For high-shelf (14000 Hz) measure transition at 14000 Hz and shelf at 19500 Hz.
  const std::array<double, 5> probe_freqs = {25.0, 230.0, 910.0, 3600.0, 19500.0};

  for (std::size_t band = 0; band < 5u; ++band) {
    for (double target_db : {6.0, -6.0}) {
      AudioFxConfig cfg;
      cfg.eq_enabled = true;
      cfg.eq_preset = EqPreset::custom;
      cfg.eq_bands_db = {0.0, 0.0, 0.0, 0.0, 0.0};
      cfg.eq_bands_db[band] = target_db;
      cfg.loudness_normalization = false;
      cfg.drc_mode = DrcMode::off;
      cfg.limiter_enabled = false;

      AudioFxProcessor proc;
      proc.configure(cfg, 0.0, kSampleRate);

      const double freq = probe_freqs[band];
      const double expected_db = proc.eq_response_db(freq);

      if (band >= 1u && band <= 3u) {
        // Peaking filter hits exact target gain at center frequency.
        EXPECT_NEAR(expected_db, target_db, 0.15);
      } else {
        // Shelf filter hits ~half gain at corner frequency and near full gain inside shelf.
        const double corner_db = proc.eq_response_db(kEqBandFreqsHz[band]);
        EXPECT_NEAR(corner_db, target_db * 0.5, 0.5);
        if (target_db > 0.0) {
          EXPECT_GT(expected_db, 4.5);
        } else {
          EXPECT_LT(expected_db, -4.5);
        }
      }

      // Measure actual steady-state sine gain through the DF2T biquad chain.
      const std::size_t total_frames = 48000;  // 1.0 s for low-frequency settling
      const auto src = make_stereo_sine(freq, 0.2, total_frames);
      auto out = src;
      proc.process_interleaved_stereo(out);
      const double in_rms = stereo_rms(src, 24000);
      const double out_rms = stereo_rms(out, 24000);
      const double measured_db = rms_ratio_db(out_rms, in_rms);
      EXPECT_NEAR(measured_db, expected_db, 0.25);
    }
  }
}

PRADIO_TEST(dsp_fx, eq_presets_and_labels) {
  const std::array<EqPreset, 8> presets = {
      EqPreset::flat, EqPreset::bass_boost, EqPreset::vocal_radio, EqPreset::rock,
      EqPreset::jazz, EqPreset::classical,  EqPreset::electronic,  EqPreset::late_night,
  };
  for (EqPreset p : presets) {
    EXPECT_FALSE(preset_display_name(p).empty());
    const auto bands = preset_bands_db(p);
    for (double b : bands) {
      EXPECT_GE(b, -12.0);
      EXPECT_LE(b, 12.0);
    }
  }
  // Bass boost should boost 60 Hz more than 910 Hz.
  AudioFxConfig bass_cfg;
  bass_cfg.eq_enabled = true;
  bass_cfg.eq_preset = EqPreset::bass_boost;
  AudioFxProcessor proc;
  proc.configure(bass_cfg, 0.0, kSampleRate);
  EXPECT_GT(proc.eq_response_db(35.0), proc.eq_response_db(910.0) + 3.0);

  // Vocal/radio should lift 910 Hz above 35 Hz.
  AudioFxConfig vocal_cfg;
  vocal_cfg.eq_enabled = true;
  vocal_cfg.eq_preset = EqPreset::vocal_radio;
  proc.configure(vocal_cfg, 0.0, kSampleRate);
  EXPECT_GT(proc.eq_response_db(910.0), proc.eq_response_db(35.0) + 4.0);

  EXPECT_EQ(drc_display_name(DrcMode::off), "Off");
  EXPECT_EQ(drc_display_name(DrcMode::gentle), "Gentle");
  EXPECT_EQ(drc_display_name(DrcMode::night_strong), "Night Mode");
}

PRADIO_TEST(dsp_fx, per_station_gain_trim) {
  AudioFxConfig cfg;
  cfg.eq_enabled = false;
  cfg.loudness_normalization = false;
  cfg.drc_mode = DrcMode::off;
  cfg.limiter_enabled = false;

  AudioFxProcessor proc;
  proc.configure(cfg, 6.0, kSampleRate);
  proc.reset();

  const auto src = make_stereo_sine(1000.0, 0.15, 24000);
  auto boosted = src;
  proc.process_interleaved_stereo(boosted);
  EXPECT_NEAR(rms_ratio_db(stereo_rms(boosted, 4800), stereo_rms(src, 4800)), 6.0, 0.1);

  proc.configure(cfg, -6.0, kSampleRate);
  auto cut = src;
  proc.process_interleaved_stereo(cut);
  EXPECT_NEAR(rms_ratio_db(stereo_rms(cut, 12000), stereo_rms(src, 12000)), -6.0, 0.15);
}

PRADIO_TEST(dsp_fx, agc_normalizes_quiet_and_loud_and_gates_silence) {
  AudioFxConfig cfg;
  cfg.eq_enabled = false;
  cfg.loudness_normalization = true;
  cfg.drc_mode = DrcMode::off;
  cfg.limiter_enabled = false;

  // Quiet signal (-26 dBFS RMS -> amp ~ 0.0708) should be boosted toward -16 dBFS.
  {
    AudioFxProcessor proc;
    proc.configure(cfg, 0.0, kSampleRate);
    proc.reset();
    auto quiet = make_stereo_sine(440.0, 0.0708, 48000 * 6);
    proc.process_interleaved_stereo(quiet);
    EXPECT_GT(proc.current_agc_gain_db(), 8.0);
    const double out_rms_db = 20.0 * std::log10(stereo_rms(quiet, 48000 * 5));
    EXPECT_NEAR(out_rms_db, -16.0, 1.5);
  }

  // Loud signal (-6 dBFS RMS -> amp ~ 0.707) should be attenuated toward -16 dBFS.
  {
    AudioFxProcessor proc;
    proc.configure(cfg, 0.0, kSampleRate);
    proc.reset();
    auto loud = make_stereo_sine(440.0, 0.7071, 48000 * 4);
    proc.process_interleaved_stereo(loud);
    EXPECT_LT(proc.current_agc_gain_db(), -8.0);
    const double out_rms_db = 20.0 * std::log10(stereo_rms(loud, 48000 * 3));
    EXPECT_NEAR(out_rms_db, -16.0, 1.5);
  }

  // Near-silence (-60 dBFS) must be noise-gated so AGC does not amplify background hiss.
  {
    AudioFxProcessor proc;
    proc.configure(cfg, 0.0, kSampleRate);
    proc.reset();
    auto silence = make_stereo_sine(440.0, 0.001, 48000 * 3);
    proc.process_interleaved_stereo(silence);
    EXPECT_NEAR(proc.current_agc_gain_db(), 0.0, 0.25);
  }

  // Transition from normal audio (-16 dBFS) into a 3s silent pause must freeze
  // AGC gain instead of pumping background noise up by +10 dB.
  {
    AudioFxProcessor proc;
    proc.configure(cfg, 0.0, kSampleRate);
    proc.reset();
    auto normal = make_stereo_sine(440.0, 0.224, 48000 * 2);
    proc.process_interleaved_stereo(normal);
    const double gain_before_pause = proc.current_agc_gain_db();
    auto pause = make_stereo_sine(440.0, 0.001, 48000 * 3);
    proc.process_interleaved_stereo(pause);
    EXPECT_NEAR(proc.current_agc_gain_db(), gain_before_pause, 1.0);
  }
}

PRADIO_TEST(dsp_fx, drc_reduces_dynamic_range_and_night_mode_compresses_stronger) {
  AudioFxConfig gentle_cfg;
  gentle_cfg.eq_enabled = false;
  gentle_cfg.loudness_normalization = false;
  gentle_cfg.drc_mode = DrcMode::gentle;
  gentle_cfg.limiter_enabled = false;

  AudioFxConfig night_cfg = gentle_cfg;
  night_cfg.drc_mode = DrcMode::night_strong;

  AudioFxProcessor gentle;
  gentle.configure(gentle_cfg, 0.0, kSampleRate);
  gentle.reset();

  AudioFxProcessor night;
  night.configure(night_cfg, 0.0, kSampleRate);
  night.reset();

  const auto loud = make_stereo_sine(1000.0, 0.65, 24000);
  const auto quiet = make_stereo_sine(1000.0, 0.05, 24000);
  const double raw_spread_db =
      rms_ratio_db(stereo_rms(loud, 4800), stereo_rms(quiet, 4800));

  auto g_loud = loud;
  auto g_quiet = quiet;
  gentle.process_interleaved_stereo(g_loud);
  const double gentle_red = gentle.current_drc_reduction_db();
  gentle.reset();
  gentle.process_interleaved_stereo(g_quiet);
  const double gentle_spread_db =
      rms_ratio_db(stereo_rms(g_loud, 4800), stereo_rms(g_quiet, 4800));

  auto n_loud = loud;
  auto n_quiet = quiet;
  night.process_interleaved_stereo(n_loud);
  const double night_red = night.current_drc_reduction_db();
  night.reset();
  night.process_interleaved_stereo(n_quiet);
  const double night_spread_db =
      rms_ratio_db(stereo_rms(n_loud, 4800), stereo_rms(n_quiet, 4800));

  EXPECT_GT(gentle_red, 4.0);
  EXPECT_GT(night_red, gentle_red + 6.0);
  EXPECT_LT(gentle_spread_db, raw_spread_db - 4.0);
  EXPECT_LT(night_spread_db, gentle_spread_db - 4.0);
}

PRADIO_TEST(dsp_fx, peak_limiter_enforces_ceiling_and_sanitizes_non_finite) {
  AudioFxConfig cfg;
  cfg.eq_enabled = false;
  cfg.loudness_normalization = false;
  cfg.drc_mode = DrcMode::off;
  cfg.limiter_enabled = true;

  AudioFxProcessor proc;
  proc.configure(cfg, 0.0, kSampleRate);
  proc.reset();

  std::vector<float> buf = {
      0.25f, -0.25f,
      10.0f, -15.0f,
      1000.0f, -1000.0f,
      std::numeric_limits<float>::quiet_NaN(),
      std::numeric_limits<float>::infinity(),
      -std::numeric_limits<float>::infinity(),
      0.50f,
  };
  proc.process_interleaved_stereo(buf);

  // Quiet samples below -1.5 dBFS knee pass untouched.
  EXPECT_NEAR(buf[0], 0.25, 1e-5);
  EXPECT_NEAR(buf[1], -0.25, 1e-5);
  EXPECT_NEAR(buf[9], 0.50, 1e-5);

  // Extreme spikes stay strictly within ceiling and preserve sign.
  EXPECT_GT(buf[2], 0.90f);
  EXPECT_LE(buf[2], kLimiterCeiling + 1e-5f);
  EXPECT_LT(buf[3], -0.90f);
  EXPECT_GE(buf[3], -(kLimiterCeiling + 1e-5f));
  EXPECT_LE(std::fabs(buf[4]), kLimiterCeiling + 1e-5f);
  EXPECT_LE(std::fabs(buf[5]), kLimiterCeiling + 1e-5f);

  // Non-finite samples are sanitized to finite zero.
  EXPECT_TRUE(std::isfinite(buf[6]));
  EXPECT_TRUE(std::isfinite(buf[7]));
  EXPECT_TRUE(std::isfinite(buf[8]));
  EXPECT_NEAR(buf[6], 0.0, 1e-6);
  EXPECT_NEAR(buf[7], 0.0, 1e-6);
  EXPECT_NEAR(buf[8], 0.0, 1e-6);
}

PRADIO_TEST(dsp_fx, json_round_trip_and_clamping) {
  AppSettings s;
  s.audio.fx.eq_enabled = true;
  s.audio.fx.eq_preset = EqPreset::custom;
  s.audio.fx.eq_bands_db = {-12.0, -3.5, 0.0, 4.5, 12.0};
  s.audio.fx.loudness_normalization = true;
  s.audio.fx.drc_mode = DrcMode::night_strong;
  s.audio.fx.limiter_enabled = false;
  s.audio.fx.station_gain_db["st-jazz"] = 4.5;
  s.audio.fx.station_gain_db["st-rock"] = -6.0;

  const std::string encoded = json::serialize_settings(s);
  const auto parsed = json::parse_settings(encoded);
  EXPECT_TRUE(parsed.has_value());
  if (!parsed) return;

  EXPECT_TRUE(parsed->audio.fx.eq_enabled);
  EXPECT_EQ(parsed->audio.fx.eq_preset, EqPreset::custom);
  EXPECT_NEAR(parsed->audio.fx.eq_bands_db[0], -12.0, 1e-6);
  EXPECT_NEAR(parsed->audio.fx.eq_bands_db[1], -3.5, 1e-6);
  EXPECT_NEAR(parsed->audio.fx.eq_bands_db[2], 0.0, 1e-6);
  EXPECT_NEAR(parsed->audio.fx.eq_bands_db[3], 4.5, 1e-6);
  EXPECT_NEAR(parsed->audio.fx.eq_bands_db[4], 12.0, 1e-6);
  EXPECT_TRUE(parsed->audio.fx.loudness_normalization);
  EXPECT_EQ(parsed->audio.fx.drc_mode, DrcMode::night_strong);
  EXPECT_FALSE(parsed->audio.fx.limiter_enabled);
  EXPECT_EQ(parsed->audio.fx.station_gain_db.size(), 2u);
  EXPECT_NEAR(parsed->audio.fx.station_gain_db.at("st-jazz"), 4.5, 1e-6);
  EXPECT_NEAR(parsed->audio.fx.station_gain_db.at("st-rock"), -6.0, 1e-6);

  // Out-of-range values in JSON must clamp safely to [-12, +12] dB.
  const std::string extreme = R"({
    "audio": {
      "fx": {
        "eq_enabled": true,
        "eq_preset": "custom",
        "eq_bands_db": [-50.0, 99.0, 1.5, -2.5, 25.0],
        "station_gain_db": { "loud": -99.0, "quiet": 88.0 }
      }
    }
  })";
  const auto clamped = json::parse_settings(extreme);
  EXPECT_TRUE(clamped.has_value());
  if (clamped) {
    EXPECT_NEAR(clamped->audio.fx.eq_bands_db[0], -12.0, 1e-6);
    EXPECT_NEAR(clamped->audio.fx.eq_bands_db[1], 12.0, 1e-6);
    EXPECT_NEAR(clamped->audio.fx.eq_bands_db[4], 12.0, 1e-6);
    EXPECT_NEAR(clamped->audio.fx.station_gain_db.at("loud"), -12.0, 1e-6);
    EXPECT_NEAR(clamped->audio.fx.station_gain_db.at("quiet"), 12.0, 1e-6);
  }

  // Backward compatibility when legacy settings.json has no "fx" block.
  const auto legacy = json::parse_settings(R"({"audio": {"volume": 0.7}})");
  EXPECT_TRUE(legacy.has_value());
  if (legacy) {
    EXPECT_FALSE(legacy->audio.fx.eq_enabled);
    EXPECT_EQ(legacy->audio.fx.eq_preset, EqPreset::flat);
    EXPECT_FALSE(legacy->audio.fx.loudness_normalization);
    EXPECT_EQ(legacy->audio.fx.drc_mode, DrcMode::off);
    EXPECT_TRUE(legacy->audio.fx.limiter_enabled);
    EXPECT_TRUE(legacy->audio.fx.station_gain_db.empty());
  }
}

}  // namespace

int main() { return pradio::tests::run(); }
