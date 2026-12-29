// SPDX-License-Identifier: AGPL-3.0-only
// pradio.audio.fx -- Real-time 5-band biquad EQ, per-station gain,
// AGC loudness normalization, dynamic range compression (DRC / Night Mode),
// and soft-knee peak limiter operating on 48 kHz interleaved stereo PCM.
export module pradio.audio.fx;

import std;
import pradio.core;

export namespace pradio::audio::fx {

inline constexpr std::array<double, 5> kEqBandFreqsHz = {
    60.0, 230.0, 910.0, 3600.0, 14000.0,
};

inline constexpr std::array<std::string_view, 5> kEqBandLabels = {
    "60 Hz", "230 Hz", "910 Hz", "3.6 kHz", "14 kHz",
};

inline constexpr float kLimiterCeiling = 0.99f;

[[nodiscard]] constexpr std::array<double, 5> preset_bands_db(EqPreset preset) noexcept {
  switch (preset) {
    case EqPreset::flat:        return { 0.0,  0.0,  0.0,  0.0,  0.0};
    case EqPreset::bass_boost:  return { 5.5,  3.0,  0.0, -0.5,  1.0};
    case EqPreset::vocal_radio: return {-2.5,  1.5,  4.0,  3.0, -1.0};
    case EqPreset::rock:        return { 4.0,  1.5, -1.0,  2.5,  3.5};
    case EqPreset::jazz:        return { 2.5,  1.0,  1.5,  2.0,  1.5};
    case EqPreset::classical:   return { 2.0,  0.0,  0.0,  1.5,  3.0};
    case EqPreset::electronic:  return { 5.0,  2.0, -1.5,  2.5,  4.5};
    case EqPreset::late_night:  return {-3.5,  1.0,  2.5,  1.5, -3.0};
    case EqPreset::custom:      return { 0.0,  0.0,  0.0,  0.0,  0.0};
  }
  return {0.0, 0.0, 0.0, 0.0, 0.0};
}

[[nodiscard]] constexpr std::string_view preset_display_name(EqPreset preset) noexcept {
  switch (preset) {
    case EqPreset::flat:        return "Flat";
    case EqPreset::bass_boost:  return "Bass Boost";
    case EqPreset::vocal_radio: return "Vocal / Radio";
    case EqPreset::rock:        return "Rock";
    case EqPreset::jazz:        return "Jazz";
    case EqPreset::classical:   return "Classical";
    case EqPreset::electronic:  return "Electronic";
    case EqPreset::late_night:  return "Late Night";
    case EqPreset::custom:      return "Custom";
  }
  return "Flat";
}

[[nodiscard]] constexpr std::string_view drc_display_name(DrcMode mode) noexcept {
  switch (mode) {
    case DrcMode::off:          return "Off";
    case DrcMode::gentle:       return "Gentle";
    case DrcMode::night_strong: return "Night Mode";
  }
  return "Off";
}

// Double-precision stereo Direct Form II Transposed biquad filter (RBJ cookbook).
class StereoBiquad {
 public:
  void set_identity() noexcept {
    b0_ = 1.0;
    b1_ = 0.0;
    b2_ = 0.0;
    a1_ = 0.0;
    a2_ = 0.0;
    bypass_ = true;
  }

  void configure_low_shelf(double freq_hz, double sample_rate, double gain_db,
                           double slope = 1.0) noexcept {
    const double clamped_db = std::clamp(gain_db, -12.0, 12.0);
    if (std::fabs(clamped_db) < 1e-4 || sample_rate <= 0.0) {
      set_identity();
      return;
    }
    const double fc = std::clamp(freq_hz, 20.0, sample_rate * 0.45);
    const double A = std::pow(10.0, clamped_db / 40.0);
    const double w0 = 2.0 * std::numbers::pi * fc / sample_rate;
    const double cos_w0 = std::cos(w0);
    const double sin_w0 = std::sin(w0);
    const double s = std::clamp(slope, 0.25, 2.0);
    const double alpha =
        (sin_w0 * 0.5) * std::sqrt(std::max(0.0, (A + 1.0 / A) * (1.0 / s - 1.0) + 2.0));
    const double two_sqrt_a_alpha = 2.0 * std::sqrt(A) * alpha;

    const double b0 = A * ((A + 1.0) - (A - 1.0) * cos_w0 + two_sqrt_a_alpha);
    const double b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cos_w0);
    const double b2 = A * ((A + 1.0) - (A - 1.0) * cos_w0 - two_sqrt_a_alpha);
    const double a0 = (A + 1.0) + (A - 1.0) * cos_w0 + two_sqrt_a_alpha;
    const double a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cos_w0);
    const double a2 = (A + 1.0) + (A - 1.0) * cos_w0 - two_sqrt_a_alpha;
    set_coeffs(b0, b1, b2, a0, a1, a2);
  }

  void configure_peaking(double freq_hz, double sample_rate, double gain_db,
                         double q = 1.1) noexcept {
    const double clamped_db = std::clamp(gain_db, -12.0, 12.0);
    if (std::fabs(clamped_db) < 1e-4 || sample_rate <= 0.0) {
      set_identity();
      return;
    }
    const double fc = std::clamp(freq_hz, 20.0, sample_rate * 0.45);
    const double A = std::pow(10.0, clamped_db / 40.0);
    const double w0 = 2.0 * std::numbers::pi * fc / sample_rate;
    const double cos_w0 = std::cos(w0);
    const double sin_w0 = std::sin(w0);
    const double alpha = sin_w0 / (2.0 * std::max(0.25, q));

    const double b0 = 1.0 + alpha * A;
    const double b1 = -2.0 * cos_w0;
    const double b2 = 1.0 - alpha * A;
    const double a0 = 1.0 + alpha / A;
    const double a1 = -2.0 * cos_w0;
    const double a2 = 1.0 - alpha / A;
    set_coeffs(b0, b1, b2, a0, a1, a2);
  }

  void configure_high_shelf(double freq_hz, double sample_rate, double gain_db,
                            double slope = 1.0) noexcept {
    const double clamped_db = std::clamp(gain_db, -12.0, 12.0);
    if (std::fabs(clamped_db) < 1e-4 || sample_rate <= 0.0) {
      set_identity();
      return;
    }
    const double fc = std::clamp(freq_hz, 20.0, sample_rate * 0.45);
    const double A = std::pow(10.0, clamped_db / 40.0);
    const double w0 = 2.0 * std::numbers::pi * fc / sample_rate;
    const double cos_w0 = std::cos(w0);
    const double sin_w0 = std::sin(w0);
    const double s = std::clamp(slope, 0.25, 2.0);
    const double alpha =
        (sin_w0 * 0.5) * std::sqrt(std::max(0.0, (A + 1.0 / A) * (1.0 / s - 1.0) + 2.0));
    const double two_sqrt_a_alpha = 2.0 * std::sqrt(A) * alpha;

    const double b0 = A * ((A + 1.0) + (A - 1.0) * cos_w0 + two_sqrt_a_alpha);
    const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cos_w0);
    const double b2 = A * ((A + 1.0) + (A - 1.0) * cos_w0 - two_sqrt_a_alpha);
    const double a0 = (A + 1.0) - (A - 1.0) * cos_w0 + two_sqrt_a_alpha;
    const double a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cos_w0);
    const double a2 = (A + 1.0) - (A - 1.0) * cos_w0 - two_sqrt_a_alpha;
    set_coeffs(b0, b1, b2, a0, a1, a2);
  }

  void reset() noexcept {
    z1_ = {0.0, 0.0};
    z2_ = {0.0, 0.0};
  }

  [[nodiscard]] bool is_bypass() const noexcept { return bypass_; }

  inline void process_frame(double& left, double& right) noexcept {
    if (bypass_) return;
    const double yl = b0_ * left + z1_[0];
    z1_[0] = b1_ * left - a1_ * yl + z2_[0];
    z2_[0] = b2_ * left - a2_ * yl;
    left = yl;

    const double yr = b0_ * right + z1_[1];
    z1_[1] = b1_ * right - a1_ * yr + z2_[1];
    z2_[1] = b2_ * right - a2_ * yr;
    right = yr;
  }

  // Exact analytical transfer-function magnitude |H(e^{jw})| in dB.
  [[nodiscard]] double magnitude_db(double freq_hz, double sample_rate) const noexcept {
    if (bypass_ || sample_rate <= 0.0) return 0.0;
    const double w = 2.0 * std::numbers::pi * freq_hz / sample_rate;
    const double c1 = std::cos(w);
    const double s1 = std::sin(w);
    const double c2 = std::cos(2.0 * w);
    const double s2 = std::sin(2.0 * w);
    const double num_re = b0_ + b1_ * c1 + b2_ * c2;
    const double num_im = -b1_ * s1 - b2_ * s2;
    const double den_re = 1.0 + a1_ * c1 + a2_ * c2;
    const double den_im = -a1_ * s1 - a2_ * s2;
    const double mag2 = (num_re * num_re + num_im * num_im) /
                        std::max(1e-24, den_re * den_re + den_im * den_im);
    return 10.0 * std::log10(std::max(1e-24, mag2));
  }

 private:
  void set_coeffs(double b0, double b1, double b2,
                  double a0, double a1, double a2) noexcept {
    if (std::fabs(a0) < 1e-12) {
      set_identity();
      return;
    }
    const double inv = 1.0 / a0;
    b0_ = b0 * inv;
    b1_ = b1 * inv;
    b2_ = b2 * inv;
    a1_ = a1 * inv;
    a2_ = a2 * inv;
    bypass_ = false;
  }

  double b0_ = 1.0;
  double b1_ = 0.0;
  double b2_ = 0.0;
  double a1_ = 0.0;
  double a2_ = 0.0;
  bool bypass_ = true;
  std::array<double, 2> z1_{0.0, 0.0};
  std::array<double, 2> z2_{0.0, 0.0};
};

// Thread-safe real-time stereo DSP processor.
// Signal flow: Per-Station Gain -> 5-Band EQ -> AGC Loudness Norm -> DRC -> Soft-Knee Peak Limiter.
class AudioFxProcessor {
 public:
  AudioFxProcessor() { update_filters_locked(); }

  void configure(const AudioFxConfig& cfg, double station_gain_db = 0.0,
                 std::int32_t sample_rate = 48000) {
    std::lock_guard<std::mutex> lock(mu_);
    const std::int32_t next_sr = std::clamp<std::int32_t>(sample_rate, 8000, 192000);
    const bool rate_changed = (next_sr != sample_rate_);
    sample_rate_ = next_sr;
    cfg_ = cfg;
    for (double& b : cfg_.eq_bands_db) {
      b = std::isfinite(b) ? std::clamp(b, -12.0, 12.0) : 0.0;
    }
    const double clamped_gain =
        std::isfinite(station_gain_db) ? std::clamp(station_gain_db, -12.0, 12.0) : 0.0;
    target_station_gain_ = std::pow(10.0, clamped_gain / 20.0);
    if (rate_changed) {
      reset_state_locked();
    }
    update_filters_locked();
  }

  void reset() {
    std::lock_guard<std::mutex> lock(mu_);
    reset_state_locked();
  }

  void process_interleaved_stereo(std::span<float> interleaved) {
    if (interleaved.size() < 2u) return;
    std::lock_guard<std::mutex> lock(mu_);

    const std::size_t frames = interleaved.size() / 2u;
    const double sr = static_cast<double>(sample_rate_);

    // 20 ms smoothing coefficient for per-station gain changes.
    const double gain_alpha = 1.0 - std::exp(-1.0 / std::max(1.0, 0.020 * sr));

    // AGC constants: fast 15 ms gate prevents noise pumping during silence;
    // slower 300 ms RMS envelope targets -16 dBFS (attack 150 ms, release 1200 ms).
    const double agc_gate_alpha = 1.0 - std::exp(-1.0 / std::max(1.0, 0.015 * sr));
    const double agc_rms_alpha = 1.0 - std::exp(-1.0 / std::max(1.0, 0.300 * sr));
    const double agc_att_alpha = 1.0 - std::exp(-1.0 / std::max(1.0, 0.150 * sr));
    const double agc_rel_alpha = 1.0 - std::exp(-1.0 / std::max(1.0, 1.200 * sr));
    constexpr double kAgcTargetRms = 0.15848931924611134;  // 10^(-16/20)
    constexpr double kAgcGateRms = 0.003981071705534973;   // 10^(-48/20)
    constexpr double kAgcMinGain = 0.251188643150958;      // -12 dB
    constexpr double kAgcMaxGain = 3.9810717055349722;     // +12 dB

    // DRC parameters.
    double drc_thresh_db = -18.0;
    double drc_ratio = 2.5;
    double drc_knee_db = 6.0;
    double drc_makeup_lin = 1.0;
    double drc_att_alpha = 0.0;
    double drc_rel_alpha = 0.0;
    if (cfg_.drc_mode == DrcMode::gentle) {
      drc_thresh_db = -18.0;
      drc_ratio = 2.5;
      drc_knee_db = 6.0;
      drc_makeup_lin = std::pow(10.0, 2.5 / 20.0);
      drc_att_alpha = 1.0 - std::exp(-1.0 / std::max(1.0, 0.010 * sr));
      drc_rel_alpha = 1.0 - std::exp(-1.0 / std::max(1.0, 0.180 * sr));
    } else if (cfg_.drc_mode == DrcMode::night_strong) {
      drc_thresh_db = -26.0;
      drc_ratio = 6.0;
      drc_knee_db = 6.0;
      drc_makeup_lin = std::pow(10.0, 6.0 / 20.0);
      drc_att_alpha = 1.0 - std::exp(-1.0 / std::max(1.0, 0.005 * sr));
      drc_rel_alpha = 1.0 - std::exp(-1.0 / std::max(1.0, 0.250 * sr));
    }

    const bool do_eq = cfg_.eq_enabled && any_eq_active_;
    const bool do_agc = cfg_.loudness_normalization;
    const bool do_drc = (cfg_.drc_mode != DrcMode::off);
    const bool do_limiter = cfg_.limiter_enabled;

    for (std::size_t f = 0; f < frames; ++f) {
      float raw_l = interleaved[f * 2u];
      float raw_r = interleaved[f * 2u + 1u];
      double l = std::isfinite(raw_l) ? static_cast<double>(raw_l) : 0.0;
      double r = std::isfinite(raw_r) ? static_cast<double>(raw_r) : 0.0;

      // 1. Per-station gain trim (smoothed).
      current_station_gain_ += (target_station_gain_ - current_station_gain_) * gain_alpha;
      l *= current_station_gain_;
      r *= current_station_gain_;

      // 2. 5-band graphic EQ.
      if (do_eq) {
        for (auto& band : bands_) {
          band.process_frame(l, r);
        }
      }

      // 3. AGC loudness normalization with fast noise gate.
      if (do_agc) {
        const double power = 0.5 * (l * l + r * r);
        agc_gate_power_ += (power - agc_gate_power_) * agc_gate_alpha;
        const double gate_rms = std::sqrt(std::max(0.0, agc_gate_power_));
        if (gate_rms > kAgcGateRms) {
          if (!agc_primed_) {
            agc_power_env_ = agc_gate_power_;
            agc_primed_ = true;
          } else {
            agc_power_env_ += (power - agc_power_env_) * agc_rms_alpha;
          }
          const double rms = std::sqrt(std::max(1e-12, agc_power_env_));
          const double desired_gain =
              std::clamp(kAgcTargetRms / rms, kAgcMinGain, kAgcMaxGain);
          const double coeff = (desired_gain < agc_gain_) ? agc_att_alpha : agc_rel_alpha;
          agc_gain_ += (desired_gain - agc_gain_) * coeff;
        }
        l *= agc_gain_;
        r *= agc_gain_;
      } else {
        agc_gain_ = 1.0;
        agc_gate_power_ = 0.0;
        agc_primed_ = false;
      }

      // 4. DRC / Night Mode compressor.
      if (do_drc) {
        const double peak = std::max(std::fabs(l), std::fabs(r));
        const double env_coeff = (peak > drc_env_) ? drc_att_alpha : drc_rel_alpha;
        drc_env_ += (peak - drc_env_) * env_coeff;
        const double level_db = 20.0 * std::log10(std::max(1e-7, drc_env_));

        double gain_red_db = 0.0;
        const double half_knee = drc_knee_db * 0.5;
        const double over_db = level_db - drc_thresh_db;
        if (over_db <= -half_knee) {
          gain_red_db = 0.0;
        } else if (over_db < half_knee) {
          const double x = over_db + half_knee;
          gain_red_db = ((1.0 / drc_ratio) - 1.0) * (x * x) / (2.0 * drc_knee_db);
        } else {
          gain_red_db = ((1.0 / drc_ratio) - 1.0) * over_db;
        }
        last_drc_reduction_db_ = -gain_red_db;
        const double comp_gain = std::pow(10.0, gain_red_db / 20.0) * drc_makeup_lin;
        l *= comp_gain;
        r *= comp_gain;
      } else {
        last_drc_reduction_db_ = 0.0;
      }

      // 5. Soft-knee peak limiter (-1.5 dBFS knee, < 0.99 strict ceiling).
      if (do_limiter) {
        l = soft_limit_sample(l);
        r = soft_limit_sample(r);
      }

      interleaved[f * 2u] = std::isfinite(l) ? static_cast<float>(l) : 0.0f;
      interleaved[f * 2u + 1u] = std::isfinite(r) ? static_cast<float>(r) : 0.0f;
    }
  }

  [[nodiscard]] double current_agc_gain_db() const {
    std::lock_guard<std::mutex> lock(mu_);
    return 20.0 * std::log10(std::max(1e-6, agc_gain_));
  }

  [[nodiscard]] double current_drc_reduction_db() const {
    std::lock_guard<std::mutex> lock(mu_);
    return last_drc_reduction_db_;
  }

  [[nodiscard]] double eq_response_db(double freq_hz) const {
    std::lock_guard<std::mutex> lock(mu_);
    if (!cfg_.eq_enabled) return 0.0;
    double sum_db = 0.0;
    for (const auto& band : bands_) {
      sum_db += band.magnitude_db(freq_hz, static_cast<double>(sample_rate_));
    }
    return sum_db;
  }

 private:
  [[nodiscard]] static inline double soft_limit_sample(double x) noexcept {
    constexpr double kKnee = 0.841395141645195;   // -1.5 dBFS
    constexpr double kCeiling = static_cast<double>(kLimiterCeiling);
    constexpr double kHeadroom = kCeiling - kKnee;
    const double ax = std::fabs(x);
    if (ax <= kKnee) return x;
    const double excess = (ax - kKnee) / kHeadroom;
    const double limited = kKnee + kHeadroom * std::tanh(excess);
    return (x >= 0.0) ? std::min(kCeiling, limited) : -std::min(kCeiling, limited);
  }

  void reset_state_locked() noexcept {
    for (auto& b : bands_) b.reset();
    current_station_gain_ = target_station_gain_;
    agc_gate_power_ = 0.0;
    agc_power_env_ = 0.0;
    agc_primed_ = false;
    agc_gain_ = 1.0;
    drc_env_ = 0.0;
    last_drc_reduction_db_ = 0.0;
  }

  void update_filters_locked() noexcept {
    const double sr = static_cast<double>(sample_rate_);
    const std::array<double, 5> gains =
        (cfg_.eq_preset == EqPreset::custom) ? cfg_.eq_bands_db
                                             : preset_bands_db(cfg_.eq_preset);
    bands_[0].configure_low_shelf(kEqBandFreqsHz[0], sr, gains[0], 1.0);
    bands_[1].configure_peaking(kEqBandFreqsHz[1], sr, gains[1], 1.1);
    bands_[2].configure_peaking(kEqBandFreqsHz[2], sr, gains[2], 1.1);
    bands_[3].configure_peaking(kEqBandFreqsHz[3], sr, gains[3], 1.1);
    bands_[4].configure_high_shelf(kEqBandFreqsHz[4], sr, gains[4], 1.0);
    any_eq_active_ = false;
    for (const auto& b : bands_) {
      if (!b.is_bypass()) {
        any_eq_active_ = true;
        break;
      }
    }
  }

  mutable std::mutex mu_;
  std::int32_t sample_rate_ = 48000;
  AudioFxConfig cfg_;
  std::array<StereoBiquad, 5> bands_;
  bool any_eq_active_ = false;
  double target_station_gain_ = 1.0;
  double current_station_gain_ = 1.0;
  double agc_gate_power_ = 0.0;
  double agc_power_env_ = 0.0;
  bool agc_primed_ = false;
  double agc_gain_ = 1.0;
  double drc_env_ = 0.0;
  double last_drc_reduction_db_ = 0.0;
};

}  // namespace pradio::audio::fx
