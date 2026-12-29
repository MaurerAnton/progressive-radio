// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.json;
import pradio.audio.engine;

#include "tests.h"

using namespace pradio;
using namespace pradio::audio;

static std::vector<std::uint8_t> read_binary_file(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)),
                                 std::istreambuf_iterator<char>());
  return data;
}

static std::uint16_t read_u16_le(std::span<const std::uint8_t> buf, std::size_t off) {
  return static_cast<std::uint16_t>(buf[off] | (static_cast<std::uint16_t>(buf[off + 1]) << 8));
}

static std::uint32_t read_u32_le(std::span<const std::uint8_t> buf, std::size_t off) {
  return static_cast<std::uint32_t>(buf[off]) |
         (static_cast<std::uint32_t>(buf[off + 1]) << 8) |
         (static_cast<std::uint32_t>(buf[off + 2]) << 16) |
         (static_cast<std::uint32_t>(buf[off + 3]) << 24);
}

PRADIO_TEST(recorder, wav_header_clamping_and_exact_duration_limit) {
  const auto path = std::filesystem::temp_directory_path() / "pradio_rec_limit_test.wav";
  std::error_code ec;
  std::filesystem::remove(path, ec);

  WavRecorder rec;
  // 8000 Hz stereo, max 1 second => 8000 frames => 32000 PCM bytes.
  EXPECT_TRUE(rec.start(path.string(), 1, 8000, 2));
  EXPECT_TRUE(rec.is_recording());

  // First chunk: 4 frames including edge/NaN/clipping values.
  const std::vector<float> edge_chunk = {
      0.0f, 1.0f,
      -1.0f, 2.5f,
      -3.0f, std::numeric_limits<float>::quiet_NaN(),
      std::numeric_limits<float>::infinity(), 0.5f,
  };
  EXPECT_TRUE(rec.append(edge_chunk));
  EXPECT_TRUE(rec.is_recording());

  // Second chunk: 12000 frames (exceeds remaining 7996 frames -> must auto-finalize at 8000).
  std::vector<float> filler(12000u * 2u, 0.25f);
  EXPECT_FALSE(rec.append(filler));
  EXPECT_FALSE(rec.is_recording());
  EXPECT_EQ(rec.bytes_written(), 8000u * 2u * 2u);

  const auto bytes = read_binary_file(path);
  std::filesystem::remove(path, ec);

  EXPECT_EQ(bytes.size(), 44u + 32000u);
  if (bytes.size() >= 60u) {
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(bytes.data()), 4), "RIFF");
    EXPECT_EQ(read_u32_le(bytes, 4), 36u + 32000u);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(bytes.data() + 8), 8), "WAVEfmt ");
    EXPECT_EQ(read_u32_le(bytes, 16), 16u);
    EXPECT_EQ(read_u16_le(bytes, 20), 1u);       // PCM
    EXPECT_EQ(read_u16_le(bytes, 22), 2u);       // Stereo
    EXPECT_EQ(read_u32_le(bytes, 24), 8000u);    // Sample rate
    EXPECT_EQ(read_u32_le(bytes, 28), 32000u);   // Byte rate
    EXPECT_EQ(read_u16_le(bytes, 32), 4u);       // Block align
    EXPECT_EQ(read_u16_le(bytes, 34), 16u);      // Bits per sample
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(bytes.data() + 36), 4), "data");
    EXPECT_EQ(read_u32_le(bytes, 40), 32000u);

    const auto s0 = static_cast<std::int16_t>(read_u16_le(bytes, 44));
    const auto s1 = static_cast<std::int16_t>(read_u16_le(bytes, 46));
    const auto s2 = static_cast<std::int16_t>(read_u16_le(bytes, 48));
    const auto s3 = static_cast<std::int16_t>(read_u16_le(bytes, 50));
    const auto s4 = static_cast<std::int16_t>(read_u16_le(bytes, 52));
    const auto s5 = static_cast<std::int16_t>(read_u16_le(bytes, 54));
    const auto s6 = static_cast<std::int16_t>(read_u16_le(bytes, 56));
    EXPECT_EQ(s0, 0);
    EXPECT_EQ(s1, 32767);
    EXPECT_EQ(s2, -32767);
    EXPECT_EQ(s3, 32767);   // 2.5f clamped
    EXPECT_EQ(s4, -32767);  // -3.0f clamped
    EXPECT_EQ(s5, 0);       // NaN -> 0
    EXPECT_EQ(s6, 0);       // Inf -> 0
  }
}

PRADIO_TEST(recorder, unlimited_mode_and_settings_json_roundtrip) {
  const auto path = std::filesystem::temp_directory_path() / "pradio_rec_unlim_test.wav";
  std::error_code ec;
  std::filesystem::remove(path, ec);

  WavRecorder rec;
  EXPECT_TRUE(rec.start(path.string(), 0, 1000, 1));
  std::vector<float> one_sec(1000, 0.1f);
  EXPECT_TRUE(rec.append(one_sec));
  EXPECT_TRUE(rec.append(one_sec));
  EXPECT_TRUE(rec.append(one_sec));
  EXPECT_TRUE(rec.is_recording());
  EXPECT_EQ(rec.elapsed_sec(), 3);
  rec.stop();
  EXPECT_FALSE(rec.is_recording());

  const auto bytes = read_binary_file(path);
  std::filesystem::remove(path, ec);
  EXPECT_EQ(bytes.size(), 44u + 3000u * 2u);
  if (bytes.size() >= 44u) {
    EXPECT_EQ(read_u32_le(bytes, 40), 6000u);
  }

  // Verify Unlimited (record_duration_sec == 0) survives JSON serialization/parsing.
  AppSettings s;
  s.audio.record_duration_sec = 0;
  const std::string encoded = json::serialize_settings(s);
  const auto decoded = json::parse_settings(encoded);
  EXPECT_TRUE(decoded.has_value());
  if (decoded) {
    EXPECT_EQ(decoded->audio.record_duration_sec, 0);
  }
}

int main() { return pradio::tests::run(); }
