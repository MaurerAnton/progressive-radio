<!-- SPDX-License-Identifier: AGPL-3.0-only -->
# Code Style & Engineering Conventions

## Language & Modules

- Target **C++26 modules** exclusively (`import std;`, `export module pradio.<area>;`).
- Do not add custom C++ header files in `src/`. Third-party C library headers (`<openssl/ssl.h>`, `<SDL3/SDL.h>`, `<minimp3.h>`, `<opus/opus.h>`, etc.) are included strictly inside the global module fragment (`module;` before `export module ...;`).
- Keep JSON-serialized DTO fields compatible with `knot` (`std::string`, `bool`, integers, `double`, `std::optional`, `std::vector`, `std::map`).
- Prefer `std::expected`, `std::optional`, `std::variant` + `pradio::overloaded`, `std::ranges`, `std::jthread`, and `std::stop_token`.
- Use `#embed` for static binary assets such as typography (`src/app/faces.cc`).

## Platform Overlays

- Avoid scattering `#if defined(__ANDROID__)` or `#ifdef _WIN32` across shared modules.
- Isolate OS-specific implementations into sibling overlay files (`foo_android.cc`, `foo_freedesktop.cc`, `foo_windows.cc`, `foo_macos.cc`, `foo_web.cc`) selected automatically by `pradio_overlay_source()` in `CMakeLists.txt`.

## License & Language Policy

- Every text source, build, script, workflow, and documentation file must begin with the `AGPL-3.0-only` SPDX identifier (`// SPDX-License-Identifier: AGPL-3.0-only`, `# SPDX-License-Identifier: AGPL-3.0-only`, or `<!-- SPDX-License-Identifier: AGPL-3.0-only -->`).
- All code, comments, identifiers, UI copy, commit messages, and documentation must be written strictly in English.
- Run `python3 tools/tidy.py` before committing.

## Commits

- Write clear, concise English commit subjects under 96 characters summarizing what changed and why.
