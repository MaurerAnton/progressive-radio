// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.icy_stream;

import std;
import pradio.core;
import pradio.stream;

using namespace pradio;
using namespace pradio::stream;

PRADIO_TEST(stream, parse_icy_block_and_split_title) {
  std::string block = "StreamTitle='Daft Punk - Instant Crush';StreamUrl='https://example.org';";
  block.push_back('\0');
  block.push_back('\0');
  const auto meta = parse_icy_block(block);
  EXPECT_EQ(meta.stream_title, "Daft Punk - Instant Crush");
  EXPECT_EQ(meta.stream_url, "https://example.org");

  const auto [artist, title] = split_artist_title(meta.stream_title);
  EXPECT_EQ(artist, "Daft Punk");
  EXPECT_EQ(title, "Instant Crush");

  const auto [a2, t2] = split_artist_title("Standalone Title Only");
  EXPECT_TRUE(a2.empty());
  EXPECT_EQ(t2, "Standalone Title Only");

  // Latin-1 fallback bytes (e.g. e-acute 0xE9) should become valid UTF-8.
  std::string latin1 = "StreamTitle='Caf";
  latin1.push_back(static_cast<char>(0xE9));
  latin1 += " Del Mar';";
  const auto lmeta = parse_icy_block(latin1);
  EXPECT_EQ(lmeta.stream_title, "Caf\xC3\xA9 Del Mar");
}

PRADIO_TEST(stream, icy_demuxer_chunk_boundaries) {
  IcyDemuxer demux(8);
  std::string meta_text = "StreamTitle='Air - La Femme';";
  const std::size_t blocks16 = (meta_text.size() + 15u) / 16u;
  meta_text.resize(blocks16 * 16u, '\0');

  std::vector<std::uint8_t> wire;
  // 8 audio bytes + 1 length byte + meta block + 4 more audio bytes
  for (std::uint8_t i = 1; i <= 8; ++i) wire.push_back(i);
  wire.push_back(static_cast<std::uint8_t>(blocks16));
  for (char c : meta_text) wire.push_back(static_cast<std::uint8_t>(c));
  for (std::uint8_t i = 9; i <= 12; ++i) wire.push_back(i);

  std::vector<std::uint8_t> audio;
  std::vector<IcyMetadata> events;
  // Feed 3 bytes at a time to stress state transitions.
  for (std::size_t pos = 0; pos < wire.size(); pos += 3) {
    const std::size_t n = std::min<std::size_t>(3, wire.size() - pos);
    const auto res = demux.feed(std::span<const std::uint8_t>(wire.data() + pos, n));
    audio.insert(audio.end(), res.audio_bytes.begin(), res.audio_bytes.end());
    events.insert(events.end(), res.metadata_events.begin(), res.metadata_events.end());
  }

  EXPECT_EQ(audio.size(), 12u);
  for (std::size_t i = 0; i < 12; ++i) {
    EXPECT_EQ(audio[i], static_cast<std::uint8_t>(i + 1));
  }
  EXPECT_EQ(events.size(), 1u);
  if (!events.empty()) {
    EXPECT_EQ(events[0].stream_title, "Air - La Femme");
  }
}

PRADIO_TEST(stream, sniff_codecs_and_playlists) {
  const std::array<std::uint8_t, 4> mp3_sync{0xFF, 0xFB, 0x90, 0x64};
  EXPECT_EQ(sniff_codec("", mp3_sync), AudioCodec::mp3);

  const std::array<std::uint8_t, 4> aac_sync{0xFF, 0xF1, 0x50, 0x80};
  EXPECT_EQ(sniff_codec("", aac_sync), AudioCodec::aac);

  const std::array<std::uint8_t, 4> flac_magic{'f', 'L', 'a', 'C'};
  EXPECT_EQ(sniff_codec("", flac_magic), AudioCodec::flac);

  const std::string ogg_opus = "OggS\x00\x02" "0123456789012345678901" "OpusHead";
  std::vector<std::uint8_t> opus_bytes(ogg_opus.begin(), ogg_opus.end());
  EXPECT_EQ(sniff_codec("application/ogg", opus_bytes), AudioCodec::opus);

  const std::string hls_prefix = "#EXTM3U\n#EXT-X-VERSION:3\n";
  std::vector<std::uint8_t> hls_bytes(hls_prefix.begin(), hls_prefix.end());
  EXPECT_TRUE(looks_like_playlist("application/vnd.apple.mpegurl", "https://a/b.m3u8", hls_bytes));
  EXPECT_FALSE(looks_like_playlist("audio/mpeg", "https://a/live", mp3_sync));
}

int main() { return pradio::tests::run(); }
