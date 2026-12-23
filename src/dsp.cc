// SPDX-License-Identifier: AGPL-3.0-only
// pradio.dsp -- Acoustic analysis, FFT, Haitsma-Kalker sub-fingerprints,
// visualizer bands, constellation landmarks, and loop periodicity detection.
export module pradio.dsp;

import std;
import pradio.core;

export namespace pradio::dsp {

inline constexpr std::int32_t kAnalysisSampleRate = 8000;
inline constexpr std::size_t kFftSize = 1024;
inline constexpr std::size_t kHopSize = 256;
inline constexpr std::size_t kNumBands = 33;

inline constexpr std::size_t kDefaultWindowFrames = 160;
inline constexpr std::size_t kDefaultMinFrames = 125;
inline constexpr std::size_t kNumUiBands = 24;
inline constexpr std::size_t kMaxPeaksPerFrame = 6;
inline constexpr std::size_t kMaxLandmarksPerWindow = 4096;

struct LandmarkHash {
  std::uint32_t hash = 0;
  std::uint32_t frame_offset = 0;
};

struct AnalysisFrame {
  std::uint32_t sub_fp = 0;
  double spectral_flatness = 0.0;
  double spectral_flux = 0.0;
  double zcr = 0.0;
  double rms_db = -60.0;
  bool is_silent = true;
  std::array<float, 24> ui_bands{};
};

struct AnalysisWindow {
  std::vector<std::uint32_t> sub_fps;
  std::vector<LandmarkHash> landmarks;
  AcousticFeatures features;
};

// Iterative in-place Cooley-Tukey radix-2 FFT.
void radix2_fft(std::span<std::complex<float>> buf) {
  const std::size_t n = buf.size();
  if (n <= 1) {
    return;
  }
  if ((n & (n - 1)) != 0) {
    return;
  }

  // Bit-reversal permutation.
  for (std::size_t i = 1, j = 0; i < n; ++i) {
    std::size_t bit = n >> 1;
    for (; (j & bit) != 0; bit >>= 1) {
      j ^= bit;
    }
    j ^= bit;
    if (i < j) {
      std::swap(buf[i], buf[j]);
    }
  }

  // Butterfly stages.
  for (std::size_t len = 2; len <= n; len <<= 1) {
    const float angle =
        -2.0f * std::numbers::pi_v<float> / static_cast<float>(len);
    const std::complex<float> wlen(std::cos(angle), std::sin(angle));
    const std::size_t half = len >> 1;
    for (std::size_t i = 0; i < n; i += len) {
      std::complex<float> w(1.0f, 0.0f);
      for (std::size_t j = 0; j < half; ++j) {
        const std::complex<float> u = buf[i + j];
        const std::complex<float> v = buf[i + j + half] * w;
        buf[i + j] = u + v;
        buf[i + j + half] = u - v;
        w *= wlen;
      }
    }
  }
}

namespace detail {

struct PrecomputedTables {
  std::array<float, kFftSize> hann{};
  std::array<double, kNumBands + 1> band_edges{};
  std::array<std::size_t, kNumBands> band_lo{};
  std::array<std::size_t, kNumBands> band_hi{};
  std::array<double, kNumUiBands + 1> ui_edges{};
  std::array<std::size_t, kNumUiBands> ui_lo{};
  std::array<std::size_t, kNumUiBands> ui_hi{};

  PrecomputedTables() {
    // Hann window.
    const double denom = static_cast<double>(kFftSize - 1);
    for (std::size_t i = 0; i < kFftSize; ++i) {
      hann[i] = static_cast<float>(
          0.5 * (1.0 - std::cos(2.0 * std::numbers::pi_v<double> *
                                static_cast<double>(i) / denom)));
    }

    const double bin_hz =
        static_cast<double>(kAnalysisSampleRate) / static_cast<double>(kFftSize);
    constexpr std::size_t kMaxBin = kFftSize / 2;

    // 33 log-spaced spectral bands from 120 Hz to 3600 Hz.
    constexpr double f_lo = 120.0;
    constexpr double f_hi = 3600.0;
    const double log_ratio = std::log(f_hi / f_lo);
    for (std::size_t b = 0; b <= kNumBands; ++b) {
      band_edges[b] =
          f_lo * std::exp(log_ratio * static_cast<double>(b) /
                          static_cast<double>(kNumBands));
    }
    for (std::size_t b = 0; b < kNumBands; ++b) {
      std::size_t lo = static_cast<std::size_t>(
          std::llround(band_edges[b] / bin_hz));
      std::size_t hi = static_cast<std::size_t>(
          std::llround(band_edges[b + 1] / bin_hz));
      lo = std::clamp<std::size_t>(lo, 1, kMaxBin);
      hi = std::clamp<std::size_t>(hi, lo, kMaxBin);
      band_lo[b] = lo;
      band_hi[b] = hi;
    }

    // 24 log-spaced UI visualizer bands from 60 Hz to 3900 Hz.
    constexpr double ui_lo_hz = 60.0;
    constexpr double ui_hi_hz = 3900.0;
    const double ui_log_ratio = std::log(ui_hi_hz / ui_lo_hz);
    for (std::size_t b = 0; b <= kNumUiBands; ++b) {
      ui_edges[b] =
          ui_lo_hz * std::exp(ui_log_ratio * static_cast<double>(b) /
                              static_cast<double>(kNumUiBands));
    }
    for (std::size_t b = 0; b < kNumUiBands; ++b) {
      std::size_t lo = static_cast<std::size_t>(
          std::floor(ui_edges[b] / bin_hz));
      std::size_t hi = static_cast<std::size_t>(
          std::ceil(ui_edges[b + 1] / bin_hz));
      lo = std::clamp<std::size_t>(lo, 1, kMaxBin);
      hi = std::clamp<std::size_t>(hi, lo, kMaxBin);
      ui_lo[b] = lo;
      ui_hi[b] = hi;
    }
  }
};

const PrecomputedTables& tables() {
  static const PrecomputedTables instance;
  return instance;
}

// Simple biquad low-pass filter state for anti-aliasing before decimation.
struct BiquadLowpass {
  double b0 = 1.0;
  double b1 = 0.0;
  double b2 = 0.0;
  double a1 = 0.0;
  double a2 = 0.0;
  double z1 = 0.0;
  double z2 = 0.0;
  std::int32_t configured_sr = 0;

  void configure(std::int32_t sample_rate) {
    if (sample_rate == configured_sr) {
      return;
    }
    configured_sr = sample_rate;
    z1 = 0.0;
    z2 = 0.0;
    if (sample_rate <= kAnalysisSampleRate || sample_rate <= 0) {
      b0 = 1.0;
      b1 = 0.0;
      b2 = 0.0;
      a1 = 0.0;
      a2 = 0.0;
      return;
    }
    const double sr = static_cast<double>(sample_rate);
    const double fc = std::min(3700.0, sr * 0.42);
    const double w0 = 2.0 * std::numbers::pi_v<double> * fc / sr;
    const double cos_w0 = std::cos(w0);
    const double q = 0.7071067811865476;
    const double alpha = std::sin(w0) / (2.0 * q);
    const double a0 = 1.0 + alpha;
    b0 = ((1.0 - cos_w0) * 0.5) / a0;
    b1 = (1.0 - cos_w0) / a0;
    b2 = ((1.0 - cos_w0) * 0.5) / a0;
    a1 = (-2.0 * cos_w0) / a0;
    a2 = (1.0 - alpha) / a0;
  }

  double process(double x) {
    const double y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
};

struct FrameRecord {
  AnalysisFrame frame;
  std::array<double, kNumBands> band_energies{};
};

}  // namespace detail

class AcousticAnalyzer {
 public:
  explicit AcousticAnalyzer(std::size_t window_frames = kDefaultWindowFrames,
                            std::size_t min_frames = kDefaultMinFrames)
      : window_frames_(window_frames == 0 ? kDefaultWindowFrames
                                          : window_frames),
        min_frames_(min_frames == 0 ? 1 : std::min(min_frames, window_frames_)) {
    reset();
  }

  void reset() {
    pcm_buffer_.clear();
    pcm_pos_ = 0;
    frames_.clear();
    has_prev_bands_ = false;
    prev_bands_.fill(0.0);
    norm_power_.fill(0.0);
    has_prev_spectrum_ = false;
    last_spectrum_.fill(0.0f);
    last_rms_db_ = -60.0;
    lp_filter_ = detail::BiquadLowpass{};
    resample_step_ = 1.0;
    resample_next_t_ = 0.0;
    resample_prev_ = 0.0f;
    resample_has_prev_ = false;
    resample_idx_ = 0;
    last_sample_rate_ = 0;
    w0_.fill(0.0f);
  }

  void push_pcm(std::span<const float> interleaved,
                std::int32_t sample_rate,
                std::int32_t channels) {
    if (interleaved.empty() || sample_rate <= 0 || channels <= 0) {
      return;
    }

    const std::size_t ch = static_cast<std::size_t>(channels);
    const std::size_t frames_in =
        interleaved.size() / ch;
    if (frames_in == 0) {
      return;
    }

    const bool same_sr = (sample_rate == last_sample_rate_);
    if (!same_sr) {
      last_sample_rate_ = sample_rate;
      resample_step_ =
          static_cast<double>(sample_rate) / static_cast<double>(kAnalysisSampleRate);
      resample_next_t_ = 0.0;
      resample_has_prev_ = false;
      resample_idx_ = 0;
      lp_filter_.configure(sample_rate);
    }

    if (sample_rate == kAnalysisSampleRate) {
      // Direct mono downmix and feed at analysis rate.
      for (std::size_t i = 0; i < frames_in; ++i) {
        float acc = 0.0f;
        const std::size_t base = i * ch;
        for (std::size_t c = 0; c < ch; ++c) {
          acc += interleaved[base + c];
        }
        append_mono_sample(acc / static_cast<float>(ch));
      }
      return;
    }

    const double inv_ch = 1.0 / static_cast<double>(ch);
    for (std::size_t i = 0; i < frames_in; ++i) {
      double mono = 0.0;
      const std::size_t base = i * ch;
      for (std::size_t c = 0; c < ch; ++c) {
        mono += static_cast<double>(interleaved[base + c]);
      }
      mono *= inv_ch;

      if (sample_rate > kAnalysisSampleRate) {
        mono = lp_filter_.process(mono);
      }

      const float sample = static_cast<float>(mono);
      if (!resample_has_prev_) {
        // Emit the first sample at t = 0.
        append_mono_sample(sample);
        resample_prev_ = sample;
        resample_has_prev_ = true;
        resample_idx_ = 0;
        resample_next_t_ = resample_step_;
        continue;
      }

      // Current segment is [resample_idx_, resample_idx_ + 1] between
      // resample_prev_ and sample.
      const double cur_idx = static_cast<double>(resample_idx_ + 1);
      while (resample_next_t_ <= cur_idx) {
        const double frac = std::clamp(resample_next_t_ - static_cast<double>(resample_idx_), 0.0, 1.0);
        const float interp =
            static_cast<float>(static_cast<double>(resample_prev_) +
                               (static_cast<double>(sample) -
                                static_cast<double>(resample_prev_)) *
                                   frac);
        append_mono_sample(interp);
        resample_next_t_ += resample_step_;
      }
      resample_prev_ = sample;
      ++resample_idx_;
    }
  }

  bool has_window() const noexcept {
    return frames_.size() >= min_frames_;
  }

  AnalysisWindow take_window(bool overlap_keep = true) {
    AnalysisWindow out;
    const std::size_t available = frames_.size();
    if (available == 0) {
      return out;
    }

    const std::size_t count = std::min(available, window_frames_);
    const std::size_t start = available - count;

    out.sub_fps.reserve(count);
    for (std::size_t i = start; i < available; ++i) {
      out.sub_fps.push_back(frames_[i].frame.sub_fp);
    }

    // Aggregate acoustic descriptors.
    double sum_flatness = 0.0;
    double sum_flux = 0.0;
    double sum_zcr = 0.0;
    double sum_power = 0.0;
    std::size_t silent_count = 0;
    for (std::size_t i = start; i < available; ++i) {
      const AnalysisFrame& f = frames_[i].frame;
      sum_flatness += f.spectral_flatness;
      sum_flux += f.spectral_flux;
      sum_zcr += f.zcr;
      sum_power += std::pow(10.0, f.rms_db / 10.0);
      if (f.is_silent) {
        ++silent_count;
      }
    }
    const double inv_count = 1.0 / static_cast<double>(count);
    out.features.spectral_flatness =
        std::clamp(sum_flatness * inv_count, 0.0, 1.0);
    out.features.spectral_flux = std::clamp(sum_flux * inv_count, 0.0, 1.0);
    out.features.zero_crossing_rate = std::clamp(sum_zcr * inv_count, 0.0, 1.0);
    const double avg_power = sum_power * inv_count;
    out.features.rms_db =
        std::clamp(10.0 * std::log10(std::max(avg_power, 1e-12)), -60.0, 0.0);
    out.features.silence_ratio =
        static_cast<double>(silent_count) * inv_count;
    out.features.spectrum_bars = last_spectrum_;

    // Build landmarks via 3x3 peak picking in time-frequency energy domain.
    out.landmarks = pick_landmarks(frames_, start, count);

    // Loop / jingle periodicity detection over sub-fingerprints.
    out.features.loop_periodicity =
        compute_loop_periodicity(out.sub_fps, out.features.silence_ratio);

    // Preliminary heuristic content type from acoustic features.
    if (out.features.silence_ratio > 0.95 && out.features.rms_db < -52.0) {
      out.features.heuristic_type = ContentType::silence;
    } else {
      out.features.heuristic_type = ContentType::unknown;
    }

    if (overlap_keep) {
      const std::size_t keep = count / 2;
      const std::size_t drop = available - keep;
      if (drop > 0) {
        frames_.erase(frames_.begin(),
                      frames_.begin() + static_cast<std::ptrdiff_t>(drop));
      }
    } else {
      frames_.clear();
    }

    return out;
  }

  std::array<float, 24> latest_spectrum() const noexcept {
    return last_spectrum_;
  }

  double latest_rms_db() const noexcept {
    return last_rms_db_;
  }

 private:
  void append_mono_sample(float sample) {
    pcm_buffer_.push_back(sample);
    while (pcm_buffer_.size() >= pcm_pos_ + kFftSize) {
      process_frame(std::span<const float>(pcm_buffer_.data() + pcm_pos_,
                                           kFftSize));
      pcm_pos_ += kHopSize;
    }
    // Compact consumed prefix to keep memory bounded.
    if (pcm_pos_ >= kFftSize * 4) {
      pcm_buffer_.erase(
          pcm_buffer_.begin(),
          pcm_buffer_.begin() + static_cast<std::ptrdiff_t>(pcm_pos_));
      pcm_pos_ = 0;
    }
  }

  void process_frame(std::span<const float> samples) {
    const auto& tbl = detail::tables();
    AnalysisFrame af;

    // RMS and zero-crossing rate from raw time-domain samples.
    double sum_sq = 0.0;
    std::size_t crossings = 0;
    float prev_sample = samples[0];
    for (std::size_t n = 0; n < kFftSize; ++n) {
      const float s = samples[n];
      sum_sq += static_cast<double>(s) * static_cast<double>(s);
      if (n > 0 && ((prev_sample < 0.0f && s >= 0.0f) ||
                    (prev_sample > 0.0f && s <= 0.0f))) {
        ++crossings;
      }
      prev_sample = s;
    }
    const double mean_sq = sum_sq / static_cast<double>(kFftSize);
    const double rms = std::sqrt(mean_sq);
    af.rms_db =
        std::clamp(20.0 * std::log10(std::max(rms, 1e-3)), -60.0, 0.0);
    af.is_silent = (af.rms_db < -55.0);
    af.zcr = static_cast<double>(crossings) /
             static_cast<double>(kFftSize - 1);

    // Window and FFT.
    std::array<std::complex<float>, kFftSize> fft_buf{};
    for (std::size_t n = 0; n < kFftSize; ++n) {
      fft_buf[n] = std::complex<float>(samples[n] * tbl.hann[n], 0.0f);
    }
    radix2_fft(fft_buf);

    // Compute power spectrum and full-band L2 normalization for flux.
    constexpr std::size_t kMaxBin = kFftSize / 2;
    std::array<double, kMaxBin + 1> power{};
    double power_sum_norm = 0.0;
    for (std::size_t k = 1; k <= kMaxBin; ++k) {
      const float re = fft_buf[k].real();
      const float im = fft_buf[k].imag();
      const double p = static_cast<double>(re) * static_cast<double>(re) +
                       static_cast<double>(im) * static_cast<double>(im);
      power[k] = p;
      power_sum_norm += p;
    }

    std::array<double, kMaxBin + 1> cur_norm{};
    const double inv_norm =
        (power_sum_norm > 1e-12) ? 1.0 / std::sqrt(power_sum_norm) : 0.0;
    for (std::size_t k = 1; k <= kMaxBin; ++k) {
      cur_norm[k] = power[k] * inv_norm;
    }
    if (has_prev_spectrum_) {
      double diff_sq = 0.0;
      for (std::size_t k = 1; k <= kMaxBin; ++k) {
        const double d = cur_norm[k] - norm_power_[k];
        diff_sq += d * d;
      }
      af.spectral_flux =
          std::clamp(std::sqrt(diff_sq) * 0.7071067811865476, 0.0, 1.0);
    } else {
      af.spectral_flux = 0.0;
    }
    norm_power_ = cur_norm;
    has_prev_spectrum_ = true;

    // 33 log-spaced band energies.
    std::array<double, kNumBands> bands{};
    for (std::size_t b = 0; b < kNumBands; ++b) {
      double e = 0.0;
      for (std::size_t k = tbl.band_lo[b]; k <= tbl.band_hi[b]; ++k) {
        e += power[k];
      }
      bands[b] = e + 1e-12;
    }

    // Haitsma-Kalker 32-bit differential sub-fingerprint.
    std::uint32_t sub_fp = 0;
    std::array<double, kNumBands> prev_for_diff = prev_bands_;
    if (!has_prev_bands_) {
      prev_for_diff = bands;
      // First frame uses difference from zero energy baseline for determinism.
      std::array<double, kNumBands> zero_bands{};
      zero_bands.fill(0.0);
      for (std::size_t b = 0; b + 1 < kNumBands; ++b) {
        const double d_cur = bands[b + 1] - bands[b];
        const double d_prev = zero_bands[b + 1] - zero_bands[b];
        if ((d_cur - d_prev) > 0.0) {
          sub_fp |= (1u << b);
        }
      }
      has_prev_bands_ = true;
    } else {
      for (std::size_t b = 0; b + 1 < kNumBands; ++b) {
        const double d_cur = bands[b + 1] - bands[b];
        const double d_prev = prev_for_diff[b + 1] - prev_for_diff[b];
        if ((d_cur - d_prev) > 0.0) {
          sub_fp |= (1u << b);
        }
      }
    }
    prev_bands_ = bands;
    af.sub_fp = sub_fp;

    // Spectral flatness across 300 Hz .. 3000 Hz.
    const double bin_hz =
        static_cast<double>(kAnalysisSampleRate) / static_cast<double>(kFftSize);
    const std::size_t flat_lo = std::clamp<std::size_t>(
        static_cast<std::size_t>(std::llround(300.0 / bin_hz)), 1, kMaxBin);
    const std::size_t flat_hi = std::clamp<std::size_t>(
        static_cast<std::size_t>(std::llround(3000.0 / bin_hz)), flat_lo,
        kMaxBin);
    double log_sum = 0.0;
    double arith_sum = 0.0;
    std::size_t flat_n = 0;
    for (std::size_t k = flat_lo; k <= flat_hi; ++k) {
      const double p = std::max(power[k], 1e-12);
      log_sum += std::log(p);
      arith_sum += p;
      ++flat_n;
    }
    if (flat_n > 0) {
      const double geo = std::exp(log_sum / static_cast<double>(flat_n));
      const double arith = arith_sum / static_cast<double>(flat_n);
      af.spectral_flatness =
          (arith > 1e-12) ? std::clamp(geo / arith, 0.0, 1.0) : 0.0;
    }

    // 24 smoothed UI visualizer bands [0..1].
    const double band_scale =
        1.0 / (0.25 * static_cast<double>(kFftSize));
    for (std::size_t b = 0; b < kNumUiBands; ++b) {
      double e = 0.0;
      for (std::size_t k = tbl.ui_lo[b]; k <= tbl.ui_hi[b]; ++k) {
        e += power[k];
      }
      const double raw = std::clamp(std::sqrt(e) * band_scale, 0.0, 1.0);
      const float smoothed =
          static_cast<float>(0.35 * raw + 0.65 * static_cast<double>(w0_[b]));
      w0_[b] = smoothed;
      af.ui_bands[b] = smoothed;
    }
    last_spectrum_ = af.ui_bands;
    last_rms_db_ = af.rms_db;

    // Store frame record.
    detail::FrameRecord rec;
    rec.frame = af;
    rec.band_energies = bands;
    frames_.push_back(std::move(rec));
    if (frames_.size() > window_frames_ * 2) {
      const std::size_t excess = frames_.size() - window_frames_;
      frames_.erase(frames_.begin(),
                    frames_.begin() + static_cast<std::ptrdiff_t>(excess));
    }
  }

  static std::vector<LandmarkHash> pick_landmarks(
      const std::vector<detail::FrameRecord>& frames,
      std::size_t start,
      std::size_t count) {
    std::vector<LandmarkHash> landmarks;
    if (count < 3) {
      return landmarks;
    }

    // Build dB energy matrix over the selected window.
    // Val[t * kNumBands + b] = 10 * log10(E[t][b]).
    const std::size_t total_cells = count * kNumBands;
    std::vector<double> val(total_cells, -60.0);
    std::vector<double> row_mean(count, -60.0);
    std::vector<double> row_max(count, -60.0);

    for (std::size_t t = 0; t < count; ++t) {
      const auto& energies = frames[start + t].band_energies;
      double sum = 0.0;
      double mx = -120.0;
      for (std::size_t b = 0; b < kNumBands; ++b) {
        const double db =
            10.0 * std::log10(std::max(energies[b], 1e-6));
        val[t * kNumBands + b] = db;
        sum += db;
        if (db > mx) {
          mx = db;
        }
      }
      row_mean[t] = sum / static_cast<double>(kNumBands);
      row_max[t] = mx;
    }

    struct Peak {
      std::size_t t;
      std::size_t f;
      double strength;
    };

    std::vector<std::vector<Peak>> peaks_per_frame(count);
    std::vector<Peak> candidates;
    candidates.reserve(kNumBands);

    for (std::size_t t = 0; t < count; ++t) {
      if (frames[start + t].frame.is_silent) {
        continue;
      }
      // Adaptive threshold per frame: above row mean and near frame peak.
      const double thresh =
          std::max(-40.0, std::max(row_mean[t] + 3.0, row_max[t] - 16.0));
      candidates.clear();

      for (std::size_t b = 0; b < kNumBands; ++b) {
        const double center = val[t * kNumBands + b];
        if (center < thresh) {
          continue;
        }

        bool is_peak = true;
        for (int dt = -1; dt <= 1 && is_peak; ++dt) {
          const int nt = static_cast<int>(t) + dt;
          if (nt < 0 || nt >= static_cast<int>(count)) {
            continue;
          }
          for (int df = -1; df <= 1; ++df) {
            if (dt == 0 && df == 0) {
              continue;
            }
            const int nf = static_cast<int>(b) + df;
            if (nf < 0 || nf >= static_cast<int>(kNumBands)) {
              continue;
            }
            const double neighbor =
                val[static_cast<std::size_t>(nt) * kNumBands +
                    static_cast<std::size_t>(nf)];
            if (neighbor > center) {
              is_peak = false;
              break;
            }
            // Break ties deterministically by preferring lower time/frequency.
            if (neighbor == center &&
                (nt < static_cast<int>(t) ||
                 (nt == static_cast<int>(t) && nf < static_cast<int>(b)))) {
              is_peak = false;
              break;
            }
          }
        }
        if (is_peak) {
          candidates.push_back(Peak{t, b, center});
        }
      }

      if (candidates.size() > kMaxPeaksPerFrame) {
        std::partial_sort(
            candidates.begin(),
            candidates.begin() +
                static_cast<std::ptrdiff_t>(kMaxPeaksPerFrame),
            candidates.end(),
            [](const Peak& a, const Peak& b) {
              if (a.strength != b.strength) {
                return a.strength > b.strength;
              }
              return a.f < b.f;
            });
        candidates.resize(kMaxPeaksPerFrame);
      }
      std::sort(candidates.begin(), candidates.end(),
                [](const Peak& a, const Peak& b) { return a.f < b.f; });
      peaks_per_frame[t] = candidates;
    }

    // Generate anchor-target landmark hashes (max time delta = 31 frames).
    constexpr std::size_t kMaxDeltaFrames = 31;
    constexpr std::size_t kMaxTargetsPerAnchor = 8;
    landmarks.reserve(count * 12);

    for (std::size_t t1 = 0; t1 < count && landmarks.size() < kMaxLandmarksPerWindow;
         ++t1) {
      const auto& anchors = peaks_per_frame[t1];
      for (const Peak& anchor : anchors) {
        std::size_t targets = 0;
        for (std::size_t dt = 1;
             dt <= kMaxDeltaFrames && t1 + dt < count &&
             targets < kMaxTargetsPerAnchor &&
             landmarks.size() < kMaxLandmarksPerWindow;
             ++dt) {
          for (const Peak& target : peaks_per_frame[t1 + dt]) {
            if (targets >= kMaxTargetsPerAnchor ||
                landmarks.size() >= kMaxLandmarksPerWindow) {
              break;
            }
            if (target.f == anchor.f) {
              continue;
            }
            const std::uint32_t f1_bin =
                static_cast<std::uint32_t>(anchor.f & 0xFFu);
            const std::uint32_t f2_bin =
                static_cast<std::uint32_t>(target.f & 0xFFu);
            const std::uint32_t dt_u8 = static_cast<std::uint32_t>(dt & 0xFFu);
            const std::uint32_t band_hint =
                (((static_cast<std::uint32_t>(anchor.f / 8) & 0x0Fu)) |
                 ((static_cast<std::uint32_t>(target.f / 8) & 0x0Fu) << 4)) &
                0xFFu;
            const std::uint32_t hash =
                (f1_bin & 0xFFu) | ((f2_bin & 0xFFu) << 8) |
                ((dt_u8 & 0xFFu) << 16) | ((band_hint & 0xFFu) << 24);
            landmarks.push_back(LandmarkHash{
                .hash = hash,
                .frame_offset = static_cast<std::uint32_t>(t1)});
            ++targets;
          }
        }
      }
    }
    return landmarks;
  }

  static double compute_loop_periodicity(
      const std::vector<std::uint32_t>& sub_fps,
      double silence_ratio) {
    const std::size_t n = sub_fps.size();
    if (n < 32 || silence_ratio > 0.95) {
      return 0.0;
    }
    const std::size_t min_lag = 25;
    const std::size_t max_lag = std::min<std::size_t>(120, n - 8);
    if (max_lag < min_lag) {
      return 0.0;
    }

    double best = 0.0;
    for (std::size_t lag = min_lag; lag <= max_lag; ++lag) {
      const std::size_t pairs = n - lag;
      double sum_sim = 0.0;
      for (std::size_t i = 0; i < pairs; ++i) {
        const std::uint32_t diff = sub_fps[i] ^ sub_fps[i + lag];
        const int same_bits = 32 - std::popcount(diff);
        sum_sim += static_cast<double>(same_bits) / 32.0;
      }
      const double avg = sum_sim / static_cast<double>(pairs);
      if (avg > best) {
        best = avg;
      }
    }
    return std::clamp(best, 0.0, 1.0);
  }

  std::size_t window_frames_ = kDefaultWindowFrames;
  std::size_t min_frames_ = kDefaultMinFrames;

  std::vector<float> pcm_buffer_;
  std::size_t pcm_pos_ = 0;

  std::vector<detail::FrameRecord> frames_;
  std::array<double, kNumBands> prev_bands_{};
  bool has_prev_bands_ = false;
  std::array<double, kFftSize / 2 + 1> norm_power_{};
  bool has_prev_spectrum_ = false;

  std::array<float, kNumUiBands> w0_{};

  std::array<float, 24> last_spectrum_{};
  double last_rms_db_ = -60.0;

  detail::BiquadLowpass lp_filter_;
  double resample_step_ = 1.0;
  double resample_next_t_ = 0.0;
  float resample_prev_ = 0.0f;
  bool resample_has_prev_ = false;
  std::size_t resample_idx_ = 0;
  std::int32_t last_sample_rate_ = 0;
};

}  // namespace pradio::dsp
