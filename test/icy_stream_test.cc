// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.stream;

#include "tests.h"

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

  using namespace std::string_view_literals;
  const std::string_view ogg_opus = "OggS\x00\x02" "0123456789012345678901" "OpusHead"sv;
  std::vector<std::uint8_t> opus_bytes(ogg_opus.begin(), ogg_opus.end());
  EXPECT_EQ(sniff_codec("application/ogg", opus_bytes), AudioCodec::opus);

  const std::string hls_prefix = "#EXTM3U\n#EXT-X-VERSION:3\n";
  std::vector<std::uint8_t> hls_bytes(hls_prefix.begin(), hls_prefix.end());
  EXPECT_TRUE(looks_like_playlist("application/vnd.apple.mpegurl", "https://a/b.m3u8", hls_bytes));
  EXPECT_FALSE(looks_like_playlist("audio/mpeg", "https://a/live", mp3_sync));
}

static std::vector<std::uint8_t> make_id3v2_tag(
    std::uint8_t major,
    const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& frames) {
  std::vector<std::uint8_t> body;
  for (const auto& [fid, payload] : frames) {
    body.insert(body.end(), fid.begin(), fid.end());
    const std::size_t sz = payload.size();
    if (major == 4) {
      body.push_back(static_cast<std::uint8_t>((sz >> 21) & 0x7Fu));
      body.push_back(static_cast<std::uint8_t>((sz >> 14) & 0x7Fu));
      body.push_back(static_cast<std::uint8_t>((sz >> 7) & 0x7Fu));
      body.push_back(static_cast<std::uint8_t>(sz & 0x7Fu));
    } else {
      body.push_back(static_cast<std::uint8_t>((sz >> 24) & 0xFFu));
      body.push_back(static_cast<std::uint8_t>((sz >> 16) & 0xFFu));
      body.push_back(static_cast<std::uint8_t>((sz >> 8) & 0xFFu));
      body.push_back(static_cast<std::uint8_t>(sz & 0xFFu));
    }
    body.push_back(0);
    body.push_back(0);
    body.insert(body.end(), payload.begin(), payload.end());
  }
  const std::size_t bsz = body.size();
  std::vector<std::uint8_t> tag = {
      'I', 'D', '3', major, 0, 0,
      static_cast<std::uint8_t>((bsz >> 21) & 0x7Fu),
      static_cast<std::uint8_t>((bsz >> 14) & 0x7Fu),
      static_cast<std::uint8_t>((bsz >> 7) & 0x7Fu),
      static_cast<std::uint8_t>(bsz & 0x7Fu),
  };
  tag.insert(tag.end(), body.begin(), body.end());
  return tag;
}

PRADIO_TEST(stream, id3v2_metadata_and_large_id3_aac_sniffing) {
  // ID3v2.4 UTF-8 TIT2 + TPE1.
  std::vector<std::uint8_t> tpe1 = {3};  // UTF-8
  const std::string artist_s = "Boards of Canada";
  tpe1.insert(tpe1.end(), artist_s.begin(), artist_s.end());
  std::vector<std::uint8_t> tit2 = {3};
  const std::string title_s = "Roygbiv";
  tit2.insert(tit2.end(), title_s.begin(), title_s.end());

  const auto tag_v4 = make_id3v2_tag(4, {{"TPE1", tpe1}, {"TIT2", tit2}});
  const auto total = id3v2_total_size(tag_v4);
  EXPECT_TRUE(total.has_value());
  if (total) EXPECT_EQ(*total, tag_v4.size());

  const auto parsed = parse_id3v2_metadata(tag_v4);
  EXPECT_TRUE(parsed.has_value());
  if (parsed) {
    EXPECT_EQ(parsed->artist, "Boards of Canada");
    EXPECT_EQ(parsed->title, "Roygbiv");
    EXPECT_EQ(parsed->stream_title, "Boards of Canada - Roygbiv");
  }

  // ID3v2.3 TXXX JSON payload (common in HLS radio streams).
  std::vector<std::uint8_t> txxx = {0};  // ISO-8859-1
  const std::string desc = "info";
  txxx.insert(txxx.end(), desc.begin(), desc.end());
  txxx.push_back(0);
  const std::string json_val = R"({"artist":"Four Tet","title":"Baby"})";
  txxx.insert(txxx.end(), json_val.begin(), json_val.end());
  const auto tag_json = make_id3v2_tag(3, {{"TXXX", txxx}});
  const auto parsed_json = parse_id3v2_metadata(tag_json);
  EXPECT_TRUE(parsed_json.has_value());
  if (parsed_json) {
    EXPECT_EQ(parsed_json->artist, "Four Tet");
    EXPECT_EQ(parsed_json->title, "Baby");
    EXPECT_EQ(parsed_json->stream_title, "Four Tet - Baby");
  }

  // Large (>54 byte) ID3v2 prefix followed by ADTS AAC sync: truncated prefix must
  // return unknown (wait for more bytes) rather than misclassifying as MP3!
  std::vector<std::uint8_t> big_payload(80, 'A');
  big_payload[0] = 3;
  auto id3_aac = make_id3v2_tag(4, {{"TIT2", big_payload}});
  // Only feed the first 64 bytes -> tag incomplete -> must return unknown.
  EXPECT_EQ(sniff_codec("", std::span<const std::uint8_t>(id3_aac.data(), 64)),
            AudioCodec::unknown);
  // Append ADTS AAC sync after complete ID3 tag -> must detect AAC!
  id3_aac.push_back(0xFF);
  id3_aac.push_back(0xF1);
  id3_aac.push_back(0x50);
  id3_aac.push_back(0x80);
  EXPECT_EQ(sniff_codec("", id3_aac), AudioCodec::aac);
}

int main() { return pradio::tests::run(); }
