# Third-party components

Every dependency must be usable in both a GPLv3 build and a closed
commercial build (see [`LICENSING.md`](LICENSING.md)): permissive licenses,
or LGPL linked dynamically. Bundled fonts may also use the SIL Open Font
License 1.1, which allows bundling with any software. Keep this list in sync with `CMakeLists.txt`,
`flake.nix` and the About dialog.

## Shipped with or linked into Matute

| Component | Version | License | How it is used |
|-----------|---------|---------|----------------|
| [Qt](https://www.qt.io/) — QtCore, QtNetwork, QtGui, QtWidgets, QtOpenGL, QtOpenGLWidgets, QtSvg, QtDBus, QtWebSockets | 6.8+ (6.12 in the flake) | LGPL-3.0-only | Dynamically linked. Only LGPL-licensed modules; no GPL-only add-ons. QtTest is used by the test suite only. |
| [libghostty-vt](https://github.com/ghostty-org/ghostty) | 1.0.2 (tag `vt-1.0.2`) | MIT | Statically linked into `matuted` (terminal emulation). Built from the official source tarball. |
| [toml++](https://github.com/marzer/tomlplusplus) | 3.5.1 (nixpkgs `tomlplusplus`, overridden in `flake.nix`; outside Nix a system copy >= 3.5.1, else downloaded by `src/config/CMakeLists.txt`) | MIT | Header-only, compiled into `matute` and `matutectl` (reading `config.toml`, in `src/config/config_file.cpp` only). |
| [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library) (Project Nayuki, C++) | 1.8.0 (pinned source: `flake.nix`, the PKGBUILD, else downloaded by `third_party/qrcodegen/CMakeLists.txt`) | MIT | Two source files compiled into `matutectl` (`matutectl web --qr`). Unmodified. |
| [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono) | 2.304 | OFL-1.1 | Font files compiled into `matute` (`resources/fonts/`, Regular/Bold/Italic/BoldItalic): the default terminal font. Unmodified. |
| [Inter](https://github.com/rsms/inter) | 4.1 | OFL-1.1 | Font files compiled into `matute` (Regular/Medium/SemiBold): the UI font. Unmodified. |
| [Symbols Nerd Font Mono](https://github.com/ryanoasis/nerd-fonts) | 3.5.1 | MIT, plus the icon sets' own licenses (below) | Font file compiled into `matute`: fallback for Nerd Font icons in the terminal, and the tab icons. Unmodified. Its glyph names are also compiled into the config code (`src/config/nerd_font_glyphs.inc`, generated from the font by `tools/gen_nerd_font_names.py`). |

The fonts are registered for the Matute process only
(`src/client/fonts.cpp`); a family the system already provides is left to the
system copy. They are the unmodified release files, so the OFL Reserved Font
Names are kept as they are; do not ship modified versions under those names.

Symbols Nerd Font Mono collects glyphs from these icon sets (Nerd Fonts'
`license-audit.md`): Codicons and Font Awesome (CC BY 4.0), Material Design
Icons (Apache-2.0), Pomicons and Weather Icons (OFL-1.1), Devicons, Font
Awesome Extension, IEC Power Symbols, Octicons, Powerline Extra Symbols and
Seti-UI (MIT), Font Logos (Unlicense), Powerline Symbols (free license). None
is copyleft; CC BY 4.0 asks for attribution, which
`resources/licenses/symbols-nerd-font.txt` and the About dialog give.

The About dialog lists these components and shows their full license texts
(`resources/licenses/`, copied verbatim from the pinned sources; the GPL text
that the LGPL builds on is the repository's `LICENSE`). For dual-licensed
components the permissive option is shipped: BSD-3-Clause for Highway, MIT
for simdutf and Wuffs. uucode's Unicode data is covered by the Unicode
License v3 text (`unicode-3.0.txt`). toml++'s text is
`tomlplusplus-mit.txt`, the QR Code generator's `qrcodegen-mit.txt` (the
license section of its readme). The fonts' texts are `jetbrains-mono-ofl.txt`,
`inter-ofl.txt` and `symbols-nerd-font.txt` (shown with `apache-2.0.txt`). Keep `src/client/about.cpp`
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
