// SPDX-License-Identifier: AGPL-3.0-only
// Android NDK MediaCodec AAC (ADTS) decoder overlay.
module;

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaError.h>
#include <media/NdkMediaFormat.h>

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
      : codec_(std::exchange(other.codec_, nullptr)),
        configured_(other.configured_),
        sample_rate_(other.sample_rate_),
        channels_(other.channels_),
        pending_(std::move(other.pending_)),
        frame_(std::move(other.frame_)) {
    other.configured_ = false;
  }

  AacDecoder& operator=(AacDecoder&& other) noexcept {
    if (this != &other) {
      release();
      codec_ = std::exchange(other.codec_, nullptr);
      configured_ = other.configured_;
      sample_rate_ = other.sample_rate_;
      channels_ = other.channels_;
      pending_ = std::move(other.pending_);
      frame_ = std::move(other.frame_);
      other.configured_ = false;
    }
    return *this;
  }

  void reset() {
    release();
    pending_.clear();
    frame_.clear();
    configured_ = false;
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
    ensure_codec();
    if (!codec_) {
      pending_.clear();
      return out;
    }

    // Queue complete ADTS frames into MediaCodec input buffers.
    std::size_t offset = 0;
    while (offset < pending_.size()) {
      std::span<const std::uint8_t> avail(pending_.data() + offset, pending_.size() - offset);
      auto size_opt = adts_frame_size(avail);
      if (!size_opt) {
        std::size_t sync = 1;
        while (sync + 7 <= avail.size()) {
          if (avail[sync] == 0xFF && (avail[sync + 1] & 0xF6) == 0xF0 &&
              adts_frame_size(avail.subspan(sync)).has_value()) {
            break;
          }
          ++sync;
        }
        if (sync >= avail.size()) {
          offset = pending_.size() > 0 ? pending_.size() - 1 : 0;
          break;
        }
        offset += sync;
        continue;
      }
      const std::size_t frame_size = *size_opt;
      if (avail.size() < frame_size) {
        break;
      }

      ssize_t in_idx = AMediaCodec_dequeueInputBuffer(codec_, 1000);
      if (in_idx < 0) {
        break;
      }
      std::size_t buf_cap = 0;
      uint8_t* in_buf = AMediaCodec_getInputBuffer(codec_, static_cast<std::size_t>(in_idx), &buf_cap);
      if (!in_buf || buf_cap < frame_size) {
        AMediaCodec_queueInputBuffer(codec_, static_cast<std::size_t>(in_idx), 0, 0, 0, 0);
        offset += frame_size;
        continue;
      }
      std::memcpy(in_buf, avail.data(), frame_size);
      AMediaCodec_queueInputBuffer(codec_, static_cast<std::size_t>(in_idx), 0, frame_size,
                                   static_cast<int64_t>(offset) * 1000, 0);
      offset += frame_size;
    }
    if (offset > 0) {
      pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(offset));
    }

    // Drain decoded PCM output buffers.
    for (;;) {
      AMediaCodecBufferInfo info{};
      const ssize_t out_idx = AMediaCodec_dequeueOutputBuffer(codec_, &info, 0);
      if (out_idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
        break;
      }
      if (out_idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
        AMediaFormat* out_fmt = AMediaCodec_getOutputFormat(codec_);
        if (out_fmt) {
          int32_t sr = 0;
          int32_t ch = 0;
          if (AMediaFormat_getInt32(out_fmt, AMEDIAFORMAT_KEY_SAMPLE_RATE, &sr) && sr > 0) {
            sample_rate_ = sr;
          }
          if (AMediaFormat_getInt32(out_fmt, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &ch) && ch > 0) {
            channels_ = ch;
          }
          AMediaFormat_delete(out_fmt);
        }
        continue;
      }
      if (out_idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
        continue;
      }
      if (out_idx < 0) {
        break;
      }

      std::size_t out_cap = 0;
      uint8_t* out_buf = AMediaCodec_getOutputBuffer(codec_, static_cast<std::size_t>(out_idx), &out_cap);
      if (out_buf && info.size > 0 && info.offset >= 0 &&
          static_cast<std::size_t>(info.offset + info.size) <= out_cap) {
        const std::size_t byte_len = static_cast<std::size_t>(info.size);
        const std::size_t sample_count = byte_len / sizeof(std::int16_t);
        if (sample_count > 0) {
          AacPcm pcm;
          pcm.sample_rate = sample_rate_;
          pcm.channels = channels_;
          pcm.samples.resize(sample_count);
          const auto* src = reinterpret_cast<const std::int16_t*>(out_buf + info.offset);
          for (std::size_t i = 0; i < sample_count; ++i) {
            pcm.samples[i] = static_cast<float>(src[i]) / 32768.0f;
          }
          out.push_back(std::move(pcm));
        }
      }
      AMediaCodec_releaseOutputBuffer(codec_, static_cast<std::size_t>(out_idx), false);
    }
    return out;
  }

 private:
  void ensure_codec() {
    if (codec_) {
      return;
    }
    codec_ = AMediaCodec_createDecoderByType("audio/mp4a-latm");
    if (!codec_) {
      return;
    }
    AMediaFormat* fmt = AMediaFormat_new();
    if (!fmt) {
      release();
      return;
    }
    AMediaFormat_setString(fmt, AMEDIAFORMAT_KEY_MIME, "audio/mp4a-latm");
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_IS_ADTS, 1);
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_SAMPLE_RATE, 44100);
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_CHANNEL_COUNT, 2);
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_AAC_PROFILE, 2);  // AAC-LC

    media_status_t st = AMediaCodec_configure(codec_, fmt, nullptr, nullptr, 0);
    AMediaFormat_delete(fmt);
    if (st != AMEDIA_OK) {
      release();
      return;
    }
    if (AMediaCodec_start(codec_) != AMEDIA_OK) {
      release();
      return;
    }
    configured_ = true;
  }

  void release() {
    if (codec_) {
      if (configured_) {
        AMediaCodec_stop(codec_);
      }
      AMediaCodec_delete(codec_);
      codec_ = nullptr;
    }
    configured_ = false;
  }

  AMediaCodec* codec_ = nullptr;
  bool configured_ = false;
  std::int32_t sample_rate_ = 44100;
  std::int32_t channels_ = 2;
  std::vector<std::uint8_t> pending_;
  std::vector<std::uint8_t> frame_;
};

}  // namespace pradio::audio
