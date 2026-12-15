// SPDX-License-Identifier: AGPL-3.0-only
// Windows Media Foundation AAC (ADTS) decoder overlay with optional FAAD2 fallback.
module;

#if defined(PRADIO_HAVE_FAAD2)
#include <neaacdec.h>
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <wmcodecdsp.h>
#if defined(_MSC_VER)
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "wmcodecdspuuid.lib")
#endif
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

#if defined(PRADIO_HAVE_FAAD2)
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
#endif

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
        frame_(std::move(other.frame_)) {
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
      frame_ = std::move(other.frame_);
      other.initialized_ = false;
    }
    return *this;
  }

  void reset() {
    release();
    pending_.clear();
    frame_.clear();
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
#if defined(_WIN32)
    ensure_decoder();
    if (!handle_) {
      pending_.clear();
      return out;
    }
    auto* transform = static_cast<IMFTransform*>(handle_);
    auto* type_factory = static_cast<IMFMediaType*>(handle_types_[0]);
    auto* out_type_factory = static_cast<IMFMediaType*>(handle_types_[1]);

    std::size_t offset = 0;
    while (offset < pending_.size()) {
      std::span<const std::uint8_t> avail(pending_.data() + offset, pending_.size() - offset);
      auto size_opt = adts_frame_size(avail);
      if (!size_opt) {
        ++offset;
        continue;
      }
      const std::size_t frame_size = *size_opt;
      if (avail.size() < frame_size) {
        break;
      }

      // Create input sample buffer.
      IMFMediaBuffer* media_buf = nullptr;
      if (FAILED(MFCreateMemoryBuffer(static_cast<DWORD>(frame_size), &media_buf)) || !media_buf) {
        offset += frame_size;
        continue;
      }
      BYTE* dst = nullptr;
      if (SUCCEEDED(media_buf->Lock(&dst, nullptr, nullptr)) && dst) {
        std::memcpy(dst, avail.data(), frame_size);
        media_buf->Unlock();
        media_buf->SetCurrentLength(static_cast<DWORD>(frame_size));
      }
      IMFSample* sample = nullptr;
      if (SUCCEEDED(MFCreateSample(&sample)) && sample) {
        sample->AddBuffer(media_buf);
        sample->SetSampleTime(static_cast<LONGLONG>(offset) * 1000);
        transform->ProcessInput(0, sample, 0);
        sample->Release();
      }
      media_buf->Release();
      offset += frame_size;

      // Drain available output.
      for (;;) {
        DWORD flags = 0;
        MFT_OUTPUT_DATA_BUFFER out_data{};
        out_data.dwStreamID = 0;
        IMFSample* out_sample = nullptr;
        if (FAILED(MFCreateSample(&out_sample)) || !out_sample) {
          break;
        }
        IMFMediaBuffer* out_buf = nullptr;
        const DWORD out_cap = 32768;
        if (SUCCEEDED(MFCreateMemoryBuffer(out_cap, &out_buf)) && out_buf) {
          out_sample->AddBuffer(out_buf);
          out_data.pSample = out_sample;
          HRESULT hr = transform->ProcessOutput(0, 1, &out_data, &flags);
          if (SUCCEEDED(hr)) {
            IMFMediaBuffer* locked = nullptr;
            if (SUCCEEDED(out_sample->ConvertToContiguousBuffer(&locked)) && locked) {
              BYTE* ptr = nullptr;
              DWORD len = 0;
              if (SUCCEEDED(locked->Lock(&ptr, nullptr, &len)) && ptr && len > 0) {
                const std::size_t count = len / sizeof(float);
                if (count > 0) {
                  AacPcm pcm;
                  pcm.sample_rate = sample_rate_;
                  pcm.channels = channels_;
                  pcm.samples.resize(count);
                  std::memcpy(pcm.samples.data(), ptr, count * sizeof(float));
                  out.push_back(std::move(pcm));
                }
                locked->Unlock();
              }
              locked->Release();
            }
          }
          out_buf->Release();
        }
        out_sample->Release();
        if (flags & MFT_OUTPUT_DATA_BUFFER_INCOMPLETE) {
          continue;
        }
        break;
      }
      (void)type_factory;
      (void)out_type_factory;
    }
    if (offset > 0) {
      pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(offset));
    }
#elif defined(PRADIO_HAVE_FAAD2)
    if (!handle_) {
      auto* dec = NeAACDecOpen();
      handle_ = dec;
      if (dec) {
        NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(dec);
        if (cfg) {
          cfg->outputFormat = FAAD_FMT_FLOAT;
          cfg->defObjectType = LC;
          cfg->defSampleRate = 44100;
          NeAACDecSetConfiguration(dec, cfg);
        }
      }
    }
    if (!handle_) {
      pending_.clear();
      return out;
    }
    auto* dec = static_cast<NeAACDecHandle>(handle_);
    std::size_t offset = 0;
    while (offset < pending_.size()) {
      std::span<const std::uint8_t> avail(pending_.data() + offset, pending_.size() - offset);
      auto size_opt = adts_frame_size(avail);
      if (!size_opt) {
        ++offset;
        continue;
      }
      const std::size_t frame_size = *size_opt;
      if (avail.size() < frame_size) {
        break;
      }
      frame_.assign(avail.begin(), avail.begin() + static_cast<std::ptrdiff_t>(frame_size));
      if (!initialized_) {
        unsigned long sr = static_cast<unsigned long>(adts_sample_rate(avail));
        unsigned char ch = static_cast<unsigned char>(adts_channels(avail));
        if (NeAACDecInit(dec, frame_.data(), static_cast<unsigned long>(frame_.size()), &sr, &ch) == 0 &&
            sr > 0 && ch > 0) {
          initialized_ = true;
          sample_rate_ = static_cast<std::int32_t>(sr);
          channels_ = static_cast<std::int32_t>(ch);
        }
      }
      if (initialized_) {
        NeAACDecFrameInfo info{};
        void* decoded = NeAACDecDecode(dec, &info, frame_.data(),
                                       static_cast<unsigned long>(frame_.size()));
        if (decoded && info.error == 0 && info.samples > 0 && info.channels > 0) {
          AacPcm pcm;
          pcm.sample_rate = info.samplerate > 0 ? static_cast<std::int32_t>(info.samplerate) : sample_rate_;
          pcm.channels = static_cast<std::int32_t>(info.channels);
          const float* fptr = static_cast<const float*>(decoded);
          pcm.samples.assign(fptr, fptr + static_cast<std::size_t>(info.samples));
          sample_rate_ = pcm.sample_rate;
          channels_ = pcm.channels;
          out.push_back(std::move(pcm));
        }
      }
      offset += frame_size;
    }
    if (offset > 0) {
      pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(offset));
    }
#else
    pending_.clear();
#endif
    return out;
  }

 private:
  void ensure_decoder() {
#if defined(_WIN32)
    if (handle_) {
      return;
    }
    static std::once_flag mf_once;
    std::call_once(mf_once, []() {
      MFStartup(MF_VERSION, MFSTARTUP_LITE);
    });
    IMFTransform* transform = nullptr;
    MFT_REGISTER_TYPE_INFO in_reg{MFMediaType_Audio, MFAudioFormat_AAC};
    MFT_REGISTER_TYPE_INFO out_reg{MFMediaType_Audio, MFAudioFormat_Float};
    IMFActivate** activates = nullptr;
    UINT32 activate_count = 0;
    if (SUCCEEDED(MFTEnumEx(MFT_CATEGORY_AUDIO_DECODER,
                            MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER,
                            &in_reg, &out_reg, &activates, &activate_count))) {
      for (UINT32 i = 0; i < activate_count && !transform; ++i) {
        if (activates[i]) {
          if (FAILED(activates[i]->ActivateObject(IID_IMFTransform,
                                                  reinterpret_cast<void**>(&transform)))) {
            transform = nullptr;
          }
          activates[i]->Release();
        }
      }
      if (activates) {
        CoTaskMemFree(activates);
      }
    }
    if (!transform) {
      CoCreateInstance(CLSID_CMSAACDecMFT, nullptr, CLSCTX_INPROC_SERVER,
                       IID_IMFTransform, reinterpret_cast<void**>(&transform));
    }
    if (!transform) {
      return;
    }

    // Disable quality-based throttling maybe; configure input AAC ADTS media type.
    IMFMediaType* in_type = nullptr;
    IMFMediaType* out_type = nullptr;
    if (SUCCEEDED(MFCreateMediaType(&in_type)) && in_type &&
        SUCCEEDED(MFCreateMediaType(&out_type)) && out_type) {
      in_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
      in_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
      in_type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 44100);
      in_type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
      in_type->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 1);  // ADTS payload
      in_type->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29);

      out_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
      out_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
      out_type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 44100);
      out_type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);

      if (SUCCEEDED(transform->SetInputType(0, in_type, 0)) &&
          SUCCEEDED(transform->SetOutputType(0, out_type, 0))) {
        MFT_OUTPUT_STREAM_INFO out_info{};
        if (SUCCEEDED(transform->GetOutputStreamInfo(0, &out_info))) {
          handle_ = transform;
          handle_types_[0] = in_type;
          handle_types_[1] = out_type;
          return;
        }
      }
    }
    if (in_type) {
      in_type->Release();
    }
    if (out_type) {
      out_type->Release();
    }
    transform->Release();
#endif
  }

  void release() {
#if defined(_WIN32)
    if (handle_) {
      static_cast<IMFTransform*>(handle_)->Release();
      handle_ = nullptr;
    }
    if (handle_types_[0]) {
      static_cast<IMFMediaType*>(handle_types_[0])->Release();
      handle_types_[0] = nullptr;
    }
    if (handle_types_[1]) {
      static_cast<IMFMediaType*>(handle_types_[1])->Release();
      handle_types_[1] = nullptr;
    }
#elif defined(PRADIO_HAVE_FAAD2)
    if (handle_) {
      NeAACDecClose(static_cast<NeAACDecHandle>(handle_));
      handle_ = nullptr;
    }
#endif
  }

  void* handle_ = nullptr;
  void* handle_types_[2] = {nullptr, nullptr};
  bool initialized_ = false;
  std::int32_t sample_rate_ = 44100;
  std::int32_t channels_ = 2;
  std::vector<std::uint8_t> pending_;
  std::vector<std::uint8_t> frame_;
};

}  // namespace pradio::audio
