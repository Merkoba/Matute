# Matute web client

A page that shows your panes and lets you type into them, for checking on
things from a phone or another computer: is the build done, is an agent
waiting for an answer, stop that job. It is off by default.

## Using it

1. Turn it on: **Web Access…** in the main menu has a Turn On button, and
   `matutectl web --on` does the same from a terminal (both set
   `web.enabled = true` in `config.toml`). The daemon starts `matute-web`,
   which serves the page on `http://127.0.0.1:7717` (`web.port`), on this
   computer only.
2. `matutectl web` prints the address with the access token in it, and the
   token on its own. Open the address in a browser on the computer to try it.
3. To reach it from other devices, put it on your tailnet: **Put on
   Tailscale** in the card, or `matutectl web --tailscale`. Both run

   ```
   tailscale serve --bg 7717
   ```

   which gives the page an `https://<machine>.<tailnet>.ts.net` address that
   only devices signed in to your tailnet can open (it needs HTTPS
   certificates enabled for the tailnet, and the Tailscale app on the phone).
   The card then shows that address, token included, as a QR code with a
   Copy Link button, and `matutectl web --qr` draws it in the terminal: scan
   it with the phone's camera and the page opens signed in. Or open the
   address and enter the token once; either way the browser remembers it.
   `matutectl web --on --tailscale --qr` is all three steps at once.
4. Turn it off: **Turn Off** in the card, or `matutectl web --off`. Both set
   `web.enabled = false`, stop `matute-web`, and take the page off the
   tailnet (`tailscale serve --https=443 off`). `matutectl web --off` also
   works with no window open, when the daemon still serves a page that a
   window turned on. To check by hand: `pgrep -a matute-web` shows a running
   server, `tailscale serve status` what Tailscale forwards.

What Matute asks of Tailscale is only ever about the page's own port:

- Before putting the page on the tailnet it reads `tailscale serve status
  --json`. If the page is there already, nothing is run; if the tailnet
  address already serves something else at `/`, it refuses instead of
  replacing it. If Tailscale Funnel (public internet) is on where the page
  is or would be served, it refuses too, and a public forward is never
  shown as the page's tailnet address.
- Turning off removes the forwards that lead to `127.0.0.1:<web.port>` and
  no others. `tailscale serve reset`, which clears everything, is never run.
- When Tailscale refuses (no permission: `tailscale set --operator=$USER`
  lets your user change the serve configuration; serving not enabled for the
  tailnet: it prints the address to enable it at), its own words are shown
  in the card or printed.
- Tailscale's forward outlives Matute: it is part of Tailscale's
  configuration. Turning the page off by editing `config.toml` stops
  `matute-web` but leaves the forward, pointing at a port nothing listens
  on; the two switches above remove it.

Matute isn't tied to Tailscale: anything that forwards to `127.0.0.1:7717`
works (an SSH tunnel, `ssh -L 7717:127.0.0.1:7717 host`, needs nothing else;
`matutectl web --qr --url ADDRESS` makes the code for an address Matute
can't find out by itself). Don't put it on the public internet (no
`tailscale funnel`, no port forward): the token would be all that stands
between the world and a shell.

### Read only

```toml
web.read_only = true
```

makes the page a window to look through: it shows the panes, their history
and their agents' states, and that is all. The keys and the text field are
gone, a "Read only" label takes their place, and the wheel only scrolls the
history. It is the daemon that refuses the input (keys, text, paste, the
wheel, focus), for every web client at once, so a page that was changed to
send it anyway gets nowhere. Changing the setting takes effect at once:
browsers that are connected are hung up on and come back in the new mode.
With it on, someone who has the token can read your screens, which may hold
secrets, but can't run anything.

**Whoever has the token and can reach the page can run commands as you**
(unless `web.read_only` is on: then they can read your panes).
`matutectl web --new-token` replaces the token; every browser is asked
again (ones that are connected within half a minute).

### The page

- **Tabs are panes.** Every pane of every tab gets a tab of its own, in the
  order of the sidebar, with the dot of its agent's state (amber: needs
  input, blue: working, green: done) and the same icon as in the sidebar
  (tabs.icons: symbol or letter, color, the running program's symbol;
  worked out per pane from its own directory and program). A pane of a
  split tab says which one it is (`2/3`). Splits are not drawn: one pane fills the screen.
- **The pane keeps its size.** It is as many columns and rows as in the
  window on the desktop (or as it last was), scaled to fit the screen's
  width. Text never gets smaller than 6 px: a wide pane scrolls sideways
  instead. `A-` / `A+` pick a size, the frame button goes back to fitting.
  A pane taller than the screen keeps its cursor in view until you scroll
  away from it; scrolling back to the cursor, typing, or **↓ Bottom** in the
  lower right corner picks that up again.
- **Typing.** The text field with **Send** types the text and presses Enter;
  **Type** types it without Enter (answers that are one key, like `y` or `2`).
  The key row has Esc, Tab, Shift+Tab, the arrows, Enter and `^C`
  (interrupt). **Ctrl** applies to the next key: Ctrl then `d` in the text
  field sends Ctrl+D. With a real keyboard, click the terminal and type as in
  the window; Ctrl+V pastes, and Ctrl+C copies when text is selected.
- **History** (the clock) shows the pane's scrollback as it is at that
  moment, loading older lines as you scroll up. **Back to live** returns.
  The wheel or a finger does both too: scrolling up from the top of the
  live screen opens the history, scrolling down past its end goes back to
  live.
- **Scrolling inside a program** works as in the window: a program that
  asked for the mouse (an editor, `htop`) gets the wheel, and one that
  fills the screen without asking (`less`, `man`) gets arrow keys. A finger
  dragged over the terminal counts as the wheel. Shift+wheel goes to the
  history instead.
- **Light or dark** (sun/moon) is the page's own setting, remembered per
  browser. The terminal keeps the colors of the session's color theme.

Looking at a pane on the page doesn't switch tabs on the desktop, and the
window keeps working while the page is open: both show the same panes, and
both can type.

What it can't do, on purpose: open, close, split or resize panes, change
settings, or shut the daemon down. Of the mouse only the wheel is forwarded
(no clicks, no pointer motion; `matute-web` and the daemon both hold to
that), and OSC 52 clipboard writes aren't.

## How it works

```
 browser ──HTTPS──► tailscale serve ──HTTP──► matute-web ──Unix socket──► matuted
 (phone)            (your tailnet)            127.0.0.1:7717  (a mirror)
```

- **`matute-web`** (`src/web/`) is a separate process: nothing that parses
  what a network sends runs in the daemon, which owns the shells. The daemon
  starts it (`WebBridge`, `posix_spawn`, reaped with the panes' children)
  when a GUI's settings say `web_enabled`, restarts it if it exits (up to 5
  times, with growing waits) and stops it when the setting goes off. It runs
  with `--with-parent` (`PR_SET_PDEATHSIG`), so it never outlives the daemon.
  The setting reaches the daemon with a GUI's `session.attach` /
  `session.configure`: after a reboot the page is back once Matute's window
  has been opened once. The daemon never reads `config.toml`, so an edit made
  while no window is open waits for the next one; `matutectl web --on` /
  `--off` send the same `session.configure` themselves and don't wait.
- **Read only** (`web.read_only` -> `web_read_only` in `session.attach` /
  `session.configure`, also sent by `matutectl web --on`): the daemon drops
  input from mirrors in `Server::inputTarget`, the one place all five
  `pane.input.*` notifications pass, and a mirror's attach result says
  `"read_only": true`, which reaches the page in `web.ready`.
- **Tab icons**: `web.ready` also carries `"icons"` (web_session.cpp
  `tabIconsJson`): `tabs.icons`, the home directory, the home / root /
  no-letter symbols, every built-in word's symbol and the user's
  `[tabs.symbols]` and `[tabs.colors]`, read from config.toml each time a
  browser gets in (a tab's own `icon` and `color` come with the layout). Only
  after the token, like everything else about the machine; the page's
  `badgeOf` repeats `client/tab_badge.cpp` (same FNV-1a color hash). When the
  setting changes the daemon closes its mirror connections; `matute-web`
  then closes the browsers' sockets and the page reconnects. `matute-web`'s
  own method filter is unchanged: the daemon is where it is enforced.
- **Tailscale** (`ctl/web_address.cpp`, shared by `matutectl` and the Web
  Access card): `serveForwards` / `serveRootTaken` read `tailscale serve
  status --json`, `serveStartArguments` / `serveStopArguments` are the only
  commands that change anything. `matutectl` waits for them
  (`startServing` / `stopServing`); the window runs them without blocking
  (`putOnTailnet` / `takeOffTailnet` in `client/web_access.cpp`) behind a
  card that says so. A command gets 10 s: Tailscale waits forever when
  serving isn't enabled for the tailnet, after printing where to enable it.
  A build with `-DMATUTE_BUILD_WEB=OFF` has no `matute-web` and hides all of
  this.
- **HTTP** (`web_server.cpp`, `http_request.cpp`): a `QTcpServer` on
  `127.0.0.1` only. The request head is peeked at (at most 16 KiB, 10 s),
  parsed by hand and answered from a fixed table of paths (`assets.cpp`: the
  page, its script and stylesheet, the bundled fonts, all compiled in as Qt
  resources); a request path never becomes a file name. A request's body is
  never read: what follows the head is thrown away. Every response
  carries a strict `Content-Security-Policy` (no inline script, nothing from
  other origins, no framing). A request that asks for a WebSocket on `/ws`
  with an `Origin` equal to its `Host` (or `X-Forwarded-Host`) is handed,
  unread, to a `QWebSocketServer` (`handleConnection`); any other upgrade is
  refused, so a page of another site in the user's browser can't open the
  socket.
- **Token** (`common/web_token.cpp`): 20 characters from a 31-letter
  alphabet (99 bits) from the system's random generator, in
  `<state dir>/web-token`, mode 0600, created when `matute-web` or
  `matutectl web` first needs it. The loopback port is open to every local
  user, unlike the daemon's socket, so the token is what keeps them out as
  well. (On a computer shared with people you don't trust, leave the web
  client off: the port isn't reserved for Matute, so another user's program
  can listen on it while `matute-web` isn't running, and a browser that
  opens the address then hands that program the token.) The page sends it
  as its first message; it is compared in constant
  time, and a wrong one is answered after 1.5 s. It never changes by itself;
  when it is replaced, sessions that came in with the old one are closed at
  their next keepalive (30 s). The browser keeps it in
  `localStorage`. `matutectl web` puts it in the address's fragment
  (`/#token=...`), which browsers don't send to servers; the page takes it
  out of the address bar at once.
- **Address and QR code** (`src/ctl/web_address.cpp`, `qr_code.cpp`):
  `matutectl web` runs `tailscale serve status --json` (2 s at most) and
  takes the https address whose handler forwards to `127.0.0.1:<web.port>`.
  `--qr` encodes that address with the token in its fragment (Project
  Nayuki's QR Code generator, error correction M) and prints it with
  half-block characters, black on white whatever the terminal's colors, with
  the four-module quiet zone. The code is a way in for whoever photographs
  the screen, like the token itself.
- **One daemon connection per browser** (`web_session.cpp`): after the token,
  the session connects to the daemon's socket, says `hello` (and requires
  `"mirrors": true` in the answer), attaches with `"mirror": true` and from
  then on relays JSON-RPC messages as they are, in both directions (what
  the daemon said last is still relayed when it hangs up: why it refused,
  that it is shutting down). From the
  browser only `session.watch`, `pane.read_rows`, `pane.input.key`,
  `pane.input.text` and `pane.input.paste` pass; any other request is
  answered with method-not-found by the bridge itself. So the page speaks
  the daemon's protocol (docs/protocol.md), JSON screen updates included, and
  the bridge holds no terminal state. The daemon holds a mirror connection
  to the same few requests (docs/protocol.md §4), so the bridge is not the
  only thing between a browser and the rest of the protocol.
- **Dead connections**: a phone that sleeps or changes networks closes
  nothing. The bridge pings each browser every 30 s (WebSocket ping) and
  drops one that hasn't answered for 100 s, so it doesn't keep one of the 16
  places and a daemon connection for good. The page asks `web.ping` every
  25 s while it is visible and whenever it becomes visible again, and
  starts over with a new connection if no answer comes within 7 s. After
  reconnecting it asks for its pane again.
- **Rate**: the daemon sends a mirror at most 20 updates of a pane per
  second, so a pane that floods output while a phone watches doesn't take
  the daemon's time from the shells and the window.
- **Backpressure**: when more than 1 MiB is queued for a slow browser the
  session stops reading the daemon's socket; its buffers fill, the daemon
  sees a congested client and holds that client's screen updates (the other
  clients are not held back), and what goes out when the browser catches up
  is the latest state.
- **The page** (`resources/web/`): plain HTML, CSS and one script, no build
  step and no dependency. Rows are DOM elements (one `div` per row, one
  `span` per style run with an exact width in cells), so text can be selected
  and copied; characters outside the ranges JetBrains Mono draws one cell
  wide get a cell of their own, so a fallback glyph can't shift a row. It
  watches one pane at a time (`session.watch`), and none while the page is
  hidden.

Limits: 16 browsers at a time, 64 requests in progress, 2 MiB per message
from a browser, 3 s for a browser to send its token once its socket is open.
