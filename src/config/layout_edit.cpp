// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/layout_edit.h"

#include "config/schema.h"

#include <QStringList>

#include <algorithm>
#include <cmath>

namespace matute::config {

namespace {

// Sizes that should total 100 may be this far off (as in parseShape).
constexpr double kSizeTolerance = 0.5;

void collectPanePaths(const ShapeNode& node, ShapePath& path, std::vector<ShapePath>& out)
{
    if (node.isPane()) {
        out.push_back(path);
        return;
    }

    for (std::size_t i = 0; i < node.children.size(); ++i) {
        path.push_back(static_cast<int>(i));
        collectPanePaths(node.children.at(i), path, out);
        path.pop_back();
    }
}

// The first pane at or under path.
ShapePath firstPaneUnder(const ShapeNode& root, ShapePath path)
{
    const ShapeNode* node = shapeNodeAt(root, path);

    while (node != nullptr && !node->isPane()) {
        path.push_back(0);
        node = &node->children.front();
    }

    return path;
}

// A size as written after ":": "60", "33.3".
QString formatSize(double size)
{
    return QString::number(size, 'g', 6);
}

void appendShape(const ShapeNode& node, bool nested, QString& out)
{
    if (node.isPane()) {
        out += node.name.isEmpty() ? QStringLiteral("_") : node.name;
    } else {
        const QString separator = node.kind == ShapeNode::Kind::SideBySide ? QStringLiteral(" | ") : QStringLiteral(" / ");

        if (nested) {
            out += QLatin1Char('(');
        }

        for (std::size_t i = 0; i < node.children.size(); ++i) {
            if (i > 0) {
                out += separator;
            }

            appendShape(node.children.at(i), true, out);
        }

        if (nested) {
            out += QLatin1Char(')');
        }
    }

    // The root has no group to take a share of.
    if (node.size && nested) {
        out += QLatin1Char(':') + formatSize(*node.size);
    }
}

// When every member of a group has a size, they must add up to 100.
void fitSizes(ShapeNode& group)
{
    double total = 0;
    std::vector<double> shares;
    shares.reserve(group.children.size());

    for (const ShapeNode& child : group.children) {
        if (!child.size) {
            return;
        }

        total += *child.size;
        shares.push_back(*child.size);
    }

    if (std::abs(total - 100) <= kSizeTolerance) {
        return;
    }

    setShapeSizes(group, shares);
}

// A TOML key: bare when it can be, else a quoted string.
QString tomlKey(const QString& key)
{
    const bool bare = !key.isEmpty() && std::ranges::all_of(key, [](QChar c) {
        const char16_t u = c.unicode();
        return (u >= u'a' && u <= u'z') || (u >= u'A' && u <= u'Z') || (u >= u'0' && u <= u'9') || u == u'_' || u == u'-';
    });

    return bare ? key : tomlString(key);
}

// A pane's command: one string, or a list when it has several lines.
QString formatCommand(const QString& command)
{
    if (!command.contains(QLatin1Char('\n'))) {
        return tomlString(command);
    }

    QStringList items;

    for (const QString& line : command.split(QLatin1Char('\n'))) {
        items.append(tomlString(line));
    }

    return QLatin1Char('[') + items.join(QStringLiteral(", ")) + QLatin1Char(']');
}

} // namespace

const ShapeNode* shapeNodeAt(const ShapeNode& root, const ShapePath& path)
{
    const ShapeNode* node = &root;

    for (const int index : path) {
        if (index < 0 || static_cast<std::size_t>(index) >= node->children.size()) {
            return nullptr;
        }

        node = &node->children.at(static_cast<std::size_t>(index));
    }

    return node;
}

ShapeNode* shapeNodeAt(ShapeNode& root, const ShapePath& path)
{
    ShapeNode* node = &root;

    for (const int index : path) {
        if (index < 0 || static_cast<std::size_t>(index) >= node->children.size()) {
            return nullptr;
        }

        node = &node->children.at(static_cast<std::size_t>(index));
    }

    return node;
}

std::vector<ShapePath> shapePanePaths(const ShapeNode& root)
{
    std::vector<ShapePath> paths;
    ShapePath path;
    collectPanePaths(root, path, paths);
    return paths;
}

QString formatShape(const ShapeNode& root)
{
    QString out;
    appendShape(root, false, out);
    return out;
}

ShapePath splitShapePane(ShapeNode& root, const ShapePath& path, ShapeNode::Kind kind)
{
    ShapeNode* target = shapeNodeAt(root, path);

    if (target == nullptr || !target->isPane() || kind == ShapeNode::Kind::Pane) {
        return path;
    }

    ShapeNode fresh;

    if (!path.empty()) {
        ShapePath parentPath(path.begin(), path.end() - 1);
        ShapeNode* parent = shapeNodeAt(root, parentPath);

        // Same direction as its group: a new sibling, taking half of the
        // pane's size (unsized panes just share what is left).
        if (parent->kind == kind) {
            if (target->size) {
                target->size = *target->size / 2;
                fresh.size = target->size;
            }

            parent->children.insert(parent->children.begin() + path.back() + 1, std::move(fresh));
            parentPath.push_back(path.back() + 1);
            return parentPath;
        }
    }

    // The other direction (or the only pane): a group of two in its place,
    // with its share of the group around it.
    ShapeNode group;
    group.kind = kind;
    group.size = target->size;
    target->size.reset();
    group.children.push_back(std::move(*target));
    group.children.push_back(std::move(fresh));
    *target = std::move(group);
    ShapePath created = path;
    created.push_back(1);
    return created;
}

ShapePath removeShapePane(ShapeNode& root, const ShapePath& path)
{
    const ShapeNode* target = shapeNodeAt(root, path);

    if (target == nullptr || !target->isPane() || path.empty()) {
        return path;
    }

    const ShapePath parentPath(path.begin(), path.end() - 1);
    ShapeNode* parent = shapeNodeAt(root, parentPath);
    parent->children.erase(parent->children.begin() + path.back());

    // One member left: it takes the group's place and share.
    if (parent->children.size() == 1) {
        ShapeNode only = std::move(parent->children.front());
        only.size = parent->size;
        *parent = std::move(only);
        return firstPaneUnder(root, parentPath);
    }

    fitSizes(*parent);
    ShapePath next = parentPath;
    next.push_back(std::min(path.back(), static_cast<int>(parent->children.size()) - 1));
    return firstPaneUnder(root, next);
}

void setShapeSizes(ShapeNode& group, std::span<const double> shares)
{
    if (group.children.empty() || shares.size() != group.children.size()) {
        return;
    }

    double total = 0;

    for (const double share : shares) {
        total += std::max(share, 0.0);
    }

    std::vector<int> percents;
    int sum = 0;

    for (const double share : shares) {
        const double percent = total > 0 ? std::max(share, 0.0) * 100 / total : 100.0 / static_cast<double>(shares.size());
        percents.push_back(std::max(1, static_cast<int>(std::lround(percent))));
        sum += percents.back();
    }

    const auto largest = std::ranges::max_element(percents);

    // Never empty here, but the compiler can't prove it (-Wnull-dereference).
    if (largest == percents.end()) {
        return;
    }

    // Rounding leaves a percent or two over or missing: the largest absorbs it.
    *largest += 100 - sum;

    for (std::size_t i = 0; i < group.children.size(); ++i) {
        group.children.at(i).size = percents.at(i);
    }
}

QString uniquePaneName(const ShapeNode& root, const QString& base)
{
    QStringList taken;

    for (const ShapeNode* pane : shapePanes(root)) {
        taken.append(pane->name);
    }

    QString name = base;

    for (int number = 2; taken.contains(name); ++number) {
        name = base + QString::number(number);
    }

    return name;
}

LayoutDefinition normalizedLayout(LayoutDefinition layout)
{
    QStringList names;

    for (const ShapeNode* pane : shapePanes(layout.shape)) {
        if (!pane->name.isEmpty()) {
            names.append(pane->name);
        }
    }

    std::erase_if(layout.panes, [&names](auto& entry) {
        LayoutPane& pane = entry.second;
        pane.exec = pane.exec && !pane.command.trimmed().isEmpty();
        pane.hold = pane.hold && pane.exec;
        return !names.contains(entry.first) || pane == LayoutPane{};
    });

    if (!names.contains(layout.focus)) {
        layout.focus.clear();
    }

    return layout;
}

QString formatLayout(const LayoutDefinition& layout)
{
    const LayoutDefinition clean = normalizedLayout(layout);
    const QString table = QStringLiteral("layouts.") + tomlKey(clean.id);
    QStringList lines;
    lines.append(QLatin1Char('[') + table + QLatin1Char(']'));
    lines.append(QStringLiteral("shape = ") + tomlString(clean.shapeText));

    if (!clean.name.isEmpty()) {
        lines.append(QStringLiteral("name = ") + tomlString(clean.name));
    }

    if (!clean.color.isEmpty()) {
        lines.append(QStringLiteral("color = ") + tomlString(clean.color));
    }

    if (!clean.icon.isEmpty()) {
        lines.append(QStringLiteral("icon = ") + tomlString(clean.icon));
    }

    if (!clean.background.isEmpty()) {
        lines.append(QStringLiteral("background = ") + tomlString(clean.background));
    }

    if (!clean.cwd.isEmpty()) {
        lines.append(QStringLiteral("cwd = ") + tomlString(clean.cwd));
    }

    if (!clean.focus.isEmpty()) {
        lines.append(QStringLiteral("focus = ") + tomlString(clean.focus));
    }

    if (!clean.subtabs.isEmpty()) {
        QStringList ids;

        for (const QString& id : clean.subtabs) {
            ids.append(tomlString(id));
        }

        lines.append(QStringLiteral("subtabs = [") + ids.join(QStringLiteral(", ")) + QLatin1Char(']'));
    }

    if (clean.panes.empty()) {
        return lines.join(QLatin1Char('\n'));
    }

    lines.append(QString());
    lines.append(QLatin1Char('[') + table + QStringLiteral(".panes]"));

    // In the shape's order, the order the panes are read in.
    for (const ShapeNode* node : shapePanes(clean.shape)) {
        const auto found = clean.panes.find(node->name);

        if (node->name.isEmpty() || found == clean.panes.end()) {
            continue;
        }

        const LayoutPane& pane = found->second;
        QStringList fields;

        if (!pane.command.isEmpty()) {
            fields.append(QStringLiteral("command = ") + formatCommand(pane.command));
        }

        if (!pane.cwd.isEmpty()) {
            fields.append(QStringLiteral("cwd = ") + tomlString(pane.cwd));
        }

        if (pane.exec) {
            fields.append(QStringLiteral("exec = true"));
        }

        if (pane.hold) {
            fields.append(QStringLiteral("hold = true"));
        }

        lines.append(tomlKey(node->name) + QStringLiteral(" = { ") + fields.join(QStringLiteral(", ")) + QStringLiteral(" }"));
    }

    return lines.join(QLatin1Char('\n'));
}

} // namespace matute::config
