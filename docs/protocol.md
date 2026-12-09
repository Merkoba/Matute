# Matute protocol

Protocol version: **1** (`src/protocol/messages.h`, `kProtocolVersion`).
Typed encoders/decoders for everything in §5.2 and §5.3 live in
`src/protocol/screen.h` (shared by the daemon and the GUI).
This file is the single reference for everything that crosses the socket.

## 1. Transport

- One Unix domain socket: `$MATUTE_RUNTIME_DIR/matuted.sock`, default
  `$XDG_RUNTIME_DIR/matute/matuted.sock`. Directory 0700, socket 0600.
- The daemon checks the peer with `SO_PEERCRED` right after accept and closes
  connections from any other uid.
- Local only. There are no network listeners.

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
  declared length, and only after validating it.
- `kind = 0x01`: UTF-8 JSON object (JSON-RPC 2.0 message).
- `kind = 0x02`: binary payload, reserved for a compact `screen.update`
  encoding (§5.3). Unknown kinds are a protocol error.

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
params: {"protocol_version": 1, "client": "gui" | "ctl", "client_version": "0.1.0"}
result: {"protocol_version": 1, "daemon_version": "0.1.0", "pid": 12345}
```

On mismatch the daemon answers error `-32001` with
`data: {"protocol_version": <daemon's>, "daemon_version": "..."}` and closes
the connection after sending. The GUI shows: *"The running Matute daemon
(version X, protocol N) is not compatible with this Matute (version Y,
protocol M). Quit and kill all sessions from the old version, or restart
it."* with a "Restart daemon" button (sends `daemon.shutdown` and starts a
new one after confirmation). matutectl prints the same and exits 1
(`notify` exits 0 silently, as always).

### `session.attach` (gui → daemon, request)

Makes this connection the screen client. Only one client is attached at a
time: a second `session.attach` takes over, and the previous client gets
`session.detached {"reason": "takeover"}` and is no longer sent screen
updates. Nothing in the protocol assumes a single client beyond this
attach slot (non-attached connections such as matutectl work concurrently).

```jsonc
params: {
  "theme": {                       // default terminal colors, applied to every pane
    "foreground": "#d7dae0", "background": "#0e1014", "cursor": "#c8ccff",
    "palette": ["#......", ... 16 entries]   // 0-15; 16-255 use the xterm cube
  },
  "create_tab_if_empty": true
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
  "root": Node
}
Node = {"type": "pane", "pane": 12}
     | {"type": "split", "id": 40, "orientation": "horizontal" | "vertical",
        "children": [Node, ...],   // >= 2
        "ratios": [0.5, 0.5]}      // same length, sums to 1
```

`horizontal` means children side by side (split right), `vertical` means
stacked (split down).

## 5. Methods and notifications

Direction: **C→D** client (GUI) to daemon, **T→D** matutectl to daemon,
**D→C** daemon to the attached GUI. "notif" = notification (no response).

### 5.1 Layout operations (C→D requests; all answer `{}` or the new ids, and the daemon follows with `layout.changed`)

| Method            | Params                                                        | Result                 |
|-------------------|---------------------------------------------------------------|------------------------|
| `tab.create`      | `{"cwd_from_pane"?: id}` (default: focused pane of active tab) | `{"tab": id, "pane": id}` |
| `tab.close`       | `{"tab": id}` (kills all its panes; UI confirms first)        | `{}`                   |
| `tab.close_info`  | `{"tab": id}`                                                 | `{"panes": n, "running": ["claude", "vim"]}` (fg processes that are not the shell, deduplicated) |
| `tab.rename`      | `{"tab": id, "name": "..."}`; `""` restores automatic         | `{}`                   |
| `tab.move`        | `{"tab": id, "index": n}`                                     | `{}`                   |
| `tab.activate`    | `{"tab": id}`                                                 | `{}`                   |
| `pane.split`      | `{"pane": id, "direction": "right" | "down"}`                 | `{"pane": new id}`     |
| `pane.close`      | `{"pane": id}` (SIGHUP its process group)                      | `{}`                   |
| `pane.focus`      | `{"pane": id}` (sets the tab's focused pane; acknowledges `done`, §6) | `{}`           |
| `pane.info`       | `{"pane": id}`                                                | `{"shell_pid", "fg_pid", "fg_comm", "fg_is_shell", "cwd", "title"}` |
| `split.set_ratios`| `{"node": id, "ratios": [..]}` (after the user drags a divider) | `{}`                 |

### 5.2 Input and pane I/O (C→D)

All input methods are **notifications** (no response, no round trip per
keystroke). Errors (e.g. unknown pane) are logged and dropped.

| Method              | Params |
|---------------------|--------|
| `pane.resize` (request) | `{"pane", "cols", "rows", "cell_width", "cell_height"}` (device pixels) → `{}` |
| `pane.input.key`    | `{"pane", "action": "press" | "repeat" | "release", "code": "KeyA", "mods": u16, "consumed_mods": u16, "text": "a", "unshifted": u32, "composing": false}` |
| `pane.input.text`   | `{"pane", "text": "日本"}` (IME commit; written to the PTY as plain UTF-8, C0 controls dropped, never paste-bracketed) |
| `pane.input.paste`  | `{"pane", "text": "...", "source": "clipboard" | "primary"}` (`ghostty_terminal_paste`: bracketed while mode 2004 is on; ESC and other unsafe control characters in the text are replaced, so a paste can't inject escape sequences) |
| `pane.input.mouse`  | `{"pane", "action": "press" | "release" | "motion", "button": "left" | "middle" | "right" | "wheel_up" | "wheel_down" | "wheel_left" | "wheel_right" | "none", "mods": u16, "x": float, "y": float, "buttons_down": bool}` — `x,y` in device pixels relative to the grid origin (inside the padding); the encoder derives cells from them |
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
  appends the bytes to the PTY output buffer. Key/text/paste input also
  snaps nothing in the daemon (its viewport never scrolls); the client
  returns its own scroll position to the bottom.

| Method                      | Dir     | Params → Result |
|-----------------------------|---------|-----------------|
| `pane.read_rows` (request)  | C→D     | `{"pane", "from": u32, "count": u16 (≤ 500)}` → `{"total_rows", "history_rows", "rows": [Row, ...]}` — `from` is an absolute screen row (0 = oldest scrollback row); rows past the end are omitted |
| `pane.selection_text` (request) | C→D | `{"pane", "start": {"x", "y"}, "end": {"x", "y"}, "rectangle": false}` (absolute screen coords, inclusive) → `{"text": "..."}` (unwrapped, trailing spaces trimmed) |

### 5.3 Screen updates (D→C notif `screen.update`)

Encoding v1 is JSON. Rows are sent as **style runs** so typical output
costs a few bytes per cell. If JSON is too slow, the same structure moves
to a `kind = 0x02` frame (little-endian fixed fields, varint lengths) with
no change to the semantics below.

Measured in milestone 2 (`./run.sh --bench`, `tests/bench_screen.cpp`,
Release build, one desktop core), per full 300×80 frame:

| Screen | Frame size | Build | JSON encode + frame | JSON decode + validate |
|--------|-----------:|------:|--------------------:|-----------------------:|
| Plain text, a few colored lines | 26 KB | — | — | 2.3 ms in total |
| Worst case: a new style every ~6 cells (1370 styles) | 178 KB | 2.4 ms | 11 ms | 5.8 ms |

`cat` of 100 MB of the worst-case output with a frame after every 256 KiB
read: 18.6 ms per frame (build + encode + decode). The flusher caps frames
at one per 16 ms, so the cost bounds the frame rate rather than blocking
PTY reads; plain output is far below budget. `pane.read_rows` through grid
refs costs 17–28 ms per 500-row page with 10k lines of scrollback, so the
GUI requests smaller pages (≈100 rows).

```jsonc
{
  "pane": 12,
  "seq": 1043,                    // per-pane counter, for a future diff protocol
  "full": false,                  // true: every viewport row is included, discard old rows
  "cols": 120, "rows": 40,
  "history_rows": 3120,           // scrollback rows above the viewport (absolute row of viewport top)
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
| `pane.meta`         | `PaneMeta = {"pane", "title", "cwd", "agent": {"state": "none" | "idle" | "working" | "needs_input" | "done", "name": "claude" | null, "message": "..." | null, "hooked": bool}}` — sent when any field changes |
| `pane.bell`         | `{"pane"}` |
| `pane.notification` | `{"pane", "title", "body", "hooked": bool}` (OSC 9 / OSC 777) |
| `pane.clipboard`    | `{"pane", "location": "clipboard" | "primary", "text": "..."}` (OSC 52 write; reads are always denied) |
| `session.detached`  | `{"reason": "takeover" | "shutdown"}` |

Pane exit is not a separate notification: the pane disappears from the next
`layout.changed`.

### 5.5 matutectl (T→D requests)

| Method            | Params → Result |
|-------------------|-----------------|
| `session.list`    | `{}` → `{"layout": <Layout>, "panes": [PaneMeta + {"fg_comm"}]}` |
| `pane.dump`       | `{"pane", "scrollback": false}` → `{"text": "..."}` (formatter, plain text, trimmed) |
| `pane.send_text`  | `{"pane", "text": "..."}` → `{}` (written to the PTY as raw bytes, as if typed; ≤ 1 Mi UTF-16 units) |
| `tab.create`      | same as §5.1 (used by `matutectl new-tab`) |
| `agent.notify`    | `{"pane", "state", "agent"?, "message"?}` → `{}` |
| `daemon.shutdown` | `{"kill_sessions": true}` → `{}` (then the daemon exits; GUI also uses it for "Quit and Kill All Sessions") |

Reserved for later, designed to fit the same shape: `pane.create`,
`pane.read_screen {"pane"}` (structured
rows, same `Line` format), `pane.subscribe {"pane", "events": [...]}` (a ctl
connection that receives `screen.update`/`pane.meta` without attaching).
`pane.split` and `pane.dump` already exist and would just be exposed in
matutectl.

## 6. Agent status

### States and acknowledgement

`none | idle | working | needs_input | done`. The tab shows the most urgent
state of its panes: `needs_input > done > working > idle > none`.

- `done → idle` when the user acknowledges it: any key/text/paste input to
  that pane, or a `pane.focus` that moves focus to it from a different pane
  (including via switching tabs). If the user was already on the pane when
  it finished, it stays `done` until they type.
- `needs_input` is left when the agent reports `working` or `done`.

### OSC 7501 fallback

Panes whose agent has not registered hooks (`hooked == false`) take their
state from OSC 7501 program status reports instead: `idle → idle`,
`working → working`, `blocked → needs_input`, `done → done`,
`error → done`, root `clear → none`. As soon as a hook reports for the pane,
OSC 7501 is ignored for it until `SessionEnd` (`none`) clears `hooked`.

### `matutectl notify`

```
matutectl notify --state <none|idle|working|needs_input|done> [--agent NAME] [--message TEXT]
matutectl notify --agent claude --claude-hook      # state derived from the hook JSON on stdin
```

Reads `MATUTE_PANE_ID` and `MATUTE_SOCKET`. Exits 0 and prints nothing in
every case (not inside matute, daemon unreachable, bad input, timeout). Hard
budget ~200 ms; stdin is read with the same deadline.

### Claude Code hook mapping (`src/ctl/hooks.cpp`, one table)

Verified against code.claude.com/docs/en/hooks (December 2026).

| Hook event           | Condition on stdin payload                                                        | State        |
|----------------------|------------------------------------------------------------------------------------|--------------|
| `SessionStart`       | —                                                                                  | `idle` (registers the pane) |
| `UserPromptSubmit`   | —                                                                                  | `working`    |
| `PreToolUse`         | `tool_name == "AskUserQuestion"`                                                   | `needs_input` |
| `PreToolUse`         | otherwise                                                                          | `working`    |
| `PermissionRequest`  | —                                                                                  | `needs_input` |
| `PostToolUse`        | —                                                                                  | `working`    |
| `PostToolUseFailure` | —                                                                                  | `working`    |
| `Notification`       | `notification_type ∈ {permission_prompt, elicitation_dialog, elicitation_url_dialog, agent_needs_input}` | `needs_input` |
| `Notification`       | anything else (`idle_prompt`, `auth_success`, …)                                    | no change    |
| `Stop`               | —                                                                                  | `done`       |
| `StopFailure`        | —                                                                                  | `done` (message: the error) |
| `SessionEnd`         | —                                                                                  | `none`       |

`message` comes from the payload's `message` field when present (Notification).
`idle_prompt` is ignored entirely: after `Stop` the pane is already `done`,
and a "still waiting" nag must not raise a new alert.

### `install-hooks claude`

Entries written to `~/.claude/settings.json` (or `--settings PATH`), one
matcher group per event above, appended to any existing groups:

```json
{
  "hooks": {
    "Stop": [
      {
        "hooks": [
          {
            "type": "command",
            "command": "'/nix/store/...-matute-0.1.0/bin/matutectl' notify --agent claude --claude-hook",
            "timeout": 5
          }
        ]
      }
    ]
  }
}
```

- Ours are recognized by a command that ends with
  `matutectl' notify --agent claude --claude-hook` (any path), so a moved
  binary is updated in place, re-running changes nothing, and uninstall
  removes exactly our handlers (and groups/events left empty by that).
- Everything else in the file is preserved, including key order and unknown
  fields. Before writing: a backup `settings.json.matute-backup-<timestamp>`,
  a summary of the change, and a confirmation prompt (`--yes` to skip). The
  write is atomic (temp file + rename).
- `matcher` is omitted (matches everything; events without matcher support
  ignore it anyway).

## 7. Versioning rules

- Bump `kProtocolVersion` for any incompatible change (renamed/removed
  method or field, changed meaning). Adding optional fields or new methods
  does not require a bump.
- The daemon and clients from the same build always agree; a mismatch only
  happens when an old daemon survives an upgrade, which `hello` catches.
