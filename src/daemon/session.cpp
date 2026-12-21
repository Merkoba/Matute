// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/session.h"

#include "common/logging.h"

#include <QDir>
#include <QTimer>

#include <algorithm>
#include <csignal>
#include <ranges>
#include <utility>

namespace matute::daemon {

using protocol::ErrorCode;
using protocol::RpcError;

namespace {

RpcError noSuchPane(protocol::PaneId pane)
{
    return RpcError::make(ErrorCode::NoSuchPane, QStringLiteral("no pane %1").arg(pane));
}

RpcError noSuchTab(protocol::TabId tab)
{
    return RpcError::make(ErrorCode::NoSuchTab, QStringLiteral("no tab %1").arg(tab));
}

} // namespace

Session::Session(QString socketPath, QObject* parent)
    : QObject(parent)
    , m_socketPath(std::move(socketPath))
    , m_metaTimer(new QTimer(this))
{
    m_metaTimer->setSingleShot(true);
    m_metaTimer->setInterval(kMetaIntervalMs);
    connect(m_metaTimer, &QTimer::timeout, this, &Session::flushMeta);
}

Session::~Session() = default;

std::expected<Pane*, RpcError> Session::spawnPane(const QString& workingDirectory, const QString& command, bool hold, const QString& fallbackDirectory)
{
    PaneSpawnOptions options;
    options.id = m_nextId++;
    options.workingDirectory = workingDirectory;
    options.fallbackDirectory = fallbackDirectory;
    options.socketPath = m_socketPath;
    options.shell = m_shell;
    options.command = command;
    options.hold = hold;
    options.scrollbackLines = m_scrollbackLines;
    options.environment = m_environment;
    auto created = Pane::spawn(options);

    if (!created) {
        qCWarning(lcDaemon) << "spawning a shell failed:" << created.error();
        return std::unexpected(RpcError::make(ErrorCode::SpawnFailed, created.error()));
    }

    Pane* pane = created->get();
    const protocol::PaneId id = pane->id();

    if (m_theme) {
        pane->terminal().setTheme(*m_theme);
    }

    pane->terminal().setDefaultCursorStyle(m_cursorStyle);

    connect(pane, &Pane::outputProcessed, this, &Session::paneOutput);
    connect(pane, &Pane::metaChanged, this, &Session::onPaneMetaChanged);
    connect(pane, &Pane::bellRang, this, &Session::paneBell);
    connect(pane, &Pane::desktopNotification, this, &Session::paneNotification);
    connect(pane, &Pane::clipboardWrite, this, &Session::paneClipboard);
    connect(pane, &Pane::renderHoldChanged, this, &Session::paneRenderHold);

    connect(pane, &Pane::exited, this, [this](protocol::PaneId exitedPane) {
        Q_EMIT paneExited(exitedPane);
        removePane(exitedPane);
    });

    m_panes.emplace(id, std::move(*created));
    qCInfo(lcDaemon) << "pane" << id << "started, pid" << pane->pid();
    return pane;
}

std::expected<Session::NewTab, RpcError> Session::createTab(
    std::optional<protocol::PaneId> cwdFromPane,
    const QString& directory,
    const protocol::LayoutTemplate* layout,
    const QString& name,
    const QString& color,
    const QString& icon,
    protocol::TabId parent,
    std::span<const TabSpec> subtabs
)
{
    // A subtab's subtab is its parent's: groups are one level deep.
    if (parent != 0) {
        const Tab* wanted = findTab(parent);

        if (wanted == nullptr) {
            return std::unexpected(noSuchTab(parent));
        }

        parent = protocol::groupOf(*wanted);
    }

    // A directory the client gave (a layout's) wins over any pane's.
    QString cwd = directory;

    if (cwd.isEmpty()) {
        Pane* source = nullptr;

        if (cwdFromPane) {
            source = pane(*cwdFromPane);
        } else if (const Tab* active = findTab(m_activeTab)) {
            source = pane(active->focusedPane);
        }

        if (source != nullptr) {
            cwd = source->currentDirectory();
        }
    }

    const protocol::LayoutTemplate single;
    const QString tabDirectory = cwd.isEmpty() ? QDir::homePath() : cwd;
    const protocol::TabId activeBefore = m_activeTab;
    const auto head = addTab(tabDirectory, layout != nullptr ? *layout : single, name, color, icon, parent);

    if (!head || subtabs.empty()) {
        return head;
    }

    const protocol::TabId group = parent != 0 ? parent : head->tab;
    std::vector<protocol::TabId> opened = {head->tab};

    for (const TabSpec& subtab : subtabs) {
        const auto added = addTab(subtab.cwd.isEmpty() ? tabDirectory : subtab.cwd, subtab.layout ? *subtab.layout : single, subtab.name, subtab.color, subtab.icon, group);

        if (added) {
            opened.push_back(added->tab);
            continue;
        }

        // Half a group is worse than none: close what did open, the
        // subtabs first so none is left heading the group.
        for (const protocol::TabId tab : opened | std::views::reverse) {
            for (const protocol::PaneId pane : panesOfTab(tab)) {
                removePane(pane);
            }
        }

        if (findTab(activeBefore) != nullptr && m_activeTab != activeBefore) {
            m_activeTab = activeBefore;
            Q_EMIT layoutChanged();
        }

        return std::unexpected(added.error());
    }

    // Each subtab became active as it opened.
    m_activeTab = head->tab;
    Q_EMIT layoutChanged();
    return head;
}

std::expected<Session::NewTab, RpcError> Session::addTab(
    const QString& directory,
    const protocol::LayoutTemplate& layout,
    const QString& name,
    const QString& color,
    const QString& icon,
    protocol::TabId parent
)
{
    // The GUI's layout parser rejects more tabs than this.
    if (std::cmp_greater_equal(m_tabs.size(), protocol::kMaxLayoutTabs)) {
        return std::unexpected(RpcError::make(ErrorCode::InvalidRequest, QStringLiteral("too many tabs")));
    }

    std::vector<protocol::PaneId> spawned;
    protocol::PaneId focus = 0;
    auto root = buildTemplate(layout, directory, spawned, focus);

    // Half a layout is worse than none: close what did start.
    if (!root) {
        for (const protocol::PaneId id : spawned) {
            if (const auto it = m_panes.find(id); it != m_panes.end()) {
                std::unique_ptr<Pane> started = std::move(it->second);
                m_panes.erase(it);
                retire(std::move(started));
                Q_EMIT paneRemoved(id);
            }
        }

        return std::unexpected(root.error());
    }

    protocol::normalize(*root);
    Tab tab;
    tab.id = m_nextId++;
    tab.customName = name.trimmed();
    tab.color = protocol::isTabColor(color) ? color : QString();
    tab.icon = protocol::isTabIcon(icon) ? icon : QString();
    tab.root = std::move(*root);
    tab.focusedPane = focus != 0 ? focus : spawned.front();
    const auto head = std::ranges::find(m_tabs, parent, &Tab::id);

    // A subtab goes after its group's last one, and unfolds the group.
    if (parent != 0 && head != m_tabs.end()) {
        tab.parent = parent;
        head->collapsed = false;
        const auto last = protocol::groupRange(m_tabs, static_cast<std::size_t>(head - m_tabs.begin())).second;
        m_tabs.insert(m_tabs.begin() + static_cast<std::ptrdiff_t>(last), tab);
    } else {
        m_tabs.push_back(tab);
    }

    m_activeTab = tab.id;
    Q_EMIT layoutChanged();
    return NewTab{tab.id, tab.focusedPane};
}

std::expected<protocol::LayoutNode, RpcError> Session::buildTemplate(
    const protocol::LayoutTemplate& node,
    const QString& tabDirectory,
    std::vector<protocol::PaneId>& spawned,
    protocol::PaneId& focus
)
{
    if (node.isPane()) {
        // Relative to the tab's directory; one that doesn't exist falls back
        // to it rather than to $HOME. Not checked here: the child tries them
        // in turn, and a stat on a dead network mount (a restored directory)
        // would hang the daemon.
        const QString directory = node.cwd.isEmpty() ? tabDirectory : QDir(tabDirectory).absoluteFilePath(node.cwd);

        // An exec pane runs its command in place of the shell (with nothing
        // to run it is a plain shell); otherwise the command is typed in.
        const bool exec = node.exec && !node.command.trimmed().isEmpty();
        auto created = spawnPane(QDir::cleanPath(directory), exec ? node.command : QString(), node.hold, QDir::cleanPath(tabDirectory));

        if (!created) {
            return std::unexpected(created.error());
        }

        Pane* pane = *created;
        spawned.push_back(pane->id());

        if (!exec && !node.command.isEmpty()) {
            pane->typeCommand(node.command);
        }

        if (node.focus) {
            focus = pane->id();
        }

        return protocol::LayoutNode::leaf(pane->id());
    }

    protocol::LayoutNode split;
    split.id = m_nextId++;
    split.orientation = node.orientation;
    split.ratios = node.ratios;
    split.defaultRatios = node.ratios;

    for (const protocol::LayoutTemplate& child : node.children) {
        auto built = buildTemplate(child, tabDirectory, spawned, focus);

        if (!built) {
            return built;
        }

        split.children.push_back(std::move(*built));
    }

    return split;
}

std::expected<protocol::PaneId, RpcError> Session::splitPane(protocol::PaneId paneId, protocol::Orientation orientation, bool before)
{
    Pane* source = pane(paneId);
    Tab* tab = findTabOfPane(paneId);

    if (source == nullptr || tab == nullptr) {
        return std::unexpected(noSuchPane(paneId));
    }

    // Try the split on a copy first (the ids don't matter): a tree the GUI's
    // layout parser rejects (too deep or too wide) would leave it unable to
    // show the session at all.
    protocol::LayoutNode trial = tab->root;
    protocol::splitPane(trial, paneId, m_nextId, orientation, m_nextId, before);

    if (!protocol::withinLimits(trial)) {
        return std::unexpected(RpcError::make(ErrorCode::InvalidRequest, QStringLiteral("the tab has too many splits")));
    }

    const protocol::TabId tabId = tab->id;
    auto created = spawnPane(source->currentDirectory());

    if (!created) {
        return std::unexpected(created.error());
    }

    // spawnPane() doesn't touch m_tabs, but re-find the tab to keep this obviously safe.
    tab = findTab(tabId);
    const protocol::PaneId newPane = (*created)->id();
    protocol::splitPane(tab->root, paneId, newPane, orientation, m_nextId++, before);
    tab->focusedPane = newPane;
    Q_EMIT layoutChanged();
    return newPane;
}

std::expected<void, RpcError> Session::closePane(protocol::PaneId paneId)
{
    if (pane(paneId) == nullptr) {
        return std::unexpected(noSuchPane(paneId));
    }

    removePane(paneId);
    return {};
}

std::expected<void, RpcError> Session::movePane(protocol::PaneId paneId, protocol::PaneId targetId, PanePlace place)
{
    Tab* source = findTabOfPane(paneId);
    Tab* destination = findTabOfPane(targetId);

    if (pane(paneId) == nullptr || source == nullptr) {
        return std::unexpected(noSuchPane(paneId));
    }

    if (pane(targetId) == nullptr || destination == nullptr) {
        return std::unexpected(noSuchPane(targetId));
    }

    if (paneId == targetId) {
        return {};
    }

    const Tab* active = findTab(m_activeTab);
    const protocol::PaneId watched = active != nullptr ? active->focusedPane : 0;

    if (place == PanePlace::Swap) {
        protocol::swapPanes(source->root, paneId, destination->root, targetId);

        // The target takes over the focus the pane had in the tab it left.
        if (source != destination && source->focusedPane == paneId) {
            source->focusedPane = targetId;
        }

        destination->focusedPane = paneId;
        Q_EMIT layoutChanged();
        acknowledgeMovedFocus(watched);
        return {};
    }

    const bool vertical = place == PanePlace::Up || place == PanePlace::Down;
    const bool before = place == PanePlace::Left || place == PanePlace::Up;
    const protocol::Orientation orientation = vertical ? protocol::Orientation::Vertical : protocol::Orientation::Horizontal;

    // On a copy first, as splitPane does: the move must not grow the tab
    // past what the GUI's layout parser accepts.
    protocol::LayoutNode trial = destination->root;

    if (source == destination) {
        protocol::removePane(trial, paneId);
    }

    protocol::splitPane(trial, targetId, paneId, orientation, m_nextId, before);

    if (!protocol::withinLimits(trial)) {
        return std::unexpected(RpcError::make(ErrorCode::InvalidRequest, QStringLiteral("the tab has too many splits")));
    }

    // Detaching may drop the source tab, which moves the others in m_tabs.
    const protocol::TabId sourceId = source->id;
    const protocol::TabId destinationId = destination->id;
    const bool sourceWasActive = m_activeTab == sourceId;
    detachPane(paneId);
    destination = findTab(destinationId);
    protocol::splitPane(destination->root, targetId, paneId, orientation, m_nextId++, before);
    destination->focusedPane = paneId;

    // The pane was the active tab's last: follow it rather than land on
    // whichever tab was next in the list.
    if (sourceWasActive && findTab(sourceId) == nullptr) {
        m_activeTab = destinationId;
    }

    Q_EMIT layoutChanged();
    acknowledgeMovedFocus(watched);
    return {};
}

std::expected<void, RpcError> Session::movePaneToTab(protocol::PaneId paneId, protocol::TabId tabId)
{
    const Tab* source = findTabOfPane(paneId);
    const Tab* destination = findTab(tabId);

    if (pane(paneId) == nullptr || source == nullptr) {
        return std::unexpected(noSuchPane(paneId));
    }

    if (destination == nullptr) {
        return std::unexpected(noSuchTab(tabId));
    }

    if (source == destination) {
        return {};
    }

    return movePane(paneId, destination->focusedPane, PanePlace::Right);
}

std::expected<protocol::TabId, RpcError> Session::movePaneToNewTab(protocol::PaneId paneId, bool subtab)
{
    const Tab* source = findTabOfPane(paneId);

    if (pane(paneId) == nullptr || source == nullptr) {
        return std::unexpected(noSuchPane(paneId));
    }

    if (source->root.isLeaf()) {
        return source->id;
    }

    // The GUI's layout parser rejects more tabs than this.
    if (std::cmp_greater_equal(m_tabs.size(), protocol::kMaxLayoutTabs)) {
        return std::unexpected(RpcError::make(ErrorCode::InvalidRequest, QStringLiteral("too many tabs")));
    }

    const Tab* active = findTab(m_activeTab);
    const protocol::PaneId watched = active != nullptr ? active->focusedPane : 0;
    const auto position = static_cast<std::size_t>(std::ranges::find(m_tabs, source->id, &Tab::id) - m_tabs.begin());
    const protocol::TabId group = protocol::groupOf(*source);
    const auto head = static_cast<std::size_t>(std::ranges::find(m_tabs, group, &Tab::id) - m_tabs.begin());

    // A subtab right after the pane's tab, else a tab after the whole group
    // (the tab has other panes, so detaching leaves these positions alone).
    const std::size_t place = subtab ? position + 1 : protocol::groupRange(m_tabs, head).second;

    detachPane(paneId);
    Tab tab;
    tab.id = m_nextId++;
    tab.root = protocol::LayoutNode::leaf(paneId);
    tab.focusedPane = paneId;
    tab.parent = subtab ? group : 0;
    m_tabs.insert(m_tabs.begin() + static_cast<std::ptrdiff_t>(place), tab);

    // The group unfolds for its new subtab.
    if (Tab* headTab = subtab ? findTab(group) : nullptr) {
        headTab->collapsed = false;
    }

    m_activeTab = tab.id;
    Q_EMIT layoutChanged();
    acknowledgeMovedFocus(watched);
    return tab.id;
}

std::expected<void, RpcError> Session::closeTab(protocol::TabId tabId)
{
    const Tab* tab = findTab(tabId);

    if (tab == nullptr) {
        return std::unexpected(noSuchTab(tabId));
    }

    for (const protocol::PaneId paneId : protocol::panesInOrder(tab->root)) {
        removePane(paneId);
    }

    return {};
}

std::expected<void, RpcError> Session::renameTab(protocol::TabId tabId, const QString& name)
{
    Tab* tab = findTab(tabId);

    if (tab == nullptr) {
        return std::unexpected(noSuchTab(tabId));
    }

    tab->customName = name.trimmed();
    Q_EMIT layoutChanged();
    return {};
}

std::expected<void, RpcError> Session::setTabColor(protocol::TabId tabId, const QString& color)
{
    Tab* tab = findTab(tabId);

    if (tab == nullptr) {
        return std::unexpected(noSuchTab(tabId));
    }

    if (!color.isEmpty() && !protocol::isTabColor(color)) {
        return std::unexpected(RpcError::make(ErrorCode::InvalidParams, QStringLiteral("unknown tab color \"%1\"").arg(color)));
    }

    if (tab->color != color) {
        tab->color = color;
        Q_EMIT layoutChanged();
    }

    return {};
}

std::expected<void, RpcError> Session::setTabIcon(protocol::TabId tabId, const QString& icon)
{
    Tab* tab = findTab(tabId);

    if (tab == nullptr) {
        return std::unexpected(noSuchTab(tabId));
    }

    if (!icon.isEmpty() && !protocol::isTabIcon(icon)) {
        return std::unexpected(RpcError::make(ErrorCode::InvalidParams, QStringLiteral("a tab icon is one character")));
    }

    if (tab->icon != icon) {
        tab->icon = icon;
        Q_EMIT layoutChanged();
    }

    return {};
}

std::expected<void, RpcError> Session::setTabBackground(protocol::TabId tabId, const QString& background)
{
    Tab* tab = findTab(tabId);

    if (tab == nullptr) {
        return std::unexpected(noSuchTab(tabId));
    }

    if (!background.isEmpty() && !protocol::isTabBackground(background)) {
        return std::unexpected(RpcError::make(ErrorCode::InvalidParams, QStringLiteral("a tab background is a short name")));
    }

    if (tab->background != background) {
        tab->background = background;
        Q_EMIT layoutChanged();
    }

    return {};
}

std::expected<void, RpcError> Session::moveTab(protocol::TabId tabId, std::size_t index)
{
    const auto it = std::ranges::find(m_tabs, tabId, &Tab::id);

    if (it == m_tabs.end()) {
        return std::unexpected(noSuchTab(tabId));
    }

    protocol::moveTabAmongSiblings(m_tabs, tabId, index);
    Q_EMIT layoutChanged();
    return {};
}

std::expected<void, RpcError> Session::setTabParent(protocol::TabId tabId, protocol::TabId parentId)
{
    const Tab* tab = findTab(tabId);

    if (tab == nullptr) {
        return std::unexpected(noSuchTab(tabId));
    }

    protocol::TabId group = 0;

    if (parentId != 0) {
        const Tab* parent = findTab(parentId);

        if (parent == nullptr) {
            return std::unexpected(noSuchTab(parentId));
        }

        group = protocol::groupOf(*parent);
    }

    // Already there, or a tab asked to go under itself or its own subtab.
    if (tab->parent == group || tabId == group) {
        return {};
    }

    // The tab, with its subtabs when it heads a group.
    const auto position = static_cast<std::size_t>(std::ranges::find(m_tabs, tabId, &Tab::id) - m_tabs.begin());
    const std::size_t end = tab->parent == 0 ? protocol::groupRange(m_tabs, position).second : position + 1;
    const protocol::TabId left = tab->parent;
    const auto first = m_tabs.begin() + static_cast<std::ptrdiff_t>(position);
    const auto last = m_tabs.begin() + static_cast<std::ptrdiff_t>(end);
    std::vector<Tab> moved(std::make_move_iterator(first), std::make_move_iterator(last));
    m_tabs.erase(first, last);

    // Folding belongs to the tab heading a group, which unfolds for the
    // tabs joining it.
    for (Tab& entry : moved) {
        entry.parent = group;
        entry.collapsed = entry.collapsed && group == 0;
    }

    if (Tab* joined = findTab(group)) {
        joined->collapsed = false;
    }

    // After the last tab of the group it joins, or of the one it leaves.
    const auto head = static_cast<std::size_t>(std::ranges::find(m_tabs, group != 0 ? group : left, &Tab::id) - m_tabs.begin());
    const std::size_t place = protocol::groupRange(m_tabs, head).second;

    m_tabs.insert(m_tabs.begin() + static_cast<std::ptrdiff_t>(place), std::make_move_iterator(moved.begin()), std::make_move_iterator(moved.end()));
    Q_EMIT layoutChanged();
    return {};
}

std::expected<void, RpcError> Session::setTabCollapsed(protocol::TabId tabId, bool collapsed)
{
    const Tab* tab = findTab(tabId);

    if (tab == nullptr) {
        return std::unexpected(noSuchTab(tabId));
    }

    Tab* head = findTab(protocol::groupOf(*tab));

    if (head != nullptr && head->collapsed != collapsed) {
        head->collapsed = collapsed;
        Q_EMIT layoutChanged();
    }

    return {};
}

std::expected<void, RpcError> Session::promoteTab(protocol::TabId tabId)
{
    const auto promoted = std::ranges::find(m_tabs, tabId, &Tab::id);

    if (promoted == m_tabs.end()) {
        return std::unexpected(noSuchTab(tabId));
    }

    const auto head = std::ranges::find(m_tabs, promoted->parent, &Tab::id);

    if (promoted->parent == 0 || head == m_tabs.end()) {
        return {};
    }

    // What makes the group look the way it does goes to its new head.
    promoted->color = promoted->color.isEmpty() ? head->color : promoted->color;
    promoted->icon = promoted->icon.isEmpty() ? head->icon : promoted->icon;
    promoted->background = promoted->background.isEmpty() ? head->background : promoted->background;
    promoted->collapsed = head->collapsed;
    head->collapsed = false;
    const auto [first, last] = protocol::groupRange(m_tabs, static_cast<std::size_t>(head - m_tabs.begin()));

    // The two trade places; the ids stay, so the panes and the active tab do.
    std::iter_swap(head, promoted);

    for (std::size_t i = first; i < last; ++i) {
        m_tabs[i].parent = i == first ? 0 : tabId;
    }

    Q_EMIT layoutChanged();
    return {};
}

std::expected<void, RpcError> Session::activateTab(protocol::TabId tabId)
{
    Tab* tab = findTab(tabId);

    if (tab == nullptr) {
        return std::unexpected(noSuchTab(tabId));
    }

    if (m_activeTab == tabId) {
        return {};
    }

    const protocol::PaneId previous = findTab(m_activeTab) != nullptr ? findTab(m_activeTab)->focusedPane : 0;
    m_activeTab = tabId;

    // The layout goes out before the state the focus acknowledges: clients
    // see the tab become active, then its agent settle (the sidebar keeps a
    // filtered tab's row by that order).
    Q_EMIT layoutChanged();

    if (Pane* focused = pane(tab->focusedPane); focused != nullptr && focused->id() != previous) {
        focused->acknowledgeFocus();
    }

    return {};
}

std::expected<void, RpcError> Session::focusPane(protocol::PaneId paneId)
{
    Pane* target = pane(paneId);
    Tab* tab = findTabOfPane(paneId);

    if (target == nullptr || tab == nullptr) {
        return std::unexpected(noSuchPane(paneId));
    }

    const Tab* active = findTab(m_activeTab);
    const protocol::PaneId previous = active != nullptr ? active->focusedPane : 0;
    const bool changed = tab->focusedPane != paneId || m_activeTab != tab->id;
    tab->focusedPane = paneId;
    m_activeTab = tab->id;

    // Layout first, then the acknowledged state (see activateTab).
    if (changed) {
        Q_EMIT layoutChanged();
    }

    if (previous != paneId) {
        target->acknowledgeFocus();
    }

    return {};
}

std::expected<void, RpcError> Session::acknowledgePane(protocol::PaneId paneId) const
{
    Pane* target = pane(paneId);

    if (target == nullptr) {
        return std::unexpected(noSuchPane(paneId));
    }

    target->acknowledgeFocus();
    return {};
}

std::expected<void, RpcError> Session::setRatios(protocol::NodeId node, const std::vector<double>& ratios)
{
    for (Tab& tab : m_tabs) {
        if (protocol::setRatios(tab.root, node, ratios)) {
            Q_EMIT layoutChanged();
            return {};
        }
    }

    return std::unexpected(RpcError::make(ErrorCode::InvalidParams, QStringLiteral("no split %1 with that many children").arg(node)));
}

protocol::Layout Session::layout() const
{
    protocol::Layout out;
    out.activeTab = m_activeTab;

    for (const Tab& tab : m_tabs) {
        protocol::TabLayout tabLayout;
        tabLayout.id = tab.id;
        tabLayout.customName = !tab.customName.isEmpty();
        tabLayout.focusedPane = tab.focusedPane;
        tabLayout.root = tab.root;
        tabLayout.color = tab.color;
        tabLayout.icon = tab.icon;
        tabLayout.background = tab.background;
        tabLayout.parent = tab.parent;
        tabLayout.collapsed = tab.collapsed;

        if (tabLayout.customName) {
            tabLayout.name = tab.customName;
        } else if (const Pane* focused = pane(tab.focusedPane)) {
            tabLayout.name = focused->title();
        }

        out.tabs.push_back(std::move(tabLayout));
    }

    return out;
}

SavedSession Session::snapshot() const
{
    SavedSession out;

    for (const Tab& tab : m_tabs) {
        if (tab.id == m_activeTab) {
            out.activeTab = out.tabs.size();
        }

        QStringList history;

        for (const protocol::PaneId id : protocol::panesInOrder(tab.root)) {
            history.append(historyFileName(id));
        }

        out.tabs.push_back(SavedTab{
            .name = tab.customName,
            .color = tab.color,
            .icon = tab.icon,
            .background = tab.background,
            .layout = snapshotNode(tab.root, tab.focusedPane),
            .history = history,
            .subtab = tab.parent != 0,
            .collapsed = tab.collapsed,
        });
    }

    return out;
}

protocol::LayoutTemplate Session::snapshotNode(const protocol::LayoutNode& node, protocol::PaneId focusedPane) const
{
    protocol::LayoutTemplate out;

    if (node.isLeaf()) {
        out.focus = node.pane == focusedPane;

        if (const Pane* source = pane(node.pane)) {
            // A directory can be whatever a program printed (OSC 7). One the
            // file's parser would refuse is left out, so the pane opens in
            // $HOME instead of taking its whole tab out of the restore.
            if (QString directory = source->currentDirectory(); directory.size() <= protocol::kMaxTemplateText) {
                out.cwd = std::move(directory);
            }

            out.command = source->command();
            out.exec = !out.command.isEmpty();
            out.hold = source->holds();
        }

        return out;
    }

    out.orientation = node.orientation;
    out.ratios = node.ratios;

    for (const protocol::LayoutNode& child : node.children) {
        out.children.push_back(snapshotNode(child, focusedPane));
    }

    return out;
}

std::size_t Session::restore(const SavedSession& saved, const HistoryLoader& history)
{
    const bool wasEmpty = m_tabs.empty();
    std::size_t restored = 0;
    protocol::TabId active = 0;

    // The tab the saved subtabs that follow belong to (0: it didn't open,
    // so they become tabs of their own).
    protocol::TabId group = 0;

    // The groups saved folded: folded again once their subtabs are back
    // (each one unfolds its group as it opens).
    std::vector<protocol::TabId> folded;

    for (std::size_t i = 0; i < saved.tabs.size(); ++i) {
        const SavedTab& tab = saved.tabs[i];

        if (!tab.subtab) {
            group = 0;
        }

        // Saved directories are absolute; $HOME stands in for one that is gone.
        const auto created = addTab(QDir::homePath(), tab.layout, tab.name, tab.color, tab.icon, group);

        if (!created) {
            qCWarning(lcDaemon) << "restoring tab" << i << "failed:" << created.error().message;
            continue;
        }

        restored += 1;

        if (Tab* made = findTab(created->tab)) {
            made->background = tab.background;
        }

        if (group == 0) {
            group = created->tab;
        }

        if (tab.collapsed && !tab.subtab) {
            folded.push_back(created->tab);
        }

        // The new panes are in the saved order (the tree was built from the
        // saved one). Nothing has been read from their shells yet, so the
        // history lands above whatever they print.
        const std::vector<protocol::PaneId> panes = panesOfTab(created->tab);

        for (std::size_t index = 0; history && index < panes.size() && std::cmp_less(index, tab.history.size()); ++index) {
            const auto text = history(tab.history.at(static_cast<qsizetype>(index)));
            Pane* target = pane(panes[index]);

            if (text && target != nullptr) {
                target->terminal().restoreHistory(text->text, text->note);
            }
        }

        if (i == saved.activeTab) {
            active = created->tab;
        }
    }

    for (const protocol::TabId id : folded) {
        // Not a group whose subtabs all failed to open: a tab alone has
        // nothing to fold.
        const bool grouped = std::ranges::any_of(m_tabs, [id](const Tab& tab) {
            return tab.parent == id;
        });

        if (Tab* head = findTab(id); head != nullptr && grouped) {
            head->collapsed = true;
        }
    }

    // addTab() left the last tab active.
    const bool activate = wasEmpty && active != 0 && active != m_activeTab;

    if (activate) {
        m_activeTab = active;
    }

    if (activate || !folded.empty()) {
        Q_EMIT layoutChanged();
    }

    return restored;
}

Pane* Session::pane(protocol::PaneId id) const
{
    const auto it = m_panes.find(id);
    return it == m_panes.end() ? nullptr : it->second.get();
}

std::vector<Pane*> Session::panes() const
{
    std::vector<Pane*> out;
    out.reserve(m_panes.size());

    for (const auto& [id, pane] : m_panes) {
        out.push_back(pane.get());
    }

    return out;
}

std::optional<protocol::TabId> Session::tabOf(protocol::PaneId paneId) const
{
    for (const Tab& tab : m_tabs) {
        if (protocol::containsPane(tab.root, paneId)) {
            return tab.id;
        }
    }

    return std::nullopt;
}

std::vector<protocol::PaneId> Session::panesOfTab(protocol::TabId tabId) const
{
    const Tab* tab = findTab(tabId);
    return tab == nullptr ? std::vector<protocol::PaneId>{} : protocol::panesInOrder(tab->root);
}

void Session::handleChildExit(pid_t pid, int waitStatus)
{
    for (const auto& [id, pane] : m_panes) {
        // A held pane's process was reaped before: its pid can be a new pane's.
        if (pane->pid() == pid && !pane->hasExited()) {
            // Emits Pane::exited, which removes the pane (unless it is held).
            pane->handleChildExit(waitStatus);
            return;
        }
    }
}

bool Session::setTheme(const protocol::TerminalTheme& theme)
{
    if (m_theme == theme) {
        return false;
    }

    m_theme = theme;

    for (const auto& [id, pane] : m_panes) {
        pane->terminal().setTheme(theme);
    }

    return true;
}

bool Session::setCursorStyle(protocol::CursorStyle style)
{
    if (m_cursorStyle == style) {
        return false;
    }

    m_cursorStyle = style;

    for (const auto& [id, pane] : m_panes) {
        pane->terminal().setDefaultCursorStyle(style);
    }

    return true;
}

void Session::signalAll(int signalNumber) const
{
    for (const auto& [id, pane] : m_panes) {
        pane->signalProcessGroup(signalNumber);
    }
}

Session::Tab* Session::findTab(protocol::TabId id)
{
    const auto it = std::ranges::find(m_tabs, id, &Tab::id);
    return it == m_tabs.end() ? nullptr : &*it;
}

const Session::Tab* Session::findTab(protocol::TabId id) const
{
    const auto it = std::ranges::find(m_tabs, id, &Tab::id);
    return it == m_tabs.end() ? nullptr : &*it;
}

Session::Tab* Session::findTabOfPane(protocol::PaneId paneId)
{
    for (Tab& tab : m_tabs) {
        if (protocol::containsPane(tab.root, paneId)) {
            return &tab;
        }
    }

    return nullptr;
}

void Session::detachPane(protocol::PaneId paneId)
{
    Tab* tab = findTabOfPane(paneId);

    if (tab == nullptr) {
        return;
    }

    // Focus goes to the pane that took the space, approximated by the
    // neighbour in layout order.
    const std::vector<protocol::PaneId> before = protocol::panesInOrder(tab->root);
    const auto position = std::ranges::find(before, paneId) - before.begin();

    if (protocol::removePane(tab->root, paneId) == protocol::RemoveResult::Empty) {
        const auto tabIt = std::ranges::find(m_tabs, tab->id, &Tab::id);
        const auto tabIndex = static_cast<std::size_t>(tabIt - m_tabs.begin());
        const bool wasActive = m_activeTab == tab->id;
        const Tab gone = std::move(*tabIt);
        protocol::TabId group = gone.parent;
        m_tabs.erase(tabIt);

        // The first subtab of a tab that goes heads the group from here on.
        if (tabIndex < m_tabs.size() && m_tabs[tabIndex].parent == gone.id) {
            Tab& heir = m_tabs[tabIndex];
            group = heir.id;
            heir.parent = 0;
            heir.customName = heir.customName.isEmpty() ? gone.customName : heir.customName;
            heir.color = heir.color.isEmpty() ? gone.color : heir.color;
            heir.icon = heir.icon.isEmpty() ? gone.icon : heir.icon;
            heir.background = heir.background.isEmpty() ? gone.background : heir.background;
            heir.collapsed = gone.collapsed;

            for (std::size_t i = tabIndex + 1; i < m_tabs.size() && m_tabs[i].parent == gone.id; ++i) {
                m_tabs[i].parent = group;
            }
        }

        if (wasActive) {
            const auto inGroup = [this, group](std::size_t index) {
                return group != 0 && index < m_tabs.size() && protocol::groupOf(m_tabs[index]) == group;
            };

            // Activate the tab that slid into this position, or the new last
            // one; within the group the tab was in, while it has other tabs.
            if (m_tabs.empty()) {
                m_activeTab = 0;
            } else if (!inGroup(tabIndex) && tabIndex > 0 && inGroup(tabIndex - 1)) {
                m_activeTab = m_tabs[tabIndex - 1].id;
            } else {
                m_activeTab = m_tabs[std::min(tabIndex, m_tabs.size() - 1)].id;
            }
        }
    } else if (tab->focusedPane == paneId) {
        const std::vector<protocol::PaneId> after = protocol::panesInOrder(tab->root);
        const auto next = std::min(static_cast<std::size_t>(std::max<std::ptrdiff_t>(position - 1, 0)), after.size() - 1);
        tab->focusedPane = after[next];
    }
}

void Session::acknowledgeMovedFocus(protocol::PaneId previous)
{
    const Tab* active = findTab(m_activeTab);

    if (active == nullptr || active->focusedPane == previous) {
        return;
    }

    if (Pane* focused = pane(active->focusedPane)) {
        focused->acknowledgeFocus();
    }
}

void Session::removePane(protocol::PaneId paneId)
{
    const auto it = m_panes.find(paneId);

    if (it == m_panes.end()) {
        return;
    }

    std::unique_ptr<Pane> removed = std::move(it->second);
    m_panes.erase(it);
    detachPane(paneId);
    qCInfo(lcDaemon) << "pane" << paneId << "removed";
    retire(std::move(removed));
    Q_EMIT paneRemoved(paneId);
    Q_EMIT layoutChanged();
}

void Session::retire(std::unique_ptr<Pane> pane)
{
    pane->disconnect(this);
    m_retired.push_back(std::move(pane));

    QTimer::singleShot(0, this, [this] {
        m_retired.clear();
    });
}

void Session::onPaneMetaChanged(protocol::PaneId pane)
{
    if (m_metaTimer->isActive()) {
        m_metaPending.insert(pane);
        return;
    }

    Q_EMIT paneMetaChanged(pane);

    // Title changes can rename the tab (automatic names follow the focused pane).
    if (namesTab(pane)) {
        Q_EMIT layoutChanged();
    }

    m_metaTimer->start();
}

void Session::flushMeta()
{
    const std::set<protocol::PaneId> pending = std::exchange(m_metaPending, {});

    // Nothing changed since the last one went out: the next goes out at once.
    if (pending.empty()) {
        return;
    }

    bool renamed = false;

    for (const protocol::PaneId pane : pending) {
        // A pane closed in the meantime has nothing left to tell.
        if (m_panes.contains(pane)) {
            Q_EMIT paneMetaChanged(pane);
            renamed = renamed || namesTab(pane);
        }
    }

    if (renamed) {
        Q_EMIT layoutChanged();
    }

    m_metaTimer->start();
}

bool Session::namesTab(protocol::PaneId pane)
{
    const Tab* tab = findTabOfPane(pane);
    return tab != nullptr && tab->customName.isEmpty() && tab->focusedPane == pane;
}

} // namespace matute::daemon
