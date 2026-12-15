// SPDX-License-Identifier: AGPL-3.0-only
// Web/Emscripten AAC decoder stub: browser HTML audio decodes AAC natively.
module;

export module pradio.audio.decoder_aac;

import std;

export namespace pradio::audio {

struct AacPcm {
  std::vector<float> samples;
  std::int32_t sample_rate = 44100;
  std::int32_t channels = 2;
};

class AacDecoder {
 public:
  AacDecoder() = default;
  ~AacDecoder() = default;

  AacDecoder(const AacDecoder&) = delete;
  AacDecoder& operator=(const AacDecoder&) = delete;

  AacDecoder(AacDecoder&& other) noexcept
      : sample_rate_(other.sample_rate_), channels_(other.channels_) {}

  AacDecoder& operator=(AacDecoder&& other) noexcept {
    if (this != &other) {
      sample_rate_ = other.sample_rate_;
      channels_ = other.channels_;
    }
    return *this;
  }

  void reset() {
    sample_rate_ = 44100;
    channels_ = 2;
  }

  void feed(std::span<const std::uint8_t>) {}

  std::vector<AacPcm> decode_available() { return {}; }

 private:
  std::int32_t sample_rate_ = 44100;
  std::int32_t channels_ = 2;
};

}  // namespace pradio::audio
