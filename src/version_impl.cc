// SPDX-License-Identifier: AGPL-3.0-only
// pradio.version implementation bridge: supplies the build version C string.

#ifndef PRADIO_VERSION_STR
#define PRADIO_VERSION_STR "0.4.0-dev"
#endif

extern "C" const char* pradio_version_cstr() {
  return PRADIO_VERSION_STR;
}
