// SPDX-License-Identifier: AGPL-3.0-only
// Unified incremental stream decoder supporting MP3, AAC, Ogg Opus, Ogg Vorbis, and FLAC.
module;

// minimp3: implementation is compiled in minimp3::minimp3 target (minimp3.c).
// Do NOT define MINIMP3_IMPLEMENTATION here to avoid duplicate symbols.
#include <minimp3.h>

#include <opus.h>

#include <vorbis/codec.h>
#include <ogg/ogg.h>

#include <FLAC/stream_decoder.h>

export module pradio.audio.decoder;

import std;
import pradio.core;
import pradio.audio.decoder_aac;

export namespace pradio::audio {

struct PcmChunk {
  std::vector<float> samples;
  std::int32_t sample_rate = 44100;
  std::int32_t channels = 2;
};

namespace detail {

// ---------------------------------------------------------------------------
// Ogg page parser shared by Opus and Vorbis streaming decoders.
// ---------------------------------------------------------------------------
class OggPageParser {
 public:
  using PacketCallback = void (*)(void* ctx, std::span<const std::uint8_t> packet, std::int64_t granule_pos, bool bos, bool eos);

  void reset() {
    buf_.clear();
    packet_buf_.clear();
  }

  void feed(std::span<const std::uint8_t> data) {
    if (!data.empty()) {
      buf_.insert(buf_.end(), data.begin(), data.end());
    }
  }

  void process(void* ctx, PacketCallback cb) {
    std::size_t pos = 0;
    const std::size_t total = buf_.size();
    while (pos + 27 <= total) {
      // Verify "OggS" capture pattern.
      if (buf_[pos] != 'O' || buf_[pos + 1] != 'g' || buf_[pos + 2] != 'g' || buf_[pos + 3] != 'S') {
        // Scan forward for next "OggS".
        std::size_t next = pos + 1;
        while (next + 4 <= total &&
               !(buf_[next] == 'O' && buf_[next + 1] == 'g' && buf_[next + 2] == 'g' && buf_[next + 3] == 'S')) {
          ++next;
        }
        pos = next;
        continue;
      }

      const std::uint8_t header_type = buf_[pos + 5];
      const bool continued = (header_type & 0x01u) != 0;
      const bool bos = (header_type & 0x02u) != 0;
      const bool eos = (header_type & 0x04u) != 0;

      std::int64_t granule_pos = 0;
      for (int i = 0; i < 8; ++i) {
        granule_pos |= static_cast<std::int64_t>(buf_[pos + 6 + static_cast<std::size_t>(i)]) << (8 * i);
      }

      const std::size_t num_segments = buf_[pos + 26];
      const std::size_t seg_table_pos = pos + 27;
      const std::size_t payload_pos = seg_table_pos + num_segments;
      if (payload_pos > total) {
        break;
      }

      std::size_t payload_len = 0;
      for (std::size_t i = 0; i < num_segments; ++i) {
        payload_len += buf_[seg_table_pos + i];
      }
      if (payload_pos + payload_len > total) {
        break;
      }

      if (!continued && !packet_buf_.empty()) {
        // Discard incomplete packet from previous page.
        packet_buf_.clear();
      }

      std::size_t data_pos = payload_pos;
      for (std::size_t i = 0; i < num_segments; ++i) {
        const std::size_t seg_len = buf_[seg_table_pos + i];
        if (seg_len > 0) {
          packet_buf_.insert(packet_buf_.end(),
                             buf_.begin() + static_cast<std::ptrdiff_t>(data_pos),
                             buf_.begin() + static_cast<std::ptrdiff_t>(data_pos + seg_len));
          data_pos += seg_len;
        }
        if (seg_len < 255) {
          // End of packet.
          const bool is_last_packet_on_page = (i + 1 == num_segments);
          const std::int64_t pkt_granule = is_last_packet_on_page ? granule_pos : -1;
          if (cb) {
            cb(ctx, std::span<const std::uint8_t>(packet_buf_.data(), packet_buf_.size()),
               pkt_granule, bos, eos && is_last_packet_on_page);
          }
          packet_buf_.clear();
        }
      }

      pos = payload_pos + payload_len;
    }

    if (pos > 0) {
      buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(pos));
    }
  }

 private:
  std::vector<std::uint8_t> buf_;
  std::vector<std::uint8_t> packet_buf_;
};

// ---------------------------------------------------------------------------
// Opus in Ogg decoder.
// ---------------------------------------------------------------------------
struct OpusState {
  OpusDecoder* dec = nullptr;
  std::int32_t channels = 0;
  std::int32_t pre_skip = 0;
  bool header_seen = false;
  bool tags_seen = false;

  void reset() {
    if (dec) {
      opus_decoder_destroy(dec);
      dec = nullptr;
    }
    channels = 0;
    pre_skip = 0;
    header_seen = false;
    tags_seen = false;
  }

  ~OpusState() { reset(); }
};

// ---------------------------------------------------------------------------
// Vorbis streaming decoder using libvorbis packet API.
// ---------------------------------------------------------------------------
struct VorbisState {
  vorbis_info info{};
  vorbis_comment comment{};
  vorbis_dsp_state dsp{};
  vorbis_block block{};
  bool info_init = false;
  bool comment_init = false;
  bool dsp_init = false;
  bool block_init = false;
  int header_count = 0;
  ogg_int64_t packetno = 0;

  void reset() {
    if (block_init) {
      vorbis_block_clear(&block);
      block_init = false;
    }
    if (dsp_init) {
      vorbis_dsp_clear(&dsp);
      dsp_init = false;
    }
    if (comment_init) {
      vorbis_comment_clear(&comment);
      comment_init = false;
    }
    if (info_init) {
      vorbis_info_clear(&info);
      info_init = false;
    }
    header_count = 0;
    packetno = 0;
  }

  ~VorbisState() { reset(); }
};

// ---------------------------------------------------------------------------
// FLAC stream decoder state.
// ---------------------------------------------------------------------------
struct FlacState {
  FLAC__StreamDecoder* dec = nullptr;
  std::vector<std::uint8_t> pending;
  std::vector<std::uint8_t> header_bytes;
  bool meta_done = false;
  bool decoder_inited = false;
  bool hit_eof = false;
  std::int32_t sample_rate = 44100;
  std::int32_t channels = 2;
  std::int32_t bits_per_sample = 16;
  std::vector<PcmChunk> chunks;

  void reset() {
    if (dec) {
      FLAC__stream_decoder_finish(dec);
      FLAC__stream_decoder_delete(dec);
      dec = nullptr;
    }
    pending.clear();
    header_bytes.clear();
    meta_done = false;
    decoder_inited = false;
    hit_eof = false;
    sample_rate = 44100;
    channels = 2;
    bits_per_sample = 16;
    chunks.clear();
  }

  ~FlacState() { reset(); }
};

}  // namespace detail
using namespace detail;

class StreamDecoder {
 public:
  StreamDecoder() = default;

  ~StreamDecoder() {
    release_backends();
  }

  StreamDecoder(const StreamDecoder&) = delete;
  StreamDecoder& operator=(const StreamDecoder&) = delete;

  StreamDecoder(StreamDecoder&& other) noexcept
      : codec_(other.codec_),
        id3_state_(other.id3_state_),
        id3_skip_remaining_(other.id3_skip_remaining_),
        id3_header_buf_(std::move(other.id3_header_buf_)),
        pending_pre_id3_(std::move(other.pending_pre_id3_)),
        id3_done_(other.id3_done_),
        mp3_inited_(other.mp3_inited_),
        mp3_samples_(std::move(other.mp3_samples_)),
        ogg_parser_(std::move(other.ogg_parser_)),
        opus_(std::exchange(other.opus_, nullptr)),
        vorbis_(std::exchange(other.vorbis_, nullptr)),
        flac_(std::exchange(other.flac_, nullptr)),
        aac_(std::move(other.aac_)) {
    other.opus_ = nullptr;
    other.vorbis_ = nullptr;
    other.flac_ = nullptr;
    other.mp3_inited_ = false;
  }

  StreamDecoder& operator=(StreamDecoder&& other) noexcept {
    if (this != &other) {
      release_backends();
      codec_ = other.codec_;
      id3_state_ = other.id3_state_;
      id3_skip_remaining_ = other.id3_skip_remaining_;
      id3_header_buf_ = std::move(other.id3_header_buf_);
      pending_pre_id3_ = std::move(other.pending_pre_id3_);
      id3_done_ = other.id3_done_;
      mp3_inited_ = other.mp3_inited_;
      mp3_samples_ = std::move(other.mp3_samples_);
      ogg_parser_ = std::move(other.ogg_parser_);
      opus_ = std::exchange(other.opus_, nullptr);
      vorbis_ = std::exchange(other.vorbis_, nullptr);
      flac_ = std::exchange(other.flac_, nullptr);
      aac_ = std::move(other.aac_);
      other.mp3_inited_ = false;
    }
    return *this;
  }

  void reset(AudioCodec codec) {
    release_backends();
    codec_ = codec;
    id3_state_ = Id3State::detect;
    id3_skip_remaining_ = 0;
    id3_header_buf_.clear();
    pending_pre_id3_.clear();
    id3_done_ = false;
    mp3_inited_ = false;
    mp3_samples_.clear();
    ogg_parser_.reset();

    switch (codec_) {
      case AudioCodec::mp3:
        mp3dec_init(&mp3_dec_);
        mp3_inited_ = true;
        break;
      case AudioCodec::opus:
        opus_ = new OpusState();
        break;
      case AudioCodec::vorbis:
        vorbis_ = new VorbisState();
        vorbis_->info_init = true;
        vorbis_info_init(&vorbis_->info);
        vorbis_->comment_init = true;
        vorbis_comment_init(&vorbis_->comment);
        break;
      case AudioCodec::flac:
        flac_ = new FlacState();
        break;
      case AudioCodec::aac:
        aac_.reset();
        break;
      default:
        break;
    }
  }

  AudioCodec codec() const noexcept { return codec_; }

  void feed(std::span<const std::uint8_t> encoded) {
    if (encoded.empty()) {
      return;
    }

    // Strip leading ID3v2 tags for elementary streams (MP3/AAC).
    std::span<const std::uint8_t> data = encoded;
    if (!id3_done_ && (codec_ == AudioCodec::mp3 || codec_ == AudioCodec::aac || codec_ == AudioCodec::unknown)) {
      data = strip_id3(data);
      if (data.empty()) {
        return;
      }
    }

    switch (codec_) {
      case AudioCodec::mp3:
        mp3_samples_.insert(mp3_samples_.end(), data.begin(), data.end());
        // Cap runaway buffer if decode_available is not called.
        if (mp3_samples_.size() > 4 * 1024 * 1024) {
          std::memmove(mp3_samples_.data(), mp3_samples_.data() + (mp3_samples_.size() - 1024 * 1024),
                       1024 * 1024);
          mp3_samples_.resize(1024 * 1024);
        }
        break;

      case AudioCodec::opus:
        ogg_parser_.feed(data);
        break;

      case AudioCodec::vorbis:
        ogg_parser_.feed(data);
        break;

      case AudioCodec::flac:
        if (flac_) {
          flac_->pending.insert(flac_->pending.end(), data.begin(), data.end());
        }
        break;

      case AudioCodec::aac:
        aac_.feed(data);
        break;

      default:
        break;
    }
  }

  std::vector<PcmChunk> decode_available() {
    std::vector<PcmChunk> out;
    switch (codec_) {
      case AudioCodec::mp3:
        decode_mp3(out);
        break;
      case AudioCodec::opus:
        decode_opus(out);
        break;
      case AudioCodec::vorbis:
        decode_vorbis(out);
        break;
      case AudioCodec::flac:
        decode_flac(out);
        break;
      case AudioCodec::aac:
        decode_aac(out);
        break;
      default:
        break;
    }
    return out;
  }

  // Drain any remaining buffered elementary frames at end-of-clip (e.g. TTS MP3).
  std::vector<PcmChunk> flush() {
    std::vector<PcmChunk> out;
    if (!id3_done_ && !id3_header_buf_.empty()) {
      id3_done_ = true;
      std::vector<std::uint8_t> leftover = std::move(id3_header_buf_);
      id3_header_buf_.clear();
      feed(leftover);
    }
    out = decode_available();
    if (codec_ == AudioCodec::mp3 && mp3_inited_ && !mp3_samples_.empty()) {
      // Pad zeros so minimp3 flushes the final valid frame at EOF.
      mp3_samples_.insert(mp3_samples_.end(), 1024u, 0u);
      decode_mp3(out);
      mp3_samples_.clear();
    }
    return out;
  }

 private:
  enum class Id3State { detect, skip };

  std::span<const std::uint8_t> strip_id3(std::span<const std::uint8_t> data) {
    while (!data.empty() && !id3_done_) {
      if (id3_state_ == Id3State::detect) {
        std::size_t need = std::min<std::size_t>(10 - id3_header_buf_.size(), data.size());
        id3_header_buf_.insert(id3_header_buf_.end(), data.begin(), data.begin() + static_cast<std::ptrdiff_t>(need));
        data = data.subspan(need);

        if (id3_header_buf_.size() < 3) {
          return data;
        }
        if (id3_header_buf_[0] != 'I' || id3_header_buf_[1] != 'D' || id3_header_buf_[2] != '3') {
          // Not an ID3v2 tag: flush collected bytes back as stream data.
          id3_done_ = true;
          pending_pre_id3_.swap(id3_header_buf_);
          // Caller will process pending_pre_id3_ next? Better: handle directly.
          // We return concatenated pending_pre_id3_ + data in one buffer.
          pending_pre_id3_.insert(pending_pre_id3_.end(), data.begin(), data.end());
          data = std::span<const std::uint8_t>(pending_pre_id3_.data(), pending_pre_id3_.size());
          return data;
        }
        if (id3_header_buf_.size() < 10) {
          return data;
        }
        const std::size_t tag_size =
            ((static_cast<std::size_t>(id3_header_buf_[6]) & 0x7F) << 21) |
            ((static_cast<std::size_t>(id3_header_buf_[7]) & 0x7F) << 14) |
            ((static_cast<std::size_t>(id3_header_buf_[8]) & 0x7F) << 7) |
            (static_cast<std::size_t>(id3_header_buf_[9]) & 0x7F);
        const std::size_t footer = ((id3_header_buf_[5] & 0x10) != 0) ? 10 : 0;
        id3_skip_remaining_ = tag_size + footer;
        id3_header_buf_.clear();
        id3_state_ = Id3State::skip;
      } else {
        if (id3_skip_remaining_ > 0) {
          const std::size_t skip = std::min(id3_skip_remaining_, data.size());
          id3_skip_remaining_ -= skip;
          data = data.subspan(skip);
        }
        if (id3_skip_remaining_ == 0) {
          id3_state_ = Id3State::detect;
          // Check for another chained ID3v2 tag; if fewer than 3 bytes remain, finish.
          if (data.size() >= 3) {
            if (!(data[0] == 'I' && data[1] == 'D' && data[2] == '3')) {
              id3_done_ = true;
              return data;
            }
          } else if (!data.empty()) {
            // Buffer the remaining bytes to check whether another ID3 tag follows.
            id3_header_buf_.assign(data.begin(), data.end());
            return {};
          } else {
            return {};
          }
        }
      }
    }
    return data;
  }

  void release_backends() {
    if (opus_) {
      delete opus_;
      opus_ = nullptr;
    }
    if (vorbis_) {
      delete vorbis_;
      vorbis_ = nullptr;
    }
    if (flac_) {
      delete flac_;
      flac_ = nullptr;
    }
  }

  void decode_mp3(std::vector<PcmChunk>& out) {
    if (!mp3_inited_ || mp3_samples_.empty()) {
      return;
    }
    mp3dec_frame_info_t info{};
    std::array<mp3d_sample_t, MINIMP3_MAX_SAMPLES_PER_FRAME> frame_pcm{};
    std::size_t offset = 0;

    while (offset < mp3_samples_.size()) {
      const std::uint8_t* ptr = mp3_samples_.data() + offset;
      const std::size_t avail = mp3_samples_.size() - offset;
      const int samples = mp3dec_decode_frame(
          &mp3_dec_, ptr, static_cast<int>(avail), frame_pcm.data(), &info);
      if (info.frame_bytes <= 0) {
        break;
      }
      offset += static_cast<std::size_t>(info.frame_bytes);

      if (samples > 0 && info.channels > 0 && info.hz > 0) {
        PcmChunk chunk;
        chunk.sample_rate = info.hz;
        chunk.channels = info.channels;
        const std::size_t total = static_cast<std::size_t>(samples) * static_cast<std::size_t>(info.channels);
        chunk.samples.resize(total);
        for (std::size_t i = 0; i < total; ++i) {
          if constexpr (std::is_floating_point_v<mp3d_sample_t>) {
            chunk.samples[i] = static_cast<float>(frame_pcm[i]);
          } else {
            chunk.samples[i] = static_cast<float>(frame_pcm[i]) / 32768.0f;
          }
        }
        out.push_back(std::move(chunk));
      }
    }

    if (offset > 0) {
      mp3_samples_.erase(mp3_samples_.begin(), mp3_samples_.begin() + static_cast<std::ptrdiff_t>(offset));
    }
  }

  static void opus_packet_cb(void* ctx, std::span<const std::uint8_t> packet,
                             std::int64_t /*granule_pos*/, bool /*bos*/, bool /*eos*/) {
    auto* self = static_cast<StreamDecoder*>(ctx);
    auto* state = self ? self->opus_ : nullptr;
    if (!state || packet.empty()) {
      return;
    }
    if (packet.size() >= 19 &&
        packet[0] == 'O' && packet[1] == 'p' && packet[2] == 'u' && packet[3] == 's' &&
        packet[4] == 'H' && packet[5] == 'e' && packet[6] == 'a' && packet[7] == 'd') {
      const std::int32_t channels = packet[9];
      const std::int32_t pre_skip = static_cast<std::int32_t>(packet[10]) |
                                    (static_cast<std::int32_t>(packet[11]) << 8);
      if (channels >= 1 && channels <= 2) {
        if (state->dec) {
          opus_decoder_destroy(state->dec);
          state->dec = nullptr;
        }
        int err = OPUS_OK;
        state->dec = opus_decoder_create(48000, channels, &err);
        if (state->dec && err == OPUS_OK) {
          state->channels = channels;
          state->pre_skip = pre_skip > 0 ? pre_skip : 0;
          state->header_seen = true;
          state->tags_seen = false;
        }
      }
      return;
    }
    if (!state->header_seen || !state->dec) {
      return;
    }
    if (!state->tags_seen) {
      if (packet.size() >= 8 &&
          packet[0] == 'O' && packet[1] == 'p' && packet[2] == 'u' && packet[3] == 's' &&
          packet[4] == 'T' && packet[5] == 'a' && packet[6] == 'g' && packet[7] == 's') {
        state->tags_seen = true;
        return;
      }
      state->tags_seen = true;
    }

    std::vector<float> frame(static_cast<std::size_t>(5760 * state->channels));
    const int decoded_samples = opus_decode_float(
        state->dec, packet.data(), static_cast<opus_int32>(packet.size()),
        frame.data(), 5760, 0);
    if (decoded_samples <= 0) {
      return;
    }

    std::size_t start_sample = 0;
    if (state->pre_skip > 0) {
      const int skip = std::min(state->pre_skip, decoded_samples);
      start_sample = static_cast<std::size_t>(skip);
      state->pre_skip -= skip;
    }
    const std::size_t remaining_frames = static_cast<std::size_t>(decoded_samples) - start_sample;
    if (remaining_frames == 0) {
      return;
    }
    PcmChunk chunk;
    chunk.sample_rate = 48000;
    chunk.channels = state->channels;
    const std::size_t start_idx = start_sample * static_cast<std::size_t>(state->channels);
    const std::size_t count = remaining_frames * static_cast<std::size_t>(state->channels);
    chunk.samples.assign(frame.begin() + static_cast<std::ptrdiff_t>(start_idx),
                         frame.begin() + static_cast<std::ptrdiff_t>(start_idx + count));
    self->opus_chunks_.push_back(std::move(chunk));
  }

  std::vector<PcmChunk> opus_chunks_;

  void decode_opus(std::vector<PcmChunk>& out) {
    if (!opus_) {
      return;
    }
    opus_chunks_.clear();
    ogg_parser_.process(this, &StreamDecoder::opus_packet_cb);
    if (!opus_chunks_.empty()) {
      out.insert(out.end(),
                 std::make_move_iterator(opus_chunks_.begin()),
                 std::make_move_iterator(opus_chunks_.end()));
      opus_chunks_.clear();
    }
  }

  static void vorbis_packet_cb(void* ctx, std::span<const std::uint8_t> packet,
                               std::int64_t granule_pos, bool /*bos*/, bool eos) {
    auto* self = static_cast<StreamDecoder*>(ctx);
    auto* state = self ? self->vorbis_ : nullptr;
    if (!state || packet.empty()) {
      return;
    }
    ogg_packet op{};
    op.packet = const_cast<unsigned char*>(packet.data());
    op.bytes = static_cast<long>(packet.size());
    op.b_o_s = 0;
    op.e_o_s = eos ? 1 : 0;
    op.granulepos = granule_pos;
    op.packetno = state->packetno++;

    if (state->header_count < 3) {
      if (vorbis_synthesis_headerin(&state->info, &state->comment, &op) == 0) {
        ++state->header_count;
        if (state->header_count == 3) {
          if (vorbis_synthesis_init(&state->dsp, &state->info) == 0) {
            state->dsp_init = true;
            if (vorbis_block_init(&state->dsp, &state->block) == 0) {
              state->block_init = true;
            }
          }
        }
      }
      return;
    }

    if (!state->dsp_init || !state->block_init) {
      return;
    }

    if (vorbis_synthesis(&state->block, &op) == 0) {
      vorbis_synthesis_blockin(&state->dsp, &state->block);
    }

    float** pcm = nullptr;
    int samples = 0;
    const int channels = state->info.channels;
    const long rate = state->info.rate;
    while ((samples = vorbis_synthesis_pcmout(&state->dsp, &pcm)) > 0 && channels > 0 && rate > 0) {
      if (pcm) {
        PcmChunk chunk;
        chunk.sample_rate = static_cast<std::int32_t>(rate);
        chunk.channels = channels;
        const std::size_t total = static_cast<std::size_t>(samples) * static_cast<std::size_t>(channels);
        chunk.samples.resize(total);
        for (int i = 0; i < samples; ++i) {
          for (int c = 0; c < channels; ++c) {
            chunk.samples[static_cast<std::size_t>(i) * static_cast<std::size_t>(channels) +
                          static_cast<std::size_t>(c)] = pcm[c][i];
          }
        }
        self->vorbis_chunks_.push_back(std::move(chunk));
      }
      vorbis_synthesis_read(&state->dsp, samples);
    }
  }

  std::vector<PcmChunk> vorbis_chunks_;

  void decode_vorbis(std::vector<PcmChunk>& out) {
    if (!vorbis_) {
      return;
    }
    vorbis_chunks_.clear();
    ogg_parser_.process(this, &StreamDecoder::vorbis_packet_cb);
    if (!vorbis_chunks_.empty()) {
      out.insert(out.end(),
                 std::make_move_iterator(vorbis_chunks_.begin()),
                 std::make_move_iterator(vorbis_chunks_.end()));
      vorbis_chunks_.clear();
    }
  }

  static FLAC__StreamDecoderReadStatus flac_read_cb(
      const FLAC__StreamDecoder*, FLAC__byte buffer[], size_t* bytes, void* client_data) {
    auto* state = static_cast<FlacState*>(client_data);
    if (!state || !bytes) {
      return FLAC__STREAM_DECODER_READ_STATUS_ABORT;
    }
    if (*bytes == 0) {
      return FLAC__STREAM_DECODER_READ_STATUS_ABORT;
    }
    if (state->pending.empty()) {
      state->hit_eof = true;
      *bytes = 0;
      return FLAC__STREAM_DECODER_READ_STATUS_END_OF_STREAM;
    }
    const std::size_t take = std::min(*bytes, state->pending.size());
    std::memcpy(buffer, state->pending.data(), take);
    if (!state->meta_done) {
      state->header_bytes.insert(state->header_bytes.end(),
                                 state->pending.data(),
                                 state->pending.data() + take);
    }
    state->pending.erase(state->pending.begin(), state->pending.begin() + static_cast<std::ptrdiff_t>(take));
    *bytes = take;
    return FLAC__STREAM_DECODER_READ_STATUS_CONTINUE;
  }

  static FLAC__StreamDecoderSeekStatus flac_seek_cb(
      const FLAC__StreamDecoder*, FLAC__uint64, void*) {
    return FLAC__STREAM_DECODER_SEEK_STATUS_UNSUPPORTED;
  }

  static FLAC__StreamDecoderTellStatus flac_tell_cb(
      const FLAC__StreamDecoder*, FLAC__uint64*, void*) {
    return FLAC__STREAM_DECODER_TELL_STATUS_UNSUPPORTED;
  }

  static FLAC__StreamDecoderLengthStatus flac_length_cb(
      const FLAC__StreamDecoder*, FLAC__uint64*, void*) {
    return FLAC__STREAM_DECODER_LENGTH_STATUS_UNSUPPORTED;
  }

  static FLAC__bool flac_eof_cb(const FLAC__StreamDecoder*, void* client_data) {
    auto* state = static_cast<FlacState*>(client_data);
    return state ? state->pending.empty() : true;
  }

  static void flac_metadata_cb(const FLAC__StreamDecoder*, const FLAC__StreamMetadata* metadata,
                               void* client_data) {
    auto* state = static_cast<FlacState*>(client_data);
    if (!state || !metadata) {
      return;
    }
    if (metadata->type == FLAC__METADATA_TYPE_STREAMINFO) {
      state->sample_rate = metadata->data.stream_info.sample_rate > 0
                               ? static_cast<std::int32_t>(metadata->data.stream_info.sample_rate)
                               : 44100;
      state->channels = metadata->data.stream_info.channels > 0
                            ? static_cast<std::int32_t>(metadata->data.stream_info.channels)
                            : 2;
      state->bits_per_sample = metadata->data.stream_info.bits_per_sample > 0
                                   ? static_cast<std::int32_t>(metadata->data.stream_info.bits_per_sample)
                                   : 16;
    }
    if (metadata->is_last) {
      state->meta_done = true;
    }
  }

  static FLAC__StreamDecoderWriteStatus flac_write_cb(
      const FLAC__StreamDecoder*, const FLAC__Frame* frame, const FLAC__int32* const buffer[],
      void* client_data) {
    auto* state = static_cast<FlacState*>(client_data);
    if (!state || !frame || !buffer) {
      return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    }
    const std::int32_t channels = static_cast<std::int32_t>(frame->header.channels);
    const std::int32_t sample_rate = frame->header.sample_rate > 0
                                         ? static_cast<std::int32_t>(frame->header.sample_rate)
                                         : state->sample_rate;
    const std::size_t blocksize = frame->header.blocksize;
    const std::int32_t bps = frame->header.bits_per_sample > 0
                                 ? static_cast<std::int32_t>(frame->header.bits_per_sample)
                                 : state->bits_per_sample;
    const float scale = (bps > 0) ? (1.0f / static_cast<float>(std::int64_t{1} << (bps - 1))) : (1.0f / 32768.0f);

    if (channels <= 0 || blocksize == 0) {
      return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
    }

    PcmChunk chunk;
    chunk.sample_rate = sample_rate;
    chunk.channels = channels;
    chunk.samples.resize(blocksize * static_cast<std::size_t>(channels));
    for (std::size_t i = 0; i < blocksize; ++i) {
      for (std::int32_t c = 0; c < channels; ++c) {
        chunk.samples[i * static_cast<std::size_t>(channels) + static_cast<std::size_t>(c)] =
            static_cast<float>(buffer[c][i]) * scale;
      }
    }
    state->sample_rate = sample_rate;
    state->channels = channels;
    state->bits_per_sample = bps;
    state->chunks.push_back(std::move(chunk));
    return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
  }

  static void flac_error_cb(const FLAC__StreamDecoder*, FLAC__StreamDecoderErrorStatus, void*) {}

  void ensure_flac_decoder() {
    if (!flac_ || flac_->dec) {
      return;
    }
    flac_->dec = FLAC__stream_decoder_new();
    if (!flac_->dec) {
      return;
    }
    FLAC__stream_decoder_set_md5_checking(flac_->dec, false);
    FLAC__StreamDecoderInitStatus st = FLAC__stream_decoder_init_stream(
        flac_->dec,
        &StreamDecoder::flac_read_cb,
        &StreamDecoder::flac_seek_cb,
        &StreamDecoder::flac_tell_cb,
        &StreamDecoder::flac_length_cb,
        &StreamDecoder::flac_eof_cb,
        &StreamDecoder::flac_write_cb,
        &StreamDecoder::flac_metadata_cb,
        &StreamDecoder::flac_error_cb,
        flac_);
    if (st == FLAC__STREAM_DECODER_INIT_STATUS_OK) {
      flac_->decoder_inited = true;
    } else {
      FLAC__stream_decoder_delete(flac_->dec);
      flac_->dec = nullptr;
    }
  }

  void decode_flac(std::vector<PcmChunk>& out) {
    if (!flac_) {
      return;
    }
    // If previous pass hit EOF cleanly and new data arrived, reset decoder and
    // replay saved header + buffered audio bytes.
    if (flac_->hit_eof && flac_->meta_done && !flac_->pending.empty()) {
      if (flac_->dec) {
        FLAC__stream_decoder_finish(flac_->dec);
        FLAC__stream_decoder_delete(flac_->dec);
        flac_->dec = nullptr;
      }
      flac_->decoder_inited = false;
      flac_->hit_eof = false;
      std::vector<std::uint8_t> recombined;
      recombined.reserve(flac_->header_bytes.size() + flac_->pending.size());
      recombined.insert(recombined.end(), flac_->header_bytes.begin(), flac_->header_bytes.end());
      recombined.insert(recombined.end(), flac_->pending.begin(), flac_->pending.end());
      flac_->pending = std::move(recombined);
      flac_->header_bytes.clear();
      flac_->meta_done = false;
    }

    if (flac_->pending.empty()) {
      return;
    }
    ensure_flac_decoder();
    if (!flac_->dec) {
      return;
    }

    flac_->chunks.clear();
    // Process frames one at a time, preserving partial frame bytes if data runs out.
    for (;;) {
      if (flac_->pending.empty()) {
        break;
      }
      std::vector<std::uint8_t> backup = flac_->pending;
      const std::size_t chunks_before = flac_->chunks.size();
      flac_->hit_eof = false;
      const FLAC__bool ok = FLAC__stream_decoder_process_single(flac_->dec);
      if (!ok) {
        // Incomplete frame or parse issue: restore pending so no bytes are lost.
        flac_->pending = std::move(backup);
        flac_->hit_eof = false;
        break;
      }
      if (flac_->hit_eof && flac_->chunks.size() == chunks_before) {
        // Read hit EOF mid-frame: restore bytes for next feed.
        flac_->pending = std::move(backup);
        flac_->hit_eof = true;
        break;
      }
      if (flac_->pending.size() == backup.size()) {
        // No progress made.
        break;
      }
    }

    if (!flac_->chunks.empty()) {
      out.insert(out.end(),
                 std::make_move_iterator(flac_->chunks.begin()),
                 std::make_move_iterator(flac_->chunks.end()));
      flac_->chunks.clear();
    }
  }

  void decode_aac(std::vector<PcmChunk>& out) {
    auto aac_frames = aac_.decode_available();
    out.reserve(out.size() + aac_frames.size());
    for (auto& frame : aac_frames) {
      PcmChunk chunk;
      chunk.samples = std::move(frame.samples);
      chunk.sample_rate = frame.sample_rate;
      chunk.channels = frame.channels;
      out.push_back(std::move(chunk));
    }
  }

  AudioCodec codec_ = AudioCodec::unknown;

  // ID3v2 state.
  Id3State id3_state_ = Id3State::detect;
  std::size_t id3_skip_remaining_ = 0;
  std::vector<std::uint8_t> id3_header_buf_;
  std::vector<std::uint8_t> pending_pre_id3_;
  bool id3_done_ = false;

  // MP3 state.
  mp3dec_t mp3_dec_{};
  bool mp3_inited_ = false;
  std::vector<std::uint8_t> mp3_samples_;

  // Ogg shared parser + backends.
  OggPageParser ogg_parser_;
  OpusState* opus_ = nullptr;
  VorbisState* vorbis_ = nullptr;
  FlacState* flac_ = nullptr;
  AacDecoder aac_;
};

}  // namespace pradio::audio
