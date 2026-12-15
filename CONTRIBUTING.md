<!-- SPDX-License-Identifier: AGPL-3.0-only -->
# Contributing to Progressive Radio

Contributions are welcome under the terms of the **GNU Affero General Public License v3.0 only (`AGPL-3.0-only`)**.

## Before Opening a Pull Request

1. **Follow `CODE_STYLE.md`**: Use C++26 modules, platform overlay files, English-only text, and `AGPL-3.0-only` SPDX headers on every new file.
2. **Run Tidy Checks**:
   ```sh
   python3 tools/tidy.py
   python3 test/android_apk_test.py
   ```
3. **Run Unit Tests** (when building locally with clang 23 + CMake 4.3.4+):
   ```sh
   cmake --build build --target pradio-tests
   ctest --test-dir build --output-on-failure
   ```
4. **Verify License Compatibility**: Never introduce dependencies incompatible with `AGPL-3.0-only` (for example, proprietary or non-commercial codecs).

## Licensing Note

By submitting a contribution to this repository, you agree to license your changes under **`AGPL-3.0-only`**.
