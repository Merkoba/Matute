# Third-party components

Every dependency must be usable in both a GPLv3 build and a closed
commercial build (see [`LICENSING.md`](LICENSING.md)): permissive licenses,
or LGPL linked dynamically. Keep this list in sync with `CMakeLists.txt`,
`flake.nix` and the About dialog.

## Shipped with or linked into Matute

| Component | Version | License | How it is used |
|-----------|---------|---------|----------------|
| [Qt](https://www.qt.io/) — QtCore, QtNetwork, QtGui, QtWidgets, QtOpenGL, QtOpenGLWidgets, QtSvg, QtDBus | 6.8+ (6.12 in the flake) | LGPL-3.0-only | Dynamically linked. Only LGPL-licensed modules; no GPL-only add-ons. QtTest is used by the test suite only. |
| [libghostty-vt](https://github.com/ghostty-org/ghostty) | 1.0.2 (tag `vt-1.0.2`) | MIT | Statically linked into `matuted` (terminal emulation). Built from the official source tarball. |
| [toml++](https://github.com/marzer/tomlplusplus) | 3.5.1 (nixpkgs `tomlplusplus`, overridden in `flake.nix`; outside Nix a system copy >= 3.5.1, else downloaded by `src/config/CMakeLists.txt`) | MIT | Header-only, compiled into `matute` and `matutectl` (reading `config.toml`, in `src/config/config_file.cpp` only). |

The About dialog lists these components and shows their full license texts
(`resources/licenses/`, copied verbatim from the pinned sources; the GPL text
that the LGPL builds on is the repository's `LICENSE`). For dual-licensed
components the permissive option is shipped: BSD-3-Clause for Highway, MIT
for simdutf and Wuffs. uucode's Unicode data is covered by the Unicode
License v3 text (`unicode-3.0.txt`). toml++'s text is
`tomlplusplus-mit.txt`. Keep `src/client/about.cpp`
(`thirdPartyComponents`) in sync with this file.

Icons and the app mark (`resources/icons/`) are original artwork, part of
Matute under its own license.

libghostty-vt bundles the following projects into its static library
(from its `deps/libghostty-vt-third-party.json`, entries with `"use": "linked"`):

| Component | Version | License |
|-----------|---------|---------|
| [Highway](https://github.com/google/highway) | 1.2.0 | Apache-2.0 OR BSD-3-Clause |
| [simdutf](https://github.com/simdutf/simdutf) | 9.0.0 | Apache-2.0 OR MIT |
| [uucode](https://github.com/jacobsandlund/uucode) | 0.2.0 | MIT AND Unicode-3.0 |
| [Wuffs](https://github.com/google/wuffs) | 0.4.0-alpha.10 | Apache-2.0 OR MIT |
| [translate-c](https://github.com/ziglang/translate-c) | 2.0.0 | MIT |

## Build and development tools (not shipped)

| Tool | License |
|------|---------|
| [Zig](https://ziglang.org/) 0.17.x (builds libghostty-vt) | MIT |
| [aro](https://github.com/Vexu/arocc) (used by Zig's translate-c during the build) | MIT AND Unicode-3.0 |
| CMake, Ninja, pkg-config | BSD-3-Clause, Apache-2.0, GPL-2.0-or-later (build tools only, nothing linked) |
| Clang / clang-tidy / libFuzzer (LLVM) | Apache-2.0 WITH LLVM-exception |
| GCC (with ASan/UBSan runtimes, debug builds only) | GPL-3.0-or-later WITH GCC-exception-3.1 |
| GDB | GPL-3.0-or-later (debugger only) |

## Code copied from other projects

None. Matute's terminal palette, icons and UI are original.
