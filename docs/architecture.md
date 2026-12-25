# Matute architecture

Matute is a terminal emulator and multiplexer for working with coding agents.
Linux/Wayland only, C++23, Qt 6.8+ Widgets, libghostty-vt as the terminal
engine. This document is the design; `docs/protocol.md` is the wire protocol.

## 1. Processes

```
                 QLocalSocket (one Unix socket, length-prefixed frames)
 ┌──────────────┐        ┌──────────────────────────────────────────────┐
 │ matute (GUI) │◄──────►│ matuted (daemon, QtCore + QtNetwork only)    │
 └──────────────┘        │  Session ─ Tabs ─ split tree ─ Panes          │
 ┌──────────────┐        │  Pane = PTY master + child + VtTerminal       │
 │ matutectl    │◄──────►│                                              │
 │ (CLI)        │        │                                              │
 └──────────────┘        │                                              │
 ┌──────────────┐        │                                              │
 │ matute-web   │◄──────►│  (started by the daemon when web.enabled)    │
 │ (browsers)   │        └──────────────────────────────────────────────┘
 └──────────────┘
```

| Binary      | Links                          | Owns                                                              |
|-------------|--------------------------------|-------------------------------------------------------------------|
| `matuted`   | QtCore, QtNetwork, libghostty-vt (static) | PTYs, children, terminal state, layout, agent state     |
| `matute`    | QtCore, QtGui, QtWidgets, QtOpenGL, QtOpenGLWidgets, QtNetwork, QtSvg, QtDBus, toml++ (header-only) | Rendering, input translation, user settings (`config.toml`), client preferences |
| `matutectl` | QtCore, QtNetwork, toml++ (header-only) | Nothing; short blocking requests (and `config check`)        |
| `matute-web` | QtCore, QtNetwork, QtWebSockets | Nothing; serves the web client on 127.0.0.1 and relays each browser to the daemon as a mirror (docs/web.md) |

The daemon is the single source of truth. The GUI is a view that can go away
and come back at any time; closing it detaches, it never kills anything.

Clients that show panes come in two roles (protocol.md §4). The **GUI** is
one at a time: a second one takes over. It owns what there is one of: each
pane's size, the session's settings, the active tab. **Mirrors** (the web
bridge's connections, one per browser) attach next to it, any number of
them: they get the same layout and metadata notifications, pick the panes
they are sent with `session.watch`, and can type. They can't resize, and
don't follow the active tab.

## 2. Daemon (`src/daemon/`)

### 2.1 Event loop

One `QCoreApplication` loop, one thread. Every source of work is a Qt
notifier or timer on that loop:

| Source               | Mechanism                                                                 |
|----------------------|---------------------------------------------------------------------------|
| Client connections   | `QLocalServer`; on accept, `getsockopt(SO_PEERCRED)` on the descriptor, drop if uid differs |
| PTY output           | master fd `O_NONBLOCK` + `QSocketNotifier(Read)`; read until `EAGAIN` or 256 KiB budget per wakeup |
| PTY input            | per-pane output buffer + `QSocketNotifier(Write)` enabled only while the buffer is non-empty |
| `SIGCHLD`            | self-pipe: handler writes one byte; a Read notifier runs `waitpid(-1, WNOHANG)` in a loop (shells, and `matute-web`: `WebBridge::handleChildExit`) |
| `SIGTERM/INT/HUP`    | same self-pipe (separate byte value); clean shutdown from normal code      |
| Screen flush         | one `QTimer` (16 ms), stopped while idle                                   |
| Shutdown grace       | single-shot `QTimer` for SIGHUP → SIGKILL                                  |

No worker threads, no second loop. Signal handlers only `write()` to the pipe.

### 2.2 Session model (`session.h`, `layout.h`)

```
Session (one implicit session in v1; the model is a list)
 └─ Tab        { id, name, nameIsCustom, root: Node, focusedPane, parent }
     └─ Node   = Split { id, orientation: horizontal|vertical, children[], ratios[] }
               | PaneRef { paneId }
Pane           { id, Pty, VtTerminal, title, cwd, agent state, size, ... }
```

- The split tree is n-ary (like tmux): splitting a pane in the same
  orientation as its parent adds a sibling instead of nesting. After every
  removal the tree is normalized: a split with one child is replaced by that
  child, and a split nested in a split of the same orientation is merged.
  These operations are pure functions in `layout.cpp` and unit-tested.
- Tab order, active tab, per-tab focused pane, custom tab names and split
  ratios all live in the daemon, so a reattaching GUI rebuilds the same view.
- **Subtabs** are tabs with a `parent`: the model stays one flat list, and
  a group is a tab followed by its subtabs (one level; a subtab's subtab is
  its parent's). Everything that addresses a tab works on a subtab
  unchanged. `Session` keeps the groups together (`createTab` with a
  parent, `moveTab` among siblings, `setTabParent`,
  `movePaneToNewTab(pane, subtab)`), and when the tab heading a group goes
  (closed, or its last shell exited) its first subtab heads the group,
  inheriting the name, color and icon it doesn't have itself; the active
  tab stays in the group while it has tabs. The group helpers
  (`groupOf`, `groupRange`, `moveTabAmongSiblings`) are templates in
  `layout.h`, shared with the GUI's optimistic reorder. `tab.create` can
  open a whole group (`subtabs`: `Session::createTab` adds them after the
  tab, in its directory, rolls all of it back if one fails, and leaves the
  tab active); that is how a layout's `subtabs` (other layouts by name,
  resolved by `ctl::tabCreateParams`, one level) open. `promoteTab`
  (`tab.promote`) swaps a subtab with the tab heading its group and
  re-points the others; ids and panes stay. How a group looks is the
  client's business (the web page lists the tabs flat), but whether the
  user folded it is kept here, as `collapsed` on the tab heading it
  (`setTabCollapsed`), so it survives a reattach, is the same in every
  window and goes into the session file. A group unfolds when a tab joins
  it, and the flag passes on with the head (promoted, or closed).
- IDs are 64-bit integers, monotonically increasing per daemon run, never
  reused.
- When a shell exits: its pane is removed, the tree collapses, and if the tab
  becomes empty the tab is removed. The client is told via `layout.changed`.
  No confirmation (a shell exiting on its own never asks).

### 2.2.1 Session file (`session_store.h`)

Everything above lives in the daemon's memory, so it survives the GUI but
not the daemon: a reboot, a crash, Quit and Kill All Sessions, or an
upgrade whose protocol the running daemon doesn't speak. `SessionStore`
keeps a copy of what is needed to open the tabs again and rebuilds them in
the next daemon. It is on when the GUI's `session.restore` setting is
(default on; the GUI sends it as `restore_session` with `session.attach`
and `session.configure`). Until a client sends `true`, and for a daemon
started with `MATUTE_SESSION_RESTORE=0`, the file is neither read nor
written.

- **What is saved**: tabs in order (a subtab marked `"subtab": true`, which
  ties it to the nearest tab before it that isn't one; if that tab can't be
  read or reopened, the first of its subtabs stands in; a folded group
  marked `"collapsed": true` on its tab, set again once its subtabs are back), custom names, each split tree with its
  current ratios, every pane's directory, the focused pane of each tab and
  the active tab. Exec panes of a layout also keep their command and
  `hold`. Not saved: running programs, agent state, commands a
  layout typed into a shell, and a split's `default_ratios` (the restored
  ratios become the ones a double-click on the divider goes back to).
- **Terminal text** (`session.restore-scrollback`, sent as
  `restore_scrollback`; default on): each pane's last `kSavedHistoryRows`
  (2000) rows of its primary screen, as text with SGR colors
  (`VtTerminal::historyText`: the formatter in VT mode with no extras,
  soft wraps joined), in `scrollback/pane-<id>.vt` next to the session
  file (directory 0700, files 0600: terminal text can hold anything). The
  session file names each pane's file (`"history"`, in pane order). Panes
  that printed since their last file are written again every 30 s, with
  a session write if they have no file yet, when their process ends, and
  at shutdown; a pane showing a full-screen program (alternate screen)
  keeps the file from before it. A pane's file is deleted by the session
  write that no longer lists the pane (`pruneHistory`), not when the pane
  goes: shells killed moments before the daemon at system shutdown keep
  their text for the restore, like their tabs (see Shutdown below). Turning
  the setting off deletes them all. On restore
  the text is replayed into the new terminal before its shell prints
  anything (`VtTerminal::restoreHistory`), followed by a reverse-video
  line: "Restored history, saved <date>. Nothing above this line is
  running." The lines of earlier restores, saved with the text, are left
  out (`dropRestoreNotes` finds them by their style: one faint,
  reverse-video run), so a pane restored many times shows only the last
  one. The file is not trusted: `sanitizeHistory` lets only printable
  text, tabs, line ends and SGR sequences through, so a tampered file
  can't set modes, write the clipboard, change the title or make the
  terminal answer a query into the shell (PTY writes are dropped during
  the replay as well). Names from the session file must match
  `pane-<digits>.vt` and are only opened inside the scrollback directory.
  After a restore the old files are removed: the new panes have new ids
  and get their own.
- **Where**: `session.json` in `$MATUTE_STATE_DIR`; else, when
  `MATUTE_RUNTIME_DIR` is set (tests, `run.sh`), in that directory, so a
  daemon with its own runtime directory can never write over the installed
  one's tabs; else `$XDG_STATE_HOME/matute` (`~/.local/state/matute`). Mode
  0600: it names directories.
- **Format**: indented JSON, `{"version": 1, "active_tab": <index>, "tabs":
  [{"name"?: "...", "layout": <template>, "history"?: ["pane-1.vt", ...]}]}`, where a template is the
  `tab.create` layout template (docs/protocol.md §5.1) with absolute `cwd`s
  and wider bounds (`kSavedTabLimits`: a tab can be split past what
  `tab.create` accepts). `version` is the file's own (`kSessionFileVersion`),
  deliberately not the protocol version: the file is what carries the tabs
  from an old daemon to a new, incompatible one.
- **Writing**: `layoutChanged` and `paneMetaChanged` start a 1 s timer;
  the write serializes `Session::snapshot()` and is skipped when the bytes
  are the ones already on disk (titles change constantly, the file rarely).
  `QSaveFile` replaces the file atomically. The write is synchronous on the
  daemon's loop: a few kilobytes, at most once a second.
- **Shutdown**: `Server::shutdown` calls `finish()` before it signals any
  pane, which writes one last time and then stops, so the panes dying
  doesn't empty the file. When the system goes down, shells can be killed
  moments before the daemon gets its own SIGTERM; a pane whose process ends
  by itself (`Session::paneExited`) therefore delays the write to 3 s after
  the last such exit, and `finish()` keeps the file as it was if one is
  still pending. The price: a shell you `exit` less than 3 s before Quit and
  Kill All Sessions comes back as a tab.
- **Restoring**: at the first `session.attach` of a daemon's life that has
  the setting on, after the client's shell and scrollback settings are
  applied and before the `create_tab_if_empty` tab. `Session::restore` opens
  each saved tab through the same `buildTemplate` as a layout (new shells
  in the saved directories, `$HOME` for one that is gone, exec panes run
  their command again) after any tabs that exist already. It never happens
  twice, and never after this daemon wrote the file itself. The parser
  trusts nothing: a tab that doesn't parse is skipped, and a file that is
  unusable or only partly restored is copied to `session.json.bad` before
  the next write replaces it (moved there if it can't even be read). If
  neither works, the daemon never writes the file in its lifetime.

### 2.3 PTY and child process (`pty.h`)

- `forkpty()` with the initial window size. Before forking, the parent
  prepares everything the child needs (argv, a complete envp array, cwd
  string), so between `fork` and `execve` the child only calls
  async-signal-safe functions: `chdir`, `sigprocmask`, `sigaction`
  (reset to default), `execve`, `_exit`.
- Command: the user's login shell from `getpwuid(getuid())->pw_shell`,
  falling back to `$SHELL`, then `/bin/sh`, started as a login shell
  (`argv[0] = "-<basename>"`). `MATUTE_SHELL` overrides it (tests).
- Environment: the daemon's environment plus `MATUTE_SOCKET`,
  `MATUTE_PANE_ID`, `TERM=xterm-256color`, `COLORTERM=truecolor`,
  `TERM_PROGRAM=matute`, `TERM_PROGRAM_VERSION=<version>`.
- Resize: `ioctl(TIOCSWINSZ)` with cols/rows and pixel size, then
  `VtTerminal::resize`. Pane size is decided by the GUI (mirrors can't
  resize); with no GUI attached the last size is kept.
- Foreground process: `tcgetpgrp(master)` → `/proc/<pgid>/comm`. Reported on
  request (`pane.info`, `tab.close_info`) so the UI can say what a close would
  kill.
- Working directory for new panes: the focused pane's OSC 7 directory (a
  `file://host/path` URI, percent-decoded, host must be empty, `localhost` or
  our hostname), else `/proc/<fg pgid>/cwd`, else `/proc/<shell pid>/cwd`,
  else `$HOME`.
- All descriptors are `UniqueFd` (move-only RAII). The master fd is
  `O_CLOEXEC`.

### 2.4 VtTerminal (`vt_terminal.h`) — the only libghostty-vt user

A small class owning one `GhosttyTerminal`, one `GhosttyRenderState` with its
row iterator and row-cells handles, one key encoder, one mouse encoder and
one formatter. Everything else in the codebase sees C++ types only.

Setup per terminal:

| What                         | libghostty-vt call                                                       |
|------------------------------|--------------------------------------------------------------------------|
| Create                       | `ghostty_terminal_new(nullptr, &t, cols, rows)`                          |
| Scrollback                   | `OPT_SCROLLBACK_MAX_LINES` (the setting, 10000 by default) **and** `OPT_SCROLLBACK_MAX_BYTES = kMaxScrollbackBytes` (1 GiB per pane; the library's byte default is only 10,000 bytes, see §8) |
| Replies (DSR, DA, DECRQM…)   | `OPT_WRITE_PTY` → appended to the pane's PTY output buffer               |
| Title (OSC 0/2)              | `OPT_TITLE_CHANGED`, then `ghostty_terminal_get(DATA_TITLE)`             |
| Directory (OSC 7)            | `OPT_PWD_CHANGED`, then `DATA_PWD`                                       |
| Bell                         | `OPT_BELL`                                                               |
| OSC 9 / OSC 777              | `OPT_DESKTOP_NOTIFICATION`                                               |
| OSC 52 write                 | `OPT_CLIPBOARD_WRITE`: forward `text/plain` up to `kMaxClipboardBytes` (also `OPT_CLIPBOARD_WRITE_MAX_BYTES`) to the client, reply SUCCESS |
| OSC 52 read                  | no `OPT_CLIPBOARD_READ` callback installed → reads are denied            |
| Synchronized output (2026)   | `OPT_RENDER_HOLD`: don't flush that pane while held (1 s safety timeout) |
| Full reset (RIS)             | `OPT_RESET`: refresh title/cwd                                           |
| XTVERSION                    | `OPT_XTVERSION` → `"matute <version>"`                                   |
| Size reports                 | `OPT_SIZE` → current cols/rows/cell pixels                               |
| Kitty graphics               | `OPT_KITTY_IMAGE_STORAGE_LIMIT = 0` (images are out of scope)            |
| Terminfo name (XTGETTCAP TN) | `OPT_TERMINFO_NAME = "xterm-256color"`                                   |
| Colors                       | `OPT_COLOR_FOREGROUND/BACKGROUND/CURSOR/PALETTE` from the client theme (§4.4) |
| Cursor shape                 | `OPT_DEFAULT_CURSOR_STYLE` from `cursor.shape`: the library keeps a program's own DECSCUSR choice and applies the default to cursors still at it, and on `CSI 0 q` |

Callbacks run synchronously inside `ghostty_terminal_vt_write` and never
re-enter the terminal; they only record into the `Pane` (a flag, a string
copy, bytes appended to a buffer). Effects that reach the client (bell,
notification, clipboard, title) are queued and sent after the write returns.

Capabilities used:

- **Output**: `ghostty_terminal_vt_write(bytes)`.
- **Dirty tracking**: `ghostty_render_state_update`, the global
  `DATA_DIRTY` (FALSE / PARTIAL / FULL), `row_iterator_next_dirty`, per-row
  cells with `ROW_CELLS_DATA_GRAPHEMES_BUF`, `STYLE`, resolved `FG_COLOR` /
  `BG_COLOR`, raw cell `WIDE`, the cursor struct (`DATA_CURSOR`) and colors
  (`DATA_COLORS`), then `ghostty_render_state_clean`.
- **Modes the client needs**: `DATA_MOUSE_TRACKING`, `DATA_ACTIVE_SCREEN`,
  `DATA_CURSOR_VISIBLE`, and `DATA_MODE` for focus reporting (1004),
  bracketed paste (2004) and alternate scroll (1007).
- **Scrollback reads**: `ghostty_terminal_grid_ref` with
  `GHOSTTY_POINT_TAG_SCREEN`, then `ghostty_grid_ref_cell/row/style/graphemes`.
  A screen-row lookup walks the page list from the top, so it is done once
  per row (first and last column) and the row's other cells reuse that ref;
  OSC 133 prompt scans, which need one lookup per row, stop after
  `kSearchBudgetMs`.
  The headers say this path is not meant for 60 fps rendering; it is only used
  for on-demand `pane.read_rows` pages (the live viewport always goes through
  the render state). Measured in milestone 2: 17–26 ms per 500-row page with
  10k lines of scrollback, so the GUI fetches 200-row pages.
- **Text extraction**: a formatter (`ghostty_formatter_terminal_new`, plain,
  `UNWRAP=true`, `TRIM=true`) with `OPT_SELECTION` built from two grid refs.
  Used for copy (`pane.selection_text`) and `matutectl dump`. Rectangle
  selections turn `UNWRAP` off for the call, so each row stays one line.
- **Run building** (`StyleTable`, `RowBuilder` in `vt_terminal.cpp`): cells
  become style runs; blank default-style cells are left out (uncovered cells
  are blank on the client) except inside a default-style run; colors are
  resolved to RGB with the snapshot's palette; one style table per message.
- **Input encoding**: `ghostty_key_encoder_set_from_terminal` +
  `ghostty_key_encoder_encode` (legacy, xterm modifyOtherKeys and the Kitty
  keyboard protocol are all handled by the encoder);
  `ghostty_mouse_encoder_set_from_terminal` + `_set(OPT_SIZE)` + `_encode`
  (with `TRACK_LAST_CELL=true`); `ghostty_focus_encode` when mode 1004 is on;
  `ghostty_terminal_paste` for pastes (bracketed paste handled by the
  library; it writes through `OPT_WRITE_PTY`).

- **Search** (`pane.search`): a `ghostty_search` per request (new, needle,
  `SELECT_SCROLL = NONE`, `ghostty_search_run`, `DATA_MATCHES`, free). The
  matches come back as selections of grid refs, converted to absolute
  screen points with `ghostty_terminal_point_from_grid_ref`. One blocking
  pass over the scrollback per request, on the daemon's loop; no search
  state is kept between requests, so an idle pane costs nothing.
- **Hyperlinks** (`pane.hyperlink`): `GHOSTTY_CELL_DATA_HAS_HYPERLINK` and
  `ghostty_grid_ref_hyperlink_uri` on the asked cell, then on its neighbors
  to find the run with the same target (across row ends for a wrapped
  link). Links are looked up on demand instead of travelling in every
  screen update: the wire format stays as it is, and only a Ctrl+hover
  pays for them.
- **History for the session file**: `historyText` / `restoreHistory` /
  `sanitizeHistory` (§2.2.1).

The daemon never scrolls the libghostty viewport: it always stays on the
active area. Scrollback browsing is entirely client-side via `read_rows`.

### 2.5 Screen updates (`screen_flusher.cpp`, `vt_terminal.cpp`)

Per pane and per client the daemon keeps a *pending* dirty set (bitset of
viewport rows + `full` flag) that accumulates across render
state updates. This decouples "what changed in the terminal" from "what this
client has received", which backpressure needs, and lets several clients
(the GUI and mirrors) each be owed something different.

1. PTY readable → read loop → `vt_write` → mark pane *touched*.
2. If the flush timer is stopped (idle), flush **immediately** and start the
   timer; otherwise do nothing (the next tick picks it up).
3. Flush: for each touched pane some client sees and that is not under a
   render hold, `render_state_update`, merge its dirty rows into the pending
   set of every client that sees it, `render_state_clean`; then, for each of
   those clients that is not backpressured, encode its pending rows into one
   `screen.update` and clear its pending set.
4. Timer tick with nothing touched → stop the timer (idle again).

So the first change after idle has zero added latency, and under sustained
output there is at most one update per pane per ~16 ms carrying only the
latest state; intermediate states are never queued.

Backpressure: if the client socket's `bytesToWrite()` exceeds 4 MiB, screen
updates for that client are skipped (pending sets keep accumulating). On
`bytesWritten` dropping below 1 MiB, the flush runs again and sends the
union, i.e. the latest state. PTY reading never stops because of a client,
and one slow client doesn't delay the others. Everything else (results,
layout, metadata) is queued whatever the backpressure, so a client that
lets 64 MiB pile up unread is dropped (`ClientConnection::kMaxQueuedBytes`;
the GUI reconnects and starts over from its attach). In the other
direction a client's messages are handled for about 5 ms per loop turn,
the rest on the next one, so one client sending requests as fast as it can
doesn't keep the loop from the PTYs and the other clients.

Mirrors are sent at most one update per pane per 50 ms
(`kMirrorIntervalMs`): their updates are JSON, which costs the daemon's one
loop several times what the GUI's binary ones do (protocol.md §5.3), and a
phone has no use for more. What is skipped stays pending, like under
backpressure.

Implementation: `ScreenFlusher` (owned by `Server`) keeps per pane a
*touched* flag, the render-hold state and the `ScreenDamage` of the last
snapshot (filled by `VtTerminal::collectDamage`, which reads and clears the
terminal's dirty state, so it runs once per pane and flush); and per client
and pane the damage still owed (`ScreenDamage::merge`), a `seq` counter and
the header (size, scrollback, cursor, modes, colors) last sent. An update without rows goes out only when that
header changed; colors are included only when full or changed. Clients
that attach with `"screen_encoding": "binary"` (the GUI) get each update
as a `kind = 0x02` frame (`ScreenUpdate::toBinary`), others a JSON
notification (the web bridge, whose page reads it as it is); the benchmark
in protocol.md §5.3 decided this. With no
client attached nothing is snapshotted; attaching marks every pane the
client sees for a full snapshot, sent on the next loop turn (after the attach
response). A new theme (`session.configure` with different colors) does the
same for the visible panes at once, since every cell's resolved colors may
have changed without any output. Synchronized output (2026) holds a pane
for at most 1 s.

"Visible panes": the GUI tells the daemon which tab is active
(`tab.activate`), and is sent that tab's panes. Panes in other tabs
accumulate pending state but are not
sent until their tab becomes visible (then they go out as a full snapshot).
A mirror is sent the panes it named with `session.watch` instead, whatever
tab they are in (a full snapshot each time it names them). The GUI may name
panes too (the tab peek, one pane while its card is open): it is sent them
as well as the active tab's.
Metadata (title, cwd, agent state, bell) is sent for all panes regardless.
A program can produce it as fast as it prints (a title or a bell in a
loop), so it is coalesced too: the first change goes out at once, then a
pane's metadata at most every 50 ms (`Session::kMetaIntervalMs`, which
also covers the `layout.changed` of a tab named after the pane) and its
bells, notifications and clipboard writes at most every 100 ms
(`Server::kEffectIntervalMs`), the latest of each kind.

### 2.6 Agent state (`agent_state.h`)

Per pane: `state ∈ {none, idle, working, needs_input, done}`, `agent`
(string, e.g. `claude`), `message` (string). A small pure state machine,
unit-tested:

| Event                                                            | Transition                      |
|------------------------------------------------------------------|---------------------------------|
| OSC 7501 report from the program in the pane                    | mapped state (§8 decision)      |
| `agent.notify(state)` from matutectl (scripts)                   | set state; `none` forgets the agent |
| OSC 133 prompt start                                             | `working`/`needs_input` → `idle` |
| user input to pane (key/text/paste) while `done`                 | → `idle`                        |
| `pane.focus` that moves focus *to* this pane from another while `done` | → `idle`                  |
| `pane.acknowledge` while `done` (the GUI: the pane is the active tab's focused one and its window is active; it shows such a pane as `idle` without waiting) | → `idle` |
| `needs_input` then `working` or `done`                           | normal set                      |
| OSC 7501 `done`/`error` after an acknowledged `done`, with no other report or notify in between | ignored (the program resent the same completion, e.g. Claude Code adding its after-turn summary) |
| pane closed                                                      | gone                            |

Desktop-notification policy lives in the GUI (it knows window focus and the
active tab); the daemon only broadcasts `pane.meta` with the new state.

OSC 9/777 notifications are forwarded with `from_agent` (the pane has an
agent state other than `none`); the GUI drops those (Claude Code can emit
its own OSC notifications, and we don't notify twice for one event).

### 2.7 Lifecycle and single instance (`main.cpp`, `runtime.h`)

- Web bridge (`web_bridge.h`): while a GUI's settings say `web_enabled`, the
  daemon runs `matute-web` as a child (`posix_spawn`; it inherits only
  stdio, every descriptor the daemon holds being close-on-exec, the instance
  lock included). Its exit is reaped with the shells' and it is started
  again with growing waits, at most 5 times in a row. It asks the kernel for
  SIGTERM when its parent dies, so it never outlives the daemon, whose
  socket it would have nothing to say to. See docs/web.md.
- Runtime dir: `$MATUTE_RUNTIME_DIR`, else `$XDG_RUNTIME_DIR/matute`. Created
  0700; refuse to start if it exists with another owner or wider permissions.
- Lock: `matuted.lock` in that dir, `flock(LOCK_EX|LOCK_NB)` held for the
  daemon's life. If the lock is taken → another daemon runs → exit 0. If the
  lock is free but `matuted.sock` exists → stale → unlink and listen.
  Socket chmod 0600 right after `listen` (QLocalServer `UserAccessOption`
  plus an explicit `chmod`).
- Detaching (`matuted --detach`, used by GUI autostart): fork; child
  `setsid`; fork again; close every fd ≥ 3 (`close_range`); stdin/stdout to
  `/dev/null`, stderr to the log file (`MATUTE_LOG_FILE`, run.sh sets
  `build/matuted.log`) or `/dev/null`. The parent waits until the socket
  accepts connections (≤ 3 s).
- `matuted` without `--detach` runs in the foreground (run.sh `--daemon`,
  systemd unit `Type=simple`).
- Clean shutdown (SIGTERM/INT/HUP or `daemon.shutdown`): SIGHUP every pane's
  process group, after 1 s SIGKILL the remaining ones, unlink socket, exit.
  Note: plain SIGTERM to the daemon also ends the sessions (their PTY master
  goes away). That is inherent; there is nothing else to keep them alive.
  The tabs themselves come back with the next daemon (§2.2.1).
- A daemon nothing can reach shuts down by itself: every 5 s
  (`Server::checkSocket`) it looks at its socket's path, and once the file is
  gone (the runtime directory was removed, say at logout) or is another
  daemon's, and no client is connected, it does the clean shutdown above.
  A client that is still connected keeps it alive. When the path holds
  another daemon's socket, the session file and scrollback are left to that
  daemon (`SessionStore::abandon`) and the path isn't unlinked.

## 3. Protocol layer (`src/protocol/`)

Shared by all three binaries, no Qt GUI types. Contents:

- `frame.h/.cpp`: `FrameDecoder` (incremental, bounded, 16 MiB max frame),
  `encodeFrame()`. The only other place allowed a `reinterpret_cast`.
- `messages.h/.cpp`: `kProtocolVersion`, method/notification name
  constants, `AgentState`, `PaneMeta`.
- `layout.h/.cpp`: the split tree and its JSON form.
- `screen.h/.cpp`: `ScreenUpdate`, `RowsPage`, `TerminalTheme` and the input
  events (`KeyInput`, `TextInput`, `MouseInput`, `FocusInput`,
  `ReadRowsRequest`, `SelectionRequest`) with `toJson()` /
  `fromJson() -> std::expected<T, QString>`.
- `params.h/.cpp`: the validated readers the above are built on. Every
  field read from JSON is type- and range-checked.

See `docs/protocol.md`.

## 4. GUI client (`src/client/`)

### 4.1 Structure

```
MainWindow (frameless QWidget)                        main_window.cpp
 ├─ TitleBar (interface.titlebar)                     title_bar.cpp
 │   ├─ AppHeader (app icon + "Matute" → main menu)
 │   ├─ ActionButtons: interface.buttons (default: Go Back | New Tab | New Subtab | Split Down | Split Right) (IconButton)  action_buttons.cpp
 │   ├─ focused pane's title (centered)
 │   └─ minimize | maximize/restore | close
 ├─ Splitter (1px divider + invisible 6px grab strip)  splitter.cpp
 │   ├─ Sidebar                                       sidebar.cpp
 │   │   ├─ header row (only with interface.titlebar = false; empty part = drag handle):
 │   │   │   AppHeader (wordmark hidden when the row is too narrow) + ActionButtons
 │   │   ├─ tab filter field + filter menu button
 │   │   ├─ TabList (one painted widget, overlay scroll indicator)   tab_list.cpp
 │   │   ├─ Go To Top | Go To Bottom (thin pills; scroll the list, dimmed at its ends, hidden while it all fits)
 │   │   └─ BackgroundSwitcher                        background_switcher.cpp
 │   └─ TerminalArea                                  terminal_area.cpp
 │       ├─ QStackedWidget: one page per tab = tree of Splitters with
 │       │   PaneFrame leaves (1px handles, 6px grab strips)    pane_frame.cpp
 │       │   └─ PaneFrame = PaneHeader (split tabs only) over a TerminalView
 │       └─ EmptyState (no tabs)
 ├─ WindowFrame: 8 invisible resize grips (startSystemResize)  window_frame.cpp
 ├─ PopupMenu (main menu; TabList has its own for the context menu)  popup_menu.cpp
 └─ Overlay (at most one: confirmations, About, license text,
     connection cards)                                overlay.cpp, about.cpp
```

- `DaemonClient`: QLocalSocket on the main thread, JSON-RPC request/response
  with callbacks, emits Qt signals for notifications. Autostarts `matuted
  --detach` (sibling binary of `matute`) if the connect fails.
- `MainWindow` keeps the daemon's `Layout` (replaced by every
  `layout.changed`) and a `PaneInfo` (title, cwd) per pane from `pane.meta`,
  and hands both to the `TabList` and the `TerminalArea`. All of them only
  send requests; the next `layout.changed` is what changes the view.
- `TerminalArea` reconciles widgets by id: frames (header + view) are reused by pane id and
  splitters by split node id, so a pane keeps its screen, history cache and
  scroll position when the tree around it changes. Widgets that leave a
  splitter wait in a hidden parking widget until they are placed again or
  deleted. A splitter keeps the daemon's ratios across resizes (QSplitter
  alone hands extra space out by stretch factors) and re-applies them when
  its children change; a finished divider drag sends `split.set_ratios`.
- Split dividers are `QSplitterHandle`s painted as border lines so the lines
  of nested splits meet. Side-by-side panes get a double line
  (`kPaneDividerWidth`, two 1px lines) that is easy to grab; stacked panes
  get a 0px divider that ignores the mouse itself: its grab strip lies along
  the top edge of the pane headers below it (a double line too when
  `panes.headers` is off). The sidebar's
  edge stays a 1px line. A double line's gap is filled with the terminal
  background at the panes' own opacity, so an animated background shows
  through it as it does through the terminals. Each handle owns an
  invisible grab strip (`kPaneDividerGrab` / `kDividerGrab` wide) laid over
  the neighbors' padding, that forwards the mouse to the handle; the 0px
  one's reaches `kHeaderDividerGrabAbove` px into the pane above and
  `kHeaderDividerGrabBelow` px into the header.
- Pane headers: in a split tab each pane gets a `kPaneHeaderHeight` bar with
  its title (from `pane.meta`, "Terminal" if none), its shortened cwd and a
  ✕ button that goes through `MainWindow::closePane` (same confirmation as
  `Ctrl+Shift+W`). A press on the bar focuses the pane like a click into it;
  dragging it (past the drag distance) moves the pane: the header only
  reports where the pointer is (`PaneHeader::dragMoved` / `dragDropped` /
  `dragCancelled`), `MainWindow::markPaneDrop` works out the drop
  (`TerminalArea::dropZoneAt`: the near half of the pane under the pointer,
  or a swap around its middle; `TabList::paneDropAt`: a tab's row, or the
  space below the rows for a tab of its own), marks it, and on the release
  sends `pane.move`. It is an in-window drag, not a `QDrag`: nothing leaves
  the window, and the header keeps the mouse grab throughout. Escape (caught
  by an application event filter, since the terminal has the keyboard), a
  right press or the window losing its activation cancel it.
  A double-click toggles the pane's zoom (`TerminalArea::toggleZoomOf`; if
  the first click's `pane.focus` isn't back yet, the zoom starts with the
  next layout, provided it focuses that pane). A zoomed pane keeps its
  header, so the same double-click ends the zoom.
- Divider menu: a right press on a divider (through its grab strip too) or
  on the header standing in for a 0px one (`Splitter::handleMenuRequested`
  → `TerminalArea::dividerMenuRequested`) opens
  `MainWindow::openDividerMenu` in the pane menu's popup: Reset
  (`resetSplit`), Reset All (`resetAllSplits`, every split of the active
  tab) and three places for the divider (Left/Top = 1/4, Half, Right/Bottom
  = 3/4 of the space its two sides hold together; `setDividerShare`). All of
  them only send `split.set_ratios`.
  A tab with one pane has no header, so it loses no height. With
  `panes.headers = false` no pane has one, and the stacked dividers become
  double lines like the side-by-side ones (`Splitter::refreshDividers`).
- Focus: the daemon's focused pane is the truth. Clicking a view (a
  `MouseFocusReason` focus-in) sends `pane.focus`; keyboard focus follows
  `layout.changed`, so it never echoes back. The focus actions (`focus-*`,
  unbound by default) pick the neighbor geometrically (the pane on that side
  overlapping the focused one the most across the movement axis).
- Zoom (`zoom-pane`, unbound by default) is client-only: `TerminalArea` hides
  the branches beside the focused pane's at every split level, so QSplitter
  gives it the whole tab; the hidden panes keep their PTY size (hidden views
  never send `pane.resize`). It ends when the focus moves to another pane or
  the tab is down to one pane. The resize actions (`move-divider-*`, unbound by
  default) move the divider next to the focused pane a few cells and report the
  shares with `split.set_ratios`.
- Key bindings: the actions, their file names, labels and default keys are
  one catalogue in `config/keybindings.cpp` (QtCore only, so `matutectl
  config check` validates `[keybindings]` too). Only the 6 core terminal
  actions (`copy`, `paste`, `scroll-page-up`/`down`, `new-tab`, `close-pane`)
  have default keys so TUI apps and editors
  keep their keys; everything else starts unbound. The GUI's live table
  (`client/key_bindings.cpp`) is rebuilt from the settings on every apply;
  an action may have several keys or none. A pressed key matches as Qt
  reports it and, unless it is a Latin letter, also by its US-layout
  position (Ctrl+Shift+1 arrives as "!", Cyrillic letters), so bindings
  work across layouts. The checker refuses keys the terminal needs (letters
  without Ctrl/Alt/Super, bare Enter or arrows) and a key on two actions, so
  the live table never has conflicts from a saved file. `helpSections()`
  groups the table (plus the mouse gestures) and the Keyboard Shortcuts card
  shows only bound actions plus the mouse gestures. `TerminalView::event`
  accepts every `ShortcutOverride` (no Qt shortcut takes a key first) and
  `keyPressEvent` checks the table before sending anything to the daemon; Tab
  never moves focus. A double tap (`"ctrl ctrl"`) is stored as the bare
  modifier key (`QKeyCombination(Qt::Key_Control)`), which `actionForKey`
  never matches; `ModifierTaps` watches the window's `QWindow` (every key
  once, whatever has focus) without consuming anything, so the terminal still
  sees the modifier, and fires on the second clean tap of a run.
  Middle-button gestures (`"middle up"`) are stored as key codes no keyboard
  sends (`config::gestureKey`), so conflicts, formatting and the Key Bindings
  window handle them as keys. `TerminalView` holds a middle press back only
  while some gesture is bound (`hasGestureBindings`): `GestureTracker`
  (`mouse_gestures.h`) follows the drag and the release runs the gesture's
  action or shortcut, or pastes when the pointer didn't move. A program
  tracking the mouse gets the button as before unless Shift is held.
  Custom shortcuts (`[keybindings] custom`, `config/custom_shortcuts.h`) are
  keys that run a `ButtonCommand` (a shell command or a layout); the live
  table keeps them beside the actions and matches them the same way
  (`customShortcutForKey`), and the checker refuses a key that an action or
  an earlier shortcut already has. `MainWindow::runButtonCommand` runs them,
  as it runs the title bar buttons. The Key Bindings window
  (`key_bindings_window.h`) edits both and writes the section back with
  `config::setKeyBindings`, which keeps unchanged lines (and comments) as
  written, writes only keys that differ from the defaults, and re-parses the
  result to check it reads as intended before saving.
- `KeyMap` (`key_map.cpp`): physical key from `nativeScanCode() - 8` (evdev)
  with a `Qt::Key` fallback; the unshifted codepoint is a heuristic (a typed
  letter's lowercase form, else the US layout's character for the key), so
  Kitty keyboard reports are exact on US layouts and for letters on others
  (decided in milestone 2; libxkbcommon would make it exact everywhere).
  With Ctrl held (no text left) an ASCII `Qt::Key` replaces the physical
  key, so Ctrl+C is the layout's C on Dvorak or AZERTY.
- `Theme` (`theme.h`): all UI tokens and the terminal palette, in one place.

### 4.2 TerminalView

- Holds a `ScreenModel` per pane: viewport rows as style runs (each run
  carries its resolved `Style`) received from `screen.update`, cursor,
  modes, colors, and a `history` cache of rows fetched with
  `pane.read_rows`, keyed by absolute screen row (dropped on a width change
  or when scrollback shrinks; at most 5000 rows, farthest from the view
  first). The view either follows the output or sits at an absolute top row.
- Paints with `QPainter` into a backing `QImage` at device-pixel
  resolution; only dirty rows are repainted into the image, then the widget
  blits it; the cursor is drawn over the blit (blinking never touches rows).
  Painting lives in `TerminalRenderer`, shared with `--screenshots`.
  Plain-ASCII runs the primary font covers are drawn as one `QGlyphRun` per
  run from a `QRawFont`, each glyph placed on the cell grid (no shaping, no
  drift between font advance and cell width). Other text is drawn cell by
  cell with `drawText`, so Qt/fontconfig fallback handles CJK, emoji and
  symbols. Wide cells span two columns.
- **Bundled fonts** (`client/fonts.cpp`, `resources/fonts/`): JetBrains Mono
  (the default `font.family`), Inter (UI) and Symbols Nerd Font Mono are
  compiled into `matute` and registered with
  `QFontDatabase::addApplicationFontFromData` on the first
  `theme::terminalFont()`/`uiFont()` call, for this process only. A family
  the system already has is skipped, so an installed copy wins. The symbols
  font is listed after the primary families, so it only supplies glyphs they
  lack (the Private Use Area icons) and never sets the cell metrics. A
  `font.family` that isn't installed falls back to JetBrains Mono; an empty
  one asks for fontconfig's `monospace`. A generic name (`monospace`,
  `sans-serif`, `serif`) is first resolved to the family it stands for
  (`theme.cpp concreteFamily`): Qt skips such an alias when a concrete
  family follows it in the list, and ours always ends in the bundled fonts.
- **Animated background** (`background.animation`, off by default): one
  `BackgroundView` (`QOpenGLWidget`) under `TerminalArea`'s tab stack, so
  every tab and split shares a single running animation. Each preset is a
  GLSL fragment shader (the subset GLSL 1.20 and ES 1.00 share) that renders
  the next frame into one of two half-resolution framebuffers from the
  other, which gives Milkdrop-style feedback trails; a second pass scales it
  up with the brightness. It steps at 30 fps while the window is exposed, focused
  or not unless `background.pause-unfocused` (checked on each timer tick;
  window events don't reliably reach child widgets).
  A change of preset crossfades: the old preset's last frame stays as a
  texture under the new one for a couple of seconds, and the new preset's
  buffers start from that frame too. `"random"` is resolved inside
  `BackgroundView` (a preset from `background.rotate-set`, changed every
  `background.rotate-minutes` on the same timer tick); the pick is runtime
  state, never written to the file, and reaches the switcher through
  `TerminalArea::backgroundPresetChanged`. `background.hue` and
  `background.saturation` are applied in the display pass, so they tint
  every preset without touching the shaders (the switcher's swatches follow
  them). The `next-background` action steps like the switcher's arrow, or
  asks the view for another pick under `"random"`. A tab can carry its
  own background (`tab.set_background`, kept by the daemon as a bare name
  like the tab's color): `MainWindow::applyLayout` puts the active tab's
  (a subtab's falls back to its parent's) in `theme::setTabBackground`,
  and `theme::backgroundAnimation()` — that, else the setting — is what the
  view, the terminals' opacity and the switcher read. Switching tabs
  fades faster than rotation does. The GL widget is made the first time
  the setting or any tab in the layout needs it, and then kept (hidden
  while nothing is animated): the window is GPU-composited for good by
  then, so destroying it would save little and cost a hitch on the way back.
  The terminals then paint their default background at `background.opacity`
  (the row fill uses `CompositionMode_Source`, so repaints never stack alpha)
  and drop `WA_OpaquePaintEvent`; Qt punches a transparent hole for the GL
  widget in the backing store and composites the window on the GPU. The GL
  widget isn't made until an animation is first needed, so the default
  stays on the plain raster path. The offscreen platform has no usable OpenGL, so
  `--screenshots` renders the `window-background-*` shots only on a real
  platform (`QT_QPA_PLATFORM=wayland`). The sidebar's `BackgroundSwitcher`
  changes `background.animation` by editing the user's file
  (`config::setSetting`: the value replaced in place, comments kept) and
  saving it through `SettingsStore`, so the file stays the one source of
  truth and the change applies like any other.
- Box drawing (U+2500–U+257F) and block elements (U+2580–U+259F) are drawn
  procedurally (`box_drawing.cpp`): lines per direction and weight from a
  table generated from the Unicode names, arcs, dashes, diagonals, eighths,
  quadrants and shades. Font glyphs for them only span ascent + descent and
  leave gaps between rows; the shapes fill the cell exactly. The same goes
  for braille (U+2800–U+28FF, square dots on a 2 × 4 grid that divides the
  cell, so dot graphs keep an even pitch across cells), sextants
  (U+1FB00–U+1FB3B, 2 × 3 blocks) and the Powerline separators
  (U+E0B0–U+E0BF: arrows, half circles, corner triangles, diagonals, with
  their flat sides on the cell edges).
- The terminal font is converted to a pixel size at screen DPI once (a
  `QImage` defaults to 72 DPI, which would shrink point-size fonts).
- Cell metrics are computed in **device pixels**: `cellW = ceil(advance ×
  dpr)`, `cellH = ceil((ascent+descent+leading) × dpr)`, so every cell and
  row starts on an integer device pixel and there are no seams at fractional
  scales (1.25, 1.5, …). Re-computed on `devicePixelRatio` change.
- Bold, italic, faint, underline (single/double/curly/dotted/dashed, with
  underline color), strikethrough, overline, inverse, invisible; cursor
  styles block / hollow block (unfocused) / bar / underline, blinking when
  the terminal asks.
- 8 px inner padding painted in the terminal background.
- Resize → cols/rows from the padded area → `pane.resize` (debounced to one
  per event-loop turn).
- IME: `WA_InputMethodEnabled`; `inputMethodQuery` returns the cursor
  rectangle and font; preedit text is drawn at the cursor (underlined) and
  never sent; commit text goes to the daemon as `pane.input.text`.
- Mouse:
  - Ctrl+hover underlines `http://`/`https://` URLs (joining soft-wrapped rows,
    trimming trailing punctuation and unmatched brackets, `url_detect.cpp`),
    and Ctrl+click opens them via `QDesktopServices::openUrl`.
  - If the daemon reports mouse tracking on and Shift is not held: press,
    release, motion and wheel go to the daemon (`pane.input.mouse`). A left
    press also clears a selection made with Shift held.
  - Otherwise: left-drag selects (character), double-click word,
    triple-click line; selection is in absolute screen coordinates so it
    works across scrollback. Selection → PRIMARY on release (and CLIPBOARD when
    `terminal.copy-on-select = true`); Ctrl+Shift+C → `pane.selection_text` →
    CLIPBOARD. Middle-click pastes PRIMARY; right-click opens the pane context
    menu (Copy, Paste, Split, Zoom, Close).
  - Wheel: scrolls local history (fetching 200-row pages with `read_rows`
    for the visible rows plus a margin; rows not fetched yet paint blank for
    a moment) and shows the scrollbar. On the alternate screen with mode
    1007 on, wheel becomes arrow keys (sent as key events). Typing, pasting
    or an IME commit returns to the live output.
  - Scrollbar (`terminal.scrollbar`), painted by the view on its right
    edge, never a child widget. `overlay` (default): a thin thumb over the
    last cells, shown while scrolling, resting subtly visible while scrolled
    back and fading out at the bottom; under the pointer it gets wider and
    stays. A left press in that 12 px strip drags the thumb, or on the track
    brings the thumb's middle there and drags on (`dragScrollbar` →
    `scrollView`, the same path as the wheel). The strip takes the press
    before selection and before a mouse-tracking program, but only while
    there is history, never on the alternate screen, and not with Shift
    held. `always`: the same thumb, always visible, in a strip kept free
    right of the grid (`scrollbarGutter`; `fitGrid` is what `pane.resize`
    sends, so the pane is a column or two narrower). The strip is reserved
    whether or not there is history: a bar that came and went would resize
    the PTY each time. `off`: nothing painted, nothing grabbed.
  - Bottom button (`terminal.jump-to-bottom`, on by default): a child
    `QPushButton` in the lower right corner, left of the scrollbar's strip,
    shown only while the view is scrolled back (never on the alternate
    screen). It takes no focus; a click is `returnToBottom`, the same as
    typing or ScrollToBottom.
  - Alt+drag makes a rectangular selection. Qt 6 delivers a double click as
    press, release, press, double-click, release; clicks are counted on the
    presses.
- Focus in/out → `pane.input.focus` (the daemon only writes it if mode 1004
  is on).
- **Find** (`Action::Find`, unbound by default; `find_bar.h`): a `FindBar` child
  widget in the pane's top right corner. Its text goes to the daemon as
  `pane.search` 120 ms after the last key; the view keeps the matches
  (absolute coordinates plus the `history_dropped` they were numbered
  with, so rows dropped meanwhile shift them), paints them over the rows
  (the current one stronger and outlined) and scrolls a match into the
  middle of the view when it is out of sight. A new search starts on the
  last match at or above the bottom of the view; Enter goes up, Shift+Enter
  down, both wrap. While the bar is open, new output triggers the same
  search again at most every 400 ms and the current match is kept by
  position. Keys the field doesn't use reach the view as its parent: app
  bindings run, nothing is sent to the terminal.
- **Links**: Ctrl+hover underlines a URL found in the text (`url_detect.h`)
  at once and asks the daemon whether the cell carries an OSC 8 link
  (`pane.hyperlink`, once per cell). If it does, the link's cells are
  underlined instead and a tooltip shows the target, since the text of
  such a link doesn't. Ctrl+click opens it. Only `http`, `https`, `mailto`
  and local `file` targets are offered.

### 4.3 Window, sidebar, overlays

As specified in the prompt's "UI design". Highlights of the mechanics:

- Frameless `QWidget` (`Qt::FramelessWindowHint`) with our own title bar
  (`TitleBar`, on unless `interface.titlebar = false`, kept in
  fullscreen): the menu button on the left, the focused pane's info in the
  middle, minimize / maximize / close on the right. The info is the pane's
  title, its directory (`~/...`, or `host:/path` when OSC 7 names another
  host, as inside ssh; hidden when the title already shows it), a `2/3`
  pill for its position in a split, and its agent status unless none/idle
  (`makeTitleInfo`). When space is short the status, then the pill, then
  the directory (elided from the left) give way before the title elides;
  hovering cut info shows all of it in a tooltip. Its empty part and the
  menu button start `windowHandle()->startSystemMove()` once a press moves
  past the drag distance; a double-click toggles maximize; a click on the
  menu button opens the main menu. With the title bar off, the same menu
  button (`AppHeader`) and the same action buttons sit in a row at the top
  of the sidebar, whose empty part moves the window like the title bar's;
  the menu button drops its "Matute" wordmark (`setWordmarkVisible`, from
  `Sidebar::fitHeaderRow`) when the row is too narrow for it, and the sidebar
  stays at least as wide as the row's icons. Because the first click of a double-click already opened the
  menu, the menu passes a second press on the header (within the
  double-click interval) back as "maximize" (`PopupMenu::setDoubleClickZone`).
- **Subtabs in the tab list**: `TabList` keeps two lists, the tabs the
  filter keeps (`m_matching`, what `visibleTabs()` returns, so Go Back and
  the attention queue reach folded subtabs) and the tabs with a row
  (`m_visible`, `buildRows`): without a filter every tab that isn't a
  subtab plus the subtabs of the groups that aren't folded; with
  one, the matches. `groupFolded` decides: the layout's `collapsed` (the
  default: the user folds by hand, through `foldRect`'s chevron left of
  the close button and shown with it, the menu or `Action::ToggleGroup`, all of which only
  send `tab.set_collapsed`), or with `tabs.auto-collapse` every group but
  the active tab's (`m_activeGroup`). A folded group's row rolls up its subtabs
  (`rowUrgentPane`, `rowHasBell`, the `+N` pill from `foldedSubtabs`), is painted active while one
  of its tabs is (`rowOf` is the row a tab is in),
  goes to the tab that asks for attention, else where the group was used
  last (`foldedRowTarget`, `groupTarget`, `m_lastInGroup`), and
  closes as a group (`withFolded`). Subtab rows are indented by
  `rowRectAt`, so hit tests, the rename editor and the row's buttons follow;
  `paintGroupRails` draws a thin line down that indent, in the group's
  color, from under the tab to its last subtab row.
  A drag stays among siblings: a subtab between its group's rows
  (`dragRange`), any other tab with every group folded meanwhile
  (`m_foldAll`), so rows and `tab.move` indexes line up. `MainWindow`
  steps `cycleTab` through the rows (`rowStepTarget`: a collapsed group is
  one stop), `goToTab` by group and `cycleSubtab` inside one.
  Closing a tab with subtabs (`MainWindow::closeTab`, from any path: the
  "x", the menu, a middle click, Close Tab, the last pane) always goes
  through `closeTabWithSubtabs`: one card with Close This, Close Subtabs
  and Close Group, whatever `tabs.confirm-close` says.
- Tooltips of the sidebar's bottom rows (the Go To Top / Go To Bottom
  buttons and the background switcher) go
  through `TipAbove`, which shows them centered above the button: a
  `QToolTip` placed under the cursor at the window's bottom edge runs past
  it, and the Wayland compositor then moves it far from the control.
- `TipGuard`, an application-wide event filter, watches every tooltip
  window as it shows (`QToolTip`'s and `TipAbove`'s). On Wayland a tooltip
  is an xdg_popup and Qt's screen-edge check works in window-relative
  coordinates, so a tip near the bottom of the work area got slid up over
  the pointer; the pointer then "left" into it and `QToolTip` hid it at
  once. The guard makes tooltip windows transparent for input, moves a tip
  that starts too close below the cursor clear of the cursor image, and
  flips one that would run past its window's bottom to above the cursor.
- `WindowFrame` puts eight invisible grips (edges and corners, 6px) over the
  window that call `startSystemResize(edges)`; they are hidden while
  maximized or fullscreen and stay above overlays.
- `QSettings` stores `window/size`, `window/maximized`, `sidebar/width`,
  `sidebar/visible`. `QGuiApplication::setDesktopFileName("com.merkoba.Matute")`
  matches `dist/com.merkoba.Matute.desktop`; the hicolor icon is
  `resources/icons/app-icon.png` (PNGs scaled at build time; the 256 px one
  is also compiled in as the window icon and drawn inside the UI: sidebar
  header, About card, empty-terminal state).
- Overlays (`Overlay`) are child widgets of the window, never native
  dialogs: a dimmed full-window layer that fades in and a centered card.
  Keyboard focus stays inside the card; Escape and clicks on the dim press
  the cancel button; the accept button (the dialog's main action) has the
  initial focus, so Enter confirms. Only one overlay is open at a time.
- Close confirmations: closing a tab always asks (`tab.close_info`:
  "2 panes · running: claude, vim"); closing one pane of a split asks only
  if `pane.info` reports a foreground program other than the shell.
- Main menu: New Tab, Split Right/Down, Toggle Sidebar, Fullscreen,
  Color Theme… (a second menu of `colors.theme` values, one submenu per
  group; the highlighted theme is previewed in the terminals, the chosen
  one written to the user's file), Layouts… (the `LayoutsWindow`: tab
  layouts added, edited and removed with a diagram of the shape; Save
  rewrites only the changed `[layouts.<name>]` sections of the user's file,
  `config::setLayouts`), Settings…, About, Minimize, Maximize/Restore, Close Window, Quit
  and Kill All Sessions… (confirmation, `daemon.shutdown`,
  `DaemonClient::stop()` so no new daemon starts, then the window closes).
- The command palette (`command_palette.h`, `Action::CommandPalette`,
  unbound by default; the title bar's button and the main menu): a field over a list of every action
  with its shortcut, "Go to Tab: <name>" for the other tabs, "New Tab:
  <layout>" for the configured layouts, "Save Tab as Layout…" and About. Every
  word typed must occur in a row's label; rows starting with the text come
  first. It closes before running a row, so the row can take the focus
  (rename field, menu). Actions that belong to a pane (Copy, Paste, Find,
  scrolling) run on the focused pane's view. The labels of the last 8 rows
  run are kept in QSettings (`palette/recent`); within each match group those
  rows come first, the most recent one leading, so an empty filter starts
  with the commands used last.
- The window's buttons (`interface.buttons`, `config/buttons.h`): a list of
  `{ icon, action | layout | run | combo [, enter] [, middle = { the same } ] }` checked by `config_file.cpp` (a
  button that can't work is a warning and is left out). None is built in: the
  setting's default is Go Back, New Tab, New Subtab, Split Down and
  Split Right, and a file that lists buttons shows only those.
  `ActionButtons::setButtons` builds them (both sets; a bare `ActionButtons`
  starts with `theme::settings().buttons`) and gives some actions' buttons
  their extras: Go Back dims and takes the attention color, New Tab anchors
  the layout picker. `MainWindow::runCustomButton` runs the action like the
  palette does (new-tab through `openNewTab`; a middle click runs the
  button's `middle` command the same way, which is how the default split
  buttons split left / up), opens a new tab with the layout, or
  has the focused `TerminalView` type the command (`runCommand`: each line as
  `pane.input.text`, then Enter as a `pane.input.key` press and release,
  since the daemon drops control characters from text; `enter = false`
  leaves the last line at the prompt). A `combo` (`config/combo.h`: steps
  separated by `=>`, parsed by `parseCombo`, checked when the file is read)
  goes to `ComboRunner`, which runs a step through
  `MainWindow::runComboStep` and starts the next once the daemon has
  answered everything that step asked for: it sends `session.list` as a
  marker after the step and repeats it until a round trip goes by with no
  other request sent (`DaemonClient::requestsSent`), since replies come in
  order and a layout change is sent before the reply to what caused it. So
  `new-subtab => run claude` types into the new pane with no timer; `wait`
  steps are the only delays. Custom shortcuts (`[keybindings] custom`) take
  `run`, `layout` and `combo` the same way. The Buttons window (`buttons_window.h`, main menu and
  palette) edits the list and saves it with `config::setSetting`. The
  default buttons are not written: saving them takes `interface.buttons` out
  of the file (`config::unsetSetting`), so the row follows the defaults of
  later versions.
- About lists the third-party components (`about.cpp`, in sync with
  `THIRD_PARTY.md`) and shows their full license texts, compiled in from
  `resources/licenses/`.

### 4.3.1 Connection states and reattach

- Closing the window only closes the socket; the daemon frees the attach
  slot and keeps every pane running at its last size. A new window attaches,
  receives the full layout (tabs, names, split tree, ratios, active tab,
  focused panes) and every pane's metadata, rebuilds the widget tree from
  it, resends its pane sizes and gets full screen snapshots.
- `DaemonClient` states map to cards: `Disconnected` → "Daemon
  disconnected" with Reconnect (the 1 s retries, which start a new daemon
  if needed, continue behind it); `TakenOver` → "Open in another window"
  with Reattach Here; `Incompatible` → the two versions and Restart
  Daemon… The last terminals stay visible, dimmed, behind a card, and the
  card stays up while retrying until the outcome is known.
- Restarting an incompatible daemon: the GUI knows its pid from
  `SO_PEERCRED` on its own socket (old daemons may not report it), checks
  `/proc/<pid>/comm` is `matuted` (or `.matuted-wrappe`, the Nix package's
  wrapped binary), sends SIGTERM after a confirmation,
  waits up to 5 s for the process to go and then autostarts this build's
  daemon.

### 4.4 Colors

The interface (title bar, sidebar, menus, dialogs, settings and layouts
windows) has two color sets, dark and light (`interface.theme`: `"dark"`,
`"light"`, or `"auto"` for the desktop's preference via
`QStyleHints::colorScheme`). `theme.h` names each color by role
(`theme::Token`, e.g. `kText`, `kBgCard`); a token converts to the current
set's `QRgb` where it is used, so widgets never name a theme. The set is
chosen in `main.cpp` before the first widget exists and stays for the life
of the window (the setting applies after a restart, like
`interface.scale`): style sheets and cached colors are built once. The
terminals are separate, as follows.

The terminal palette (16 ANSI colors, foreground, background, cursor,
selection) comes from the user settings (§4.6; defaults in
`config/settings.h`). `colors.theme` names a built-in scheme
(`config/color_themes.h`); the parser applies it before the file's other
`[colors]` keys, which win over it, so the rest of the app only ever sees
the resolved colors. On `session.attach` (and `session.configure` when the
settings change) the client sends it to the daemon, which applies it to every terminal as the
default colors (`OPT_COLOR_*`), so programs that query or change colors
(OSC 4/10/11) see consistent values and the render state resolves palette
indices to RGB. Screen updates therefore carry resolved RGB colors (or "default").

### 4.5 Notifications (`notifier.h`)

`org.freedesktop.Notifications.Notify` via QtDBus (`DbusNotifier`), with
`actions = ["default", "Show"]`, hints `desktop-entry = "com.merkoba.Matute"`
and normal urgency, at most one notification per pane (`replaces_id`).
`app_icon` is the theme icon name when the app icon is installed (hicolor),
otherwise the path of a copy of the built-in icon in the cache directory
(runs from the build tree). Body
text comes from programs, so it is HTML-escaped when the server advertises
`body-markup`. All calls are asynchronous; the GUI never waits on D-Bus.

Policy (`MainWindow::notifyAgentChange`, `notifyFromPane`):

- A pane **entering** `needs_input` or `done` (a live `pane.meta` change, never
  the state found at attach) notifies if the user can't see it: its tab is
  not the active one, or the window is not active. Summary "Claude needs your
  input" / "Claude is done", body: the agent's message and the tab name.
- OSC 9/777 (`pane.notification`) notifies under the same visibility rule,
  except for panes with an agent reporting (`from_agent`), which notifies
  through its state.
- A pane **leaving** `needs_input`/`done` withdraws its notification
  (`CloseNotification`), and so does becoming visible (tab switch or the
  window getting active) or closing.

Clicking: the `ActivationToken` signal (spec 1.2) arrives before
`ActionInvoked`; the client stores the token, then on `ActionInvoked("default")`
sets `XDG_ACTIVATION_TOKEN` and calls `activateWindow()` (Qt's xdg-shell
plugin hands the variable to xdg-activation on `requestActivate`), and sends
`pane.focus`, which selects the tab and pane (and acknowledges `done`). If
the compositor refuses focus, the tab is still selected.

Tests replace the notifier with a fake (`MainWindow::setNotifier`), and the
test environment points `DBUS_SESSION_BUS_ADDRESS` at nothing so no test
can post a real notification.

### 4.6 User settings (`src/config/`, `settings_store.h`, `settings_window.h`)

One TOML file, `$XDG_CONFIG_HOME/matute/config.toml` (or
`$MATUTE_CONFIG_DIR/matute/config.toml`), written by the user and holding
only what they changed. QSettings keeps window state separately; that is
state, not settings, and never ends up in the file people edit.

- **Schema** (`config/schema.cpp kSpecs`): one row per setting with its
  table, key, the `config::Settings` member it fills (which gives its
  type), bounds, when it applies (live or new panes) and its documentation.
  The defaults are the member initializers of `config::Settings`, nowhere
  else. Validation, typo suggestions, the reference and the editor all come
  from this table, so adding a setting is a member, a row and the code that
  uses it.
- **Parsing** (`config/config_file.cpp`, the only toml++ user, header-only
  with exceptions off): TOML 1.0 syntax first, then every table, key and
  value against the schema. Errors (syntax, type, range, bad color) make a
  file unusable; warnings (unknown table or key, a value that isn't one of a
  setting's choices, e.g. a removed animation or theme) only skip that line; hints
  (a value equal to its default) are informational. Unknown names get the
  closest known one (edit distance with transpositions, `_` = `-`, prefixes)
  in the same table first, with an in-place fix, then from other tables.
  Positions are converted to UTF-16 columns for the editor.
- **Never stale**: the full commented reference is generated from the
  schema on demand (`buildReference`, `matutectl config default`), never
  written into the user's file, so new settings and improved defaults reach
  users who never touched them. Nothing writes TOML from a parsed tree: the
  editor edits text, and copying a setting in (`insertSetting`) adds one
  line, so comments and layout survive.
- **Full names**: a setting is written as `table.key = value` (a TOML dotted
  key), so one line carries all of it and can be copied alone; the
  reference, `insertSetting` and `setSetting` write that form. TOML only
  reads such a line as a setting above the first `[section]` header, so
  `insertSetting` puts it after the top-level values already there, else
  above the first header (and the comment attached to it), else at the end;
  only `[keybindings]` and `[layouts.<name>]` are written as sections. A
  file that groups a table under a `[table]` header is the same to the
  parser and keeps its style (the new key goes under that header). A full
  name found below a section (`keybindings.font.size`) is reported as
  misplaced (`Checker::misplacedSetting`) rather than as an unknown key,
  and a bare key at the top (`size = 12`) gets its full name as a fix.
- **SettingsStore** (GUI) loads the file at start (before the attach, so it
  carries the settings), watches the directory (editors replace files) and
  the file, and reloads after a 150 ms pause. A file with errors is not
  applied: the previous settings, or the defaults at startup, stay, and the
  main window shows a banner with Open Settings. Valid changes go to
  `theme::setSettings` → `TerminalArea::applySettings` (each view rebuilds
  its renderer: font, padding, colors, blink) → `session.configure` (theme,
  shell, scrollback).
- **SettingsWindow**: a separate top-level window (terminals stay visible
  while settings change live). My Settings is the file in a `CodeEditor`
  (TOML highlighting, line gutter with problem dots, wavy underlines,
  tooltips) checked 300 ms after typing stops, with a problem list and a
  fix button. Save refuses errors; warnings need a second Save. Reference
  is the generated text, read-only, searchable, and Copy to My Settings
  inserts the setting under the cursor (one undo step, value selected).
  Outside changes reload an unmodified editor and never overwrite unsaved
  edits.
- **interface.scale** is Qt's `QT_SCALE_FACTOR`: `main.cpp` reads it from
  the file before the `QApplication` exists (times an inherited value),
  then restores the environment so the autostarted daemon and its shells
  don't inherit it. It needs a restart (`Apply::Restart`; Save names such
  settings). The terminal font is divided by it (`theme::interfaceScale`),
  so `font.size` stays the on-screen size. Screenshots always use 1.

## 5. matutectl (`src/ctl/`)

Blocking `QLocalSocket` with timeouts (`waitForConnected`,
`waitForReadyRead`), no event loop.

- `list`, `dump <pane>`: 2 s timeout, errors are reported.
- `notify`: reads `MATUTE_PANE_ID`/`MATUTE_SOCKET`; if absent, or connect
  fails, or anything goes wrong → exit 0 silently. Total budget ~200 ms.
- `config check [PATH]` / `config default` / `config path`: the settings
  checker and reference from `src/config/` (§4.6), no daemon needed;
  compiler-style `file:line:col: error|warning|note: message` lines, exit 1
  only on errors.

## 5.1 matute-web (`src/web/`, `resources/web/`)

The web client's server and relay, and the page itself: docs/web.md.
`matutectl web` prints its address and token (`common/web_token.h`), finds
the address Tailscale serves it at (`ctl/web_address.h`) and can draw it as
a QR code (`ctl/qr_code.h`). The GUI's Web Access card
(`client/web_access.h`, main menu and command palette) shows the same in
the window and can turn `web.enabled` on.

## 6. Build (`CMakeLists.txt`, `flake.nix`, `third_party/ghostty/`)

- libghostty-vt is built by `zig build` from the pinned source (path passed
  as `-DMATUTE_GHOSTTY_SRC=...`) via an `ExternalProject`/custom command in
  `third_party/ghostty/CMakeLists.txt`, producing the static
  `libghostty-vt.a` and headers, imported as `ghostty::vt` with its include
  dir marked `SYSTEM`. Debug builds use `-Doptimize=ReleaseSafe` (keeps Zig's
  own safety checks; Debug Zig is very slow for `cat` of 100 MB), Release
  builds `ReleaseFast`. Only `matuted` (and the VT fuzzer) link it.
  With `-DMATUTE_GHOSTTY_PREFIX=...` nothing is built and an installed copy
  is imported instead: the Nix package builds libghostty-vt as its own
  derivation (`libghostty-vt` in `flake.nix`), so the Zig build, most of the
  package's build time, is reused until the tarballs, Zig or nixpkgs change.
- toml++ (nixpkgs `tomlplusplus`, overridden to 3.5.1 in `flake.nix` until
  nixpkgs updates; 3.4.0 hits a `__builtin_assume` on headers like `[!`) is
  used header-only: `src/config/`
  finds `toml++/toml.hpp` (uncached, and CMake requires >= 3.5.1) and adds it
  as a `SYSTEM` include of
  `matute_config` only, and `config_file.cpp` defines `TOML_HEADER_ONLY`
  and `TOML_EXCEPTIONS 0` (nixpkgs' shared library is built with exceptions,
  which Matute doesn't use for errors).
- The QR Code generator (two C++ files, MIT) is compiled from its pinned
  source by `third_party/qrcodegen/CMakeLists.txt` into a static library that
  only `src/ctl/qr_code.cpp` uses (`MATUTE_QRCODEGEN_SRC`: a `fetchFromGitHub`
  in the flake, a source in the PKGBUILD, else downloaded and checked like
  the libghostty-vt tarballs). Built without our warning flags; its header is
  a `SYSTEM` include.
- Flake inputs: `nixpkgs`, `ghostty-vt-src` and `ghostty-vt-deps` (the
  official release tarballs, `flake = false`). The package build passes
  `--system <deps>` so Zig never touches the network; the devShell build
  may use the normal Zig cache.
- Sanitizers: `MATUTE_SANITIZE` (ON for Debug) adds
  `-fsanitize=address,undefined -fno-omit-frame-pointer
  -fno-sanitize-recover=undefined` to our targets; LSan suppressions in
  `tests/lsan.supp` for system libraries only.
- Warnings: the full list from the brief with `-Werror` on our targets only.
- Tests: Qt Test (`QtTest`, LGPL, part of qtbase). Fuzzers: libFuzzer with
  clang, in a separate build dir (`build-fuzz/`).

## 7. Directory layout

```
CMakeLists.txt  flake.nix  flake.lock  run.sh  .clang-tidy
README.md  AGENTS.md  CODEBASE_MAP.txt  LICENSE  LICENSING.md  THIRD_PARTY.md
docs/architecture.md  docs/protocol.md  docs/web.md
third_party/ghostty/CMakeLists.txt
src/common/      UniqueFd, logging categories, runtime paths, version
src/config/      settings schema + defaults, config.toml parsing/checking (toml++), reference
src/protocol/    frame codec, message types, protocol version
src/daemon/      main, Server, Session, SessionStore, Layout, Pane, Pty, VtTerminal, AgentState, SignalPipe
src/client/      main, MainWindow, Sidebar, TabList, TerminalArea, Splitter, TerminalView, ScreenModel,
                 DaemonClient, KeyBindings, KeyMap, Theme, Overlays, Notifier, Screenshots,
                 SettingsStore, SettingsWindow, CodeEditor
src/ctl/         main, commands (layout and web helpers shared with the GUI)
src/web/         matute-web: main, WebServer, WebSession, HTTP request parser, assets
resources/       SVG icons, app icon PNG, license texts for the About dialog, fonts,
                 web/ (the web client's page, stylesheet and script)
dist/            matuted.service.in (systemd user), com.merkoba.Matute.desktop
                 (hicolor PNGs are scaled from the app icon at build time)
tests/           unit + integration tests, lsan.supp
tests/fuzz/      fuzz_protocol.cpp, fuzz_vt.cpp, fuzz_json.cpp, fuzz_config.cpp, fuzz_web.cpp, corpus/
```

## 8. Corrections to the brief (found while reading the real APIs)

1. **libghostty-vt has its own releases.** It is versioned separately from
   the Ghostty app with `vt-X.Y.Z` tags. We pin **libghostty-vt 1.0.2**
   (tag `vt-1.0.2`, Zig **0.17.x**; nixpkgs `zig_0_17` = 0.17.1). Upstream
   publishes a source tarball and a matching *dependency tarball* for Nix and
   offline builds (`zig build --system <deps>`); that replaces Ghostty's
   generated Zig deps file. A git checkout needs `-Demit-lib-vt`; the source
   tarball doesn't, so we pin the tarballs.
2. **Scrollback default is 10,000 *bytes*, not lines** (`OPT_SCROLLBACK_MAX_BYTES`
   default, rounded up to one ~400 KB page). We set `MAX_LINES=10000` and
   lift the byte limit. Both limits are page-granular, so "10k lines" really
   means "about 10k, slightly more".
3. **The mouse encoder works in pixels**, not cells (`GhosttyMousePosition`
   is surface-space pixels plus a `GhosttyMouseEncoderSize`). The protocol
   therefore sends the pointer position in device pixels relative to the
   grid origin (plus the cell coordinates for convenience); the client already
   reports cell pixel size with `pane.resize`. This also makes SGR-Pixels
   mouse mode (1016) work.
4. **Key events use physical key codes** (W3C `KeyboardEvent.code` values,
   `GhosttyKey`), plus UTF-8 text without Ctrl transformations, the unshifted
   codepoint and consumed modifiers. The client maps Qt's
   `nativeScanCode()` (evdev code + 8 on Wayland) to the W3C code, with a
   `Qt::Key` fallback. The daemon maps the code name to `GhosttyKey`.
5. **Claude Code hooks** were the first agent-status source (their event
   mapping differed from the brief's and was kept in `src/ctl/hooks.cpp`).
   They were removed in 2.0; see the decision below and the git history.
6. **Claude Code also reports status natively through OSC 7501** (the
   "Program Status Protocol", Claude Code ≥ 2.1.295, nothing to turn on), and
   libghostty-vt parses it (`OPT_PROGRAM_STATUS`). Since 2.0 it is the
   agent-status source; see the decision below.
7. **Pastes**: `ghostty_terminal_paste` refuses "unsafe" text (newlines when
   bracketed paste is off) with `GHOSTTY_REJECTED`. The brief has no unsafe-
   paste confirmation, so v1 passes `allow_unsafe = true` (same as most
   terminals' default). A confirmation overlay is an easy follow-up.
8. **Selections across scrollback** are kept in absolute screen-row
   coordinates. When scrollback is full and the oldest rows are pruned, those
   coordinates shift by the pruned amount and libghostty-vt does not report
   that count, so a selection made deep in history can drift while heavy
   output continues. Acceptable for v1; tracked grid refs can fix it later.
9. Nothing in the brief turned out to be impossible. Everything needed
   (dirty rows, key/mouse/focus/paste encoding incl. Kitty keyboard,
   scrollback, OSC 0/2/7/9/52/777 callbacks, text formatting for copy/dump)
   exists in the public C API.

### Decision: OSC 7501 instead of hooks

Until 2.0, hooks installed into Claude Code's `settings.json` were the
primary source and OSC 7501 the fallback for panes without them. In
December 2026 the hooks went away entirely: Claude Code, Codex and most
other agents report through OSC 7501 by themselves, with what they wait for
(`kind`) and a message, and running without the hooks showed no loss. With
them went the settings-file installer, its ordered JSON writer, the hook
event table, the menu items and the `hooked` half of the state machine;
Matute no longer writes to another program's settings. `matutectl notify
--state` stays for scripts, and `--claude-hook` stays as a silent no-op so
hooks left in someone's settings do no harm.

OSC 7501 program status reports (`OPT_PROGRAM_STATUS`) drive `AgentState`.
Mapping: `idle → idle`, `working → working`, `blocked → needs_input`
(message from `kind` when there is none), `done → done`,
`error → done` (message "error"), `clear` (root id) → `none`. Only the root
record (empty id) is used; child records are ignored in v1. Per the spec,
a new shell prompt (OSC 133 `PROMPT_START`) clears `working`/`needs_input`
records set by OSC 7501. `app` becomes the agent name (`claude-code` is
shown as `claude`). Text is untrusted: control and bidi-override characters
are stripped before it is shown.
