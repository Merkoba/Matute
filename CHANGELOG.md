# Changelog

What changed in each version of Matute, newest first. Versions before 1.8.0
were written up afterwards from the commit history.

## 2.8.0 (unreleased)

### Added

- **Go To Top and Go To Bottom in the sidebar**: two thin buttons under
  the tab list scroll it to its first or its last tab. Each one dims when
  the list is already there, and the whole row stays hidden while every
  tab fits.

### Changed

- **Faster Nix installs**: the Nix package builds libghostty-vt as its own
  derivation, so an update compiles only Matute's own code and reuses the
  library until its version, Zig or nixpkgs change. Packagers can do the
  same with `-DMATUTE_GHOSTTY_PREFIX`.

## 2.7.2 (unreleased)

### Changed

- **Enter confirms**: a confirmation (closing a tab, quitting, discarding
  unsaved changes…) opens with its main button focused instead of Cancel,
  so Enter does what was asked and Escape backs out.

## 2.7.1 (unreleased)

### Fixed

- **Menus opened at the left or top edge of the window show up**: on
  Wayland a menu opened there was anchored just outside the window, and
  with the window against the edge of the screen some compositors (river)
  never showed it.

## 2.7.0 (unreleased)

### Added

- **Combos**: a button or a custom shortcut can run several commands in a
  row, written as `combo = "new-subtab => run claude"` where `action`,
  `layout` or `run` would go, or picked as **A combo** in the Buttons and
  Key Bindings windows. Steps are separated by `=>`: an action's name,
  `layout dev`, `run make` (typed, then Enter), `type nano ` (left at the
  prompt) or `wait 500ms`. Each step starts once the one before it has
  taken effect, so a command after `new-subtab` or `split-right` lands in
  the new pane without a delay to tune. The command palette lists them as
  `Combo: …` rows, and the combo field of both windows and the settings
  editor complete each step as you type it (keywords, action names, your
  layouts after `layout `).

## 2.6.0 (unreleased)

### Added

- **Bottom button**: while you are scrolled back in a pane's history, a
  **↓ Bottom** button in its lower right corner returns to the live
  output. Never shown in a full-screen program; `terminal.jump-to-bottom =
  false` hides it. The web page shows the same pill when a pane taller
  than the screen is scrolled away from its cursor; in its history view
  the pill still reads **Back to live**.

## 2.5.0 (unreleased)

### Added

- **Key Bindings window**: **Key Bindings…** in the main menu, the command
  palette or the Keyboard Shortcuts card edits `[keybindings]` without
  writing it by hand. Pick an action, Add Key and press the keys (a
  modifier tapped twice too); a key another action had moves over, keys
  the terminal needs are refused, and Save writes only what differs from
  the defaults, leaving the rest of the file as it was. Its **Shortcuts**
  button shows the Keyboard Shortcuts card, which leaves the main menu.
- **Custom shortcuts**: keys of your own that type a shell command into the
  focused pane or open a new tab with a layout, as `custom = [ { keys,
  run | layout [, enter] } ]` under `[keybindings]` or **New Shortcut** in
  the Key Bindings window. The Keyboard Shortcuts card lists them, the
  command palette offers their shell commands (with their key), and the
  settings editor completes a shortcut's layout.
- **Tab peek**: rest the pointer on a tab in the sidebar and a card opens
  beside it, its arrow on the row, showing the bottom of that tab's pane
  live: what an agent is asking, how a build is going, without leaving
  the tab you are on. It shows the pane the row's ring is about (for a
  collapsed group, also one in a folded subtab), else the focused one,
  and follows the ring as the agents change; a click on the card goes
  there. Off by default (`tabs.peek = true`); `tabs.peek-size` picks
  `small`, `medium` or `large`. While it is on, the agent's tooltip on a
  row gives way to the card where the card opens, and only there; the
  clicks around the card still reach the terminal. The GUI may now send `session.watch` too, for panes it wants on
  top of the active tab's (protocol unchanged; an older daemon refuses
  it, and the card then shows the pane as it was last seen).

- **Find in the pane menu**: a right click on a pane offers Find, under
  Copy and Paste, so the find bar no longer needs a key binding or the
  palette.
- **New Subtab button**: the default title bar buttons gain New Subtab
  (an S), after New Tab, and drop Command Palette (still in the main menu,
  or on a key you bind). A file that lists its own `interface.buttons` keeps them.
- **Close Subtabs**: the card asked when closing a group's tab can close
  only its subtabs and keep the tab (its other buttons are now **Close
  This** and **Close Group**). **Close All Subtabs**
  (`close-all-subtabs`, in the palette or on a key you bind) closes the
  subtabs of every group at once.

### Fixed

- **Shift+click ranges start from the active tab**: after going to another
  tab without clicking it (a new tab from a double-click below the list, a
  key binding), a range still started from the last clicked tab.

## 2.3.0 (unreleased)

### Added

- **Backgrounds by tab name**: `[tabs.backgrounds]` gives a tab an animated
  background by a word or the whole of its name or directory, like
  `[tabs.colors]` (`matute = "kaleido"`). A tab's own background still wins,
  and a subtab without one shows its parent's.
- **Layouts can set the tab's background**: `background = "ink"` in a
  layout, a Background picker in the Layouts window, and Save Tab as Layout
  keeps the tab's. `tab.create` takes `background` (protocol unchanged).

### Fixed

- **Menus opened low in the window stay at the pointer**: a menu with a
  long submenu (Make Subtab Of, Background) used to be moved up, away from
  where it was opened, to make room for the submenu. On Wayland it was also
  clamped against the screen with window-relative coordinates.
- **A layout pane whose directory is gone starts in the layout's
  directory**, not in the directory of whatever tab was active.
  `tab.create` takes `cwd` for this (protocol unchanged).
- **"The daemon did not answer" stays on screen**: the attach timeout's
  reason was replaced by a plain "disconnected" right after.

## 2.2.0 (unreleased)

### Changed

- **The selected tab's title is no longer bold**: it has the same weight as
  the other tabs, and the accent bar and highlighted row mark it. A tab with
  an unseen bell still gets the heavier title.
- **The web client is held to its few requests by the daemon too**: a
  mirror connection (what `matute-web` opens for each browser) may only
  watch panes, read their history and send input. Everything else, and
  attaching as the window, is refused by the daemon itself, not only by
  `matute-web`.
- **A browser that connects and sends no token is dropped after 3 seconds**
  (it was 10), so idle connections don't keep the web client's 16 places.

### Fixed

- **A program can't flood the window anymore**: a title, bell, desktop
  notification or clipboard write printed in a loop used to send the
  window (and every browser) one message each, the whole tab list with
  every title. Now the first goes out at once and then at most one every
  50 ms (titles, directories, agent state) or 100 ms (bells,
  notifications, clipboard), always the latest.
- **A window that stops reading no longer grows the daemon without end**:
  one stopped in a debugger, or a browser stalled behind the web client,
  is disconnected once 64 MiB pile up for it, and reconnects from scratch.
  Connections that never say hello are closed after 5 seconds, at most
  256 are taken at once, and one client sending requests nonstop no longer
  holds up the shells and the other clients.
- **Copying or dumping a huge scrollback no longer builds all of it first**:
  past 12 MiB of text the daemon stops and says it is too large, instead of
  using hundreds of MiB to find out.
- **Finding a common letter in a huge scrollback no longer freezes every
  terminal**: the search stops once it has more than the 5000 newest
  matches (the find bar showed "5000+" anyway) or after 150 ms, instead of
  collecting millions of matches in one go.
- **Scrolling back through a long scrollback no longer stalls every
  terminal**: each page of history looked every cell up from the top of
  the scrollback, which with hundreds of thousands of lines took the daemon
  seconds per page. It now looks up each row once. Jumping between prompts
  and copying a command's output in a shell without prompt marks also
  stop looking after 150 ms instead of reading the whole scrollback.
- **A program can't make the daemon hold a huge clipboard write**: a
  clipboard write (OSC 52, OSC 5522) over 4 MiB is refused instead of being
  buffered (up to 64 MiB per pane) and passed on to the window.
- **A huge scrollback setting can't take all the memory anymore**: each
  pane keeps at most 1 GiB of history, whatever `terminal.scrollback-lines`
  says. A million lines at 80 columns still fit; only very wide panes keep
  fewer lines than set.

## 2.1.0 (unreleased)

### Added

- **Promote to Parent** in a subtab's menu makes it the tab of its group:
  the two trade places, and it takes the old tab's color and icon if it has
  none of its own.
- **A line for each group**: a tab's subtabs sit beside a thin line in the
  tab's color, so it shows at a glance where a group ends.

### Changed

- **Subtab groups fold by hand**: the chevron that shows on a tab's row
  under the pointer (or **Collapse Group** / **Expand Group** in its menu,
  or `toggle-group` under `[keybindings]`) folds the group into that one
  row and back. It stays the way you leave it, also after a restart, and
  opens by itself only when a tab joins it; a click on a collapsed group's
  row leaves it collapsed. Before, the sidebar showed the subtabs of the
  group you were in and folded every other one by itself:
  `tabs.auto-collapse = true` brings that back.
- **No green ring on the pane you are on**: an agent that finishes in the
  focused pane while Matute's window is active is taken as seen, and one
  that finished while you were in another window clears when you come
  back. Before, it stayed green until you typed or left the pane and
  returned.

### Fixed

- **A layout's subtabs open where their tab does**: a subtab layout
  without a `cwd` of its own opened in the directory of the tab that was
  active before, not in its group's. A relative `cwd` now goes under the
  group's directory.
- **A pane's directory keeps up**: Matute now notices a `cd` in a shell
  that doesn't report its directory (no OSC 7), after the shell's next
  output, and knows a new pane's directory at once, even when the shell
  sets no title.
- **Submenus close**: a submenu (Color, Make Subtab Of, …) now closes
  shortly after the pointer leaves it or rests off its rows, instead of
  staying open.

## 2.0.0 (2026-12-19)

### Added

- **Your own buttons in the title bar** (`interface.buttons`): each one an
  icon and what a click runs: a shell command typed into the focused pane
  (entered for you, or left at the prompt with `enter = false`), a new tab
  from one of your layouts, or any action. `middle = { ... }` gives a button
  a second command for a middle click. Nothing in the row is built in any
  more: Go Back, New Tab, Command Palette, Split Down and Split Right are
  the setting's default, so they can be reordered, given other icons or
  removed. **Buttons…** in the main menu and the command palette opens an
  editor for them (icon picker, searchable command list, Restore Defaults),
  and the settings editor completes a button's icon and action names.
- **The command palette remembers**: the commands you ran last lead the
  list, the most recent first, and it lists your buttons' shell commands
  (`Run: make test`).
- **Command Palette button** in the title bar.
- **Go Back goes to the agents that want you first**: while an agent waits
  for input or has finished in a tab you aren't looking at, the Go Back
  arrow turns amber and takes you there (to the pane, in a split tab):
  those needing input before the finished ones, the longest-waiting first,
  each once. Then it walks the tabs used before, as it always did.
- **Move panes with the mouse**: drag a pane by its header onto another
  pane's edge (it takes that half) or middle (the two swap), onto a tab in
  the sidebar (it joins that tab) or below the tabs (a tab of its own).
  The drop is highlighted while dragging; Escape cancels. `pane.move` in
  the protocol.
- **Previous / Next Command, Copy Command, Copy Command Output**: step
  through the commands run in a pane (the marked one's prompt lights up,
  scrolled into view when needed) and copy what was typed for a command or
  everything it printed: the marked one, else the last. A note in the
  pane's corner says what happened. In the command palette, the pane menu
  and `[keybindings]`. They need a shell that marks its prompts (OSC 133):
  fish does, the README has the lines for bash and zsh.
- **Save Tab as Layout…** in the command palette: the Layouts window with a
  new layout made from the tab you are on (splits, sizes, name, color, icon,
  directories), ready for its commands.

### Changed

- **The Claude Code hooks are gone**: Claude Code, Codex and other agents
  report their state to the terminal by themselves (OSC 7501), now with
  what they wait for ("Permission", "Question") when they send no message,
  so Matute no longer installs anything into Claude Code's settings. The
  menu items, `matutectl install-hooks` and `uninstall-hooks` were removed.
  If you had the hooks installed, run `matutectl uninstall-hooks claude`
  with your old version first, or delete the `notify --agent claude
  --claude-hook` entries from `~/.claude/settings.json` by hand; left in,
  they do nothing (the command is now a silent no-op). A program's OSC
  9/777 notifications are no longer shown for a pane whose agent reports
  its state, as they weren't for hooked panes.
- **Pane headers move panes**: the divider between stacked panes is now
  dragged by the top edge of the header below it instead of by the whole
  header.
- **Title bar off**: the sidebar's top is now one row, the Matute menu
  button with the same icon buttons as the title bar right of it (New Tab
  lost its label). The "Matute" label hides when the sidebar is too narrow
  for the row, and the row's empty part moves the window.
- **Fewer default keys**: Find (Ctrl+Shift+F), the command palette
  (Ctrl+Shift+P) and font size (Ctrl+= / Ctrl+- / Ctrl+0) are no longer
  bound by default, so editors and TUI apps in the panes (Flow's own
  palette, find in files, …) get those keys back. They are in the command
  palette and the main menu, and `find = "ctrl+shift+f"`,
  `command-palette = "ctrl+shift+p"`, `font-bigger = "ctrl+="` etc. under
  `[keybindings]` bring them back.

### Fixed

- **Searching icons no longer stalls**: the icon picker and the settings
  editor's icon completion wait for a pause in typing, and checking a
  settings file with an unfinished icon name takes milliseconds instead of
  about a second per name (which also froze the animated background).
- **Leftover pixels from tall glyphs**: a row's text is now kept inside
  the row, so stacked combining marks or a taller fallback font can't leave
  marks in the rows around it (or in the padding) once the row changes.
- **Ctrl keys on other layouts**: Ctrl+C, Ctrl+D and the rest now follow
  the layout's letters on Dvorak, AZERTY, Colemak and the like, instead of
  the US position of the key.
- **Link tooltips**: the address shown for a program's link (OSC 8) is
  plain text, so markup in it can't disguise where the link goes.
- **Scrolling back while a pane prints**: the rows scrolled to now show up
  during nonstop output, instead of staying blank until it pauses.
- **Web client colors**: a window that starts with another color theme (or
  cursor shape) while browsers are connected now recolors what they show at
  once, instead of only the text printed afterwards.
- **File permissions in panes**: shells started by the daemon the GUI
  launches no longer run under umask 077, so files made in a pane get the
  user's usual permissions (0644 rather than 0600), as under the systemd
  unit.
- **Unreachable daemons**: a daemon whose socket file is gone (its runtime
  directory was removed, for example at logout) and that no window is
  connected to now shuts down, instead of running on with its shells where
  nothing can find it.
- **Nix package**: the Qt paths the package's wrapper adds for Matute
  itself (`QT_PLUGIN_PATH`, `XDG_DATA_DIRS`, …) no longer leak into the
  shells in its panes, where they could make programs built with another Qt
  load Matute's plugins.
- **One "Restored history" line**: a pane restored several times showed
  the line of every earlier restart, one under another when nothing had
  been printed in between. Only the latest restore's line is shown now.

## 1.9.0 (2026-12-17)

### Added

- **Tab icons and colors**: each tab in the sidebar has a small colored
  icon in front of its name: a symbol for a name it recognizes (nix, ssh,
  git, docker, weechat, home, …), else the first letter. It comes from the
  tab's own name, or from its directory while the name is automatic. Its
  color comes from the same text, or pick one with right-click → **Color**
  (for every selected tab at once too); a layout can set `color = "teal"`,
  also from the Layouts window. Colors are kept across session restore.
  With icons on, a tab's agent state is a ring around its icon (a dash
  running around it while working, a breathing amber ring when it needs
  input, green when done, still amber for a bell) in place of the state
  slot. `tabs.icons = false` hides the icons. Around 200 words have a symbol
  (tools, languages, chat, clouds, media, common folders); while a tab with
  an automatic name runs a program it knows (ssh, nvim, htop, …), that
  program's symbol shows. `[tabs.symbols]` gives your own words or names a
  symbol, by Nerd Fonts name (`jabo = "md-rocket"`), code point or letter;
  the settings editor completes the names, showing each icon. `[tabs.colors]`
  does the same for colors (`jabo = "pink"`). Right-click → **Icon…** picks a
  tab's own icon from a searchable grid of the bundled symbols (or a letter),
  kept across session restore; a layout can set `icon = "md-rocket"`, also
  from the Layouts window. The web client's tabs show the same icons.
- **Line keys in the settings editor**, as in VS Code: Ctrl+Shift+K deletes
  the selected lines, Alt+Up/Down moves them, Alt+Shift+Up/Down copies them
  up or down, and with nothing selected Ctrl+C copies the whole line and
  Ctrl+X or Shift+Delete cut it (pasting it puts it above the cursor's line).

## 1.8.0 (2026-12-16)

### Added

- **Web client**: `web.enabled = true` serves a page (on this computer
  only, `http://127.0.0.1:7717`) that shows your panes and lets you type
  into them from a phone or another computer. Every pane is a tab with its
  agent's state, at the size it has in the window; below it are Esc, Tab,
  the arrows, `^C` and a text field, plus history (also by scrolling up
  with the wheel or a finger, which scroll inside editors and other
  full-screen programs too), text size and a light/dark switch. `matutectl web` prints the address and the access
  token; `tailscale serve --bg 7717` puts it on your tailnet, and
  `matutectl web --qr` then draws the tailnet address as a QR code for the
  phone's camera. **Web Access…** in the main menu turns it on and shows
  the same code, the address and the token in the window. The window
  keeps working while the page is open. See `docs/web.md`.
- **Find in a pane** (Ctrl+Shift+F): a find bar in the pane's corner searches
  the whole history as you type, highlights every match and scrolls to the
  one it is on. Enter goes up to the previous match, Shift+Enter down,
  Escape closes.
- **Links from programs** (OSC 8): Ctrl+hover underlines a link a program
  attached to its text (`ls --hyperlink`, compilers, Claude Code) and shows
  where it leads; Ctrl+click opens it. Only `http`, `https`, `mailto` and
  local `file` links are followed.
- **Command palette** (Ctrl+Shift+P, also in the main menu): every action
  with its shortcut, your tabs and your layouts in one list to type into.
- **Light interface**: `interface.theme = "light"` (or `"auto"` to follow
  the desktop) gives the title bar, sidebar, menus, dialogs and
  windows light colors. Applies the next time the window opens.
- **History comes back after a restart**: with `session.restore`, each
  pane's last 2000 lines are saved too and shown above the new shell, ending
  in a line that says they are restored history and that nothing above it is
  running. `session.restore-scrollback = false` turns it off and deletes
  what was saved.
- **Cursor shape**: `cursor.shape = "block"`, `"bar"` or `"underline"`,
  used until a program picks its own.
- **Font settings**: `font.line-height`, and `font.bold = false` /
  `font.italic = false` to draw those styles with the regular face.
- **Notification settings**: `notifications.done`, `.needs-input` and
  `.programs` turn off one kind of notification; `notifications.sound = false`
  asks the desktop to show them silently.
- `tabs.sticky-filter` (default off): the sidebar filter stays after you
  pick one of its tabs instead of clearing. `tabs.pane-count` hides the pane count of split tabs.
- This changelog.

### Changed

- **Settings are written with their full name**, one per line
  (`font.size = 12.0` in place of `size = 12.0` under `[font]`), so a line
  can be copied on its own. The Reference tab, Copy to My Settings, the
  color theme menu and the background switcher all write them this way, at
  the top of the file. Files with `[font]`-style sections keep working, and
  a setting pasted below a `[section]` (where TOML makes it part of that
  section) gets a warning that says to move it up.
- The title bar and sidebar buttons start with Go Back; the app icon reacts
  to the pointer and to its menu being open.
- More than one client can show the session at once: the window, plus any
  number of "mirrors" (the web client's browsers), which see and type into
  the same panes without taking the window's place. A second window still
  takes over from the first.
- New dependencies: Qt WebSockets (LGPL, part of Qt) and Project Nayuki's
  QR Code generator (MIT, two source files compiled into `matutectl`); and
  a fourth binary, `matute-web`.
- The protocol version is still 5: a daemon from 1.7 keeps its sessions
  through the update. Find, program links, the cursor shape and saved
  history need a 1.8 daemon; the find bar says so when the daemon is older.

### Fixed

- A selection made with Shift held over a program that uses the mouse
  (Claude Code, vim, htop) now goes away on the next plain click, instead
  of staying on screen next to the program's own selection.
- Selecting text in the settings window and releasing the button over the
  main window no longer shrinks the selection to a few characters.
- Restart Daemon on the incompatible-daemon card works with the Nix
  package, whose daemon runs under a wrapped name and was refused as "not
  matuted".
- Closing a held pane (its command ended, waiting for Enter) in a split tab
  no longer asks to confirm with an empty "running:" line.

## 1.7.2 (2026-12-15)

- The sidebar's filter menu opens under its button.

## 1.7.1 (2026-12-15)

- Builds with GCC 16 at `-O3` without warnings.

## 1.7.0 (2026-12-15)

### Added

- **Tabs come back after a restart**: the daemon keeps `session.json` (tab
  names, splits and their sizes, directories) and reopens the tabs when it
  had to start anew (`session.restore`).
- **Layouts window**: add, edit, duplicate, reorder and remove tab layouts
  on a diagram instead of writing them by hand; saving rewrites only the
  layout sections of `config.toml`.
- Layout panes can run a command in place of the shell (`exec = true`), stay
  open after it ends (`hold = true`), and take several command lines.
- Tab filter modes (`>working`, `>done`, `>input`, `>split`, …) with a menu
  button; Go Back and Next/Previous Tab follow the filter.
- A row of buttons in the title bar: New Tab, Go Back, Split Down, Split
  Right.
- A menu on split dividers (Reset, Reset All, three places); double-clicking
  a pane header zooms that pane.
- Background animations aurora, rain, mist, mandala and acid.
- `interface.shorten-home`.

### Changed

- A value Matute doesn't know (a removed animation or theme) is a warning,
  not an error: the rest of the file still applies.

## 1.6.0 (2026-12-14)

- **Color themes**: over sixty terminal color schemes in a menu with live
  preview (`colors.theme`).
- JetBrains Mono, Inter and the Nerd Font symbols are built in; braille,
  sextant and Powerline characters are drawn as shapes, so they join across
  cells.
- **Go Back**: return to the tab you were on before, as an action and a
  button.
- Up and Down move through the tab filter's matches.

## 1.5.0 (2026-12-13)

- A right-click menu on panes (Copy, Paste, Split, Zoom, Close).
- Ctrl+click opens URLs.
- Sticky tab bells (`tabs.bell`) and `terminal.copy-on-select`.
- Only a core set of keys is bound by default, so terminal programs keep
  theirs; everything else can be bound under `[keybindings]`.

## 1.4.0 (2026-12-11)

- Dropping files on a pane pastes their shell-quoted paths.
- XTWINOPS and mode 2048 size reports (1.3.0), for programs that map mouse
  positions to cells.
- Keypad `+`, `-` and `0` change the font size; a lone modifier key no
  longer leaves the scrolled-back view.

## 1.2.0 (2026-12-11)

- **Configurable key bindings** (`[keybindings]`), with pane zoom, tab and
  pane actions and a Keyboard Shortcuts card.
- The title bar shows a remote host (OSC 7 from ssh) and the pane's
  position in a split.
- Middle-click on a split button splits left or up; pane headers
  (`panes.headers`) replace the divider between stacked panes.
- Bindings work on non-Latin keyboard layouts.
- Builds outside Nix: an Arch PKGBUILD and download fallbacks for the pinned
  sources.

## 1.1.0 (2026-12-10)

- **Animated backgrounds** behind translucent terminals, with a switcher in
  the sidebar.
- A title bar with the menu, the focused pane's title and window buttons
  (`interface.titlebar`).
- A problems list in the settings window.

## 1.0.0 (2026-12-10)

- The first release: the daemon that keeps every shell running, the Qt
  window with tabs in a sidebar and split panes, agent status from Claude
  Code hooks and OSC 7501 with desktop notifications, tab layouts, the TOML
  settings with their checking editor, and `matutectl`.
