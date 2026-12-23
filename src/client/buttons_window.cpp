// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/buttons_window.h"

#include "client/controls.h"
#include "client/icon_picker.h"
#include "client/overlay.h"
#include "client/settings_store.h"
#include "client/tab_badge.h"
#include "client/theme.h"
#include "config/combo.h"
#include "config/config_file.h"
#include "config/tab_symbols.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QShortcut>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>

namespace matute::client {

namespace {

using Kind = config::ButtonDefinition::Kind;

constexpr QSize kWindowSize(720, 520);
constexpr int kSidePanelWidth = 250;
constexpr int kBarHeight = 52;

// Item data of a row of the Matute commands list: the button kind it
// stands for and its command (an action's name or a layout's id).
constexpr int kKindRole = Qt::UserRole;
constexpr int kCommandRole = Qt::UserRole + 1;

// The icon a new button starts with.
const QString kNewIcon = QStringLiteral("fa-play");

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
    // The symbols font after the UI font, so a row can start with its icon.
    QFont font = theme::uiFont(theme::kUiTextPx);
    QStringList families = font.families();
    families.append(QStringLiteral("Symbols Nerd Font Mono"));
    font.setFamilies(families);
    list->setFont(font);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);

    const QString frame = framed
        ? QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px; padding: 3px;").arg(theme::color(theme::kBgCard).name(), theme::color(theme::kBorder).name())
        : QStringLiteral("background: transparent; border: none;");

    list->setStyleSheet(QStringLiteral("QListWidget { %4 color: %1; outline: none; }"
                                       "QListWidget::item { padding: %5px 10px; border: none; border-radius: 6px; }"
                                       "QListWidget::item:hover { background: %2; }"
                                       "QListWidget::item:selected { background: %3; color: %1; }")
                            .arg(theme::color(theme::kText).name(), theme::color(theme::kBgHover).name(), theme::color(theme::kBgActive).name(), frame)
                            .arg(framed ? 5 : 8));
}

// Writes a field only when it shows something else, so the caret of a field
// being typed in stays where it is.
void setFieldText(QLineEdit* field, const QString& text)
{
    if (field->text() != text) {
        field->setText(text);
    }
}

// What a command does, as a button's row says it.
QString describe(const config::ButtonCommand& command)
{
    switch (command.kind) {
    case Kind::Action:
        if (const config::ActionSpec* spec = config::findAction(command.command)) {
            return spec->label;
        }

        break;
    case Kind::Layout:
        if (!command.command.isEmpty()) {
            return QStringLiteral("New Tab: %1").arg(command.command);
        }

        break;
    case Kind::Run:
    case Kind::Combo:
        if (!command.command.trimmed().isEmpty()) {
            return command.command.simplified();
        }

        break;
    }

    return QStringLiteral("Nothing yet");
}

// A button's icon as a list row shows it: the glyph or letter, or a dot for
// a value that can't be drawn.
QString iconText(const QString& icon)
{
    const std::optional<TabBadge> badge = iconBadge(config::parseTabSymbol(icon).value_or(QString()));
    return badge ? badge->text : QStringLiteral("·");
}

} // namespace

ButtonsWindow::ButtonsWindow(SettingsStore& store, QWidget* parent)
    : QWidget(parent, Qt::Window)
    , m_store(store)
    , m_list(new QListWidget())
    , m_new(new TextButton(QStringLiteral("New"), TextButton::Kind::Normal))
    , m_remove(new TextButton(QStringLiteral("Remove"), TextButton::Kind::Normal))
    , m_moveUp(new TextButton(QStringLiteral("Move Up"), TextButton::Kind::Normal))
    , m_moveDown(new TextButton(QStringLiteral("Move Down"), TextButton::Kind::Normal))
    , m_pages(new QStackedWidget())
    , m_icon(new TabIconField())
    , m_iconName(makeLabel(QString(), theme::kTextMuted))
    , m_onClick(new CheckBox(QStringLiteral("Click")))
    , m_onMiddle(new CheckBox(QStringLiteral("Middle click")))
    , m_none(new CheckBox(QStringLiteral("Nothing")))
    , m_matute(new CheckBox(QStringLiteral("A Matute command")))
    , m_run(new CheckBox(QStringLiteral("A shell command")))
    , m_combo(new CheckBox(QStringLiteral("A combo")))
    , m_kindPages(new QStackedWidget())
    , m_filter(makeField(QStringLiteral("Search commands"), QStringLiteral("Every action, and New Tab with each of your layouts")))
    , m_commands(new QListWidget())
    , m_shell(makeField(QStringLiteral("git status"), QString()))
    , m_enter(new CheckBox(QStringLiteral("Press Enter after typing it")))
    , m_comboField(new ComboField([this] { return layoutIds(); }))
    , m_status(makeLabel(QString(), theme::kTextMuted))
    , m_defaults(new TextButton(QStringLiteral("Restore Defaults"), TextButton::Kind::Flat))
    , m_revert(new TextButton(QStringLiteral("Revert"), TextButton::Kind::Normal))
    , m_save(new TextButton(QStringLiteral("Save"), TextButton::Kind::Primary))
{
    setWindowTitle(QStringLiteral("Matute Buttons"));
    resize(kWindowSize);
    setAttribute(Qt::WA_StyledBackground);
    setObjectName(QStringLiteral("buttons"));
    setStyleSheet(QStringLiteral("#buttons { background: %1; }").arg(theme::color(theme::kBgTerminal).name()));
    auto* notice = makeLabel(QStringLiteral("No buttons. “New” adds one to the title bar."), theme::kTextMuted);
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

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (!m_syncing) {
            setCurrentRow(row);
        }
    });

    connect(m_new, &TextButton::clicked, this, &ButtonsWindow::addButton);
    connect(m_remove, &TextButton::clicked, this, &ButtonsWindow::removeButton);

    connect(m_moveUp, &TextButton::clicked, this, [this] {
        moveButton(-1);
    });

    connect(m_moveDown, &TextButton::clicked, this, [this] {
        moveButton(1);
    });

    connect(m_icon, &TabIconField::clicked, this, [this] {
        openIconPicker();
    });

    // Which of the button's two commands the controls below edit.
    connect(m_onClick, &CheckBox::clicked, this, [this] {
        setEditingMiddle(false);
    });

    connect(m_onMiddle, &CheckBox::clicked, this, [this] {
        setEditingMiddle(true);
    });

    // The kinds: a shell command or a combo keeps what its field holds, a
    // Matute command starts with none chosen, and a middle click may run
    // nothing.
    connect(m_none, &CheckBox::clicked, this, &ButtonsWindow::clearMiddle);

    connect(m_matute, &CheckBox::clicked, this, [this] {
        if (const auto command = edited(); !command || (command->kind != Kind::Action && command->kind != Kind::Layout)) {
            setCommand(Kind::Action, QString());
        }
    });

    connect(m_combo, &CheckBox::clicked, this, [this] {
        if (const auto command = edited(); !command || command->kind != Kind::Combo) {
            setCommand(Kind::Combo, m_comboField->text());
        }
    });

    connect(m_comboField, &QLineEdit::textEdited, this, [this](const QString& text) {
        setCommand(Kind::Combo, text);
    });

    connect(m_run, &CheckBox::clicked, this, [this] {
        if (const auto command = edited(); !command || command->kind != Kind::Run) {
            setCommand(Kind::Run, m_shell->text());
        }
    });

    connect(m_filter, &QLineEdit::textEdited, this, [this] {
        fillCommands();
    });

    connect(m_commands, &QListWidget::currentItemChanged, this, [this](const QListWidgetItem* item) {
        if (!m_syncing && item != nullptr) {
            setCommand(static_cast<Kind>(item->data(kKindRole).toInt()), item->data(kCommandRole).toString());
        }
    });

    connect(m_shell, &QLineEdit::textEdited, this, [this](const QString& text) {
        setCommand(Kind::Run, text);
    });

    connect(m_enter, &CheckBox::clicked, this, &ButtonsWindow::setPressEnter);
    connect(m_defaults, &TextButton::clicked, this, &ButtonsWindow::restoreDefaults);
    connect(m_revert, &TextButton::clicked, this, &ButtonsWindow::revert);

    connect(m_save, &TextButton::clicked, this, [this] {
        save();
    });

    connect(&m_store, &SettingsStore::fileReloaded, this, &ButtonsWindow::onFileReloaded);
    auto* saveShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_S), this);

    connect(saveShortcut, &QShortcut::activated, this, [this] {
        save();
    });

    auto* closeShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_W), this);
    connect(closeShortcut, &QShortcut::activated, this, &QWidget::close);
    loadFromStore();
}

ButtonsWindow::~ButtonsWindow() = default;

QWidget* ButtonsWindow::buildSidePanel()
{
    QWidget* panel = makeSidebarPanel(QStringLiteral("border-right"));
    panel->setFixedWidth(kSidePanelWidth);

    styleList(m_list, false);
    m_new->setToolTip(QStringLiteral("A new button, after the others"));
    m_remove->setToolTip(QStringLiteral("Remove this button (nothing is written until Save)"));
    m_moveUp->setToolTip(QStringLiteral("Further left in the title bar"));
    m_moveDown->setToolTip(QStringLiteral("Further right in the title bar"));
    auto* moves = new QHBoxLayout();
    moves->setSpacing(6);
    moves->addWidget(m_moveUp, 1);
    moves->addWidget(m_moveDown, 1);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 8, 9, 10);
    layout->setSpacing(6);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_new);
    layout->addLayout(moves);
    layout->addWidget(m_remove);
    return panel;
}

QWidget* ButtonsWindow::buildEditor()
{
    auto* page = new QWidget();
    m_icon->setToolTip(QStringLiteral("Choose the button's icon"));
    QFont shellFont = theme::terminalFont();
    shellFont.setPixelSize(theme::kUiTextPx);
    m_shell->setFont(shellFont);
    makeField(QStringLiteral("new-subtab => run claude"), QString(), m_comboField);
    m_comboField->setFont(withoutLigatures(shellFont));
    styleList(m_commands, true);

    // One of each row is always checked (each row has its own parent).
    for (CheckBox* box : {m_onClick, m_onMiddle, m_none, m_matute, m_run, m_combo}) {
        box->setAutoExclusive(true);
    }

    m_onMiddle->setToolTip(QStringLiteral("What a middle click on the button runs, if anything"));
    auto* targets = new QWidget();
    auto* targetRow = new QHBoxLayout(targets);
    targetRow->setContentsMargins(0, 0, 0, 0);
    targetRow->setSpacing(20);
    targetRow->addWidget(m_onClick);
    targetRow->addWidget(m_onMiddle);
    targetRow->addStretch(1);

    auto* iconRow = new QHBoxLayout();
    iconRow->setSpacing(10);
    iconRow->addWidget(m_icon);
    iconRow->addWidget(m_iconName, 1);
    auto* kinds = new QWidget();
    auto* kindRow = new QHBoxLayout(kinds);
    kindRow->setContentsMargins(0, 0, 0, 0);
    kindRow->setSpacing(20);
    kindRow->addWidget(m_run);
    kindRow->addWidget(m_matute);
    kindRow->addWidget(m_combo);
    kindRow->addWidget(m_none);
    kindRow->addStretch(1);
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
    auto* matutePage = new QWidget();
    auto* matuteLayout = new QVBoxLayout(matutePage);
    matuteLayout->setContentsMargins(0, 0, 0, 0);
    matuteLayout->setSpacing(8);
    matuteLayout->addWidget(m_filter);
    matuteLayout->addWidget(m_commands, 1);
    m_kindPages->addWidget(shellPage);
    m_kindPages->addWidget(matutePage);

    // A middle click that runs nothing has nothing to set.
    m_kindPages->addWidget(new QWidget());
    m_combo->setToolTip(QStringLiteral("Several commands in a row, like a new subtab and then a program in it"));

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
    m_kindPages->addWidget(comboPage);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(20, 18, 20, 16);
    layout->setSpacing(8);
    layout->addWidget(makeLabel(QStringLiteral("Icon"), theme::kTextMuted));
    layout->addLayout(iconRow);
    layout->addSpacing(10);
    layout->addWidget(makeLabel(QStringLiteral("What it runs, on a"), theme::kTextMuted));
    layout->addWidget(targets);
    layout->addWidget(kinds);
    layout->addWidget(m_kindPages, 1);
    return page;
}

QWidget* ButtonsWindow::buildBar()
{
    QWidget* bar = makeSidebarPanel(QStringLiteral("border-top"));
    bar->setFixedHeight(kBarHeight);

    m_status->setWordWrap(true);
    m_defaults->setToolTip(QStringLiteral("The buttons Matute starts with: Go Back, New Tab, New Subtab, Split Down and Split Right (nothing is written until Save)"));
    m_revert->setToolTip(QStringLiteral("Back to the buttons of the file"));
    m_save->setToolTip(QStringLiteral("Save to config.toml and apply  Ctrl+S"));
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(16, 0, 12, 0);
    layout->setSpacing(8);
    layout->addWidget(m_status, 1);
    layout->addWidget(m_defaults);
    layout->addWidget(m_revert);
    layout->addWidget(m_save);
    return bar;
}

config::ButtonDefinition* ButtonsWindow::current()
{
    return m_current >= 0 && std::cmp_less(m_current, m_buttons.size()) ? &m_buttons.at(static_cast<std::size_t>(m_current)) : nullptr;
}

QString ButtonsWindow::status() const
{
    return m_status->text();
}

void ButtonsWindow::setCurrentRow(int row)
{
    m_current = m_buttons.empty() ? -1 : std::clamp(row, 0, static_cast<int>(m_buttons.size()) - 1);
    m_filter->clear();
    refresh();
}

void ButtonsWindow::loadFromStore()
{
    m_buttons = m_store.settings().buttons;
    m_saved = m_buttons;
    m_message.clear();
    setCurrentRow(std::max(m_current, 0));
}

void ButtonsWindow::onFileReloaded()
{
    // Edits in progress stay; the layouts on offer may still have changed.
    if (hasUnsavedChanges()) {
        refresh();
    } else {
        loadFromStore();
    }
}

void ButtonsWindow::addButton()
{
    if (std::cmp_greater_equal(m_buttons.size(), config::kMaxButtons)) {
        return;
    }

    m_buttons.push_back(config::ButtonDefinition{.icon = kNewIcon, .kind = Kind::Run, .command = {}, .enter = true, .middle = {}});
    m_message.clear();
    m_editMiddle = false;
    setCurrentRow(static_cast<int>(m_buttons.size()) - 1);
    m_shell->setFocus();
}

void ButtonsWindow::removeButton()
{
    if (current() == nullptr) {
        return;
    }

    m_buttons.erase(std::next(m_buttons.begin(), m_current));
    m_message.clear();
    setCurrentRow(m_current);
}

void ButtonsWindow::moveButton(int delta)
{
    const int target = m_current + delta;

    if (current() == nullptr || target < 0 || std::cmp_greater_equal(target, m_buttons.size())) {
        return;
    }

    std::swap(m_buttons.at(static_cast<std::size_t>(m_current)), m_buttons.at(static_cast<std::size_t>(target)));
    m_message.clear();
    m_current = target;
    refresh();
}

void ButtonsWindow::setIcon(const QString& value)
{
    if (config::ButtonDefinition* button = current()) {
        button->icon = value;
        m_message.clear();
        refresh();
    }
}

std::optional<config::ButtonCommand> ButtonsWindow::edited()
{
    const config::ButtonDefinition* button = current();

    if (button == nullptr) {
        return std::nullopt;
    }

    return m_editMiddle ? button->middle : std::optional{button->click()};
}

void ButtonsWindow::setCommand(Kind kind, const QString& command)
{
    config::ButtonDefinition* button = current();

    if (button == nullptr) {
        return;
    }

    // Only a typed command can wait for Enter.
    const bool enter = kind != Kind::Run || edited().value_or(config::ButtonCommand{}).enter;

    if (m_editMiddle) {
        button->middle = config::ButtonCommand{.kind = kind, .command = command, .enter = enter};
    } else {
        button->kind = kind;
        button->command = command;
        button->enter = enter;
    }

    m_message.clear();
    refresh();
}

void ButtonsWindow::setPressEnter(bool enter)
{
    config::ButtonDefinition* button = current();
    const auto command = edited();

    if (button == nullptr || !command || command->kind != Kind::Run) {
        return;
    }

    if (!m_editMiddle) {
        button->enter = enter;
    } else if (button->middle) {
        button->middle->enter = enter;
    }

    m_message.clear();
    refresh();
}

void ButtonsWindow::setEditingMiddle(bool middle)
{
    m_editMiddle = middle;
    m_filter->clear();
    refresh();
}

void ButtonsWindow::clearMiddle()
{
    if (config::ButtonDefinition* button = current(); button != nullptr && m_editMiddle) {
        button->middle.reset();
        m_message.clear();
        refresh();
    }
}

void ButtonsWindow::revert()
{
    loadFromStore();
}

void ButtonsWindow::restoreDefaults()
{
    m_buttons = config::Settings().buttons;
    m_message.clear();
    setCurrentRow(0);
}

QStringList ButtonsWindow::layoutIds() const
{
    QStringList ids;

    for (const config::LayoutDefinition& layout : m_store.settings().layouts) {
        ids.append(layout.id);
    }

    return ids;
}

QString ButtonsWindow::problem() const
{
    const std::vector<config::LayoutDefinition>& layouts = m_store.settings().layouts;
    const QStringList ids = layoutIds();

    // What is wrong with a command, after `which` ("Button 2", "Button 2's
    // middle click"), or empty.
    const auto wrong = [&layouts, &ids](const QString& which, const config::ButtonCommand& command) -> QString {
        if (command.kind == Kind::Combo) {
            if (command.command.trimmed().isEmpty()) {
                return which + QStringLiteral(" needs its steps, like “new-subtab => run claude”.");
            }

            const QString problem = config::comboProblem(command.command, ids);
            return problem.isEmpty() ? QString() : QStringLiteral("%1: %2.").arg(which, problem);
        }

        if (command.command.trimmed().isEmpty()) {
            return which + (command.kind == Kind::Run ? QStringLiteral(" needs a command to run.") : QStringLiteral(" needs a command: pick one from the list."));
        }

        if (command.kind == Kind::Action && config::findAction(command.command) == nullptr) {
            return which + QStringLiteral(": there is no action “%1”.").arg(command.command);
        }

        if (command.kind == Kind::Layout && std::ranges::find(layouts, command.command, &config::LayoutDefinition::id) == layouts.end()) {
            return which + QStringLiteral(": there is no layout “%1”.").arg(command.command);
        }

        return {};
    };

    for (std::size_t i = 0; i < m_buttons.size(); ++i) {
        const config::ButtonDefinition& button = m_buttons.at(i);
        const QString which = QStringLiteral("Button %1").arg(i + 1);

        if (button.icon.isEmpty() || !config::parseTabSymbol(button.icon)) {
            return which + QStringLiteral(" needs an icon.");
        }

        if (const QString message = wrong(which, button.click()); !message.isEmpty()) {
            return message;
        }

        if (!button.middle) {
            continue;
        }

        if (const QString message = wrong(which + QStringLiteral("\u2019s middle click"), *button.middle); !message.isEmpty()) {
            return message;
        }
    }

    return {};
}

bool ButtonsWindow::save()
{
    const config::SettingSpec* spec = config::findSetting(u"interface", u"buttons");

    if (const QString wrong = problem(); !wrong.isEmpty() || spec == nullptr) {
        m_message = wrong;
        refresh();
        return false;
    }

    config::Settings settings = m_store.settings();
    settings.buttons = m_buttons;
    const QString base = m_store.text().isEmpty() ? config::newFileTemplate() : m_store.text();
    std::expected<QString, QString> text = std::unexpected(QString());

    // The default buttons aren't written down: the setting is taken out of
    // the file instead, so the row keeps following Matute's defaults when a
    // later version changes them. A file that can't lose the line (an inline
    // table) gets the list like any other.
    if (m_buttons == config::Settings().buttons) {
        text = config::unsetSetting(m_store.text(), *spec);
    }

    if (!text) {
        text = config::setSetting(base, *spec, settings);
    }

    if (!text) {
        m_message = text.error();
        refresh();
        return false;
    }

    // Nothing to write when the file already reads that way (the defaults
    // with no file yet: none is made for them).
    if (*text != m_store.text()) {
        if (const auto saved = m_store.save(*text); !saved) {
            m_message = saved.error();
            refresh();
            return false;
        }
    }

    // What the file now reads as (the same buttons, unless it was laid out
    // in a way the value couldn't be replaced in).
    loadFromStore();
    return true;
}

Overlay* ButtonsWindow::openIconPicker(bool animate)
{
    if (current() == nullptr) {
        return nullptr;
    }

    const auto chosen = [this](const QString& value) {
        setIcon(value);
    };

    Overlay* dialog = createIconPickerDialog(this, QStringLiteral("Button Icon"), current()->icon, chosen, false);
    dialog->open(animate);
    return dialog;
}

void ButtonsWindow::fillCommands()
{
    const std::optional<config::ButtonCommand> button = edited();
    const QStringList words = m_filter->text().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const bool syncing = std::exchange(m_syncing, true);
    m_commands->clear();

    // A row for a command, selected when it is the button's own.
    const auto add = [&](Kind kind, const QString& command, const QString& label) {
        const bool matches = std::ranges::all_of(words, [&label](const QString& word) {
            return label.contains(word, Qt::CaseInsensitive);
        });

        if (!matches) {
            return;
        }

        auto* item = new QListWidgetItem(label, m_commands);
        item->setData(kKindRole, static_cast<int>(kind));
        item->setData(kCommandRole, command);

        if (button && button->kind == kind && button->command == command) {
            m_commands->setCurrentItem(item);
        }
    };

    for (const config::ActionSpec& spec : config::actionSpecs()) {
        add(Kind::Action, spec.name, spec.label);
    }

    for (const config::LayoutDefinition& layout : m_store.settings().layouts) {
        add(Kind::Layout, layout.id, QStringLiteral("New Tab: %1").arg(layout.id));
    }

    // The button's own command in view, whatever the list's length.
    if (QListWidgetItem* chosen = m_commands->currentItem()) {
        m_commands->scrollToItem(chosen, QAbstractItemView::PositionAtCenter);
    }

    m_syncing = syncing;
}

void ButtonsWindow::refresh()
{
    m_syncing = true;

    // The list: one row per button, its icon then what it does.
    // takeItem hands the row over; the unique_ptr frees it.
    while (m_list->count() > static_cast<int>(m_buttons.size())) {
        const std::unique_ptr<QListWidgetItem> dropped(m_list->takeItem(m_list->count() - 1));
    }

    for (std::size_t i = 0; i < m_buttons.size(); ++i) {
        const int row = static_cast<int>(i);
        const QString text = iconText(m_buttons.at(i).icon) + QStringLiteral("   ") + describe(m_buttons.at(i).click());

        if (row >= m_list->count()) {
            m_list->addItem(text);
        } else if (m_list->item(row)->text() != text) {
            m_list->item(row)->setText(text);
        }
    }

    m_list->setCurrentRow(m_current);
    const config::ButtonDefinition* button = current();
    m_pages->setCurrentIndex(button != nullptr ? 0 : 1);

    if (button != nullptr) {
        // The command shown: the click's, or the middle click's (maybe none).
        const std::optional<config::ButtonCommand> command = edited();
        const bool run = command && command->kind == Kind::Run;
        const bool combo = command && command->kind == Kind::Combo;
        m_icon->setTabIcon(button->icon, QString());
        m_iconName->setText(button->icon);
        m_onClick->setChecked(!m_editMiddle);
        m_onMiddle->setChecked(m_editMiddle);
        m_none->setVisible(m_editMiddle);
        m_none->setChecked(!command);
        m_run->setChecked(run);
        m_combo->setChecked(combo);
        m_matute->setChecked(command && !run && !combo);

        // Pages: 0 = shell run, 1 = Matute action, 2 = none, 3 = combo.
        int page = 2;

        if (combo) {
            page = 3;
        } else if (command) {
            page = run ? 0 : 1;
        }

        m_kindPages->setCurrentIndex(page);

        if (run) {
            setFieldText(m_shell, command->command);
            m_enter->setChecked(command->enter);
        }

        if (combo) {
            setFieldText(m_comboField, command->command);
        }

        fillCommands();
    }

    m_new->setEnabled(std::cmp_less(m_buttons.size(), config::kMaxButtons));
    m_remove->setEnabled(button != nullptr);
    m_moveUp->setEnabled(button != nullptr && m_current > 0);
    m_moveDown->setEnabled(button != nullptr && std::cmp_less(m_current + 1, m_buttons.size()));
    m_defaults->setEnabled(m_buttons != config::Settings().buttons);
    m_revert->setEnabled(hasUnsavedChanges());
    m_save->setEnabled(hasUnsavedChanges());

    // The bar: what the last save said, else what is in the way of the next.
    const QString wrong = !m_message.isEmpty() ? m_message : problem();
    QString status = wrong;

    if (status.isEmpty()) {
        status = hasUnsavedChanges() ? QStringLiteral("Unsaved changes") : QStringLiteral("The buttons next to the Matute menu, in this order.");
    }

    m_status->setText(status);
    setLabelColor(*m_status, wrong.isEmpty() ? theme::kTextMuted : theme::kDanger);
    m_syncing = false;
}

void ButtonsWindow::closeEvent(QCloseEvent* event)
{
    if (!hasUnsavedChanges()) {
        event->accept();
        return;
    }

    event->ignore();

    confirmDiscard(this, QStringLiteral("Your changes to the buttons haven't been saved."), [this] {
        loadFromStore();
    });
}

} // namespace matute::client
