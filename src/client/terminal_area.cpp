// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/terminal_area.h"

#include "client/background_view.h"
#include "client/controls.h"
#include "client/pane_frame.h"
#include "client/splitter.h"
#include "client/icons.h"
#include "client/terminal_view.h"
#include "client/theme.h"

#include <QPainter>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <ranges>
#include <utility>

namespace matute::client {

namespace {

constexpr int kEmptyMarkSize = 56;

// How far one Resize* action moves a divider, in cells.
constexpr int kDividerStepCols = 4;
constexpr int kDividerStepRows = 2;

// The empty state (every tab closed; the window stays open): app icon,
// "Matute" and a New Tab button with its shortcut.
class EmptyState : public QWidget {
public:
    explicit EmptyState(QWidget* parent)
        : QWidget(parent)
        , m_button(new TextButton(QStringLiteral("New Tab"), TextButton::Kind::Primary, this))
    {
        m_button->setIcon(Icon::Plus);
        m_button->setFocusPolicy(Qt::NoFocus);
        m_button->resize(m_button->sizeHint() + QSize(12, 0));
    }

protected:
    void resizeEvent(QResizeEvent* /*event*/) override
    {
        m_button->move((width() - m_button->width()) / 2, (height() / 2) + 24);
    }

    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal center = width() / 2.0;
        const qreal middle = height() / 2.0;
        paintIcon(painter, QRectF(center - (kEmptyMarkSize / 2.0), middle - 96, kEmptyMarkSize, kEmptyMarkSize), Icon::AppIcon, kEmptyMarkSize);
        painter.setPen(theme::color(theme::kText));
        painter.setFont(theme::uiFont(20, QFont::DemiBold));
        painter.drawText(QRectF(0, middle - 32, width(), 32), Qt::AlignCenter, QStringLiteral("Matute"));
        painter.setPen(theme::color(theme::kTextMuted));
        painter.setFont(theme::uiFont(theme::kUiSmallPx + 1));
        const QRectF hint(0, m_button->geometry().bottom() + 10, width(), 18);
        painter.drawText(hint, Qt::AlignCenter, shortcutText(Action::NewTab));
    }

private:
    TextButton* m_button;
};

// How near an edge of a pane (as a share of its width or height) a dragged
// pane docks on that side; further in, the two swap.
constexpr qreal kDockBand = 0.3;

constexpr qreal kDropFillAlpha = 0.16;
constexpr qreal kDropOutlineAlpha = 0.9;

// The highlight over the place a dragged pane would take: an accent wash
// with an outline. Never takes the mouse.
class DropIndicator : public QWidget {
public:
    explicit DropIndicator(QWidget* parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QColor fill = theme::color(theme::kAccent);
        fill.setAlphaF(static_cast<float>(kDropFillAlpha));
        QColor outline = theme::color(theme::kAccent);
        outline.setAlphaF(static_cast<float>(kDropOutlineAlpha));
        painter.setBrush(fill);
        painter.setPen(QPen(outline, 2));
        painter.drawRoundedRect(QRectF(rect()).adjusted(2, 2, -2, -2), theme::kRadiusButton, theme::kRadiusButton);
    }
};

// Appends the ids of every split in the tree under `node`.
void collectSplits(const protocol::LayoutNode& node, std::vector<protocol::NodeId>& splits)
{
    if (node.isLeaf()) {
        return;
    }

    splits.push_back(node.id);

    for (const protocol::LayoutNode& child : node.children) {
        collectSplits(child, splits);
    }
}

protocol::PaneId focusedPaneOf(const protocol::Layout& layout)
{
    const auto active = std::ranges::find(layout.tabs, layout.activeTab, &protocol::TabLayout::id);
    return active == layout.tabs.end() ? 0 : active->focusedPane;
}

} // namespace

TerminalArea::TerminalArea(DaemonClient& daemon, QWidget* parent)
    : QWidget(parent)
    , m_daemon(daemon)
    , m_stack(new QStackedWidget(this))
    , m_empty(new EmptyState(this))
    , m_parking(new QWidget(this))
    , m_dropIndicator(new DropIndicator(this))
{
    m_dropIndicator->hide();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_stack);
    layout->addWidget(m_empty);
    m_stack->hide();
    m_empty->hide();
    m_parking->hide();

    connect(m_empty->findChild<TextButton*>(), &QAbstractButton::clicked, this, [this] {
        Q_EMIT actionRequested(Action::NewTab);
    });
}

TerminalArea::~TerminalArea() = default;

PaneFrame* TerminalArea::ensureFrame(protocol::PaneId pane)
{
    PaneFrame*& frame = m_frames[pane];

    if (frame == nullptr) {
        frame = new PaneFrame(m_daemon, pane, m_parking);
        TerminalView* view = frame->view();
        connect(view, &TerminalView::actionRequested, this, &TerminalArea::actionRequested);
        connect(view, &TerminalView::customShortcutRequested, this, &TerminalArea::customShortcutRequested);
        connect(view, &TerminalView::urlActivated, this, &TerminalArea::urlActivated);
        connect(view, &TerminalView::contextMenuRequested, this, &TerminalArea::contextMenuRequested);
        connect(frame, &PaneFrame::closeRequested, this, &TerminalArea::closeRequested);
        connect(frame, &PaneFrame::zoomRequested, this, &TerminalArea::toggleZoomOf);
        connect(frame, &PaneFrame::moveDragged, this, &TerminalArea::paneDragged);
        connect(frame, &PaneFrame::moveDropped, this, &TerminalArea::paneDropped);
        connect(frame, &PaneFrame::moveCancelled, this, &TerminalArea::paneDragCancelled);

        connect(view, &TerminalView::clickedToFocus, this, [this](protocol::PaneId clicked) {
            if (clicked != focusedPaneOf(m_layout)) {
                Q_EMIT focusRequested(clicked);
            }
        });
    }

    return frame;
}

bool TerminalArea::resetSplit(protocol::NodeId node)
{
    const auto splitter = m_splits.find(node);

    if (splitter == m_splits.end()) {
        return false;
    }

    for (const protocol::TabLayout& tab : m_layout.tabs) {
        if (auto ratios = protocol::resetRatios(tab.root, node)) {
            splitter->second->setRatios(*ratios);
            Q_EMIT ratiosChanged(node, splitter->second->ratios());
            return true;
        }
    }

    return false;
}

void TerminalArea::resetAllSplits()
{
    const auto active = std::ranges::find(m_layout.tabs, m_layout.activeTab, &protocol::TabLayout::id);

    if (active == m_layout.tabs.end()) {
        return;
    }

    std::vector<protocol::NodeId> splits;
    collectSplits(active->root, splits);

    for (const protocol::NodeId node : splits) {
        resetSplit(node);
    }
}

bool TerminalArea::setDividerShare(protocol::NodeId node, int index, double first)
{
    const auto splitter = m_splits.find(node);

    if (splitter == m_splits.end() || first <= 0 || first >= 1) {
        return false;
    }

    std::vector<double> ratios = splitter->second->ratios();

    if (index < 1 || std::cmp_greater_equal(index, ratios.size())) {
        return false;
    }

    const auto after = static_cast<std::size_t>(index);
    const double both = ratios.at(after - 1) + ratios.at(after);
    ratios.at(after - 1) = both * first;
    ratios.at(after) = both - ratios.at(after - 1);
    splitter->second->setRatios(std::move(ratios));
    Q_EMIT ratiosChanged(node, splitter->second->ratios());
    return true;
}

bool TerminalArea::toggleZoom()
{
    const auto active = std::ranges::find(m_layout.tabs, m_layout.activeTab, &protocol::TabLayout::id);

    if (active == m_layout.tabs.end() || active->root.isLeaf()) {
        return false;
    }

    if (m_zoomed.contains(active->id)) {
        m_zoomed.erase(active->id);
    } else {
        m_zoomed[active->id] = active->focusedPane;
    }

    updateZoom();
    updatePaneDecorations();
    focusTerminal();
    Q_EMIT zoomChanged();
    return true;
}

void TerminalArea::toggleZoomOf(protocol::PaneId pane)
{
    if (pane == focusedPaneOf(m_layout)) {
        toggleZoom();
    } else {
        m_pendingZoom = pane;
    }
}

protocol::PaneId TerminalArea::zoomedPane(protocol::TabId tab) const
{
    const auto found = m_zoomed.find(tab);
    return found == m_zoomed.end() ? 0 : found->second;
}

std::optional<TerminalArea::DropZone> TerminalArea::dropZoneAt(protocol::PaneId dragged, QPoint position) const
{
    const auto tab = std::ranges::find(m_layout.tabs, m_layout.activeTab, &protocol::TabLayout::id);

    if (tab == m_layout.tabs.end() || !m_stack->isVisible()) {
        return std::nullopt;
    }

    for (const protocol::PaneId pane : protocol::panesInOrder(tab->root)) {
        const PaneFrame* frame = frameFor(pane);

        // Panes hidden by a zoom take no drops.
        if (frame == nullptr || !frame->isVisible()) {
            continue;
        }

        const QRect area(frame->mapTo(this, QPoint(0, 0)), frame->size());

        if (!area.contains(position)) {
            continue;
        }

        if (pane == dragged) {
            return std::nullopt;
        }

        // The nearest edge, each distance as a share of the pane's size.
        const qreal x = static_cast<qreal>(position.x() - area.left()) / std::max(area.width(), 1);
        const qreal y = static_cast<qreal>(position.y() - area.top()) / std::max(area.height(), 1);

        const std::array<std::pair<qreal, DropPlace>, 4> edges = {{
            {x, DropPlace::Left},
            {1 - x, DropPlace::Right},
            {y, DropPlace::Up},
            {1 - y, DropPlace::Down},
        }};

        const auto* nearest = std::ranges::min_element(edges, {}, &std::pair<qreal, DropPlace>::first);
        DropZone zone{.target = pane, .place = DropPlace::Swap, .area = area};

        if (nearest->first >= kDockBand) {
            return zone;
        }

        zone.place = nearest->second;
        const int halfWidth = area.width() / 2;
        const int halfHeight = area.height() / 2;

        switch (zone.place) {
        case DropPlace::Left:
            zone.area.setWidth(halfWidth);
            break;
        case DropPlace::Right:
            zone.area.setLeft(area.left() + halfWidth);
            break;
        case DropPlace::Up:
            zone.area.setHeight(halfHeight);
            break;
        case DropPlace::Down:
            zone.area.setTop(area.top() + halfHeight);
            break;
        case DropPlace::Swap:
            break;
        }

        return zone;
    }

    return std::nullopt;
}

void TerminalArea::showDropZone(const QRect& area)
{
    if (area.isEmpty()) {
        m_dropIndicator->hide();
        return;
    }

    m_dropIndicator->setGeometry(area);
    m_dropIndicator->show();
    m_dropIndicator->raise();
}

QRect TerminalArea::shownDropZone() const
{
    return m_dropIndicator->isVisible() ? m_dropIndicator->geometry() : QRect();
}

void TerminalArea::updateZoom()
{
    // A zoom ends when its pane loses the focus or the tab isn't split anymore.
    const auto ended = std::erase_if(m_zoomed, [this](const auto& entry) {
        const auto tab = std::ranges::find(m_layout.tabs, entry.first, &protocol::TabLayout::id);
        return tab == m_layout.tabs.end() || tab->root.isLeaf() || tab->focusedPane != entry.second;
    });

    // Show what the zooms hid. Widgets parked or reparented since then (by
    // applyLayout) stay as they are; their splitters get their shares back.
    std::set<Splitter*> shown;

    for (const QPointer<QWidget>& widget : m_zoomHidden) {
        auto* splitter = widget == nullptr ? nullptr : qobject_cast<Splitter*>(widget->parentWidget());

        if (splitter != nullptr) {
            widget->show();
            shown.insert(splitter);
        }
    }

    m_zoomHidden.clear();

    for (Splitter* splitter : shown) {
        splitter->applyRatios();
    }

    // Hide every branch beside the one holding the zoomed pane, at each
    // level up to the tab's root; QSplitter gives the rest all the space and
    // hides the handles next to hidden children.
    for (const auto& [tab, pane] : m_zoomed) {
        QWidget* branch = frameFor(pane);

        while (branch != nullptr) {
            auto* splitter = qobject_cast<Splitter*>(branch->parentWidget());

            if (splitter == nullptr) {
                break;
            }

            for (int i = 0; i < splitter->count(); ++i) {
                QWidget* child = splitter->widget(i);

                if (child != branch && !child->isHidden()) {
                    child->hide();
                    m_zoomHidden.emplace_back(child);
                }
            }

            branch = splitter;
        }
    }

    if (ended > 0) {
        Q_EMIT zoomChanged();
    }
}

bool TerminalArea::moveDivider(Direction direction)
{
    PaneFrame* frame = frameFor(focusedPane());

    if (frame == nullptr || !frame->isVisible() || m_zoomed.contains(m_layout.activeTab)) {
        return false;
    }

    const bool horizontal = direction == Direction::Left || direction == Direction::Right;
    const Qt::Orientation orientation = horizontal ? Qt::Horizontal : Qt::Vertical;

    // The nearest split along the axis that holds the pane.
    QWidget* branch = frame;
    Splitter* splitter = nullptr;

    while (branch != nullptr) {
        splitter = qobject_cast<Splitter*>(branch->parentWidget());

        if (splitter == nullptr || splitter->orientation() == orientation) {
            break;
        }

        branch = splitter;
    }

    if (splitter == nullptr || splitter->count() < 2) {
        return false;
    }

    // The divider after the branch, or before it for the last child; it lies
    // between children `before` and `before + 1`.
    const int index = splitter->indexOf(branch);
    const int before = index < splitter->count() - 1 ? index : index - 1;
    const auto first = static_cast<qsizetype>(before);
    const auto second = first + 1;

    // A few cells per press, in logical pixels.
    const CellMetrics& metrics = frame->view()->metrics();
    const qreal cell = horizontal ? metrics.cellWidth : metrics.cellHeight;
    const int step = std::max(1, static_cast<int>(std::lround((horizontal ? kDividerStepCols : kDividerStepRows) * cell / metrics.dpr)));
    const bool forward = direction == Direction::Right || direction == Direction::Down;
    QList<int> sizes = splitter->sizes();
    const int shrinking = forward ? static_cast<int>(second) : static_cast<int>(first);
    const QSize minimum = splitter->widget(shrinking)->minimumSizeHint().expandedTo(splitter->widget(shrinking)->minimumSize());
    const int room = sizes.at(shrinking) - (horizontal ? minimum.width() : minimum.height());
    const int moved = std::min(step, room);

    if (moved <= 0) {
        return false;
    }

    sizes[first] += forward ? moved : -moved;
    sizes[second] += forward ? -moved : moved;
    int total = 0;

    for (const int size : sizes) {
        total += size;
    }

    if (total <= 0) {
        return false;
    }

    std::vector<double> ratios;
    ratios.reserve(static_cast<std::size_t>(sizes.size()));

    for (const int size : sizes) {
        ratios.push_back(static_cast<double>(size) / total);
    }

    splitter->setRatios(std::move(ratios));

    for (const auto& [node, split] : m_splits) {
        if (split == splitter) {
            Q_EMIT ratiosChanged(node, splitter->ratios());
            break;
        }
    }

    return true;
}

QWidget* TerminalArea::buildNode(const protocol::LayoutNode& node)
{
    if (node.isLeaf()) {
        return ensureFrame(node.pane);
    }

    Splitter*& splitter = m_splits[node.id];
    const Qt::Orientation orientation = node.orientation == protocol::Orientation::Horizontal ? Qt::Horizontal : Qt::Vertical;

    if (splitter == nullptr) {
        splitter = new Splitter(orientation, m_parking, Splitter::Kind::Panes);
        const protocol::NodeId id = node.id;
        Splitter* created = splitter;

        connect(splitter, &Splitter::dragFinished, this, [this, id, created] {
            Q_EMIT ratiosChanged(id, created->ratios());
        });

        connect(splitter, &Splitter::handleDoubleClicked, this, [this, id] {
            resetSplit(id);
        });

        connect(splitter, &Splitter::handleMenuRequested, this, [this, id](int index, QPoint globalPosition) {
            Q_EMIT dividerMenuRequested(id, index, globalPosition);
        });
    }

    splitter->setSplitOrientation(orientation);
    std::vector<QWidget*> children;
    children.reserve(node.children.size());

    for (const protocol::LayoutNode& child : node.children) {
        children.push_back(buildNode(child));
    }

    // Children in layout order; QSplitter::insertWidget moves a widget that
    // is already in the splitter.
    for (std::size_t i = 0; i < children.size(); ++i) {
        QWidget* child = children.at(i);
        const auto index = static_cast<int>(i);

        if (splitter->indexOf(child) != index) {
            splitter->insertWidget(index, child);
        }

        child->show();
    }

    // Take the daemon's ratios when they differ from ours, or when the
    // children changed (QSplitter sizes a new child from its size hint).
    // A drag we just reported comes back unchanged and is left alone.
    const std::vector<double>& current = splitter->ratios();
    const auto previous = m_previousExpected.find(node.id);
    const bool sameChildren = previous != m_previousExpected.end() && previous->second == children;

    const bool sameRatios = current.size() == node.ratios.size() && std::ranges::equal(current, node.ratios, [](double a, double b) {
                                return std::abs(a - b) < 1e-6;
                            });

    m_expected[node.id] = children;

    if (!sameRatios || !sameChildren) {
        splitter->setRatios(node.ratios);
    }

    return splitter;
}

void TerminalArea::applyLayout(const protocol::Layout& layout)
{
    m_layout = layout;
    m_previousExpected = std::move(m_expected);
    m_expected.clear();
    std::set<protocol::PaneId> panes;
    std::set<protocol::TabId> tabs;

    for (const protocol::TabLayout& tab : layout.tabs) {
        tabs.insert(tab.id);

        for (const protocol::PaneId pane : protocol::panesInOrder(tab.root)) {
            panes.insert(pane);
        }

        QWidget*& page = m_pages[tab.id];

        if (page == nullptr) {
            page = new QWidget(m_stack);
            auto* pageLayout = new QVBoxLayout(page);
            pageLayout->setContentsMargins(0, 0, 0, 0);
            m_stack->addWidget(page);
        }

        QWidget* root = buildNode(tab.root);
        auto* pageLayout = page->layout();

        if (pageLayout->count() != 1 || pageLayout->itemAt(0)->widget() != root) {
            pageLayout->addWidget(root);
        }

        root->show();
    }

    // A splitter keeps only the children it should hold now; others wait in
    // the parking widget (they were placed elsewhere or are about to be deleted).
    // buildNode set the ratios while those children were still in, when the
    // counts didn't match and nothing was applied; apply them now, or QSplitter
    // would hand the freed space out by its own rules.
    for (const auto& [id, children] : m_expected) {
        Splitter* splitter = m_splits.at(id);
        bool parked = false;

        for (int i = splitter->count() - 1; i >= 0; --i) {
            QWidget* child = splitter->widget(i);

            if (std::ranges::find(children, child) == children.end()) {
                child->hide();
                child->setParent(m_parking);
                parked = true;
            }
        }

        if (parked) {
            splitter->applyRatios();
        }
    }

    removeStale(panes, tabs);

    if (const auto active = m_pages.find(layout.activeTab); active != m_pages.end()) {
        m_stack->setCurrentWidget(active->second);
    }

    // A header double-click that waited for its pane to get the focus. Any
    // other layout arriving first drops it, so it can't fire much later.
    const protocol::PaneId pending = std::exchange(m_pendingZoom, 0);
    const auto current = std::ranges::find(m_layout.tabs, m_layout.activeTab, &protocol::TabLayout::id);
    const bool zoomStarted = pending != 0 && current != m_layout.tabs.end() && !current->root.isLeaf() && current->focusedPane == pending;

    if (zoomStarted) {
        m_zoomed[current->id] = pending;
    }

    updateZoom();
    updatePaneDecorations();
    updateVisibility();

    // A tab may have come with a background of its own.
    if (m_background == nullptr) {
        updateBackground();
    }

    if (zoomStarted) {
        Q_EMIT zoomChanged();
    }
}

void TerminalArea::removeStale(const std::set<protocol::PaneId>& panes, const std::set<protocol::TabId>& tabs)
{
    // Frames first (parked out of any dead splitter), then splitters, then pages.
    std::erase_if(m_frames, [this, &panes](const auto& entry) {
        if (panes.contains(entry.first)) {
            return false;
        }

        entry.second->hide();
        entry.second->setParent(m_parking);
        entry.second->deleteLater();
        return true;
    });

    std::erase_if(m_splits, [this](const auto& entry) {
        if (m_expected.contains(entry.first)) {
            return false;
        }

        entry.second->hide();
        entry.second->setParent(m_parking);
        entry.second->deleteLater();
        return true;
    });

    std::erase_if(m_pages, [this, &tabs](const auto& entry) {
        if (tabs.contains(entry.first)) {
            return false;
        }

        m_stack->removeWidget(entry.second);
        entry.second->deleteLater();
        return true;
    });
}

void TerminalArea::setAttentionPanes(std::set<protocol::PaneId> panes)
{
    if (panes != m_attention) {
        m_attention = std::move(panes);
        updatePaneDecorations();
    }
}

void TerminalArea::setPaneLabels(std::map<protocol::PaneId, std::pair<QString, QString>> labels)
{
    if (labels != m_labels) {
        m_labels = std::move(labels);
        updatePaneDecorations();
    }
}

void TerminalArea::updatePaneDecorations()
{
    const bool headers = theme::settings().paneHeaders;

    for (const protocol::TabLayout& tab : m_layout.tabs) {
        const std::vector<protocol::PaneId> panes = protocol::panesInOrder(tab.root);

        // A zoomed tab looks like a single pane, except that the pane keeps
        // its header (the others are hidden), which a double-click unzooms.
        const bool several = panes.size() > 1;
        const bool split = several && !m_zoomed.contains(tab.id);

        for (const protocol::PaneId pane : panes) {
            PaneFrame* frame = frameFor(pane);

            if (frame == nullptr) {
                continue;
            }

            const auto label = m_labels.find(pane);
            const bool hasTitle = label != m_labels.end() && !label->second.first.isEmpty();
            frame->header()->setLabels(hasTitle ? label->second.first : QStringLiteral("Terminal"), label != m_labels.end() ? label->second.second : QString());
            frame->header()->setFocused(pane == tab.focusedPane);
            frame->header()->setVisible(several && headers);
            frame->view()->setDimmed(split && pane != tab.focusedPane);
            frame->view()->setAttention(split && m_attention.contains(pane));
        }
    }
}

void TerminalArea::applyUpdate(const protocol::ScreenUpdate& update) const
{
    if (TerminalView* view = viewFor(update.pane)) {
        view->applyUpdate(update);
    }
}

void TerminalArea::applySettings(bool quickFade)
{
    updateBackground(quickFade);
    m_appliedAlpha = theme::terminalBackgroundAlpha();

    for (const auto& [pane, frame] : m_frames) {
        frame->view()->applySettings();
        frame->header()->refreshShortcut();
    }

    // panes.headers: show or hide the headers, and the stacked dividers
    // under them go between 0px and a double line. Dividers also repaint
    // their gap for the new background color and opacity.
    for (const auto& [node, splitter] : m_splits) {
        splitter->refreshDividers();
    }

    updatePaneDecorations();
    update();
}

void TerminalArea::refetchHistory()
{
    for (const auto& [pane, frame] : m_frames) {
        frame->view()->refetchHistory();
    }
}

void TerminalArea::tabBackgroundChanged()
{
    // Between two animated tabs only the background changes.
    if (theme::terminalBackgroundAlpha() != m_appliedAlpha) {
        applySettings(true);
    } else {
        updateBackground(true);
    }
}

void TerminalArea::updateBackground(bool quickFade)
{
    const bool animated = theme::backgroundAnimated();

    // A tab with a background of its own, or one [tabs.backgrounds] could
    // give a tab, will want the view when it shows: made ahead (at startup,
    // with a restored session) so switching to it doesn't have to.
    const auto animation = [](const QString& name) {
        return name != QLatin1StringView("off") && config::isBackgroundAnimation(name);
    };

    const bool wanted = animated || std::ranges::any_of(m_layout.tabs, [&animation](const protocol::TabLayout& tab) {
        return animation(tab.background);
    }) || std::ranges::any_of(theme::settings().tabBackgrounds | std::views::values, animation);

    if (m_background == nullptr && !wanted) {
        return;
    }

    // The GL widget switches the window to GPU composition for good, so
    // once made it stays: only hidden while nothing is animated.
    if (m_background == nullptr) {
        m_background = new BackgroundView(this);
        m_background->setGeometry(rect());
        m_background->lower();
        connect(m_background, &BackgroundView::presetChanged, this, &TerminalArea::backgroundPresetChanged);
    }

    if (animated) {
        m_background->applySettings(quickFade);
    }

    updateVisibility();
    Q_EMIT backgroundPresetChanged(animated ? m_background->preset() : QString());
}

void TerminalArea::resendSizes()
{
    for (const auto& [pane, frame] : m_frames) {
        if (frame->view()->isVisible()) {
            frame->view()->resendSize();
        }
    }
}

void TerminalArea::setStatusText(const QString& text)
{
    m_status = text;
    updateVisibility();
}

protocol::PaneId TerminalArea::focusedPane() const
{
    return focusedPaneOf(m_layout);
}

TerminalView* TerminalArea::viewFor(protocol::PaneId pane) const
{
    const PaneFrame* frame = frameFor(pane);
    return frame == nullptr ? nullptr : frame->view();
}

PaneFrame* TerminalArea::frameFor(protocol::PaneId pane) const
{
    const auto found = m_frames.find(pane);
    return found == m_frames.end() ? nullptr : found->second;
}

Splitter* TerminalArea::splitterFor(protocol::NodeId node) const
{
    const auto found = m_splits.find(node);
    return found == m_splits.end() ? nullptr : found->second;
}

bool TerminalArea::hasRoomToSplit(protocol::PaneId pane, bool right) const
{
    const PaneFrame* frame = frameFor(pane);

    if (frame == nullptr || !frame->isVisible()) {
        return true;
    }

    // The new pane takes half of this pane's space, and once the tab is
    // split every pane has a header above its terminal (panes.headers), or
    // else a double-line divider between the stacked panes.
    const QSize minimum = frame->view()->minimumSize();

    if (right) {
        return frame->width() >= (2 * minimum.width()) + theme::kPaneDividerWidth;
    }

    if (theme::settings().paneHeaders) {
        return frame->height() >= 2 * (minimum.height() + theme::kPaneHeaderHeight);
    }

    return frame->height() >= (2 * minimum.height()) + theme::kPaneDividerWidth;
}

std::optional<protocol::PaneId> TerminalArea::neighbor(Direction direction) const
{
    const auto active = std::ranges::find(m_layout.tabs, m_layout.activeTab, &protocol::TabLayout::id);
    const PaneFrame* from = frameFor(focusedPane());

    if (active == m_layout.tabs.end() || from == nullptr) {
        return std::nullopt;
    }

    // Candidates lie entirely on the requested side (dividers make the gap
    // a few pixels wide). Prefer the one overlapping the focused pane the
    // most across the movement axis, then the nearest. Frames, not views:
    // a header between two stacked views would widen the gap.
    const QRect origin(from->mapTo(this, QPoint(0, 0)), from->size());
    const int slack = 2 * (theme::kPaneDividerGrab + 1);
    std::optional<protocol::PaneId> best;
    int bestOverlap = -1;
    int bestDistance = std::numeric_limits<int>::max();

    for (const protocol::PaneId pane : protocol::panesInOrder(active->root)) {
        const PaneFrame* frame = frameFor(pane);

        if (frame == from || frame == nullptr || !frame->isVisible()) {
            continue;
        }

        const QRect rect(frame->mapTo(this, QPoint(0, 0)), frame->size());
        const bool horizontal = direction == Direction::Left || direction == Direction::Right;
        int distance = 0;

        switch (direction) {
        case Direction::Left:
            distance = origin.left() - rect.right();
            break;
        case Direction::Right:
            distance = rect.left() - origin.right();
            break;
        case Direction::Up:
            distance = origin.top() - rect.bottom();
            break;
        case Direction::Down:
            distance = rect.top() - origin.bottom();
            break;
        }

        if (distance <= 0 || distance > slack + (horizontal ? width() : height())) {
            continue;
        }

        const int overlap = horizontal ? std::min(origin.bottom(), rect.bottom()) - std::max(origin.top(), rect.top())
                                       : std::min(origin.right(), rect.right()) - std::max(origin.left(), rect.left());

        if (overlap > bestOverlap || (overlap == bestOverlap && distance < bestDistance)) {
            best = pane;
            bestOverlap = overlap;
            bestDistance = distance;
        }
    }

    // Panes that don't touch the focused one across the movement axis aren't neighbors.
    if (bestOverlap <= 0) {
        return std::nullopt;
    }

    return best;
}

void TerminalArea::focusTerminal() const
{
    TerminalView* view = viewFor(focusedPane());

    if (view != nullptr && view->isVisible()) {
        view->setFocus(Qt::OtherFocusReason);
    }
}

void TerminalArea::updateVisibility()
{
    const bool showTerminals = m_status.isEmpty() && !m_layout.tabs.empty();
    const bool showEmpty = m_status.isEmpty() && m_layout.tabs.empty();

    // Hide before showing: for a moment with both visible the layout splits
    // the height between them, the views get a shorter grid and send it as
    // pane.resize, and a full-screen program (nano) re-scrolls on that brief
    // shrink, so a reattach would come back with its view moved.
    if (!showTerminals) {
        m_stack->hide();
    }

    if (!showEmpty) {
        m_empty->hide();
    }

    m_stack->setVisible(showTerminals);
    m_empty->setVisible(showEmpty);

    // Behind the terminals and the empty state, not behind a status text.
    if (m_background != nullptr) {
        m_background->setVisible(m_status.isEmpty() && theme::backgroundAnimated());
    }

    update();
}

void TerminalArea::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);

    if (m_background != nullptr) {
        m_background->setGeometry(rect());
    }
}

void TerminalArea::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.fillRect(rect(), theme::color(theme::kBgTerminal));

    if (!m_status.isEmpty()) {
        painter.setPen(theme::color(theme::kTextMuted));
        painter.setFont(theme::uiFont(theme::kUiTextPx));
        painter.drawText(rect().adjusted(32, 32, -32, -32), Qt::AlignCenter | Qt::TextWordWrap, m_status);
    }
}

} // namespace matute::client
