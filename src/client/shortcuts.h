// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

class QWidget;

namespace matute::client {

class Overlay;

// The Keyboard Shortcuts card: every key binding and mouse gesture from
// helpSections() in two columns of titled sections, each shortcut drawn as
// keycaps; scrolls when the window is too short. Not shown yet; pass it to
// MainWindow::showOverlay.
Overlay* createShortcutsDialog(QWidget* window);

} // namespace matute::client
