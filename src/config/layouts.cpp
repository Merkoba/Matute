// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/layouts.h"

#include <QDir>
#include <QStringList>

#include <cmath>

namespace matute::config {

namespace {

// How far apart sizes that should total 100 may be (rounding in "33.3").
constexpr double kSizeTolerance = 0.5;

bool isNameChar(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-');
}

// A recursive descent parser over the grammar
//   group := term (op term)*      one op per group: "|" or "/"
//   term  := atom (":" number)?
//   atom  := name | "_" | "(" group ")"
class ShapeParser {
public:
    explicit ShapeParser(QStringView text)
        : m_text(text)
    {
    }

    std::expected<ShapeNode, ShapeError> parse()
    {
        if (m_text.size() > kMaxShapeLength) {
            return fail(0, m_text.size(), QStringLiteral("the shape is too long (over %1 characters)").arg(kMaxShapeLength));
        }

        skipSpaces();

        if (atEnd()) {
            return fail(0, 0, QStringLiteral("the shape is empty; write panes like \"a | b\""));
        }

        const qsizetype start = m_pos;
        auto root = group();

        if (!root) {
            return root;
        }

        skipSpaces();

        if (!atEnd()) {
            const QChar c = m_text.at(m_pos);
            const QString what = c == QLatin1Char(')') ? QStringLiteral("this “)” has no “(”") : QStringLiteral("unexpected “%1”").arg(c);
            return fail(m_pos, 1, what);
        }

        if (root->size) {
            return fail(start, m_pos - start, QStringLiteral("a size only means something inside a group, like \"a:60 | b\""));
        }

        return root;
    }

private:
    std::expected<ShapeNode, ShapeError> group()
    {
        const qsizetype start = m_pos;
        auto first = term();

        if (!first) {
            return first;
        }

        ShapeNode node;
        node.children.push_back(std::move(*first));
        std::optional<QChar> op;

        while (true) {
            skipSpaces();

            if (atEnd() || (m_text.at(m_pos) != QLatin1Char('|') && m_text.at(m_pos) != QLatin1Char('/'))) {
                break;
            }

            const QChar next = m_text.at(m_pos);

            if (op && *op != next) {
                return fail(
                    m_pos,
                    1,
                    QStringLiteral("“|” and “/” can't be mixed in one group; add parentheses, like \"a / (b | c)\"")
                );
            }

            op = next;
            ++m_pos;
            auto child = term();

            if (!child) {
                return child;
            }

            node.children.push_back(std::move(*child));
        }

        if (!op) {
            return std::move(node.children.front());
        }

        node.kind = *op == QLatin1Char('|') ? ShapeNode::Kind::SideBySide : ShapeNode::Kind::Stacked;
        const qsizetype length = m_pos - start;

        // The sizes must fit: room left for the unsized, or 100 in all.
        double total = 0;
        bool allSized = true;

        for (const ShapeNode& child : node.children) {
            total += child.size.value_or(0);
            allSized = allSized && child.size.has_value();
        }

        if (allSized && std::abs(total - 100) > kSizeTolerance) {
            return fail(start, length, QStringLiteral("these sizes add up to %1%; when every part has one they must add up to 100").arg(total));
        }

        if (!allSized && total >= 100 - kSizeTolerance) {
            return fail(start, length, QStringLiteral("these sizes add up to %1%, leaving nothing for the parts without one").arg(total));
        }

        return node;
    }

    std::expected<ShapeNode, ShapeError> term()
    {
        skipSpaces();

        if (atEnd()) {
            return fail(m_text.size(), 0, QStringLiteral("the shape ends too early; a pane name, “_” or “(” should follow"));
        }

        const qsizetype start = m_pos;
        ShapeNode node;

        if (m_text.at(m_pos) == QLatin1Char('(')) {
            if (++m_depth > kMaxShapeDepth) {
                return fail(m_pos, 1, QStringLiteral("too many nested parentheses (at most %1)").arg(kMaxShapeDepth));
            }

            ++m_pos;
            auto inner = group();

            if (!inner) {
                return inner;
            }

            skipSpaces();

            if (atEnd() || m_text.at(m_pos) != QLatin1Char(')')) {
                return fail(start, 1, QStringLiteral("this “(” is never closed"));
            }

            ++m_pos;
            --m_depth;

            // "(a:30 | b):50" would size the group twice.
            if (inner->size) {
                return fail(start, m_pos - start, QStringLiteral("a size inside parentheses has no group to be part of; put it after the “)”"));
            }

            node = std::move(*inner);
        } else if (isNameChar(m_text.at(m_pos))) {
            while (!atEnd() && isNameChar(m_text.at(m_pos))) {
                ++m_pos;
            }

            const QString name = m_text.sliced(start, m_pos - start).toString();

            if (++m_panes > kMaxLayoutPanes) {
                return fail(start, m_pos - start, QStringLiteral("too many panes (at most %1)").arg(kMaxLayoutPanes));
            }

            if (name != QLatin1String("_")) {
                if (m_names.contains(name)) {
                    return fail(start, m_pos - start, QStringLiteral("“%1” appears twice; each pane needs its own name (or “_”)").arg(name));
                }

                m_names.append(name);
                node.name = name;
            }
        } else {
            return fail(m_pos, 1, QStringLiteral("unexpected “%1”; a pane name, “_” or “(” should be here").arg(m_text.at(m_pos)));
        }

        skipSpaces();

        if (!atEnd() && m_text.at(m_pos) == QLatin1Char(':')) {
            const qsizetype sizeStart = m_pos;
            ++m_pos;
            const qsizetype numberStart = m_pos;

            while (!atEnd() && (m_text.at(m_pos).isDigit() || m_text.at(m_pos) == QLatin1Char('.'))) {
                ++m_pos;
            }

            bool ok = false;
            const double size = m_text.sliced(numberStart, m_pos - numberStart).toDouble(&ok);

            if (!ok) {
                return fail(sizeStart, std::max<qsizetype>(1, m_pos - sizeStart), QStringLiteral("“:” must be followed by a size in percent, like :60"));
            }

            // A trailing "%" reads naturally; allow it.
            if (!atEnd() && m_text.at(m_pos) == QLatin1Char('%')) {
                ++m_pos;
            }

            if (size <= 0 || size >= 100) {
                return fail(sizeStart, m_pos - sizeStart, QStringLiteral("a size is a percentage between 0 and 100"));
            }

            node.size = size;
        }

        return node;
    }

    void skipSpaces()
    {
        while (!atEnd() && m_text.at(m_pos).isSpace()) {
            ++m_pos;
        }
    }

    [[nodiscard]] bool atEnd() const { return m_pos >= m_text.size(); }

    static std::unexpected<ShapeError> fail(qsizetype offset, qsizetype length, QString message)
    {
        return std::unexpected(ShapeError{.offset = offset, .length = length, .message = std::move(message)});
    }

    QStringView m_text;
    qsizetype m_pos = 0;
    int m_depth = 0;
    int m_panes = 0;
    QStringList m_names;
};

void collectPanes(const ShapeNode& node, std::vector<const ShapeNode*>& out)
{
    if (node.isPane()) {
        out.push_back(&node);
        return;
    }

    for (const ShapeNode& child : node.children) {
        collectPanes(child, out);
    }
}

} // namespace

std::expected<ShapeNode, ShapeError> parseShape(QStringView text)
{
    return ShapeParser(text).parse();
}

std::vector<double> shapeRatios(const ShapeNode& group)
{
    double sized = 0;
    std::size_t unsized = 0;

    for (const ShapeNode& child : group.children) {
        sized += child.size.value_or(0);
        unsized += child.size ? 0U : 1U;
    }

    const double share = unsized > 0 ? std::max(0.0, 100 - sized) / static_cast<double>(unsized) : 0;
    std::vector<double> ratios;
    double total = 0;

    for (const ShapeNode& child : group.children) {
        ratios.push_back(child.size.value_or(share));
        total += ratios.back();
    }

    for (double& ratio : ratios) {
        ratio = total > 0 ? ratio / total : 1.0 / static_cast<double>(ratios.size());
    }

    return ratios;
}

std::vector<const ShapeNode*> shapePanes(const ShapeNode& root)
{
    std::vector<const ShapeNode*> panes;
    collectPanes(root, panes);
    return panes;
}

QString expandHome(const QString& path)
{
    if (path == QLatin1String("~")) {
        return QDir::homePath();
    }

    if (path.startsWith(QLatin1String("~/"))) {
        return QDir::homePath() + path.sliced(1);
    }

    return path;
}

QString shortenHome(const QString& path)
{
    const QString home = QDir::homePath();

    if (path == home) {
        return QStringLiteral("~");
    }

    if (!home.isEmpty() && home != QLatin1String("/") && path.startsWith(home + QLatin1Char('/'))) {
        return QLatin1Char('~') + path.sliced(home.size());
    }

    return path;
}

} // namespace matute::config
