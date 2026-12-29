// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.recordings;
import pradio.audio.engine;

#include "tests.h"

namespace {

using namespace pradio;
using namespace pradio::recordings;

PRADIO_TEST(recordings, inspect_list_speed_resample_and_delete) {
  const auto tmp_dir =
      std::filesystem::temp_directory_path() /
      std::format("pradio-rec-test-{}", std::chrono::steady_clock::now().time_since_epoch().count());
  std::error_code ec;
  std::filesystem::create_directories(tmp_dir, ec);

  const auto wav_path = tmp_dir / "sample-3s.wav";
  const auto noise_path = tmp_dir / "notes.txt";
  {
    std::ofstream txt(noise_path);
    txt << "not a wav file";
  }

  // Write a real 3-second 48 kHz stereo PCM16 WAV via WavRecorder.
  {
    audio::WavRecorder rec;
    EXPECT_TRUE(rec.start(wav_path.string(), 0, 48000, 2));
    std::vector<float> one_sec(48000u * 2u, 0.0f);
    for (std::size_t i = 0; i < 48000u; ++i) {
      const float s = static_cast<float>(0.35 * std::sin(2.0 * std::numbers::pi * 440.0 * i / 48000.0));
      one_sec[i * 2u] = s;
      one_sec[i * 2u + 1u] = s;
    }
    EXPECT_TRUE(rec.append(one_sec));
    EXPECT_TRUE(rec.append(one_sec));
    EXPECT_TRUE(rec.append(one_sec));
    rec.stop();
  }

  // Inspect header metadata.
  const auto info = inspect_wav_file(wav_path);
  EXPECT_TRUE(info.has_value());
  if (info) {
    EXPECT_EQ(info->filename, "sample-3s.wav");
    EXPECT_EQ(info->duration_sec, 3);
    EXPECT_EQ(info->sample_rate, 48000);
    EXPECT_EQ(info->channels, 2);
    EXPECT_GT(info->size_bytes, 44);
  }

  // Directory listing ignores non-.wav files.
  const auto listed = list_recordings(tmp_dir);
  EXPECT_EQ(listed.size(), 1u);
  if (!listed.empty()) {
    EXPECT_EQ(listed[0].filename, "sample-3s.wav");
  }

  // WavReader speed resampling: 1.0x -> 144000 frames, 2.0x -> 72000 frames, 0.5x -> 288000 frames.
  auto count_frames_at_speed = [&](double speed) -> std::size_t {
    WavReader reader;
    EXPECT_TRUE(reader.open(wav_path, 48000));
    std::vector<float> buf;
    std::size_t total = 0;
    while (!reader.eof()) {
      const std::size_t n = reader.read_resampled_stereo(buf, 4096u, speed);
      if (n == 0u) break;
      for (float v : buf) {
        EXPECT_TRUE(std::isfinite(v));
      }
      total += n;
    }
    return total;
  };

  const std::size_t f_1x = count_frames_at_speed(1.0);
  const std::size_t f_2x = count_frames_at_speed(2.0);
  const std::size_t f_half = count_frames_at_speed(0.5);
  EXPECT_EQ(f_1x, 144000u);
  EXPECT_NEAR(static_cast<double>(f_2x), 72000.0, 8.0);
  EXPECT_NEAR(static_cast<double>(f_half), 288000.0, 8.0);

  // Verify waveform continuity across 8192-frame streaming chunk boundaries (non-zero RMS).
  {
    WavReader reader;
    EXPECT_TRUE(reader.open(wav_path, 48000));
    std::vector<float> buf;
    double sum_sq = 0.0;
    std::size_t samples = 0u;
    while (!reader.eof()) {
      const std::size_t n = reader.read_resampled_stereo(buf, 3000u, 1.25);
      if (n == 0u) break;
      for (float v : buf) {
        sum_sq += static_cast<double>(v) * static_cast<double>(v);
        ++samples;
      }
    }
    const double rms = std::sqrt(sum_sq / std::max<std::size_t>(1u, samples));
    // Expected RMS of 0.35 * sin(...) is 0.35 / sqrt(2) ~= 0.2475.
    EXPECT_NEAR(rms, 0.2475, 0.015);
  }

  // Non-WAV files are cleanly rejected by inspect_wav_file and WavReader.
  EXPECT_FALSE(inspect_wav_file(noise_path).has_value());
  {
    WavReader bad_reader;
    EXPECT_FALSE(bad_reader.open(noise_path, 48000));
    EXPECT_FALSE(bad_reader.is_open());
  }

  // Format helpers.
  EXPECT_EQ(format_duration(65), "01:05");
  EXPECT_EQ(format_duration(3661), "1:01:01");
  EXPECT_EQ(format_file_size(512), "512 B");
  EXPECT_TRUE(format_file_size(2048).find("KB") != std::string::npos);
  EXPECT_TRUE(format_file_size(2 * 1024 * 1024).find("MB") != std::string::npos);

  // Safe deletion removes file and fails cleanly on second attempt.
  EXPECT_TRUE(delete_recording(wav_path).has_value());
  EXPECT_FALSE(delete_recording(wav_path).has_value());
  EXPECT_TRUE(list_recordings(tmp_dir).empty());

  std::filesystem::remove_all(tmp_dir, ec);
}

}  // namespace

int main() { return pradio::tests::run(); }
