// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.playlist;

#include "tests.h"

using namespace pradio;
using namespace pradio::playlist;

PRADIO_TEST(playlist, m3u_parse_and_export_round_trip) {
  const std::string m3u =
      "#EXTM3U\r\n"
      "#EXTINF:-1 group-title=\"Electronic\" tvg-logo=\"https://img.test/a.png\",Deep Signal\r\n"
      "https://radio.test/deep.mp3\r\n"
      "# comment line\r\n"
      "https://radio.test/plain.aac\r\n";
  const auto entries = parse_m3u(m3u);
  EXPECT_EQ(entries.size(), 2u);
  EXPECT_EQ(entries[0].title, "Deep Signal");
  EXPECT_EQ(entries[0].url, "https://radio.test/deep.mp3");
  EXPECT_EQ(entries[0].group, "Electronic");
  EXPECT_EQ(entries[0].logo_url, "https://img.test/a.png");
  EXPECT_EQ(entries[1].url, "https://radio.test/plain.aac");

  std::vector<Station> stations;
  stations.push_back(Station{
      .id = "s1",
      .name = "Deep Signal",
      .stream_url = "https://radio.test/deep.mp3",
      .favicon_url = "https://img.test/a.png",
  });
  const std::string exported = export_m3u(stations, "Favorites");
  const auto reparsed = parse_m3u(exported);
  EXPECT_EQ(reparsed.size(), 1u);
  EXPECT_EQ(reparsed[0].title, "Deep Signal");
  EXPECT_EQ(reparsed[0].url, "https://radio.test/deep.mp3");
}

PRADIO_TEST(playlist, pls_sorted_entries) {
  const std::string pls =
      "[playlist]\n"
      "File2=https://radio.test/two.mp3\n"
      "Title2=Second Stream\n"
      "File1=https://radio.test/one.aac\n"
      "Title1=First Stream\n"
      "NumberOfEntries=2\n";
  const auto entries = parse_pls(pls);
  EXPECT_EQ(entries.size(), 2u);
  EXPECT_EQ(entries[0].title, "First Stream");
  EXPECT_EQ(entries[0].url, "https://radio.test/one.aac");
  EXPECT_EQ(entries[1].title, "Second Stream");
  EXPECT_EQ(entries[1].url, "https://radio.test/two.mp3");
}

PRADIO_TEST(playlist, resolve_urls) {
  EXPECT_EQ(resolve_url("https://cdn.example/hls/master.m3u8", "seg/001.ts"),
            "https://cdn.example/hls/seg/001.ts");
  EXPECT_EQ(resolve_url("https://cdn.example/a/b/master.m3u8", "../c/live.m3u8"),
            "https://cdn.example/a/c/live.m3u8");
  EXPECT_EQ(resolve_url("https://cdn.example/hls/master.m3u8", "/root/audio.ts"),
            "https://cdn.example/root/audio.ts");
  EXPECT_EQ(resolve_url("https://cdn.example/hls/master.m3u8", "//mirror.example/x.ts"),
            "https://mirror.example/x.ts");
  EXPECT_EQ(resolve_url("https://cdn.example/hls/master.m3u8", "http://other.test/a.ts"),
            "http://other.test/a.ts");
}

PRADIO_TEST(playlist, hls_master_and_media) {
  const std::string master =
      "#EXTM3U\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=128000,CODECS=\"mp4a.40.2\"\n"
      "audio_128/index.m3u8\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS=\"mp4a.40.5\"\n"
      "audio_64/index.m3u8\n";
  const auto hm = parse_hls(master, "https://stream.test/live/master.m3u8");
  EXPECT_TRUE(hm.is_master);
  EXPECT_EQ(hm.variants.size(), 2u);
  EXPECT_EQ(hm.variants[0].bandwidth, 128000);
  EXPECT_EQ(hm.variants[0].uri, "https://stream.test/live/audio_128/index.m3u8");

  const std::string media =
      "#EXTM3U\n"
      "#EXT-X-TARGETDURATION:6\n"
      "#EXT-X-MEDIA-SEQUENCE:100\n"
      "#EXTINF:5.5,\n"
      "seg100.ts\n"
      "#EXTINF:6.0,\n"
      "seg101.ts\n"
      "#EXT-X-ENDLIST\n";
  const auto pl = parse_hls(media, "https://stream.test/live/audio_128/index.m3u8");
  EXPECT_FALSE(pl.is_master);
  EXPECT_TRUE(pl.end_list);
  EXPECT_EQ(pl.media_sequence, 100u);
  EXPECT_EQ(pl.segments.size(), 2u);
  EXPECT_EQ(pl.segments[0].sequence, 100u);
  EXPECT_EQ(pl.segments[1].sequence, 101u);
  EXPECT_EQ(pl.segments[1].uri, "https://stream.test/live/audio_128/seg101.ts");
}

PRADIO_TEST(playlist, mpeg_ts_pat_pmt_pes_audio_extraction) {
  auto make_ts = [](std::uint16_t pid, bool pusi, const std::vector<std::uint8_t>& payload) {
    std::vector<std::uint8_t> pkt(188, 0xFF);
    pkt[0] = 0x47;
    pkt[1] = static_cast<std::uint8_t>((pusi ? 0x40 : 0x00) | ((pid >> 8) & 0x1F));
    pkt[2] = static_cast<std::uint8_t>(pid & 0xFF);
    pkt[3] = 0x10;  // payload only
    for (std::size_t i = 0; i < payload.size() && (4 + i) < 188; ++i) {
      pkt[4 + i] = payload[i];
    }
    return pkt;
  };

  // PAT pointing program 1 -> PMT PID 0x0100.
  const std::vector<std::uint8_t> pat_payload = {
      0x00,        // pointer field
      0x00,        // table_id = PAT
      0xB0, 0x0D,  // section_length = 13
      0x00, 0x01,  // transport_stream_id
      0xC1, 0x00, 0x00,
      0x00, 0x01,  // program_number = 1
      0xE1, 0x00,  // PMT PID = 0x0100
      0x00, 0x00, 0x00, 0x00,
  };
  // PMT declaring ADTS AAC (stream_type 0x0F) on elementary PID 0x0101.
  const std::vector<std::uint8_t> pmt_payload = {
      0x00,        // pointer field
      0x02,        // table_id = PMT
      0xB0, 0x12,  // section_length = 18
      0x00, 0x01,  // program_number
      0xC1, 0x00, 0x00,
      0xE1, 0x01,  // PCR PID
      0xF0, 0x00,  // program_info_length = 0
      0x0F,        // stream_type = ADTS AAC
      0xE1, 0x01,  // elementary_PID = 0x0101
      0xF0, 0x00,  // ES_info_length = 0
      0x00, 0x00, 0x00, 0x00,
  };
  // PES packet with 9-byte header + synthetic ADTS AAC audio payload.
  const std::vector<std::uint8_t> audio_es = {0xFF, 0xF1, 0x50, 0x80, 0x01, 0x1F, 0xFC, 0xDE, 0xAD, 0xBE, 0xEF};
  std::vector<std::uint8_t> pes = {0x00, 0x00, 0x01, 0xC0, 0x00, 0x00, 0x80, 0x00, 0x00};
  pes.insert(pes.end(), audio_es.begin(), audio_es.end());

  std::vector<std::uint8_t> stream;
  auto append = [&](const std::vector<std::uint8_t>& p) { stream.insert(stream.end(), p.begin(), p.end()); };
  append(make_ts(0x0000, true, pat_payload));
  append(make_ts(0x0100, true, pmt_payload));
  append(make_ts(0x0101, true, pes));

  MpegTsAudioDemuxer demux;
  // Split mid-packet to test buffering across chunks.
  const auto out1 = demux.push(std::span<const std::uint8_t>(stream.data(), 250));
  const auto out2 = demux.push(std::span<const std::uint8_t>(stream.data() + 250, stream.size() - 250));
  std::vector<std::uint8_t> combined = out1;
  combined.insert(combined.end(), out2.begin(), out2.end());

  EXPECT_EQ(demux.detected_codec(), AudioCodec::aac);
  EXPECT_GE(combined.size(), audio_es.size());
  if (combined.size() >= audio_es.size()) {
    for (std::size_t i = 0; i < audio_es.size(); ++i) {
      EXPECT_EQ(combined[i], audio_es[i]);
    }
  }
}

int main() { return pradio::tests::run(); }
