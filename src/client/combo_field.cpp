// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/combo_field.h"

#include "config/keybindings.h"

#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>

#include <algorithm>
#include <iterator>
#include <utility>

namespace matute::client {

std::vector<CompletionItem> comboCompletionItems(const config::ComboCompletion& completion, const QStringList& layoutIds)
{
    const QString& typed = completion.typed;
    std::vector<CompletionItem> starting;
    std::vector<CompletionItem> containing;

    // A choice named `name`, in the group its match belongs to.
    const auto offer = [&](const QString& name, CompletionItem item) {
        if (name.startsWith(typed, Qt::CaseInsensitive)) {
            starting.push_back(std::move(item));
        } else if (name.contains(typed, Qt::CaseInsensitive)) {
            containing.push_back(std::move(item));
        }
    };

    if (completion.field == config::ComboCompletion::Field::Layout) {
        for (const QString& id : layoutIds) {
            offer(id, CompletionItem{.label = id, .insert = id});
        }
    } else {
        // Keywords only by their start: "un" is no reason to offer "run".
        for (const config::ComboKeyword& keyword : config::comboKeywords()) {
            const QString word = keyword.word;

            if (word.startsWith(typed, Qt::CaseInsensitive)) {
                starting.push_back(CompletionItem{.label = word + QStringLiteral(" …  ") + keyword.doc, .insert = word + QLatin1Char(' ')});
            }
        }

        for (const config::ActionSpec& spec : config::actionSpecs()) {
            const QString name = spec.name;
            offer(name, CompletionItem{.label = name + QStringLiteral("  ") + spec.label, .insert = name});
        }
    }

    starting.insert(starting.end(), std::make_move_iterator(containing.begin()), std::make_move_iterator(containing.end()));

    // Written in full already: nothing left to offer.
    if (starting.size() == 1 && starting.front().insert == typed) {
        return {};
    }

    return starting;
}

ComboField::ComboField(std::function<QStringList()> layouts, QWidget* parent)
    : QLineEdit(parent)
    , m_layouts(std::move(layouts))
{
    connect(this, &QLineEdit::textEdited, this, [this] {
        refreshCompletion(false);
    });
}

std::vector<CompletionItem> ComboField::completionItems() const
{
    return listVisible() ? m_list->items() : std::vector<CompletionItem>{};
}

bool ComboField::listVisible() const
{
    return m_list != nullptr && m_list->isVisible();
}

void ComboField::acceptCompletion(int index)
{
    const std::vector<CompletionItem> items = completionItems();

    if (index < 0 || std::cmp_greater_equal(index, items.size())) {
        return;
    }

    closeCompletion();
    const QString& insert = items.at(static_cast<std::size_t>(index)).insert;
    const int end = cursorPosition();
    const int start = std::clamp(m_start, 0, end);
    const QString changed = text().left(start) + insert + text().mid(end);
    setText(changed);
    setCursorPosition(start + static_cast<int>(insert.size()));
    setFocus();

    // Like typing it: the window takes the text, and what follows a keyword
    // ("layout ") is offered next.
    Q_EMIT textEdited(changed);
}

void ComboField::refreshCompletion(bool explicitly)
{
    const int position = cursorPosition();
    const auto found = config::comboStepCompletionAt(text().left(position));

    // Nothing typed at all is no reason to open a list (an empty field
    // shows its placeholder); an empty step after "=>" is.
    if (!found || hasSelectedText() || (text().trimmed().isEmpty() && !explicitly)) {
        closeCompletion();
        return;
    }

    std::vector<CompletionItem> items = comboCompletionItems(*found, m_layouts ? m_layouts() : QStringList());

    if (items.empty()) {
        closeCompletion();
        return;
    }

    if (m_list == nullptr) {
        m_list = new CompletionList(window(), [this](int row) {
            acceptCompletion(row);
        });
    }

    m_start = static_cast<int>(found->start);
    m_list->setFont(font());
    m_list->setItems(std::move(items));

    // Under the start of the step, kept inside the window; above the field
    // when there is no room below.
    const QWidget* top = m_list->parentWidget();
    const int typedWidth = QFontMetrics(font()).horizontalAdvance(text().mid(m_start, position - m_start));
    const QPoint below = mapTo(top, QPoint(cursorRect().left() - typedWidth, height() + 2));
    const int x = std::clamp(below.x() - (CompletionList::kPadding * 3), 0, std::max(0, top->width() - m_list->width()));
    int y = below.y();

    if (y + m_list->height() > top->height()) {
        y = std::max(0, mapTo(top, QPoint(0, 0)).y() - m_list->height() - 2);
    }

    m_list->move(x, y);
    m_list->show();
    m_list->raise();
}

void ComboField::closeCompletion()
{
    if (m_list != nullptr) {
        m_list->hide();
    }
}

bool ComboField::event(QEvent* event)
{
    const auto* key = event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress ? dynamic_cast<QKeyEvent*>(event) : nullptr;

    if (key != nullptr) {
        const bool listKey = listVisible() && (key->key() == Qt::Key_Escape || key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Tab);
        const bool askKey = key->key() == Qt::Key_Space && key->modifiers().testFlag(Qt::ControlModifier);

        // The open list's keys and Ctrl+Space are the field's own, not a
        // shortcut of the window.
        if (event->type() == QEvent::ShortcutOverride && (listKey || askKey)) {
            event->accept();
            return true;
        }

        // Tab would move the focus before keyPressEvent saw it.
        if (event->type() == QEvent::KeyPress && listVisible() && key->key() == Qt::Key_Tab) {
            acceptCompletion(m_list->index());
            return true;
        }
    }

    return QLineEdit::event(event);
}

void ComboField::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space && event->modifiers().testFlag(Qt::ControlModifier)) {
        refreshCompletion(true);
        return;
    }

    if (listVisible()) {
        switch (event->key()) {
        case Qt::Key_Up:
            m_list->moveHighlight(-1);
            return;
        case Qt::Key_Down:
            m_list->moveHighlight(1);
            return;
        case Qt::Key_PageUp:
            m_list->moveHighlight(-CompletionList::kVisibleRows);
            return;
        case Qt::Key_PageDown:
            m_list->moveHighlight(CompletionList::kVisibleRows);
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            acceptCompletion(m_list->index());
            return;
        case Qt::Key_Escape:
            closeCompletion();
            return;
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Home:
        case Qt::Key_End:
            // Moving away from what the list is for.
            closeCompletion();
            break;
        default:
            break;
        }
    }

    QLineEdit::keyPressEvent(event);
}

void ComboField::mousePressEvent(QMouseEvent* event)
{
    // The cursor goes elsewhere: the list was for the step it left.
    closeCompletion();
    QLineEdit::mousePressEvent(event);
}

void ComboField::focusOutEvent(QFocusEvent* event)
{
    closeCompletion();
    QLineEdit::focusOutEvent(event);
}

void ComboField::hideEvent(QHideEvent* event)
{
    closeCompletion();
    QLineEdit::hideEvent(event);
}

} // namespace matute::client
