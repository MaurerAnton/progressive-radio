// SPDX-License-Identifier: AGPL-3.0-only
// macOS and iOS AudioToolbox AAC (ADTS) decoder overlay.
// Parses ADTS frames (skipping embedded ID3v2 tags) and decodes raw AAC
// access units via AudioConverterNew into interleaved Float32 PCM.
module;

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

export module pradio.audio.decoder_aac;

import std;

export namespace pradio::audio {

struct AacPcm {
  std::vector<float> samples;
  std::int32_t sample_rate = 44100;
  std::int32_t channels = 2;
};

namespace detail {

inline constexpr OSStatus kNoMoreInputData = 0x4E444154;  // 'NDAT'
inline constexpr std::size_t kNeedMoreForId3 = static_cast<std::size_t>(-1);
inline constexpr std::size_t kMaxPendingBytes = 1024u * 1024u;

struct AdtsFrameInfo {
  std::size_t header_size = 7;
  std::size_t frame_size = 0;
  std::int32_t sample_rate = 44100;
  std::int32_t channels = 2;
};

std::optional<AdtsFrameInfo> parse_adts_header(std::span<const std::uint8_t> data) {
  if (data.size() < 7) {
    return std::nullopt;
  }
  if (data[0] != 0xFF || (data[1] & 0xF6) != 0xF0) {
    return std::nullopt;
  }
  const std::uint8_t sr_idx = (data[2] >> 2) & 0x0F;
  static constexpr std::int32_t kRates[16] = {
      96000, 88200, 64000, 48000, 44100, 32000, 24000,
      22050, 16000, 12000, 11025, 8000,  7350,  0,     0, 0};
  if (kRates[sr_idx] == 0) {
    return std::nullopt;
  }
  const std::size_t header_size = ((data[1] & 0x01u) != 0) ? 7u : 9u;
  const std::size_t frame_length =
      ((static_cast<std::size_t>(data[3]) & 0x03u) << 11) |
      (static_cast<std::size_t>(data[4]) << 3) |
      ((static_cast<std::size_t>(data[5]) >> 5) & 0x07u);
  if (frame_length <= header_size || frame_length > 16384u) {
    return std::nullopt;
  }
  const std::int32_t ch_cfg = ((data[2] & 0x01u) << 2) | ((data[3] >> 6) & 0x03u);
  const std::int32_t channels = (ch_cfg >= 1 && ch_cfg <= 6) ? ch_cfg : 2;
  return AdtsFrameInfo{
      .header_size = header_size,
      .frame_size = frame_length,
      .sample_rate = kRates[sr_idx],
      .channels = channels,
  };
}

std::optional<std::size_t> id3v2_tag_size(std::span<const std::uint8_t> data) {
  if (data.size() < 3) {
    return std::nullopt;
  }
  if (data[0] != 'I' || data[1] != 'D' || data[2] != '3') {
    return std::nullopt;
  }
  if (data.size() < 10) {
    return kNeedMoreForId3;
  }
  const std::uint8_t flags = data[5];
  const std::size_t payload_size =
      (static_cast<std::size_t>(data[6] & 0x7Fu) << 21) |
      (static_cast<std::size_t>(data[7] & 0x7Fu) << 14) |
      (static_cast<std::size_t>(data[8] & 0x7Fu) << 7) |
      static_cast<std::size_t>(data[9] & 0x7Fu);
  const std::size_t footer_size = (flags & 0x10u) ? 10u : 0u;
  const std::size_t total = 10u + payload_size + footer_size;
  if (data.size() < total) {
    return kNeedMoreForId3;
  }
  return total;
}

struct InputSupply {
  const std::uint8_t* data = nullptr;
  UInt32 size = 0;
  UInt32 channels = 2;
  bool consumed = false;
  AudioStreamPacketDescription pkt_desc{};
};

OSStatus aac_converter_input_proc(AudioConverterRef,
                                  UInt32* io_number_data_packets,
                                  AudioBufferList* io_data,
                                  AudioStreamPacketDescription** out_data_packet_description,
                                  void* in_user_data) {
  auto* supply = static_cast<InputSupply*>(in_user_data);
  if (!supply || supply->consumed || !supply->data || supply->size == 0 ||
      *io_number_data_packets == 0) {
    *io_number_data_packets = 0;
    return kNoMoreInputData;
  }
  io_data->mNumberBuffers = 1;
  io_data->mBuffers[0].mNumberChannels = supply->channels;
  io_data->mBuffers[0].mDataByteSize = supply->size;
  io_data->mBuffers[0].mData = const_cast<std::uint8_t*>(supply->data);

  if (out_data_packet_description != nullptr) {
    supply->pkt_desc.mStartOffset = 0;
    supply->pkt_desc.mVariableFramesInPacket = 0;
    supply->pkt_desc.mDataByteSize = supply->size;
    *out_data_packet_description = &supply->pkt_desc;
  }
  supply->consumed = true;
  *io_number_data_packets = 1;
  return noErr;
}

struct AppleAacState {
  AudioConverterRef converter = nullptr;
  std::int32_t sample_rate = 0;
  std::int32_t channels = 0;

  ~AppleAacState() { dispose(); }

  void dispose() {
    if (converter != nullptr) {
      AudioConverterDispose(converter);
      converter = nullptr;
    }
    sample_rate = 0;
    channels = 0;
  }

  bool ensure_converter(std::int32_t rate, std::int32_t ch) {
    if (converter != nullptr && sample_rate == rate && channels == ch) {
      return true;
    }
    dispose();

    AudioStreamBasicDescription in_fmt{};
    in_fmt.mSampleRate = static_cast<Float64>(rate);
    in_fmt.mFormatID = kAudioFormatMPEG4AAC;
    in_fmt.mFormatFlags = 0;
    in_fmt.mBytesPerPacket = 0;
    in_fmt.mFramesPerPacket = 1024;
    in_fmt.mBytesPerFrame = 0;
    in_fmt.mChannelsPerFrame = static_cast<UInt32>(ch);
    in_fmt.mBitsPerChannel = 0;

    AudioStreamBasicDescription out_fmt{};
    out_fmt.mSampleRate = static_cast<Float64>(rate);
    out_fmt.mFormatID = kAudioFormatLinearPCM;
    out_fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    out_fmt.mFramesPerPacket = 1;
    out_fmt.mChannelsPerFrame = static_cast<UInt32>(ch);
    out_fmt.mBitsPerChannel = 32;
    out_fmt.mBytesPerFrame = static_cast<UInt32>(ch) * static_cast<UInt32>(sizeof(float));
    out_fmt.mBytesPerPacket = out_fmt.mBytesPerFrame;

    if (AudioConverterNew(&in_fmt, &out_fmt, &converter) != noErr || converter == nullptr) {
      converter = nullptr;
      return false;
    }
    sample_rate = rate;
    channels = ch;
    return true;
  }
};

}  // namespace detail
using namespace detail;

class AacDecoder {
 public:
  AacDecoder() = default;
  ~AacDecoder() { release(); }

  AacDecoder(const AacDecoder&) = delete;
  AacDecoder& operator=(const AacDecoder&) = delete;

  AacDecoder(AacDecoder&& other) noexcept
      : state_(std::exchange(other.state_, nullptr)),
        pending_(std::move(other.pending_)) {}

  AacDecoder& operator=(AacDecoder&& other) noexcept {
    if (this != &other) {
      release();
      state_ = std::exchange(other.state_, nullptr);
      pending_ = std::move(other.pending_);
    }
    return *this;
  }

  void reset() {
    release();
    pending_.clear();
  }

  void feed(std::span<const std::uint8_t> encoded) {
    if (encoded.empty()) {
      return;
    }
    pending_.insert(pending_.end(), encoded.begin(), encoded.end());
    if (pending_.size() > kMaxPendingBytes) {
      const std::size_t drop = pending_.size() - (kMaxPendingBytes / 2u);
      pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(drop));
    }
  }

  std::vector<AacPcm> decode_available() {
    std::vector<AacPcm> out;
    if (pending_.empty()) {
      return out;
    }
    if (state_ == nullptr) {
      state_ = new AppleAacState();
    }

    std::size_t offset = 0;
    while (offset < pending_.size()) {
      const std::span<const std::uint8_t> avail(
          pending_.data() + offset, pending_.size() - offset);

      // Skip embedded ID3v2 tags cleanly (wait if incomplete).
      if (auto id3 = id3v2_tag_size(avail); id3.has_value()) {
        if (*id3 == kNeedMoreForId3) {
          break;
        }
        offset += *id3;
        continue;
      }

      auto hdr_opt = parse_adts_header(avail);
      if (!hdr_opt) {
        if (avail.size() < 3) {
          break;
        }
        std::size_t sync = 1;
        while (sync < avail.size()) {
          if (sync + 3 <= avail.size() &&
              avail[sync] == 'I' && avail[sync + 1] == 'D' && avail[sync + 2] == '3') {
            break;
          }
          if (avail[sync] == 0xFF) {
            if (sync + 7 > avail.size()) {
              if (sync + 1 >= avail.size() || (avail[sync + 1] & 0xF6) == 0xF0) {
                break;
              }
            } else if ((avail[sync + 1] & 0xF6) == 0xF0 &&
                       parse_adts_header(avail.subspan(sync)).has_value()) {
              break;
            }
          }
          ++sync;
        }
        if (sync >= avail.size()) {
          offset = pending_.size();
          break;
        }
        offset += sync;
        const std::size_t rem = pending_.size() - offset;
        if (pending_[offset] == 0xFF && rem < 7) {
          break;
        }
        continue;
      }

      const AdtsFrameInfo hdr = *hdr_opt;
      if (avail.size() < hdr.frame_size) {
        break;  // Wait for rest of ADTS frame.
      }

      if (!state_->ensure_converter(hdr.sample_rate, hdr.channels)) {
        offset += hdr.frame_size;
        continue;
      }

      const std::uint8_t* aac_payload = avail.data() + hdr.header_size;
      const std::size_t aac_payload_size = hdr.frame_size - hdr.header_size;

      InputSupply supply;
      supply.data = aac_payload;
      supply.size = static_cast<UInt32>(aac_payload_size);
      supply.channels = static_cast<UInt32>(hdr.channels);
      supply.consumed = false;

      // Support up to 2048 frames per packet (covers HE-AAC SBR doubling).
      UInt32 out_frames = 2048;
      AacPcm pcm;
      pcm.sample_rate = hdr.sample_rate;
      pcm.channels = hdr.channels;
      pcm.samples.resize(static_cast<std::size_t>(out_frames) *
                         static_cast<std::size_t>(hdr.channels));

      AudioBufferList out_buf{};
      out_buf.mNumberBuffers = 1;
      out_buf.mBuffers[0].mNumberChannels = static_cast<UInt32>(hdr.channels);
      out_buf.mBuffers[0].mDataByteSize =
          static_cast<UInt32>(pcm.samples.size() * sizeof(float));
      out_buf.mBuffers[0].mData = pcm.samples.data();

      const OSStatus st = AudioConverterFillComplexBuffer(
          state_->converter,
          &aac_converter_input_proc,
          &supply,
          &out_frames,
          &out_buf,
          nullptr);

      if ((st == noErr || st == kNoMoreInputData) && out_frames > 0) {
        pcm.samples.resize(static_cast<std::size_t>(out_frames) *
                           static_cast<std::size_t>(hdr.channels));
        out.push_back(std::move(pcm));
      } else if (st != noErr && st != kNoMoreInputData) {
        // Recover from corrupt ADTS payload by resetting converter state.
        AudioConverterReset(state_->converter);
      }

      offset += hdr.frame_size;
    }

    if (offset > 0) {
      pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(offset));
    }
    return out;
  }

 private:
  void release() {
    if (state_ != nullptr) {
      delete state_;
      state_ = nullptr;
    }
  }

  AppleAacState* state_ = nullptr;
  std::vector<std::uint8_t> pending_;
};

}  // namespace pradio::audio
