// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/shortcuts.h"

#include "client/key_bindings.h"
#include "client/overlay.h"
#include "client/controls.h"
#include "client/theme.h"

#include <QBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>

#include <algorithm>
#include <vector>

namespace matute::client {

namespace {

constexpr int kCardWidth = 760;
constexpr int kColumnGap = 40;
constexpr int kRowHeight = 26;
constexpr int kSectionGap = 18;
constexpr int kCapHeight = 20;
constexpr int kCapPadding = 7;
constexpr int kCapGap = 4;
constexpr int kCapRadius = 4;
constexpr int kScrollBarRoom = 14;

// Vertical room the card needs besides the list (title, message, button,
// padding and the dim's margin), so the list scrolls instead of the card
// growing past the window.
constexpr int kCardChrome = 200;

// The keys of one shortcut as keycaps, right-aligned: each cap a rounded
// box with a border, keys that are alternatives separated by a "/", and a
// muted "not set" for an unbound action.
class KeyCaps : public QWidget {
public:
    explicit KeyCaps(std::vector<QStringList> keys)
        : m_keys(std::move(keys))
    {
        setFixedSize(QSize(naturalWidth(), kCapHeight));
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setFont(capFont());
        const QFontMetrics metrics(capFont());

        if (m_keys.empty()) {
            painter.setPen(theme::color(theme::kTextMuted));
            painter.drawText(rect(), Qt::AlignRight | Qt::AlignVCenter, notSet());
            return;
        }

        qreal x = 0;

        for (std::size_t way = 0; way < m_keys.size(); ++way) {
            if (way > 0) {
                const int slash = metrics.horizontalAdvance(QStringLiteral("/"));
                x += kCapGap;
                painter.setPen(theme::color(theme::kTextMuted));
                painter.drawText(QRectF(x, 0, slash, kCapHeight), Qt::AlignCenter, QStringLiteral("/"));
                x += slash + kCapGap;
            }

            const QStringList& caps = m_keys.at(way);

            for (qsizetype i = 0; i < caps.size(); ++i) {
                x += i > 0 ? kCapGap : 0;
                const qreal width = metrics.horizontalAdvance(caps.at(i)) + (2 * kCapPadding);
                const QRectF cap(x + 0.5, 0.5, width - 1, kCapHeight - 1);
                painter.setPen(theme::color(theme::kBorder));
                painter.setBrush(theme::color(theme::kBgActive));
                painter.drawRoundedRect(cap, kCapRadius, kCapRadius);
                painter.setPen(theme::color(theme::kText));
                painter.drawText(cap, Qt::AlignCenter, caps.at(i));
                x += width;
            }
        }
    }

private:
    static QFont capFont() { return theme::uiFont(theme::kUiSmallPx + 1, QFont::Medium); }
    static QString notSet() { return QStringLiteral("not set"); }

    [[nodiscard]] int naturalWidth() const
    {
        const QFontMetrics metrics(capFont());

        if (m_keys.empty()) {
            return metrics.horizontalAdvance(notSet());
        }

        const int slash = metrics.horizontalAdvance(QStringLiteral("/")) + (2 * kCapGap);
        int width = 0;

        for (std::size_t way = 0; way < m_keys.size(); ++way) {
            width += way > 0 ? slash : 0;
            const QStringList& caps = m_keys.at(way);

            for (qsizetype i = 0; i < caps.size(); ++i) {
                width += metrics.horizontalAdvance(caps.at(i)) + (2 * kCapPadding) + (i > 0 ? kCapGap : 0);
            }
        }

        return width;
    }

    std::vector<QStringList> m_keys;
};

// A section: its title, then one row per shortcut (label left, keycaps right).
void addSection(QVBoxLayout& column, const HelpSection& section)
{
    if (column.count() > 0) {
        column.addSpacing(kSectionGap);
    }

    QLabel* title = makeLabel(section.title.toUpper(), theme::kTextMuted, theme::kUiSmallPx, QFont::DemiBold);
    QFont font = title->font();
    font.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
    title->setFont(font);
    column.addWidget(title);
    column.addSpacing(4);

    for (const HelpRow& row : section.rows) {
        auto* line = new QWidget();
        line->setFixedHeight(kRowHeight);
        auto* layout = new QHBoxLayout(line);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(12);
        layout->addWidget(makeLabel(row.label, theme::kText), 1);
        layout->addWidget(new KeyCaps(row.keys), 0, Qt::AlignVCenter);
        column.addWidget(line);
    }
}

} // namespace

Overlay* createShortcutsDialog(QWidget* window, std::function<void()> edit)
{
    auto* dialog = new Overlay(window);
    dialog->setCardWidth(kCardWidth);
    dialog->setTitle(QStringLiteral("Keyboard Shortcuts"));
    dialog->setMessage(
        QStringLiteral("These keys go to Matute, never to the program in the terminal. Everything else (find, font size, splits, "
                       "tab switching, …) is in the command palette; Key Bindings gives any of it a key, and adds your own "
                       "shortcuts for shell commands and layouts.")
    );

    // Show only bound shortcuts (and mouse gestures); unbound actions stay out
    // of the card so it reflects what Matute actually intercepts.
    std::vector<HelpSection> sections;

    for (HelpSection& section : helpSections()) {
        std::erase_if(section.rows, [](const HelpRow& row) {
            return row.keys.empty();
        });

        if (!section.rows.empty()) {
            sections.push_back(std::move(section));
        }
    }

    // Sections fill the left column until it holds about half of the lines
    // (a section counts its title as a line), the rest go right.
    std::size_t lines = 0;

    for (const HelpSection& section : sections) {
        lines += section.rows.size() + 1;
    }

    auto* list = new QWidget();
    list->setAttribute(Qt::WA_TranslucentBackground);
    auto* columns = new QHBoxLayout(list);
    // Room on the right for the scroll bar, so it never covers a keycap.
    columns->setContentsMargins(0, 8, kScrollBarRoom, 0);
    columns->setSpacing(kColumnGap);
    auto* left = new QVBoxLayout();
    auto* right = new QVBoxLayout();
    left->setSpacing(0);
    right->setSpacing(0);
    std::size_t placed = 0;

    for (const HelpSection& section : sections) {
        const bool fitsLeft = (placed * 2) < lines;
        addSection(fitsLeft ? *left : *right, section);
        placed += fitsLeft ? section.rows.size() + 1 : 0;
    }

    left->addStretch(1);
    right->addStretch(1);
    columns->addLayout(left, 1);
    columns->addLayout(right, 1);

    // The list scrolls inside the card once the window is too short for it.
    auto* scroll = new QScrollArea();
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }"));
    scroll->setWidget(list);
    scroll->setFixedHeight(std::max(kRowHeight * 4, std::min(list->sizeHint().height(), window->height() - kCardChrome)));
    dialog->addContent(scroll);
    std::vector<Overlay::Button> buttons;

    if (edit) {
        buttons.push_back(Overlay::Button{.label = QStringLiteral("Edit Key Bindings…"), .kind = TextButton::Kind::Normal, .run = std::move(edit)});
    }

    buttons.push_back(Overlay::Button{.label = QStringLiteral("Close"), .cancel = true, .accept = true});
    dialog->setButtons(std::move(buttons));
    return dialog;
}

} // namespace matute::client
