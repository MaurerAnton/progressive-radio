// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.drawn -- In the browser, the scene is mirrored into the DOM
// rather than drawn through a native OpenGL context.
export module pradio.platform.drawn;

import std;

export namespace pradio::platform {

bool gpu_available() { return true; }

}  // namespace pradio::platform
