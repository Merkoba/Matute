// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/tab_list.h"

#include "client/controls.h"
#include "client/icons.h"
#include "client/key_bindings.h"
#include "client/popup_menu.h"
#include "client/tab_badge.h"
#include "client/theme.h"
#include "config/layouts.h"

#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QTextDocument>
#include <QTimer>
#include <QToolTip>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>

namespace matute::client {

namespace {

// Space between rows and around the list.
constexpr int kRowGap = 2;
constexpr int kListInset = 8;

// Fixed slot for the agent state indicator, and the indicators' sizes:
// spinner diameter and stroke, attention dot and its widest halo, check.
constexpr int kStateSlot = 22;
constexpr qreal kSpinnerSize = 11;
constexpr qreal kSpinnerStroke = 1.75;
constexpr qreal kDotRadius = 3.5;
constexpr qreal kHaloRadius = 7.5;
constexpr int kCheckSize = 16;
constexpr int kBellIconSize = 15;

// The tab's icon (tabs.icons): a rounded square at the row's start (the
// state slot goes away; the agent state becomes a ring around the icon),
// its glyph sizes (a letter, a symbol), and the strength of its color's tint.
constexpr int kBadgeSize = 22;
constexpr int kBadgeLeft = 10;
constexpr int kBadgeLetterPx = 12;
constexpr int kBadgeSymbolPx = 14;
constexpr float kBadgeTintDark = 0.18F;
constexpr float kBadgeTintLight = 0.14F;

// The state ring around the icon: gap from the icon's edge, stroke, the
// working arc's share of the perimeter and the time of one lap (slower than
// the round spinner, since the path is longer), its track's alpha and the
// needs-input pulse's lowest alpha.
constexpr qreal kRingGap = 2.5;
constexpr qreal kRingStroke = 1.75;
constexpr qreal kRingArc = 0.3;
constexpr qreal kRingLapMs = theme::kSpinnerTurnMs * 1.6;
constexpr float kRingTrackAlpha = 0.2F;
constexpr qreal kRingPulseMin = 0.25;

// How far a subtab's row starts to the right of its parent's.
constexpr int kSubtabIndent = 14;

// The line down that indent, beside a group's subtab rows.
constexpr qreal kRailWidth = 1.5;
constexpr float kRailAlpha = 0.5F;

constexpr int kCloseSize = 22;

// The fold button of a row heading a group: the chevron's square and its
// distance from the close button.
constexpr int kFoldSize = 20;
constexpr int kFoldGap = 2;
constexpr int kAccentBarWidth = 2;

// Scroll indicator: width, shown time after scrolling, fade.
constexpr int kIndicatorWidth = 4;
constexpr int kIndicatorHoldMs = 800;

// The indicator under the pointer or dragged: wider and more solid. It takes
// the mouse over the whole inset right of the rows, so it never covers a
// row's buttons.
constexpr int kIndicatorActiveWidth = 6;
constexpr int kIndicatorGrabWidth = kListInset;
constexpr int kIndicatorEdgeGap = 2;
constexpr qreal kIndicatorMinThumb = 24.0;
constexpr float kIndicatorOpacity = 0.45F;
constexpr float kIndicatorActiveOpacity = 0.70F;

// One wheel notch scrolls this many pixels.
constexpr int kWheelStep = 40;

// Empty space kept below the last row, so a list that overflows still ends
// in room to double-click for a new tab.
constexpr int kTailSpace = theme::kTabRowHeight;

// Bell flash strength (alpha of the accent fill at its peak) and sticky bell
// row tint (alpha of the attention wash on inactive tabs with an unread bell).
constexpr qreal kBellAlpha = 0.28;
constexpr float kBellStickyAlpha = 0.08F;

// Selected rows: accent wash and outline strength.
constexpr float kSelectedAlpha = 0.12F;
constexpr float kSelectedOutlineAlpha = 0.45F;

// Keyboard-highlighted row (the filter field's arrows): outline strength.
constexpr float kHighlightOutlineAlpha = 0.6F;

constexpr int kFrameMs = 16;

// What a ">mode" filter keeps.
enum class FilterMode : std::uint8_t {
    Working,
    Done,
    Tasks,
    Input,
    Idle,
    Agents,
    Split,
    Remote,
    Bell,
    Groups,
};

struct FilterModeName {
    QLatin1StringView name;
    FilterMode mode;
};

// The mode names, matched by prefix in this order (">i" is ">input").
constexpr std::array kFilterModes = {
    FilterModeName{.name = QLatin1StringView("working"), .mode = FilterMode::Working},
    FilterModeName{.name = QLatin1StringView("done"), .mode = FilterMode::Done},
    FilterModeName{.name = QLatin1StringView("tasks"), .mode = FilterMode::Tasks},
    FilterModeName{.name = QLatin1StringView("input"), .mode = FilterMode::Input},
    FilterModeName{.name = QLatin1StringView("idle"), .mode = FilterMode::Idle},
    FilterModeName{.name = QLatin1StringView("agents"), .mode = FilterMode::Agents},
    FilterModeName{.name = QLatin1StringView("split"), .mode = FilterMode::Split},
    FilterModeName{.name = QLatin1StringView("remote"), .mode = FilterMode::Remote},
    FilterModeName{.name = QLatin1StringView("bell"), .mode = FilterMode::Bell},
    FilterModeName{.name = QLatin1StringView("groups"), .mode = FilterMode::Groups},
};

// The mode `name` (the word after ">", possibly still being typed) stands
// for: the first one it is a prefix of, case-insensitive.
std::optional<FilterMode> filterModeFor(QStringView name)
{
    const auto* const found = std::ranges::find_if(kFilterModes, [name](const FilterModeName& entry) {
        return entry.name.startsWith(name, Qt::CaseInsensitive);
    });

    return found == kFilterModes.end() ? std::nullopt : std::optional{found->mode};
}

// Whether a pane in `state` counts for an agent mode.
bool stateMatchesMode(protocol::AgentState state, FilterMode mode)
{
    switch (mode) {
    case FilterMode::Working:
        return state == protocol::AgentState::Working;
    case FilterMode::Done:
        return state == protocol::AgentState::Done;
    case FilterMode::Tasks:
        return state == protocol::AgentState::Working || state == protocol::AgentState::NeedsInput || state == protocol::AgentState::Done;
    case FilterMode::Input:
        return state == protocol::AgentState::NeedsInput;
    case FilterMode::Idle:
        return state == protocol::AgentState::Idle;
    case FilterMode::Agents:
        return state != protocol::AgentState::None;
    case FilterMode::Split:
    case FilterMode::Remote:
    case FilterMode::Bell:
    case FilterMode::Groups:
        return false;
    }

    return false;
}

// Whether `tab` belongs to a group: it is a subtab, or a tab with subtabs.
bool inGroup(const protocol::TabLayout& tab, const std::vector<protocol::TabLayout>& tabs)
{
    return tab.parent != 0 || std::ranges::contains(tabs, tab.id, &protocol::TabLayout::parent);
}

// Whether `mode` keeps the tab (every mode but Bell and Groups, which the
// list itself answers from its sticky bells and its tabs). The agent modes look at every pane, not
// just the one whose state the row shows: a tab with one agent done and
// another still working is in both ">done" and ">working".
bool tabMatchesMode(const protocol::TabLayout& tab, const std::map<protocol::PaneId, PaneInfo>& panes, FilterMode mode)
{
    const std::vector<protocol::PaneId> ids = protocol::panesInOrder(tab.root);

    if (mode == FilterMode::Split) {
        return ids.size() > 1;
    }

    return std::ranges::any_of(ids, [&panes, mode](protocol::PaneId pane) {
        const auto found = panes.find(pane);

        if (found == panes.end()) {
            return false;
        }

        return mode == FilterMode::Remote ? !found->second.remoteHost.isEmpty() : stateMatchesMode(found->second.agentState, mode);
    });
}

} // namespace

protocol::PaneId mostUrgentPane(const protocol::TabLayout& tab, const std::map<protocol::PaneId, PaneInfo>& panes)
{
    protocol::PaneId best = 0;
    int bestUrgency = protocol::urgency(protocol::AgentState::Idle);

    for (const protocol::PaneId pane : protocol::panesInOrder(tab.root)) {
        const auto found = panes.find(pane);

        if (found != panes.end() && protocol::urgency(found->second.agentState) > bestUrgency) {
            best = pane;
            bestUrgency = protocol::urgency(found->second.agentState);
        }
    }

    return best;
}

QString agentHeadline(const PaneInfo& pane)
{
    QString agent = pane.agentName.isEmpty() ? QStringLiteral("Agent") : pane.agentName;
    agent[0] = agent.at(0).toUpper();

    switch (pane.agentState) {
    case protocol::AgentState::Working:
        return agent + QStringLiteral(" is working");
    case protocol::AgentState::NeedsInput:
        return agent + QStringLiteral(" needs your input");
    case protocol::AgentState::Done:
        return agent + QStringLiteral(" is done");
    case protocol::AgentState::None:
    case protocol::AgentState::Idle:
        break;
    }

    return {};
}

QString agentSummary(const PaneInfo& pane)
{
    QString summary = agentHeadline(pane);

    if (!summary.isEmpty() && !pane.agentMessage.isEmpty()) {
        summary += QStringLiteral(" \u00B7 ") + pane.agentMessage;
    }

    return summary;
}

QString displayDirectory(const QString& path)
{
    if (!theme::settings().shortenHome) {
        return path;
    }

    const QString shortened = config::shortenHome(path);
    return shortened == QLatin1String("~") ? path : shortened;
}

TabList::TabList(QWidget* parent)
    : QWidget(parent)
    , m_hoverAnimation(new QVariantAnimation(this))
    , m_animationTimer(new QTimer(this))
    , m_indicator(new QVariantAnimation(this))
    , m_indicatorHold(new QTimer(this))
    , m_editor(new QLineEdit(this))
    , m_menu(new PopupMenu(this))
    , m_stateTimer(new QTimer(this))
{
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover);
    m_hoverAnimation->setDuration(theme::kHoverMs);
    m_hoverAnimation->setEasingCurve(QEasingCurve::OutCubic);
    m_animationTimer->setInterval(kFrameMs);
    m_indicator->setDuration(theme::kFadeMs * 2);
    m_indicator->setStartValue(0.0);
    m_indicator->setEndValue(0.0);
    m_indicatorHold->setSingleShot(true);
    m_indicatorHold->setInterval(kIndicatorHoldMs);

    connect(m_hoverAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_hoverValue = value.toReal();
        update();
    });

    // Bell flashes: repaint every frame while one is fading.
    connect(m_animationTimer, &QTimer::timeout, this, [this] {
        std::erase_if(m_flashes, [](const auto& entry) {
            return entry.second.elapsed() >= theme::kBellFlashMs;
        });

        if (m_flashes.empty()) {
            m_animationTimer->stop();
        }

        update();
    });

    connect(m_indicator, &QVariantAnimation::valueChanged, this, [this] {
        update();
    });

    // State animations: repaint only the slots that move.
    m_stateTimer->setInterval(kFrameMs);
    m_stateClock.start();

    connect(m_stateTimer, &QTimer::timeout, this, [this] {
        for (int i = 0; i < visibleCount(); ++i) {
            const protocol::PaneId pane = rowUrgentPane(tabAt(i));
            const protocol::AgentState state = pane != 0 ? m_panes.at(pane).agentState : protocol::AgentState::None;

            if (state == protocol::AgentState::Working || state == protocol::AgentState::NeedsInput) {
                update(stateRect(rowRectAt(i)));
            }
        }
    });

    connect(m_indicatorHold, &QTimer::timeout, this, [this] {
        if (!m_hoveringList && !m_indicatorGrab) {
            m_indicator->stop();
            m_indicator->setStartValue(m_indicator->currentValue());
            m_indicator->setEndValue(0.0);
            m_indicator->start();
        }
    });

    // The inline editor: a flat field over the title.
    m_editor->hide();
    m_editor->setFrame(false);
    m_editor->setFont(theme::uiFont(theme::kUiTextPx));
    m_editor->installEventFilter(this);

    m_editor->setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 4px; padding: 0 4px; "
                                           "selection-background-color: %4; }")
                                .arg(
                                    theme::color(theme::kBgCard).name(),
                                    theme::color(theme::kText).name(),
                                    theme::color(theme::kAccent).name(),
                                    theme::color(theme::kSelection).name(QColor::HexArgb)
                                ));

    connect(m_editor, &QLineEdit::returnPressed, this, [this] {
        finishRename(true);
    });
}

TabList::~TabList() = default;

void TabList::setSessionLayout(const protocol::Layout& layout)
{
    const protocol::TabId previousActive = m_layout.activeTab;

    // A tab gone to from the filtered list keeps its row while it stays
    // active, even when being opened stops it matching (a ">done" agent is
    // acknowledged, a bell cleared). Checked against the rows shown before
    // this layout: a tab the filter was hiding stays hidden.
    //
    // Going to another tab by any means (a new tab, a key, the daemon) also
    // moves where Shift+click ranges start back to the active tab; selection
    // clicks never change it, so a range being built keeps its anchor.
    if (layout.activeTab != previousActive) {
        m_kept = indexOf(layout.activeTab) >= 0 ? layout.activeTab : 0;
        m_anchor = 0;
    }

    m_layout = layout;

    // Where each group was last used; groups that are gone are forgotten.
    std::erase_if(m_lastInGroup, [this](const auto& entry) {
        return std::ranges::find(m_layout.tabs, entry.first, &protocol::TabLayout::id) == m_layout.tabs.end();
    });

    if (const auto active = std::ranges::find(m_layout.tabs, m_layout.activeTab, &protocol::TabLayout::id); active != m_layout.tabs.end()) {
        m_lastInGroup[protocol::groupOf(*active)] = active->id;
    }

    applyFilter();

    // Closed tabs leave the selection and sticky bells; activating a tab
    // clears its sticky bell.
    std::erase_if(m_selected, [this](protocol::TabId tab) {
        return std::ranges::find(m_layout.tabs, tab, &protocol::TabLayout::id) == m_layout.tabs.end();
    });

    std::erase_if(m_bells, [this](protocol::TabId tab) {
        return std::ranges::find(m_layout.tabs, tab, &protocol::TabLayout::id) == m_layout.tabs.end();
    });

    // So do subtabs whose group folded: what is selected is always in sight.
    std::erase_if(m_selected, [this](protocol::TabId tab) {
        return indexOf(tab) < 0;
    });

    // A ">bell" filter no longer matches the tab whose bell this clears (it
    // stays listed while active only if it was showing: m_kept).
    if (m_bells.erase(m_layout.activeTab) > 0 && !m_filter.isEmpty()) {
        applyFilter();
    }

    // Nothing left to act on: typing goes back to the terminal (queued, as
    // this runs inside MainWindow's layout update).
    if (hasFocus() && m_selected.size() < 2) {
        QTimer::singleShot(0, this, [this] {
            if (hasFocus()) {
                Q_EMIT activateRequested(m_layout.activeTab);
            }
        });
    }

    // The tab being renamed went away.
    if (m_renaming != 0 && indexOf(m_renaming) < 0) {
        finishRename(false);
    }

    if (m_pressedTab && indexOf(*m_pressedTab) < 0) {
        m_pressedTab.reset();
        endDrag();
    }

    clampScroll();

    if (layout.activeTab != previousActive) {
        ensureVisible(rowOf(layout.activeTab));
    }

    if (m_renaming != 0) {
        m_editor->setGeometry(titleRect(m_renaming));
    }

    updateAnimation();
    update();
}

void TabList::setPaneInfo(const std::map<protocol::PaneId, PaneInfo>& panes)
{
    m_panes = panes;

    // Titles, directories and agent states are what the filter matches.
    if (!m_filter.isEmpty()) {
        applyFilter();
    }

    updateAnimation();
    update();
}

void TabList::settingsChanged()
{
    const bool automatic = theme::settings().tabAutoCollapse;

    // Everything else the rows show is read as they are painted.
    if (automatic == m_autoCollapse) {
        update();
        return;
    }

    m_autoCollapse = automatic;
    applyFilter();

    // Subtabs whose group folded leave the selection, like in a new layout.
    std::erase_if(m_selected, [this](protocol::TabId tab) {
        return indexOf(tab) < 0;
    });

    if (m_renaming != 0 && indexOf(m_renaming) < 0) {
        finishRename(false);
    }

    ensureVisible(rowOf(m_filter.isEmpty() ? m_layout.activeTab : m_highlighted));
    update();
}

void TabList::setFilter(const QString& text)
{
    if (text == m_filter) {
        return;
    }

    m_filter = text;
    m_selected.clear();
    m_anchor = 0;
    m_kept = 0;

    // A drag can't drop into a filtered list; a rename of a tab that gets
    // hidden is committed.
    if (m_dragging) {
        m_pressedTab.reset();
        endDrag();
    }

    applyFilter();

    if (m_renaming != 0 && indexOf(m_renaming) < 0) {
        finishRename(true);
    }

    // Each new filter starts on its first match, the one Enter goes to.
    m_highlighted = m_filter.isEmpty() || m_visible.empty() ? 0 : tabAt(0).id;

    m_scroll = 0;
    ensureVisible(rowOf(m_filter.isEmpty() ? m_layout.activeTab : m_highlighted));
    reportScrollEnds();
    update();
}

void TabList::applyFilter()
{
    m_matching.clear();
    QStringList words = m_filter.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    std::optional<FilterMode> mode;
    bool unknownMode = false;

    // A leading ">mode" word narrows by pane state; a bare ">" (the mode not
    // typed yet) narrows nothing, and an unknown mode matches no tab.
    if (!words.isEmpty() && words.constFirst().startsWith(QLatin1Char('>'))) {
        const QString name = words.takeFirst().mid(1);
        mode = name.isEmpty() ? std::nullopt : filterModeFor(name);
        unknownMode = !name.isEmpty() && !mode;
    }

    for (std::size_t i = 0; i < m_layout.tabs.size() && !unknownMode; ++i) {
        const protocol::TabLayout& tab = m_layout.tabs.at(i);

        // The active tab that was showing stays, whatever it matches now.
        if (tab.id == m_kept && tab.id == m_layout.activeTab) {
            m_matching.push_back(tab.id);
            continue;
        }

        if (mode) {
            bool keeps = false;

            if (*mode == FilterMode::Bell) {
                keeps = m_bells.contains(tab.id);
            } else if (*mode == FilterMode::Groups) {
                keeps = inGroup(tab, m_layout.tabs);
            } else {
                keeps = tabMatchesMode(tab, m_panes, *mode);
            }

            if (!keeps) {
                continue;
            }
        }

        if (words.isEmpty() || matchesFilter(tab, words)) {
            m_matching.push_back(tab.id);
        }
    }

    buildRows();

    // An active tab that shows is kept from here on: it doesn't drop out of
    // the list under the user, only once another tab is active or the
    // filter changes.
    m_kept = indexOf(m_layout.activeTab) >= 0 ? m_layout.activeTab : 0;

    clampScroll();

    if (m_hovered != 0 && indexOf(m_hovered) < 0) {
        setHovered(0);
    }

    // A highlighted tab that closed or stopped matching hands over to the
    // first match (no highlight without a filter).
    if (m_highlighted != 0 && indexOf(m_highlighted) < 0) {
        m_highlighted = m_filter.isEmpty() || m_visible.empty() ? 0 : tabAt(0).id;
    }

    Q_EMIT visibleTabsChanged();
}

void TabList::buildRows()
{
    m_visible.clear();
    const auto active = std::ranges::find(m_layout.tabs, m_layout.activeTab, &protocol::TabLayout::id);
    m_activeGroup = active == m_layout.tabs.end() ? 0 : protocol::groupOf(*active);

    // Whether the group being walked is collapsed (its tab comes first).
    bool folded = false;

    for (std::size_t i = 0; i < m_layout.tabs.size(); ++i) {
        const protocol::TabLayout& tab = m_layout.tabs.at(i);

        // A filter lists what it keeps, subtabs of any group included.
        if (!m_filter.isEmpty()) {
            if (std::ranges::contains(m_matching, tab.id)) {
                m_visible.push_back(i);
            }

            continue;
        }

        if (tab.parent == 0) {
            folded = groupFolded(tab);
        }

        if (tab.parent == 0 || !folded) {
            m_visible.push_back(i);
        }
    }
}

bool TabList::groupFolded(const protocol::TabLayout& head) const
{
    // A filter's rows are single tabs.
    if (!m_filter.isEmpty()) {
        return false;
    }

    if (m_foldAll) {
        return true;
    }

    return theme::settings().tabAutoCollapse ? head.id != m_activeGroup : head.collapsed;
}

int TabList::rowOf(protocol::TabId tab) const
{
    const auto found = std::ranges::find(m_layout.tabs, tab, &protocol::TabLayout::id);
    const int own = indexOf(tab);

    // A filter hides single tabs: the group's row doesn't stand for them.
    if (own >= 0 || found == m_layout.tabs.end() || !m_filter.isEmpty()) {
        return own;
    }

    return indexOf(protocol::groupOf(*found));
}

int TabList::foldedSubtabs(const protocol::TabLayout& tab) const
{
    // Subtabs are single tabs; so are the tabs of a group that isn't collapsed.
    if (tab.parent != 0 || !groupFolded(tab)) {
        return 0;
    }

    return static_cast<int>(std::ranges::count(m_layout.tabs, tab.id, &protocol::TabLayout::parent));
}

protocol::PaneId TabList::rowUrgentPane(const protocol::TabLayout& tab) const
{
    protocol::PaneId best = mostUrgentPane(tab, m_panes);

    if (foldedSubtabs(tab) == 0) {
        return best;
    }

    for (const protocol::TabLayout& other : m_layout.tabs) {
        const protocol::PaneId pane = other.parent == tab.id ? mostUrgentPane(other, m_panes) : 0;

        if (pane != 0 && (best == 0 || protocol::urgency(m_panes.at(pane).agentState) > protocol::urgency(m_panes.at(best).agentState))) {
            best = pane;
        }
    }

    return best;
}

protocol::PaneId TabList::peekPane(protocol::TabId row) const
{
    const int index = indexOf(row);

    if (index < 0) {
        return 0;
    }

    // What the row's ring or dot is about, so the card shows what it means.
    const protocol::TabLayout& tab = tabAt(index);
    protocol::PaneId pane = rowUrgentPane(tab);

    if (pane == 0) {
        const protocol::TabId target = foldedSubtabs(tab) > 0 ? foldedRowTarget(tab) : tab.id;
        const auto found = std::ranges::find(m_layout.tabs, target, &protocol::TabLayout::id);

        if (found == m_layout.tabs.end()) {
            return 0;
        }

        if (found->focusedPane != 0 && protocol::containsPane(found->root, found->focusedPane)) {
            pane = found->focusedPane;
        } else if (const std::vector<protocol::PaneId> panes = protocol::panesInOrder(found->root); !panes.empty()) {
            pane = panes.front();
        }
    }

    // The tab you are on needs no peek.
    const auto owner = std::ranges::find_if(m_layout.tabs, [pane](const protocol::TabLayout& other) {
        return protocol::containsPane(other.root, pane);
    });

    return pane != 0 && owner != m_layout.tabs.end() && owner->id != m_layout.activeTab ? pane : 0;
}

bool TabList::rowHasBell(const protocol::TabLayout& tab) const
{
    if (m_bells.contains(tab.id)) {
        return true;
    }

    return foldedSubtabs(tab) > 0 && std::ranges::any_of(m_layout.tabs, [this, &tab](const protocol::TabLayout& other) {
        return other.parent == tab.id && m_bells.contains(other.id);
    });
}

protocol::TabId TabList::foldedRowTarget(const protocol::TabLayout& tab) const
{
    const protocol::PaneId urgent = rowUrgentPane(tab);
    const protocol::AgentState state = urgent != 0 ? m_panes.at(urgent).agentState : protocol::AgentState::None;
    const bool asking = state == protocol::AgentState::NeedsInput || state == protocol::AgentState::Done;

    // What the row is showing is what the click is for.
    for (const protocol::TabLayout& other : m_layout.tabs) {
        if (asking && protocol::groupOf(other) == tab.id && protocol::containsPane(other.root, urgent)) {
            return other.id;
        }
    }

    for (const protocol::TabLayout& other : m_layout.tabs) {
        if (!asking && protocol::groupOf(other) == tab.id && m_bells.contains(other.id)) {
            return other.id;
        }
    }

    return groupTarget(tab.id);
}

std::vector<protocol::TabId> TabList::withFolded(const std::vector<protocol::TabId>& tabs) const
{
    std::vector<protocol::TabId> out;
    bool folded = false;

    for (const protocol::TabLayout& tab : m_layout.tabs) {
        if (tab.parent == 0) {
            folded = groupFolded(tab);
        }

        if (std::ranges::contains(tabs, tab.id) || (tab.parent != 0 && folded && std::ranges::contains(tabs, tab.parent))) {
            out.push_back(tab.id);
        }
    }

    return out;
}

protocol::TabId TabList::groupTarget(protocol::TabId head) const
{
    const auto last = m_lastInGroup.find(head);

    if (last == m_lastInGroup.end()) {
        return head;
    }

    // The tab may have closed or left the group since.
    const auto tab = std::ranges::find(m_layout.tabs, last->second, &protocol::TabLayout::id);
    return tab != m_layout.tabs.end() && protocol::groupOf(*tab) == head ? tab->id : head;
}

protocol::TabId TabList::rowStepTarget(int step) const
{
    const int count = visibleCount();
    int from = rowOf(m_layout.activeTab);

    if (count == 0 || step == 0) {
        return 0;
    }

    // An active tab without a row: Next lands on the first, Previous on the last.
    if (from < 0) {
        from = step > 0 ? -1 : count;
    }

    const int index = (((from + step) % count) + count) % count;

    if (index == from) {
        return 0;
    }

    const protocol::TabLayout& tab = tabAt(index);
    return foldedSubtabs(tab) > 0 ? groupTarget(tab.id) : tab.id;
}

bool TabList::matchesFilter(const protocol::TabLayout& tab, const QStringList& words) const
{
    // Everything the row shows or hints at: the name, and every pane's
    // title and directory (home as ~ too, so "~/code" matches).
    QStringList fields{tab.name.isEmpty() ? QStringLiteral("Terminal") : tab.name};

    for (const protocol::PaneId pane : protocol::panesInOrder(tab.root)) {
        if (const auto found = m_panes.find(pane); found != m_panes.end()) {
            fields.append(found->second.title);
            fields.append(found->second.cwd);
            fields.append(config::shortenHome(found->second.cwd));
        }
    }

    const QString haystack = fields.join(QLatin1Char('\n'));

    return std::ranges::all_of(words, [&haystack](const QString& word) {
        return haystack.contains(word, Qt::CaseInsensitive);
    });
}

// A tab was picked from the filtered list: asks for the filter field to be
// cleared, unless tabs.sticky-filter keeps the filter.
void TabList::resetFilterAfterPick()
{
    if (!m_filter.isEmpty() && !theme::settings().stickyFilter) {
        Q_EMIT filterResetRequested();
    }
}

void TabList::finishFilter(bool pickFirst)
{
    protocol::TabId target = m_layout.activeTab;

    if (pickFirst && indexOf(m_highlighted) >= 0) {
        target = m_highlighted;
    } else if (pickFirst && !m_visible.empty()) {
        target = tabAt(0).id;
    }

    // A collapsed group's row leads where a click on it does.
    if (const int row = indexOf(target); pickFirst && row >= 0 && foldedSubtabs(tabAt(row)) > 0) {
        target = foldedRowTarget(tabAt(row));
    }

    clearHighlight();
    resetFilterAfterPick();

    if (target != 0) {
        Q_EMIT activateRequested(target);
    }
}

void TabList::moveHighlight(int delta)
{
    const int count = visibleCount();

    if (count == 0 || delta == 0) {
        return;
    }

    // From the highlight, else from the active tab; with neither in the
    // list, Down lands on the first row and Up on the last.
    int from = m_highlighted != 0 ? indexOf(m_highlighted) : rowOf(m_layout.activeTab);

    if (from < 0) {
        from = delta > 0 ? -1 : count;
    }

    const int index = (((from + delta) % count) + count) % count;
    m_highlighted = tabAt(index).id;
    ensureVisible(index);
    update();
}

void TabList::clearHighlight()
{
    if (m_highlighted != 0) {
        m_highlighted = 0;
        update();
    }
}

std::vector<protocol::TabId> TabList::visibleTabs() const
{
    return m_matching;
}

std::vector<protocol::TabId> TabList::selectedTabs() const
{
    std::vector<protocol::TabId> tabs;

    for (const protocol::TabLayout& tab : m_layout.tabs) {
        if (m_selected.contains(tab.id)) {
            tabs.push_back(tab.id);
        }
    }

    return tabs;
}

void TabList::clearSelection()
{
    if (!m_selected.empty()) {
        m_selected.clear();
        update();
    }
}

void TabList::selectRange(protocol::TabId tab)
{
    // The anchor if it is still shown, else the active tab, else just `tab`.
    int from = indexOf(m_anchor);

    if (from < 0) {
        from = rowOf(m_layout.activeTab);
    }

    const int to = indexOf(tab);

    if (to < 0) {
        return;
    }

    if (from < 0) {
        from = to;
    }

    if (m_anchor == 0 || indexOf(m_anchor) < 0) {
        m_anchor = tabAt(from).id;
    }

    m_selected.clear();

    for (int i = std::min(from, to); i <= std::max(from, to); ++i) {
        m_selected.insert(tabAt(i).id);
    }

    update();
}

void TabList::toggleSelected(protocol::TabId tab)
{
    if (m_selected.empty() && m_layout.activeTab != tab && indexOf(m_layout.activeTab) >= 0) {
        m_selected.insert(m_layout.activeTab);
    }

    if (!m_selected.erase(tab)) {
        m_selected.insert(tab);
    }

    m_anchor = tab;
    update();
}

void TabList::focusForSelection()
{
    if (m_selected.size() > 1) {
        setFocus(Qt::MouseFocusReason);
    }
}

void TabList::keyPressEvent(QKeyEvent* event)
{
    // Only reached while a selection holds the focus (focusForSelection);
    // other keys (bindings) go on to the window.
    if (event->modifiers() == Qt::NoModifier && event->key() == Qt::Key_Delete && m_selected.size() > 1) {
        Q_EMIT closeSelectedRequested(withFolded(selectedTabs()));
        return;
    }

    if (event->modifiers() == Qt::NoModifier && event->key() == Qt::Key_Escape && !m_selected.empty()) {
        clearSelection();
        Q_EMIT activateRequested(m_layout.activeTab);
        return;
    }

    QWidget::keyPressEvent(event);
}

bool TabList::inMultiSelection(protocol::TabId tab) const
{
    return m_selected.size() > 1 && m_selected.contains(tab);
}

std::vector<protocol::TabId> TabList::targetsOf(protocol::TabId tab) const
{
    return inMultiSelection(tab) ? selectedTabs() : std::vector<protocol::TabId>{tab};
}

void TabList::requestClose(protocol::TabId tab)
{
    // A selection closes with the subtabs folded into its rows; a single
    // tab with subtabs is for the window to ask about (group or tab).
    if (inMultiSelection(tab)) {
        Q_EMIT closeSelectedRequested(withFolded(selectedTabs()));
    } else {
        Q_EMIT closeRequested(tab);
    }
}

bool TabList::isAnimating() const
{
    return m_stateTimer->isActive();
}

void TabList::freezeAnimations(qint64 ms)
{
    m_frozenMs = ms;
    updateAnimation();
    update();
}

qint64 TabList::animationMs() const
{
    return m_frozenMs.value_or(m_stateClock.elapsed());
}

void TabList::updateAnimation()
{
    const bool moving = std::ranges::any_of(m_layout.tabs, [this](const protocol::TabLayout& tab) {
        const protocol::PaneId pane = mostUrgentPane(tab, m_panes);
        const protocol::AgentState state = pane != 0 ? m_panes.at(pane).agentState : protocol::AgentState::None;
        return state == protocol::AgentState::Working || state == protocol::AgentState::NeedsInput;
    });

    // Hidden: the sidebar or window is hidden, or the compositor reports the
    // window as not exposed (minimized, on another workspace, suspended).
    const QWindow* handle = window()->windowHandle();
    const bool visible = isVisible() && handle != nullptr && handle->isExposed();

    if (moving && visible && !m_frozenMs) {
        if (!m_stateTimer->isActive()) {
            m_stateTimer->start();
        }
    } else {
        m_stateTimer->stop();
    }
}

QRect TabList::stateRect(const QRect& row)
{
    // With icons on, the state is the ring around the icon.
    if (theme::settings().tabIcons) {
        const int ring = static_cast<int>(std::ceil(kRingGap + kRingStroke)) + 1;
        return badgeRect(row).toAlignedRect().adjusted(-ring, -ring, ring, ring);
    }

    return {row.left() + 4, row.top(), kStateSlot, row.height()};
}

QRectF TabList::badgeRect(const QRectF& row)
{
    return {row.left() + kBadgeLeft, row.center().y() - (kBadgeSize / 2.0), kBadgeSize, kBadgeSize};
}

void TabList::paintStateRing(QPainter& painter, const QRectF& badge, protocol::AgentState state, bool bell) const
{
    const auto t = static_cast<qreal>(animationMs());
    const qreal inset = kRingGap + (kRingStroke / 2);
    const QRectF ring = badge.adjusted(-inset, -inset, inset, inset);
    const qreal radius = theme::kRadiusButton + inset;
    QPainterPath path;
    path.addRoundedRect(ring, radius, radius);
    painter.setBrush(Qt::NoBrush);

    switch (state) {
    case protocol::AgentState::Working: {
        // A faint track with an arc running clockwise along it: a dash one
        // kRingArc of the perimeter long, its offset moving with time (dash
        // lengths are in stroke widths).
        QColor track = theme::color(theme::kAccent);
        track.setAlphaF(kRingTrackAlpha);
        painter.setPen(QPen(track, kRingStroke));
        painter.drawPath(path);
        const qreal length = path.length() / kRingStroke;
        const qreal turn = std::fmod(t, kRingLapMs) / kRingLapMs;
        QPen arc(theme::color(theme::kAccent), kRingStroke, Qt::CustomDashLine, Qt::RoundCap);
        arc.setDashPattern({length * kRingArc, length * (1 - kRingArc)});
        arc.setDashOffset(-turn * length);
        painter.setPen(arc);
        painter.drawPath(path);
        break;
    }
    case protocol::AgentState::NeedsInput: {
        // The ring breathes: its alpha eases between kRingPulseMin and 1.
        const qreal phase = std::fmod(t, theme::kAttentionPulseMs) / theme::kAttentionPulseMs;
        const qreal wave = 0.5 - (0.5 * std::cos(phase * 2 * std::numbers::pi));
        QColor color = theme::color(theme::kStateAttention);
        color.setAlphaF(static_cast<float>(kRingPulseMin + ((1 - kRingPulseMin) * wave)));
        painter.setPen(QPen(color, kRingStroke));
        painter.drawPath(path);
        break;
    }
    case protocol::AgentState::Done:
        painter.setPen(QPen(theme::color(theme::kStateDone), kRingStroke));
        painter.drawPath(path);
        break;
    case protocol::AgentState::None:
    case protocol::AgentState::Idle:
        // A sticky bell: a still ring in the attention color.
        if (bell) {
            painter.setPen(QPen(theme::color(theme::kStateAttention), kRingStroke));
            painter.drawPath(path);
        }

        break;
    }

    painter.setPen(Qt::NoPen);
}

void TabList::paintAgentState(QPainter& painter, QPointF center, protocol::AgentState state) const
{
    const auto t = static_cast<qreal>(animationMs());

    switch (state) {
    case protocol::AgentState::Working: {
        // A faint track with a rotating 3/4 arc (clockwise).
        const QRectF circle(center.x() - (kSpinnerSize / 2), center.y() - (kSpinnerSize / 2), kSpinnerSize, kSpinnerSize);
        QColor track = theme::color(theme::kAccent);
        track.setAlphaF(0.22F);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(track, kSpinnerStroke));
        painter.drawEllipse(circle);
        const qreal turn = std::fmod(t, theme::kSpinnerTurnMs) / theme::kSpinnerTurnMs;
        painter.setPen(QPen(theme::color(theme::kAccent), kSpinnerStroke, Qt::SolidLine, Qt::RoundCap));
        painter.drawArc(circle, static_cast<int>(-turn * 360 * 16), 270 * 16);
        break;
    }
    case protocol::AgentState::NeedsInput: {
        // A solid dot with a halo that grows and fades, eased so it breathes.
        const qreal phase = std::fmod(t, theme::kAttentionPulseMs) / theme::kAttentionPulseMs;
        const qreal eased = 1 - std::pow(1 - phase, 2);
        QColor halo = theme::color(theme::kStateAttention);
        halo.setAlphaF(static_cast<float>(0.4 * (1 - eased)));
        const qreal radius = kDotRadius + ((kHaloRadius - kDotRadius) * eased);
        painter.setPen(Qt::NoPen);
        painter.setBrush(halo);
        painter.drawEllipse(center, radius, radius);
        painter.setBrush(theme::color(theme::kStateAttention));
        painter.drawEllipse(center, kDotRadius, kDotRadius);
        break;
    }
    case protocol::AgentState::Done: {
        const QRectF box(center.x() - (kCheckSize / 2.0), center.y() - (kCheckSize / 2.0), kCheckSize, kCheckSize);
        paintIcon(painter, box, Icon::Check, kCheckSize, theme::color(theme::kStateDone));
        break;
    }
    case protocol::AgentState::None:
    case protocol::AgentState::Idle:
        break;
    }
}

void TabList::flashBell(protocol::TabId tab)
{
    // A folded subtab flashes the row of its group.
    if (const auto found = std::ranges::find(m_layout.tabs, tab, &protocol::TabLayout::id); found != m_layout.tabs.end() && indexOf(tab) < 0 && found->parent != 0) {
        tab = found->parent;
    }

    m_flashes[tab].start();
    m_animationTimer->start();
    update();
}

void TabList::markBell(protocol::TabId tab)
{
    if (tab == 0 || tab == m_layout.activeTab) {
        return;
    }

    if (m_bells.insert(tab).second) {
        bellsChanged();
    }
}

void TabList::clearBells()
{
    if (!m_bells.empty()) {
        m_bells.clear();
        bellsChanged();
    }
}

void TabList::bellsChanged()
{
    if (!m_filter.isEmpty()) {
        applyFilter();
    }

    update();
}

bool TabList::hasBell(protocol::TabId tab) const
{
    return m_bells.contains(tab);
}

int TabList::indexOf(protocol::TabId tab) const
{
    for (int i = 0; i < visibleCount(); ++i) {
        if (tabAt(i).id == tab) {
            return i;
        }
    }

    return -1;
}

const protocol::TabLayout& TabList::tabAt(int index) const
{
    return m_layout.tabs.at(m_visible.at(static_cast<std::size_t>(index)));
}

int TabList::visibleCount() const
{
    return static_cast<int>(m_visible.size());
}

QRect TabList::rowRectAt(int index) const
{
    const int y = kRowGap + (index * (theme::kTabRowHeight + kRowGap)) - m_scroll;

    // Subtabs are indented (a slot past the rows is the "New tab" one).
    const int indent = index >= 0 && index < visibleCount() && tabAt(index).parent != 0 ? kSubtabIndent : 0;

    return {kListInset + indent, y, width() - (2 * kListInset) - indent, theme::kTabRowHeight};
}

QRect TabList::rowRect(protocol::TabId tab) const
{
    const int index = indexOf(tab);
    return index < 0 ? QRect() : rowRectAt(index);
}

QRect TabList::closeButtonRect(protocol::TabId tab) const
{
    const QRect row = rowRect(tab);

    if (row.isNull()) {
        return {};
    }

    return {row.right() - kCloseSize - 6, row.center().y() - (kCloseSize / 2) + 1, kCloseSize, kCloseSize};
}

int TabList::textOffset()
{
    // After the icon when tabs.icons is on (its ring replaces the state
    // slot), else after the state slot.
    return theme::settings().tabIcons ? kBadgeLeft + kBadgeSize + 10 : kStateSlot + 6;
}

QRect TabList::foldButtonRect(protocol::TabId tab) const
{
    const int index = indexOf(tab);
    return index < 0 ? QRect() : foldRect(tabAt(index), rowRectAt(index));
}

QRect TabList::foldRect(const protocol::TabLayout& tab, const QRect& row) const
{
    const bool byHand = !theme::settings().tabAutoCollapse && m_filter.isEmpty() && !m_foldAll;

    if (row.isNull() || !byHand || tab.parent != 0 || std::ranges::count(m_layout.tabs, tab.id, &protocol::TabLayout::parent) == 0) {
        return {};
    }

    return {row.right() - kCloseSize - 6 - kFoldGap - kFoldSize, row.center().y() - (kFoldSize / 2) + 1, kFoldSize, kFoldSize};
}

bool TabList::onRowButton(protocol::TabId tab, QPoint position) const
{
    return closeButtonRect(tab).contains(position) || foldButtonRect(tab).contains(position);
}

QRect TabList::titleRect(protocol::TabId tab) const
{
    const QRect row = rowRect(tab);
    const QRect fold = foldButtonRect(tab);

    // The editor covers the title line, leaving the row's buttons free.
    const int left = row.left() + textOffset() - 2;
    const int right = fold.isNull() ? row.right() - kCloseSize - 12 : fold.left() - 5;
    return {left, row.top() + 3, right - left + 1, 20};
}

void TabList::paintBadge(QPainter& painter, const protocol::TabLayout& tab, const QRectF& row) const
{
    const auto pane = m_panes.find(tab.focusedPane);
    const bool known = pane != m_panes.end();
    const TabBadge badge = tabBadge(tab, known ? pane->second.cwd : QString(), known ? pane->second.program : QString(), theme::settings().tabSymbols, theme::settings().tabColors);

    // A subtab without a color of its own wears its parent's, so a group
    // reads as one.
    const auto head = std::ranges::find(m_layout.tabs, tab.parent, &protocol::TabLayout::id);
    const bool inherits = tab.parent != 0 && tab.color.isEmpty() && head != m_layout.tabs.end();
    const QColor color = inherits ? groupColor(*head) : theme::tabColor(badge.color);
    const QRectF box = badgeRect(row);
    QColor tint = color;
    tint.setAlphaF(theme::interfaceTheme() == theme::InterfaceTheme::Light ? kBadgeTintLight : kBadgeTintDark);
    painter.setPen(Qt::NoPen);
    painter.setBrush(tint);
    painter.drawRoundedRect(box, theme::kRadiusButton, theme::kRadiusButton);
    painter.setPen(color);
    painter.setFont(badge.symbol ? theme::symbolFont(kBadgeSymbolPx) : theme::uiFont(kBadgeLetterPx, QFont::DemiBold));
    painter.drawText(box, Qt::AlignCenter, badge.text);
}

QColor TabList::groupColor(const protocol::TabLayout& head) const
{
    const auto pane = m_panes.find(head.focusedPane);
    return theme::tabColor(tabBadge(head, pane != m_panes.end() ? pane->second.cwd : QString(), {}, {}, theme::settings().tabColors).color);
}

void TabList::paintGroupRails(QPainter& painter) const
{
    if (!m_filter.isEmpty()) {
        return;
    }

    int row = 0;

    while (row < visibleCount()) {
        const protocol::TabLayout& head = tabAt(row);
        int last = row;

        while (last + 1 < visibleCount() && tabAt(last + 1).parent == head.id) {
            ++last;
        }

        // From under the tab to the last of its subtab rows; a dragged
        // subtab moves among those same rows. Without icons no row shows the
        // group's color, so the line is a plain one.
        if (head.parent == 0 && last > row) {
            QColor color = theme::settings().tabIcons ? groupColor(head) : theme::color(theme::kTextMuted);
            color.setAlphaF(kRailAlpha);
            const qreal x = kListInset + (kSubtabIndent / 2.0);
            painter.setPen(QPen(color, kRailWidth, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(QPointF(x, rowRectAt(row).bottom() + 3), QPointF(x, rowRectAt(last).bottom() - 5));
        }

        row = last + 1;
    }
}

int TabList::indexAt(QPoint position) const
{
    for (int i = 0; i < visibleCount(); ++i) {
        if (rowRectAt(i).contains(position)) {
            return i;
        }
    }

    return -1;
}

TabList::PaneDrop TabList::paneDropAt(QPoint position) const
{
    if (!rect().contains(position)) {
        return {};
    }

    if (const int index = indexAt(position); index >= 0) {
        return {.kind = PaneDrop::Kind::Tab, .tab = tabAt(index).id};
    }

    // Below the last row; the gaps between rows take nothing.
    if (position.y() + m_scroll >= rowsHeight() - kRowGap) {
        return {.kind = PaneDrop::Kind::NewTab};
    }

    return {};
}

void TabList::setPaneDrop(const PaneDrop& drop)
{
    if (drop != m_paneDrop) {
        m_paneDrop = drop;
        update();
    }
}

int TabList::rowsHeight() const
{
    const int count = visibleCount();
    return kRowGap + (count * (theme::kTabRowHeight + kRowGap));
}

int TabList::contentHeight() const
{
    return rowsHeight() + kTailSpace;
}

int TabList::maxScroll() const
{
    return std::max(0, contentHeight() - height());
}

void TabList::clampScroll()
{
    m_scroll = std::clamp(m_scroll, 0, maxScroll());
    reportScrollEnds();
}

void TabList::reportScrollEnds()
{
    const std::pair ends{canScrollUp(), canScrollDown()};

    if (ends != m_reportedEnds) {
        m_reportedEnds = ends;
        Q_EMIT scrollEndsChanged();
    }
}

bool TabList::canScrollUp() const
{
    return m_scroll > 0;
}

bool TabList::canScrollDown() const
{
    return m_scroll < maxScroll();
}

void TabList::scrollToTop()
{
    scrollBy(-m_scroll);
}

void TabList::scrollToBottom()
{
    scrollBy(maxScroll() - m_scroll);
}

void TabList::scrollBy(int delta)
{
    const int scroll = std::clamp(m_scroll + delta, 0, maxScroll());

    if (scroll != m_scroll) {
        m_scroll = scroll;

        if (m_renaming != 0) {
            m_editor->setGeometry(titleRect(m_renaming));
        }

        pokeScrollIndicator();
        reportScrollEnds();
        update();
    }
}

void TabList::ensureVisible(int index)
{
    if (index < 0) {
        return;
    }

    const QRect row = rowRectAt(index);

    // The last row brings the empty tail below it into view too.
    const int below = index == visibleCount() - 1 ? kRowGap + kTailSpace : kRowGap;

    if (row.top() < 0) {
        scrollBy(row.top() - kRowGap);
    } else if (row.bottom() + below >= height()) {
        scrollBy(row.bottom() - height() + 1 + below);
    }
}

void TabList::pokeScrollIndicator()
{
    if (maxScroll() == 0) {
        return;
    }

    m_indicator->stop();
    m_indicator->setStartValue(m_indicator->currentValue().isValid() ? m_indicator->currentValue() : QVariant(0.0));
    m_indicator->setEndValue(1.0);
    m_indicator->setDuration(theme::kFadeMs);
    m_indicator->start();
    m_indicatorHold->start();
}

void TabList::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const int drop = m_dragging ? dropIndex() : -1;
    const int draggedIndex = m_dragging && m_pressedTab ? indexOf(*m_pressedTab) : -1;

    paintGroupRails(painter);

    // While dragging, the other rows close the dragged row's gap and open
    // one at the drop position.
    int slot = 0;

    for (int i = 0; i < visibleCount(); ++i) {
        if (i == draggedIndex) {
            continue;
        }

        if (slot == drop) {
            ++slot;
        }

        const int index = m_dragging ? slot : i;
        paintRow(painter, tabAt(i), rowRectAt(index), false);
        ++slot;
    }

    if (draggedIndex >= 0) {
        QRect row = rowRectAt(draggedIndex);
        row.moveTop(m_dragY - (theme::kTabRowHeight / 2));
        paintRow(painter, tabAt(draggedIndex), row, true);
    }

    if (m_visible.empty() && !m_filter.isEmpty()) {
        painter.setFont(theme::uiFont(theme::kUiSmallPx + 1));
        painter.setPen(theme::color(theme::kTextMuted));
        painter.drawText(QRect(kListInset, kRowGap, width() - (2 * kListInset), theme::kTabRowHeight), Qt::AlignCenter, QStringLiteral("No matching tabs"));
    }

    // A pane dragged over the list: the row that would take it, or the
    // slot of the tab it would become.
    if (m_paneDrop.kind != PaneDrop::Kind::None) {
        const bool newTab = m_paneDrop.kind == PaneDrop::Kind::NewTab;
        const QRectF spot = newTab ? rowRectAt(visibleCount()) : rowRect(m_paneDrop.tab);
        QColor wash = theme::color(theme::kAccent);
        wash.setAlphaF(kSelectedAlpha);
        painter.setBrush(wash);
        painter.setPen(QPen(theme::color(theme::kAccent), 1.5, newTab ? Qt::DashLine : Qt::SolidLine));
        painter.drawRoundedRect(spot.adjusted(0.75, 0.75, -0.75, -0.75), theme::kRadiusButton, theme::kRadiusButton);

        if (newTab) {
            painter.setFont(theme::uiFont(theme::kUiSmallPx + 1, QFont::Medium));
            painter.setPen(theme::color(theme::kText));
            painter.drawText(spot, Qt::AlignCenter, QStringLiteral("New tab"));
        }
    }

    paintScrollIndicator(painter);
}

void TabList::paintRow(QPainter& painter, const protocol::TabLayout& tab, const QRect& row, bool dragged)
{
    if (row.bottom() < 0 || row.top() > height()) {
        return;
    }

    const int folded = foldedSubtabs(tab);

    // A collapsed group's row stands for all its tabs, the active one too.
    const bool active = tab.id == m_layout.activeTab || (folded > 0 && tab.id == m_activeGroup);

    const bool hovered = !m_dragging && m_hovered == tab.id;
    const bool selected = m_selected.contains(tab.id);
    const bool highlighted = m_highlighted == tab.id;
    const bool bell = rowHasBell(tab);
    const QRectF area = row;

    // Background: active fill, else the hover fill fading in.
    QColor fill = theme::color(theme::kBgActive);

    if (!active) {
        const qreal hoverAlpha = hovered ? m_hoverValue : 0.0;
        fill = theme::color(theme::kBgHover);
        fill.setAlphaF(static_cast<float>(highlighted ? 1.0 : hoverAlpha));
    }

    if (dragged) {
        fill = theme::color(theme::kBgActive);
        paintShadow(painter, area, theme::kRadiusButton);
    }

    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(area, theme::kRadiusButton, theme::kRadiusButton);

    // Sticky bell: a subtle warm tint that stays until the tab is opened.
    if (bell) {
        QColor wash = theme::color(theme::kStateAttention);
        wash.setAlphaF(kBellStickyAlpha);
        painter.setBrush(wash);
        painter.drawRoundedRect(area, theme::kRadiusButton, theme::kRadiusButton);
    }

    // Selected: an accent wash and outline over whatever fill it has.
    if (selected) {
        QColor wash = theme::color(theme::kAccent);
        wash.setAlphaF(kSelectedAlpha);
        QColor outline = theme::color(theme::kAccent);
        outline.setAlphaF(kSelectedOutlineAlpha);
        painter.setBrush(wash);
        painter.setPen(QPen(outline, 1));
        painter.drawRoundedRect(area.adjusted(0.5, 0.5, -0.5, -0.5), theme::kRadiusButton, theme::kRadiusButton);
        painter.setPen(Qt::NoPen);
    }

    // Keyboard highlight (the filter field's arrows): an accent outline, so
    // it also shows on the active row.
    if (highlighted) {
        QColor outline = theme::color(theme::kAccent);
        outline.setAlphaF(kHighlightOutlineAlpha);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(outline, 1));
        painter.drawRoundedRect(area.adjusted(0.5, 0.5, -0.5, -0.5), theme::kRadiusButton, theme::kRadiusButton);
        painter.setPen(Qt::NoPen);
    }

    // Bell: an accent wash fading out.
    if (const auto flash = m_flashes.find(tab.id); flash != m_flashes.end()) {
        const qreal t = std::clamp(static_cast<qreal>(flash->second.elapsed()) / theme::kBellFlashMs, 0.0, 1.0);
        QColor wash = theme::color(theme::kAccent);
        wash.setAlphaF(static_cast<float>(kBellAlpha * (1 - t)));
        painter.setBrush(wash);
        painter.drawRoundedRect(area, theme::kRadiusButton, theme::kRadiusButton);
    }

    if (active) {
        const qreal barHeight = area.height() - 16;
        painter.setBrush(theme::color(theme::kAccent));
        painter.drawRoundedRect(QRectF(area.left(), area.top() + 8, kAccentBarWidth, barHeight), 1, 1);
    }

    // Agent state: the most urgent of the tab's panes; else a sticky bell
    // icon. With icons on, both become a ring around the icon.
    if (theme::settings().tabIcons) {
        const protocol::PaneId pane = rowUrgentPane(tab);
        paintBadge(painter, tab, area);
        paintStateRing(painter, badgeRect(area), pane != 0 ? m_panes.at(pane).agentState : protocol::AgentState::None, bell);
    } else if (const protocol::PaneId pane = rowUrgentPane(tab)) {
        paintAgentState(painter, QRectF(stateRect(row)).center(), m_panes.at(pane).agentState);
    } else if (bell) {
        const QPointF center = QRectF(stateRect(row)).center();
        const QRectF box(center.x() - (kBellIconSize / 2.0), center.y() - (kBellIconSize / 2.0), kBellIconSize, kBellIconSize);
        paintIcon(painter, box, Icon::Bell, kBellIconSize, theme::color(theme::kStateAttention));
    }

    // Title line: name, then muted pills: the pane count when the tab is
    // split (unless tabs.pane-count is off), and "+N" for the subtabs a
    // collapsed group's row stands for. The row's buttons (close, and the
    // fold button of a group) show together, and take their room only then.
    const bool showClose = active || hovered || dragged || selected;
    const QRectF fold = showClose ? QRectF(foldRect(tab, row)) : QRectF();
    const qreal textLeft = area.left() + textOffset();
    const qreal buttonsLeft = fold.isNull() ? area.right() - kCloseSize : fold.left() + 6;
    const qreal textRight = showClose ? buttonsLeft - 10 : area.right() - 10;
    const QFont titleFont = theme::uiFont(theme::kUiTextPx, bell ? QFont::Medium : QFont::Normal);
    const QFont smallFont = theme::uiFont(theme::kUiSmallPx);
    const QFontMetricsF titleMetrics(titleFont);
    const QFontMetricsF smallMetrics(smallFont);
    const auto paneCount = protocol::panesInOrder(tab.root).size();
    QStringList pills;

    if (theme::settings().tabPaneCount && paneCount > 1) {
        pills.append(QString::number(paneCount));
    }

    if (folded > 0) {
        pills.append(QStringLiteral("+%1").arg(folded));
    }

    qreal pillsWidth = 0;

    for (const QString& pill : std::as_const(pills)) {
        pillsWidth += smallMetrics.horizontalAdvance(pill) + 10;
    }

    const QString name = tab.name.isEmpty() ? QStringLiteral("Terminal") : tab.name;

    if (tab.id != m_renaming) {
        const QString title = titleMetrics.elidedText(name, Qt::ElideRight, textRight - textLeft - pillsWidth);
        const QRectF titleArea(textLeft, area.top() + 4, textRight - textLeft, 18);
        painter.setFont(titleFont);
        painter.setPen(theme::color(theme::kText));
        painter.drawText(titleArea, Qt::AlignLeft | Qt::AlignVCenter, title);

        qreal pillLeft = textLeft + titleMetrics.horizontalAdvance(title) + 6;

        for (const QString& text : std::as_const(pills)) {
            const QRectF pill(pillLeft, titleArea.center().y() - 7, smallMetrics.horizontalAdvance(text) + 6, 14);
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::color(active ? theme::kBorder : theme::kBgActive));
            painter.drawRoundedRect(pill, 4, 4);
            painter.setFont(smallFont);
            painter.setPen(theme::color(theme::kTextMuted));
            painter.drawText(pill, Qt::AlignCenter, text);
            pillLeft += pill.width() + 4;
        }
    }

    // Directory line: the focused pane's cwd, elided from the left so the
    // last segment stays visible.
    const auto pane = m_panes.find(tab.focusedPane);
    const QString cwd = pane == m_panes.end() ? QString() : displayDirectory(pane->second.cwd);

    if (!cwd.isEmpty()) {
        painter.setFont(smallFont);
        painter.setPen(theme::color(theme::kTextMuted));
        const QRectF cwdArea(textLeft, area.top() + 21, textRight - textLeft, 15);
        painter.drawText(cwdArea, Qt::AlignLeft | Qt::AlignVCenter, smallMetrics.elidedText(cwd, Qt::ElideLeft, cwdArea.width()));
    }

    // The fold button: a chevron pointing down at the subtabs, or right
    // while they are folded away.
    if (!fold.isNull()) {
        const bool foldHovered = hovered && m_hoveringFold;

        if (foldHovered) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::color(theme::kBorder));
            painter.drawRoundedRect(fold, 4, 4);
        }

        paintIcon(painter, fold, folded > 0 ? Icon::ChevronRight : Icon::ChevronDown, 14, theme::color(foldHovered ? theme::kText : theme::kTextMuted));
    }

    if (showClose) {
        QRectF close(area.right() - kCloseSize - 6, area.center().y() - (kCloseSize / 2.0) + 1, kCloseSize, kCloseSize);
        const bool closeHovered = hovered && m_hoveringClose;

        if (closeHovered) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::color(theme::kBorder));
            painter.drawRoundedRect(close, 4, 4);
        }

        paintIcon(painter, close, Icon::X, 14, theme::color(closeHovered ? theme::kText : theme::kTextMuted));
    }
}

std::optional<QRectF> TabList::indicatorThumb() const
{
    if (maxScroll() == 0) {
        return std::nullopt;
    }

    const qreal visible = static_cast<qreal>(height()) / contentHeight();
    const qreal thumbHeight = std::min<qreal>(height(), std::max(kIndicatorMinThumb, height() * visible));
    const qreal top = (height() - thumbHeight) * (static_cast<qreal>(m_scroll) / maxScroll());
    const int thumbWidth = m_hoveringIndicator || m_indicatorGrab ? kIndicatorActiveWidth : kIndicatorWidth;
    return QRectF(width() - thumbWidth - kIndicatorEdgeGap, top, thumbWidth, thumbHeight);
}

bool TabList::overIndicator(QPoint position) const
{
    return maxScroll() > 0 && rect().contains(position) && position.x() >= width() - kIndicatorGrabWidth;
}

void TabList::setHoveringIndicator(bool hovering)
{
    if (hovering != m_hoveringIndicator) {
        m_hoveringIndicator = hovering;
        update();
    }
}

void TabList::beginIndicatorDrag(int y)
{
    const auto thumb = indicatorThumb();

    if (!thumb) {
        return;
    }

    if (y >= thumb->top() && y <= thumb->bottom()) {
        m_indicatorGrab = y - thumb->top();
    } else {
        // On the track: the thumb's middle jumps to the pointer and the drag
        // goes on from there.
        m_indicatorGrab = thumb->height() / 2.0;
        dragIndicator(y);
    }

    pokeScrollIndicator();
    update();
}

void TabList::dragIndicator(int y)
{
    const auto thumb = indicatorThumb();

    if (!thumb || !m_indicatorGrab) {
        return;
    }

    // How far the thumb's top can travel; none when the thumb fills the track.
    const qreal travel = height() - thumb->height();

    if (travel <= 0) {
        return;
    }

    const qreal progress = std::clamp((y - *m_indicatorGrab) / travel, 0.0, 1.0);
    scrollBy(static_cast<int>(std::lround(progress * maxScroll())) - m_scroll);
}

void TabList::endIndicatorDrag(QPoint position)
{
    m_indicatorGrab.reset();
    m_hoveringIndicator = overIndicator(position);

    // Let go outside the list, the indicator fades as after a scroll.
    m_indicatorHold->start();
    update();
}

void TabList::paintScrollIndicator(QPainter& painter)
{
    const qreal opacity = m_indicator->currentValue().toReal();
    const auto thumb = indicatorThumb();

    if (!thumb || opacity <= 0) {
        return;
    }

    const bool active = m_hoveringIndicator || m_indicatorGrab.has_value();
    const qreal radius = thumb->width() / 2.0;
    QColor fill = theme::color(theme::kTextMuted);
    fill.setAlphaF(static_cast<float>((active ? kIndicatorActiveOpacity : kIndicatorOpacity) * opacity));
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(*thumb, radius, radius);
}

void TabList::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    clampScroll();

    if (m_renaming != 0) {
        m_editor->setGeometry(titleRect(m_renaming));
    }
}

void TabList::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);

    // Expose events of the top-level window start and stop the animations.
    if (QWindow* handle = window()->windowHandle(); handle != nullptr && handle != m_watchedWindow) {
        if (m_watchedWindow != nullptr) {
            m_watchedWindow->removeEventFilter(this);
        }

        m_watchedWindow = handle;
        handle->installEventFilter(this);
    }

    updateAnimation();
}

void TabList::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    m_indicatorGrab.reset();
    m_hoveringIndicator = false;
    updateAnimation();
}

bool TabList::event(QEvent* event)
{
    // The state slot's tooltip: what the agent is doing.
    if (event->type() == QEvent::ToolTip) {
        const auto* help = dynamic_cast<QHelpEvent*>(event);
        const int index = help != nullptr ? indexAt(help->pos()) : -1;
        QString text;
        QRect zone;

        if (index >= 0 && stateRect(rowRectAt(index)).contains(help->pos())) {
            const protocol::TabLayout& tab = tabAt(index);
            const protocol::PaneId pane = rowUrgentPane(tab);

            // A peek card showing the agent's pane says what it is doing; the
            // rows it doesn't open for (the active tab's) keep the tooltip.
            const bool onCard = pane != 0 && theme::settings().tabPeek && peekPane(tab.id) == pane;

            if (!onCard) {
                text = pane != 0 ? agentSummary(m_panes.at(pane)) : QString();
                zone = stateRect(rowRectAt(index));

                if (text.isEmpty() && rowHasBell(tab)) {
                    text = QStringLiteral("Bell");
                }
            }
        } else if (index >= 0 && foldRect(tabAt(index), rowRectAt(index)).contains(help->pos())) {
            text = foldedSubtabs(tabAt(index)) > 0 ? QStringLiteral("Expand Group") : QStringLiteral("Collapse Group");
            zone = foldRect(tabAt(index), rowRectAt(index));
        }

        if (text.isEmpty()) {
            QToolTip::hideText();
            event->ignore();
        } else {
            // The agent's message is untrusted: keep it from rendering as rich text.
            QToolTip::showText(help->globalPos(), Qt::convertFromPlainText(text, Qt::WhiteSpaceNormal), this, zone);
        }

        return true;
    }

    return QWidget::event(event);
}

void TabList::setHovered(protocol::TabId tab)
{
    if (tab == m_hovered) {
        return;
    }

    m_hovered = tab;
    m_hoverAnimation->stop();
    m_hoverValue = 0;

    if (tab != 0) {
        m_hoverAnimation->setStartValue(0.0);
        m_hoverAnimation->setEndValue(1.0);
        m_hoverAnimation->start();
    }

    update();
    Q_EMIT hoverChanged(indexOf(tab) >= 0 ? tab : 0);
}

void TabList::enterEvent(QEnterEvent* event)
{
    m_hoveringList = true;
    pokeScrollIndicator();
    QWidget::enterEvent(event);
}

void TabList::leaveEvent(QEvent* event)
{
    m_hoveringList = false;
    m_hoveringClose = false;
    m_hoveringFold = false;
    m_hoveringIndicator = false;
    setHovered(0);
    m_indicatorHold->start();
    QWidget::leaveEvent(event);
}

void TabList::mousePressEvent(QMouseEvent* event)
{
    const QPoint position = event->position().toPoint();

    // While the indicator is dragged the other buttons do nothing: a menu
    // opened now would take the release that ends the drag.
    if (m_indicatorGrab) {
        return;
    }

    // The scroll indicator comes first; it sits right of the rows.
    if (event->button() == Qt::LeftButton && !m_pressedTab && overIndicator(position)) {
        beginIndicatorDrag(position.y());
        return;
    }

    const int index = indexAt(position);

    if (index < 0) {
        return;
    }

    const protocol::TabId tab = tabAt(index).id;
    const Qt::KeyboardModifiers modifiers = event->modifiers();

    // A click goes somewhere (or drags, or opens a menu): no peek until the
    // pointer rests on another row.
    Q_EMIT hoverChanged(0);

    if (event->button() == Qt::LeftButton && !onRowButton(tab, position) && modifiers.testFlag(Qt::ShiftModifier)) {
        selectRange(tab);
        focusForSelection();
    } else if (event->button() == Qt::LeftButton && !onRowButton(tab, position) && modifiers.testFlag(Qt::ControlModifier)) {
        toggleSelected(tab);
        focusForSelection();
    } else if (event->button() == Qt::LeftButton) {
        m_pressedTab = tab;
        m_pressPosition = position;
    } else if (event->button() == Qt::MiddleButton) {
        Q_EMIT quickCloseRequested(tab);
    } else if (event->button() == Qt::RightButton) {
        openContextMenu(tab, event->globalPosition().toPoint());
    }
}

void TabList::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint position = event->position().toPoint();

    // A drag whose release never arrived ends at the first free move.
    if (m_indicatorGrab && !event->buttons().testFlag(Qt::LeftButton)) {
        endIndicatorDrag(position);
    }

    if (m_indicatorGrab) {
        dragIndicator(position.y());
        return;
    }

    // Only a free pointer hovers the indicator, not a row dragged past it.
    setHoveringIndicator(event->buttons() == Qt::NoButton && overIndicator(position));

    if (m_pressedTab && !m_dragging && m_filter.isEmpty() && std::abs(position.y() - m_pressPosition.y()) >= QApplication::startDragDistance()) {
        const int pressed = indexOf(*m_pressedTab);
        m_dragging = true;
        setHovered(0);

        // A tab that isn't a subtab moves with its group, among the others:
        // every group folds, so each row is one of them.
        if (pressed >= 0 && tabAt(pressed).parent == 0) {
            m_foldAll = true;
            buildRows();
            clampScroll();
        }
    }

    if (m_dragging) {
        m_dragY = std::clamp(position.y(), 0, height());
        update();
        return;
    }

    const int index = indexAt(position);
    const protocol::TabId tab = index >= 0 ? tabAt(index).id : 0;
    setHovered(tab);
    const bool overClose = tab != 0 && closeButtonRect(tab).contains(position);
    const bool overFold = tab != 0 && foldButtonRect(tab).contains(position);

    if (overClose != m_hoveringClose || overFold != m_hoveringFold) {
        m_hoveringClose = overClose;
        m_hoveringFold = overFold;
        update();
    }
}

std::pair<int, int> TabList::dragRange() const
{
    const int dragged = m_pressedTab ? indexOf(*m_pressedTab) : -1;

    // Every row (the groups are folded), unless a subtab is dragged.
    if (dragged < 0 || tabAt(dragged).parent == 0) {
        return {0, std::max(0, visibleCount() - 1)};
    }

    int first = dragged;
    int last = dragged;

    while (first > 0 && tabAt(first - 1).parent == tabAt(dragged).parent) {
        --first;
    }

    while (last + 1 < visibleCount() && tabAt(last + 1).parent == tabAt(dragged).parent) {
        ++last;
    }

    return {first, last};
}

int TabList::dropIndex() const
{
    const auto [first, last] = dragRange();
    const int index = (m_dragY + m_scroll - kRowGap) / (theme::kTabRowHeight + kRowGap);
    return std::clamp(index, first, last);
}

void TabList::endDrag()
{
    m_dragging = false;

    if (m_foldAll) {
        m_foldAll = false;
        buildRows();
        clampScroll();
    }

    update();
}

void TabList::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_indicatorGrab) {
        endIndicatorDrag(event->position().toPoint());
        return;
    }

    if (event->button() != Qt::LeftButton || !m_pressedTab) {
        return;
    }

    const protocol::TabId tab = *m_pressedTab;

    // Dragging only starts without a filter, so the rows it can drop among
    // are its siblings, in order.
    const int target = m_dragging ? dropIndex() : 0;
    const int index = target - dragRange().first;
    const bool moved = target != indexOf(tab);
    m_pressedTab.reset();

    if (m_dragging) {
        endDrag();

        if (moved) {
            // Reorder locally right away; the daemon's layout confirms it.
            protocol::moveTabAmongSiblings(m_layout.tabs, tab, static_cast<std::size_t>(index));
            applyFilter();
            Q_EMIT moveRequested(tab, index);
        }

        return;
    }

    if (closeButtonRect(tab).contains(event->position().toPoint())) {
        requestClose(tab);
        return;
    }

    const int row = indexOf(tab);

    // The chevron folds or unfolds the group; the daemon's layout shows it.
    if (row >= 0 && foldButtonRect(tab).contains(event->position().toPoint())) {
        Q_EMIT collapseRequested(tab, foldedSubtabs(tabAt(row)) == 0);
        return;
    }

    // A click on a collapsed group's row goes to the tab that asks for
    // attention, else where the group was left.
    const protocol::TabId opened = row >= 0 && foldedSubtabs(tabAt(row)) > 0 ? foldedRowTarget(tabAt(row)) : tab;

    // A plain click ends selecting, any sticky bell on the tab and (unless
    // tabs.sticky-filter keeps it) filtering.
    clearSelection();
    m_anchor = tab;

    if (m_bells.erase(tab) > 0) {
        update();
    }

    resetFilterAfterPick();
    Q_EMIT activateRequested(opened);
}

void TabList::mouseDoubleClickEvent(QMouseEvent* event)
{
    const QPoint position = event->position().toPoint();
    const int index = indexAt(position);

    // A second press on the scroll indicator is a press, not a new tab.
    if (event->button() == Qt::LeftButton && overIndicator(position)) {
        beginIndicatorDrag(position.y());
        return;
    }

    // Qt delivers a quick second press as this event instead of a press.
    // Only the left button has a double-click meaning here; for the others
    // it is a press like any other, so quick middle clicks each close a tab.
    if (event->button() != Qt::LeftButton) {
        mousePressEvent(event);
        return;
    }

    // The empty space below the last row opens a new tab (the gaps between
    // rows don't count).
    if (index < 0) {
        if (position.y() + m_scroll >= rowsHeight() - kRowGap) {
            Q_EMIT newTabRequested();
        }

        return;
    }

    const protocol::TabId tab = tabAt(index).id;

    // Shift/Ctrl double-clicks are two selection clicks, not a rename.
    if (event->modifiers().testAnyFlags(Qt::ShiftModifier | Qt::ControlModifier)) {
        return;
    }

    // A quick second click on the chevron arrives as a double-click: it
    // toggles again (the layout of the first one is back by now).
    if (foldButtonRect(tab).contains(position)) {
        Q_EMIT collapseRequested(tab, foldedSubtabs(tabAt(index)) == 0);
        return;
    }

    if (!onRowButton(tab, position)) {
        startRename(tab);
    }
}

void TabList::wheelEvent(QWheelEvent* event)
{
    // Pixel deltas from touchpads, else whole notches (120 units each).
    const int delta = event->pixelDelta().isNull() ? event->angleDelta().y() * kWheelStep / 120 : event->pixelDelta().y();
    scrollBy(-delta);
    event->accept();
}

void TabList::startRename(protocol::TabId tab)
{
    const int index = indexOf(tab);

    if (index < 0) {
        return;
    }

    ensureVisible(index);
    const protocol::TabLayout& layout = tabAt(index);
    m_renaming = tab;
    m_editor->setText(layout.name);
    m_editor->selectAll();
    m_editor->setGeometry(titleRect(tab));
    m_editor->show();
    m_editor->setFocus();
    update();
}

void TabList::finishRename(bool commit)
{
    if (m_renaming == 0) {
        return;
    }

    const protocol::TabId tab = m_renaming;
    const QString name = m_editor->text().trimmed();
    m_renaming = 0;
    m_editor->hide();
    update();

    // Unchanged names are not sent; an empty one restores the automatic name.
    const int index = indexOf(tab);

    if (commit && index >= 0) {
        const protocol::TabLayout& layout = tabAt(index);

        if (name != layout.name || (name.isEmpty() && layout.customName)) {
            Q_EMIT renameRequested(tab, name);
        }
    }

    Q_EMIT renameFinished();

    // Typing goes back to the terminal.
    Q_EMIT activateRequested(m_layout.activeTab);
}

bool TabList::eventFilter(QObject* watched, QEvent* event)
{
    // isExposed() already has the new value when the event arrives.
    if (watched == m_watchedWindow && event->type() == QEvent::Expose) {
        updateAnimation();
    }

    if (watched == m_editor) {
        const auto* key = event->type() == QEvent::KeyPress ? dynamic_cast<QKeyEvent*>(event) : nullptr;

        if (key != nullptr && key->key() == Qt::Key_Escape) {
            finishRename(false);
            return true;
        }

        // Clicking elsewhere commits, like Enter.
        if (event->type() == QEvent::FocusOut && m_renaming != 0) {
            finishRename(true);
        }
    }

    return QWidget::eventFilter(watched, event);
}

std::vector<MenuItem> TabList::colorItems(protocol::TabId tab)
{
    const int index = indexOf(tab);
    const QString current = index >= 0 ? tabAt(index).color : QString();
    const std::vector<protocol::TabId> targets = targetsOf(tab);

    const auto setColor = [this, targets](const QString& color) {
        return [this, targets, color] {
            for (const protocol::TabId target : targets) {
                Q_EMIT colorRequested(target, color);
            }
        };
    };

    std::vector<MenuItem> items = {
        MenuItem{
            .label = QStringLiteral("Automatic"),
            .run = setColor(QString()),
            .checked = current.isEmpty(),
        },
        MenuItem::line(),
    };

    for (const QLatin1StringView entry : protocol::kTabColors) {
        const QString color = entry;
        QString label = color;
        label[0] = label[0].toUpper();

        items.push_back(MenuItem{
            .label = label,
            .run = setColor(color),
            .swatch = theme::tabColor(color),
            .checked = current == color,
        });
    }

    return items;
}

std::vector<MenuItem> TabList::backgroundItems(protocol::TabId tab)
{
    const int index = indexOf(tab);
    const QString current = index >= 0 ? tabAt(index).background : QString();
    const std::vector<protocol::TabId> targets = targetsOf(tab);

    const auto item = [this, targets, current](const QString& label, const QString& background) {
        return MenuItem{
            .label = label,
            .run =
                [this, targets, background] {
                    for (const protocol::TabId target : targets) {
                        Q_EMIT backgroundRequested(target, background);
                    }
                },
            .checked = current == background,
        };
    };

    // Default is the background.animation setting, like every other tab.
    std::vector<MenuItem> items = {item(QStringLiteral("Default"), QString()), MenuItem::line()};

    for (const QLatin1StringView entry : config::kBackgroundAnimations) {
        // "off" and "random" come first, then the presets under a line.
        if (entry == config::kBackgroundPresets.front()) {
            items.push_back(MenuItem::line());
        }

        const QString name = entry;
        items.push_back(item(name.left(1).toUpper() + name.mid(1), name));
    }

    return items;
}

void TabList::openContextMenu(protocol::TabId tab, QPoint globalPosition, bool animate)
{
    std::vector<MenuItem> items = {
        MenuItem{
            .label = QStringLiteral("Rename"),
            .run =
                [this, tab] {
                    startRename(tab);
                },
        },
        MenuItem{
            .label = QStringLiteral("Color"),
            .submenu = colorItems(tab),
        },
        MenuItem{
            .label = QStringLiteral("Background"),
            .submenu = backgroundItems(tab),
        },
        MenuItem{
            .label = QStringLiteral("Icon…"),
            .run =
                [this, tab] {
                    // The whole selection when the tab is in one, like Color.
                    const int index = indexOf(tab);
                    const std::vector<protocol::TabId> targets = targetsOf(tab);
                    Q_EMIT iconRequested(targets, index >= 0 ? tabAt(index).icon : QString());
                },
        },
        MenuItem::line(),
        MenuItem{
            .label = QStringLiteral("Split Right"),
            .shortcut = shortcutText(Action::SplitRight),
            .run =
                [this, tab] {
                    Q_EMIT splitRequested(tab, true);
                },
        },
        MenuItem{
            .label = QStringLiteral("Split Down"),
            .shortcut = shortcutText(Action::SplitDown),
            .run =
                [this, tab] {
                    Q_EMIT splitRequested(tab, false);
                },
        },
        MenuItem::line(),
        MenuItem{
            .label = QStringLiteral("New Subtab"),
            .shortcut = shortcutText(Action::NewSubtab),
            .run =
                [this, tab] {
                    Q_EMIT subtabRequested(tab);
                },
        },
    };

    const auto found = std::ranges::find(m_layout.tabs, tab, &protocol::TabLayout::id);
    const bool subtab = found != m_layout.tabs.end() && found->parent != 0;
    const auto head = found != m_layout.tabs.end() ? std::ranges::find(m_layout.tabs, protocol::groupOf(*found), &protocol::TabLayout::id) : found;
    const bool grouped = head != m_layout.tabs.end() && std::ranges::count(m_layout.tabs, head->id, &protocol::TabLayout::parent) > 0;

    // Folding a group by hand (with tabs.auto-collapse the active tab decides).
    if (grouped && !theme::settings().tabAutoCollapse) {
        items.push_back(MenuItem{
            .label = head->collapsed ? QStringLiteral("Expand Group") : QStringLiteral("Collapse Group"),
            .shortcut = shortcutText(Action::ToggleGroup),
            .run =
                [this, tab, collapsed = !head->collapsed] {
                    Q_EMIT collapseRequested(tab, collapsed);
                },
        });
    }

    // A subtab can leave its group or head it; any other tab can go under
    // another one (with its own subtabs, if it has any).
    if (subtab) {
        items.push_back(MenuItem{
            .label = QStringLiteral("Move Out of Group"),
            .run =
                [this, tab] {
                    Q_EMIT parentRequested(tab, 0);
                },
        });

        items.push_back(MenuItem{
            .label = QStringLiteral("Promote to Parent"),
            .run =
                [this, tab] {
                    Q_EMIT promoteRequested(tab);
                },
        });
    } else {
        std::vector<MenuItem> parents;

        for (const protocol::TabLayout& other : m_layout.tabs) {
            if (other.parent != 0 || other.id == tab) {
                continue;
            }

            parents.push_back(MenuItem{
                .label = other.name.isEmpty() ? QStringLiteral("Terminal") : other.name,
                .run =
                    [this, tab, parent = other.id] {
                        Q_EMIT parentRequested(tab, parent);
                    },
            });
        }

        if (!parents.empty()) {
            items.push_back(MenuItem{.label = QStringLiteral("Make Subtab Of"), .submenu = std::move(parents)});
        }
    }

    // What the row's "x" closes: the selection (with the subtabs folded
    // into its rows), or the tab.
    const std::size_t closing = inMultiSelection(tab) ? withFolded(selectedTabs()).size() : 1;
    items.push_back(MenuItem::line());

    // A group's tab alone: its card then asks what to close (the tab, its
    // subtabs or both), so the label gives no count.
    QString closeLabel = closing > 1 ? QStringLiteral("Close %1 Tabs").arg(closing) : QStringLiteral("Close Tab");

    if (closing == 1 && grouped && !subtab) {
        closeLabel = QStringLiteral("Close Tabs");
    }

    items.push_back(MenuItem{
        .label = closeLabel,
        .run =
            [this, tab] {
                requestClose(tab);
            },
        .destructive = true,
    });

    m_menu->setItems(std::move(items));
    m_menu->popup(globalPosition, animate);
}

} // namespace matute::client
