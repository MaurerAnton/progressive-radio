// SPDX-License-Identifier: AGPL-3.0-only
// pradio.app.faces -- The Open Sans faces embedded into Progressive Radio for
// consistent typography on desktop, Android, and the browser. Open Sans is
// licensed under the SIL Open Font License 1.1 (fonts/OFL).
export module pradio.app.faces;

export namespace pradio::app {

struct faces {
  static constexpr unsigned char regular[] = {
#embed "../../fonts/OpenSans-Regular.ttf"
  };
  static constexpr unsigned char semibold[] = {
#embed "../../fonts/OpenSans-SemiBold.ttf"
  };
};

}  // namespace pradio::app
