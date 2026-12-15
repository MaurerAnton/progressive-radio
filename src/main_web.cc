// SPDX-License-Identifier: AGPL-3.0-only
// Progressive Radio in the browser: mount persistent storage under
// /progressive-radio, configure XDG directories inside it, run the program,
// and flush storage before exiting.
#include <cstdlib>

import std;
import skiff.platform.storage;

int pradio_main();

int main() {
  if (auto error = skiff::platform::storage::mount("/progressive-radio")) {
    std::println(std::cerr, "Could not open browser storage: {}", *error);
    return 1;
  }
  ::setenv("XDG_CONFIG_HOME", "/progressive-radio/config", 1);
  ::setenv("XDG_STATE_HOME", "/progressive-radio/state", 1);
  ::setenv("XDG_CACHE_HOME", "/progressive-radio/cache", 1);
  const int result = pradio_main();
  if (auto error = skiff::platform::storage::flush()) {
    std::println(std::cerr, "Could not save browser storage: {}", *error);
  }
  return result;
}
