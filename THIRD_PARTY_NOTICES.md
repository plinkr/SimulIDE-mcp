# Third-party notices

This repository is a fork of SimulIDE that adds an MCP (Model Context Protocol) plugin.

## SimulIDE

- Source: https://github.com/Arcachofo/SimulIDE-dev
- Base commit: `1504566c4501159d8aeac2698e848208a9f625ad`
- Author: Santiago González and contributors
- License: GNU Affero General Public License v3 (or later, as stated in `copyright.txt`)
- License text: `COPYING`. Additional notices: `copyright.txt`

## simulide2-mcp-server

- Source: https://github.com/JamesClarke7283/simulide2-mcp-server
- Commit: `c02d2f2a6c071020989ab69f027d3be7340b3357`
- Author: James David Clarke (GitHub: JamesClarke7283) and contributors
- License: Apache License 2.0
- License text: `LICENSES/Apache-2.0.txt`
- Upstream has no `NOTICE` file at this commit.

Planned use: the code under `plugins/mcp/` will be derived from its
`addon/src/remote/` folder, some changes under `src/` from its `addon/patches/` folder, and the
MCP tests from its `tests/` folder. Modified files will say that they were changed.

## QEMU fork (stm32 and espressif plugins)

- Source: https://github.com/Arcachofo/qemu_qt, a trimmed fork of QEMU 9.2.2
- Commit: `2565115b71a3cab29bac80dd8fc3c51506dca149`, plus `scripts/ci/qemu_esp32c3_gpio.patch`
- License: GNU General Public License v2 or later
- Build recipe: `scripts/ci/build_qemu.sh`

The `qemu-system-*` programs are embedded in those plugins and run as separate processes. They
link libslirp (BSD-3-Clause, https://gitlab.freedesktop.org/slirp/libslirp) statically. The Windows
ones also link GLib, libgcrypt, libgpg-error, libiconv, gettext, PCRE2, pixman and zlib statically,
from the MSYS2 packages, under their own licenses.

## Combined work

Apache-2.0 code can be included in a work under AGPL-3.0. The combined program is distributed
under AGPL-3.0, and the Apache-2.0 parts keep their own license and notices.
