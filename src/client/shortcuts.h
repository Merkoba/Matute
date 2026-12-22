// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <functional>

class QWidget;

namespace matute::client {

class Overlay;

// The Keyboard Shortcuts card: every key binding and mouse gesture from
// helpSections() in two columns of titled sections, each shortcut drawn as
// keycaps; scrolls when the window is too short. Its Edit button closes it
// and calls `edit` (the Key Bindings window); without `edit` (shown over
// that window) there is no Edit button. Not shown yet; pass it to
// MainWindow::showOverlay or open it.
Overlay* createShortcutsDialog(QWidget* window, std::function<void()> edit);

} // namespace matute::client
