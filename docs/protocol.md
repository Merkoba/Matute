# Matute protocol

Protocol version: **5** (`src/protocol/messages.h`, `kProtocolVersion`).
Typed encoders/decoders for everything in §5.2 and §5.3 live in
`src/protocol/screen.h` (shared by the daemon and the GUI).
This file is the single reference for everything that crosses the socket.

## 1. Transport

- One Unix domain socket: `$MATUTE_RUNTIME_DIR/matuted.sock`, default
  `$XDG_RUNTIME_DIR/matute/matuted.sock`. Directory 0700, socket 0600.
- The daemon checks the peer with `SO_PEERCRED` right after accept and closes
  connections from any other uid.
- Local only. The daemon has no network listeners. The web client
  (docs/web.md) is served by a separate process, `matute-web`, which
  listens on the loopback interface and is an ordinary client of this
  socket: everything a browser does goes through the methods below.

## 2. Framing

Every message is one frame:

```
+--------------------+-----------+---------------------------+
| length: u32 BE     | kind: u8  | payload (length - 1 bytes) |
+--------------------+-----------+---------------------------+
```

- `length` counts `kind` + payload. Minimum 1, maximum **16 MiB**
  (`kMaxFrameSize`). A larger or zero length is a protocol error: the
  receiver closes the connection. The decoder never allocates more than the
  declared length, and only after validating it. A daemon result that would
  not fit in one frame (e.g. `pane.selection_text` of a huge selection) is
  answered with `-32603` "result too large" instead; `pane.dump` and
  `pane.selection_text` stop at 12 MiB of text rather than build the rest.
- The daemon takes at most 256 connections at once and closes one that
  hasn't sent `hello` within 5 s. A client that leaves 64 MiB of the
  daemon's messages unread is disconnected; one the daemon closes after a
  last message (an error, a version mismatch) is dropped if it hasn't read
  it within 5 s.
- `kind = 0x01`: UTF-8 JSON object (JSON-RPC 2.0 message).
- `kind = 0x02`: binary payload; its first byte says what it holds
  (`1` = a binary `screen.update`, §5.3). Only the daemon sends these, and
  only to a client that asked for them at attach; a daemon receiving one
  closes the connection. Unknown kinds are a protocol error.

## 3. Messages (JSON-RPC 2.0 style)

```jsonc
// request
{"jsonrpc": "2.0", "id": 7, "method": "pane.split", "params": {...}}
// success response
{"jsonrpc": "2.0", "id": 7, "result": {...}}
// error response
{"jsonrpc": "2.0", "id": 7, "error": {"code": -32602, "message": "...", "data": {...}}}
// notification (either direction, no id, no response)
{"jsonrpc": "2.0", "method": "screen.update", "params": {...}}
```

- `id` is an integer chosen by the requester, unique per connection.
- Unknown methods → `-32601`. Invalid params → `-32602`. Unknown fields are
  ignored (forward compatibility); missing required fields are errors.
- Application error codes:

| Code   | Name                | Meaning                                         |
|--------|---------------------|-------------------------------------------------|
| -32001 | `version_mismatch`  | `hello.protocol_version` differs from the daemon |
| -32002 | `not_hello`         | first request on a connection was not `hello`   |
| -32003 | `no_such_pane`      | pane id unknown                                  |
| -32004 | `no_such_tab`       | tab id unknown                                   |
| -32005 | `not_attached`      | method requires `session.attach` first          |
| -32006 | `spawn_failed`      | could not start a shell                          |

IDs (`pane`, `tab`, `node`) are positive integers (< 2^53, fit in a JSON
number). Text fields are UTF-8. Coordinates are 0-based.

## 4. Handshake and attach

The first request on every connection must be `hello`.

### `hello` (client → daemon, request)

```jsonc
params: {"protocol_version": 5, "client": "gui" | "ctl" | "web", "client_version": "2.6.0"}
result: {"protocol_version": 5, "daemon_version": "2.6.0", "pid": 12345, "mirrors": true}
```

`mirrors` says that `session.attach` knows `"mirror"` (below). A client that
wants to attach as a mirror must check it first: a daemon from before
mirrors ignores the field and would make the client the GUI, taking the
window's place.

On mismatch the daemon answers error `-32001` with
`data: {"protocol_version": <daemon's>, "daemon_version": "..."}` and closes
the connection after sending. The GUI shows: *"The running Matute daemon
(version X, protocol N) is not compatible with this Matute (version Y,
protocol M). Quit and kill all sessions from the old version, or restart
it."* with a "Restart daemon" button: after a confirmation it sends SIGTERM
to the old daemon (pid from `SO_PEERCRED` on the GUI's own socket, so it
works with daemons too old to report it; only if `/proc/<pid>/comm` is
`matuted`, or `.matuted-wrappe` for the Nix package's wrapped binary), waits up to 5 s for it to exit and starts this build's daemon.
matutectl prints the same and exits 1 (`notify` exits 0 silently, as
always).

If `hello` succeeds but `session.attach` fails or returns a layout the GUI
can't read, the GUI treats the daemon as incompatible too (same message
card, same restart), instead of retrying forever or showing an empty window.

### `session.attach` (gui or mirror → daemon, request)

Makes this connection a screen client, in one of two roles:

- **The GUI** (the default). One at a time: a second GUI's `session.attach`
  takes over, and the previous one gets
  `session.detached {"reason": "takeover"}`, is no longer sent screen
  updates and can no longer type. The GUI owns what there is one of: the
  panes' sizes (`pane.resize`), the session's settings (the fields below)
  and the active tab, whose panes it is sent.
- **A mirror** (`"mirror": true`; the web bridge attaches one per browser).
  Any number, next to the GUI or without one, and neither takes anything
  from the other. A mirror gets the same result and the same notifications
  (§5.4, except `pane.clipboard`) plus `"read_only"` (below), and can send
  input (§5.2) unless that is true, but is sent no
  screen until it names panes with `session.watch` (then at most one update
  per pane per 50 ms). The only requests a mirror may make are
  `hello`, `session.attach` with `"mirror": true` again (without it:
  `-32602`, a mirror can't become the GUI), `session.watch` and
  `pane.read_rows`; any other is answered `-32601`. `matute-web` lets a
  browser send no more than that (§5.6), and the daemon holds the bridge
  itself to it as well. Of the fields below it uses only
  `screen_encoding`: it brings no settings, restores no session and opens no
  tab.

Connections that aren't attached (matutectl) work concurrently, as always.

```jsonc
params: {
  "theme": {                       // default terminal colors, applied to every pane
    "foreground": "#d7dae0", "background": "#0e1014", "cursor": "#c8ccff",
    "palette": ["#......", ... 16 entries]   // 0-15; 16-255 use the xterm cube
  },
  "shell": "",                     // optional: program for new panes ("" = login shell)
  "scrollback_lines": 10000,       // optional: history of new panes (0..1000000)
  "restore_session": true,         // optional: keep the session file and restore from it
  "restore_scrollback": true,      // optional: also keep each pane's last lines of text with it
  "cursor_shape": "block",         // optional: "block" | "bar" | "underline", until a program picks one
  "web_enabled": false,            // optional: run matute-web (docs/web.md)...
  "web_port": 7717,                // optional: ...on this port of 127.0.0.1 (1024..65535)
  "web_read_only": false,          // optional: mirrors may look but not send input
  "environment": {                 // optional: the desktop session's variables for new panes
    "WAYLAND_DISPLAY": "wayland-1", "DISPLAY": null, ...
  },
  "create_tab_if_empty": true,
  "screen_encoding": "binary",     // optional: "json" (default) or "binary" (§5.3)
  "mirror": false                  // optional: attach as a mirror instead of the GUI
}
result: {
  "layout": <Layout>,              // §4.1
  "panes": [<PaneMeta>, ...]       // §5.4, every pane
}
```

Right after the result, the daemon sends a full `screen.update` for each
pane of the active tab (at the pane's current size); a pane's first update
after attach is always `full: true`, and so is the first one after a
`pane.resize` that changes the grid, or after its tab becomes active. The
`theme` is optional; without one the panes keep their current colors.
`shell` and `scrollback_lines` come from the GUI's settings (`config.toml`,
which only the GUI reads) and are optional too; until a client sends them,
panes get the login shell and 10000 lines. `$MATUTE_SHELL` (tests) wins
over `shell`; a `shell` that isn't an executable falls back to the login
shell.

`restore_session` (the GUI's `session.restore` setting) turns the session
file on or off (docs/architecture.md §2.2.1): while on, the daemon saves
its tabs (names, splits, ratios, directories), and the first attach of a
new daemon's life opens the saved tabs before answering, so they are in the
result's `layout`; `create_tab_if_empty` then only applies if nothing was
restored. Absent leaves it as it is, which is off until a client sends
`true`. A daemon from before this field ignores it and restores nothing.

`restore_scrollback` (the GUI's `session.restore-scrollback`) adds terminal
text to that: while on, the daemon writes each pane's last 2000 rows to a
file next to the session file, and a restored pane shows them above its new
shell, ending in a reverse-video line that says they are restored history.
`false` deletes the files. `cursor_shape` (`cursor.shape`) is the cursor of
every pane whose program hasn't chosen one with DECSCUSR (and what `CSI 0 q`
goes back to). Daemons from before 1.8 ignore both.

`environment` holds the GUI's values of the desktop session's variables
(`protocol::kSessionEnvironment`: `WAYLAND_DISPLAY`, `DISPLAY`,
`XAUTHORITY`, `DBUS_SESSION_BUS_ADDRESS`, `SSH_AUTH_SOCK`, `XDG_SESSION_ID`,
`XDG_SESSION_TYPE`, `XDG_SESSION_DESKTOP`, `XDG_CURRENT_DESKTOP`,
`DESKTOP_SESSION`), `null` for one it doesn't have. Panes created from then
on get these instead of the daemon's own, which date from when it started
and go stale once it outlives a compositor restart (a new display name).
Each attach that sends it replaces the previous one (`{}` goes back to the
daemon's own); other names, and values over 4096 characters or with a NUL,
are ignored. Panes already running keep theirs. Older daemons ignore the
field.

`web_enabled` and `web_port` (the GUI's `web.enabled` and `web.port`) start,
stop or move `matute-web`, a child process of the daemon that serves the
web client (docs/web.md). Off until a GUI says otherwise; `web_enabled`
without a port ever having been sent does nothing. Daemons from before the
web client ignore both.

`web_read_only` (the GUI's `web.read_only`) makes every mirror read-only:
the daemon drops their `pane.input.*` notifications (keys, text, paste,
mouse and focus alike), while `session.watch`, `pane.read_rows` and the
notifications they receive stay. A mirror's attach result carries
`"read_only": true | false`, so that the web page can leave out its typing
controls. When the value changes, the daemon closes its mirror connections:
they attach again and get the new one. Off until a client says otherwise;
daemons from before it ignore the field and send no `read_only` (absent
means input is taken).

### `session.watch` (mirror / gui → daemon, request)

```jsonc
params: {"panes": [12]}            // at most 64 ids; [] stops the updates
result: {}
```

The panes this mirror is sent `screen.update`s for, in any tab, replacing
the previous list. Each named pane's next update is a full snapshot, also
when it was watched already (a mirror asks again to start over); it follows
the response. An unknown
pane fails with `-32003` and leaves the list as it was; a connection that
is neither a mirror nor the attached GUI gets `-32005`. A watched pane that
closes just drops out.

The GUI uses it for its tab peek: it is sent the named panes on top of the
active tab's, at the GUI's pace, and a full snapshot only of a pane it
wasn't being sent already (it keeps the screens of the panes it stops
being sent). An attach starts with none. Daemons before 2.5 answer the GUI
`-32005` (the protocol version didn't change, §7).

### `session.configure` (gui / ctl → daemon, request)

The GUI's settings changed (or `matutectl web --on` / `--off` sends `web_enabled`, `web_port` and
`web_read_only` on its own, so that the page starts or stops with no window open): the same optional `theme`, `shell`,
`scrollback_lines`, `restore_session`, `restore_scrollback`,
`cursor_shape`, `web_enabled`, `web_port` and `web_read_only` fields as `session.attach`,
validated the same way (`restore_session` only starts or stops the saving
here; tabs are restored at an attach). The
theme applies to every pane at once, and when it differs from the current
one (or the cursor shape does) the visible panes get a full `screen.update` right away (hidden panes when
they show; scrollback rows a client cached keep their old colors until it reads
them again); `shell` and `scrollback_lines` to panes
created afterwards. Result `{}`. The daemon remembers the values across
detaches. A daemon from before settings answers method-not-found; the GUI
logs it and carries on (its panes keep the attach-time values).

### 4.1 Layout

```jsonc
Layout = {
  "tabs": [Tab, ...],              // in display order
  "active_tab": 3                  // 0 when there are no tabs
}
Tab = {
  "id": 3,
  "name": "vim README.md",         // effective name (custom or automatic)
  "custom_name": false,
  "focused_pane": 12,
  "root": Node,
  "color": "teal",                 // optional: "red" | "orange" | "yellow" |
                                   // "green" | "teal" | "blue" | "purple" |
                                   // "pink"; absent = automatic (the GUI
                                   // picks one from the name or directory)
  "icon": "\uf135",                // optional: one character the GUI shows as
                                   // the tab's icon (a symbol-font glyph, or a
                                   // letter or digit shown uppercase); absent =
                                   // automatic (from the name, directory or
                                   // running program)
  "background": "mist",            // optional: the animated background the GUI
                                   // shows behind this tab (a name, §5
                                   // tab.set_background); absent = the GUI's own
  "parent": 2,                     // optional: the tab this one is a subtab
                                   // of; absent = a tab of its own
  "collapsed": true                // optional: the group this tab heads is
                                   // folded in the sidebar (never on a
                                   // subtab); absent = not folded
}
Node = {"type": "pane", "pane": 12}
     | {"type": "split", "id": 40, "orientation": "horizontal" | "vertical",
        "children": [Node, ...],   // >= 2
        "ratios": [0.5, 0.5],      // same length, sums to 1
        "default_ratios": [0.6, 0.4]}  // optional: the shares a layout
                                   // template gave it; 0 marks a child
                                   // added later
```

Subtabs form groups one level deep: a `parent` is never a subtab itself, and
a tab's subtabs directly follow it in `tabs`. A client reading a layout
takes a `parent` that breaks this (not the group right before the tab) as
absent. The daemon keeps every tab's own name, color, icon and split tree;
how a group is shown (the GUI folds the groups the active tab isn't in) is
up to the client, and one that ignores `parent` simply sees a flat list.

`default_ratios` has one entry per child. A pane split into the split later
gets a 0 entry, and a closed child takes its entry with it, so closing the
added panes restores the template's shares. It is dropped once no positive
entry is left.

A double-click on a divider sends `split.set_ratios` with `default_ratios`:
each 0 (added) child gets 1/n and the template's children share the rest in
their template proportions. A split without them resets to equal shares.
Clients ignore a `default_ratios` that doesn't match the children, has a
negative entry, or has no positive one.

`horizontal` means children side by side (split right), `vertical` means
stacked (split down).

## 5. Methods and notifications

Direction: **C→D** client (GUI) to daemon, **T→D** matutectl to daemon,
**D→C** daemon to the attached clients (the GUI and every mirror, unless
noted). "notif" = notification (no response).

### 5.1 Layout operations (C→D requests; all answer `{}` or the new ids, and the daemon follows with `layout.changed`)

| Method            | Params                                                        | Result                 |
|-------------------|---------------------------------------------------------------|------------------------|
| `tab.create`      | `{"cwd"?: "/abs/path", "cwd_from_pane"?: id, "layout"?: template, "name"?: "...", "color"?: "...", "icon"?: "...", "background"?: "...", "parent"?: id, "subtabs"?: [...]}` (`cwd`: the tab's directory, absolute, else `-32602`; it is also where a layout pane whose own directory is gone starts; without it, the focused pane of `cwd_from_pane` or of the active tab; see below; `parent`: the new tab is a subtab of that tab, or of its parent if that is a subtab, placed after the group's last tab; unknown: `-32004`; `background`: as in `tab.set_background`, else `-32602`; `subtabs`: up to 16 objects with their own optional `cwd`, `layout`, `name`, `color`, `icon` and `background`, opened (in their `cwd`, else the same directory) as subtabs of the new tab, which stays the active one; if any of them is invalid or fails to start, no tab is added) | `{"tab": id, "pane": id}` (the focused pane) |
| `tab.close`       | `{"tab": id}` (kills all its panes; UI confirms first). Its subtabs stay: the first takes its place at the head of the group, with its name, color and icon where it has none of its own | `{}`                   |
| `tab.close_info`  | `{"tab": id}`                                                 | `{"panes": n, "running": ["claude", "vim"]}` (fg processes that are not the shell, deduplicated) |
| `tab.rename`      | `{"tab": id, "name": "..."}`; `""` restores automatic         | `{}`                   |
| `tab.set_color`   | `{"tab": id, "color": "..."}` (a §4.1 tab color, else `-32602`); `""` restores automatic | `{}` |
| `tab.set_icon`    | `{"tab": id, "icon": "..."}` (one printable, non-space character, §4.1, else `-32602`); `""` restores automatic | `{}` |
| `tab.set_background` | `{"tab": id, "background": "..."}` (1 to 32 of `a-z`, `0-9`, `-`, else `-32602`): the animated background the GUI shows behind this tab instead of its own setting; `""` restores that | `{}` |
| `tab.move`        | `{"tab": id, "index": n}`: the tab's place among its siblings. A subtab moves among its parent's subtabs; any other tab moves, with its subtabs, among the tabs that aren't subtabs (so without subtabs `n` is the position in `tabs`). Past the end is the end | `{}`                   |
| `tab.set_parent`  | `{"tab": id, "parent": id \| 0}`: makes the tab a subtab of `parent` (of its parent, if that is a subtab), after the group's last tab; a tab with subtabs brings them along. `0` makes a subtab a tab of its own, placed after the group it leaves. Nothing happens when it is already there, or when a tab is put under itself or one of its own subtabs | `{}` |
| `tab.set_collapsed` | `{"tab": id, "collapsed"?: bool}` (default `true`): folds or unfolds the group the tab is in; the tab heading it carries `collapsed`. It is only how the group is listed: every tab stays reachable. The daemon unfolds a group when a tab joins it (`tab.create` with `parent`, `tab.set_parent`, `pane.move` with `subtab`), and the flag follows the group when another tab comes to head it | `{}` |
| `tab.promote`     | `{"tab": id}`: makes a subtab the tab heading its group. The two trade places in `tabs` and the old head and the other subtabs become its subtabs; ids, panes and the active tab stay. It keeps its name and takes the old head's color and icon where it has none. Nothing happens for a tab that isn't a subtab | `{}` |
| `tab.activate`    | `{"tab": id}`                                                 | `{}`                   |
| `pane.split`      | `{"pane": id, "direction": "right" | "down" | "left" | "up"}` (left/up: new pane before this one) | `{"pane": new id}` |
| `pane.close`      | `{"pane": id}` (SIGHUP its process group)                      | `{}`                   |
| `pane.move`       | `{"pane": id}` plus exactly one destination: `"target": id, "place": "left" \| "right" \| "up" \| "down" \| "swap"` (beside another pane, in any tab: on half of its space on that side, or the two trade places and sizes), `"tab": id` (into that tab, right of its focused pane) or `"new_tab": true` (a tab of its own, after its tab's group, made active; with `"subtab": true` a subtab of its tab's group, right after its tab). The pane keeps running and gets its tab's focus; a tab left empty goes away; the active tab stays unless it was that one | `{}`, or `{"tab": id}` for `new_tab` (the tab it is in, if it was already alone) |
| `pane.focus`      | `{"pane": id}` (sets the tab's focused pane; acknowledges `done`, §6) | `{}`           |
| `pane.acknowledge` | `{"pane": id}` (the user is in front of this pane: acknowledges `done`, §6) | `{}` |
| `pane.info`       | `{"pane": id}`                                                | `{"shell_pid", "fg_comm", "fg_is_shell", "cwd", "title"}` |
| `split.set_ratios`| `{"node": id, "ratios": [..]}` (after the user drags a divider) | `{}`                 |

Layouts stay within the bounds the parsers accept (nesting depth 32, 64
children per split, 1024 tabs): `pane.split`, `pane.move` and `tab.create` fail with
`-32600` instead of building a layout past them.

`tab.create`'s `layout` builds the new tab from a template instead of one
shell: the §4.1 node shapes without ids. A split is
`{"type": "split", "orientation": "horizontal" | "vertical", "children": [...],
"ratios": [...]}` (2+ children, positive ratios, rescaled to sum 1); a pane is
`{"type": "pane", "cwd"?: "...", "command"?: "...", "exec"?: bool, "hold"?: bool, "focus"?: bool}`.
`cwd` is absolute or relative to the tab's directory (a missing directory
falls back to it); `command` is typed into the pane's shell line by line,
each followed by Enter (`\n` separates lines, other control characters are
dropped); with `exec` the command is run in place of the shell instead
(`shell -c command`, still a login shell), so the pane closes when it ends
(ignored without a command), and with `hold` too it stays after that, showing
how the command ended, until Enter is pressed; at most one pane has `focus` (default: the first).
Bounds: 16 panes, nesting depth 8, 4096 characters per string. If any pane
fails to start, the ones already started are closed and the request fails.
The GUI builds templates from `[layouts.<name>]` in config.toml. `name` sets
the tab's custom name.

### 5.2 Input and pane I/O (C→D)

All input methods are **notifications** (no response, no round trip per
keystroke). Errors (e.g. unknown pane) are logged and dropped. Input is
taken from the GUI and from mirrors, and from nobody else. Of a mirror's,
`pane.input.mouse` is taken only as a `press` of a wheel button and
`pane.input.focus` not at all (the same rule as `matute-web`'s, §5.6, held
by the daemon too). `pane.resize` is the GUI's: a mirror gets `-32601`, as
for every request that isn't a mirror's (§4).

| Method              | Params |
|---------------------|--------|
| `pane.resize` (request) | `{"pane", "cols", "rows", "cell_width", "cell_height"}` (device pixels) → `{}` |
| `pane.input.key`    | `{"pane", "action": "press" | "repeat" | "release", "code": "KeyA", "mods": u16, "consumed_mods": u16, "text": "a", "unshifted": u32, "composing": false}` |
| `pane.input.text`   | `{"pane", "text": "日本"}` (IME commit; written to the PTY as plain UTF-8, C0 controls dropped, never paste-bracketed) |
| `pane.input.paste`  | `{"pane", "text": "...", "source": "clipboard" | "primary"}` (`ghostty_terminal_paste`: bracketed while mode 2004 is on; ESC and other unsafe control characters in the text are replaced, so a paste can't inject escape sequences) |
| `pane.input.mouse`  | `{"pane", "action": "press" | "release" | "motion", "button": "left" | "middle" | "right" | "wheel_up" | "wheel_down" | "wheel_left" | "wheel_right" | "none", "mods": u16, "x": float, "y": float, "buttons_down": bool, "cells"?: bool}` — `x,y` in device pixels relative to the grid origin (inside the padding); the encoder derives cells from them. With `"cells": true` they count cells instead (`2.5` = the middle of the third), for a client that doesn't draw the pane at its cell size (the web page); the daemon turns them into the pane's pixels |
| `pane.input.focus`  | `{"pane", "focused": bool}` |

- `code` is a W3C `KeyboardEvent.code` name (`"KeyA"`, `"Enter"`,
  `"ArrowUp"`, `"F5"`, `"NumpadEnter"`, …); the daemon maps it to
  `GhosttyKey`, unknown → `GHOSTTY_KEY_UNIDENTIFIED`.
- `mods` uses the libghostty bit layout: shift 1, ctrl 2, alt 4, super 8,
  caps 16, num 32, side bits 64–512.
- `text` is the layout text without Ctrl transformations and never contains
  C0 controls (the client strips them, and the daemon strips them again;
  the encoder derives control bytes from `code` + `mods`). Limits: key
  `text` ≤ 64, `pane.input.text` ≤ 64 Ki, `pane.input.paste` ≤ 4 Mi UTF-16
  code units; longer messages are dropped.
- The daemon encodes with the pane's encoders synced from terminal state and
  appends the bytes to the PTY output buffer. That buffer holds at most
  16 MiB for a program that doesn't read; input that doesn't fit is dropped,
  a paste always whole (markers included). Key/text/paste input also
  snaps nothing in the daemon (its viewport never scrolls); the client
  returns its own scroll position to the bottom.

| Method                      | Dir     | Params → Result |
|-----------------------------|---------|-----------------|
| `pane.read_rows` (request)  | C→D     | `{"pane", "from": u32, "count": u16 (≤ 500)}` → `{"total_rows", "history_rows", "history_dropped", "rows": [Row, ...]}` — `from` is an absolute screen row (0 = oldest scrollback row); rows past the end are omitted; `history_dropped` as in §5.3 (the numbering the rows were read with) |
| `pane.selection_text` (request) | C→D | `{"pane", "start": {"x", "y"}, "end": {"x", "y"}, "rectangle": false, "history_dropped"?: u53}` (absolute screen coords, inclusive) → `{"text": "..."}` (unwrapped, trailing spaces trimmed). `history_dropped` (optional) is the §5.3 counter the coordinates were numbered with: rows dropped since then shift them up, a selection starting in dropped rows is clipped to the oldest row left, and one entirely dropped (or a counter above the daemon's) gives `""`. Without it, the coordinates are taken as current |

| `pane.search` (request) | C→D | `{"pane", "text": "..." (≤ 1024 UTF-16 units)}` → `{"total": u32, "history_dropped": u53, "matches": [[x1, y1, x2, y2], ...]}` — every place the text occurs on the pane's active screen, scrollback included (`ghostty_search_*`; ASCII letters match in either case, anything else byte for byte). A match is its first and last cell in absolute screen coordinates (inclusive; on a soft-wrapped line it can end on a later row than it starts), numbered with `history_dropped`. Oldest first. `matches` carries at most the 5000 newest; `total` counts them exactly up to 5000, and above that only says there are more (the daemon stops searching once it has more than 5000, the newest first, so the GUI shows "5000+"). The search runs on the daemon's loop for at most 150 ms and then answers with what it found (in a scrollback too long for that, the oldest rows go unsearched), so the GUI only asks after a typing pause and at most every 400 ms while the pane prints. The daemon's viewport doesn't move |
| `pane.hyperlink` (request) | C→D | `{"pane", "cell": {"x", "y"}, "history_dropped"?: u53}` → `{"uri": "...", "history_dropped": u53, "spans": [[row, first_column, last_column], ...]}` — the link a program attached to that cell with OSC 8, and the run of cells around it carrying the same link (one span per row, following a link that wraps, at most 64 rows). `uri` is `""` (and `spans` empty) when the cell has no link, lies outside the screen, or was numbered with a counter the daemon hasn't reached. The GUI asks while Ctrl is held over a cell, underlines the spans and opens the link on a click; it only follows `http`, `https`, `mailto` and local `file` links |
| `pane.prompt_row` (request) | C→D | `{"pane", "direction": "previous" \| "next", "row"?: y, "history_dropped"?: u53}` → `{"row"?: y, "history_dropped": u53}` — the prompt row of the nearest command above (`previous`) or below `row`, by the shell's OSC 133 marks (`row` itself never counts; without `row` the search starts past the last row, so `previous` gives the last command run). The prompt the cursor waits at for input is not a command and is never returned. No `"row"` when there is none that way, the shell marks no prompts, or the alternate screen is up. Rows are absolute screen rows, as in `pane.search`. The GUI's Previous / Next Command mark the answer and scroll it into view |
| `pane.command_text` (request) | C→D | `{"pane", "part": "command" \| "output", "row"?: y, "history_dropped"?: u53}` → `{"text": "..."}` — what was typed for a command the shell marked (OSC 133), or what it printed (the library's command-output selection). With `row`: the command whose prompt is at or above that row; without: the last command run (the one before a prompt waiting for input). The typed text comes from the screen's input cells (a right prompt is cut off), for the last command from the command line the shell reported with OSC 133 C when it sent one. `""` when there is no such command or text. At most 4 Mi UTF-16 units (the end is kept) |

Daemons older than 1.8 answer `pane.search` and `pane.hyperlink` with
method-not-found (the protocol version didn't change, §7): the find bar
then says so, and no OSC 8 links are offered.

### 5.3 Screen updates (D→C notif `screen.update`)

Rows are sent as **style runs** so typical output costs a few bytes per
cell. There are two encodings of the same structure and semantics: JSON
(below; the default, easy to read and debug) and binary (a `kind = 0x02`
frame, §5.3.1) for clients that ask for it with
`session.attach {"screen_encoding": "binary"}`. The GUI uses binary.

Measured in milestone 2 (`./run.sh --bench`, `tests/bench_screen.cpp`,
Release build, one desktop core), per full 300×80 frame:

| Screen | Encoding | Frame size | Encode + frame | Decode + validate |
|--------|----------|-----------:|---------------:|------------------:|
| Worst case: a new style every ~6 cells (1370 styles) | JSON | 178 KB | 11 ms | 5.9 ms |
| same | binary | 66 KB | 0.28 ms | 0.42 ms |
| Plain text, a few colored lines (incl. 1.7 ms build) | JSON | 26 KB | 2.2 ms in total | |
| same | binary | 23 KB | 1.7 ms in total | |

Building a full frame from the render state costs 2.5 ms in the worst
case. `cat` of 100 MB of worst-case output with a frame after every 256 KiB
read: 18.5 ms per frame with JSON, 3.1 ms with binary (2.5 build + 0.6). The
flusher caps frames at one per 16 ms anyway, so the cost bounds the frame
rate rather than PTY reads. `pane.read_rows` through grid refs costs 17–26
ms per 500-row page with 10k lines of scrollback, so the GUI requests
200-row pages.

```jsonc
{
  "pane": 12,
  "seq": 1043,                    // per-pane counter, for a future diff protocol
  "full": false,                  // true: every viewport row is included, discard old rows
  "cols": 120, "rows": 40,
  "history_rows": 3120,           // scrollback rows above the viewport (absolute row of viewport top)
  "history_dropped": 51200,       // rows dropped off the top of a full scrollback so far (only grows);
                                  // a growth of n moves every absolute row number up by n
  "cursor": {"x": 4, "y": 39, "visible": true, "in_viewport": true,
             "style": "block" | "block_hollow" | "bar" | "underline",
             "blink": true, "wide": false},
  "modes": {                      // only the UI-relevant ones
    "mouse_tracking": false,      // any of 9/1000/1002/1003
    "mouse_motion": "none" | "drag" | "any",   // motion reports wanted: 1002 / 1003
    "alt_screen": false,
    "focus_reporting": false,     // 1004
    "bracketed_paste": true,      // 2004
    "alt_scroll": true            // 1007
  },
  "colors": {"foreground": "#d7dae0", "background": "#0e1014", "cursor": null},  // present when full or changed
  "styles": [Style, ...],         // style table local to this message
  "lines": [Line, ...]            // dirty rows, ascending y
}
Style = {"fg": "#rrggbb", "bg": "#rrggbb", "ul": "#rrggbb",
         "flags": u16}            // every key optional: missing/null = default color, flags 0
                                  // GhosttyStyleFlags layout: bold 1, italic 2, faint 4, blink 8,
                                  // inverse 16, invisible 32, strike 64, overline 128,
                                  // underline kind in bits 8-10 (1 single, 2 double,
                                  // 3 curly, 4 dotted, 5 dashed)
Line = {"y": 39, "wrapped": true, "runs": [Run, ...]}   // "wrapped" omitted = false
Run  = {"x": 0, "s": 2, "t": "hello", "w": 2}
       // x: first column; s: index into styles; w: cell width of each cell in the run
       // (1 or 2, omitted = 1)
       // t: one codepoint per cell, unless "g" is present instead:
       // "g": ["é", "x"]  one string per cell (grapheme clusters)
```

#### 5.3.1 Binary encoding (`kind = 0x02`, payload type `1`)

Little-endian; `varint` is unsigned LEB128; `rgb` is three bytes.

```
u8   type = 1
u8   flags            bit 0 full, bit 1 colors present, bit 2 colors.cursor present
var  pane, var seq
u16  cols, u16 rows, u32 history_rows, var history_dropped
u16  cursor.x, u16 cursor.y
u8   cursor flags     bit 0 visible, 1 in_viewport, 2 blink, 3 wide
u8   cursor style     0 block, 1 block_hollow, 2 bar, 3 underline
u8   mode flags       bit 0 mouse_tracking, 1 alt_screen, 2 focus_reporting, 3 bracketed_paste, 4 alt_scroll
u8   mouse_motion     0 none, 1 drag, 2 any
[rgb foreground, rgb background, [rgb cursor]]      if flags bit 1 (bit 2)
var  style count, then per style:
       u8 present (bit 0 fg, 1 bg, 2 ul), the present rgb values in that order, u16 flags
var  line count, then per line:
       u16 y, u8 flags (bit 0 wrapped), var run count, then per run:
         u16 x, var style, u8 width, var cell count,
         u8 flags (bit 0 clusters, bit 1 latin1),
         var text length, text (latin1: one byte per character; else UTF-16LE units),
         [var UTF-16 length of each cell]   if clusters
```

The decoder applies exactly the JSON rules below, bounds every count by
the bytes left before allocating, and rejects trailing bytes.

Rules: cells not covered by any run are blank with the default style.
Receivers reject (drop) an update whose runs overlap, run past `cols`,
reference a missing style, or whose lines are not in strictly ascending
`y` below `rows`; the cursor must be inside the grid.
`fg/bg: null` means the default color; the client resolves inverse,
faint and bold itself. Spacer cells after a wide character are never
listed (a `w: 2` run of n cells covers 2n columns). `Row` in `read_rows`
uses the same `Line` shape with `y` as the absolute screen row and its own
`styles` table in the response.

### 5.4 Pane metadata and effects (D→C notifs)

| Notification        | Params |
|---------------------|--------|
| `layout.changed`    | `<Layout>` (full layout; it is small) |
| `pane.meta`         | `PaneMeta = {"pane", "title", "cwd", "remote": {"host", "cwd"} | null, "program": "nvim" | null, "agent": {"state": "none" | "idle" | "working" | "needs_input" | "done", "name": "claude" | null, "message": "..." | null}}` — sent when any field changes, and once for every new pane, right after the `layout.changed` that brings it. `cwd` comes from the shell's OSC 7 when it sends one, else from `/proc` (rechecked with `program`, below, so a `cd` shows after the shell's next output). `cwd` is always local (new tabs and splits start there); `remote` is set when the shell's OSC 7 names another host (inside ssh); `program` is the foreground process's name when it isn't the shell (null at the prompt), looked up shortly after the pane prints something (at most every 400 ms) |
| `pane.bell`         | `{"pane"}` |
| `pane.notification` | `{"pane", "title", "body", "from_agent": bool}` (OSC 9 / OSC 777). `from_agent`: the pane's program reports an agent state (anything but `none`), which notifies by itself, so the GUI drops this one |
| `pane.clipboard`    | `{"pane", "location": "clipboard" | "primary", "text": "..."}` (OSC 52 write of at most 4 MiB, larger ones are refused; reads are always denied). To the GUI only, not to mirrors |
| `session.detached`  | `{"reason": "takeover" | "shutdown"}` |

Pane exit is not a separate notification: the pane disappears from the next
`layout.changed`.

These come from what programs print, which can be a loop: the first one
goes out at once, then each pane's `pane.meta` (and the `layout.changed` of
a tab named after it) at most every 50 ms, and its `pane.bell`,
`pane.notification` and `pane.clipboard` at most every 100 ms. What goes
out then is the latest; bells, notifications and clipboard writes in
between are dropped.

### 5.5 matutectl (T→D requests)

| Method            | Params → Result |
|-------------------|-----------------|
| `session.list`    | `{}` → `{"layout": <Layout>, "panes": [PaneMeta + {"fg_comm"}]}` |
| `pane.dump`       | `{"pane", "scrollback": false}` → `{"text": "..."}` (formatter, plain text, trimmed) |
| `pane.send_text`  | `{"pane", "text": "..."}` → `{}` (written to the PTY as raw bytes, as if typed; ≤ 1 Mi UTF-16 units) |
| `tab.create`      | same as §5.1 (used by `matutectl new-tab`) |
| `agent.notify`    | `{"pane", "state", "agent"?, "message"?}` → `{}` (`agent` ≤ 64, `message` ≤ 4096 UTF-16 units, else invalid params; matutectl clips to fit) |
| `daemon.shutdown` | `{"kill_sessions": true}` → `{}` (then the daemon exits; GUI also uses it for "Quit and Kill All Sessions") |

Reserved for later, designed to fit the same shape: `pane.create`,
`pane.read_screen {"pane"}` (structured
rows, same `Line` format). (A connection that receives `screen.update` and
`pane.meta` without being the GUI exists now: a mirror, §4.)
`pane.split` and `pane.dump` already exist and would just be exposed in
matutectl.

### 5.6 What a browser may send (matute-web)

`matute-web` relays a browser's JSON-RPC messages to the daemon over a
mirror connection of its own, and the daemon's back, unchanged. From the
browser it lets through the requests `session.watch` and `pane.read_rows`
and the notifications `pane.input.key`, `pane.input.text`,
`pane.input.paste` and, of `pane.input.mouse`, only a `press` of a wheel
button (`wheel_up`, `wheel_down`, `wheel_left`, `wheel_right`; clicks,
releases and motion are dropped); any other request is answered `-32601`
by the bridge, any other notification dropped. Before that, the browser's first message
must be `{"method": "web.auth", "params": {"token": "..."}}`; the bridge
answers with the notification `web.ready` (params: the attach result plus
`"version"` and `"icons"`, what the page needs to draw the tab icons; see docs/web.md) or `web.denied {"reason": "token" | "daemon" | "version"}`
and, when denied, closes. Once in, the request `web.ping` is answered `{}`
by the bridge itself (the page's check that the connection is alive). See
docs/web.md.

## 6. Agent status

### States and acknowledgement

`none | idle | working | needs_input | done`. The tab shows the most urgent
state of its panes: `needs_input > done > working > idle > none`.

- `done → idle` when the user acknowledges it: any key/text/paste input to
  that pane, a `pane.focus` that moves focus to it from a different pane
  (including via switching tabs), or a `pane.acknowledge` for it.
- The daemon doesn't know which window the user is looking at, so the GUI
  sends `pane.acknowledge`: whenever the focused pane of the active tab is
  `done` while its window is active and not minimized (the state arriving,
  the window being activated, a layout or attach). The daemon takes the
  client's word: messages are ordered, so the client judged by the layout
  the daemon had when it sent the state. When `done` arrives for such a
  pane the GUI shows it as `idle` at once, without waiting for the answer,
  so a pane the user is on never shows `done`; one that finishes behind
  another window keeps it until they come back, and an unfocused pane of a
  split until they focus it.
- `needs_input` is left when the agent reports `working` or `done`.

### OSC 7501: what agents report by themselves

A pane's state comes from the OSC 7501 program status reports of what runs
in it (Claude Code, Codex and others send them unasked; libghostty-vt
answers their `OSC 7501 ; ?` probe): `idle → idle`, `working → working`,
`blocked → needs_input`, `done → done`, `error → done`, root
`clear → none`. Child records (non-empty id) are ignored. `app` becomes the
agent's name (`claude-code` is shown as `claude`), `msg` its message. A
`blocked` report without a message gets one from its `kind`: "Permission",
"Question" or "Sign-in".

A shell prompt (OSC 133 `PROMPT_START`) ends `working`/`needs_input` (to
`idle`, per the program status spec: the program is gone). `done` stays
until acknowledged. A root `done` or `error` that comes after an
acknowledged `done`, with no other report or `agent.notify` in between, is
ignored: programs resend their report whenever any field changes (Claude
Code sends `done` again with its after-turn summary as `msg`), and that is
the completion the user already saw.

### `matutectl notify`

```
matutectl notify --state <none|idle|working|needs_input|done> [--agent NAME] [--message TEXT]
```

For scripts and tools that send no OSC 7501. Reads `MATUTE_PANE_ID` and
`MATUTE_SOCKET`. Exits 0 and prints nothing in every case (not inside
matute, daemon unreachable, bad input, timeout). Hard budget ~200 ms. Its
state and a program's own reports are equals: the last one wins.

`matutectl notify --claude-hook` does nothing and exits 0. It is what the
Claude Code hooks of Matute before 2.0 run; those hooks, their mapping table
and `install-hooks` / `uninstall-hooks` were removed in 2.0, when OSC 7501
made them unnecessary, and entries left in a `settings.json` stay harmless.

## 7. Versioning rules

- Bump `kProtocolVersion` for any incompatible change (renamed/removed
  method or field, changed meaning). Adding optional fields or new methods
  does not require a bump.
- The daemon and clients from the same build always agree; a mismatch only
  happens when an old daemon survives an upgrade, which `hello` catches.
- A change that leaves the GUI unable to work with an older daemon is
  incompatible even if no existing field changed meaning. Milestone 2 added
  `screen.update` without a bump, so a milestone 1 daemon attached the new
  GUI and never sent a screen (a blank window); version 2 fixes that.
- History: 1 = milestone 1 (layout and ctl only); 2 = milestone 2+ (screen
  updates, input, `read_rows`, binary frames); 3 = `tab.create` builds
  layouts (`layout`, `name`); an older daemon would ignore them and open a
  single pane. 4 = `history_dropped` in screen updates and `read_rows` pages (a new
  field in the binary header, which older decoders reject). 5 = template
  panes take `exec`, `hold` and multi-line `command`s; an older daemon would type an
  exec command into a shell and run the lines of a list as one.
- 1.8 added `pane.search`, `pane.hyperlink` and the attach fields
  `restore_scrollback` and `cursor_shape` without a bump: the GUI works
  with a 1.7 daemon, minus those features, so a daemon that survives the
  update keeps its sessions.
- 2.0 dropped `hooked` from `pane.meta`'s agent and turned
  `pane.notification`'s `hooked` into `from_agent`, without a bump (a
  missing field reads as false on either side), and added `pane.move`,
  `pane.prompt_row` and `pane.command_text`: against an older daemon they are method-not-found, so a
  dropped pane stays where it was and the command actions do nothing.
- The web client added mirrors (`session.attach {"mirror"}`,
  `session.watch`, `hello`'s `mirrors`) and the attach fields `web_enabled`,
  `web_port` and `web_read_only` without a bump: the GUI works with an older daemon, minus
  the web client, and `matute-web` refuses a daemon whose `hello` doesn't
  say `mirrors`.
- `pane.meta`'s `program` came without a bump: older clients ignore it,
  and the GUI shows the directory's icon when an older daemon leaves it out.
- Tab colors (`tab.set_color`, the tab's `color`, `tab.create`'s `color`)
  came without a bump: an older daemon refuses `tab.set_color` as unknown
  and ignores `color` in `tab.create`, so the tabs stay automatic, and an
  older GUI ignores the field. A color a client doesn't know is shown as
  automatic.
- Subtabs (the tab's `parent`, `tab.create`'s `parent`, `tab.set_parent`,
  `pane.move`'s `subtab`, and `tab.move` counting siblings) came without a
  bump too: an older daemon ignores the new params and refuses
  `tab.set_parent`, so every tab is a tab of its own, and an older GUI or
  the web page shows the subtabs as ordinary tabs in the same order. The
  session file marks a subtab with `"subtab": true` (it belongs to the
  nearest tab before it that isn't one). `tab.create`'s `subtabs` came the
  same way: an older daemon opens the tab without them. So did
  `tab.set_collapsed`, the tab's `collapsed` (in the session file too) and
  `tab.promote`: an older daemon refuses both methods, so nothing folds or
  is promoted, and an older GUI ignores the field.
- Tab backgrounds (`tab.set_background`, the tab's `background`, in the
  session file too) came the same way: an older daemon refuses the method
  (the tab keeps the GUI's background) and an older GUI ignores the field.
  The daemon only keeps the name; the GUI decides what it means and treats
  one it doesn't have as none. `tab.promote` and closing a group's head
  pass it on like the color.
  `tab.create`'s `background` came later the same way: an older daemon
  ignores it, so a layout's tab opens with the GUI's background.
- Tab icons (`tab.set_icon`, the tab's `icon`, `tab.create`'s `icon`) came
  the same way: an older daemon refuses `tab.set_icon` and ignores `icon`
  in `tab.create` (the tab keeps its automatic icon), and an older GUI
  ignores the field. The session file keeps a tab's `icon` like its
  `color`. The daemon stores the character itself, so the glyph's name
  stays a GUI matter (a layout's `icon = "md-rocket"` is resolved before
  `tab.create`).
