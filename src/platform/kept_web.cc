// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.kept -- Browser build keeps no GPU program cache; the
// virtual filesystem is not suited to persistent shader caches.
export module pradio.platform.kept;

import std;

export namespace pradio::platform {

std::string gpu_program_cache_dir() { return {}; }

}  // namespace pradio::platform
