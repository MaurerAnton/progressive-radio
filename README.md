<!-- SPDX-License-Identifier: AGPL-3.0-only -->
# Progressive Radio

An Android-first, cross-platform internet radio player written in pure **C++26 modules** (`import std;`), built on the [mux](https://github.com/j4niwzis/mux) stack (**clang 23 + libc++**, **CMake 4 + Ninja**, **cmake-everywhere**, **SDL3**, **Skia via skiff**, and **zero-Java/zero-Gradle Android packaging**).

Licensed strictly under **AGPL-3.0-only**. Zero ads, zero telemetry, zero tracking.

## What's New in v1.0.0

- **Recently Played Stations & Instant Library Search** — Tracks the 12 most recently listened stations (including stations played directly from Explore or History, deduplicated by ID/URL, persisted in `library.json` and full JSON backups) with one-tap quick-play and Clear controls across Desktop, Android, Web, and native iOS UIKit. Adds multi-token case-insensitive library search filtering across station name, genre tags, country, language, codec, and stream URL across the entire saved library.
- **Live Stereo Peak VU Meter & DSP Status Telemetry** — Real-time lock-free L/R output peak meters (native SDL/CoreAudio post-FX and WebAudio `AnalyserNode`) plus an active DSP FX summary badge (`EQ`, `AGC`, `DRC`) on Now Playing across Skiff and native iOS UIKit.
- **Constant-Memory Streaming WAV Replay & Full Web/WASM Parity** — Upgrades `WavReader` to constant-memory (`~96 KB`) windowed file streaming so multi-hour recordings play smoothly on low-RAM mobile devices, eliminates headless audio busy-spin, and replaces the Web local WAV stub with full browser `Blob`/`URL.createObjectURL` WAV playback with live `0.5x`–`2.0x` speed control through the WebAudio FX chain.
- **End-to-End Integration Test Suite (21 CTest Suites)** — Adds `pradio-app_workflow-test` verifying multi-module sessions end-to-end (recent stations MRU/dedup/backup, multi-token library search, scheduled recording -> WAV capture -> streaming 1.5x replay -> EQ/AGC/DRC/limiter mastering -> deletion, and radio alarm -> fade curve -> offline fallback chime synthesis).

## What's New in v0.9.0

- **Radio Alarm Clock & Scheduled Recordings (`pradio.scheduler`)** — Full alarm clock with weekday masks (`Once`, `Daily`, `Weekdays`, `Weekends`, custom day sets), smooth wake-up volume fade-in, `Snooze` / `Dismiss` banner on both Skiff and native iOS UIKit, and an offline synthesized 48 kHz harmonic fallback chime if a radio stream cannot connect within 10 seconds. Scheduled recordings automatically tune and capture WAV streams for a chosen duration and auto-disable one-shots after completion.
- **Recordings Manager with 0.5x–2.0x Replay (`pradio.recordings`)** — Scans saved WAV recordings with exact RIFF header duration/size inspection, supports in-app local playback through the full EQ/AGC/DRC DSP chain with live `0.5x`–`2.0x` speed resampling, deletion, and native iOS `UIActivityViewController` file sharing.
- **Full JSON Backup & Restore + Library Power Tools** — Versioned single-file JSON backup/restore preserving all settings, EQ curves, per-station gains, folders, saved stations, track history, alarms, and scheduled recordings; folder rename & delete, station name/URL editing, station reordering (Up/Down and iOS leading/trailing swipe actions), and one-tap Copy/Share of active station & track info.
- **Complete Native iOS/iPadOS UIKit Parity** — Adds Neural Translation settings, Alarms & Schedules management, Recordings Manager with speed control and WAV sharing, Track History replay sheet, Share sheet, Folder Rename/Delete, Station Edit/Reorder, and Full Backup Export/Import to the native UIKit app.
- **Expanded Verification Suite** — 20 offline C++26 CTest suites covering scheduler, recordings/speed-resampler, backup/restore, 5-band biquad DSP/AGC/DRC/limiter, recorder, translation, HLS MPEG-TS, ID3v2/AAC, multithreaded fingerprint vault, and more.

## What's New in v0.8.0

- **Pro Audio DSP Pipeline (`pradio.audio.fx`)** — Real-time double-precision DF2T RBJ biquad 5-band graphic equalizer (`60 Hz`, `230 Hz`, `910 Hz`, `3.6 kHz`, `14 kHz`) with 8 named presets (`Flat`, `Bass Boost`, `Vocal / Radio`, `Rock`, `Jazz`, `Classical`, `Electronic`, `Late Night`) plus custom per-band tuning, per-station gain trim (`-12..+12 dB`), AGC loudness normalization (`-16 dBFS` target with fast 15 ms noise gate), DRC / Night Mode compressor (`Off`, `Gentle`, `Night Mode`), and soft-knee peak limiter (`< 0.99`) with `NaN`/`Inf` sanitization across desktop, Android, iOS, and WebAudio.
- **Native Desktop Media Controls** — Full Linux **MPRIS2** over session D-Bus (dynamic `dlopen("libdbus-1.so.3")`, zero build-time `libdbus-dev` dependency), macOS Control Center `MPNowPlayingInfoCenter` + `MPRemoteCommandCenter` (`media_macos.m`), and Windows Core Audio (`IAudioEndpointVolume`) + global hardware media-key hotkeys.

## What's New in v0.7.0 & v0.6.0

- **Core Reliability & Hardening (v0.7.0)** — Fixed unit test harness macro double-evaluation and verified all 16 suites end-to-end; fixed HLS MPEG-TS PAT/PMT section offset and unbounded PES emission plus quoted M3U attribute parsing; hardened thread safety across `FingerprintVault`, audio decoding, translation workers, Android JNI/DEX, and iOS bridge.
- **Stream Recording, Lock-Screen Controls & Neural Translation (v0.6.0)** — Added configurable-duration 48 kHz PCM16 WAV stream recording (`Unlimited` to `60 min`), Android/iOS/Web lock-screen & notification media transport controls, and LLM-powered station/track metadata translation + STT-backed live stream speech translation.

## What's New in v0.5.0

- **Issue #5 Fixes & UX Overhaul** — Hardened silence-skipping with near-zero dead-air thresholds and confidence gating; fixed repeated Audio ID runs with deduplicated auto-identify, persistent track log with replay/clear, and clearer recognition status; fixed Settings toggle labels and live TextBox Apply buttons for LLM API, Audio ID, and Announcer; bundled Noto Sans Arabic and Tifinagh fallbacks so Egyptian/Algerian station text renders properly across desktop, Android, iOS, and web; fixed Folders/Explore top alignment; redesigned Explore with collapsed country/language/tag pickers plus min-votes filter and expanded sorting (`Most Clicked`, `Country A-Z`, `Language A-Z`, `Codec A-Z`, `Surprise`); made `Check AI` work in every mode with visible progress/verdict feedback; added Android portrait lock and full-redraw handling on resume/expose to prevent duplicated screen chunks after Smart Lock unlock; moved audio DSP off the stream worker and avoided tearing down inactive pages to reduce AI-tab lag and audio stutter.
- **Prior v0.4.0 Foundation & Directory Upgrade** — See the v0.4.0 notes below for the native iPadOS 15 / iOS 15 UIKit app, Android lock-screen playback, full global radio-browser.info catalog with offline faceted Explore, smooth volume/sleep controls, and cross-platform polish.

## What's New in v0.4.0

- **Native iPadOS 15 / iOS 15 UIKit App** — Ships a clean-room native UIKit app targeting iPadOS 15 / iOS 15 backed by the shared pure-C++26 `pradio_core`, `pradio_net`, and `pradio_audio` libraries through a dedicated C ABI bridge (`pradio_ios_bridge`), using `AVAudioEngine`, `AVAudioSession`, Lock Screen `MPNowPlayingInfoCenter`, and `AVSpeechSynthesizer`. The unsigned IPA is sideloadable via TrollStore on iPadOS 15 or Sideloadly / AltStore / SideStore.
- **Uninterrupted Android Lock-Screen Playback** — Adds Android's zero-Java pure C++26 DEX `PlaybackService` (`foregroundServiceType="mediaPlayback"` + `MediaSession`) for uninterrupted lock-screen playback, alongside native hardware volume key pass-through.
- **Smooth Audio, Sleep Timer & Settings UI Polish** — Non-destructive audio backpressure with a 15 ms de-clicker eliminates stream buffer glitches without dropping audio; relative -5%/+5% volume adjustment (`AdjustVolume`), faster external volume polling (~80 ms) with 90 ms echo suppression, smooth sub-step software trim gain across coarse Android hardware volume steps, and instant iOS `AVAudioSession.outputVolume` sync keep volume control fluid; the Material 3 `VolumeSlider` features a circular thumb with smooth in-place updates; custom sleep timers open a modal alarm-clock-style picker popup (hours 0-12, 5-minute steps, quick presets, Set/Cancel) on both native UIKit iOS and Skiff/Skia UI; fixed-layout Settings toggle rows and equal-width option segments prevent layout shift when toggling controls; and silence-skipping is disabled by default to preserve intentional artistic pauses in tracks.
- **Full Global Directory Catalog & Offline Faceted Explorer** — Integrates the complete radio-browser.info directory (~69,642 stations, 235 countries, 633 languages, 12,330 tags) with mirror failover (`all`, `de1`, `de2`, `fi1`), background 1000-station pagination sync deduplicated by UUID and sorted by name, and an atomic disk cache at `<cache_dir>/radio_browser_catalog.json` (24-hour freshness check, instant load on startup). Both the Skia/Skiff and native iOS UIKit Explore screens provide instant offline filtering, pagination, and "Load More" with searchable full pickers for all 235 countries, 633 languages, and 1000+ tags on iOS plus expandable facet rows on desktop/web, along with country ISO codes, codec (`MP3`/`AAC`/`AAC+`/`OGG`/`FLAC`/`HLS`), minimum bitrate, HTTPS-only streams, comma-separated multi-tag AND filters, free-text queries, and sorting (`votes`, `clickcount`, `name`, `bitrate`).
- **Prior v0.2.0 Foundation** — Includes the expanded 27-station international starter library across 5 folders, live Audio Identification API (AudD, AcoustID, Shazam-compatible), embedded `llama.cpp` `arm64-v8a-llama` Android APK & local AI profiles, and reliable HTTP `Host` header / stream-gain handling.

## Highlights

- **Pure C++26 Module Architecture** — Built from one portable C++26 source tree using `import std;`, `#embed` fonts, CMake platform overlays (no `#if` platform spaghetti in shared modules), and zero Java/Kotlin/Gradle/Rust/Electron toolchains.
- **Android-First Material Design 3 UI** — Clean-room Material Design 3 interface with an OKLab tonal palette generator (8 seed presets, 4 palette styles, Dark/Light modes), responsive mobile bottom navigation bar (`< 720dp`) / desktop-tablet navigation rail (`>= 720dp`), persistent mini-player bar, smooth Material 3 `VolumeSlider` with a circular thumb and in-place updates, `-5%`/`+5%` relative volume buttons, live 24-bar audio spectrum visualizer, background playback with system or app volume control, a modal alarm-clock-style custom sleep timer picker, and fixed-size Settings toggle rows with equal-width option segments that avoid layout shift.
- **Curated Global Radio Library & Full Directory Catalog** — Ships with 27 verified international stations grouped across 5 folders (`Favorites`, `Electronic & Chill`, `Jazz & Classical`, `Indie & Eclectic`, `News & World`), plus the full mirror-resilient `radio-browser.info` directory (~69,642 stations, 235 countries, 633 languages, 12,330 tags across `all`, `de1`, `de2`, `fi1`). Full-catalog pagination sync (1000-station pages, UUID deduplication, name ordering) caches atomically to `<cache_dir>/radio_browser_catalog.json` with a 24-hour freshness check and instant startup load, enabling offline faceted filtering by country (with ISO codes), language, tag, codec (`MP3`/`AAC`/`AAC+`/`OGG`/`FLAC`/`HLS`), minimum bitrate, HTTPS-only, comma-separated multi-tag AND, and free-text query, with searchable full pickers for all 235 countries, 633 languages, and 1000+ tags on iOS and expandable facet rows on desktop/web, plus instant sorting (`votes`, `clickcount`, `name`, `bitrate`), pagination, and "Load More" in both the Skia/Skiff and native iOS UIKit Explore screens.
- **Live Audio Identification (`pradio.audio_id`)** — Captures the latest seconds of decoded stream audio at 16 kHz mono, encodes a compact RIFF/WAVE PCM16 clip, Base64-encodes it, and queries AudD, AcoustID, or any Shazam-compatible endpoint to resolve unknown tracks without interrupting playback.
- **Algorithmic Audio Uniqueness & Acoustic Fingerprinting** — Real-time pure-C++26 DSP pipeline (8 kHz anti-aliased downsampler, 1024-point radix-2 FFT, 33 log-spaced Bark bands, Haitsma-Kalker 32-bit differential sub-fingerprints, Wang/Shazam constellation peak-pair landmarks, autocorrelation jingle/loop detection, and normalized ICY `StreamTitle` fuzzy matching) backed by a compact persistent fingerprint vault.
- **Flexible LLM Agent: Cloud, Local Server, Embedded GGUF & Low-RAM Compat** — Connect any OpenAI-compatible (`/v1/chat/completions` — OpenAI, OpenRouter, Ollama, llama.cpp, vLLM, Groq, DeepSeek) or Anthropic-compatible (`/v1/messages`) model, pair with the `arm64-v8a-llama` Android APK for built-in `llama.cpp` GGUF inference, or select `LocalAiProfile::low_ram_compat` for zero-overhead deterministic acoustic verdicts on memory-constrained devices. Runs in `Off`, `Algorithmic`, `LLM`, or `Hybrid` mode with configurable rate limits and budgets.
- **Favorites Folders & Smart Auto-Switch** — Organize favorites into folders, pick an active Smart Switch folder, run a lightweight background prober (ICY metadata peek + configurable N-second acoustic peek or Data Saver mode) without interrupting playback, and automatically switch to a station playing unique audio with cooldown, hysteresis, anti-flip-flop banning, manual "Mark as Heard", and "Pin Track" overrides. Silence-skipping is disabled by default (`silence_skip_enabled = false`) to preserve intentional artistic pauses in tracks.
- **Cross-Platform Speech Announcer (TTS)** — Optionally announces station names and/or track titles with customizable templates (`{station}`, `{track}`, `{artist}`, `{title}`, `{folder}`), debounce, quiet hours, and smooth radio volume ducking. Pure C++ backends: Android JNI `TextToSpeech` (zero Java), iPadOS/iOS 15 `AVSpeechSynthesizer`, Linux Speech Dispatcher SSIP socket + `spd-say`/`espeak-ng`, Windows SAPI5 COM, macOS `say`, Web `window.speechSynthesis`, plus optional OpenAI-compatible `/v1/audio/speech` remote TTS mixed directly into the audio stream.
- **Complete Internet Radio Feature Set** — Custom stream URLs, M3U/M3U8/PLS playlist import & export, live HLS with an embedded pure-C++26 MPEG-TS demuxer, ICY metadata (`Icy-MetaData: 1`, `icy-metaint`, `StreamTitle`), non-destructive audio backpressure with a 15 ms de-clicker, custom sleep timer modal popup (hours 0-12, 5-minute steps, quick presets, fade-out), and wide codec support (MP3, AAC/HE-AAC, Ogg Opus, Ogg Vorbis, FLAC).

## Architecture

```mermaid
flowchart LR
  entry["main_desktop.cc · main_android.cc · main_web.cc · Native UIKit (iPadOS/iOS 15)"] --> app["pradio_app<br/>controller · program"]
  entry --> bridge["pradio_ios_bridge<br/>C ABI bridge"]
  app --> ui["pradio_ui<br/>Material 3 over skiff / Skia / DOM"]
  app --> audio["pradio_audio<br/>SDL3 engine · backpressure + 15 ms de-clicker · sub-step trim gain · codecs · prober · autoswitch · TTS"]
  bridge --> audio
  audio --> net["pradio_net<br/>OpenSSL HTTP/ICY · audio_id · directory · LLM agent · local_llm"]
  net --> core["pradio_core<br/>model · knot JSON · catalog cache · config · OKLab theme · playlist/HLS/TS · DSP · fingerprint vault"]
```

For deeper details, see [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/UNIQUENESS_ENGINE.md](docs/UNIQUENESS_ENGINE.md).

## Platform & CI Matrix

All heavy cross-compilation and packaging is offloaded to GitHub Actions workflows:

| Platform | Architectures | Rendering / Audio / AAC | Workflow |
| --- | --- | --- | --- |
| **Android** | `arm64-v8a`, `armeabi-v7a`, `x86_64` (+ `arm64-v8a-llama` variant) | SDL3 NativeActivity + Skia GLES / AAudio / `AMediaCodec` (`libmediandk`) / JNI TTS, zero Java/Gradle (`minimal-android-ndk` + `sdl-native-dex`), zero-Java pure C++26 DEX `PlaybackService` (`foregroundServiceType="mediaPlayback"` + `MediaSession`) for uninterrupted lock-screen playback, native hardware volume key pass-through, ~80 ms external volume polling with 90 ms echo suppression, and smooth sub-step software trim gain over coarse Android hardware volume steps; `arm64-v8a-llama` embeds `llama.cpp` for GGUF CPU inference | `.github/workflows/android.yml` |
| **iOS / iPadOS** | `arm64` | Native iPadOS 15 / iOS 15 UIKit app (`AVAudioEngine`, `AVAudioSession` with instant `outputVolume` sync, Lock Screen `MPNowPlayingInfoCenter`, `AVSpeechSynthesizer`, modal alarm-clock sleep timer picker, fixed-layout Settings toggles) backed by shared C++26 `pradio_core` / `pradio_net` / `pradio_audio` via C ABI bridge (`pradio_ios_bridge`), sideloadable via TrollStore on iPadOS 15 or Sideloadly/AltStore/SideStore | `.github/workflows/ios.yml` |
| **Linux** | `x86_64`, `arm64` | SDL3 X11/Wayland + Skia / PipeWire-Pulse-ALSA / `FAAD2` / Speech Dispatcher SSIP | `.github/workflows/desktop.yml` |
| **Windows** | `x86_64`, `arm64` | SDL3 + Skia / WASAPI / Media Foundation / SAPI5 (`llvm-mingw` clang 23) | `.github/workflows/windows.yml` |
| **macOS** | `arm64`, `x86_64` | SDL3 + Skia / CoreAudio / `AudioToolbox` / `say` (Homebrew LLVM 23) | `.github/workflows/macos.yml` |
| **Web** | `wasm32` | `skiff::browser` DOM mirror / HTML5 Audio + WebAudio / `speechSynthesis` (Emscripten 6.0.13 + GitHub Pages) | `.github/workflows/web.yml` |
| **Checks & Tests** | Linux `x86_64` | SPDX + English-only tidy checks, 20 offline C++26 CTest suites, APK packager unit tests | `.github/workflows/check.yml` |

## Building Locally

Requirements: **clang 23** with **libc++** (`std.cppm`), **CMake 4.3.4+** (CI uses 4.4.4), **Ninja**, **Python 3**, and **gn** (for Skia).

```sh
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_FLAGS="-stdlib=libc++"
cmake --build build --target progressive-radio pradio-tests
ctest --test-dir build --output-on-failure
```

To run static license and hygiene checks:

```sh
python3 tools/tidy.py
python3 test/android_apk_test.py
```

## Dependencies & License Compatibility

Progressive Radio is licensed under **`AGPL-3.0-only`** (`LICENSE`). Every bundled or fetched dependency is verified compatible with `AGPL-3.0-only`:

| Component | License | Role |
| --- | --- | --- |
| `progressive-radio` | `AGPL-3.0-only` | Application, DSP, fingerprinting, Audio ID, LLM agent, TTS, UI, build scripts |
| `skiff`, `skiff-widgets`, `skiff-framework`, `knot`, `alef` | `AGPL-3.0-only` | Scene graph, widgets, platform window/browser host, C++26 JSON, Unicode |
| `splice` | `GPL-3.0-only` | Transitive utility dependency of `skiff` (compatible under AGPLv3 §13) |
| `cmake-everywhere` | `MIT` | CMake dependency provider |
| `SDL3` (+ `j4niwzis/SDL` Android fork) | `Zlib` | Cross-platform windowing, audio streams, Android NativeActivity + DEX |
| `OpenSSL` | `Apache-2.0` | Native TLS 1.2/1.3 transport |
| `minimp3` | `CC0-1.0` | MP3 streaming decoder |
| `Opus`, `Vorbis`, `Ogg`, `FLAC` | `BSD-3-Clause` | Ogg Opus, Ogg Vorbis, and FLAC streaming decoders |
| `FAAD2` (Linux fallback) | `GPL-2.0-or-later` | AAC / HE-AAC decoding on Linux (upgradable to GPLv3/AGPLv3) |
| `llama.cpp` (optional, `arm64-v8a-llama` APK) | `MIT` | Embedded on-device GGUF CPU inference for `LocalAiProfile::embedded_llama` |
| `Open Sans` (`fonts/`) | `SIL OFL 1.1` | Embedded UI typography (`#embed`) |

## Credits

Built on the pioneering pure-C++26 cross-platform stack created for [mux](https://github.com/j4niwzis/mux) (`skiff`, `knot`, `cmake-everywhere`, and `minimal-android-ndk.cpp`).
