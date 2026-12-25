<p align="center"><img src="resources/icons/app-icon.png" alt="Matute icon" width="160"></p>

# Matute

https://github.com/user-attachments/assets/16dc2090-f9e5-4efc-b875-f395da589362

**An agentic terminal for Linux.** Matute is a fast, native terminal emulator
and multiplexer built around the way you actually work with coding agents
today: five Claude Code sessions in five tabs, and no idea which one is
waiting on you. Pair it with Claude Code and every tab comes alive: a ring
runs around its icon while the agent works, pulses amber the moment it needs
your input and turns green when it's done, and a live title tells you what
it's up to.
Look away and a desktop notification taps you on the shoulder; click it and
you land right on the pane that needs you. There is nothing to set up:
Claude Code, Codex and other agents tell the terminal what they are doing by
themselves. You stop babysitting terminals and start running agents in
parallel.

![Matute with a sidebar of tabs, each with its own colored icon: done tabs ringed in green, working ones with an arc running around the icon and one waiting on input ringed in amber; the open tab is split into Neovim, htop and a git log over a starry background](img/screenshot.png)

Under the hood it's a power-user terminal in its own right, free and open
source (GPLv3), made for Linux and Wayland. Every shell lives in a background
daemon, so closing the window loses nothing: reopen it and your tabs, splits
and focus are exactly where you left them. Vertical tabs in a sidebar you can
filter, rename and reorder; split panes in any direction; **layouts** that
open a tab already split with your editor, logs and tests running
(`"editor:60 / (shell | logs | tests)"`); a single TOML config with a built-in
editor that checks as you type, suggests fixes for typos and applies changes
live; find across a pane's whole history, and a command palette for
everything without a shortcut that keeps your last commands on top.
**Your own buttons** in the title bar run the things you do all day in one
click: `make test`, `git status`, your dev layout, any action. Rendering comes from [libghostty-vt](https://github.com/ghostty-org/ghostty),
sharp on HiDPI and fractional scaling, with the Kitty keyboard protocol, IME
and true color. `matutectl` lets scripts and your own tools drive it all
from the command line, and the built-in **web client** shows your panes on
your phone, so you can see which agent is waiting and answer it from the sofa.

![A tab split into three panes, each with its own header: lazygit, htop and a shell, over an animated background](img/splits.png)

## How it's built

- **`matuted`** — headless daemon. Owns every PTY, shell and terminal state
  (via [libghostty-vt](https://github.com/ghostty-org/ghostty)). Sessions
  survive the GUI closing, and the tabs themselves (names, splits,
  directories) come back after the daemon had to restart.
- **`matute`** — Qt 6 GUI that attaches to the daemon (starting it if
  needed), renders panes and sends input: a frameless window with vertical
  tabs in a sidebar and split panes. Closing it detaches; reopening it
  restores the tabs, splits and focus exactly.
- **`matutectl`** — CLI for humans and scripts.
- **`matute-web`** — serves the optional [web client](#web-client) on
  `127.0.0.1` and relays each browser to the daemon. The daemon starts it
  when `web.enabled` is on.

They talk over one Unix socket (`$XDG_RUNTIME_DIR/matute/matuted.sock`) with
length-prefixed JSON-RPC frames (screen updates to the GUI as compact binary
frames). Design: [`docs/architecture.md`](docs/architecture.md),
wire protocol: [`docs/protocol.md`](docs/protocol.md), web client:
[`docs/web.md`](docs/web.md). To find your way around
the code, start with [`CODEBASE_MAP.txt`](CODEBASE_MAP.txt).

## Status

Version 2.8.0 ([`CHANGELOG.md`](CHANGELOG.md) has what each version
brought):

1. ✅ Daemon core, `matutectl list` / `dump`, flake, `run.sh`, tests, lint, fuzzing
2. ✅ GUI with one interactive terminal: rendering (HiDPI, fractional
   scales, seamless box drawing), keyboard incl. Kitty protocol, IME, mouse
   reporting, selection across scrollback, clipboard and primary selection
3. ✅ Tabs, splits, reattach: frameless window with the sidebar (tab list,
   rename, reorder, context menu), split panes, close confirmations, main
   menu, About with license texts, connection cards (lost daemon, takeover,
   incompatible daemon with restart)
4. ✅ Agent status: what agents report by themselves (OSC 7501),
   `matutectl notify`, tab badges, the needs-input pane line, desktop
   notifications with click-to-raise
5. ✅ Animated backgrounds: OpenGL presets behind translucent terminals,
   one animation shared by every tab, quick switcher in the sidebar
6. ✅ Settings in TOML with a checking editor, key bindings, color themes,
   tab layouts and their editor, bundled fonts
7. ✅ Tabs and their history restored after a restart, find in history,
   links from programs (OSC 8), the command palette, a light interface
8. ✅ A title bar made of your own buttons (actions, layouts, shell
   commands, a second command on middle click) and their editor

## Install

Matute runs on Linux under Wayland, on x86_64 and aarch64.

### Any Linux with Nix

With [Nix](https://nixos.org/download/) and flakes enabled:

```
nix run github:Merkoba/Matute                 # try it without installing
nix profile install github:Merkoba/Matute     # install it for your user
```

### NixOS

Add the flake as an input and the package to your system (or home-manager)
packages:

```nix
# flake.nix
{
  inputs.matute.url = "github:Merkoba/Matute";

  outputs = { nixpkgs, matute, ... }: {
    nixosConfigurations.myhost = nixpkgs.lib.nixosSystem {
      modules = [
        ./configuration.nix
        ({ pkgs, ... }: {
          environment.systemPackages = [ matute.packages.${pkgs.stdenv.hostPlatform.system}.default ];
        })
      ];
    };
  };
}
```

There is also an overlay: add `matute.overlays.default` to `nixpkgs.overlays`
and use `pkgs.matute`. Matute's flake follows nixpkgs-unstable (it needs
Zig 0.17); setting `inputs.matute.inputs.nixpkgs.follows = "nixpkgs"` only
works if your nixpkgs is recent enough to have `zig_0_17`.

### Arch Linux

[`dist/arch/PKGBUILD`](dist/arch/PKGBUILD) builds `matute-git`, the latest
commit on `main` from GitHub (not your local checkout):

```
git clone https://github.com/Merkoba/Matute.git
cd Matute/dist/arch
makepkg -si
```

It fetches the pinned Zig 0.17, libghostty-vt and toml++ sources itself, so
you don't need Zig installed.

### Other distributions (from source)

You need:

- CMake 3.28+, Ninja (optional) and a C++23 compiler (GCC 14 or newer)
- Qt 6.8+ development files: Core, Network, Gui, Widgets, OpenGL,
  OpenGLWidgets, Svg, DBus, WebSockets, and the Qt Wayland platform plugin
- Zig **0.17.x** (it builds libghostty-vt). Distributions rarely ship this
  exact version: get it from [ziglang.org/download](https://ziglang.org/download/)
  and pass `-DZIG_EXECUTABLE=/path/to/zig` if it isn't on `PATH`

The build was only tested on NixOS and with the Arch PKGBUILD, so these
package lists are best guesses. Please open an issue if one is wrong:

```
# Fedora 41+
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel qt6-qtsvg-devel qt6-qtwebsockets-devel qt6-qtwayland
# Debian 13, Ubuntu 25.04+
sudo apt install cmake ninja-build g++ qt6-base-dev qt6-svg-dev qt6-websockets-dev qt6-wayland libgl-dev
```

Then:

```
git clone https://github.com/Merkoba/Matute.git
cd Matute
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DMATUTE_BUILD_TESTS=OFF -DMATUTE_WERROR=OFF
cmake --build build
sudo cmake --install build     # into /usr/local; -DCMAKE_INSTALL_PREFIX=... to change
```

The configure step downloads the pinned libghostty-vt 1.0.2 sources and the
QR Code generator 1.8.0 source (two files, for `matutectl web --qr`) into
`build/_deps` and checks their SHA256. It also downloads toml++ 3.5.1 if your
system doesn't have toml++ 3.5.1 or newer, since most distributions still
ship 3.4.0. Options for packagers:

- To build offline, point `MATUTE_GHOSTTY_SRC` and `MATUTE_GHOSTTY_DEPS` at
  the unpacked libghostty-vt tarballs, `MATUTE_QRCODEGEN_SRC` at the
  unpacked QR-Code-generator tarball, and add toml++'s `include/` to
  `CMAKE_INCLUDE_PATH`, as the PKGBUILD does.
- To package libghostty-vt separately, build it with `zig build --prefix`
  and pass that prefix as `-DMATUTE_GHOSTTY_PREFIX`. Matute then links its
  `lib/libghostty-vt.a` and needs neither Zig nor the tarballs. The Nix
  package does this, so only Matute's own code is rebuilt on an update.
- Pass `-DMATUTE_GHOSTTY_CPU=baseline` so the build doesn't use CPU features
  only the build machine has.
- `MATUTE_WERROR=OFF` keeps a newer compiler's new warnings from failing the
  build. Development builds leave it on.
- `MATUTE_BUILD_WEB=OFF` leaves out `matute-web`, the [web client](#web-client)'s
  server: no code that listens on a network port is built, Qt WebSockets isn't
  needed, and Web Access is hidden in the window and refused by `matutectl web`.

### What gets installed

The binaries `matute`, `matuted`, `matutectl` and `matute-web`, the desktop entry
`share/applications/com.merkoba.Matute.desktop`, the app icon in
`share/icons/hicolor` (PNGs from 16 to 512 px), and a systemd user unit in
`lib/systemd/user`. The GUI starts the daemon on demand, so the unit is
optional:

```
systemctl --user enable --now matuted.service
```

Stopping the daemon (or the unit) ends every terminal session.

No font packages are needed: JetBrains Mono (the default terminal font),
Inter (the interface font) and Symbols Nerd Font Mono (the icons that prompts
and TUI programs use) are built into `matute` and used by Matute only. If
your system already has one of them, the installed copy is used instead.

## Build and run (development)

Development needs only Nix with flakes. Everything else comes from the
flake's devShell: CMake, Ninja, Qt 6.12, Zig 0.17 (for libghostty-vt), GDB
and clang-tools. Pinned versions: **libghostty-vt 1.0.2** (release tag
`vt-1.0.2`, source and dependency tarballs from `release.files.ghostty.org`,
see `flake.nix`), which requires **Zig 0.17.x**.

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
./run.sh --build       build only (Debug, or Release with --release)
./run.sh --test [NAME] build and run the test suite; with NAME, only the
                       tests whose name matches it (e.g. vt_terminal)
./run.sh --screenshots render the offscreen UI screenshots into build/screenshots/
./run.sh --lint        run clang-tidy on sources changed since main
                       (plus files including a changed header)
./run.sh --lint-all    run clang-tidy over all our sources (a few minutes)
./run.sh --fuzz [SECS] build and run the fuzzers (default 60s each)
./run.sh --bench       build Release and run the screen update benchmark
```

`./check.sh` runs the full check in one go: the test suite and clang-tidy over
all sources (`--lint-all`), then prints which of them failed. Pass
`--fuzz [SECS]` to also run the fuzzers.

The first build takes a few minutes because it compiles libghostty-vt with
Zig; later builds are incremental.

### Using the GUI

| Keys | Action |
|------|--------|
| Ctrl+Shift+C / Ctrl+Shift+V | Copy / paste |
| Ctrl+Shift+T | New tab (in the focused pane's directory) |
| Ctrl+Shift+W | Close the focused pane (the last pane closes the tab; asks first if something runs) |
| Shift+PageUp / Shift+PageDown | Scroll history by a page |

Only this core set is bound by default so terminal programs and TUI editors keep
their keys (including `Ctrl+Shift+…`, `Ctrl+=`/`Ctrl+-`/`Ctrl+0` and
`Alt+1…9`). Every other action—find, the command palette, font size, tab
switching, splits, pane focus, divider resize, zoom, sidebar, fullscreen,
menu, settings—can be bound under `[keybindings]` (see
[Keyboard shortcuts](#keyboard-shortcuts) below); the Keyboard Shortcuts card
(the **Shortcuts** button of the Key Bindings window, or the command palette)
always shows the keys in use.

**Find** (command palette or `find` under `[keybindings]`) opens a small bar in the pane's top right corner.
It searches the pane's whole history as you type (letters match in either
case), highlights every match and scrolls to the one it is on, starting
with the last one on screen: Enter goes up to the previous match,
Shift+Enter (or the arrows) down to the next, and both wrap around. The bar
keeps up while the pane prints. Escape closes it.

**Go Back** (the arrow left of New Tab, or `go-back` under
`[keybindings]`) returns to the tab used before, and further back when
pressed again. Agents that want you come first: while one waits for input
or has finished in a tab you aren't looking at, the arrow turns amber and
Go Back goes there instead (the pane too, in a split tab): the ones that
need input before the finished ones, the longest-waiting first, each once.
After them it walks the tabs as usual. A filter hiding such a tab is
cleared; with `tabs.sticky-filter = true` Go Back stays among the tabs
shown.

**Peek**: rest the pointer on a tab in the sidebar and a card opens
beside it, pointing at the row, with the bottom of that tab's pane, live.
You can read what an agent is asking, or how a build is going, without
leaving the tab you are on. It shows the pane the tab's ring is about
(an agent waiting, working or done), else the tab's focused pane. Moving
down the list switches the card from tab to tab; click the card to go
there. It is off by default: turn it on with `tabs.peek = true`.

**Commands**: when the shell marks its prompts (see below), **Previous
Command** marks the last command you ran in the pane (its prompt line
lights up), and pressing it again goes to the one before, scrolling there
when it is out of view; **Next Command** goes the other way, and past the
last command the mark goes away. **Copy Command** and **Copy Command
Output** (also in the pane's right-click menu) copy what was typed for the
marked command, or everything it printed; with nothing marked, the last
command's. A short note in the pane's corner says what was copied, or that
there was nothing to act on. Typing drops the mark. All four are in the
command palette and can be bound (`previous-command`, `next-command`,
`copy-command`, `copy-command-output`). The marks are the OSC 133 sequences: fish sends
them by itself, bash and zsh need a few lines in their startup file:

```
# ~/.bashrc
PS1='\[\e]133;A\a\]'"$PS1"'\[\e]133;B\a\]'
PS0='\e]133;C\a'
PROMPT_COMMAND='printf "\e]133;D;%s\a" "$?"'"${PROMPT_COMMAND:+; $PROMPT_COMMAND}"

# ~/.zshrc
PS1=$'%{\e]133;A\a%}'"$PS1"$'%{\e]133;B\a%}'
preexec() { print -n '\e]133;C\a' }
precmd() { print -n "\e]133;D;$?\a" }
```

Inside a full-screen program, or an agent such as Claude Code, there are
no prompts to go to: these are for the shell's own history. The same goes
for history restored after a restart, which comes back as plain text:
only commands run since then can be marked.

The **command palette** (**Command Palette…** in
the main menu, or `command-palette` under `[keybindings]`) lists every action with its shortcut, your other tabs (`Go to Tab:
api`), your layouts (`New Tab: dev`) and the shell commands of your
buttons and custom shortcuts (`Run: git status`). Type a few letters of any of its
words, pick with Up and Down, run with Enter. It is the quick way to
everything that has no key by default. The commands you ran last lead the
list, the most recent first, so repeating one is the palette and Enter.

#### Your own buttons

The commands you run fifty times a day deserve a button. Every icon next to
the **Matute** menu is one you chose: run the tests, check `git status`, open
your dev layout, split a pane, all one click away in the pane you are
looking at, with no shortcut to remember and nothing to type.

![The Buttons window: the title bar's buttons listed on the left (Go Back, New Tab, make test, git status, Split Right, New Tab: dev), and the selected one's icon and shell command on the right](img/buttons.png)

A button is an icon and what a click runs:

- **a shell command**, typed into the focused pane and entered for you
  (`make test`), or left at the prompt for you to finish with
  `enter = false` (`git commit -m `);
- **a new tab from one of your layouts**: your whole dev setup, editor,
  logs and tests running, from one icon;
- **any Matute action**: everything you can bind a key to under
  `[keybindings]`, from Split Right to Zoom Pane to Settings;
- **a combo**: several of the above in a row, like a new subtab with
  `claude` started in it (see [Combos](#combos)).

Each button can carry **a second command on a middle click**, so one icon
does two related things: test and clean, split right and split left, push
and pull.

**Buttons…** in the main menu (or the command palette) sets all of this up
without touching a file: add, reorder and remove buttons, pick each icon
from the thousands in the icon picker, choose its command from a searchable
list or type a shell command, and say what the middle click does. Nothing in
the row is fixed: Go Back, New Tab, New Subtab and the two splits are
just the buttons Matute starts with, so you can move them, swap their icons
or drop the ones you never click. **Restore Defaults** brings them back, and
saving them takes the setting out of the file again, so you keep getting
Matute's default buttons if a later version changes them.

It is one setting in the file, if you prefer to write it (the settings
editor completes icon and action names, and the steps of a combo, as you type):

```toml
interface.buttons = [
    { icon = "cod-reply", action = "go-back" },
    { icon = "cod-add", action = "new-tab" },
    { icon = "cod-list_selection", action = "command-palette" },
    { icon = "cod-split_vertical", action = "split-down", middle = { action = "split-up" } },
    { icon = "cod-split_horizontal", action = "split-right", middle = { action = "split-left" } },
    { icon = "fa-play", run = "make test", middle = { run = "make clean" } },
    { icon = "fa-git", run = "git commit -m ", enter = false },
    { icon = "md-rocket", layout = "dev" },
    { icon = "md-robot", combo = "new-subtab => run claude" },
]
```

The details:

- Listing buttons replaces the default ones, so keep the lines of those you
  still want. The row shows them in the file's order, up to 12.
- `icon` takes any `[tabs.symbols]` value: a Nerd Font name, a code point,
  or a letter.
- `action` takes the names under `[keybindings]`; `layout` the name of one
  of your `[layouts.<name>]`.
- `middle = { ... }` is written like the button itself: `action`, `layout`,
  or `run` with an optional `enter`.
- A button's tooltip says what it runs (with the action's shortcut, and its
  middle click), and its shell command is in the command palette too
  (`Run: make test`), where the commands you ran last come first.
- A few actions' buttons do a little more: `go-back` dims when there is no
  tab to go back to and turns amber when an agent is waiting for you, and
  `new-tab` offers your layouts.

The title bar shows the focused pane's title, its full directory (`host:/path`
inside ssh when the remote shell reports it), its position when the tab is
split (`2/3`, `2/3 · zoomed` while zoomed) and its agent status.

Mouse: drag the title bar to move the window (double-click maximizes; the
**Matute** button on its left opens the menu, the icons next to it are Go
Back, New Tab, New Subtab, Split Down and Split Right unless you chose other buttons, the buttons on its right
minimize, maximize and close), the window edges to resize it, the sidebar's edge or
a split divider to resize those (double-clicking the sidebar's edge restores
its default width; double-clicking a split divider evens that split out again,
or restores the layout's sizes for a tab opened from a layout whose panes
there haven't changed; right-clicking a divider, or the header of the pane below a
stacked one, opens a menu with Reset, Reset All (every split of the tab) and
three places for it (Left, Half, Right, or Top, Half, Bottom between stacked
panes; Left and Top leave that side a quarter); double-clicking a
pane's header zooms that pane, and again to show the split). In the tab list: click switches, double-click renames
(empty = automatic name), drag reorders, the ✕ closes (asking only if something is
running, or always with `tabs.confirm-close = true`),
middle-click closes (asking only if something is running), right-click opens
a menu (its **Color** submenu gives the tab, or every selected tab, one of
eight colors, or Automatic), and double-clicking the empty space below the tabs opens a new one
(a list too long to fit still scrolls to a strip of empty space at its end;
the two thin arrows that then show under it go to its top and its bottom).
Shift+click selects a range of tabs and Ctrl+click adds or removes one; the ✕
on a selected tab, or Delete, closes the whole selection after one
confirmation (Escape clears it). The
field above the list filters the tabs by name, title or directory: Up and Down
highlight a tab, Enter jumps to the highlighted one (the first match until
you move it) and Escape clears it. Clicking a tab or pressing Enter clears
the filter; with `tabs.sticky-filter = true` it stays until you clear it.


A tab can have **subtabs**: more tabs under it, for the other things that
belong to the same job (the agent in the tab, its tests and a log in two
subtabs) without a row each in the sidebar. **New Subtab** in a tab's menu
(or `new-subtab` under `[keybindings]`, or the command palette) opens one
under the active tab; a pane's menu has **Move to New Subtab** for a pane of
a split. The sidebar shows a tab's subtabs indented under it, beside a thin line in
the tab's color. The chevron
that shows on the tab's row under the pointer (or **Collapse Group** / **Expand Group** in the menu, or
`toggle-group` under `[keybindings]`) folds the group into that one row and
back; it stays the way you leave it, also after a restart, and opens by
itself only when a tab joins it. A collapsed group's row
shows how many subtabs it holds (`+2`) and the most urgent agent
state of all of them. A click on it goes to the tab of the group that is
asking for you (an agent waiting or done, else an unread bell), or else
back to the one you used last, and leaves the group collapsed. With
`tabs.auto-collapse = true` the sidebar folds the groups itself instead:
only the group you are in shows its subtabs. Subtabs wear their tab's color unless given their own.
Previous Tab and Next Tab step through the rows the sidebar shows: a
subtab in sight is a stop like any tab, and a collapsed group is a single
stop that opens on the tab you used last. Go to Tab 1–8 count the tabs that
aren't subtabs; `previous-subtab` and `next-subtab` step through the tab
and its subtabs, also while the group is collapsed.
Dragging moves a subtab within its group and a tab together with its
subtabs; **Move Out of Group** makes a subtab a tab again, **Make Subtab
Of** puts a tab (with its subtabs) under another, and **Promote to Parent**
makes a subtab the tab of its group: the two trade places, and it takes the
old tab's color and icon if it has none of its own. Closing a tab that has
subtabs always asks first, whatever `tabs.confirm-close` says and even
when nothing is running: **Close This** closes the tab alone and its first
subtab takes its place, **Close Subtabs** closes its subtabs and keeps the
tab, and **Close Group** closes it with its subtabs. **Close All Subtabs**
(`close-all-subtabs`, in the palette or on a key you bind) closes the
subtabs of every group at once, and always asks too. A filter lists
subtabs like any other tab.

The tab you are on never drops out of the list under you: if it stops matching (opening a `>done` tab acknowledges it), it
stays until you go to another tab. A filter that
starts with `>` picks tabs by what is going on in them instead: `>working`
(an agent is working, the running ring), `>done` (an agent finished, the green ring),
`>input` (an agent waits for you), `>tasks` (any of those three), `>idle`
(an agent with nothing to do), `>agents` (any agent at all), `>split` (more
than one pane), `>groups` (tabs with subtabs, and those subtabs), `>remote` (a pane on another machine) and `>bell` (an unread
bell). The first letters
are enough (`>w`), more words narrow it further (`>tasks api`), and the list
keeps up as agents start and finish. The button to the right of the field opens a
menu of these filters (Working, Done, Needs Input, …, and Clear Filter). Clicking a pane focuses it; right-clicking opens a pane menu (Copy, Paste, Find,
Copy Command, Copy Command Output, Split, Zoom, Close; hold Shift over mouse-tracking apps), and Ctrl+clicking a
URL opens it in your browser. The same goes for links a program attaches to
its text (OSC 8, as `ls --hyperlink` and many tools do): holding Ctrl over
one underlines it and shows where it leads, since its text doesn't say.
Matute follows `http`, `https`, `mailto` and local `file` links only. Scrolling back into history shows a thin
scrollbar on the pane's right edge; move the pointer to it and it gets wider: drag it, or click above or below it to
jump there (hold Shift to select text under it instead). `terminal.scrollbar = "always"` gives it a strip of its own
next to the text, always visible, and `"off"` removes it. While you are scrolled back, a ↓ Bottom button in the
pane's lower right corner returns to the live output (`terminal.jump-to-bottom = false` hides it). In a split tab every pane has a
slim header with its title and a ✕ that closes that pane. Dragging a header
moves the pane: onto another pane's edge it takes that half, onto its middle
the two trade places, onto another tab's row in the sidebar it joins that
tab, and onto the empty space below the rows it becomes a tab of its own.
What would happen is highlighted while you drag, and Escape (or a right
click) calls it off. The program in the pane keeps running throughout. The
divider between stacked panes is dragged by the top edge of the header
below it, where the pointer turns into the resize arrows
(`panes.headers = false` hides the headers, and stacked panes then get a
divider line to drag instead; panes can't be moved by the mouse without
them).
Dropping files onto a pane pastes their paths (quoted for the shell, like
Konsole), so dropping an image into Claude Code attaches it; dropped text
pastes as is. Set `terminal.copy-on-select = true` to copy mouse
selections straight to the clipboard as well as the primary selection.

Closing the window detaches: every shell keeps running in the daemon and the
next `matute` shows the same tabs and splits. To end everything, use
**Quit and Kill All Sessions…** in the main menu.

<p align="center"><img src="img/menu.png" alt="The main menu" width="305"></p>

If an older daemon is still running after an update (a different protocol
version), the window says so and offers to restart it (its sessions end).

**Tabs come back after a restart.** The daemon keeps a small file
(`~/.local/state/matute/session.json`) up to date with your tabs: their
order and names, the splits and their sizes, and each pane's directory.
When it has to start anew (after a reboot, a crash, Quit and Kill All
Sessions, or that restart after an update) the first window gets the same
tabs back, with fresh shells in the same directories. What was running in
them is not kept; an exec pane of a layout runs its
command again. Tabs you closed yourself stay closed. Set
`session.restore = false` to turn this off.

**So does their history.** Each pane's last 2000 lines of text are saved
with the tabs (in `~/.local/state/matute/scrollback/`, readable only by
you) and shown again above the new shell, colors included. Below them
Matute prints one line in reverse video:

```
 Restored history, saved Dec 16, 14:02. Nothing above this line is running.
```

Everything above that line is a record of the earlier session, not live
output: the programs are gone and their prompts don't take input. Your new
shell starts below it, and only the latest restore's line is shown: the
ones from earlier restarts are dropped. A pane that was showing a full-screen program (an
editor, `htop`) keeps the history from before that program started. Since
terminal text can contain anything you typed or printed, you can turn this
off, which also deletes what was saved:

```toml
session.restore-scrollback = false
```

### Settings

Settings live in `~/.config/matute/config.toml` (TOML), and the file holds
only what you change; everything else keeps its default, including defaults
that improve in later versions. **Settings…** in the main menu
opens a window with two tabs:

- **My Settings**: your file as text. It is checked as you type: problems
  are underlined, **Problems (N)** in the bottom bar lists them (the list
  also opens when Save is refused), and a misspelled setting or
  table gets a suggestion (`font.szie` → “Did you mean font.size?”) that one click (or
  Ctrl+.) applies. Ctrl+/ comments or uncomments the selected lines, and
  the line keys work as in VS Code: Ctrl+Shift+K deletes the lines,
  Alt+Up/Down moves them, Alt+Shift+Up/Down copies them up or down, and
  with nothing selected Ctrl+C copies the whole line, Ctrl+X or Shift+Delete
  cut it (pasting puts it above the cursor's line). Ctrl+F finds text in whichever tab is shown (Enter or F3 for the next
  match, Shift+Enter or Shift+F3 for the previous one, Escape to close). Ctrl+S saves and applies at once. A file with errors
  (bad syntax, wrong types, values out of range) can't be saved; with
  warnings (unknown settings) the first Save explains and the second saves
  anyway.
- **Reference**: every setting with its documentation and default, generated
  by Matute itself, so it always matches the version you run. Put the cursor
  on a setting and press **Copy to My Settings** (Ctrl+Enter) to add it to
  your file.

Each setting is one line with its full name, so a line can be copied from
the reference, this README or someone else's file as it is:

```toml
font.size = 12.0
cursor.blink = false
colors.theme = "nord"
```

Keep these lines above the first `[section]` of the file (`[keybindings]`
and `[layouts.<name>]` are sections): below a section header TOML reads a
line as part of that section, and Matute warns that it is ignored. Grouping
settings under a header of their own (`[font]`, then `size = 12.0`) is the
same thing in TOML and works too.

![The settings window: a misspelled setting and a bad color underlined, and a Nerd Font name being completed with its icons](img/settings.png)

To change the terminal colors, pick a built-in theme from **Color Theme…** in
the main menu (pointing at a theme previews it in your terminals; the one
you choose is saved to your file), or set it yourself:

```toml
colors.theme = "tokyo-night"
```

There are over sixty, grouped in the menu:

- **Matute**: the default.
- **Soft Dark**: `catppuccin-frappe`, `catppuccin-macchiato`,
  `catppuccin-mocha`, `everforest-dark`, `gruvbox-dark`, `kanagawa`, `nord`,
  `palenight`, `rose-pine`, `rose-pine-moon`, `tokyo-night-storm`, `zenburn`.
- **Vivid Dark**: `ayu-dark`, `ayu-mirage`, `dracula`, `github-dark`,
  `monokai`, `night-owl`, `one-dark`, `solarized-dark`, `tokyo-night`,
  `tomorrow-night`.
- **Light**: `ayu-light`, `catppuccin-latte`, `everforest-light`,
  `github-light`, `gruvbox-light`, `one-light`, `rose-pine-dawn`,
  `solarized-light`, `tokyo-night-day`, `tomorrow`.
- **Colors** (Matute's own, one dark theme per hue): `ruby`, `ember`,
  `cocoa`, `honey`, `olive`, `forest`, `lagoon`, `ocean`, `indigo`,
  `amethyst`, `orchid`, `slate`, `graphite`.
- **Pastel** (Matute's own, one light theme per hue): `blush`, `peach`,
  `lemon`, `mint`, `aqua`, `sky`, `lavender`, `lilac`, `paper`, `chalk`.
- **Retro**: `phosphor-amber`, `phosphor-green`, `linux-console`, `tango`,
  `tango-light`, `xterm`.
- **High Contrast**: `high-contrast-dark`, `high-contrast-light`.

Any other `colors` setting you give (`colors.background`,
`colors.foreground`, `colors.cursor`, `colors.selection`, `colors.palette`)
wins over the theme's, so
you can start from a theme and tweak it. The sidebar and menus have their
own colors, dark by default. For a light interface (title bar, sidebar,
menus, dialogs, the settings and layouts windows), set:

```toml
interface.theme = "light"   # dark (default), light, auto (follow the desktop)
```

It takes effect the next time the window opens. The terminals keep their
own colors, so pick a light color theme to go with it.

To make the whole interface bigger (sidebar, menus, dialogs), set a zoom:

```toml
interface.scale = 1.25
```

It takes effect the next time the window opens (closing the window keeps
your sessions running); terminal text keeps its `font.size`.

To drop the title bar (the menu button and the same buttons then sit in a
row at the top of the sidebar, whose empty part also moves the window; the
"Matute" label hides when the sidebar is too narrow for the whole row),
turn it off:

```toml
interface.titlebar = false
```

Directories inside your home directory show with a `~` (as in `~/code`) in
the sidebar, the title bar and pane headers; the home directory itself is
always shown in full. To show every directory as its full path:

```toml
interface.shorten-home = false
```

The terminal's font and cursor:

```toml
font.family = "JetBrains Mono"
font.size = 11.0
font.line-height = 1.0   # 1.2 adds a fifth more space between lines
font.bold = true         # false draws bold text in the regular weight
font.italic = true       # false draws italic text upright

cursor.shape = "block"     # block (default), bar, underline; programs can pick their own
cursor.blink = true
```

The scrollbar of a pane's history:

```toml
terminal.scrollbar = "overlay"   # overlay (default): over the right edge, shown while scrolling or under the pointer
                                 # always: always visible, in its own strip next to the text
                                 # off: no scrollbar
terminal.jump-to-bottom = true   # a Bottom button while scrolled back in history
```

Desktop notifications can be narrowed down to the kinds you want:

```toml
notifications.desktop = true       # false turns all of them off
notifications.done = true          # an agent finished in a pane you can't see
notifications.needs-input = true   # an agent waits for you
notifications.programs = true      # notifications other programs send (OSC 9 and 777)
notifications.sound = true         # false asks the desktop to show them silently
```

To control how terminal bells (and background OSC 9/777 notifications) show up
on tabs in the sidebar, set `tabs.bell`. `"sticky"`, the default, flashes the
row and marks inactive tabs until you switch to them: a still amber ring
around the icon, or a bell icon with `tabs.icons = false`. `"flash"` only
flashes briefly, and `"off"` ignores terminal bells:

```toml
tabs.bell = "sticky"   # sticky (default), flash, off
```

Picking a tab from the sidebar filter (a click or Enter) clears the filter.
To keep it until you clear it yourself (so `>working` keeps showing the
working tabs as you go through them):

```toml
tabs.sticky-filter = true
```

A split tab shows its number of panes next to its name in the sidebar. To
hide it:

```toml
tabs.pane-count = false
```

A tab's subtabs stay shown or collapsed the way you left them with the
chevron on its row. To have the sidebar do it by itself, showing only the
subtabs of the group you are in (the list then changes as you move between
tabs):

```toml
tabs.auto-collapse = true
```

To peek at a tab by resting the pointer on it (see
[Using the GUI](#using-the-gui)), and to pick the card's size (`small`,
`medium`, the default, or `large`):

```toml
tabs.peek = true
tabs.peek-size = "large"
```

Each tab has a small colored icon in front of its name, to find it at a
glance. The icon comes from the tab's own name, or from the last part of its
directory while the name is automatic. A word it recognizes gets a symbol;
any other name gets its first letter. While a tab with an automatic name
runs a program it recognizes (ssh, nvim, htop, weechat, claude, …), that
program's symbol shows instead, and the directory's comes back at the
prompt. The color is picked from the name or directory (so a tab keeps its
color whatever runs in it), unless you choose one with right-click → Color,
a layout's `color` or `[tabs.colors]` (below). Right-click → Icon… picks a
tab's own icon from the bundled symbols (search by name, or type a letter);
it stays whatever the tab is called or runs, until you choose Automatic. To
hide the icons:

```toml
tabs.icons = false
```

<p align="center"><img src="img/tab-icons.png" alt="Tabs in the sidebar, each with a colored icon from its name: nixos, music, a server, a rocket, a lightbulb, a piano, a fire, a python; most are ringed by their agent's state" width="280"></p>

The words with a symbol: systems (nix, arch, debian, fedora, ubuntu, linux,
systemd), servers and clouds (ssh, server, remote, tailscale, vpn, network,
router, raspberry, docker, podman, kubernetes, terraform, ansible, aws,
gcloud, azure, cloud, nginx, caddy, qemu, vagrant), tools (git, lazygit,
github, vim, nvim, neovim, emacs, nano, tmux, zellij, the shells, scripts,
bin, yazi, ranger, lf, make, cmake, build, htop, btop, top, monitor, logs,
tests, the databases), AI (claude, codex, gemini, ollama, llm, openai,
agents), languages (python, rust, cargo, node, npm, javascript, typescript,
deno, bun, golang, java, kotlin, ruby, rails, php, lua, zig, haskell, elixir,
swift, dart, flutter, react, vue, svelte, cpp), chat and mail (weechat, irc,
irssi, chat, matrix, signal, discord, slack, telegram, mail, aerc, mutt,
neomutt, rss, newsboat), places (code, src, projects, config, dotfiles,
desktop, downloads, documents, docs, notes, todo, work, web, blog, wiki, tmp,
cache, backups, dropbox, sync, nextcloud, keys, secrets, gpg, finance,
money, recipes, and your home directory) and media (music, cmus, ncmpcpp,
spotify, podcasts, mpv, youtube, videos, movies, pictures, photos, books,
games). A word matches anywhere in a name ("my-nix-box"), whatever its case.

Give your own names their symbols under `[tabs.symbols]`, by a word or by a
whole name. They win over the built-in ones. A value is any glyph of the
bundled Symbols Nerd Font by its name on the
[Nerd Fonts cheat sheet](https://www.nerdfonts.com/cheat-sheet) (with or
without `nf-`; a bare name like `rocket` takes the first icon set that has
it), a code point, the glyph itself pasted in, or a letter:

```toml
[tabs.symbols]
jabo = "md-rocket"
hoff = "U+F0E7"
"real enough records" = "md-album"
gsick = "G"
```

In the settings editor, typing a value there lists the matching names with
their icons (Ctrl+Space shows the list before you type): Up and Down pick,
Enter or Tab inserts. A name that isn't in the font is underlined with a
suggestion and ignored.
If a later font update drops a glyph, the tab simply shows its letter.

Colors work the same way under `[tabs.colors]`: by a word or a whole name,
one of red, orange, yellow, green, teal, blue, purple or pink. A color set
on the tab itself (right-click → Color, a layout's `color`) still wins:

```toml
[tabs.colors]
jabo = "pink"
nix = "blue"
"real enough records" = "purple"
```

#### Keyboard shortcuts

**Key Bindings…** in the main menu (or the command palette, or the Edit
button of the Keyboard Shortcuts card) does all of this without writing
it by hand: pick an action, click Add Key and press the keys (or tap a
modifier twice, or middle-drag on the field for a gesture); a key another action had moves over, and keys the
terminal needs are refused. **New Shortcut** there makes a key of your
own that types a shell command into the focused pane or opens a new tab
with one of your layouts.

Every shortcut can be changed, removed or doubled up under `[keybindings]`;
the Reference tab lists every action with its default key:

```toml
[keybindings]
rename-tab = "f2"                         # a single key
split-left = ["ctrl+alt+left", "alt+h"]   # several keys
close-pane = ""                           # no key (also [])
command-palette = "ctrl ctrl"             # tap Ctrl twice
scroll-to-top = "middle up"               # middle-drag up
```

Keys are modifiers (`ctrl`, `alt`, `shift`, `super`) and one key joined with
`+`: letters, digits, `f1`…`f24`, punctuation as itself (`ctrl+=`,
`ctrl+shift+?`), and `left`, `right`, `up`, `down`, `home`, `end`,
`pageup`, `pagedown`, `insert`, `delete`, `backspace`, `tab`, `enter`,
`escape`, `space`. They apply as soon as you save. The settings window
refuses keys that would stop you typing (`shift+a`, a bare `enter`) and a
key that another action already has; free it there first (`new-tab = ""`),
or swap the two. Bindings also work on non-Latin layouts: Ctrl+Shift+T is
the key where T sits on a US keyboard.

A modifier written twice with a space (`"ctrl ctrl"`, `"shift shift"`,
`"alt alt"`, `"super super"`) is a double tap: press and release it twice
quickly with nothing else in between. Holding it, using it in a chord
(Ctrl+C Ctrl+C) or clicking in between doesn't count, and only the second
tap of a run fires, so tapping on (like Sticky Keys' five Shifts) does
nothing more. None are bound by default. Shift Shift is the easiest to set
off by accident, and your desktop may take Super taps for itself.

`"middle"` and a direction is a **mouse gesture** in the terminal: hold the
middle button, move one way (`middle up`, `middle down`, `middle left`,
`middle right`) or one way and back (`middle up-down`, `middle down-up`,
`middle left-right`, `middle right-left`), and let go. None are bound by
default, and until one is the middle button only pastes, as before. With
gestures bound a middle click that doesn't move still pastes (on release),
and a drag that is no gesture does nothing. Over a program that uses the
mouse (vim, tmux, htop) the middle button is the program's; hold Shift to
make a gesture there.

Your own shortcuts go in the same section, as `custom`: each has `keys`
(one or a list, as above) and one of `run` (typed into the focused pane,
then Enter unless `enter = false`), `layout` (a new tab with that
layout; the settings editor completes your layouts' names there) or
`combo` (several commands in a row, see [Combos](#combos)). A key
still runs one thing only:

```toml
[keybindings]
custom = [
    { keys = "ctrl+alt+g", run = "git status" },
    { keys = "ctrl+alt+e", run = "nano ", enter = false },
    { keys = ["ctrl+alt+d", "shift shift"], layout = "dev" },
    { keys = "ctrl+alt+c", combo = "new-subtab => run claude" },
]
```

#### Combos

A combo is several commands run in order by one button or one key: open a
subtab and start a program in it, split and run the tests on the right,
open a layout and go back to the pane you were in. Write it as `combo`
where `action`, `layout` or `run` would go, with `=>` between the steps
(or pick **A combo** in the Buttons and Key Bindings windows):

```toml
interface.buttons = [
    { icon = "md-robot", combo = "new-subtab => run claude" },
    { icon = "fa-play", combo = "split-right => run make test => focus-left" },
]

[keybindings]
custom = [
    { keys = "f9", combo = "layout dev => wait 500ms => run make" },
]
```

A step is one of:

- an action's name, as under `[keybindings]`: `new-subtab`, `split-right`,
  `focus-left`, `toggle-zoom`…;
- `layout dev`: a new tab with that layout;
- `run claude`: the command typed into the focused pane, then Enter;
- `type git commit -m `: the same without Enter, left at the prompt;
- `wait 500ms` or `wait 2s`: a pause, 10 seconds at most.

Each step starts once the one before it has taken effect, so `run` after
`new-subtab` types into the new subtab, with no delay to tune. A new
pane's shell reads what was typed as soon as it is up; `wait` is only for
the odd program that must be running before the next step types into it.
A combo has up to 16 steps, `new-tab` in one opens a plain tab (no layout
picker), and starting a combo while another runs drops the rest of the
first. One that can't run (an unknown action or layout, a step that isn't
one of the above) is a warning in the settings editor and is left out.
The command palette lists your combos as `Combo: …` rows. Both the combo
field of the Buttons and Key Bindings windows and the settings editor
complete a step as you type it: the keywords, the action names and, after
`layout `, your layouts. The list opens by itself after `=>` (Ctrl+Space
asks for it anywhere); Up and Down pick, Enter or Tab inserts.

#### Animated background

An animated background can run behind every tab, seen through the
terminals. Pick one with the switcher at the bottom of the sidebar: the
arrows step through the animations, the name opens a list (with Off and
Random). Random shows one and fades to another every few minutes; the
`next-background` action (in the command palette, or bound to a key
under `[keybindings]`) skips to another one. It is saved to your settings
like any other value:

```toml
background.animation = "drift"       # off (default), random, plasma, drift, ink, stars, kaleido,
                                     # horizon, aurora, rain, mist, mandala, acid, waves, cells,
                                     # hex, silk, tunnel, lava
background.opacity = 0.7             # the terminals' background over it: lower shows more
background.speed = 1.0
background.brightness = 0.7
background.hue = 0                   # degrees around the color wheel: 180 gives the opposite colors
background.saturation = 1.0          # 0 is black and white, above 1 more vivid
background.pause-unfocused = false   # true holds it still while the window isn't focused
background.rotate-minutes = 10       # with "random": minutes before it fades to another (0: never)
background.rotate-set = []           # with "random": the ones to pick from, like ["drift", "mist"]
                                     # (empty: all of them)
```

A tab can have a background of its own: right-click it in the sidebar and
pick one under **Background** (Default goes back to your setting; Off
gives one plain tab among animated ones). It shows while that tab is
open, its subtabs share it unless they pick their own, and it is kept
with the session. The switcher then reads `Tab · Mist`; its arrows still
change your setting, which the other tabs show.

Backgrounds can also follow names, like `[tabs.colors]` above: under
`[tabs.backgrounds]`, a word or a whole name of a tab (or the last part of
its directory, while its name is automatic) gets that background, so
`cd` into a project brings its own. Any `background.animation` value
works, `off` and `random` included. A background picked for the tab itself
(right-click, or a layout's `background`) wins, and a subtab without one of
its own shows its parent's:

```toml
[tabs.backgrounds]
matute = "kaleido"
logs = "off"
```

It is drawn with OpenGL and stops while the window is minimized.
Colored cell backgrounds (status bars, selections) stay opaque.

#### Layouts

A layout opens a tab already split, with programs running. Describe the
split as a `shape`: `|` puts panes side by side, `/` stacks them,
parentheses group, and `:N` gives a pane or group N percent of its group
(the others share the rest). Name the panes you want to configure; `_` is
a plain shell. Mixing `|` and `/` in one group needs parentheses, so
there's no precedence to remember.

```toml
[layouts.dev]
shape = "editor:60 / (shell | logs | tests | monitor)"   # editor on top, four panes below
cwd = "~/code/app"      # where panes start (default: the current tab's directory)
name = "app"            # tab name (optional)
color = "teal"          # tab color (optional): red, orange, yellow, green, teal, blue, purple, pink
icon = "md-rocket"      # tab icon (optional): any [tabs.symbols] value
background = "ink"      # tab background (optional): any background.animation value
focus = "editor"        # pane with the cursor (default: the first)
subtabs = ["notes", "servers"]   # other layouts opened as this tab's subtabs (optional)

[layouts.dev.panes]
editor = { command = "nvim ." }                    # typed into the pane's shell
logs = { command = "tail -f dev.log", cwd = "log" } # relative to the layout's cwd
tests = { command = ["source .venv/bin/activate", "make test"] } # typed one after the other
monitor = { command = "htop", exec = true }        # runs instead of the shell
```

A `command` is typed into the pane's shell, so you are back at a prompt
when it ends; a list types several lines in order (a program started by one
line receives the lines after it). With `exec = true` the command runs in
place of the shell (`$SHELL -c`), and the pane closes when it ends. Add
`hold = true` to keep such a pane open afterwards, showing the command's
last output and exit status until you press Enter: handy when a command
fails right away.

`subtabs` names other layouts to open with this one, as
[subtabs](#using-the-gui) of its tab, in that order: one click gives you the tab
and everything that belongs with it, and the tab itself stays the active
one. Each subtab opens as its layout says (shape, name, color, icon,
background, commands), in the same directory as the tab unless it has a `cwd` of its
own (a relative one goes under the tab's). It goes one level deep: the subtabs those layouts name themselves are
not opened. A name that isn't a layout is ignored with a warning.

With layouts defined, the **New Tab** button opens a picker: **Single
Pane** first, then your layouts by last use, with your last choice
highlighted so Enter repeats it. Ctrl+Shift+T always opens a single pane.
`matutectl new-tab --layout dev` opens one from the command line. Mistakes
in a layout (an unclosed parenthesis, a pane named twice, sizes over 100%)
are underlined in the settings editor like any other setting.

You don't have to write layouts by hand: **Layouts…** in the main menu (or
**Edit Layouts…** at the bottom of the New Tab picker) opens a window that
adds, edits, duplicates, reorders and removes them, and sets each one's
subtabs (type the names, or pick them with **Add Subtab**; renaming or
removing a layout follows through to the layouts that open it). And a tab you have
already arranged can become one: **Save Tab as Layout…** in the command
palette opens that window with a new layout made from the tab you are on,
with its splits and their sizes, its name, color, icon and background, and
each pane's directory. Give the panes their commands, name it, and Save; until then
nothing is written.

![The Layouts window: the layouts on the left, the selected one's shape as a diagram, and its selected pane's options](img/layouts.png)

Pick a layout on the left; on the right are its name, the tab's name, icon
(the square before the name opens the icon picker), color and
background, its directory, and its shape as a diagram. Click a pane to select it, then
**Split Right**, **Split Down** or **Remove Pane**; drag the gap between
two panes to resize them (double-click it to even them out). The shape's
text sits under the diagram and works both ways, so you can still type or
paste one. Below it are the selected pane's name, command (one per line),
directory, and whether the command runs in place of the shell, the pane
stays when it ends, and the pane gets the focus. **Save** (Ctrl+S) writes
only the layouts into `config.toml`: your other settings, and the text and
comments of layouts you didn't change, stay as they are. A layout you did
change is written anew, so comments inside its own section are lost.

You can also edit the file with any editor: Matute notices the change and
applies it. A file with errors is not applied (Matute keeps the previous
settings, or the defaults at startup) and a banner says why. A name Matute
doesn't know (an animation or theme that no longer exists, a misspelled key)
is only a warning: that one setting is ignored and the rest applies. Most settings
apply at once; `terminal.shell` and `terminal.scrollback-lines` apply to
new panes. From the command line:

```
matutectl config check     # check the file (compiler-style messages; exit 1 on errors)
matutectl config default   # print the reference
matutectl config path      # where the file is
```

Try the daemon without the GUI:

```
./run.sh --ctl new-tab                         # tab 2 pane 1
./run.sh --ctl new-tab --layout dev            # a tab from [layouts.dev]
./run.sh --ctl new-tab --subtab-of 2           # a subtab of tab 2
./run.sh --ctl send-text 1 'ls -la\n'
./run.sh --ctl dump 1
./run.sh --ctl list
MATUTE_PANE_ID=1 ./run.sh --ctl notify --state needs_input --agent claude   # badge on pane 1
./run.sh --ctl shutdown                        # kill all dev sessions
```

### Dev instance, logs and debugging

- `run.sh` sets `MATUTE_RUNTIME_DIR=$XDG_RUNTIME_DIR/matute-dev`, so the dev
  socket and lock live apart from an installed Matute.
- The detached dev daemon logs to `build/matuted.log` (`MATUTE_LOG_FILE`).
- The dev daemon saves its tabs to `build/state/session.json`
  (`MATUTE_STATE_DIR`), never to your real `~/.local/state/matute`.
- The dev GUI keeps its settings (window size, sidebar width and visibility,
  and `config.toml`) in `build/config/` (`MATUTE_CONFIG_DIR`), never in your
  real `~/.config/Merkoba/Matute.conf` or `~/.config/matute/config.toml`.
  To try your real settings in a dev run: `MATUTE_CONFIG_DIR=~/.config ./run.sh`.
  `./run.sh --daemon` logs to the terminal instead.
- Debug builds log verbosely. Filter with `MATUTE_LOG`, a comma-separated
  list of categories: `matute.daemon`, `matute.ipc`, `matute.ui`,
  `matute.agent`, `matute.pty`; `all` or `none` also work. Example:
  `MATUTE_LOG=matute.ipc ./run.sh --daemon`.
- Sanitizers are on in Debug builds; turn them off (e.g. for profiling) with
  `cmake -B build/debug -DMATUTE_SANITIZE=OFF`.
- After a rebuild, `./run.sh` warns if the dev daemon still runs the old
  binary; `./run.sh --fresh` restarts it (ending the dev sessions).
- `MATUTE_TEST_OLD_DAEMON=<path to an older matuted> ./run.sh --test` also
  runs the test that restarts a real incompatible daemon.

### Nix

```
nix build              # package output in result/ (Release, wrapped so Qt finds its plugins)
nix build .#libghostty-vt   # only libghostty-vt (its own derivation, reused until its inputs change)
nix run .              # start the GUI from the package build
nix run .#dev          # same as ./run.sh (run it from the repository root)
nix develop            # shell with every build dependency
```

## Web client

A page that shows your panes and lets you type into them, for checking on
things from a phone or another computer: which agent is waiting, is the
build done, stop that job. Off by default.

**Web Access…** in the main menu has the switch: **Turn On** starts the page,
**Put on Tailscale** gives it an address your other devices can open, and the
card then shows that address as a code for a phone's camera, with the token
and a Copy Link button. **Turn Off** stops the page and takes it off
Tailscale again.

The same from a terminal:

```
$ matutectl web --on --tailscale --qr
The web client is on.

On your tailnet at https://machine.tailnet.ts.net

Address:  https://machine.tailnet.ts.net/#token=k7m2p-x9qtd-4hw8n-b3rvz
Here:     http://127.0.0.1:7717/#token=k7m2p-x9qtd-4hw8n-b3rvz
Token:    k7m2p-x9qtd-4hw8n-b3rvz

Point a phone's camera at this (it holds the token, so mind who sees the screen):
...
$ matutectl web --off
The web client is off.
Taken off your tailnet (Tailscale no longer forwards to port 7717).
```

- `--on` sets `web.enabled = true` in `config.toml` and tells the running
  daemon, which serves the page on `http://127.0.0.1:7717` (`web.port`), on
  this computer only, for as long as it runs (also with the window closed).
- `--tailscale` puts it on your [Tailscale](https://tailscale.com) network
  (devices signed in to your tailnet only, over HTTPS) by running
  `tailscale serve --bg 7717` for you. It needs Tailscale with HTTPS enabled,
  and leaves alone anything else you serve at that address.
- `--off` undoes both, also with no window open, and only removes the
  page's own forward. `pgrep -a matute-web` and `tailscale serve status`
  show whether anything is still up.
- `matutectl web` on its own prints the address and the token; `--qr` draws
  the code.

Scan it on a phone with the Tailscale app and the page opens signed in; the
browser remembers the token. Or open the address and type the token once.
Any other way of forwarding to `127.0.0.1:7717` works too (an SSH tunnel,
for one; `--url ADDRESS` says what the address is then). Don't expose it to
the internet.

On the page, every pane is a tab (splits are not drawn; one pane fills the
screen) with its agent's state as a colored dot. A pane keeps the size it
has in the window, scaled to fit. Below it: Esc, Tab, arrows, `^C` and a
text field (**Send** types and presses Enter, **Type** only types). History
(or scroll up with the wheel or a finger; programs that scroll themselves,
like editors, get the wheel), text size and a light/dark switch are in the
corner. The window on the
desktop keeps working while the page is open, and looking at a pane on the
phone doesn't switch tabs on the desktop.

Whoever has the token and can reach the page can run commands as you.
`matutectl web --new-token` replaces it. The page can look and type; it
can't open, close or resize panes, change settings or stop the daemon.

To let it look but not type, set

```toml
web.read_only = true
```

The page then shows your panes and their history without the keys and the
text field, and the daemon refuses any input from it.
Details and design: [`docs/web.md`](docs/web.md).

## Agent status

Matute shows what each agent is doing in the sidebar, as a ring around the
tab's icon: an arc running around it while the agent works, a pulsing amber
ring when it needs your input (and an amber line on top of that pane when the
tab is split), a green ring when it is done. With `tabs.icons = false` the
same states get a slot of their own: a spinner, a pulsing amber dot and a
green check. A tab shows the most urgent state of its panes; hover the icon
for the agent's message (with `tabs.peek = true`, rest the pointer on the
tab to peek at the agent's pane, message included). The green ring stays until you are on the pane:
an agent that finishes in the pane you are on, with Matute's window active,
shows no ring at all; one that finishes elsewhere (another tab, the other
side of a split, or while you are in another window) keeps it until you go
there or come back. When a pane needs input or finishes while
you can't see it (another tab, or the window isn't focused), a desktop
notification appears; clicking it raises Matute and selects that pane (if
the compositor allows raising; otherwise the pane is selected for when you
get there).

<!-- Video of the agent rings in action: drag build/readme/matute-agents.mp4
into GitHub's editor and put the https://github.com/user-attachments/assets/…
link it gives on its own line here, in place of this comment. -->

<p align="center"><img src="img/notification.png" alt="Desktop notification: Claude is done" width="331"></p>

Agents report this by themselves, with nothing to install: Claude Code
(2.1.295 and later), Codex, opencode 2, Amp and a growing list of other
programs send their state through the terminal (OSC 7501, the program
status protocol), and Matute shows it for whichever pane they run in,
along with what they wait for (a permission, an answer) when they say.
Other programs' OSC 9/777 notifications become desktop notifications too.

Versions before 2.0 installed **hooks** into Claude Code's settings for
this. They are gone: Matute no longer touches Claude Code's settings. If
you had them installed, run `matutectl uninstall-hooks claude` with your old
version before updating, or afterwards delete the entries whose command
ends in `notify --agent claude --claude-hook` from the `hooks` section of
`~/.claude/settings.json`. Leaving them in does no harm: that command now
does nothing and exits at once.

Scripts can set a pane's state too: `matutectl notify --state working
--agent mytool --message "building"` (inside a Matute pane; states `none`,
`idle`, `working`, `needs_input`, `done`).

## Environment variables

| Variable | Meaning |
|----------|---------|
| `MATUTE_RUNTIME_DIR` | Directory for the socket and lock (default `$XDG_RUNTIME_DIR/matute`) |
| `MATUTE_STATE_DIR` | Directory of `session.json`, the saved tabs (default `$XDG_STATE_HOME/matute`, i.e. `~/.local/state/matute`; a daemon with its own `MATUTE_RUNTIME_DIR` keeps it there instead; `run.sh` uses `build/state`) |
| `MATUTE_STATE_DIR` (also) | Where the web client's access token is kept (`web-token`, next to `session.json`) |
| `MATUTE_SESSION_RESTORE` | `0`: the daemon never saves or restores tabs, whatever `session.restore` says (used by tests) |
| `MATUTE_TAILSCALE` | The `tailscale` program the web client's switch runs instead of the one in `$PATH`; empty: none (used by tests) |
| `MATUTE_SOCKET` | Set inside every pane: the daemon socket |
| `MATUTE_PANE_ID` | Set inside every pane: its pane id (used by `matutectl notify`) |
| `MATUTE_LOG` | Debug log filter (see above) |
| `MATUTE_LOG_FILE` | Where a detached daemon writes its log |
| `MATUTE_SHELL` | Shell to start instead of the login shell (used by tests) |
| `MATUTE_DAEMON` | `matuted` binary the GUI starts when no daemon is running (default: next to `matute`, then `$PATH`) |
| `MATUTE_CONFIG_DIR` | Directory used instead of `~/.config` for the window state and `matute/config.toml` (`run.sh` uses `build/config`) |

Panes also get `TERM=xterm-256color`, `COLORTERM=truecolor`,
`TERM_PROGRAM=matute` and `TERM_PROGRAM_VERSION`.

## Made with AI

Matute is fully vibe coded: AI wrote all of its code. The vision is mine,
though: the idea, the design, how it should look and feel, and every decision
along the way, big or small. I steered each step, said no often, and made the
AIs double-check their own changes before anything went in.

Credit where it's due:

- **Claude Opus** (Anthropic) wrote most of Matute.
- **Claude Fable** (Anthropic) wrote a big part of it too.
- **Gemini Neon** (Google) helped with a smaller part along the way.

Thanks to all three. Matute wouldn't exist without them, and it's a good
example of what a person with a clear picture of what they want can build
when the machines do the typing.

## License

Dual licensed: **GPL-3.0-only** or a **commercial license from Merkoba**.
See [`LICENSING.md`](LICENSING.md), [`LICENSE`](LICENSE) and
[`THIRD_PARTY.md`](THIRD_PARTY.md). Copyright © 2026 Merkoba. The bundled
fonts keep their own licenses (SIL OFL 1.1 and MIT, listed in
`THIRD_PARTY.md` and in the About dialog).
