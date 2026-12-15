<!-- SPDX-License-Identifier: AGPL-3.0-only -->
# Progressive Radio

An Android-first, cross-platform internet radio player written in pure **C++26 modules** (`import std;`), built on the [mux](https://github.com/j4niwzis/mux) stack (**clang 23 + libc++**, **CMake 4 + Ninja**, **cmake-everywhere**, **SDL3**, **Skia via skiff**, and **zero-Java/zero-Gradle Android packaging**).

Licensed strictly under **AGPL-3.0-only**. Zero ads, zero telemetry, zero tracking.

## Highlights

- **Pure C++26 Module Architecture** — Built from one portable C++26 source tree using `import std;`, `#embed` fonts, CMake platform overlays (no `#if` platform spaghetti in shared modules), and zero Java/Kotlin/Gradle/Rust/Electron toolchains.
- **Android-First Material Design 3 UI** — Clean-room Material Design 3 interface with an OKLab tonal palette generator (8 seed presets, 4 palette styles, Dark/Light modes), responsive mobile bottom navigation bar (`< 720dp`) / desktop-tablet navigation rail (`>= 720dp`), persistent mini-player bar, and live 24-bar audio spectrum visualizer.
- **Algorithmic Audio Uniqueness & Acoustic Fingerprinting** — Real-time pure-C++26 DSP pipeline (8 kHz anti-aliased downsampler, 1024-point radix-2 FFT, 33 log-spaced Bark bands, Haitsma-Kalker 32-bit differential sub-fingerprints, Wang/Shazam constellation peak-pair landmarks, autocorrelation jingle/loop detection, and normalized ICY `StreamTitle` fuzzy matching) backed by a compact persistent fingerprint vault.
- **Optional OpenAI & Anthropic-Compatible LLM Agent** — Connect any OpenAI-compatible (`/v1/chat/completions` — OpenAI, OpenRouter, Ollama, llama.cpp, vLLM, Groq, DeepSeek) or Anthropic-compatible (`/v1/messages`) model to periodically evaluate whether the current audio is genuinely novel vs. a repeat, ad break, or jingle, and recommend the best unique candidate station. Runs in `Off`, `Algorithmic`, `LLM`, or `Hybrid` mode with configurable rate limits, budgets, and custom system prompts.
- **Favorites Folders & Smart Auto-Switch** — Organize favorites into folders, pick an active Smart Switch folder, run a lightweight background prober (ICY metadata peek + configurable N-second acoustic peek or Data Saver mode) without interrupting playback, and automatically switch to a station playing unique audio with cooldown, hysteresis, anti-flip-flop banning, manual "Mark as Heard", and "Pin Track" overrides.
- **Cross-Platform Speech Announcer (TTS)** — Optionally announces station names and/or track titles with customizable templates (`{station}`, `{track}`, `{artist}`, `{title}`, `{folder}`), debounce, quiet hours, and smooth radio volume ducking. Pure C++ backends: Android JNI `TextToSpeech` (zero Java), Linux Speech Dispatcher SSIP socket + `spd-say`/`espeak-ng`, Windows SAPI5 COM, macOS `say`, Web `window.speechSynthesis`, plus optional OpenAI-compatible `/v1/audio/speech` remote TTS mixed directly into the SDL3 audio stream.
- **Complete Internet Radio Feature Set** — Mirror-resilient `radio-browser.info` search & discovery (Top Voted, Top Clicked, Country/Language/Tag filters), custom stream URLs, M3U/M3U8/PLS playlist import & export, live HLS with an embedded pure-C++26 MPEG-TS demuxer, ICY metadata (`Icy-MetaData: 1`, `icy-metaint`, `StreamTitle`), sleep timer with fade-out, and wide codec support (MP3, AAC/HE-AAC, Ogg Opus, Ogg Vorbis, FLAC).

## Architecture

```mermaid
flowchart LR
  entry["main_desktop.cc · main_android.cc · main_web.cc"] --> app["pradio_app<br/>controller · program"]
  app --> ui["pradio_ui<br/>Material 3 over skiff / Skia / DOM"]
  app --> audio["pradio_audio<br/>SDL3 engine · codecs · prober · autoswitch · TTS"]
  audio --> net["pradio_net<br/>OpenSSL HTTP/ICY · directory · LLM agent"]
  net --> core["pradio_core<br/>model · knot JSON · config · OKLab theme · playlist/HLS/TS · DSP · fingerprint vault"]
```

For deeper details, see [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/UNIQUENESS_ENGINE.md](docs/UNIQUENESS_ENGINE.md).

## Platform & CI Matrix

All heavy cross-compilation and packaging is offloaded to GitHub Actions workflows:

| Platform | Architectures | Rendering / Audio / AAC | Workflow |
| --- | --- | --- | --- |
| **Android** | `arm64-v8a`, `armeabi-v7a`, `x86_64` | SDL3 NativeActivity + Skia GLES / AAudio / `AMediaCodec` (`libmediandk`) / JNI TTS, zero Java/Gradle (`minimal-android-ndk` + `sdl-native-dex`) | `.github/workflows/android.yml` |
| **Linux** | `x86_64`, `arm64` | SDL3 X11/Wayland + Skia / PipeWire-Pulse-ALSA / `FAAD2` / Speech Dispatcher SSIP | `.github/workflows/desktop.yml` |
| **Windows** | `x86_64`, `arm64` | SDL3 + Skia / WASAPI / Media Foundation / SAPI5 (`llvm-mingw` clang 23) | `.github/workflows/windows.yml` |
| **macOS** | `arm64`, `x86_64` | SDL3 + Skia / CoreAudio / `AudioToolbox` / `say` (Homebrew LLVM 23) | `.github/workflows/macos.yml` |
| **Web** | `wasm32` | `skiff::browser` DOM mirror / HTML5 Audio + WebAudio / `speechSynthesis` (Emscripten 6.0.13 + GitHub Pages) | `.github/workflows/web.yml` |
| **Checks & Tests** | Linux `x86_64` | SPDX + English-only tidy checks, 10 offline C++26 CTest suites, APK packager unit tests | `.github/workflows/check.yml` |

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
| `progressive-radio` | `AGPL-3.0-only` | Application, DSP, fingerprinting, LLM agent, TTS, UI, build scripts |
| `skiff`, `skiff-widgets`, `skiff-framework`, `knot`, `alef` | `AGPL-3.0-only` | Scene graph, widgets, platform window/browser host, C++26 JSON, Unicode |
| `splice` | `GPL-3.0-only` | Transitive utility dependency of `skiff` (compatible under AGPLv3 §13) |
| `cmake-everywhere` | `MIT` | CMake dependency provider |
| `SDL3` (+ `j4niwzis/SDL` Android fork) | `Zlib` | Cross-platform windowing, audio streams, Android NativeActivity + DEX |
| `OpenSSL` | `Apache-2.0` | Native TLS 1.2/1.3 transport |
| `minimp3` | `CC0-1.0` | MP3 streaming decoder |
| `Opus`, `Vorbis`, `Ogg`, `FLAC` | `BSD-3-Clause` | Ogg Opus, Ogg Vorbis, and FLAC streaming decoders |
| `FAAD2` (Linux fallback) | `GPL-2.0-or-later` | AAC / HE-AAC decoding on Linux (upgradable to GPLv3/AGPLv3) |
| `Open Sans` (`fonts/`) | `SIL OFL 1.1` | Embedded UI typography (`#embed`) |

## Credits

Built on the pioneering pure-C++26 cross-platform stack created for [mux](https://github.com/j4niwzis/mux) (`skiff`, `knot`, `cmake-everywhere`, and `minimal-android-ndk.cpp`).
