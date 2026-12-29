// SPDX-License-Identifier: AGPL-3.0-only
// pradio.recordings -- WAV recording library scanner, RIFF header inspector,
// safe deletion, and speed-adjustable (0.5x..2.0x) PCM16 stereo WAV reader.
export module pradio.recordings;

import std;
import pradio.core;
import pradio.config;

export namespace pradio::recordings {

[[nodiscard]] std::filesystem::path recordings_dir() {
  return config::app_data_dir() / "recordings";
}

[[nodiscard]] std::string format_duration(std::int32_t seconds) {
  const std::int32_t s = std::max<std::int32_t>(0, seconds);
  const std::int32_t hrs = s / 3600;
  const std::int32_t mins = (s % 3600) / 60;
  const std::int32_t secs = s % 60;
  if (hrs > 0) {
    return std::format("{}:{:02d}:{:02d}", hrs, mins, secs);
  }
  return std::format("{:02d}:{:02d}", mins, secs);
}

[[nodiscard]] std::string format_file_size(std::int64_t bytes) {
  if (bytes < 1024) {
    return std::format("{} B", std::max<std::int64_t>(0, bytes));
  }
  if (bytes < 1024 * 1024) {
    return std::format("{:.1f} KB", static_cast<double>(bytes) / 1024.0);
  }
  return std::format("{:.2f} MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
}

namespace detail {

[[nodiscard]] inline std::uint16_t read_le16(const std::uint8_t* p) noexcept {
  return static_cast<std::uint16_t>(p[0]) |
         (static_cast<std::uint16_t>(p[1]) << 8);
}

[[nodiscard]] inline std::uint32_t read_le32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(p[0]) |
         (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) |
         (static_cast<std::uint32_t>(p[3]) << 24);
}

struct WavFormatInfo {
  std::uint16_t audio_format = 0;
  std::uint16_t channels = 0;
  std::uint32_t sample_rate = 0;
  std::uint16_t bits_per_sample = 0;
  std::uint64_t data_offset = 0;
  std::uint64_t data_bytes = 0;
};

[[nodiscard]] inline std::optional<WavFormatInfo> parse_wav_header(std::ifstream& in,
                                                                   std::uint64_t file_size) {
  if (file_size < 44u) return std::nullopt;
  std::uint8_t riff[12]{};
  in.seekg(0, std::ios::beg);
  if (!in.read(reinterpret_cast<char*>(riff), 12)) return std::nullopt;
  if (std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(riff + 8, "WAVE", 4) != 0) {
    return std::nullopt;
  }

  WavFormatInfo info;
  bool found_fmt = false;
  bool found_data = false;
  std::uint64_t pos = 12u;

  while (pos + 8u <= file_size) {
    std::uint8_t hdr[8]{};
    in.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(hdr), 8)) break;
    const std::uint32_t chunk_size = read_le32(hdr + 4);
    const std::uint64_t payload_pos = pos + 8u;
    const std::uint64_t available = (payload_pos <= file_size) ? (file_size - payload_pos) : 0u;

    if (std::memcmp(hdr, "fmt ", 4) == 0 && chunk_size >= 16u && available >= 16u) {
      std::uint8_t fmt[16]{};
      if (!in.read(reinterpret_cast<char*>(fmt), 16)) return std::nullopt;
      info.audio_format = read_le16(fmt + 0);
      info.channels = read_le16(fmt + 2);
      info.sample_rate = read_le32(fmt + 4);
      info.bits_per_sample = read_le16(fmt + 14);
      found_fmt = true;
    } else if (std::memcmp(hdr, "data", 4) == 0) {
      info.data_offset = payload_pos;
      info.data_bytes = (chunk_size == 0u || chunk_size > available) ? available : chunk_size;
      found_data = true;
      break;
    }

    // RIFF chunks are padded to even byte boundaries.
    const std::uint64_t padded = static_cast<std::uint64_t>(chunk_size) + (chunk_size & 1u);
    if (payload_pos + padded <= pos) break;
    pos = payload_pos + padded;
  }

  if (!found_fmt || !found_data || info.channels == 0u || info.sample_rate == 0u ||
      info.bits_per_sample == 0u) {
    return std::nullopt;
  }
  return info;
}

[[nodiscard]] inline std::int64_t file_mtime_epoch_ms(const std::filesystem::path& path) {
  std::error_code ec;
  const auto lwt = std::filesystem::last_write_time(path, ec);
  if (ec) return 0;
  const auto file_now = std::filesystem::file_time_type::clock::now();
  const auto sys_now = std::chrono::system_clock::now();
  const auto sys_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(sys_now.time_since_epoch()).count();
  if (lwt >= file_now) {
    return static_cast<std::int64_t>(sys_ms);
  }
  const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(file_now - lwt);
  return static_cast<std::int64_t>(sys_ms - age.count());
}

}  // namespace detail

[[nodiscard]] std::optional<RecordingInfo> inspect_wav_file(const std::filesystem::path& path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec) || ec) {
    return std::nullopt;
  }
  const std::uint64_t fsize = std::filesystem::file_size(path, ec);
  if (ec || fsize < 44u) {
    return std::nullopt;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    return std::nullopt;
  }
  const auto fmt = detail::parse_wav_header(in, fsize);
  if (!fmt) {
    return std::nullopt;
  }

  const std::uint64_t bytes_per_frame =
      static_cast<std::uint64_t>(fmt->channels) *
      static_cast<std::uint64_t>(std::max<std::uint16_t>(8u, fmt->bits_per_sample) / 8u);
  const std::uint64_t total_frames = (bytes_per_frame > 0u) ? (fmt->data_bytes / bytes_per_frame) : 0u;
  const std::int32_t duration_sec = static_cast<std::int32_t>(
      total_frames / std::max<std::uint32_t>(1u, fmt->sample_rate));

  RecordingInfo info;
  info.filename = path.filename().string();
  info.id = info.filename;
  info.path = path.string();
  info.size_bytes = static_cast<std::int64_t>(fsize);
  info.duration_sec = duration_sec;
  info.sample_rate = static_cast<std::int32_t>(fmt->sample_rate);
  info.channels = static_cast<std::int32_t>(fmt->channels);
  info.modified_epoch_ms = detail::file_mtime_epoch_ms(path);
  return info;
}

[[nodiscard]] std::vector<RecordingInfo> list_recordings(const std::filesystem::path& dir) {
  std::vector<RecordingInfo> out;
  std::error_code ec;
  if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
    return out;
  }
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (ec) break;
    if (!entry.is_regular_file(ec)) continue;
    const std::string ext = to_lower_ascii(entry.path().extension().string());
    if (ext != ".wav") continue;
    if (auto info = inspect_wav_file(entry.path())) {
      out.push_back(std::move(*info));
    }
  }
  std::ranges::sort(out, [](const RecordingInfo& a, const RecordingInfo& b) {
    if (a.modified_epoch_ms != b.modified_epoch_ms) {
      return a.modified_epoch_ms > b.modified_epoch_ms;
    }
    return a.filename > b.filename;
  });
  return out;
}

[[nodiscard]] std::expected<void, std::string> delete_recording(const std::filesystem::path& path) {
  if (path.empty()) {
    return std::unexpected(std::string("recording path is empty"));
  }
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) {
    return std::unexpected(std::string("recording file does not exist"));
  }
  const bool removed = std::filesystem::remove(path, ec);
  if (!removed || ec) {
    return std::unexpected(ec ? ec.message() : std::string("failed to delete recording"));
  }
  return {};
}

// Constant-memory streaming PCM16 / Float32 WAV reader outputting interleaved
// stereo float32 with continuous linear playback speed resampling in [0.5x, 2.0x].
class WavReader {
 public:
  bool open(const std::filesystem::path& path, std::int32_t target_rate = 48000) {
    close();
    std::error_code ec;
    const std::uint64_t fsize = std::filesystem::file_size(path, ec);
    if (ec || fsize < 44u) return false;
    file_.open(path, std::ios::binary);
    if (!file_.is_open()) return false;
    const auto fmt = detail::parse_wav_header(file_, fsize);
    if (!fmt) {
      close();
      return false;
    }
    if (fmt->audio_format != 1u && fmt->audio_format != 3u) {
      close();
      return false;
    }
    if (fmt->audio_format == 1u && fmt->bits_per_sample != 16u) {
      close();
      return false;
    }
    if (fmt->audio_format == 3u && fmt->bits_per_sample != 32u) {
      close();
      return false;
    }

    const std::size_t bytes_per_sample = fmt->bits_per_sample / 8u;
    const std::size_t frame_bytes = static_cast<std::size_t>(fmt->channels) * bytes_per_sample;
    if (frame_bytes == 0u) {
      close();
      return false;
    }
    const std::uint64_t avail_data =
        (fmt->data_offset <= fsize)
            ? std::min<std::uint64_t>(fmt->data_bytes, fsize - fmt->data_offset)
            : 0u;
    const std::size_t frames = static_cast<std::size_t>(avail_data / frame_bytes);
    if (frames == 0u) {
      close();
      return false;
    }

    audio_format_ = fmt->audio_format;
    channels_ = fmt->channels;
    frame_bytes_ = frame_bytes;
    data_offset_ = fmt->data_offset;
    src_rate_ = static_cast<double>(fmt->sample_rate);
    target_rate_ = static_cast<double>(std::clamp<std::int32_t>(target_rate, 8000, 192000));
    total_src_frames_ = frames;
    cursor_frame_ = 0.0;
    chunk_start_ = 0u;
    chunk_frames_ = 0u;
    open_ = true;
    return true;
  }

  void close() noexcept {
    if (file_.is_open()) file_.close();
    chunk_pcm_.clear();
    raw_buf_.clear();
    total_src_frames_ = 0u;
    chunk_start_ = 0u;
    chunk_frames_ = 0u;
    cursor_frame_ = 0.0;
    open_ = false;
  }

  [[nodiscard]] bool is_open() const noexcept { return open_; }
  [[nodiscard]] bool eof() const noexcept {
    return !open_ || cursor_frame_ >= static_cast<double>(total_src_frames_);
  }

  [[nodiscard]] std::size_t read_resampled_stereo(std::vector<float>& out,
                                                  std::size_t max_out_frames,
                                                  double speed = 1.0) {
    out.clear();
    if (!open_ || total_src_frames_ == 0u || max_out_frames == 0u || eof()) {
      return 0u;
    }
    const double clamped_speed = std::clamp(speed, 0.5, 2.0);
    const double step = (src_rate_ / target_rate_) * clamped_speed;
    out.reserve(max_out_frames * 2u);

    std::size_t produced = 0u;
    while (produced < max_out_frames && cursor_frame_ < static_cast<double>(total_src_frames_)) {
      const std::size_t i0 = static_cast<std::size_t>(cursor_frame_);
      const std::size_t i1 = std::min(i0 + 1u, total_src_frames_ - 1u);
      if (!ensure_window(i0, i1)) {
        cursor_frame_ = static_cast<double>(total_src_frames_);
        break;
      }
      const std::size_t o0 = (i0 - chunk_start_) * 2u;
      const std::size_t o1 = (i1 - chunk_start_) * 2u;
      const float frac = static_cast<float>(cursor_frame_ - static_cast<double>(i0));
      const float l0 = chunk_pcm_[o0];
      const float r0 = chunk_pcm_[o0 + 1u];
      const float l1 = chunk_pcm_[o1];
      const float r1 = chunk_pcm_[o1 + 1u];
      out.push_back(l0 + (l1 - l0) * frac);
      out.push_back(r0 + (r1 - r0) * frac);
      cursor_frame_ += step;
      ++produced;
    }
    return produced;
  }

 private:
  static constexpr std::size_t kChunkFrames = 8192u;

  bool ensure_window(std::size_t i0, std::size_t i1) {
    if (chunk_frames_ > 0u && i0 >= chunk_start_ && i1 < chunk_start_ + chunk_frames_) {
      return true;
    }
    if (i0 >= total_src_frames_) return false;
    const std::size_t want = std::min<std::size_t>(kChunkFrames, total_src_frames_ - i0);
    if (want == 0u) return false;

    const std::uint64_t byte_pos = data_offset_ + static_cast<std::uint64_t>(i0) * frame_bytes_;
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(byte_pos), std::ios::beg);
    raw_buf_.resize(want * frame_bytes_);
    if (!file_.read(reinterpret_cast<char*>(raw_buf_.data()),
                    static_cast<std::streamsize>(raw_buf_.size()))) {
      const std::size_t got = static_cast<std::size_t>(file_.gcount());
      const std::size_t got_frames = got / frame_bytes_;
      if (got_frames == 0u) return false;
      raw_buf_.resize(got_frames * frame_bytes_);
    }
    const std::size_t loaded = raw_buf_.size() / frame_bytes_;
    if (loaded == 0u) return false;

    chunk_pcm_.resize(loaded * 2u);
    for (std::size_t f = 0; f < loaded; ++f) {
      const std::uint8_t* ptr = raw_buf_.data() + f * frame_bytes_;
      float l = 0.0f;
      float r = 0.0f;
      if (audio_format_ == 1u) {
        const auto s0 = static_cast<std::int16_t>(detail::read_le16(ptr));
        l = static_cast<float>(s0) / 32768.0f;
        if (channels_ >= 2u) {
          const auto s1 = static_cast<std::int16_t>(detail::read_le16(ptr + 2u));
          r = static_cast<float>(s1) / 32768.0f;
        } else {
          r = l;
        }
      } else {
        std::memcpy(&l, ptr, sizeof(float));
        if (channels_ >= 2u) {
          std::memcpy(&r, ptr + sizeof(float), sizeof(float));
        } else {
          r = l;
        }
      }
      chunk_pcm_[f * 2u] = std::isfinite(l) ? std::clamp(l, -1.0f, 1.0f) : 0.0f;
      chunk_pcm_[f * 2u + 1u] = std::isfinite(r) ? std::clamp(r, -1.0f, 1.0f) : 0.0f;
    }
    chunk_start_ = i0;
    chunk_frames_ = loaded;
    return i0 >= chunk_start_ && i1 < chunk_start_ + chunk_frames_;
  }

  std::ifstream file_;
  std::vector<std::uint8_t> raw_buf_;
  std::vector<float> chunk_pcm_;
  std::uint64_t data_offset_ = 0u;
  std::size_t frame_bytes_ = 0u;
  std::size_t total_src_frames_ = 0u;
  std::size_t chunk_start_ = 0u;
  std::size_t chunk_frames_ = 0u;
  std::uint16_t audio_format_ = 0u;
  std::uint16_t channels_ = 0u;
  double src_rate_ = 48000.0;
  double target_rate_ = 48000.0;
  double cursor_frame_ = 0.0;
  bool open_ = false;
};

}  // namespace pradio::recordings
