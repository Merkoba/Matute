// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/icon_picker.h"

#include "client/overlay.h"
#include "client/tab_badge.h"
#include "client/theme.h"
#include "config/tab_symbols.h"
#include "protocol/layout.h"

#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QSet>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace matute::client {

namespace {

constexpr int kColumns = 10;
constexpr int kVisibleRows = 5;
constexpr int kCell = 36;
constexpr int kGlyphPx = 18;
constexpr int kLetterPx = 15;

// Matches for typed text: enough to scroll through, few enough to paint.
constexpr std::size_t kMaxMatches = 200;

// The search runs this long after the last key typed.
constexpr int kSearchDelayMs = 120;

// TabIconField: its side (a text field's height) and the swatch's inset.
constexpr int kFieldHeight = 30;
constexpr int kFieldPadding = 6;
constexpr float kSwatchTint = 0.18F;

// How an icon value looks in a cell, or nullopt if it can't show (a
// glyph the bundled font can't draw).
std::optional<IconPicker::Item> itemFor(const QString& text, const QString& value)
{
    const auto badge = iconBadge(text);

    if (!badge) {
        return std::nullopt;
    }

    return IconPicker::Item{.text = badge->text, .symbol = badge->symbol, .value = value};
}

// The cells of an empty search: the built-in words' symbols, once each.
std::vector<IconPicker::Item> builtinItems()
{
    std::vector<IconPicker::Item> out;
    QSet<char32_t> seen;

    for (const config::TabSymbolWord& word : config::builtinTabSymbolWords()) {
        const auto codePoint = config::builtinTabSymbol(QString::fromLatin1(word.word));

        if (!codePoint || seen.contains(*codePoint)) {
            continue;
        }

        seen.insert(*codePoint);

        if (auto item = itemFor(QString::fromUcs4(&*codePoint, 1), QString::fromLatin1(word.glyph))) {
            out.push_back(std::move(*item));
        }
    }

    return out;
}

} // namespace

// The picker's cells, kColumns wide and kVisibleRows tall, scrolled by
// whole rows. It only reports clicks: the picker keeps the highlight.
class IconGrid : public QWidget {
public:
    IconGrid(const std::vector<IconPicker::Item>& items, std::function<void(int index, bool chosen)> clicked)
        : m_items(items)
        , m_clicked(std::move(clicked))
    {
        setFixedSize(kColumns * kCell, kVisibleRows * kCell);
        setMouseTracking(true);
        setCursor(Qt::PointingHandCursor);
    }

    // Shows the cells again with `current` highlighted (and in view).
    void showItems(int current)
    {
        m_current = current;
        m_hovered = -1;
        const int rows = rowCount();
        m_first = std::clamp(m_first, 0, std::max(0, rows - kVisibleRows));

        if (current >= 0) {
            const int row = current / kColumns;
            m_first = std::clamp(m_first, row - kVisibleRows + 1, row);
        } else {
            m_first = 0;
        }

        update();
    }

    [[nodiscard]] QRect cellRect(int index) const
    {
        const int row = (index / kColumns) - m_first;

        if (index < 0 || std::cmp_greater_equal(index, m_items.size()) || row < 0 || row >= kVisibleRows) {
            return {};
        }

        return {(index % kColumns) * kCell, row * kCell, kCell, kCell};
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        for (int index = m_first * kColumns; std::cmp_less(index, m_items.size()); ++index) {
            const QRect cell = cellRect(index);

            if (cell.isEmpty()) {
                break;
            }

            const QRectF box = QRectF(cell).adjusted(2, 2, -2, -2);

            if (index == m_current) {
                painter.setPen(QPen(theme::color(theme::kAccent), 1.5));
                painter.setBrush(theme::color(theme::kBgActive));
                painter.drawRoundedRect(box, theme::kRadiusButton, theme::kRadiusButton);
            } else if (index == m_hovered) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme::color(theme::kBgHover));
                painter.drawRoundedRect(box, theme::kRadiusButton, theme::kRadiusButton);
            }

            const IconPicker::Item& item = m_items.at(static_cast<std::size_t>(index));
            painter.setPen(theme::color(index == m_current ? theme::kText : theme::kTextMuted));
            painter.setFont(item.symbol ? theme::symbolFont(kGlyphPx) : theme::uiFont(kLetterPx, QFont::DemiBold));
            painter.drawText(box, Qt::AlignCenter, item.text);
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const int hovered = indexAt(event->position().toPoint());

        if (hovered != m_hovered) {
            m_hovered = hovered;
            setToolTip(hovered >= 0 ? m_items.at(static_cast<std::size_t>(hovered)).value : QString());
            update();
        }
    }

    void leaveEvent(QEvent* /*event*/) override
    {
        m_hovered = -1;
        update();
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (const int index = indexAt(event->position().toPoint()); index >= 0 && event->button() == Qt::LeftButton) {
            m_clicked(index, false);
        }
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (const int index = indexAt(event->position().toPoint()); index >= 0 && event->button() == Qt::LeftButton) {
            m_clicked(index, true);
        }
    }

    void wheelEvent(QWheelEvent* event) override
    {
        const int maxFirst = std::max(0, rowCount() - kVisibleRows);
        m_first = std::clamp(m_first + (event->angleDelta().y() > 0 ? -1 : 1), 0, maxFirst);
        m_hovered = indexAt(event->position().toPoint());
        update();
    }

private:
    [[nodiscard]] int rowCount() const { return (static_cast<int>(m_items.size()) + kColumns - 1) / kColumns; }

    [[nodiscard]] int indexAt(QPoint position) const
    {
        if (!rect().contains(position)) {
            return -1;
        }

        const int index = ((m_first + (position.y() / kCell)) * kColumns) + (position.x() / kCell);
        return std::cmp_less(index, m_items.size()) ? index : -1;
    }

    const std::vector<IconPicker::Item>& m_items;
    std::function<void(int index, bool chosen)> m_clicked;
    int m_current = -1;
    int m_hovered = -1;

    // The first row shown.
    int m_first = 0;
};

IconPicker::IconPicker(QWidget* parent)
    : QWidget(parent)
    , m_field(new QLineEdit())
    , m_name(new QLabel())
    , m_rebuildTimer(new QTimer(this))
{
    m_grid = new IconGrid(m_items, [this](int index, bool chosen) {
        setCurrentIndex(index);
        m_field->setFocus();

        if (chosen) {
            Q_EMIT this->chosen();
        }
    });

    m_field->setPlaceholderText(QStringLiteral("Search by name (rocket, md-git), or type a letter"));
    m_field->setFont(theme::uiFont(theme::kUiTextPx));
    m_field->setMaxLength(64);
    m_field->setClearButtonEnabled(true);
    m_field->installEventFilter(this);

    m_field->setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 5px 8px; "
                                          "selection-background-color: %4; } QLineEdit:focus { border-color: %5; }")
                               .arg(
                                   theme::color(theme::kBgCard).name(),
                                   theme::color(theme::kText).name(),
                                   theme::color(theme::kBorder).name(),
                                   theme::color(theme::kSelection).name(QColor::HexArgb),
                                   theme::color(theme::kAccent).name()
                               ));

    m_name->setFont(theme::uiFont(theme::kUiSmallPx + 1));
    m_name->setTextFormat(Qt::PlainText);
    m_name->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(theme::color(theme::kTextMuted).name()));

    // A long search in "No icon matches …" is cut off instead of widening the card.
    m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 12, 0, 0);
    column->setSpacing(8);
    column->addWidget(m_field);
    column->addWidget(m_grid, 0, Qt::AlignHCenter);
    column->addWidget(m_name);

    // Typing waits for a pause before the cells are searched for again
    // (flush() for whoever needs them at once).
    m_rebuildTimer->setSingleShot(true);
    m_rebuildTimer->setInterval(kSearchDelayMs);
    connect(m_rebuildTimer, &QTimer::timeout, this, &IconPicker::rebuild);
    connect(m_field, &QLineEdit::textChanged, m_rebuildTimer, qOverload<>(&QTimer::start));
    rebuild();
}

IconPicker::~IconPicker() = default;

void IconPicker::setValue(const QString& value)
{
    const QString trimmed = value.trimmed();
    const QList<uint> codePoints = trimmed.toUcs4();
    QString text = trimmed;

    // A glyph (a tab's icon text) searches by its name, so its neighbors show.
    if (codePoints.size() == 1) {
        if (const QString name = config::nerdFontGlyphName(static_cast<char32_t>(codePoints.front())); !name.isEmpty()) {
            text = name;
        }
    }

    // textChanged rebuilds the cells; the same text leaves them as they are.
    m_field->setText(text);
    flush();
}

void IconPicker::flush()
{
    if (m_rebuildTimer->isActive()) {
        m_rebuildTimer->stop();
        rebuild();
    }
}

const std::vector<IconPicker::Item>& IconPicker::items()
{
    flush();
    return m_items;
}

int IconPicker::currentIndex()
{
    flush();
    return m_current;
}

QString IconPicker::value()
{
    flush();
    return m_current >= 0 ? m_items.at(static_cast<std::size_t>(m_current)).value : QString();
}

void IconPicker::setCurrentIndex(int index)
{
    flush();
    m_current = std::cmp_less(index, m_items.size()) ? std::max(index, -1) : -1;
    m_grid->showItems(m_current);
    refreshName();
    Q_EMIT currentChanged(m_current);
}

QRect IconPicker::cellRect(int index)
{
    flush();
    const QRect cell = m_grid->cellRect(index);
    return cell.isEmpty() ? QRect() : cell.translated(m_grid->pos());
}

void IconPicker::rebuild()
{
    const QString typed = m_field->text().trimmed();
    m_items.clear();

    if (typed.isEmpty()) {
        m_items = builtinItems();
        setCurrentIndex(-1);
        return;
    }

    // What the text means as a value comes first: a letter, a code point, a
    // pasted glyph or an exact name.
    QSet<QString> shown;

    // tabSymbolText, not parseTabSymbol: that one looks for the closest of
    // every glyph name when the text is no value, far too slow per key.
    if (const auto exact = config::tabSymbolText(typed)) {
        if (auto item = itemFor(*exact, typed)) {
            shown.insert(item->text);
            m_items.push_back(std::move(*item));
        }
    }

    for (const config::NerdFontGlyph& glyph : config::tabSymbolCandidates(typed, kMaxMatches)) {
        const QString text = QString::fromUcs4(&glyph.codePoint, 1);

        if (shown.contains(text)) {
            continue;
        }

        if (auto item = itemFor(text, QString::fromLatin1(glyph.name))) {
            shown.insert(text);
            m_items.push_back(std::move(*item));
        }
    }

    setCurrentIndex(m_items.empty() ? -1 : 0);
}

void IconPicker::refreshName()
{
    const QString typed = m_field->text().trimmed();

    if (m_current >= 0) {
        const Item& item = m_items.at(static_cast<std::size_t>(m_current));

        if (!item.symbol) {
            m_name->setText(QStringLiteral("The letter %1").arg(item.text));
            return;
        }

        // Its name in the font: what a code point or a pasted glyph is called.
        const QString name = config::nerdFontGlyphName(static_cast<char32_t>(item.text.toUcs4().value(0)));
        m_name->setText(name.isEmpty() ? item.value : name);
    } else if (typed.isEmpty()) {
        m_name->setText(QStringLiteral("Any name from nerdfonts.com/cheat-sheet"));
    } else {
        m_name->setText(QStringLiteral("No icon matches “%1”").arg(typed));
    }
}

bool IconPicker::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_field || event->type() != QEvent::KeyPress) {
        return QWidget::eventFilter(watched, event);
    }

    const auto* key = dynamic_cast<QKeyEvent*>(event);

    // Keys that act on the cells act on those of the text as it is now.
    switch (key->key()) {
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Return:
    case Qt::Key_Enter:
        flush();
        break;
    default:
        break;
    }

    const int last = static_cast<int>(m_items.size()) - 1;

    const auto move = [this, last](int delta) {
        if (last >= 0) {
            setCurrentIndex(std::clamp(m_current < 0 ? 0 : m_current + delta, 0, last));
        }

        return true;
    };

    switch (key->key()) {
    case Qt::Key_Up:
        return move(-kColumns);
    case Qt::Key_Down:
        return move(kColumns);
    // Left / Right edit the text while there is some.
    case Qt::Key_Left:
        return m_field->text().isEmpty() ? move(-1) : false;
    case Qt::Key_Right:
        return m_field->text().isEmpty() ? move(1) : false;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        // Ctrl+Enter is the dialog's (it presses Choose too).
        if (key->modifiers().testFlag(Qt::ControlModifier)) {
            return false;
        }

        // Nothing highlighted (no match): nothing to choose.
        if (m_current >= 0) {
            Q_EMIT chosen();
        }

        return true;
    default:
        return false;
    }
}

void IconPicker::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);

    // After whoever shows it has placed its own focus (an Overlay focuses
    // its Cancel button once shown): typing searches.
    QTimer::singleShot(0, m_field, [field = m_field] {
        field->setFocus(Qt::OtherFocusReason);
    });
}

Overlay* createIconPickerDialog(QWidget* window, const QString& title, const QString& current, const std::function<void(const QString& value)>& done, bool automatic)
{
    auto* dialog = new Overlay(window);
    dialog->setTitle(title);
    auto* picker = new IconPicker();
    picker->setValue(current);
    dialog->addContent(picker);
    std::vector<Overlay::Button> buttons = {Overlay::Button{.label = QStringLiteral("Cancel"), .cancel = true}};

    if (automatic) {
        buttons.push_back(Overlay::Button{
            .label = QStringLiteral("Automatic"),
            .run =
                [done] {
                    done(QString());
                },
        });
    }

    buttons.push_back(Overlay::Button{
        .label = QStringLiteral("Choose"),
        .kind = TextButton::Kind::Primary,
        .run =
            [done, picker] {
                // The overlay deletes itself later, so the picker is still
                // there. Nothing highlighted (Ctrl+Enter on no match) is a cancel.
                if (const QString value = picker->value(); !value.isEmpty()) {
                    done(value);
                }
            },
        .accept = true,
    });

    dialog->setButtons(std::move(buttons));

    // Choose needs a highlighted icon.
    const auto enableChoose = [dialog, picker] {
        if (TextButton* choose = dialog->button(QStringLiteral("Choose"))) {
            choose->setEnabled(picker->currentIndex() >= 0);
        }
    };

    enableChoose();
    QObject::connect(picker, &IconPicker::currentChanged, dialog, enableChoose);

    QObject::connect(picker, &IconPicker::chosen, dialog, [dialog] {
        if (TextButton* choose = dialog->button(QStringLiteral("Choose"))) {
            choose->click();
        }
    });

    return dialog;
}

TabIconField::TabIconField(QWidget* parent)
    : QAbstractButton(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);

    // Repainted on enter and leave, for the hover border.
    setAttribute(Qt::WA_Hover);
    setTabIcon(QString(), QString());
}

TabIconField::~TabIconField() = default;

void TabIconField::setTabIcon(const QString& value, const QString& color)
{
    // The Layouts window sets it after every edit; most leave it as it is.
    if (value == m_value && color == m_color && !toolTip().isEmpty()) {
        return;
    }

    m_value = value;
    m_color = color;
    m_badge.reset();

    if (const auto text = config::parseTabSymbol(value); !value.isEmpty() && text) {
        m_badge = iconBadge(*text);
    }

    if (value.isEmpty()) {
        setToolTip(QStringLiteral("Tab icon: automatic, from the tab's name or directory. Click to choose one."));
    } else if (!m_badge) {
        setToolTip(QStringLiteral("Tab icon: “%1” isn't in the bundled font, so the tab shows its automatic icon. Click to choose one.").arg(value));
    } else {
        setToolTip(QStringLiteral("Tab icon: %1. Click to change it.").arg(value));
    }

    update();
}

QSize TabIconField::sizeHint() const
{
    return {kFieldHeight, kFieldHeight};
}

void TabIconField::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool highlighted = hasFocus() || underMouse();
    const bool broken = !m_value.isEmpty() && !m_badge;
    theme::Token border = highlighted ? theme::kAccent : theme::kBorder;

    if (broken) {
        border = theme::kDanger;
    }

    painter.setPen(QPen(theme::color(border), 1));
    painter.setBrush(theme::color(theme::kBgCard));
    painter.drawRoundedRect(frame, theme::kRadiusButton, theme::kRadiusButton);

    // Automatic (or a value that can't show): the color picker's empty,
    // slashed ring.
    if (!m_badge) {
        const QRectF ring = QRectF(rect()).adjusted(9, 9, -9, -9);
        painter.setPen(QPen(theme::color(broken ? theme::kDanger : theme::kTextMuted), 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(ring);
        const qreal inset = ring.width() * 0.25;
        painter.drawLine(QPointF(ring.left() + inset, ring.bottom() - inset), QPointF(ring.right() - inset, ring.top() + inset));
        return;
    }

    // The icon on a tint of the tab's color, like the sidebar's badge.
    const QRectF swatch = QRectF(rect()).adjusted(kFieldPadding - 1, kFieldPadding - 1, -(kFieldPadding - 1), -(kFieldPadding - 1));
    const QColor tabColor = protocol::isTabColor(m_color) ? theme::tabColor(m_color) : theme::color(theme::kText);
    QColor tint = tabColor;
    tint.setAlphaF(kSwatchTint);
    painter.setPen(Qt::NoPen);
    painter.setBrush(tint);
    painter.drawRoundedRect(swatch, 4, 4);
    painter.setPen(tabColor);
    painter.setFont(m_badge->symbol ? theme::symbolFont(14) : theme::uiFont(12, QFont::DemiBold));
    painter.drawText(swatch, Qt::AlignCenter, m_badge->text);
}

} // namespace matute::client
