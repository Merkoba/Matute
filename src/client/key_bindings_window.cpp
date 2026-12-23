// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/key_bindings_window.h"

#include "client/controls.h"
#include "client/key_bindings.h"
#include "client/modifier_taps.h"
#include "client/overlay.h"
#include "client/settings_store.h"
#include "client/shortcuts.h"
#include "client/theme.h"
#include "config/combo.h"
#include "config/config_file.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <map>
#include <memory>
#include <ranges>
#include <utility>

namespace matute::client {

namespace {

using Kind = config::ButtonKind;

constexpr QSize kWindowSize(860, 580);
constexpr int kSidePanelWidth = 330;
constexpr int kBarHeight = 52;
constexpr int kRowHeight = 30;
constexpr int kHeaderHeight = 30;
constexpr int kCaptureHeight = 34;

// Item data of a row of the list: what it is, which action or shortcut,
// and its keys as shown on its right.
constexpr int kRowKindRole = Qt::UserRole;
constexpr int kRowIndexRole = Qt::UserRole + 1;
constexpr int kKeysRole = Qt::UserRole + 2;
constexpr int kChangedRole = Qt::UserRole + 3;

// The keys as the file writes them ("ctrl+shift+pagedown", "ctrl ctrl"),
// for the search field.
constexpr int kFileKeysRole = Qt::UserRole + 4;

enum class RowKind {
    Header,
    Action,
    Shortcut,
};

// No tooltip (an empty one) for a field with its explanation below it: one
// would cover what is being typed.
QLineEdit* makeField(const QString& placeholder, const QString& toolTip, QLineEdit* field = nullptr)
{
    // A plain field unless the caller made its own kind.
    if (field == nullptr) {
        field = new QLineEdit();
    }

    field->setPlaceholderText(placeholder);
    field->setToolTip(toolTip);
    field->setMaxLength(static_cast<int>(config::kMaxButtonCommand));
    field->setFont(theme::uiFont(theme::kUiTextPx));
    field->setStyleSheet(theme::fieldStyle());
    return field;
}

// The look of the window's lists; `framed` gives the card look of a field.
void styleList(QListWidget* list, bool framed)
{
    list->setFont(theme::uiFont(theme::kUiTextPx));
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);

    const QString frame = framed
        ? QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px; padding: 3px;").arg(theme::color(theme::kBgCard).name(), theme::color(theme::kBorder).name())
        : QStringLiteral("background: transparent; border: none;");

    list->setStyleSheet(QStringLiteral("QListWidget { %4 color: %1; outline: none; }"
                                       "QListWidget::item { padding: 5px 10px; border: none; border-radius: 6px; }"
                                       "QListWidget::item:hover { background: %2; }"
                                       "QListWidget::item:selected { background: %3; color: %1; }")
                            .arg(theme::color(theme::kText).name(), theme::color(theme::kBgHover).name(), theme::color(theme::kBgActive).name(), frame));
}

// Writes a field only when it shows something else, so the caret of a field
// being typed in stays where it is.
void setFieldText(QLineEdit* field, const QString& text)
{
    if (field->text() != text) {
        field->setText(text);
    }
}

// Keys as the file writes them, space-separated (searched, never shown).
QString fileKeysText(const std::vector<QKeyCombination>& keys)
{
    QStringList written;

    for (const QKeyCombination key : keys) {
        written.append(config::formatKey(key));
    }

    return written.join(QLatin1Char(' '));
}

// Keys as a list row shows them ("Ctrl+Shift+T, F2"; "–" for none).
QString keysText(const std::vector<QKeyCombination>& keys)
{
    QStringList shown;

    for (const QKeyCombination key : keys) {
        shown.append(config::displayKey(key));
    }

    return shown.isEmpty() ? QStringLiteral("–") : shown.join(QStringLiteral(", "));
}

// What a custom shortcut is called in messages.
QString shortcutName(const config::CustomShortcut& shortcut)
{
    return QStringLiteral("the shortcut “%1”").arg(config::describeCustomShortcut(shortcut));
}

// Paints the list's rows: a section title, or a label on the left and its
// keys on the right (in the text color when changed from the default,
// muted otherwise).
class RowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const auto kind = static_cast<RowKind>(index.data(kRowKindRole).toInt());
        const QString label = index.data(Qt::DisplayRole).toString();

        if (kind == RowKind::Header) {
            QFont font = theme::uiFont(theme::kUiSmallPx, QFont::DemiBold);
            font.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
            painter->save();
            painter->setFont(font);
            painter->setPen(theme::color(theme::kTextMuted));
            painter->drawText(option.rect.adjusted(10, 0, -10, -4), Qt::AlignLeft | Qt::AlignBottom, label.toUpper());
            painter->restore();
            return;
        }

        // The background (hover, selection) as the style sheet draws it.
        QStyleOptionViewItem plain = option;
        initStyleOption(&plain, index);
        plain.text.clear();
        const QWidget* widget = option.widget;
        QStyle* style = widget != nullptr ? widget->style() : nullptr;

        if (style != nullptr) {
            style->drawControl(QStyle::CE_ItemViewItem, &plain, painter, widget);
        }

        const QRect area = option.rect.adjusted(10, 0, -10, 0);
        const QString keys = index.data(kKeysRole).toString();
        const QFont font = theme::uiFont(theme::kUiTextPx);
        const QFont keyFont = theme::uiFont(theme::kUiSmallPx + 1, QFont::Medium);
        const QFontMetrics keyMetrics(keyFont);

        // The keys get what the label leaves; a long label gives up all but
        // half the row (a long list of keys is elided then).
        const int labelWidth = std::min(QFontMetrics(font).horizontalAdvance(label), area.width() / 2);
        const int keysWidth = std::max(0, std::min(keyMetrics.horizontalAdvance(keys), area.width() - labelWidth - 12));
        const QRect keysRect(area.right() - keysWidth + 1, area.top(), keysWidth, area.height());
        const QRect labelRect(area.left(), area.top(), area.width() - keysWidth - 12, area.height());
        painter->save();
        painter->setFont(font);
        painter->setPen(theme::color(theme::kText));
        painter->drawText(labelRect, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(font).elidedText(label, Qt::ElideRight, labelRect.width()));
        painter->setFont(keyFont);
        painter->setPen(theme::color(index.data(kChangedRole).toBool() ? theme::kAccent : theme::kTextMuted));
        painter->drawText(keysRect, Qt::AlignRight | Qt::AlignVCenter, keyMetrics.elidedText(keys, Qt::ElideRight, keysRect.width()));
        painter->restore();
    }

    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const bool header = static_cast<RowKind>(index.data(kRowKindRole).toInt()) == RowKind::Header;
        return {option.rect.width(), header ? kHeaderHeight : kRowHeight};
    }
};

} // namespace

KeyCapture::KeyCapture(QWidget* parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled, false);
    setToolTip(QStringLiteral("Press the keys to bind, tap Ctrl, Shift, Alt or Super twice, or hold the middle button here and move "
                               "up, down, left or right (or one way and back). Escape cancels."));

    // A modifier tapped twice ("ctrl ctrl") is spotted the way the main
    // window spots it, on this field's own key events.
    auto* taps = new ModifierTaps(this);
    taps->watch(this);

    connect(taps, &ModifierTaps::doubleTapped, this, [this](Qt::Key key) {
        if (hasFocus()) {
            Q_EMIT captured(QKeyCombination(key));
        }
    });
}

KeyCapture::~KeyCapture() = default;

QSize KeyCapture::sizeHint() const
{
    return {320, kCaptureHeight};
}

bool KeyCapture::event(QEvent* event)
{
    // Every key is the one being recorded, Ctrl+S and Tab included.
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }

    return QWidget::event(event);
}

void KeyCapture::keyPressEvent(QKeyEvent* event)
{
    event->accept();

    if (event->isAutoRepeat()) {
        return;
    }

    if (event->key() == Qt::Key_Escape && (event->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier) {
        Q_EMIT cancelled();
        return;
    }

    // A lone modifier waits for the key it goes with (or a second tap).
    if (const auto key = boundKeyOf(*event)) {
        Q_EMIT captured(*key);
    }
}

void KeyCapture::keyReleaseEvent(QKeyEvent* event)
{
    event->accept();
}

void KeyCapture::focusOutEvent(QFocusEvent* event)
{
    QWidget::focusOutEvent(event);
    Q_EMIT cancelled();
}

bool KeyCapture::focusNextPrevChild(bool /*next*/)
{
    // Tab is a key like any other here.
    return false;
}

void KeyCapture::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(QPen(theme::color(theme::kAccent), 1.5));
    painter.setBrush(theme::color(theme::kBgCard));
    painter.drawRoundedRect(box, 6, 6);
    painter.setFont(theme::uiFont(theme::kUiTextPx));
    painter.setPen(theme::color(theme::kTextMuted));
    painter.drawText(rect().adjusted(12, 0, -12, 0), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Press a key or middle-drag…  (Escape cancels)"));
}

void KeyCapture::mousePressEvent(QMouseEvent* event)
{
    event->accept();

    if (event->button() == Qt::MiddleButton) {
        m_gesturing = true;
        m_gesture.start(event->position());
    }
}

void KeyCapture::mouseMoveEvent(QMouseEvent* event)
{
    event->accept();

    // The press grabs the pointer, so the drag may leave the field.
    if (m_gesturing && event->buttons().testFlag(Qt::MiddleButton)) {
        m_gesture.move(event->position());
    }
}

void KeyCapture::mouseReleaseEvent(QMouseEvent* event)
{
    event->accept();

    if (event->button() != Qt::MiddleButton || !m_gesturing) {
        return;
    }

    m_gesturing = false;
    m_gesture.move(event->position());

    // A click or a path that is no gesture keeps waiting.
    if (const auto gesture = m_gesture.gesture()) {
        Q_EMIT captured(config::gestureKey(*gesture));
    }
}

KeyBindingsWindow::KeyBindingsWindow(SettingsStore& store, QWidget* parent)
    : QWidget(parent, Qt::Window)
    , m_store(store)
    , m_filter(makeField(QStringLiteral("Search actions and keys"), QStringLiteral("Words of an action's name, or a key like “ctrl+t”")))
    , m_list(new QListWidget())
    , m_newShortcut(new TextButton(QStringLiteral("New Shortcut"), TextButton::Kind::Normal))
    , m_removeShortcut(new TextButton(QStringLiteral("Remove Shortcut"), TextButton::Kind::Normal))
    , m_pages(new QStackedWidget())
    , m_title(makeLabel(QString(), theme::kText, theme::kUiTitlePx, QFont::DemiBold))
    , m_doc(makeLabel(QString(), theme::kTextMuted))
    , m_chips(new QWidget())
    , m_chipRow(new QHBoxLayout(m_chips))
    , m_addKey(new TextButton(QStringLiteral("Add Key"), TextButton::Kind::Normal))
    , m_reset(new TextButton(QStringLiteral("Reset to Default"), TextButton::Kind::Flat))
    , m_capture(new KeyCapture())
    , m_commandPanel(new QWidget())
    , m_run(new CheckBox(QStringLiteral("A shell command")))
    , m_layout(new CheckBox(QStringLiteral("A new tab with a layout")))
    , m_combo(new CheckBox(QStringLiteral("A combo")))
    , m_kindPages(new QStackedWidget())
    , m_shell(makeField(QStringLiteral("git status"), QString()))
    , m_enter(new CheckBox(QStringLiteral("Press Enter after typing it")))
    , m_layouts(new QListWidget())
    , m_comboField(new ComboField([this] { return layoutIds(); }))
    , m_status(makeLabel(QString(), theme::kTextMuted))
    , m_shortcutsCard(new TextButton(QStringLiteral("Shortcuts"), TextButton::Kind::Flat))
    , m_defaults(new TextButton(QStringLiteral("Restore Defaults"), TextButton::Kind::Flat))
    , m_revert(new TextButton(QStringLiteral("Revert"), TextButton::Kind::Normal))
    , m_save(new TextButton(QStringLiteral("Save"), TextButton::Kind::Primary))
{
    setWindowTitle(QStringLiteral("Matute Key Bindings"));
    resize(kWindowSize);
    setAttribute(Qt::WA_StyledBackground);
    setObjectName(QStringLiteral("keyBindings"));
    setStyleSheet(QStringLiteral("#keyBindings { background: %1; }").arg(theme::color(theme::kBgTerminal).name()));
    auto* notice = makeLabel(QStringLiteral("Pick an action or a shortcut on the left to change its keys."), theme::kTextMuted);
    notice->setAlignment(Qt::AlignCenter);
    m_pages->addWidget(buildEditor());
    m_pages->addWidget(notice);
    auto* body = new QHBoxLayout();
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(buildSidePanel());
    body->addWidget(m_pages, 1);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addLayout(body, 1);
    root->addWidget(buildBar());

    connect(m_filter, &QLineEdit::textChanged, this, &KeyBindingsWindow::applyFilter);

    connect(m_list, &QListWidget::currentItemChanged, this, [this](const QListWidgetItem* item) {
        if (m_syncing || item == nullptr) {
            return;
        }

        const int index = item->data(kRowIndexRole).toInt();

        switch (static_cast<RowKind>(item->data(kRowKindRole).toInt())) {
        case RowKind::Action:
            selectAction(static_cast<config::Action>(index));
            break;
        case RowKind::Shortcut:
            selectShortcut(index);
            break;
        case RowKind::Header:
            break;
        }
    });

    connect(m_newShortcut, &TextButton::clicked, this, &KeyBindingsWindow::addShortcut);
    connect(m_removeShortcut, &TextButton::clicked, this, &KeyBindingsWindow::removeShortcut);
    connect(m_addKey, &TextButton::clicked, this, &KeyBindingsWindow::startCapture);
    connect(m_reset, &TextButton::clicked, this, &KeyBindingsWindow::resetKeys);

    connect(m_capture, &KeyCapture::captured, this, [this](QKeyCombination key) {
        finishCapture();
        addKey(key);
    });

    connect(m_capture, &KeyCapture::cancelled, this, &KeyBindingsWindow::finishCapture);

    // The kinds: a shell command or a combo keeps what its field holds, a
    // layout starts with none chosen.
    connect(m_run, &CheckBox::clicked, this, [this] {
        if (const config::CustomShortcut* shortcut = currentShortcut(); shortcut != nullptr && shortcut->command.kind != Kind::Run) {
            setShortcutCommand(Kind::Run, m_shell->text());
        }
    });

    connect(m_layout, &CheckBox::clicked, this, [this] {
        if (const config::CustomShortcut* shortcut = currentShortcut(); shortcut != nullptr && shortcut->command.kind != Kind::Layout) {
            setShortcutCommand(Kind::Layout, QString());
        }
    });

    connect(m_combo, &CheckBox::clicked, this, [this] {
        if (const config::CustomShortcut* shortcut = currentShortcut(); shortcut != nullptr && shortcut->command.kind != Kind::Combo) {
            setShortcutCommand(Kind::Combo, m_comboField->text());
        }
    });

    connect(m_shell, &QLineEdit::textEdited, this, [this](const QString& text) {
        setShortcutCommand(Kind::Run, text);
    });

    connect(m_comboField, &QLineEdit::textEdited, this, [this](const QString& text) {
        setShortcutCommand(Kind::Combo, text);
    });

    connect(m_enter, &CheckBox::clicked, this, &KeyBindingsWindow::setShortcutEnter);

    connect(m_layouts, &QListWidget::currentItemChanged, this, [this](const QListWidgetItem* item) {
        if (!m_syncing && item != nullptr) {
            setShortcutCommand(Kind::Layout, item->text());
        }
    });

    connect(m_shortcutsCard, &TextButton::clicked, this, [this] {
        showShortcuts();
    });

    connect(m_defaults, &TextButton::clicked, this, &KeyBindingsWindow::restoreDefaults);
    connect(m_revert, &TextButton::clicked, this, &KeyBindingsWindow::revert);

    connect(m_save, &TextButton::clicked, this, [this] {
        save();
    });

    connect(&m_store, &SettingsStore::fileReloaded, this, &KeyBindingsWindow::onFileReloaded);
    auto* saveShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_S), this);

    connect(saveShortcut, &QShortcut::activated, this, [this] {
        save();
    });

    auto* closeShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_W), this);
    connect(closeShortcut, &QShortcut::activated, this, &QWidget::close);
    loadFromStore();
}

KeyBindingsWindow::~KeyBindingsWindow() = default;

QWidget* KeyBindingsWindow::buildSidePanel()
{
    QWidget* panel = makeSidebarPanel(QStringLiteral("border-right"));
    panel->setFixedWidth(kSidePanelWidth);

    styleList(m_list, false);
    m_list->setItemDelegate(new RowDelegate(m_list));
    m_list->setUniformItemSizes(false);
    m_newShortcut->setToolTip(QStringLiteral("A key of your own that types a shell command or opens a layout"));
    m_removeShortcut->setToolTip(QStringLiteral("Remove this shortcut (nothing is written until Save)"));
    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(6);
    buttons->addWidget(m_newShortcut, 1);
    buttons->addWidget(m_removeShortcut, 1);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 8, 9, 10);
    layout->setSpacing(6);
    layout->addWidget(m_filter);
    layout->addWidget(m_list, 1);
    layout->addLayout(buttons);
    return panel;
}

QWidget* KeyBindingsWindow::buildEditor()
{
    auto* page = new QWidget();
    m_doc->setWordWrap(true);
    m_chipRow->setContentsMargins(0, 0, 0, 0);
    m_chipRow->setSpacing(6);
    m_addKey->setToolTip(QStringLiteral("Records the next key you press (or a modifier tapped twice, or a middle-button gesture)"));
    m_capture->hide();
    auto* keyRow = new QHBoxLayout();
    keyRow->setSpacing(6);
    keyRow->addWidget(m_chips);
    keyRow->addWidget(m_addKey);
    keyRow->addWidget(m_reset);
    keyRow->addStretch(1);
    auto* keysHint = makeLabel(QStringLiteral("Click a key to remove it. A key taken from another action moves here."), theme::kTextMuted, theme::kUiSmallPx + 1);
    keysHint->setWordWrap(true);

    // What a custom shortcut runs: a shell command, a layout, or a combo.
    QFont shellFont = theme::terminalFont();
    shellFont.setPixelSize(theme::kUiTextPx);
    m_shell->setFont(shellFont);
    makeField(QStringLiteral("new-subtab => run claude"), QString(), m_comboField);
    m_comboField->setFont(withoutLigatures(shellFont));
    styleList(m_layouts, true);

    for (CheckBox* box : {m_run, m_layout, m_combo}) {
        box->setAutoExclusive(true);
    }

    auto* kinds = new QHBoxLayout();
    kinds->setContentsMargins(0, 0, 0, 0);
    kinds->setSpacing(20);
    kinds->addWidget(m_run);
    kinds->addWidget(m_layout);
    kinds->addWidget(m_combo);
    kinds->addStretch(1);
    m_combo->setToolTip(QStringLiteral("Several commands in a row, like a new subtab and then a program in it"));
    m_enter->setToolTip(QStringLiteral("Off: the command waits at the prompt, for you to finish it or press Enter yourself"));
    auto* shellHint = makeLabel(QStringLiteral("Typed into the focused pane, as if you had typed it."), theme::kTextMuted, theme::kUiSmallPx + 1);
    shellHint->setWordWrap(true);
    auto* shellPage = new QWidget();
    auto* shellLayout = new QVBoxLayout(shellPage);
    shellLayout->setContentsMargins(0, 0, 0, 0);
    shellLayout->setSpacing(8);
    shellLayout->addWidget(m_shell);
    shellLayout->addWidget(shellHint);
    shellLayout->addWidget(m_enter);
    shellLayout->addStretch(1);
    auto* comboHint = makeLabel(config::comboHelp(), theme::kTextMuted, theme::kUiSmallPx + 1);
    comboHint->setFont(withoutLigatures(comboHint->font()));
    comboHint->setWordWrap(true);
    auto* comboPage = new QWidget();
    auto* comboLayout = new QVBoxLayout(comboPage);
    comboLayout->setContentsMargins(0, 0, 0, 0);
    comboLayout->setSpacing(8);
    comboLayout->addWidget(m_comboField);
    comboLayout->addWidget(comboHint);
    comboLayout->addStretch(1);
    m_kindPages->addWidget(shellPage);
    m_kindPages->addWidget(m_layouts);
    m_kindPages->addWidget(comboPage);
    auto* commandLayout = new QVBoxLayout(m_commandPanel);
    commandLayout->setContentsMargins(0, 10, 0, 0);
    commandLayout->setSpacing(8);
    commandLayout->addWidget(makeLabel(QStringLiteral("What it runs"), theme::kTextMuted));
    commandLayout->addLayout(kinds);
    commandLayout->addWidget(m_kindPages, 1);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(20, 18, 20, 16);
    layout->setSpacing(8);
    layout->addWidget(m_title);
    layout->addWidget(m_doc);
    layout->addSpacing(10);
    layout->addWidget(makeLabel(QStringLiteral("Keys"), theme::kTextMuted));
    layout->addLayout(keyRow);
    layout->addWidget(m_capture);
    layout->addWidget(keysHint);
    layout->addWidget(m_commandPanel, 1);
    layout->addStretch(0);
    return page;
}

QWidget* KeyBindingsWindow::buildBar()
{
    QWidget* bar = makeSidebarPanel(QStringLiteral("border-top"));
    bar->setFixedHeight(kBarHeight);

    m_status->setWordWrap(true);
    m_shortcutsCard->setToolTip(QStringLiteral("Every key bound now, as saved, on one card"));
    m_defaults->setToolTip(QStringLiteral("Every action's default keys back; your own shortcuts stay (nothing is written until Save)"));
    m_revert->setToolTip(QStringLiteral("Back to the key bindings of the file"));
    m_save->setToolTip(QStringLiteral("Save to config.toml and apply  Ctrl+S"));
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(16, 0, 12, 0);
    layout->setSpacing(8);
    layout->addWidget(m_status, 1);
    layout->addWidget(m_shortcutsCard);
    layout->addWidget(m_defaults);
    layout->addWidget(m_revert);
    layout->addWidget(m_save);
    return bar;
}

void KeyBindingsWindow::showShortcuts(bool animate)
{
    // Over this window, without the card's Edit button (this is the editor).
    Overlay* card = createShortcutsDialog(this, {});
    card->open(animate);
}

const std::vector<QKeyCombination>& KeyBindingsWindow::keysOf(config::Action action) const
{
    return m_keys.at(static_cast<std::size_t>(action));
}

bool KeyBindingsWindow::hasUnsavedChanges() const
{
    return m_keys != m_savedKeys || m_shortcuts != m_savedShortcuts;
}

std::optional<config::Action> KeyBindingsWindow::selectedAction() const
{
    return m_action >= 0 ? std::optional(static_cast<config::Action>(m_action)) : std::nullopt;
}

std::optional<int> KeyBindingsWindow::selectedShortcut() const
{
    return m_shortcut >= 0 ? std::optional(m_shortcut) : std::nullopt;
}

void KeyBindingsWindow::selectAction(config::Action action)
{
    m_action = static_cast<int>(action);
    m_shortcut = -1;
    m_message.clear();
    finishCapture();
    refresh();
}

void KeyBindingsWindow::selectShortcut(int index)
{
    if (index < 0 || std::cmp_greater_equal(index, m_shortcuts.size())) {
        return;
    }

    m_action = -1;
    m_shortcut = index;
    m_message.clear();
    finishCapture();
    refresh();
}

std::vector<QKeyCombination>* KeyBindingsWindow::selectedKeys()
{
    if (m_action >= 0) {
        return &m_keys.at(static_cast<std::size_t>(m_action));
    }

    config::CustomShortcut* shortcut = currentShortcut();
    return shortcut != nullptr ? &shortcut->keys : nullptr;
}

config::CustomShortcut* KeyBindingsWindow::currentShortcut()
{
    return m_shortcut >= 0 && std::cmp_less(m_shortcut, m_shortcuts.size()) ? &m_shortcuts.at(static_cast<std::size_t>(m_shortcut)) : nullptr;
}

QString KeyBindingsWindow::takeKey(QKeyCombination key)
{
    QString from;

    for (std::size_t i = 0; i < m_keys.size(); ++i) {
        if (std::cmp_not_equal(i, m_action) && std::erase(m_keys.at(i), key) > 0) {
            from = config::actionSpec(static_cast<config::Action>(i)).label;
        }
    }

    for (std::size_t i = 0; i < m_shortcuts.size(); ++i) {
        if (std::cmp_not_equal(i, m_shortcut) && std::erase(m_shortcuts.at(i).keys, key) > 0) {
            from = shortcutName(m_shortcuts.at(i));
        }
    }

    return from;
}

bool KeyBindingsWindow::addKey(QKeyCombination key)
{
    std::vector<QKeyCombination>* keys = selectedKeys();

    if (keys == nullptr) {
        return false;
    }

    // Ctrl+? only arrives as Ctrl+Shift+?, so that is the key to bind.
    key = config::withNeededShift(key).value_or(key);
    m_messageIsError = true;

    // Only what the file can say back is kept (a key of another layout with
    // no US place has no name there).
    if (const auto written = config::parseKey(config::formatKey(key)); !written || *written != key) {
        m_message = QStringLiteral("This key can't be bound; try another.");
    } else if (const QString unsuitable = config::unsuitableKey(key); !unsuitable.isEmpty()) {
        m_message = QStringLiteral("%1: %2").arg(config::displayKey(key), unsuitable);
    } else if (std::ranges::find(*keys, key) != keys->end()) {
        m_message = QStringLiteral("%1 is already here.").arg(config::displayKey(key));
        m_messageIsError = false;
    } else if (std::cmp_greater_equal(keys->size(), config::kMaxKeysPerAction)) {
        m_message = QStringLiteral("%1 keys at most.").arg(config::kMaxKeysPerAction);
    } else {
        const QString from = takeKey(key);
        keys->push_back(key);
        m_message = from.isEmpty() ? QString() : QStringLiteral("%1 was on %2; it moved here.").arg(config::displayKey(key), from);
        m_messageIsError = false;
        refresh();
        return true;
    }

    refresh();
    return false;
}

void KeyBindingsWindow::removeKey(int index)
{
    std::vector<QKeyCombination>* keys = selectedKeys();

    if (keys == nullptr || index < 0 || std::cmp_greater_equal(index, keys->size())) {
        return;
    }

    keys->erase(std::next(keys->begin(), index));
    m_message.clear();
    refresh();
}

void KeyBindingsWindow::resetKeys()
{
    if (m_action < 0) {
        return;
    }

    std::vector<QKeyCombination>& keys = m_keys.at(static_cast<std::size_t>(m_action));
    keys.clear();
    QStringList moved;

    for (const QKeyCombination key : config::defaultKeys(static_cast<config::Action>(m_action))) {
        if (const QString from = takeKey(key); !from.isEmpty()) {
            moved.append(from);
        }

        keys.push_back(key);
    }

    m_message = moved.isEmpty() ? QString() : QStringLiteral("The default key was on %1; it moved back here.").arg(moved.join(QStringLiteral(", ")));
    m_messageIsError = false;
    refresh();
}

void KeyBindingsWindow::addShortcut()
{
    if (std::cmp_greater_equal(m_shortcuts.size(), config::kMaxCustomShortcuts)) {
        return;
    }

    m_shortcuts.push_back(config::CustomShortcut{});
    m_filter->clear();
    selectShortcut(static_cast<int>(m_shortcuts.size()) - 1);
    m_shell->setFocus();
}

void KeyBindingsWindow::removeShortcut()
{
    if (currentShortcut() == nullptr) {
        return;
    }

    m_shortcuts.erase(std::next(m_shortcuts.begin(), m_shortcut));
    m_message.clear();

    if (m_shortcuts.empty()) {
        m_shortcut = -1;
    } else {
        m_shortcut = std::min(m_shortcut, static_cast<int>(m_shortcuts.size()) - 1);
    }

    refresh();
}

void KeyBindingsWindow::setShortcutCommand(Kind kind, const QString& command)
{
    config::CustomShortcut* shortcut = currentShortcut();

    if (shortcut == nullptr || kind == Kind::Action) {
        return;
    }

    // Only a typed command can wait at the prompt; a layout keeps the
    // default, as the file reads it back.
    shortcut->command.kind = kind;
    shortcut->command.command = command;
    shortcut->command.enter = shortcut->command.enter || kind != Kind::Run;
    m_message.clear();
    refresh();
}

void KeyBindingsWindow::setShortcutEnter(bool enter)
{
    config::CustomShortcut* shortcut = currentShortcut();

    if (shortcut == nullptr || shortcut->command.kind != Kind::Run) {
        return;
    }

    shortcut->command.enter = enter;
    m_message.clear();
    refresh();
}

void KeyBindingsWindow::startCapture()
{
    if (selectedKeys() == nullptr) {
        return;
    }

    m_message.clear();
    refresh();
    m_capture->show();
    m_capture->setFocus(Qt::OtherFocusReason);
}

void KeyBindingsWindow::finishCapture()
{
    if (!m_capture->isVisible()) {
        return;
    }

    // Hidden first: losing focus cancels, which comes back here.
    m_capture->hide();

    if (isVisible()) {
        m_addKey->setFocus(Qt::OtherFocusReason);
    }
}

void KeyBindingsWindow::loadFromStore()
{
    const config::Settings& settings = m_store.settings();
    m_keys.clear();

    for (int index = 0; index < config::kActionCount; ++index) {
        m_keys.push_back(settings.keysFor(static_cast<config::Action>(index)));
    }

    m_shortcuts = settings.customShortcuts;
    m_savedKeys = m_keys;
    m_savedShortcuts = m_shortcuts;
    m_message.clear();

    if (std::cmp_greater_equal(m_shortcut, m_shortcuts.size())) {
        m_shortcut = -1;
    }

    rebuildList();
    refresh();
}

void KeyBindingsWindow::onFileReloaded()
{
    // Edits in progress stay; the layouts on offer may still have changed.
    if (hasUnsavedChanges()) {
        refresh();
    } else {
        loadFromStore();
    }
}

void KeyBindingsWindow::revert()
{
    loadFromStore();
}

void KeyBindingsWindow::restoreDefaults()
{
    for (int index = 0; index < config::kActionCount; ++index) {
        m_keys.at(static_cast<std::size_t>(index)) = config::defaultKeys(static_cast<config::Action>(index));
    }

    m_message.clear();
    refresh();
}

QStringList KeyBindingsWindow::layoutIds() const
{
    QStringList ids;

    for (const config::LayoutDefinition& layout : m_store.settings().layouts) {
        ids.append(layout.id);
    }

    return ids;
}

QString KeyBindingsWindow::problem() const
{
    const std::vector<config::LayoutDefinition>& layouts = m_store.settings().layouts;

    for (std::size_t i = 0; i < m_shortcuts.size(); ++i) {
        const config::CustomShortcut& shortcut = m_shortcuts.at(i);
        const QString which = QStringLiteral("Shortcut %1").arg(i + 1);

        if (shortcut.keys.empty()) {
            return which + QStringLiteral(" needs a key: Add Key.");
        }

        if (shortcut.command.kind == Kind::Combo) {
            if (shortcut.command.command.trimmed().isEmpty()) {
                return which + QStringLiteral(" needs its steps, like “new-subtab => run claude”.");
            }

            if (const QString wrong = config::comboProblem(shortcut.command.command, layoutIds()); !wrong.isEmpty()) {
                return QStringLiteral("%1: %2.").arg(which, wrong);
            }

            continue;
        }

        if (shortcut.command.command.trimmed().isEmpty()) {
            return which + (shortcut.command.kind == Kind::Run ? QStringLiteral(" needs a command to run.") : QStringLiteral(" needs a layout: pick one."));
        }

        if (shortcut.command.kind == Kind::Layout && std::ranges::find(layouts, shortcut.command.command, &config::LayoutDefinition::id) == layouts.end()) {
            return which + QStringLiteral(": there is no layout “%1”.").arg(shortcut.command.command);
        }
    }

    // Two owners of one key (Restore Defaults can bring a default key back
    // while a shortcut has it).
    std::map<int, QString> owners;

    const auto claim = [&owners](QKeyCombination key, const QString& name) -> QString {
        const auto [owner, added] = owners.emplace(key.toCombined(), name);
        return added ? QString() : QStringLiteral("%1 is on both %2 and %3.").arg(config::displayKey(key), owner->second, name);
    };

    for (std::size_t i = 0; i < m_keys.size(); ++i) {
        for (const QKeyCombination key : m_keys.at(i)) {
            if (QString clash = claim(key, config::actionSpec(static_cast<config::Action>(i)).label); !clash.isEmpty()) {
                return clash;
            }
        }
    }

    for (const config::CustomShortcut& shortcut : m_shortcuts) {
        for (const QKeyCombination key : shortcut.keys) {
            if (QString clash = claim(key, shortcutName(shortcut)); !clash.isEmpty()) {
                return clash;
            }
        }
    }

    return {};
}

bool KeyBindingsWindow::save()
{
    if (const QString wrong = problem(); !wrong.isEmpty()) {
        m_message = wrong;
        m_messageIsError = true;
        refresh();
        return false;
    }

    // Every action as edited; setKeyBindings writes only what differs from
    // the defaults.
    std::map<config::Action, std::vector<QKeyCombination>> keys;

    for (int index = 0; index < config::kActionCount; ++index) {
        keys.emplace(static_cast<config::Action>(index), m_keys.at(static_cast<std::size_t>(index)));
    }

    const QString base = m_store.text().isEmpty() ? config::newFileTemplate() : m_store.text();
    const std::expected<QString, QString> text = config::setKeyBindings(base, keys, m_shortcuts);

    if (!text) {
        m_message = text.error();
        m_messageIsError = true;
        refresh();
        return false;
    }

    // Nothing to write when the file already reads that way (the defaults
    // with no file yet: none is made for them).
    const bool unchanged = m_store.text().isEmpty() ? *text == base : *text == m_store.text();

    if (!unchanged) {
        if (const auto saved = m_store.save(*text); !saved) {
            m_message = saved.error();
            m_messageIsError = true;
            refresh();
            return false;
        }
    }

    loadFromStore();
    return true;
}

QString KeyBindingsWindow::status() const
{
    return m_status->text();
}

void KeyBindingsWindow::rebuildList()
{
    const bool syncing = std::exchange(m_syncing, true);
    m_list->clear();

    const auto header = [this](const QString& title) {
        auto* item = new QListWidgetItem(title, m_list);
        item->setData(kRowKindRole, static_cast<int>(RowKind::Header));
        item->setFlags(Qt::NoItemFlags);
    };

    // The actions as the Keyboard Shortcuts card groups them.
    for (const HelpSection& section : helpSections()) {
        std::vector<Action> actions;

        for (const HelpRow& row : section.rows) {
            actions.insert(actions.end(), row.actions.begin(), row.actions.end());
        }

        if (actions.empty()) {
            continue;
        }

        header(section.title);

        for (const Action action : actions) {
            auto* item = new QListWidgetItem(config::actionSpec(action).label, m_list);
            item->setData(kRowKindRole, static_cast<int>(RowKind::Action));
            item->setData(kRowIndexRole, static_cast<int>(action));
        }
    }

    header(QStringLiteral("Your shortcuts"));

    for (std::size_t i = 0; i < m_shortcuts.size(); ++i) {
        auto* item = new QListWidgetItem(m_list);
        item->setData(kRowKindRole, static_cast<int>(RowKind::Shortcut));
        item->setData(kRowIndexRole, static_cast<int>(i));
    }

    m_syncing = syncing;
    applyFilter();
}

void KeyBindingsWindow::applyFilter()
{
    const QStringList words = m_filter->text().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QListWidgetItem* header = nullptr;
    bool headerUsed = false;

    // A section title shows while any of its rows does.
    const auto closeSection = [&] {
        if (header != nullptr) {
            header->setHidden(!headerUsed && !words.isEmpty());
        }
    };

    for (int row = 0; row < m_list->count(); ++row) {
        QListWidgetItem* item = m_list->item(row);

        if (static_cast<RowKind>(item->data(kRowKindRole).toInt()) == RowKind::Header) {
            closeSection();
            header = item;
            headerUsed = false;
            continue;
        }

        // Words match the label or the keys, as shown ("PgDn") or as the
        // file writes them ("pagedown", "ctrl ctrl").
        const QString haystack = QStringList{item->text(), item->data(kKeysRole).toString(), item->data(kFileKeysRole).toString()}.join(QLatin1Char(' '));

        const bool shown = std::ranges::all_of(words, [&haystack](const QString& word) {
            return haystack.contains(word, Qt::CaseInsensitive);
        });

        item->setHidden(!shown);
        headerUsed = headerUsed || shown;
    }

    closeSection();
}

void KeyBindingsWindow::fillLayouts()
{
    const config::CustomShortcut* shortcut = currentShortcut();
    const bool syncing = std::exchange(m_syncing, true);
    m_layouts->clear();

    for (const config::LayoutDefinition& layout : m_store.settings().layouts) {
        auto* item = new QListWidgetItem(layout.id, m_layouts);

        if (shortcut != nullptr && shortcut->command.kind == Kind::Layout && shortcut->command.command == layout.id) {
            m_layouts->setCurrentItem(item);
        }
    }

    m_syncing = syncing;
}

void KeyBindingsWindow::refresh()
{
    m_syncing = true;

    // Rows of shortcuts added or removed: the list anew.
    int shortcutRows = 0;

    for (int row = 0; row < m_list->count(); ++row) {
        shortcutRows += static_cast<RowKind>(m_list->item(row)->data(kRowKindRole).toInt()) == RowKind::Shortcut ? 1 : 0;
    }

    if (std::cmp_not_equal(shortcutRows, m_shortcuts.size())) {
        rebuildList();
        m_syncing = true;
    }

    // Each row's label and keys, and the selected one.
    QListWidgetItem* selected = nullptr;
    bool filterStale = false;

    for (int row = 0; row < m_list->count(); ++row) {
        QListWidgetItem* item = m_list->item(row);
        const int index = item->data(kRowIndexRole).toInt();
        std::vector<QKeyCombination> keys;
        bool changed = false;

        switch (static_cast<RowKind>(item->data(kRowKindRole).toInt())) {
        case RowKind::Header:
            continue;
        case RowKind::Action: {
            const auto action = static_cast<config::Action>(index);
            keys = keysOf(action);
            changed = keys != config::defaultKeys(action);
            selected = index == m_action ? item : selected;
            break;
        }
        case RowKind::Shortcut: {
            const config::CustomShortcut& shortcut = m_shortcuts.at(static_cast<std::size_t>(index));
            keys = shortcut.keys;
            changed = true;

            if (const QString label = config::describeCustomShortcut(shortcut); item->text() != label) {
                item->setText(label);
                filterStale = true;
            }

            selected = index == m_shortcut ? item : selected;
            break;
        }
        }

        const QString text = keysText(keys);

        if (item->data(kKeysRole).toString() != text) {
            item->setData(kKeysRole, text);
            item->setData(kFileKeysRole, fileKeysText(keys));
            filterStale = true;
        }

        item->setData(kChangedRole, changed);
    }

    if (filterStale && !m_filter->text().isEmpty()) {
        applyFilter();
    }

    m_list->setCurrentItem(selected);

    if (selected != nullptr) {
        m_list->scrollToItem(selected);
    }

    // The editor: the selection's name, its keys as buttons that remove
    // them, and (a shortcut) what it runs.
    const std::vector<QKeyCombination>* keys = selectedKeys();
    config::CustomShortcut* shortcut = currentShortcut();
    m_pages->setCurrentIndex(keys != nullptr ? 0 : 1);

    // The old chips go once control is back in the event loop: one of them
    // may be the button whose click got here.
    while (m_chipRow->count() > 0) {
        const std::unique_ptr<QLayoutItem> old(m_chipRow->takeAt(0));

        if (QWidget* widget = old->widget()) {
            widget->hide();
            widget->deleteLater();
        }
    }

    if (keys != nullptr) {
        if (m_action >= 0) {
            const config::ActionSpec& spec = config::actionSpec(static_cast<config::Action>(m_action));
            const std::vector<QKeyCombination> defaults = config::defaultKeys(spec.action);
            m_title->setText(spec.label);
            m_doc->setText(spec.doc.isEmpty() ? QStringLiteral("An action of Matute's own.") : QString(spec.doc));
            m_reset->setVisible(true);
            m_reset->setEnabled(*keys != defaults);
            m_reset->setToolTip(defaults.empty() ? QStringLiteral("No key by default") : QStringLiteral("Back to %1").arg(keysText(defaults)));
        } else {
            m_title->setText(QStringLiteral("Your Shortcut"));
            m_doc->setText(QStringLiteral("Types a shell command into the focused pane, opens a new tab with one of your layouts, or runs a combo of several commands."));
            m_reset->setVisible(false);
        }

        for (std::size_t i = 0; i < keys->size(); ++i) {
            auto* chip = new TextButton(config::displayKey(keys->at(i)) + QStringLiteral("  ✕"), TextButton::Kind::Normal);
            chip->setToolTip(QStringLiteral("Remove this key"));
            m_chipRow->addWidget(chip);

            connect(chip, &TextButton::clicked, this, [this, index = static_cast<int>(i)] {
                removeKey(index);
            });
        }

        if (keys->empty()) {
            m_chipRow->addWidget(makeLabel(QStringLiteral("No key"), theme::kTextMuted));
        }

        m_addKey->setEnabled(std::cmp_less(keys->size(), config::kMaxKeysPerAction));
    }

    m_commandPanel->setVisible(shortcut != nullptr);

    if (shortcut != nullptr) {
        const bool run = shortcut->command.kind == Kind::Run;
        const bool layout = shortcut->command.kind == Kind::Layout;
        m_run->setChecked(run);
        m_layout->setChecked(layout);
        m_combo->setChecked(!run && !layout);
        m_layout->setEnabled(!m_store.settings().layouts.empty() || layout);
        m_layout->setToolTip(m_store.settings().layouts.empty() ? QStringLiteral("You have no layouts yet (Layouts… in the main menu)") : QString());

        // Pages: 0 = shell command, 1 = layouts, 2 = combo.
        int page = 2;

        if (run || layout) {
            page = run ? 0 : 1;
        }

        m_kindPages->setCurrentIndex(page);

        if (run) {
            setFieldText(m_shell, shortcut->command.command);
            m_enter->setChecked(shortcut->command.enter);
        } else if (!layout) {
            setFieldText(m_comboField, shortcut->command.command);
        }

        fillLayouts();
    }

    m_newShortcut->setEnabled(std::cmp_less(m_shortcuts.size(), config::kMaxCustomShortcuts));
    m_removeShortcut->setEnabled(shortcut != nullptr);

    const bool defaults = std::ranges::all_of(std::views::iota(0, config::kActionCount), [this](int index) {
        return m_keys.at(static_cast<std::size_t>(index)) == config::defaultKeys(static_cast<config::Action>(index));
    });

    m_defaults->setEnabled(!defaults);
    m_revert->setEnabled(hasUnsavedChanges());
    m_save->setEnabled(hasUnsavedChanges());

    // The bar: what the last edit or save said, else what is in the way of
    // the next save.
    const QString wrong = problem();
    QString status = m_message;
    bool error = m_messageIsError;

    if (status.isEmpty() && !wrong.isEmpty()) {
        status = wrong;
        error = true;
    }

    if (status.isEmpty()) {
        status = hasUnsavedChanges() ? QStringLiteral("Unsaved changes") : QStringLiteral("Keys that go to Matute, never to the terminal.");
    }

    m_status->setText(status);
    setLabelColor(*m_status, error ? theme::kDanger : theme::kTextMuted);
    m_syncing = false;
}

void KeyBindingsWindow::closeEvent(QCloseEvent* event)
{
    if (!hasUnsavedChanges()) {
        event->accept();
        return;
    }

    event->ignore();

    confirmDiscard(this, QStringLiteral("Your changes to the key bindings haven't been saved."), [this] {
        loadFromStore();
    });
}

} // namespace matute::client
