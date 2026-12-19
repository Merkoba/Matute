// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QStringList>

namespace matute::ctl {

// Each command takes the arguments after its name and returns the exit code.

// `matutectl list [--json]`: tabs and panes with title, cwd and agent state.
int runList(const QStringList& args);

// `matutectl dump <pane> [--scrollback]`: a pane's screen as plain text.
int runDump(const QStringList& args);

// `matutectl notify --state S [--agent A] [--message M]`: agent status for the
// pane in $MATUTE_PANE_ID. Never fails visibly: always exits 0, prints
// nothing, ~200 ms budget. Outside a pane it returns at once. With
// `--claude-hook` (what the Claude Code hooks of Matute before 2.0 run) it
// does nothing at all.
int runNotify(const QStringList& args);

// `matutectl new-tab`: open a tab with a new shell; prints the tab and pane ids.
int runNewTab(const QStringList& args);

// `matutectl send-text <pane> <text>`: write text to a pane as if typed
// (C-style escapes \n \r \t \e \\ are interpreted).
int runSendText(const QStringList& args);

// `matutectl shutdown`: kill all sessions and stop the daemon.
int runShutdown(const QStringList& args);

// `matutectl config check [PATH]`: checks the settings file (exit 1 on
// errors, warnings and notes are printed); `config default`: prints the
// generated reference; `config path`: prints the settings file's path.
int runConfig(const QStringList& args);

// `matutectl web [--new-token] [--qr] [--url ADDRESS]`: where the web client
// is served and the token it asks for (docs/web.md). The address other
// devices open is the one `tailscale serve` gives the port (asked from
// Tailscale), or --url; --qr draws it, token included, as a QR code in the
// terminal. --new-token replaces the token, which locks out every browser
// that had the old one.
int runWeb(const QStringList& args);

void printUsage();

} // namespace matute::ctl
