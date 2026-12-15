// SPDX-License-Identifier: AGPL-3.0-only
// macOS AudioToolbox AAC (ADTS) decoder overlay.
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

struct MacAacState {
  AudioFileStreamID stream = nullptr;
  AudioConverterRef converter = nullptr;
  AudioStreamBasicDescription in_format{};
  AudioStreamBasicDescription out_format{};
  bool format_ready = false;
  std::int32_t sample_rate = 44100;
  std::int32_t channels = 2;
  std::vector<AacPcm> decoded;

  ~MacAacState() {
    if (converter) {
      AudioConverterDispose(converter);
    }
    if (stream) {
      AudioFileStreamClose(stream);
    }
  }
};

OSStatus parse_packets_proc(void* in_client_data, UInt32 in_number_packets,
                            AudioStreamPacketDescription* in_packet_descriptions,
                            const void* in_input_data, UInt32 in_input_data_byte_size) {
  auto* state = static_cast<MacAacState*>(in_client_data);
  if (!state || !in_input_data || in_number_packets == 0) {
    return noErr;
  }

  // Parse each ADTS packet as a single compressed packet via a simple
  // AudioConverter callback context.
  struct InputSupply {
    const std::uint8_t* data = nullptr;
    UInt32 size = 0;
    bool consumed = false;
  };

  struct CallbackCtx {
    InputSupply supply;
  } ctx{};

  // Walk packets using descriptor sizes if present, otherwise treat whole buffer.
  UInt32 pos = 0;
  for (UInt32 p = 0; p < in_number_packets; ++p) {
    UInt32 pkt_size = in_input_data_byte_size;
    if (in_packet_descriptions) {
      pkt_size = in_packet_descriptions[p].mDataByteSize;
    }
    if (pos + pkt_size > in_input_data_byte_size) {
      break;
    }
    ctx.supply.data = static_cast<const std::uint8_t*>(in_input_data) + pos;
    ctx.supply.size = pkt_size;
    ctx.supply.consumed = false;

    for (;;) {
      AacPcm pcm;
      pcm.sample_rate = state->sample_rate;
      pcm.channels = state->channels;
      UInt32 frames = 1024;
      const std::size_t max_samples = static_cast<std::size_t>(frames) *
                                      static_cast<std::size_t>(state->channels);
      pcm.samples.resize(max_samples);

      AudioBufferList out_buf{};
      out_buf.mNumberBuffers = 1;
      out_buf.mBuffers[0].mNumberChannels = static_cast<UInt32>(state->channels);
      out_buf.mBuffers[0].mDataByteSize = static_cast<UInt32>(max_samples * sizeof(float));
      out_buf.mBuffers[0].mData = pcm.samples.data();

      OSStatus st = AudioConverterFillComplexBuffer(
          state->converter,
          +[](AudioConverterRef, UInt32* io_number_data_packets,
              AudioBufferList* io_data, AudioStreamPacketDescription** out_desc,
              void* user_data) -> OSStatus {
            auto* supply = static_cast<InputSupply*>(user_data);
            if (!supply || supply->consumed || *io_number_data_packets == 0) {
              *io_number_data_packets = 0;
              return noErr;
            }
            const std::size_t need = static_cast<std::size_t>(io_data->mBuffers[0].mDataByteSize);
            const std::size_t copy = std::min<std::size_t>(need, supply->size);
            if (io_data->mBuffers[0].mData && supply->data && copy > 0) {
              std::memcpy(io_data->mBuffers[0].mData, supply->data, copy);
              io_data->mBuffers[0].mDataByteSize = static_cast<UInt32>(copy);
            }
            if (out_desc) {
              *out_desc = nullptr;
            }
            supply->consumed = true;
            *io_number_data_packets = 1;
            return noErr;
          },
          &ctx, &frames, &out_buf, nullptr);

      if (st == noErr && frames > 0) {
        pcm.samples.resize(static_cast<std::size_t>(frames) * static_cast<std::size_t>(state->channels));
        state->decoded.push_back(std::move(pcm));
      } else {
        break;
      }
    }
    pos += pkt_size;
  }
  return noErr;
}

void property_listener_proc(void* in_client_data, AudioFileStreamID in_stream,
                            AudioFileStreamPropertyID in_property, UInt32* io_flags) {
  auto* state = static_cast<MacAacState*>(in_client_data);
  if (!state) {
    return;
  }
  if (in_property == kAudioFileStreamProperty_DataFormat) {
    UInt32 size = sizeof(state->in_format);
    if (AudioFileStreamGetProperty(in_stream, kAudioFileStreamProperty_DataFormat,
                                   &size, &state->in_format) == noErr) {
      state->sample_rate = state->in_format.mSampleRate > 0
                               ? static_cast<std::int32_t>(state->in_format.mSampleRate)
                               : 44100;
      state->channels = state->in_format.mChannelsPerFrame > 0
                            ? static_cast<std::int32_t>(state->in_format.mChannelsPerFrame)
                            : 2;
      state->format_ready = true;
    }
  }
}

bool setup_converter(MacAacState* state) {
  if (state->converter) {
    return true;
  }
  if (!state->format_ready || state->in_format.mSampleRate == 0) {
    return false;
  }
  AudioStreamBasicDescription out{};
  out.mSampleRate = state->in_format.mSampleRate;
  out.mFormatID = kAudioFormatLinearPCM;
  out.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
  out.mFramesPerPacket = 1;
  out.mChannelsPerFrame = state->in_format.mChannelsPerFrame;
  out.mBitsPerChannel = 32;
  out.mBytesPerFrame = out.mChannelsPerFrame * sizeof(float);
  out.mBytesPerPacket = out.mBytesPerFrame;
  state->out_format = out;

  if (AudioConverterNew(&state->in_format, &state->out_format, &state->converter) != noErr) {
    state->converter = nullptr;
    return false;
  }
  return true;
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
    if (!encoded.empty()) {
      pending_.insert(pending_.end(), encoded.begin(), encoded.end());
    }
  }

  std::vector<AacPcm> decode_available() {
    std::vector<AacPcm> out;
    if (pending_.empty()) {
      return out;
    }
    ensure_stream();
    if (!state_ || !state_->stream) {
      pending_.clear();
      return out;
    }

    // Prefix "ADTS" magic so AudioFileStream recognizes ADTS frames from the first byte.
    std::vector<std::uint8_t> block;
    block.reserve(pending_.size() + 4);
    static constexpr std::uint8_t kAdtsMagic[4] = {'A', 'D', 'T', 'S'};
    block.insert(block.end(), kAdtsMagic, kAdtsMagic + 4);
    block.insert(block.end(), pending_.begin(), pending_.end());

    if (AudioFileStreamParseBytes(state_->stream,
                                  static_cast<UInt32>(block.size()),
                                  block.data(), 0) == noErr) {
      if (setup_converter(state_)) {
        out = std::move(state_->decoded);
      }
      state_->decoded.clear();
      pending_.clear();
    } else {
      pending_.clear();
    }
    return out;
  }

 private:
  void ensure_stream() {
    if (state_) {
      return;
    }
    state_ = new MacAacState();
    OSStatus st = AudioFileStreamOpen(
        state_, &property_listener_proc, &parse_packets_proc,
        kAudioFileAAC_ADTSType, &state_->stream);
    if (st != noErr) {
      release();
    }
  }

  void release() {
    if (state_) {
      delete state_;
      state_ = nullptr;
    }
  }

  MacAacState* state_ = nullptr;
  std::vector<std::uint8_t> pending_;
};

}  // namespace pradio::audio
