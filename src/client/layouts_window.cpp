// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/layouts_window.h"

#include "client/controls.h"
#include "client/icon_picker.h"
#include "client/overlay.h"
#include "client/popup_menu.h"
#include "client/settings_store.h"
#include "client/theme.h"
#include "config/config_file.h"
#include "config/settings.h"

#include <QCloseEvent>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace matute::client {

namespace {

constexpr QSize kWindowSize(940, 740);
constexpr int kSidePanelWidth = 220;
constexpr int kBarHeight = 52;
constexpr int kNoticeWidth = 440;

// The command editor shows about this many lines before scrolling.
constexpr int kCommandHeight = 76;

// The diagram: the frame's padding, the gap between neighbors (also where a
// drag grabs), and the smallest share a drag leaves a pane.
constexpr int kDiagramPadding = 10;
constexpr int kDiagramGap = 6;
constexpr double kMinShare = 0.05;
constexpr int kPaneTextInset = 10;

// What a new unnamed pane is called once it needs a name.
const QString kPaneNameBase = QStringLiteral("pane");
const QString kLayoutNameBase = QStringLiteral("layout");

QLabel* makeLabel(const QString& text, QRgb color, int pixelSize = theme::kUiTextPx)
{
    auto* label = new QLabel(text);
    label->setFont(theme::uiFont(pixelSize));
    label->setTextFormat(Qt::PlainText);
    label->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(theme::color(color).name()));
    return label;
}

// The look of the window's text fields (one line or several).
QString inputStyle()
{
    return QStringLiteral(
               "QLineEdit, QPlainTextEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 5px 8px; "
               "selection-background-color: %4; } QLineEdit:focus, QPlainTextEdit:focus { border-color: %5; }"
    )
        .arg(
            theme::color(theme::kBgCard).name(),
            theme::color(theme::kText).name(),
            theme::color(theme::kBorder).name(),
            theme::color(theme::kSelection).name(QColor::HexArgb),
            theme::color(theme::kAccent).name()
        );
}

QLineEdit* makeField(const QString& placeholder, const QString& toolTip, qsizetype maxLength = config::kMaxLayoutText)
{
    auto* field = new QLineEdit();
    field->setPlaceholderText(placeholder);
    field->setToolTip(toolTip);
    field->setMaxLength(static_cast<int>(maxLength));
    field->setFont(theme::uiFont(theme::kUiTextPx));
    field->setStyleSheet(inputStyle());
    return field;
}

// Writes a field only when it shows something else, so the caret of a field
// being typed in stays where it is.
void setFieldText(QLineEdit* field, const QString& text)
{
    if (field->text() != text) {
        field->setText(text);
    }
}

// The layout names typed into the subtabs field, separated by commas or spaces.
QStringList subtabsFromText(const QString& text)
{
    static const QRegularExpression separators(QStringLiteral("[,\\s]+"));
    return text.split(separators, Qt::SkipEmptyParts);
}

// A command editor's text as a pane's command: its lines, without the empty
// ones at the end (each line is typed, then Enter).
QString commandFromText(const QString& text)
{
    QStringList lines = text.split(QLatin1Char('\n'));

    while (!lines.isEmpty() && lines.back().trimmed().isEmpty()) {
        lines.removeLast();
    }

    return lines.join(QLatin1Char('\n'));
}

std::vector<config::LayoutDefinition> normalizedLayouts(std::vector<config::LayoutDefinition> layouts)
{
    for (config::LayoutDefinition& layout : layouts) {
        layout = config::normalizedLayout(std::move(layout));
    }

    return layouts;
}

// Pane names are letters, digits, "_" and "-" (the shape syntax).
bool isPaneName(const QString& name)
{
    return std::ranges::all_of(name, [](QChar c) {
        return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-');
    });
}

// "too many panes (at most 16)" as a sentence of its own.
QString sentence(QString message)
{
    if (!message.isEmpty()) {
        message[0] = message.at(0).toUpper();
    }

    return message.endsWith(QLatin1Char('.')) ? message : message + QLatin1Char('.');
}

// The pane that gets the focus: the layout's choice, or the first.
config::ShapePath focusPanePath(const config::LayoutDefinition& layout)
{
    const std::vector<config::ShapePath> paths = config::shapePanePaths(layout.shape);

    if (!layout.focus.isEmpty()) {
        for (const config::ShapePath& path : paths) {
            if (config::shapeNodeAt(layout.shape, path)->name == layout.focus) {
                return path;
            }
        }
    }

    return paths.empty() ? config::ShapePath{} : paths.front();
}

// A background.animation value as a menu shows it: "kaleido" as "Kaleido".
QString backgroundTitle(const QString& name)
{
    return name.left(1).toUpper() + name.mid(1);
}

} // namespace

ShapeDiagram::ShapeDiagram(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

ShapeDiagram::~ShapeDiagram() = default;

void ShapeDiagram::showLayout(const config::LayoutDefinition& layout, const config::ShapePath& selected)
{
    m_layout = layout;
    m_selected = selected;
    rebuild();
    update();
}

QRect ShapeDiagram::paneRect(const config::ShapePath& path) const
{
    const auto found = std::ranges::find(m_boxes, path, &Box::path);
    return found != m_boxes.end() ? found->rect.toRect() : QRect();
}

QPoint ShapeDiagram::dividerCenter(const config::ShapePath& group, int index) const
{
    for (const Divider& divider : m_dividers) {
        if (divider.group == group && divider.index == index) {
            return divider.rect.center().toPoint();
        }
    }

    return {};
}

QSize ShapeDiagram::sizeHint() const
{
    return {520, 260};
}

QSize ShapeDiagram::minimumSizeHint() const
{
    return {320, 170};
}

void ShapeDiagram::rebuild()
{
    m_boxes.clear();
    m_dividers.clear();
    config::ShapePath path;
    place(m_layout.shape, path, QRectF(rect()).adjusted(kDiagramPadding, kDiagramPadding, -kDiagramPadding, -kDiagramPadding));

    if (std::cmp_greater_equal(m_hovered, m_dividers.size())) {
        m_hovered = -1;
    }
}

void ShapeDiagram::place(const config::ShapeNode& node, config::ShapePath& path, const QRectF& area)
{
    if (node.isPane()) {
        m_boxes.push_back(Box{.path = path, .rect = area});
        return;
    }

    const bool sideBySide = node.kind == config::ShapeNode::Kind::SideBySide;
    const std::size_t count = node.children.size();
    const std::vector<double> shares = config::shapeRatios(node);
    const qreal length = sideBySide ? area.width() : area.height();
    const qreal extent = std::max(0.0, length - (kDiagramGap * static_cast<qreal>(count - 1)));
    qreal offset = sideBySide ? area.left() : area.top();

    for (std::size_t i = 0; i < count; ++i) {
        const qreal size = extent * shares.at(i);
        const QRectF child = sideBySide ? QRectF(offset, area.top(), size, area.height()) : QRectF(area.left(), offset, area.width(), size);
        path.push_back(static_cast<int>(i));
        place(node.children.at(i), path, child);
        path.pop_back();
        offset += size;

        if (i + 1 < count) {
            m_dividers.push_back(Divider{
                .group = path,
                .index = static_cast<int>(i),
                .rect = sideBySide ? QRectF(offset, area.top(), kDiagramGap, area.height()) : QRectF(area.left(), offset, area.width(), kDiagramGap),
                .sideBySide = sideBySide,
                .extent = extent,
            });

            offset += kDiagramGap;
        }
    }
}

int ShapeDiagram::dividerAt(QPointF position) const
{
    for (std::size_t i = 0; i < m_dividers.size(); ++i) {
        if (m_dividers.at(i).rect.contains(position)) {
            return static_cast<int>(i);
        }
    }

    return -1;
}

void ShapeDiagram::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(theme::color(theme::kBorder), 1));
    painter.setBrush(theme::color(theme::kBgSidebar));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), theme::kRadiusCard, theme::kRadiusCard);

    for (const Box& box : m_boxes) {
        paintPane(painter, box);
    }

    // The gap under the pointer (or being dragged) shows it can be moved.
    int active = m_hovered;

    for (std::size_t i = 0; m_drag && i < m_dividers.size(); ++i) {
        if (m_dividers.at(i).group == m_drag->divider.group && m_dividers.at(i).index == m_drag->divider.index) {
            active = static_cast<int>(i);
        }
    }

    if (active >= 0 && std::cmp_less(active, m_dividers.size())) {
        const QRectF gap = m_dividers.at(static_cast<std::size_t>(active)).rect;
        const bool sideBySide = m_dividers.at(static_cast<std::size_t>(active)).sideBySide;
        painter.setPen(Qt::NoPen);
        painter.setBrush(theme::color(theme::kAccent));
        painter.drawRoundedRect(sideBySide ? gap.adjusted(2, 6, -2, -6) : gap.adjusted(6, 2, -6, -2), 1, 1);
    }
}

void ShapeDiagram::paintPane(QPainter& painter, const Box& box) const
{
    const config::ShapeNode* node = config::shapeNodeAt(m_layout.shape, box.path);

    if (node == nullptr || box.rect.width() < 2 || box.rect.height() < 2) {
        return;
    }

    const bool selected = box.path == m_selected;
    const QColor accent = theme::color(theme::kAccent);
    painter.setPen(QPen(selected ? accent : theme::color(theme::kBorder), selected ? 1.5 : 1));
    painter.setBrush(selected ? mix(theme::color(theme::kBgCard), accent, 0.14) : theme::color(theme::kBgCard));
    painter.drawRoundedRect(box.rect.adjusted(0.5, 0.5, -0.5, -0.5), theme::kRadiusButton, theme::kRadiusButton);
    const QRectF inner = box.rect.adjusted(kPaneTextInset, 7, -kPaneTextInset, -7);

    if (inner.width() < 8 || inner.height() < 8) {
        return;
    }

    painter.save();
    painter.setClipRect(inner);
    const auto details = m_layout.panes.find(node->name);
    const bool hasDetails = !node->name.isEmpty() && details != m_layout.panes.end();
    qreal y = inner.top();

    // The name; an unnamed pane is just a shell.
    const QFont titleFont = theme::uiFont(theme::kUiTextPx, QFont::Medium);
    const QFontMetricsF titleMetrics(titleFont);
    qreal titleWidth = inner.width();

    // "focus" on the pane the tab opens on, when there is room beside the name.
    if (box.path == focusPanePath(m_layout) && m_boxes.size() > 1) {
        const QFont smallFont = theme::uiFont(theme::kUiSmallPx);
        const QString mark = QStringLiteral("focus");
        const qreal markWidth = QFontMetricsF(smallFont).horizontalAdvance(mark);

        if (inner.width() > markWidth + 40) {
            painter.setFont(smallFont);
            painter.setPen(accent);
            painter.drawText(QRectF(inner.left(), y, inner.width(), titleMetrics.height()), Qt::AlignRight | Qt::AlignVCenter, mark);
            titleWidth -= markWidth + 8;
        }
    }

    painter.setFont(titleFont);
    painter.setPen(theme::color(node->name.isEmpty() ? theme::kTextMuted : theme::kText));
    const QString title = node->name.isEmpty() ? QStringLiteral("shell") : node->name;
    painter.drawText(QRectF(inner.left(), y, titleWidth, titleMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter, titleMetrics.elidedText(title, Qt::ElideRight, titleWidth));
    y += titleMetrics.height() + 2;

    if (hasDetails) {
        const config::LayoutPane& pane = details->second;
        const QFont smallFont = theme::uiFont(theme::kUiSmallPx);
        const QFontMetricsF smallMetrics(smallFont);
        painter.setFont(smallFont);
        painter.setPen(theme::color(theme::kTextMuted));
        QStringList notes;

        // The command (its first line), then where and how it runs.
        if (!pane.command.isEmpty()) {
            const qsizetype lineEnd = pane.command.indexOf(QLatin1Char('\n'));
            notes.append(lineEnd < 0 ? pane.command : pane.command.first(lineEnd) + QStringLiteral(" …"));
        }

        if (!pane.cwd.isEmpty()) {
            notes.append(QStringLiteral("in ") + pane.cwd);
        }

        if (pane.exec) {
            notes.append(pane.hold ? QStringLiteral("exec · hold") : QStringLiteral("exec"));
        }

        for (const QString& note : notes) {
            painter.drawText(QRectF(inner.left(), y, inner.width(), smallMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter, smallMetrics.elidedText(note, Qt::ElideRight, inner.width()));
            y += smallMetrics.height() + 1;
        }
    }

    painter.restore();
}

void ShapeDiagram::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    rebuild();
}

void ShapeDiagram::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }

    const QPointF position = event->position();

    if (const int index = dividerAt(position); index >= 0) {
        const Divider& divider = m_dividers.at(static_cast<std::size_t>(index));

        if (const config::ShapeNode* group = config::shapeNodeAt(m_layout.shape, divider.group)) {
            m_drag = Drag{.divider = divider, .shares = config::shapeRatios(*group), .start = divider.sideBySide ? position.x() : position.y()};
        }

        return;
    }

    for (const Box& box : m_boxes) {
        if (box.rect.contains(position)) {
            // A copy: the window answers by showing the layout again, which
            // rebuilds m_boxes.
            const config::ShapePath path = box.path;

            Q_EMIT paneClicked(path);
            return;
        }
    }
}

void ShapeDiagram::mouseMoveEvent(QMouseEvent* event)
{
    const QPointF position = event->position();

    if (!m_drag) {
        const int hovered = dividerAt(position);

        if (hovered != m_hovered) {
            m_hovered = hovered;
            update();
        }

        if (hovered < 0) {
            unsetCursor();
        } else {
            setCursor(m_dividers.at(static_cast<std::size_t>(hovered)).sideBySide ? Qt::SplitHCursor : Qt::SplitVCursor);
        }

        return;
    }

    // The two neighbors of the gap trade share; the others keep theirs.
    const Divider divider = m_drag->divider;
    const auto first = static_cast<std::size_t>(divider.index);

    if (divider.extent <= 0 || first + 1 >= m_drag->shares.size()) {
        return;
    }

    const double both = m_drag->shares.at(first) + m_drag->shares.at(first + 1);
    const double least = std::min(kMinShare, both / 2);
    const double moved = ((divider.sideBySide ? position.x() : position.y()) - m_drag->start) / divider.extent;
    std::vector<double> shares = m_drag->shares;
    shares.at(first) = std::clamp(m_drag->shares.at(first) + moved, least, both - least);
    shares.at(first + 1) = both - shares.at(first);
    Q_EMIT sizesChanged(divider.group, shares);
}

void ShapeDiagram::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_drag) {
        m_drag.reset();
        update();
    }
}

void ShapeDiagram::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }

    if (const int index = dividerAt(event->position()); index >= 0) {
        // A copy, as in mousePressEvent (m_dividers is rebuilt meanwhile).
        const config::ShapePath group = m_dividers.at(static_cast<std::size_t>(index)).group;

        m_drag.reset();
        Q_EMIT sizesReset(group);
        return;
    }

    mousePressEvent(event);
}

void ShapeDiagram::leaveEvent(QEvent* event)
{
    QWidget::leaveEvent(event);

    if (m_hovered >= 0 && !m_drag) {
        m_hovered = -1;
        unsetCursor();
        update();
    }
}

LayoutsWindow::LayoutsWindow(SettingsStore& store, QWidget* parent)
    : QWidget(parent, Qt::Window)
    , m_store(store)
    , m_list(new QListWidget())
    , m_new(new TextButton(QStringLiteral("New"), TextButton::Kind::Normal))
    , m_duplicate(new TextButton(QStringLiteral("Duplicate"), TextButton::Kind::Normal))
    , m_remove(new TextButton(QStringLiteral("Remove"), TextButton::Kind::Normal))
    , m_moveUp(new TextButton(QStringLiteral("Move Up"), TextButton::Kind::Normal))
    , m_moveDown(new TextButton(QStringLiteral("Move Down"), TextButton::Kind::Normal))
    , m_pages(new QStackedWidget())
    , m_noticeText(makeLabel(QString(), theme::kTextMuted))
    , m_noticeButton(new TextButton(QString(), TextButton::Kind::Primary))
    , m_id(makeField(QStringLiteral("dev"), QStringLiteral("The layout's name in the New Tab picker, and for matutectl new-tab --layout")))
    , m_tabName(makeField(QStringLiteral("Automatic"), QStringLiteral("The name of the tab it opens (empty: automatic, like any tab)")))
    , m_color(new ColorPicker())
    , m_icon(new TabIconField())
    , m_background(new TextButton(QString(), TextButton::Kind::Normal))
    , m_backgroundMenu(new PopupMenu(this))
    , m_cwd(makeField(QStringLiteral("The current tab's directory"), QStringLiteral("Where every pane starts unless it says otherwise, e.g. ~/code/app")))
    , m_subtabs(makeField(
          QStringLiteral("None"),
          QStringLiteral("Other layouts to open as subtabs of this one's tab, by name: notes, logs. The subtabs those name themselves are not opened.")
      ))
    , m_addSubtab(new TextButton(QStringLiteral("Add Subtab"), TextButton::Kind::Normal))
    , m_subtabMenu(new PopupMenu(this))
    , m_diagram(new ShapeDiagram())
    , m_splitRight(new TextButton(QStringLiteral("Split Right"), TextButton::Kind::Normal))
    , m_splitDown(new TextButton(QStringLiteral("Split Down"), TextButton::Kind::Normal))
    , m_removePane(new TextButton(QStringLiteral("Remove Pane"), TextButton::Kind::Normal))
    , m_shape(makeField(
          QStringLiteral("editor:60 / (shell | logs)"),
          QStringLiteral("The shape as text: “|” side by side, “/” stacked, parentheses group, “:N” percent of the group"),
          config::kMaxShapeLength
      ))
    , m_shapeMessage(makeLabel(QString(), theme::kDanger, theme::kUiSmallPx + 1))
    , m_paneName(makeField(QStringLiteral("Unnamed"), QStringLiteral("Letters, digits, “_” and “-”. A pane with a command or options needs one."), 64))
    , m_command(new QPlainTextEdit())
    , m_paneCwd(makeField(QStringLiteral("The layout's directory"), QStringLiteral("Where this pane starts; a relative path is under the layout's directory")))
    , m_exec(new CheckBox(QStringLiteral("Run in place of the shell")))
    , m_hold(new CheckBox(QStringLiteral("Keep the pane when it ends")))
    , m_focus(new CheckBox(QStringLiteral("Gets the focus")))
    , m_status(makeLabel(QString(), theme::kTextMuted))
    , m_revert(new TextButton(QStringLiteral("Revert"), TextButton::Kind::Normal))
    , m_save(new TextButton(QStringLiteral("Save"), TextButton::Kind::Primary))
{
    setWindowTitle(QStringLiteral("Matute Layouts"));
    resize(kWindowSize);
    setAttribute(Qt::WA_StyledBackground);
    setObjectName(QStringLiteral("layouts"));
    setStyleSheet(QStringLiteral("#layouts { background: %1; }").arg(theme::color(theme::kBgTerminal).name()));
    m_pages->addWidget(buildEditor());
    m_pages->addWidget(buildNotice());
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
        selectLayout(row);
    });

    connect(m_new, &TextButton::clicked, this, &LayoutsWindow::addLayout);
    connect(m_duplicate, &TextButton::clicked, this, &LayoutsWindow::duplicateLayout);
    connect(m_remove, &TextButton::clicked, this, &LayoutsWindow::removeLayout);

    connect(m_moveUp, &TextButton::clicked, this, [this] {
        moveLayout(-1);
    });

    connect(m_moveDown, &TextButton::clicked, this, [this] {
        moveLayout(1);
    });

    connect(m_noticeButton, &TextButton::clicked, this, [this] {
        if (isEditable()) {
            addLayout();
        } else {
            Q_EMIT settingsRequested();
        }
    });

    // The layout's own fields.
    connect(m_id, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (config::LayoutDefinition* layout = current()) {
            const QString previous = layout->id;
            const QString renamed = text.trimmed();
            const auto named = [this](const QString& id) {
                return std::ranges::count(m_layouts, id, &config::LayoutDefinition::id);
            };

            // The name the other layouts open this one by as a subtab: its
            // own, or the last one that was its own alone (typing passes
            // through empty names and names of other layouts).
            const bool resumed = m_renamedLayout == m_current && !m_renamedFrom.isEmpty() && named(m_renamedFrom) == 0;
            const QString reference = resumed ? m_renamedFrom : previous;
            const bool known = !reference.isEmpty() && (resumed || named(reference) == 1);

            // They follow to a name that is a name, and no other layout's.
            if (known && !renamed.isEmpty() && named(renamed) == (renamed == previous ? 1 : 0)) {
                for (config::LayoutDefinition& other : m_layouts) {
                    std::ranges::replace(other.subtabs, reference, renamed);
                }

                m_renamedFrom = renamed;
            } else if (known) {
                m_renamedFrom = reference;
            }

            m_renamedLayout = known ? m_current : -1;
            layout->id = renamed;
            m_message.clear();
            refresh();
        }
    });

    connect(m_tabName, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (config::LayoutDefinition* layout = current()) {
            layout->name = text;
            m_message.clear();
            refresh();
        }
    });

    connect(m_color, &ColorPicker::colorPicked, this, [this](const QString& color) {
        if (config::LayoutDefinition* layout = current()) {
            layout->color = color;
            m_message.clear();
            refresh();
        }
    });

    connect(m_icon, &TabIconField::clicked, this, [this] {
        openIconPicker();
    });

    // Like the tab menu's Background: Default, then "off" and "random",
    // then the presets.
    connect(m_background, &TextButton::clicked, this, [this] {
        const config::LayoutDefinition* layout = current();

        if (layout == nullptr) {
            return;
        }

        const auto item = [this, layout](const QString& label, const QString& background) {
            return MenuItem{
                .label = label,
                .run =
                    [this, background] {
                        setLayoutBackground(background);
                    },
                .checked = layout->background == background,
            };
        };

        std::vector<MenuItem> items = {item(QStringLiteral("Default"), QString()), MenuItem::line()};

        for (const QLatin1StringView entry : config::kBackgroundAnimations) {
            if (entry == config::kBackgroundPresets.front()) {
                items.push_back(MenuItem::line());
            }

            const QString name = entry;
            items.push_back(item(backgroundTitle(name), name));
        }

        m_backgroundMenu->setItems(std::move(items));
        m_backgroundMenu->popup(m_background->mapToGlobal(QPoint(0, m_background->height() + 4)));
    });

    connect(m_cwd, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (config::LayoutDefinition* layout = current()) {
            layout->cwd = text.trimmed();
            m_message.clear();
            refresh();
        }
    });

    connect(m_subtabs, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (config::LayoutDefinition* layout = current()) {
            layout->subtabs = subtabsFromText(text);
            m_message.clear();
            refresh();
        }
    });

    connect(m_addSubtab, &TextButton::clicked, this, [this] {
        std::vector<MenuItem> items;

        for (const QString& id : subtabChoices()) {
            items.push_back(MenuItem{
                .label = id,
                .run =
                    [this, id] {
                        addSubtab(id);
                    },
            });
        }

        m_subtabMenu->setItems(std::move(items));
        m_subtabMenu->popup(m_addSubtab->mapToGlobal(QPoint(0, m_addSubtab->height() + 4)));
    });

    // The shape, from the diagram or as text.
    connect(m_diagram, &ShapeDiagram::paneClicked, this, &LayoutsWindow::selectPane);

    connect(m_diagram, &ShapeDiagram::sizesChanged, this, [this](const config::ShapePath& group, const std::vector<double>& shares) {
        editShape([this, &group, &shares](config::ShapeNode& shape) {
            if (config::ShapeNode* node = config::shapeNodeAt(shape, group)) {
                config::setShapeSizes(*node, shares);
            }

            return m_pane;
        });
    });

    connect(m_diagram, &ShapeDiagram::sizesReset, this, [this](const config::ShapePath& group) {
        editShape([this, &group](config::ShapeNode& shape) {
            if (config::ShapeNode* node = config::shapeNodeAt(shape, group)) {
                for (config::ShapeNode& child : node->children) {
                    child.size.reset();
                }
            }

            return m_pane;
        });
    });

    connect(m_splitRight, &TextButton::clicked, this, [this] {
        splitPane(config::ShapeNode::Kind::SideBySide);
    });

    connect(m_splitDown, &TextButton::clicked, this, [this] {
        splitPane(config::ShapeNode::Kind::Stacked);
    });

    connect(m_removePane, &TextButton::clicked, this, &LayoutsWindow::removePane);

    connect(m_shape, &QLineEdit::textEdited, this, [this](const QString& text) {
        config::LayoutDefinition* layout = current();

        if (layout == nullptr) {
            return;
        }

        // A shape that doesn't parse (yet) keeps the last one in the diagram.
        layout->shapeText = text;

        if (auto shape = config::parseShape(text)) {
            layout->shape = std::move(*shape);
        }

        m_shapeNotice.clear();
        m_paneNameDraft = false;
        m_message.clear();
        refresh();
    });

    // The selected pane.
    connect(m_paneName, &QLineEdit::textEdited, this, &LayoutsWindow::renamePane);

    connect(m_paneName, &QLineEdit::editingFinished, this, [this] {
        if (m_paneNameDraft) {
            m_paneNameDraft = false;
            m_shapeNotice.clear();
            refresh();
        }
    });

    connect(m_command, &QPlainTextEdit::textChanged, this, [this] {
        if (m_syncing) {
            return;
        }

        config::LayoutPane details = paneDetails();
        details.command = commandFromText(m_command->toPlainText());
        setPaneDetails(details);
    });

    connect(m_paneCwd, &QLineEdit::textEdited, this, [this](const QString& text) {
        config::LayoutPane details = paneDetails();
        details.cwd = text.trimmed();
        setPaneDetails(details);
    });

    connect(m_exec, &CheckBox::clicked, this, [this](bool checked) {
        config::LayoutPane details = paneDetails();
        details.exec = checked;
        details.hold = details.hold && checked;
        setPaneDetails(details);
    });

    connect(m_hold, &CheckBox::clicked, this, [this](bool checked) {
        config::LayoutPane details = paneDetails();
        details.hold = checked;
        setPaneDetails(details);
    });

    connect(m_focus, &CheckBox::clicked, this, &LayoutsWindow::setFocusPane);
    connect(m_revert, &TextButton::clicked, this, &LayoutsWindow::revert);

    connect(m_save, &TextButton::clicked, this, [this] {
        save();
    });

    connect(&m_store, &SettingsStore::fileReloaded, this, &LayoutsWindow::onFileReloaded);
    auto* saveShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_S), this);

    connect(saveShortcut, &QShortcut::activated, this, [this] {
        save();
    });

    auto* closeShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_W), this);
    connect(closeShortcut, &QShortcut::activated, this, &QWidget::close);
    loadFromStore();
}

LayoutsWindow::~LayoutsWindow() = default;

QWidget* LayoutsWindow::buildSidePanel()
{
    auto* panel = new QWidget();
    panel->setObjectName(QStringLiteral("side"));
    panel->setAttribute(Qt::WA_StyledBackground);
    panel->setFixedWidth(kSidePanelWidth);

    panel->setStyleSheet(QStringLiteral("#side { background: %1; border-right: 1px solid %2; }")
                             .arg(theme::color(theme::kBgSidebar).name(), theme::color(theme::kBorder).name()));

    m_list->setFont(theme::uiFont(theme::kUiTextPx));
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setTextElideMode(Qt::ElideRight);

    m_list->setStyleSheet(QStringLiteral("QListWidget { background: transparent; color: %1; border: none; outline: none; }"
                                         "QListWidget::item { padding: 8px 10px; border: none; border-radius: 6px; }"
                                         "QListWidget::item:hover { background: %2; }"
                                         "QListWidget::item:selected { background: %3; color: %1; }")
                              .arg(theme::color(theme::kText).name(), theme::color(theme::kBgHover).name(), theme::color(theme::kBgActive).name()));

    m_new->setToolTip(QStringLiteral("A new layout: one pane, ready to split"));
    m_duplicate->setToolTip(QStringLiteral("A copy of this layout"));
    m_remove->setToolTip(QStringLiteral("Remove this layout (nothing is written until Save)"));
    m_moveUp->setToolTip(QStringLiteral("Earlier in the file, and among layouts not used yet in the New Tab picker"));
    m_moveDown->setToolTip(QStringLiteral("Later in the file, and among layouts not used yet in the New Tab picker"));
    auto* first = new QHBoxLayout();
    first->setSpacing(6);
    first->addWidget(m_new, 1);
    first->addWidget(m_duplicate, 1);
    auto* second = new QHBoxLayout();
    second->setSpacing(6);
    second->addWidget(m_moveUp, 1);
    second->addWidget(m_moveDown, 1);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 8, 9, 10);
    layout->setSpacing(6);
    layout->addWidget(m_list, 1);
    layout->addLayout(first);
    layout->addLayout(second);
    layout->addWidget(m_remove);
    return panel;
}

QWidget* LayoutsWindow::buildEditor()
{
    auto* page = new QWidget();

    const auto caption = [](const QString& text) {
        return makeLabel(text, theme::kTextMuted);
    };

    m_command->setPlaceholderText(QStringLiteral("Nothing: a shell. One command per line, typed into the pane's shell."));
    m_command->setToolTip(QStringLiteral("Typed into the pane's shell once it starts; several lines are typed one after the other"));
    m_command->setFixedHeight(kCommandHeight);
    m_command->setTabChangesFocus(true);
    m_command->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont commandFont = theme::terminalFont();
    commandFont.setPixelSize(theme::kUiTextPx);
    m_command->setFont(commandFont);
    m_command->setStyleSheet(inputStyle());
    m_exec->setToolTip(QStringLiteral("exec: the command runs instead of a shell, so the pane closes when it ends"));
    m_hold->setToolTip(QStringLiteral("hold: the pane stays, with the command's last output and exit status, until Enter is pressed"));
    m_focus->setToolTip(QStringLiteral("The pane with the cursor when the tab opens (the first pane unless another is chosen)"));
    m_splitRight->setIcon(Icon::SplitRight);
    m_splitDown->setIcon(Icon::SplitDown);
    m_shapeMessage->setWordWrap(true);
    auto* hint = makeLabel(QStringLiteral("Click a pane to select it. Drag a gap to resize, double-click it to even out."), theme::kTextMuted, theme::kUiSmallPx + 1);
    auto* shapeButtons = new QHBoxLayout();
    shapeButtons->setSpacing(8);
    shapeButtons->addWidget(m_splitRight);
    shapeButtons->addWidget(m_splitDown);
    shapeButtons->addWidget(m_removePane);
    shapeButtons->addSpacing(8);
    shapeButtons->addWidget(hint, 1);
    auto* options = new QHBoxLayout();
    options->setSpacing(20);
    options->addWidget(m_exec);
    options->addWidget(m_hold);
    options->addStretch(1);
    // The tab's icon before its name, as the sidebar shows them.
    auto* tabName = new QHBoxLayout();
    tabName->setSpacing(6);
    tabName->addWidget(m_icon);
    tabName->addWidget(m_tabName, 1);
    // The layouts opened under this one's tab: their names, and a picker.
    m_addSubtab->setToolTip(QStringLiteral("Open another layout as a subtab of this one's tab"));
    m_background->setToolTip(QStringLiteral("The tab's animated background (Default: [tabs.backgrounds], else background.animation)"));
    auto* subtabs = new QHBoxLayout();
    subtabs->setSpacing(8);
    subtabs->addWidget(m_subtabs, 1);
    subtabs->addWidget(m_addSubtab);
    auto* paneTitle = makeLabel(QStringLiteral("Selected pane"), theme::kText);
    paneTitle->setFont(theme::uiFont(theme::kUiTextPx, QFont::DemiBold));
    auto* grid = new QGridLayout(page);
    grid->setContentsMargins(20, 18, 20, 16);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(10);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    int row = 0;
    grid->addWidget(caption(QStringLiteral("Layout")), row, 0);
    grid->addWidget(m_id, row, 1);
    grid->addWidget(caption(QStringLiteral("Tab name")), row, 2);
    grid->addLayout(tabName, row, 3);
    ++row;
    grid->addWidget(caption(QStringLiteral("Directory")), row, 0);
    grid->addWidget(m_cwd, row, 1);
    grid->addWidget(caption(QStringLiteral("Tab color")), row, 2);
    grid->addWidget(m_color, row, 3, Qt::AlignLeft | Qt::AlignVCenter);
    ++row;
    grid->addWidget(caption(QStringLiteral("Subtabs")), row, 0);
    grid->addLayout(subtabs, row, 1);
    grid->addWidget(caption(QStringLiteral("Tab background")), row, 2);
    grid->addWidget(m_background, row, 3, Qt::AlignLeft | Qt::AlignVCenter);
    ++row;
    grid->addWidget(m_diagram, row, 0, 1, 4);
    grid->setRowStretch(row, 1);
    ++row;
    grid->addLayout(shapeButtons, row, 0, 1, 4);
    ++row;
    grid->addWidget(caption(QStringLiteral("Shape")), row, 0);
    grid->addWidget(m_shape, row, 1, 1, 3);
    ++row;
    grid->addWidget(m_shapeMessage, row, 1, 1, 3);
    ++row;
    grid->addWidget(paneTitle, row, 0, 1, 4);
    ++row;
    grid->addWidget(caption(QStringLiteral("Name")), row, 0);
    grid->addWidget(m_paneName, row, 1);
    grid->addWidget(m_focus, row, 2, 1, 2);
    ++row;
    grid->addWidget(caption(QStringLiteral("Command")), row, 0, Qt::AlignTop);
    grid->addWidget(m_command, row, 1, 1, 3);
    ++row;
    grid->addLayout(options, row, 1, 1, 3);
    ++row;
    grid->addWidget(caption(QStringLiteral("Directory")), row, 0);
    grid->addWidget(m_paneCwd, row, 1, 1, 3);
    return page;
}

QWidget* LayoutsWindow::buildNotice()
{
    auto* page = new QWidget();
    m_noticeText->setWordWrap(true);
    m_noticeText->setAlignment(Qt::AlignCenter);
    m_noticeText->setFixedWidth(kNoticeWidth);
    auto* layout = new QVBoxLayout(page);
    layout->setSpacing(16);
    layout->addStretch(1);
    layout->addWidget(m_noticeText, 0, Qt::AlignHCenter);
    layout->addWidget(m_noticeButton, 0, Qt::AlignHCenter);
    layout->addStretch(1);
    return page;
}

QWidget* LayoutsWindow::buildBar()
{
    auto* bar = new QWidget();
    bar->setObjectName(QStringLiteral("bar"));
    bar->setAttribute(Qt::WA_StyledBackground);
    bar->setFixedHeight(kBarHeight);

    bar->setStyleSheet(QStringLiteral("#bar { background: %1; border-top: 1px solid %2; }")
                           .arg(theme::color(theme::kBgSidebar).name(), theme::color(theme::kBorder).name()));

    auto* settings = new TextButton(QStringLiteral("Open Settings"), TextButton::Kind::Flat);
    settings->setToolTip(QStringLiteral("The same layouts as text, in config.toml"));
    m_status->setWordWrap(true);
    m_revert->setToolTip(QStringLiteral("Back to the layouts of the file"));
    m_save->setToolTip(QStringLiteral("Save to config.toml and apply  Ctrl+S"));
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(16, 0, 12, 0);
    layout->setSpacing(8);
    layout->addWidget(m_status, 1);
    layout->addWidget(settings);
    layout->addWidget(m_revert);
    layout->addWidget(m_save);
    connect(settings, &TextButton::clicked, this, &LayoutsWindow::settingsRequested);
    return bar;
}

config::LayoutDefinition* LayoutsWindow::current()
{
    return m_current >= 0 && static_cast<std::size_t>(m_current) < m_layouts.size() ? &m_layouts.at(static_cast<std::size_t>(m_current)) : nullptr;
}

const config::LayoutDefinition* LayoutsWindow::current() const
{
    return m_current >= 0 && static_cast<std::size_t>(m_current) < m_layouts.size() ? &m_layouts.at(static_cast<std::size_t>(m_current)) : nullptr;
}

void LayoutsWindow::loadFromStore()
{
    const QString previous = current() != nullptr ? current()->id : QString();
    const std::vector<config::LayoutDefinition> shown = m_layouts;
    const config::ShapePath pane = m_pane;
    const config::ParseResult parsed = config::parseSettings(m_store.text());
    m_blocked.clear();

    // The same write a Save does, with nothing changed: it says whether the
    // file's layouts can be rewritten at all.
    if (!m_store.readError().isEmpty()) {
        m_blocked = QStringLiteral("The settings file can't be read: %1").arg(m_store.readError());
    } else if (parsed.hasErrors()) {
        m_blocked = QStringLiteral("config.toml has errors, so its layouts can't be edited here. Fix them in Settings first.");
    } else if (auto check = config::setLayouts(m_store.text(), parsed.settings.layouts); !check) {
        m_blocked = check.error();
    }

    m_baseline = m_blocked.isEmpty() ? normalizedLayouts(parsed.settings.layouts) : std::vector<config::LayoutDefinition>{};
    m_layouts = m_baseline;

    // The layout that was shown, if the file still has it.
    const auto found = std::ranges::find(m_layouts, previous, &config::LayoutDefinition::id);
    m_current = found != m_layouts.end() ? static_cast<int>(found - m_layouts.begin()) : 0;

    if (m_layouts.empty()) {
        m_current = -1;
    }

    // Read again with nothing new: the selected pane stays selected.
    m_pane = m_layouts == shown ? pane : config::ShapePath{};

    m_shapeNotice.clear();
    m_paneNameDraft = false;
    refresh();
}

void LayoutsWindow::onFileReloaded()
{
    // Our own Save: save() takes it from here.
    if (m_saving) {
        return;
    }

    if (!hasUnsavedChanges() || !isEditable()) {
        loadFromStore();
        return;
    }

    // Unsaved edits stay. If the file's layouts changed under them, say so:
    // a Save replaces what the file has now.
    const config::ParseResult parsed = config::parseSettings(m_store.text());
    const std::vector<config::LayoutDefinition> onDisk = normalizedLayouts(parsed.settings.layouts);

    if (parsed.hasErrors()) {
        setMessage(QStringLiteral("config.toml now has errors; fix them in Settings before saving."), theme::kDanger);
    } else if (onDisk != m_baseline) {
        m_baseline = onDisk;
        setMessage(QStringLiteral("The layouts in config.toml changed on disk. Revert takes them; Save replaces them."), theme::kStateAttention);
    } else {
        // Nothing to say (any more, if it had errors a moment ago).
        m_message.clear();
    }

    refresh();
}

void LayoutsWindow::selectLayout(int index)
{
    if (index == m_current || index < 0 || static_cast<std::size_t>(index) >= m_layouts.size()) {
        return;
    }

    m_current = index;
    m_renamedLayout = -1;
    m_pane.clear();
    m_shapeNotice.clear();
    m_paneNameDraft = false;
    refresh();
}

void LayoutsWindow::selectPane(const config::ShapePath& path)
{
    const config::LayoutDefinition* layout = current();
    const config::ShapeNode* node = layout != nullptr ? config::shapeNodeAt(layout->shape, path) : nullptr;

    if (node == nullptr || !node->isPane()) {
        return;
    }

    m_pane = path;
    m_shapeNotice.clear();
    m_paneNameDraft = false;
    refresh();
}

QString LayoutsWindow::uniqueId(const QString& base) const
{
    QString id = base;

    for (int number = 2; std::ranges::find(m_layouts, id, &config::LayoutDefinition::id) != m_layouts.end(); ++number) {
        id = base + QString::number(number);
    }

    return id;
}

void LayoutsWindow::addLayout()
{
    if (!isEditable()) {
        return;
    }

    config::LayoutDefinition layout;
    layout.id = uniqueId(kLayoutNameBase);
    layout.shapeText = config::formatShape(layout.shape);
    m_layouts.push_back(std::move(layout));
    m_current = static_cast<int>(m_layouts.size()) - 1;
    m_pane.clear();
    m_shapeNotice.clear();
    m_message.clear();
    refresh();

    // Its name first: typing replaces the placeholder one.
    m_id->setFocus();
    m_id->selectAll();
}

bool LayoutsWindow::addDraftLayout(config::LayoutDefinition layout)
{
    if (!isEditable()) {
        return false;
    }

    layout.id = uniqueId(layout.id.isEmpty() ? QStringLiteral("tab") : layout.id);
    m_layouts.push_back(std::move(layout));
    m_current = static_cast<int>(m_layouts.size()) - 1;
    m_pane.clear();
    m_shapeNotice.clear();
    m_message.clear();
    refresh();

    // Its name first: the one it got is only a start.
    m_id->setFocus();
    m_id->selectAll();
    return true;
}

void LayoutsWindow::duplicateLayout()
{
    const config::LayoutDefinition* layout = current();

    if (layout == nullptr || !isEditable()) {
        return;
    }

    config::LayoutDefinition copy = *layout;
    copy.id = uniqueId(layout->id + QStringLiteral("-copy"));
    m_layouts.insert(m_layouts.begin() + m_current + 1, std::move(copy));
    ++m_current;
    m_message.clear();
    refresh();
    m_id->setFocus();
    m_id->selectAll();
}

void LayoutsWindow::removeLayout()
{
    if (current() == nullptr || !isEditable()) {
        return;
    }

    // No layout keeps opening it as a subtab (unless another has its name).
    const QString removed = current()->id;
    m_renamedLayout = -1;
    m_layouts.erase(m_layouts.begin() + m_current);

    for (config::LayoutDefinition& other : m_layouts) {
        if (std::ranges::count(m_layouts, removed, &config::LayoutDefinition::id) == 0) {
            other.subtabs.removeAll(removed);
        }
    }

    m_current = std::min(m_current, static_cast<int>(m_layouts.size()) - 1);
    m_pane.clear();
    m_shapeNotice.clear();
    m_message.clear();
    refresh();
}

void LayoutsWindow::moveLayout(int delta)
{
    const int target = m_current + delta;

    if (current() == nullptr || !isEditable() || target < 0 || static_cast<std::size_t>(target) >= m_layouts.size()) {
        return;
    }

    std::swap(m_layouts.at(static_cast<std::size_t>(m_current)), m_layouts.at(static_cast<std::size_t>(target)));
    m_current = target;
    m_message.clear();
    refresh();
}

bool LayoutsWindow::editShape(const std::function<config::ShapePath(config::ShapeNode&)>& edit)
{
    config::LayoutDefinition* layout = current();

    if (layout == nullptr) {
        return false;
    }

    // On a copy: the text it makes must read back as a shape within the
    // limits (panes, nesting, length), or nothing changes.
    config::ShapeNode shape = layout->shape;
    const config::ShapePath selected = edit(shape);
    const QString text = config::formatShape(shape);
    auto parsed = config::parseShape(text);
    m_paneNameDraft = false;
    m_message.clear();

    if (!parsed) {
        m_shapeNotice = sentence(parsed.error().message);
        refresh();
        return false;
    }

    layout->shape = std::move(*parsed);
    layout->shapeText = text;
    m_pane = selected;
    m_shapeNotice.clear();
    refresh();
    return true;
}

bool LayoutsWindow::splitPane(config::ShapeNode::Kind kind)
{
    return editShape([this, kind](config::ShapeNode& shape) {
        return config::splitShapePane(shape, m_pane, kind);
    });
}

bool LayoutsWindow::removePane()
{
    config::LayoutDefinition* layout = current();
    const config::ShapeNode* node = layout != nullptr ? config::shapeNodeAt(layout->shape, m_pane) : nullptr;

    if (node == nullptr || m_pane.empty()) {
        return false;
    }

    // Its details go with it: a later pane of the same name starts clean.
    const QString name = node->name;

    const bool removed = editShape([this](config::ShapeNode& shape) {
        return config::removeShapePane(shape, m_pane);
    });

    if (removed && !name.isEmpty()) {
        layout->panes.erase(name);

        if (layout->focus == name) {
            layout->focus.clear();
        }

        refresh();
    }

    return removed;
}

config::LayoutPane LayoutsWindow::paneDetails() const
{
    const config::LayoutDefinition* layout = current();
    const config::ShapeNode* node = layout != nullptr ? config::shapeNodeAt(layout->shape, m_pane) : nullptr;

    if (node == nullptr || node->name.isEmpty()) {
        return {};
    }

    const auto found = layout->panes.find(node->name);
    return found != layout->panes.end() ? found->second : config::LayoutPane{};
}

QString LayoutsWindow::nameSelectedPane()
{
    config::LayoutDefinition* layout = current();
    config::ShapeNode* node = layout != nullptr ? config::shapeNodeAt(layout->shape, m_pane) : nullptr;

    if (node == nullptr) {
        return {};
    }

    if (node->name.isEmpty()) {
        node->name = config::uniquePaneName(layout->shape, kPaneNameBase);
        layout->shapeText = config::formatShape(layout->shape);
    }

    return node->name;
}

void LayoutsWindow::setPaneDetails(const config::LayoutPane& details)
{
    config::LayoutDefinition* layout = current();

    // Nothing to remember for an unnamed pane: it stays unnamed.
    if (layout == nullptr || details == paneDetails()) {
        return;
    }

    const QString name = nameSelectedPane();

    if (name.isEmpty()) {
        return;
    }

    if (details == config::LayoutPane{}) {
        layout->panes.erase(name);
    } else {
        layout->panes.insert_or_assign(name, details);
    }

    m_shapeNotice.clear();
    m_paneNameDraft = false;
    m_message.clear();
    refresh();
}

void LayoutsWindow::renamePane(const QString& text)
{
    config::LayoutDefinition* layout = current();
    const config::ShapeNode* node = layout != nullptr ? config::shapeNodeAt(layout->shape, m_pane) : nullptr;

    if (node == nullptr) {
        return;
    }

    // "_" is how the shape writes an unnamed pane.
    const QString name = text.trimmed() == QLatin1String("_") ? QString() : text.trimmed();
    const QString old = node->name;
    const bool needsName = layout->panes.contains(old) || (!old.isEmpty() && layout->focus == old);
    QString refusal;

    if (!isPaneName(name)) {
        refusal = QStringLiteral("Pane names are letters, digits, “_” and “-”.");
    } else if (name.isEmpty() && needsName) {
        refusal = QStringLiteral("A pane with a command or options needs a name.");
    } else if (name != old && !name.isEmpty() && config::uniquePaneName(layout->shape, name) != name) {
        refusal = QStringLiteral("Another pane is already named “%1”.").arg(name);
    }

    // The field keeps what was typed; the layout keeps its last good name.
    if (!refusal.isEmpty()) {
        m_shapeNotice = refusal;
        m_paneNameDraft = true;
        refresh();
        return;
    }

    if (name == old) {
        m_shapeNotice.clear();
        m_paneNameDraft = false;
        refresh();
        return;
    }

    const bool renamed = editShape([this, &name](config::ShapeNode& shape) {
        config::shapeNodeAt(shape, m_pane)->name = name;
        return m_pane;
    });

    if (!renamed) {
        m_paneNameDraft = true;
        return;
    }

    // Its details and the focus follow the name (nothing left over from an
    // earlier pane of that name gets in their way).
    layout->panes.erase(name);

    if (auto details = layout->panes.extract(old); !details.empty()) {
        details.key() = name;
        layout->panes.insert(std::move(details));
    }

    if (!old.isEmpty() && layout->focus == old) {
        layout->focus = name;
    }

    refresh();
}

void LayoutsWindow::setFocusPane(bool focus)
{
    config::LayoutDefinition* layout = current();

    if (layout == nullptr) {
        return;
    }

    // The first pane has the focus without saying so.
    const std::vector<config::ShapePath> paths = config::shapePanePaths(layout->shape);
    const bool first = !paths.empty() && paths.front() == m_pane;
    layout->focus = focus && !first ? nameSelectedPane() : QString();
    m_shapeNotice.clear();
    m_message.clear();
    refresh();
}

QStringList LayoutsWindow::subtabChoices() const
{
    QStringList choices;
    const config::LayoutDefinition* shown = current();

    for (const config::LayoutDefinition& layout : m_layouts) {
        if (shown != nullptr && &layout != shown && !layout.id.isEmpty() && layout.id != shown->id) {
            choices.append(layout.id);
        }
    }

    return choices;
}

void LayoutsWindow::addSubtab(const QString& id)
{
    config::LayoutDefinition* layout = current();

    if (layout == nullptr || !isEditable() || id.isEmpty()) {
        return;
    }

    layout->subtabs.append(id);
    m_message.clear();
    refresh();
}

void LayoutsWindow::setLayoutBackground(const QString& background)
{
    config::LayoutDefinition* layout = current();

    if (layout == nullptr || !isEditable()) {
        return;
    }

    layout->background = config::isBackgroundAnimation(background) ? background : QString();
    m_message.clear();
    refresh();
}

QString LayoutsWindow::problem(int* index) const
{
    for (std::size_t i = 0; i < m_layouts.size(); ++i) {
        const config::LayoutDefinition& layout = m_layouts.at(i);
        QString found;

        if (layout.id.isEmpty()) {
            found = QStringLiteral("A layout needs a name.");
        } else if (std::ranges::count(m_layouts, layout.id, &config::LayoutDefinition::id) > 1) {
            found = QStringLiteral("Two layouts are named “%1”.").arg(layout.id);
        } else if (const auto shape = config::parseShape(layout.shapeText); !shape) {
            found = QStringLiteral("%1: %2").arg(layout.id, sentence(shape.error().message));
        } else if (layout.subtabs.contains(layout.id)) {
            found = QStringLiteral("%1: a layout can't be its own subtab.").arg(layout.id);
        } else if (layout.subtabs.size() > config::kMaxLayoutSubtabs) {
            found = QStringLiteral("%1: a layout opens %2 subtabs at most.").arg(layout.id, QString::number(config::kMaxLayoutSubtabs));
        }

        // Every subtab is one of the layouts.
        for (const QString& subtab : layout.subtabs) {
            if (found.isEmpty() && std::ranges::find(m_layouts, subtab, &config::LayoutDefinition::id) == m_layouts.end()) {
                found = QStringLiteral("%1: there is no layout “%2” to open as a subtab.").arg(layout.id, subtab);
            }
        }

        if (!found.isEmpty()) {
            if (index != nullptr) {
                *index = static_cast<int>(i);
            }

            return found;
        }
    }

    return {};
}

bool LayoutsWindow::hasUnsavedChanges() const
{
    return normalizedLayouts(m_layouts) != m_baseline;
}

void LayoutsWindow::setMessage(const QString& text, QRgb color)
{
    m_message = text;
    m_messageColor = color;
}

QString LayoutsWindow::statusText() const
{
    return m_status->text();
}

QString LayoutsWindow::shapeMessage() const
{
    return m_shapeMessage->isHidden() ? QString() : m_shapeMessage->text();
}

void LayoutsWindow::refresh()
{
    // The list: one row per layout, the shown one selected.
    {
        const QSignalBlocker blocker(m_list);

        QStringList labels;

        for (const config::LayoutDefinition& layout : m_layouts) {
            labels.append(layout.id.isEmpty() ? QStringLiteral("(no name)") : layout.id);
        }

        if (m_list->count() != labels.size()) {
            m_list->clear();
            m_list->addItems(labels);
        }

        for (int i = 0; i < m_list->count(); ++i) {
            if (m_list->item(i)->text() != labels.at(i)) {
                m_list->item(i)->setText(labels.at(i));
            }
        }

        m_list->setCurrentRow(m_current);
    }

    config::LayoutDefinition* layout = current();
    const bool editable = isEditable();
    m_list->setEnabled(editable);
    m_new->setEnabled(editable);
    m_duplicate->setEnabled(editable && layout != nullptr);
    m_remove->setEnabled(editable && layout != nullptr);
    m_moveUp->setEnabled(editable && m_current > 0);
    m_moveDown->setEnabled(editable && layout != nullptr && static_cast<std::size_t>(m_current) + 1 < m_layouts.size());

    // No layout to show: why, and what to do about it.
    if (layout == nullptr) {
        m_noticeText->setText(editable ? QStringLiteral("No layouts yet. A layout opens a tab already split, with programs running.") : m_blocked);
        m_noticeButton->setText(editable ? QStringLiteral("New Layout") : QStringLiteral("Open Settings"));

        // A centered item is laid out by its size hint, which for wrapped
        // text is one long line: give it the height its width needs.
        m_noticeText->setFixedHeight(m_noticeText->heightForWidth(kNoticeWidth));
        m_pages->setCurrentIndex(1);
        refreshStatus();
        return;
    }

    m_pages->setCurrentIndex(0);

    if (m_id->text().trimmed() != layout->id) {
        m_id->setText(layout->id);
    }

    setFieldText(m_tabName, layout->name);
    m_color->setColor(layout->color);
    m_icon->setTabIcon(layout->icon, layout->color);
    m_background->setText(layout->background.isEmpty() ? QStringLiteral("Default") : backgroundTitle(layout->background));

    if (m_cwd->text().trimmed() != layout->cwd) {
        m_cwd->setText(layout->cwd);
    }

    // The names as typed stay (separators and all) while they mean the same.
    if (subtabsFromText(m_subtabs->text()) != layout->subtabs) {
        m_subtabs->setText(layout->subtabs.join(QStringLiteral(", ")));
    }

    m_addSubtab->setEnabled(!subtabChoices().isEmpty());
    setFieldText(m_shape, layout->shapeText);

    // The selection follows the shape: a pane that is gone gives way to the first.
    if (const config::ShapeNode* node = config::shapeNodeAt(layout->shape, m_pane); node == nullptr || !node->isPane()) {
        const std::vector<config::ShapePath> paths = config::shapePanePaths(layout->shape);
        m_pane = paths.empty() ? config::ShapePath{} : paths.front();
    }

    m_diagram->showLayout(*layout, m_pane);
    const auto shape = config::parseShape(layout->shapeText);
    QString message = m_shapeNotice;

    if (message.isEmpty() && !shape) {
        message = sentence(shape.error().message);
    }

    m_shapeMessage->setText(message);
    m_shapeMessage->setVisible(!message.isEmpty());
    m_removePane->setEnabled(!m_pane.empty());
    refreshPane(*layout);
    refreshStatus();
}

void LayoutsWindow::refreshPane(const config::LayoutDefinition& layout)
{
    const config::ShapeNode* node = config::shapeNodeAt(layout.shape, m_pane);

    if (node == nullptr) {
        return;
    }

    const config::LayoutPane details = paneDetails();

    if (!m_paneNameDraft) {
        setFieldText(m_paneName, node->name);
    }

    if (commandFromText(m_command->toPlainText()) != details.command) {
        m_syncing = true;
        m_command->setPlainText(details.command);
        m_syncing = false;
    }

    if (m_paneCwd->text().trimmed() != details.cwd) {
        m_paneCwd->setText(details.cwd);
    }

    // exec runs a command, hold keeps an exec pane: each needs the other first.
    const bool hasCommand = !details.command.trimmed().isEmpty();
    m_exec->setChecked(details.exec && hasCommand);
    m_exec->setEnabled(hasCommand);
    m_hold->setChecked(details.hold && details.exec && hasCommand);
    m_hold->setEnabled(details.exec && hasCommand);
    m_focus->setChecked(focusPanePath(layout) == m_pane);
}

void LayoutsWindow::refreshStatus()
{
    const bool dirty = hasUnsavedChanges();
    const QString found = problem();
    m_save->setEnabled(isEditable() && dirty && found.isEmpty());
    m_revert->setEnabled(isEditable() && dirty);
    QString text;
    QRgb color = theme::kTextMuted;

    if (!isEditable()) {
        text = QString();
    } else if (!found.isEmpty()) {
        text = found;
        color = theme::kDanger;
    } else if (!m_message.isEmpty()) {
        text = m_message;
        color = m_messageColor;
    } else if (dirty) {
        text = QStringLiteral("Unsaved changes");
    } else if (QFileInfo::exists(m_store.path())) {
        text = QStringLiteral("Saved and applied");
    }

    m_status->setText(text);
    m_status->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(theme::color(color).name()));
}

bool LayoutsWindow::save()
{
    int broken = -1;

    if (!isEditable() || !problem(&broken).isEmpty()) {
        // Show the layout that is in the way.
        if (broken >= 0) {
            selectLayout(broken);
        }

        return false;
    }

    // Nothing to write (Ctrl+S works while the button is off): the file is
    // left exactly as it is.
    if (!hasUnsavedChanges()) {
        return false;
    }

    // Against the file as it is now, so settings changed meanwhile stay.
    const QString base = m_store.text().isEmpty() ? config::newFileTemplate() : m_store.text();
    const auto text = config::setLayouts(base, m_layouts);

    if (!text) {
        setMessage(QStringLiteral("Not saved: %1").arg(text.error()), theme::kDanger);
        refresh();
        return false;
    }

    m_saving = true;
    const auto saved = m_store.save(*text);
    m_saving = false;

    if (!saved) {
        setMessage(QStringLiteral("Not saved: %1").arg(saved.error()), theme::kDanger);
        refresh();
        return false;
    }

    m_layouts = normalizedLayouts(std::move(m_layouts));
    m_baseline = m_layouts;

    setMessage(
        m_layouts.empty() ? QStringLiteral("Saved. New Tab opens a single pane again.") : QStringLiteral("Saved. The New Tab button offers these layouts."),
        theme::kStateDone
    );

    refresh();
    return true;
}

void LayoutsWindow::revert()
{
    loadFromStore();
    setMessage(QStringLiteral("Back to the layouts of the file."), theme::kTextMuted);
    refresh();
}

Overlay* LayoutsWindow::openIconPicker(bool animate)
{
    if (current() == nullptr) {
        return nullptr;
    }

    Overlay* dialog = createIconPickerDialog(this, QStringLiteral("Tab Icon"), current()->icon, [this](const QString& value) {
        if (config::LayoutDefinition* layout = current()) {
            layout->icon = value;
            m_message.clear();
            refresh();
        }
    });

    dialog->open(animate);
    return dialog;
}

void LayoutsWindow::closeEvent(QCloseEvent* event)
{
    if (!hasUnsavedChanges()) {
        event->accept();
        return;
    }

    event->ignore();
    auto* confirm = new Overlay(this);
    confirm->setTitle(QStringLiteral("Discard unsaved changes?"));
    confirm->setMessage(QStringLiteral("Your changes to the layouts haven't been saved."));

    confirm->setButtons({
        Overlay::Button{.label = QStringLiteral("Keep Editing"), .cancel = true},
        Overlay::Button{
            .label = QStringLiteral("Discard"),
            .kind = TextButton::Kind::Destructive,
            .run =
                [this] {
                    // Back to the file, so the second close goes through.
                    loadFromStore();
                    close();
                },
            .accept = true,
        },
    });

    confirm->open();
}

} // namespace matute::client
