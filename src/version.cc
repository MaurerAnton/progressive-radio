// SPDX-License-Identifier: AGPL-3.0-only
// pradio.version: build version string access.
module;

extern "C" const char* pradio_version_cstr();

export module pradio.version;

import std;

export namespace pradio {

[[nodiscard]] std::string_view version_string_view() noexcept {
  const char* value = pradio_version_cstr();
  if (value == nullptr) {
    return "0.4.0-dev";
  }
  return std::string_view(value);
}

[[nodiscard]] std::string version_string() {
  return std::string(version_string_view());
}

}  // namespace pradio
