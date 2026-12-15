<!-- SPDX-License-Identifier: AGPL-3.0-only -->
# Architecture Overview

## Module Graph

Progressive Radio is split into five CMake library layers so that headless unit tests (`pradio_core`, `pradio_net`, `pradio_audio`) compile and run cleanly without requiring a GPU or window system:

1. **`pradio_core`** — Domain model (`pradio.core`), typed `knot` JSON serialization (`pradio.json`), atomic persistence & starter library (`pradio.config`), OKLab Material Design 3 palette & semantic paints (`pradio.theme.palette`, `pradio.theme`), M3U/PLS/HLS & 188-byte MPEG-TS audio demuxer (`pradio.playlist`), real-time 8 kHz DSP & acoustic feature extraction (`pradio.dsp`), persistent fingerprint vault (`pradio.fingerprint`), and isolated build version (`pradio.version`).
2. **`pradio_net`** — Pure C++26 HTTP/1.1 + HTTPS (OpenSSL) + Shoutcast `ICY 200 OK` streaming client (`pradio.net` with Emscripten `net_web.cc` overlay and Android JNI `X509TrustManagerExtensions` trust overlay `pradio.platform.trust`), ICY metadata demuxer & codec sniffer (`pradio.stream`), mirror-resilient `radio-browser.info` client (`pradio.directory`), and OpenAI/Anthropic LLM client (`pradio.agent`).
3. **`pradio_audio`** — Incremental audio decoders (`pradio.audio.decoder`, `pradio.audio.decoder_aac` with OS-native AAC overlays for Android `AMediaCodec`, macOS `AudioToolbox`, Windows Media Foundation, and Linux `FAAD2`), dual-stream SDL3 audio mixer (`pradio.audio.engine` with Web HTML5 audio overlay), background Favorites Folder prober (`pradio.probe`), Smart Auto-Switch policy (`pradio.autoswitch`), and cross-platform TTS announcer (`pradio.tts`, `pradio.tts.backend`, `pradio.tts.remote`).
4. **`pradio_ui`** — Clean-room Android-first Material Design 3 UI built over `skiff` + `skiff-widgets` (`pradio.ui` partitions: `metrics`, `icons`, `components`, `now_playing`, `favorites`, `explore`, `ai_monitor`, `settings`, `window`), typed UI request queue (`pradio.app.requests`), embedded Open Sans fonts (`pradio.app.faces`), and platform graphics helpers (`pradio.platform.kept` GPU shader cache, `pradio.platform.drawn`, `pradio.platform.jni`).
5. **`pradio_app` & `progressive-radio`** — Application controller (`pradio.app.controller`), `skiff` host adapter (`pradio.app.program`), and platform entry points (`main_desktop.cc`, `main_android.cc` + `runtime_android.cc`, `main_web.cc`).

## Concurrency Model

- **Main / UI Thread**: Runs the `skiff::platform::window` (SDL3 + Skia) or `skiff::platform::browser` (DOM mirror) event loop. Never blocks on network, disk, or LLM I/O. Drains typed UI commands from `RequestQueue` and swaps thread-safe telemetry snapshots each frame.
- **Audio & Stream Worker (`std::jthread`)**: Owned by `audio::RadioEngine`. Opens HTTP/ICY or HLS connections, resolves playlists, decodes audio frames to float32 PCM, feeds SDL3's thread-safe `SDL_AudioStream`, and invokes the non-blocking PCM tap for live DSP analysis and spectrum visualization.
- **Background Folder Prober (`std::jthread`)**: Owned by `probe::BackgroundProber`. Cycles round-robin over candidate stations in the active Favorites Folder using short cancellable HTTP/ICY/acoustic peeks.
- **Async Directory, LLM & Remote TTS Workers (`std::jthread`)**: Run one-shot HTTP operations off the UI thread and post typed results back into mutex-protected mailboxes consumed on the next frame.

## Zero-Java Android Packaging

Android builds target `arm64-v8a`, `armeabi-v7a`, and `x86_64` using a self-built clang 23 NDK (`minimal-android-ndk.cpp` from pinned AOSP headers, symbol maps, and LLVM 23 libc++). The SDL3 fork generates `classes.dex` directly via a native host C++ tool (`sdl-native-dex`) with no `javac`, `D8`, or Gradle. `cmake/android-apk.cmake` compiles adaptive icons (`tools/make_icons.py`), links resources with `aapt2`, validates 16 KiB ELF `PT_LOAD` page alignment (`tools/android_apk.py`), aligns with `zipalign`, and signs with `apksigner`.
