# Matute

A local terminal environment built for working with coding agents (Claude
Code first): a terminal emulator and multiplexer where agent sessions are
first-class. Linux/Wayland only.

- **`matuted`** — headless daemon. Owns every PTY, shell and terminal state
  (via [libghostty-vt](https://github.com/ghostty-org/ghostty)). Sessions
  survive the GUI closing.
- **`matute`** — Qt 6 GUI that attaches to the daemon (starting it if
  needed), renders panes and sends input. For now it shows the active tab's
  focused pane in a normal window; the sidebar, tabs and splits UI come in
  milestone 3.
- **`matutectl`** — CLI for humans, scripts and agent hooks.

They talk over one Unix socket (`$XDG_RUNTIME_DIR/matute/matuted.sock`) with
length-prefixed JSON-RPC frames (screen updates to the GUI as compact binary
frames). Design: [`docs/architecture.md`](docs/architecture.md),
wire protocol: [`docs/protocol.md`](docs/protocol.md). To find your way around
the code, start with [`CODEBASE_MAP.txt`](CODEBASE_MAP.txt).

## Status

Version 0.1.0, under construction:

1. ✅ Daemon core, `matutectl list` / `dump`, flake, `run.sh`, tests, lint, fuzzing
2. ✅ GUI with one interactive terminal: rendering (HiDPI, fractional
   scales, seamless box drawing), keyboard incl. Kitty protocol, IME, mouse
   reporting, selection across scrollback, clipboard and primary selection
3. ⏳ Tabs, splits, reattach
4. ⏳ Agent status: hooks, badges, desktop notifications

## Requirements

NixOS (or any Linux with Nix flakes). Everything else comes from the flake:
CMake, Ninja, Qt 6.12, Zig 0.17 (for libghostty-vt), GDB, clang-tools.

Pinned versions: **libghostty-vt 1.0.2** (release tag `vt-1.0.2`, source and
dependency tarballs from `release.files.ghostty.org`, see `flake.nix`), which
requires **Zig 0.17.x**.

## Build and run (development)

`./run.sh` works from a plain shell: it enters `nix develop` by itself,
builds incrementally with CMake + Ninja (Debug by default, with
AddressSanitizer + UndefinedBehaviorSanitizer) into `build/`, and runs
against a separate **dev daemon** so it never touches an installed Matute.

```
./run.sh               build (Debug) and start the GUI against the dev daemon
./run.sh --release     build and run the Release configuration
./run.sh --fresh       stop the dev daemon first, so all sessions start clean
./run.sh --gdb         run the GUI under gdb
./run.sh --gdb-daemon  stop the dev daemon and run a new one under gdb (foreground)
./run.sh --daemon      run only the daemon in the foreground, logging to the terminal
./run.sh --ctl ARGS    build and run matutectl with ARGS against the dev daemon
                       (starts the dev daemon in the background if needed)
./run.sh --test        build and run the test suite
./run.sh --screenshots render the offscreen UI screenshots into build/screenshots/
./run.sh --lint        run clang-tidy over our sources
./run.sh --fuzz [SECS] build and run the fuzzers (default 60s each)
./run.sh --bench       build Release and run the screen update benchmark
```

The first build takes a few minutes because it compiles libghostty-vt with
Zig; later builds are incremental.

Try the daemon without the GUI:

```
./run.sh --ctl new-tab                         # tab 2 pane 1
./run.sh --ctl send-text 1 'ls -la\n'
./run.sh --ctl dump 1
./run.sh --ctl list
./run.sh --ctl shutdown                        # kill all dev sessions
```

### Dev instance, logs and debugging

- `run.sh` sets `MATUTE_RUNTIME_DIR=$XDG_RUNTIME_DIR/matute-dev`, so the dev
  socket and lock live apart from an installed Matute.
- The detached dev daemon logs to `build/matuted.log` (`MATUTE_LOG_FILE`).
- The dev GUI keeps its settings (window size) in `build/config/`
  (`MATUTE_CONFIG_DIR`), never in your real `~/.config/Merkoba/Matute.conf`.
  `./run.sh --daemon` logs to the terminal instead.
- Debug builds log verbosely. Filter with `MATUTE_LOG`, a comma-separated
  list of categories: `matute.daemon`, `matute.ipc`, `matute.ui`,
  `matute.agent`, `matute.pty`; `all` or `none` also work. Example:
  `MATUTE_LOG=matute.ipc ./run.sh --daemon`.
- Sanitizers are on in Debug builds; turn them off (e.g. for profiling) with
  `cmake -B build/debug -DMATUTE_SANITIZE=OFF`.

### Nix

```
nix build              # package output (Release, wrapped so Qt finds its plugins)
nix run .              # start the GUI from the package build
nix run .#dev          # same as ./run.sh (run it from the repository root)
nix develop            # shell with every build dependency
```

## Install

`nix build` produces `result/bin/{matute,matuted,matutectl}`, the desktop
entry `share/applications/com.merkoba.Matute.desktop` with the app icon in
`share/icons/hicolor` (SVG plus PNGs from 16 to 512 px), and a systemd user
unit. The GUI starts the daemon on demand; the unit is optional:

```
systemctl --user enable --now matuted.service
```

Stopping the daemon (or the unit) ends every terminal session.

### Claude Code hooks

*(Milestone 4.)* `matutectl install-hooks claude` will add hooks to
`~/.claude/settings.json` so Matute can show what each agent is doing.
Meanwhile, Claude Code ≥ 2.1.295 already reports its status through OSC 7501,
which Matute picks up without any setup.

## Environment variables

| Variable | Meaning |
|----------|---------|
| `MATUTE_RUNTIME_DIR` | Directory for the socket and lock (default `$XDG_RUNTIME_DIR/matute`) |
| `MATUTE_SOCKET` | Set inside every pane: the daemon socket |
| `MATUTE_PANE_ID` | Set inside every pane: its pane id (used by `matutectl notify`) |
| `MATUTE_LOG` | Debug log filter (see above) |
| `MATUTE_LOG_FILE` | Where a detached daemon writes its log |
| `MATUTE_SHELL` | Shell to start instead of the login shell (used by tests) |
| `MATUTE_DAEMON` | `matuted` binary the GUI starts when no daemon is running (default: next to `matute`, then `$PATH`) |
| `MATUTE_CONFIG_DIR` | Directory for the GUI's settings file instead of `~/.config` (`run.sh` uses `build/config`) |

Panes also get `TERM=xterm-256color`, `COLORTERM=truecolor`,
`TERM_PROGRAM=matute` and `TERM_PROGRAM_VERSION`.

## License

Dual licensed: **GPL-3.0-only** or a **commercial license from Merkoba**.
See [`LICENSING.md`](LICENSING.md), [`LICENSE`](LICENSE) and
[`THIRD_PARTY.md`](THIRD_PARTY.md). Copyright © 2026 Merkoba.
