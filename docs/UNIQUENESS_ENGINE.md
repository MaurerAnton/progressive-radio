<!-- SPDX-License-Identifier: AGPL-3.0-only -->
# Audio Uniqueness Engine, Audio ID & Smart Auto-Switch

Progressive Radio detects whether a live stream is playing genuinely **unique** audio (unheard music or shows) versus repeated tracks, station jingles, loops, silence, or commercial breaks — either purely **algorithmically**, via an **LLM agent** (cloud, local server, or embedded `llama.cpp` GGUF), or in **Hybrid** mode — and can identify unknown tracks on demand via an external **Audio Identification API**.

## 1. Algorithmic DSP & Acoustic Fingerprinting (`pradio.dsp`, `pradio.fingerprint`)

1. **Mono 8 kHz Downsampling**: Incoming decoded stereo/mono float32 PCM at any sample rate (e.g., 44.1 kHz, 48 kHz) is downmixed, anti-alias low-pass filtered, and resampled to mono 8,000 Hz.
2. **Short-Time Spectral Analysis**: 1024-sample Hann-windowed frames (128 ms) stepped every 256 samples (32 ms hop) are transformed via a pure-C++26 iterative radix-2 FFT.
3. **Dense Differential Sub-Fingerprints (Haitsma-Kalker)**: Spectral energy is integrated across 33 log-spaced Bark bands (120–3600 Hz). Each frame yields a 32-bit sub-fingerprint encoding the sign of the 2D time-frequency energy difference, invariant to overall gain and mild EQ/codec distortion.
4. **Sparse Constellation Landmarks (Wang/Shazam)**: Local 3×3 time-frequency spectral peaks (up to 6 per frame) are paired with anchor-target neighbors to form 32-bit landmark hashes indexed in an inverted hash table. During evaluation, a time-delta histogram `(query_frame - stored_frame)` identifies aligned repeats even when offset in time.
5. **Acoustic Descriptors & Loop Detection**: Each analysis window (~5.1 s, 50% overlap) computes RMS dBFS, silence ratio, zero-crossing rate, spectral flatness, spectral flux, and sub-fingerprint autocorrelation across lags 0.8–3.8 s (`loop_periodicity`) to catch repetitive jingles or looped bumpers without metadata. Quiet musical audio (e.g., a -35 dBFS tone) is not classified as silence; only genuine near-zero dead-air frames (`rms_db < -45 dB`) are flagged silent, so intentional quiet passages in tracks are preserved.
6. **ICY Metadata Normalization & Fuzzy Matching**: `StreamTitle` values are normalized (stripping parentheticals like `(Radio Edit)` or `[Live]`), compared against a rolling 128-track history via a Levenshtein + trigram Jaccard blend, and checked against customizable ad/promo keyword rules.
7. **Persistent Vault**: Heard fingerprint blocks are stored in a compact versioned binary file (`fingerprints.bin`, `PRFP` magic v1, atomic write) with configurable LRU capacity.

## 2. Live Audio Identification API (`pradio.audio_id`)

When an unknown, advertiser-free, or unnamed track needs identification:

- **PCM Capture & Encoding**: The audio engine maintains a lightweight 16 kHz mono capture ring buffer; `encode_wav_pcm16` wraps the latest `sample_seconds` (3–15 s) in a standard 44-byte RIFF/WAVE PCM16 mono header and `base64_encode` encodes it for HTTP transport.
- **Supported Providers**:
  - `audd` — AudD API (`https://api.audd.io/`), parses `status: "success"` `result` objects (`artist`, `title`, `album`).
  - `acoustid` — AcoustID lookup (`https://api.acoustid.org/v2/lookup`), extracts the top matching recording title, joined artists, and release group album.
  - `shazam_compatible` — Custom Shazam-compatible HTTP endpoints accepting JSON payloads (`audio_wav_base64`, `sample_rate`, `channels`, `station_name`, `icy_title`), with flexible parsing for nested `track` objects, flat `{artist,title,album}` payloads, or `result` envelopes.
- **Auto-Identify**: When `auto_identify_on_unknown` is enabled, the controller can trigger identification automatically once the algorithmic engine flags an unknown track.

## 3. Optional LLM Agent (`pradio.agent`, `pradio.local_llm`)

When `UniquenessMode::llm` or `UniquenessMode::hybrid` is selected:

- **Cloud & Local Server Providers**: Supports any **OpenAI-compatible** endpoint (`POST <base>/chat/completions`, `Authorization: Bearer <key>`) and **Anthropic-compatible** endpoint (`POST <base>/messages`, `x-api-key`, `anthropic-version: 2023-06-01`), plus custom HTTP headers and custom system prompts. Works with Ollama/llama.cpp local servers (`LocalAiProfile::local_server`).
- **Embedded `llama.cpp` GGUF (`LocalAiProfile::embedded_llama`)**: The optional `arm64-v8a-llama` Android APK embeds `llama.cpp` to run quantized GGUF models directly on-device via CPU without any external server.
- **Low-RAM Compatibility (`LocalAiProfile::low_ram_compat`)**: Returns a deterministic local acoustic verdict directly from `AcousticFeatures` and candidate probes without making network calls or allocating large buffers, making LLM/Hybrid mode usable on low-memory devices.
- **Context Sent**: Current station metadata, recent ICY track history, acoustic telemetry (`novelty_score`, `hamming_similarity_max`, `landmark_hit_ratio`, spectral descriptors, `loop_periodicity`, heuristic type), and probed candidate stations from the active Favorites Folder.
- **Structured Verdict**: Parses strict JSON (`is_unique`, `confidence`, `content_type`, `reason`, `recommended_station_id`), tolerating markdown code fences and rejecting any hallucinated station ID not present in the active folder candidates.
- **Budget & Fallback**: Enforces `min_interval_sec`, `max_requests_per_hour`, and `max_requests_per_day`, tracks prompt/completion token usage, and seamlessly falls back to the algorithmic engine whenever offline, unconfigured, over budget, or when embedded inference is unavailable.

## 4. Favorites-Folder Prober & Auto-Switch Policy (`pradio.probe`, `pradio.autoswitch`)

- **Background Probing**: Periodically peeks other stations inside the user's selected Favorites Folder without interrupting live playback. Supports fast ICY-only peeks (Data Saver mode) or short N-second acoustic peeks (capped at 12 s / 384 KB).
- **Stability Guardrails**:
  - `min_listen_sec` prevents leaving a newly tuned station too quickly.
  - `switch_cooldown_sec` rate-limits automatic switches.
  - `confirm_checks` requires consecutive non-unique checks (bypassed immediately for high-confidence explicit ads/repeats).
  - `silence_skip_enabled` defaults to `false` in v0.3.0 so `ContentType::silence` decisions never trigger auto-switch and intentional artistic pauses in tracks are preserved. When `silence_skip_enabled` is explicitly set to `true`, sustained dead-air `ContentType::silence` becomes eligible to switch only after `confirm_checks` confirmation checks complete.
  - `hysteresis_margin` requires a candidate to beat the threshold by a clear margin.
  - `recent_ban_sec` prevents flip-flopping back to recently left stations.
  - **Manual Overrides**: *Mark as Heard* records the current window immediately into the vault; *Pin Track* locks the player onto the current station/track until unpinned or expired.
