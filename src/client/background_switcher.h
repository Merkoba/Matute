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
// "off" they start at the first or the last, from "random" beside the
// preset it is showing), and the middle opens a menu with Off, Random and
// every preset, the current one checked. It shows
// the background in effect ("Random · Drift" with the preset "random"
// picked, setShownPreset; "Tab · Mist" on a tab with its own,
// theme::tabBackground) and only asks for changes to the setting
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

    // The preset the background draws now (what "random" picked); empty
    // when there is no animated background.
    void setShownPreset(const QString& preset);

    // The preset to show a swatch for: the animation in effect, or the
    // shown preset under "random".
    [[nodiscard]] QString current() const;

    // The middle button's text: "Drift", "Off", "Random · Drift", "Tab · Mist".
    [[nodiscard]] QString label() const;

    // Asks for the preset `steps` presets away from the current one
    // (wrapping, "off" and "random" skipped).
    void step(int steps);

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
    QString m_shownPreset;

    IconButton* m_previous;
    PresetButton* m_preset;
    IconButton* m_next;
    PopupMenu* m_menu;
    TipAbove* m_tips;
};

} // namespace matute::client
