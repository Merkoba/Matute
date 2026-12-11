// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>
#include <QWidget>

namespace matute::client {

class IconButton;
class PopupMenu;
class TipAbove;
class PresetButton;

// The quick background switcher at the bottom of the sidebar: ‹ [swatch
// Name] ›. The arrows step through the animated presets (wrapping; from
// "off" they start at the first or the last), and the middle opens a menu
// with Off and every preset, the current one checked. It shows
// theme::settings().backgroundAnimation and only asks for changes
// (animationRequested); MainWindow writes them to config.toml, and the
// settings reload repaints it (refresh).
class BackgroundSwitcher : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(BackgroundSwitcher)

public:
    explicit BackgroundSwitcher(QWidget* parent = nullptr);
    ~BackgroundSwitcher() override;

    // Shows the current background.animation again.
    void refresh();

    // Opens the preset menu above the middle button (animate = false for screenshots).
    void openMenu(bool animate = true);

    [[nodiscard]] PopupMenu* menu() const { return m_menu; }

    // Shows the buttons' tooltips above them (they sit at the window's bottom).
    [[nodiscard]] TipAbove& tips() const { return *m_tips; }

    // The previous-preset arrow (the tooltip screenshot hovers it).
    [[nodiscard]] QWidget* previousButton() const;

    // "Drift" for "drift", "Off" for "off".
    [[nodiscard]] static QString title(const QString& animation);

Q_SIGNALS:
    // The user picked a background.animation value.
    void animationRequested(const QString& animation);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    // The preset step presets away from the current one (wrapping, "off" skipped).
    void step(int steps);

    IconButton* m_previous;
    PresetButton* m_preset;
    IconButton* m_next;
    PopupMenu* m_menu;
    TipAbove* m_tips;
};

} // namespace matute::client
