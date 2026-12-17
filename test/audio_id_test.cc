// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.audio_id;

import std;
import pradio.core;
import pradio.audio_id;

using namespace pradio;
using namespace pradio::audio_id;

PRADIO_TEST(audio_id, encode_wav_pcm16_header_and_samples) {
  // 2 samples at 16000 Hz: +0.5 -> 16383 (0x3FFF), -0.5 -> -16383 (0xC001)
  // plus out-of-range samples to confirm clamping: +2.0 -> 32767, -2.0 -> -32768.
  const std::array<float, 4> samples = {0.5f, -0.5f, 2.0f, -2.0f};
  const auto wav = encode_wav_pcm16(samples, 16000);

  constexpr std::size_t kHeaderSize = 44;
  constexpr std::size_t kDataSize = 4 * 2;
  EXPECT_EQ(wav.size(), kHeaderSize + kDataSize);

  // RIFF header fields.
  EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(wav.data()), 4), "RIFF");
  const auto read_u32_le = [&](std::size_t off) -> std::uint32_t {
    return static_cast<std::uint32_t>(wav[off]) |
           (static_cast<std::uint32_t>(wav[off + 1]) << 8) |
           (static_cast<std::uint32_t>(wav[off + 2]) << 16) |
           (static_cast<std::uint32_t>(wav[off + 3]) << 24);
  };
  const auto read_u16_le = [&](std::size_t off) -> std::uint16_t {
    return static_cast<std::uint16_t>(wav[off]) |
           static_cast<std::uint16_t>(wav[off + 1] << 8);
  };

  EXPECT_EQ(read_u32_le(4), static_cast<std::uint32_t>(kHeaderSize + kDataSize - 8));
  EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(wav.data() + 8), 4), "WAVE");
  EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(wav.data() + 12), 4), "fmt ");
  EXPECT_EQ(read_u32_le(16), 16u);          // PCM fmt chunk size
  EXPECT_EQ(read_u16_le(20), 1u);           // PCM format tag
  EXPECT_EQ(read_u16_le(22), 1u);           // mono channel
  EXPECT_EQ(read_u32_le(24), 16000u);       // sample rate
  EXPECT_EQ(read_u32_le(28), 32000u);       // byte rate = 16000 * 1 * 2
  EXPECT_EQ(read_u16_le(32), 2u);           // block align
  EXPECT_EQ(read_u16_le(34), 16u);          // bits per sample
  EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(wav.data() + 36), 4), "data");
  EXPECT_EQ(read_u32_le(40), static_cast<std::uint32_t>(kDataSize));

  // Little-endian PCM16 sample values.
  const auto read_i16_le = [&](std::size_t off) -> std::int16_t {
    const auto raw = read_u16_le(off);
    return static_cast<std::int16_t>(raw);
  };
  EXPECT_NEAR(read_i16_le(44), 16383, 2);
  EXPECT_NEAR(read_i16_le(46), -16383, 2);
  EXPECT_EQ(read_i16_le(48), 32767);
  EXPECT_EQ(read_i16_le(50), -32768);

  // Empty input still yields a valid 44-byte header.
  const auto empty_wav = encode_wav_pcm16({}, 16000);
  EXPECT_EQ(empty_wav.size(), kHeaderSize);
}

PRADIO_TEST(audio_id, base64_encode_rfc4648_vectors) {
  const auto encode_str = [](std::string_view s) {
    return base64_encode(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(s.data()), s.size()));
  };
  EXPECT_EQ(encode_str(""), "");
  EXPECT_EQ(encode_str("f"), "Zg==");
  EXPECT_EQ(encode_str("fo"), "Zm8=");
  EXPECT_EQ(encode_str("foo"), "Zm9v");
  EXPECT_EQ(encode_str("foob"), "Zm9vYg==");
  EXPECT_EQ(encode_str("fooba"), "Zm9vYmE=");
  EXPECT_EQ(encode_str("foobar"), "Zm9vYmFy");
  EXPECT_EQ(encode_str("Progressive Radio"), "UHJvZ3Jlc3NpdmUgUmFkaW8=");
}

PRADIO_TEST(audio_id, parse_audd_response) {
  const std::string matched = R"({
    "status": "success",
    "result": {
      "artist": "Tycho",
      "title": "Awake",
      "album": "Awake"
    }
  })";
  const auto res = parse_response(AudioIdProviderKind::audd, matched);
  EXPECT_TRUE(res.has_value());
  if (res) {
    EXPECT_TRUE(res->matched);
    EXPECT_EQ(res->artist, "Tycho");
    EXPECT_EQ(res->title, "Awake");
    EXPECT_EQ(res->album, "Awake");
    EXPECT_EQ(res->provider_name, "audd");
    EXPECT_TRUE(res->error.empty());
  }

  const std::string no_match = R"({"status":"success","result":null})";
  const auto nm = parse_response(AudioIdProviderKind::audd, no_match);
  EXPECT_TRUE(nm.has_value());
  if (nm) {
    EXPECT_FALSE(nm->matched);
  }

  const std::string err_resp = R"({"status":"error","error":{"error_code":901,"error_message":"Invalid API token"}})";
  EXPECT_FALSE(parse_response(AudioIdProviderKind::audd, err_resp).has_value());
}

PRADIO_TEST(audio_id, parse_acoustid_response) {
  const std::string payload = R"({
    "status": "ok",
    "results": [
      {
        "recordings": [
          {
            "title": "Instant Crush",
            "artists": [{"name": "Daft Punk"}, {"name": "Julian Casablancas"}],
            "releasegroups": [{"title": "Random Access Memories"}]
          }
        ]
      }
    ]
  })";
  const auto res = parse_response(AudioIdProviderKind::acoustid, payload);
  EXPECT_TRUE(res.has_value());
  if (res) {
    EXPECT_TRUE(res->matched);
    EXPECT_EQ(res->title, "Instant Crush");
    EXPECT_NE(res->artist.find("Daft Punk"), std::string::npos);
    EXPECT_EQ(res->album, "Random Access Memories");
    EXPECT_EQ(res->provider_name, "acoustid");
  }

  const std::string empty_results = R"({"status":"ok","results":[]})";
  const auto em = parse_response(AudioIdProviderKind::acoustid, empty_results);
  EXPECT_TRUE(em.has_value());
  if (em) {
    EXPECT_FALSE(em->matched);
  }

  const std::string bad_status = R"({"status":"error","error":{"message":"invalid fingerprint"}})";
  EXPECT_FALSE(parse_response(AudioIdProviderKind::acoustid, bad_status).has_value());
}

PRADIO_TEST(audio_id, parse_shazam_compatible_response) {
  // Full Shazam-like track envelope.
  const std::string shazam_track = R"({
    "track": {
      "title": "Midnight City",
      "subtitle": "M83",
      "sections": [
        {"metadata": [{"title": "Album", "text": "Hurry Up, We're Dreaming"}]}
      ]
    }
  })";
  const auto res1 = parse_response(AudioIdProviderKind::shazam_compatible, shazam_track);
  EXPECT_TRUE(res1.has_value());
  if (res1) {
    EXPECT_TRUE(res1->matched);
    EXPECT_EQ(res1->title, "Midnight City");
    EXPECT_EQ(res1->artist, "M83");
    EXPECT_EQ(res1->provider_name, "shazam_compatible");
  }

  // Flat custom endpoint response.
  const std::string flat = R"({"artist":"Air","title":"La Femme d'Argent","album":"Moon Safari"})";
  const auto res2 = parse_response(AudioIdProviderKind::shazam_compatible, flat);
  EXPECT_TRUE(res2.has_value());
  if (res2) {
    EXPECT_TRUE(res2->matched);
    EXPECT_EQ(res2->artist, "Air");
    EXPECT_EQ(res2->title, "La Femme d'Argent");
    EXPECT_EQ(res2->album, "Moon Safari");
  }

  // Nested result envelope.
  const std::string nested = R"({"result":{"artist":"Bonobo","title":"Cirrus","album":"The North Borders"}})";
  const auto res3 = parse_response(AudioIdProviderKind::shazam_compatible, nested);
  EXPECT_TRUE(res3.has_value());
  if (res3) {
    EXPECT_TRUE(res3->matched);
    EXPECT_EQ(res3->artist, "Bonobo");
    EXPECT_EQ(res3->title, "Cirrus");
    EXPECT_EQ(res3->album, "The North Borders");
  }

  // Invalid JSON returns error.
  EXPECT_FALSE(parse_response(AudioIdProviderKind::shazam_compatible, "{broken").has_value());
}

int main() { return pradio::tests::run(); }
