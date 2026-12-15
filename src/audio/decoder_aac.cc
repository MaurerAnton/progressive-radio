// SPDX-License-Identifier: AGPL-3.0-only
// Default (Linux/POSIX) AAC decoder overlay using FAAD2 when available.
module;

#if defined(PRADIO_HAVE_FAAD2)
#include <neaacdec.h>
#endif

export module pradio.audio.decoder_aac;

import std;

export namespace pradio::audio {

struct AacPcm {
  std::vector<float> samples;
  std::int32_t sample_rate = 44100;
  std::int32_t channels = 2;
};

namespace detail {

std::optional<std::size_t> adts_frame_size(std::span<const std::uint8_t> data) {
  if (data.size() < 7) {
    return std::nullopt;
  }
  if (data[0] != 0xFF || (data[1] & 0xF6) != 0xF0) {
    return std::nullopt;
  }
  const std::size_t frame_length =
      ((static_cast<std::size_t>(data[3]) & 0x03u) << 11) |
      (static_cast<std::size_t>(data[4]) << 3) |
      ((static_cast<std::size_t>(data[5]) >> 5) & 0x07u);
  if (frame_length < 7) {
    return std::nullopt;
  }
  return frame_length;
}

std::int32_t adts_sample_rate(std::span<const std::uint8_t> data) {
  static constexpr std::int32_t kRates[16] = {
      96000, 88200, 64000, 48000, 44100, 32000, 24000,
      22050, 16000, 12000, 11025, 8000,  7350,  0,     0, 0};
  if (data.size() < 3) {
    return 44100;
  }
  const std::uint8_t idx = (data[2] >> 2) & 0x0F;
  return kRates[idx] ? kRates[idx] : 44100;
}

std::int32_t adts_channels(std::span<const std::uint8_t> data) {
  if (data.size() < 3) {
    return 2;
  }
  const std::int32_t ch = ((data[2] & 0x01u) << 2) | ((data[3] >> 6) & 0x03u);
  return ch > 0 ? ch : 2;
}

}  // namespace detail
using namespace detail;

class AacDecoder {
 public:
  AacDecoder() = default;
  ~AacDecoder() { release(); }

  AacDecoder(const AacDecoder&) = delete;
  AacDecoder& operator=(const AacDecoder&) = delete;

  AacDecoder(AacDecoder&& other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)),
        initialized_(other.initialized_),
        sample_rate_(other.sample_rate_),
        channels_(other.channels_),
        pending_(std::move(other.pending_)),
        frame_scratch_(std::move(other.frame_scratch_)) {
    other.handle_ = nullptr;
    other.initialized_ = false;
  }

  AacDecoder& operator=(AacDecoder&& other) noexcept {
    if (this != &other) {
      release();
      handle_ = std::exchange(other.handle_, nullptr);
      initialized_ = other.initialized_;
      sample_rate_ = other.sample_rate_;
      channels_ = other.channels_;
      pending_ = std::move(other.pending_);
      frame_scratch_ = std::move(other.frame_scratch_);
      other.initialized_ = false;
    }
    return *this;
  }

  void reset() {
    release();
    pending_.clear();
    frame_scratch_.clear();
    initialized_ = false;
    sample_rate_ = 44100;
    channels_ = 2;
  }

  void feed(std::span<const std::uint8_t> encoded) {
    if (!encoded.empty()) {
      pending_.insert(pending_.end(), encoded.begin(), encoded.end());
    }
  }

  std::vector<AacPcm> decode_available() {
    std::vector<AacPcm> out;
#if defined(PRADIO_HAVE_FAAD2)
    if (!handle_) {
      handle_ = NeAACDecOpen();
      if (!handle_) {
        return out;
      }
      NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(handle_);
      if (cfg) {
        cfg->outputFormat = FAAD_FMT_FLOAT;
        cfg->defObjectType = LC;
        cfg->defSampleRate = 44100;
        cfg->downMatrix = 0;
        NeAACDecSetConfiguration(handle_, cfg);
      }
    }

    // Consume complete ADTS frames from pending buffer.
    std::size_t offset = 0;
    while (offset < pending_.size()) {
      std::span<const std::uint8_t> avail(pending_.data() + offset, pending_.size() - offset);
      auto size_opt = adts_frame_size(avail);
      if (!size_opt) {
        // Search for next ADTS sync after first byte.
        std::size_t sync = 1;
        while (sync + 7 <= avail.size()) {
          if (avail[sync] == 0xFF && (avail[sync + 1] & 0xF6) == 0xF0 &&
              adts_frame_size(avail.subspan(sync)).has_value()) {
            break;
          }
          ++sync;
        }
        if (sync >= avail.size()) {
          // Keep last byte in case next chunk completes sync.
          offset = (pending_.size() > 0) ? pending_.size() - 1 : 0;
          break;
        }
        offset += sync;
        continue;
      }
      const std::size_t frame_size = *size_opt;
      if (avail.size() < frame_size) {
        break;
      }
      if (!initialized_) {
        const std::uint8_t hdr_rate = static_cast<std::uint8_t>(adts_sample_rate(avail));
        const std::uint8_t hdr_ch = static_cast<std::uint8_t>(adts_channels(avail));
        unsigned long sr = hdr_rate;
        unsigned char ch = hdr_ch;
        frame_scratch_.assign(avail.begin(), avail.begin() + static_cast<std::ptrdiff_t>(frame_size));
        const unsigned char err = NeAACDecInit(handle_, frame_scratch_.data(),
                                               static_cast<unsigned long>(frame_scratch_.size()),
                                               &sr, &ch);
        if (err == 0 && sr > 0 && ch > 0) {
          initialized_ = true;
          sample_rate_ = static_cast<std::int32_t>(sr);
          channels_ = static_cast<std::int32_t>(ch);
        } else {
          // Skip corrupt leading frame.
          offset += frame_size;
          continue;
        }
      }

      frame_scratch_.assign(avail.begin(), avail.begin() + static_cast<std::ptrdiff_t>(frame_size));
      NeAACDecFrameInfo info{};
      void* decoded = NeAACDecDecode(handle_, &info, frame_scratch_.data(),
                                     static_cast<unsigned long>(frame_scratch_.size()));
      if (decoded && info.error == 0 && info.samples > 0 && info.channels > 0) {
        AacPcm pcm;
        pcm.sample_rate = info.samplerate > 0 ? static_cast<std::int32_t>(info.samplerate) : sample_rate_;
        pcm.channels = static_cast<std::int32_t>(info.channels);
        const float* fptr = static_cast<const float*>(decoded);
        const std::size_t sample_count = static_cast<std::size_t>(info.samples);
        pcm.samples.assign(fptr, fptr + sample_count);
        sample_rate_ = pcm.sample_rate;
        channels_ = pcm.channels;
        out.push_back(std::move(pcm));
      }
      offset += frame_size;
    }

    if (offset > 0) {
      pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(offset));
    }
#else
    // No AAC backend compiled in: consume input as a no-op stub.
    pending_.clear();
#endif
    return out;
  }

 private:
  void release() {
#if defined(PRADIO_HAVE_FAAD2)
    if (handle_) {
      NeAACDecClose(handle_);
      handle_ = nullptr;
    }
#endif
  }

#if defined(PRADIO_HAVE_FAAD2)
  NeAACDecHandle handle_ = nullptr;
#else
  void* handle_ = nullptr;
#endif
  bool initialized_ = false;
  std::int32_t sample_rate_ = 44100;
  std::int32_t channels_ = 2;
  std::vector<std::uint8_t> pending_;
  std::vector<std::uint8_t> frame_scratch_;
};

}  // namespace pradio::audio
