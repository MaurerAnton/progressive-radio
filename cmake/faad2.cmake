# SPDX-License-Identifier: AGPL-3.0-only
# FAAD2: an AAC decoder for desktop Linux builds where the platform carries
# no native AAC codec (Android uses MediaCodec, macOS AudioToolbox, Windows
# Media Foundation, and the browser build decodes through the platform's
# audio element).
#
# Upstream builds four libraries; this project only needs the main `faad`
# static library, with no CLI and no shared objects. The library's headers
# are exported by the target itself, so `#include <neaacdec.h>` works from
# any consumer that links `faad`.

cme_declare_port(NAME faad2 PROVIDES faad2 faad
  GITHUB_REPOSITORY knik0/faad2
  GIT_TAG e8e76f0a44db45aed773a3f62fe35a63c867a738
  # v2.11.4
  VERSION 2.11.4
  LICENSE GPL-2.0-or-later
  TARGETS faad)

# Bundled mode disables install rules; the CLI is unnecessary for a library
# consumer; a static archive with PIC is what a shared library or an
# executable links into.
cme_options(faad2
  "FAAD_BUNDLED_MODE ON"
  "FAAD_BUILD_CLI OFF"
  "BUILD_SHARED_LIBS OFF")
