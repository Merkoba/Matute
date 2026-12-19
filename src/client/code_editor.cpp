// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/code_editor.h"

#include "client/theme.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QStringList>
#include <QTextBlock>
#include <QTimer>
#include <QWheelEvent>
#include <QToolTip>

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

namespace matute::client {

namespace {

// Pixel size of the editor text and the gutter's side padding.
constexpr int kEditorTextPx = 13;

// The completion list is searched for this long after the last key.
constexpr int kCompletionDelayMs = 80;
constexpr int kGutterPadding = 10;

// Block states: which multi-line string continues, plus the open array depth
// (shifted left by 2).
constexpr int kInBasicString = 1;
constexpr int kInLiteralString = 2;
constexpr int kStringMask = 3;

QTextCharFormat textFormat(QRgb color, bool bold = false)
{
    QTextCharFormat out;
    out.setForeground(theme::color(color));

    if (bold) {
        out.setFontWeight(QFont::DemiBold);
    }

    return out;
}

QRgb severityColor(config::Severity severity)
{
    switch (severity) {
    case config::Severity::Error:
        return theme::kDanger;
    case config::Severity::Warning:
        return theme::kStateAttention;
    case config::Severity::Hint:
        break;
    }

    return theme::kTextMuted;
}

// Index of the first non-space character, or the size for a blank line.
int firstNonSpace(const QString& text)
{
    const auto* const found = std::ranges::find_if(text, [](QChar c) {
        return !c.isSpace();
    });

    return static_cast<int>(found - text.begin());
}

// Clipboard format marking text copied as whole lines (with nothing
// selected), so pasting it goes above the cursor's line.
const QString kWholeLinesFormat = QStringLiteral("application/x-matute-whole-lines");

// The lines first..last joined with newlines (no newline after the last).
QString linesText(const QTextBlock& first, const QTextBlock& last)
{
    QStringList lines;

    for (QTextBlock block = first; block.isValid() && block.blockNumber() <= last.blockNumber(); block = block.next()) {
        lines.append(block.text());
    }

    return lines.join(QLatin1Char('\n'));
}

// Position of the end of a line's text, before its line break.
int lineEnd(const QTextBlock& block)
{
    return block.position() + block.length() - 1;
}

// Puts an editor's cursor at position, selecting from anchor when given.
void selectRange(QPlainTextEdit& editor, int anchor, std::optional<int> position = std::nullopt)
{
    QTextCursor cursor(editor.document());
    cursor.setPosition(anchor);

    if (position) {
        cursor.setPosition(*position, QTextCursor::KeepAnchor);
    }

    editor.setTextCursor(cursor);
}

bool isBareKeyChar(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-') || c == QLatin1Char('.');
}

// The gutter: a child widget that lets the editor paint it.
class Gutter : public QWidget {
public:
    explicit Gutter(CodeEditor* editor)
        : QWidget(editor)
        , m_editor(editor)
    {
    }

    [[nodiscard]] QSize sizeHint() const override { return {m_editor->gutterWidth(), 0}; }

protected:
    void paintEvent(QPaintEvent* event) override { m_editor->paintGutter(event); }

private:
    CodeEditor* m_editor;
};

} // namespace

// The completion choices under the cursor: a card with up to kVisibleRows
// rows, the highlighted one filled. It never takes the focus: the editor
// keeps the keys and moves the highlight (setIndex).
class CompletionList : public QWidget {
public:
    static constexpr int kVisibleRows = 8;
    static constexpr int kRowHeight = 22;
    static constexpr int kPadding = 4;
    static constexpr int kMaxWidth = 360;

    explicit CompletionList(CodeEditor* editor)
        : QWidget(editor)
        , m_editor(editor)
    {
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::ArrowCursor);
        hide();
    }

    void setItems(std::vector<CompletionItem> items)
    {
        m_items = std::move(items);
        m_index = 0;
        m_first = 0;
        const QFontMetrics metrics(m_editor->font());
        int width = 160;

        for (const CompletionItem& item : m_items) {
            width = std::max(width, metrics.horizontalAdvance(item.label) + (6 * kPadding));
        }

        const int rows = std::min(static_cast<int>(m_items.size()), kVisibleRows);
        resize(std::min(width, kMaxWidth), (rows * kRowHeight) + (2 * kPadding));
        update();
    }

    [[nodiscard]] const std::vector<CompletionItem>& items() const { return m_items; }
    [[nodiscard]] int index() const { return m_index; }

    // Moves the highlight by `delta` rows, stopping at the ends, and keeps
    // it in view.
    void moveHighlight(int delta)
    {
        if (m_items.empty()) {
            return;
        }

        m_index = std::clamp(m_index + delta, 0, static_cast<int>(m_items.size()) - 1);
        m_first = std::clamp(m_first, m_index - kVisibleRows + 1, m_index);
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(theme::color(theme::kBorder), 1));
        painter.setBrush(theme::color(theme::kBgCard));
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), theme::kRadiusButton, theme::kRadiusButton);
        painter.setFont(m_editor->font());
        const int last = std::min(m_first + kVisibleRows, static_cast<int>(m_items.size()));

        for (int row = m_first; row < last; ++row) {
            const QRect area(kPadding, kPadding + ((row - m_first) * kRowHeight), width() - (2 * kPadding), kRowHeight);

            if (row == m_index) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme::color(theme::kBgActive));
                painter.drawRoundedRect(area, 4, 4);
            }

            painter.setPen(theme::color(row == m_index ? theme::kText : theme::kTextMuted));
            const QRect text = area.adjusted(kPadding * 2, 0, -kPadding, 0);
            const QString label = painter.fontMetrics().elidedText(m_items.at(static_cast<std::size_t>(row)).label, Qt::ElideRight, text.width());
            painter.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, label);
        }
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        const int row = m_first + static_cast<int>((event->position().y() - kPadding) / kRowHeight);

        if (row >= 0 && std::cmp_less(row, m_items.size())) {
            m_editor->acceptCompletion(row);
        }
    }

    void wheelEvent(QWheelEvent* event) override
    {
        const int maxFirst = std::max(0, static_cast<int>(m_items.size()) - kVisibleRows);
        m_first = std::clamp(m_first + (event->angleDelta().y() > 0 ? -1 : 1), 0, maxFirst);
        update();
    }

private:
    CodeEditor* m_editor;
    std::vector<CompletionItem> m_items;
    int m_index = 0;

    // The first row shown.
    int m_first = 0;
};

TomlHighlighter::TomlHighlighter(QTextDocument* document)
    : QSyntaxHighlighter(document)
{
}

TomlHighlighter::~TomlHighlighter() = default;

void TomlHighlighter::highlightBlock(const QString& text)
{
    const QTextCharFormat comment = textFormat(theme::kTextMuted);
    const QTextCharFormat header = textFormat(theme::kAccent, true);
    const QTextCharFormat key = textFormat(theme::kText);
    const QTextCharFormat string = textFormat(theme::kStateDone);
    const QTextCharFormat number = textFormat(theme::kStateAttention);
    const int previous = std::max(previousBlockState(), 0);
    int multiline = previous & kStringMask;
    int depth = previous >> 2;
    const auto size = static_cast<int>(text.size());
    int i = 0;

    // The rest of a multi-line string from the line before.
    if (multiline != 0) {
        const QString close = multiline == kInBasicString ? QStringLiteral("\"\"\"") : QStringLiteral("'''");
        const auto end = static_cast<int>(text.indexOf(close));

        if (end < 0) {
            setFormat(0, size, string);
            setCurrentBlockState(previous);
            return;
        }

        setFormat(0, end + 3, string);
        i = end + 3;
        multiline = 0;
    }

    // Before '=' at depth 0, words are keys; a leading '[' starts a header.
    bool seenEquals = depth > 0;

    while (i < size) {
        const QChar c = text.at(i);

        if (c.isSpace()) {
            ++i;
            continue;
        }

        if (c == QLatin1Char('#')) {
            setFormat(i, size - i, comment);
            break;
        }

        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            const QString triple(3, c);

            // A multi-line string opens here and may close on this line.
            if (text.mid(i, 3) == triple) {
                const auto end = static_cast<int>(text.indexOf(triple, i + 3));

                if (end < 0) {
                    setFormat(i, size - i, string);
                    multiline = c == QLatin1Char('"') ? kInBasicString : kInLiteralString;
                    break;
                }

                setFormat(i, end + 3 - i, string);
                i = end + 3;
                continue;
            }

            int j = i + 1;

            while (j < size && text.at(j) != c) {
                // Basic strings have escapes; literal strings don't.
                j += (c == QLatin1Char('"') && text.at(j) == QLatin1Char('\\')) ? 2 : 1;
            }

            const int end = std::min(j + 1, size);
            setFormat(i, end - i, seenEquals ? string : key);
            i = end;
            continue;
        }

        if (!seenEquals && c == QLatin1Char('[')) {
            const auto end = static_cast<int>(text.indexOf(QLatin1Char(']'), i));
            const int stop = end < 0 ? size : end + (text.mid(end, 2) == QStringLiteral("]]") ? 2 : 1);
            setFormat(i, stop - i, header);
            i = stop;
            continue;
        }

        if (c == QLatin1Char('=')) {
            seenEquals = true;
            ++i;
            continue;
        }

        if (c == QLatin1Char('[') || c == QLatin1Char('{')) {
            ++depth;
            ++i;
            continue;
        }

        if (c == QLatin1Char(']') || c == QLatin1Char('}')) {
            depth = std::max(depth - 1, 0);
            ++i;
            continue;
        }

        if (isBareKeyChar(c) || c == QLatin1Char('+') || c == QLatin1Char(':')) {
            int j = i;

            while (j < size && (isBareKeyChar(text.at(j)) || text.at(j) == QLatin1Char('+') || text.at(j) == QLatin1Char(':'))) {
                ++j;
            }

            setFormat(i, j - i, seenEquals ? number : key);
            i = j;
            continue;
        }

        ++i;
    }

    setCurrentBlockState(multiline | (depth << 2));
}

CodeEditor::CodeEditor(QWidget* parent)
    : QPlainTextEdit(parent)
    , m_gutter(new Gutter(this))
    , m_highlighter(new TomlHighlighter(document()))
    , m_completion(new CompletionList(this))
    , m_completionTimer(new QTimer(this))
{
    m_completionTimer->setSingleShot(true);
    m_completionTimer->setInterval(kCompletionDelayMs);

    connect(m_completionTimer, &QTimer::timeout, this, [this] {
        refreshCompletion(m_pendingExplicit);
    });

    QFont font = theme::terminalFont();
    font.setPixelSize(kEditorTextPx);
    setFont(font);
    setFrameShape(QFrame::NoFrame);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(QFontMetricsF(font).horizontalAdvance(QLatin1Char(' ')) * 4);
    setCursorWidth(2);

    setStyleSheet(QStringLiteral("QPlainTextEdit { background: %1; color: %2; selection-background-color: %3; selection-color: %2; }")
                      .arg(theme::color(theme::kBgTerminal).name(), theme::color(theme::kText).name(), theme::color(theme::kSelection).name(QColor::HexArgb)));

    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeEditor::updateGutterWidth);
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditor::updateGutter);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditor::updateSelections);

    // Moving away (arrows, a click) refilters or closes an open list.
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        if (m_completion->isVisible()) {
            scheduleCompletion(m_completionExplicit);
        }
    });

    updateGutterWidth();
    updateSelections();
}

CodeEditor::~CodeEditor() = default;

void CodeEditor::setDiagnostics(std::vector<config::Diagnostic> diagnostics)
{
    m_diagnostics = std::move(diagnostics);
    updateSelections();
    m_gutter->update();
}

std::pair<int, int> CodeEditor::range(const config::Diagnostic& diagnostic) const
{
    const QTextBlock block = document()->findBlockByNumber(std::max(diagnostic.line, 1) - 1);

    if (!block.isValid()) {
        return {0, 0};
    }

    const int start = block.position() + std::clamp(diagnostic.column - 1, 0, block.length() - 1);
    const int end = diagnostic.length > 0 ? std::min(start + diagnostic.length, block.position() + block.length() - 1) : block.position() + block.length() - 1;

    // At least one character wide, but not past the document's end (a problem
    // reported on an empty last line).
    return {start, std::min(std::max(end, start + 1), document()->characterCount() - 1)};
}

const config::Diagnostic* CodeEditor::diagnosticAt(int position) const
{
    const config::Diagnostic* best = nullptr;

    for (const config::Diagnostic& diagnostic : m_diagnostics) {
        const auto [start, end] = range(diagnostic);

        // Severity enumerators go from most to least severe.
        if (position >= start && position <= end && (best == nullptr || diagnostic.severity < best->severity)) {
            best = &diagnostic;
        }
    }

    return best;
}

void CodeEditor::goTo(int line, int column)
{
    const QTextBlock block = document()->findBlockByNumber(std::max(line, 1) - 1);

    if (!block.isValid()) {
        return;
    }

    QTextCursor cursor(block);
    cursor.setPosition(block.position() + std::clamp(column - 1, 0, block.length() - 1));
    setTextCursor(cursor);
    centerCursor();
    setFocus();
}

void CodeEditor::toggleComment()
{
    if (isReadOnly()) {
        return;
    }

    const QTextCursor current = textCursor();
    const auto [first, last] = selectedLines();
    const int lastNumber = last.blockNumber();

    const auto forEachLine = [first, lastNumber](auto run) {
        for (QTextBlock block = first; block.isValid() && block.blockNumber() <= lastNumber; block = block.next()) {
            run(block);
        }
    };

    // Blank lines don't count: uncomment only if every other line is a
    // comment; comments go at the smallest indentation, keeping them aligned.
    bool anyText = false;
    bool allComments = true;
    int indent = std::numeric_limits<int>::max();

    forEachLine([&](const QTextBlock& block) {
        const QString text = block.text();
        const int column = firstNonSpace(text);

        if (column < text.size()) {
            anyText = true;
            indent = std::min(indent, column);
            allComments = allComments && text.at(column) == QLatin1Char('#');
        }
    });

    const bool startAtLineStart = current.hasSelection() && current.selectionStart() == first.position();
    QTextCursor edit(document());
    edit.beginEditBlock();

    forEachLine([&](const QTextBlock& block) {
        const QString text = block.text();
        const int column = firstNonSpace(text);

        // Only blank lines (e.g. the cursor on an empty one): comment them.
        if (!anyText) {
            edit.setPosition(block.position());
            edit.insertText(QStringLiteral("# "));
            return;
        }

        if (column == text.size()) {
            return;
        }

        if (allComments) {
            // The '#' and the one space after it, if there is one.
            const bool spaced = column + 1 < text.size() && text.at(column + 1) == QLatin1Char(' ');
            edit.setPosition(block.position() + column);
            edit.setPosition(block.position() + column + (spaced ? 2 : 1), QTextCursor::KeepAnchor);
            edit.removeSelectedText();
            return;
        }

        edit.setPosition(block.position() + indent);
        edit.insertText(QStringLiteral("# "));
    });

    edit.endEditBlock();

    // Text inserted at a selection's start pushes the start past it; keep
    // whole selected lines selected, "# " included.
    QTextCursor after = textCursor();

    if (startAtLineStart && after.selectionStart() != first.position()) {
        const bool forward = after.anchor() < after.position();
        const int end = after.selectionEnd();
        after.setPosition(forward ? first.position() : end);
        after.setPosition(forward ? end : first.position(), QTextCursor::KeepAnchor);
        setTextCursor(after);
    }
}

std::pair<QTextBlock, QTextBlock> CodeEditor::selectedLines() const
{
    const QTextCursor current = textCursor();
    const QTextBlock first = document()->findBlock(current.selectionStart());
    QTextBlock last = document()->findBlock(current.selectionEnd());

    // A selection ending at the start of a line doesn't take that line.
    if (current.hasSelection() && last != first && current.selectionEnd() == last.position()) {
        last = last.previous();
    }

    return {first, last};
}

void CodeEditor::deleteLines()
{
    if (isReadOnly()) {
        return;
    }

    const auto [first, last] = selectedLines();
    const int column = textCursor().positionInBlock();
    int start = first.position();
    int end = lineEnd(last);

    // Take the line break after the lines, or the one before them when they
    // run to the end of the text.
    if (last.next().isValid()) {
        end += 1;
    } else if (first.previous().isValid()) {
        start -= 1;
    }

    QTextCursor edit(document());
    edit.setPosition(start);
    edit.setPosition(end, QTextCursor::KeepAnchor);
    edit.removeSelectedText();
    const QTextBlock landed = document()->findBlock(start);
    selectRange(*this, landed.position() + std::min(column, landed.length() - 1));
}

void CodeEditor::moveLines(int direction)
{
    if (isReadOnly()) {
        return;
    }

    const auto [first, last] = selectedLines();
    const QTextBlock neighbor = direction < 0 ? first.previous() : last.next();

    if (!neighbor.isValid()) {
        return;
    }

    // Plain positions: a QTextCursor copy would follow the edit below.
    const int anchor = textCursor().anchor();
    const int position = textCursor().position();

    const QString lines = linesText(first, last);
    const QString other = neighbor.text();
    const QTextBlock top = direction < 0 ? neighbor : first;
    const QTextBlock bottom = direction < 0 ? last : neighbor;

    // The neighbor and the lines rewritten in their new order (one undo
    // step); the selection moves by the neighbor's line.
    QTextCursor edit(document());
    edit.setPosition(top.position());
    edit.setPosition(lineEnd(bottom), QTextCursor::KeepAnchor);
    edit.insertText(direction < 0 ? lines + QLatin1Char('\n') + other : other + QLatin1Char('\n') + lines);

    const auto shift = static_cast<int>(direction < 0 ? -(other.size() + 1) : other.size() + 1);
    selectRange(*this, anchor + shift, position + shift);
}

void CodeEditor::duplicateLines(int direction)
{
    if (isReadOnly()) {
        return;
    }

    const auto [first, last] = selectedLines();
    // Plain positions: a QTextCursor copy would follow the edit below.
    const int anchor = textCursor().anchor();
    const int position = textCursor().position();

    const QString lines = linesText(first, last);

    // The copy goes below the lines; going down, the selection follows it.
    QTextCursor edit(document());
    edit.setPosition(lineEnd(last));
    edit.insertText(QLatin1Char('\n') + lines);

    const auto shift = static_cast<int>(direction < 0 ? 0 : lines.size() + 1);
    selectRange(*this, anchor + shift, position + shift);
}

void CodeEditor::copyLines(bool cut)
{
    if (cut && isReadOnly()) {
        return;
    }

    const auto [first, last] = selectedLines();
    auto clip = std::make_unique<QMimeData>();
    clip->setText(linesText(first, last) + QLatin1Char('\n'));
    clip->setData(kWholeLinesFormat, QByteArrayLiteral("1"));

    // The clipboard takes ownership.
    QGuiApplication::clipboard()->setMimeData(clip.release());

    if (cut) {
        deleteLines();
    }
}

void CodeEditor::insertFromMimeData(const QMimeData* source)
{
    // Whole lines (copied with nothing selected) go above the cursor's line,
    // which keeps its column, as in VS Code.
    if (source->hasFormat(kWholeLinesFormat) && source->hasText() && !textCursor().hasSelection() && !isReadOnly()) {
        const QTextCursor current = textCursor();
        const int column = current.positionInBlock();
        QTextCursor edit(current.block());
        edit.insertText(source->text());
        selectRange(*this, edit.position() + column);
        ensureCursorVisible();
        return;
    }

    QPlainTextEdit::insertFromMimeData(source);
}

bool CodeEditor::lineCommandKey(QKeyEvent* event)
{
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const int key = event->key();

    // Shift+Delete is checked by hand as well: not every platform theme maps
    // it to Cut. With a selection these are the usual copy and cut; without
    // one they take the whole line.
    const bool cutKey = (key == Qt::Key_Delete && modifiers == Qt::ShiftModifier) || event->matches(QKeySequence::Cut);

    if (cutKey || event->matches(QKeySequence::Copy)) {
        if (!textCursor().hasSelection()) {
            copyLines(cutKey);
        } else if (cutKey) {
            cut();
        } else {
            copy();
        }

        return true;
    }

    if (key == Qt::Key_K && modifiers == (Qt::ControlModifier | Qt::ShiftModifier)) {
        deleteLines();
        return true;
    }

    if (key != Qt::Key_Up && key != Qt::Key_Down) {
        return false;
    }

    const int direction = key == Qt::Key_Up ? -1 : 1;

    if (modifiers == Qt::AltModifier) {
        moveLines(direction);
        return true;
    }

    if (modifiers == (Qt::AltModifier | Qt::ShiftModifier)) {
        duplicateLines(direction);
        return true;
    }

    return false;
}

bool CodeEditor::findText(const QString& text, FindStep step)
{
    if (text.isEmpty()) {
        return false;
    }

    const QTextCursor current = textCursor();
    const bool backward = step == FindStep::Previous;
    const QTextDocument::FindFlags flags = backward ? QTextDocument::FindBackward : QTextDocument::FindFlags();
    QTextCursor from(document());
    from.setPosition(step == FindStep::Next ? current.selectionEnd() : current.selectionStart());
    QTextCursor found = document()->find(text, from, flags);

    // Wrap around to the other end.
    if (found.isNull()) {
        QTextCursor end(document());
        end.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
        found = document()->find(text, end, flags);
    }

    if (found.isNull()) {
        return false;
    }

    setTextCursor(found);
    centerCursor();
    return true;
}

int CodeEditor::gutterWidth() const
{
    const int digits = static_cast<int>(QString::number(std::max(blockCount(), 99)).size());

    // Room for the problem dot on the left.
    return (kGutterPadding * 2) + 8 + (fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits);
}

void CodeEditor::updateGutterWidth()
{
    setViewportMargins(gutterWidth(), 0, 0, 0);
}

void CodeEditor::updateGutter(const QRect& rect, int dy)
{
    if (dy != 0) {
        m_gutter->scroll(0, dy);
    } else {
        m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
    }

    if (rect.contains(viewport()->rect())) {
        updateGutterWidth();
    }
}

void CodeEditor::resizeEvent(QResizeEvent* event)
{
    QPlainTextEdit::resizeEvent(event);
    const QRect area = contentsRect();
    m_gutter->setGeometry(QRect(area.left(), area.top(), gutterWidth(), area.height()));
}

void CodeEditor::paintGutter(QPaintEvent* event)
{
    QPainter painter(m_gutter);
    painter.fillRect(event->rect(), theme::color(theme::kBgTerminal));
    painter.setRenderHint(QPainter::Antialiasing);
    const int currentLine = textCursor().blockNumber();
    QTextBlock block = firstVisibleBlock();
    auto top = static_cast<int>(std::lround(blockBoundingGeometry(block).translated(contentOffset()).top()));

    while (block.isValid() && top <= event->rect().bottom()) {
        const auto height = static_cast<int>(std::lround(blockBoundingRect(block).height()));
        const int line = block.blockNumber() + 1;

        if (block.isVisible() && top + height >= event->rect().top()) {
            // The most severe problem on the line gets a dot.
            std::optional<config::Severity> worst;

            for (const config::Diagnostic& diagnostic : m_diagnostics) {
                if (diagnostic.line == line && (!worst || diagnostic.severity < *worst)) {
                    worst = diagnostic.severity;
                }
            }

            if (worst && *worst != config::Severity::Hint) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme::color(severityColor(*worst)));
                painter.drawEllipse(QPointF(kGutterPadding, top + (height / 2.0)), 3, 3);
            }

            painter.setPen(theme::color(block.blockNumber() == currentLine ? theme::kText : theme::kTextMuted));
            painter.drawText(QRect(0, top, m_gutter->width() - kGutterPadding, height), Qt::AlignRight | Qt::AlignVCenter, QString::number(line));
        }

        block = block.next();
        top += height;
    }
}

void CodeEditor::updateSelections()
{
    QList<QTextEdit::ExtraSelection> selections;

    if (!isReadOnly() || hasFocus()) {
        QTextEdit::ExtraSelection current;
        current.format.setBackground(theme::color(theme::kBgHover));
        current.format.setProperty(QTextFormat::FullWidthSelection, true);
        current.cursor = textCursor();
        current.cursor.clearSelection();
        selections.append(current);
    }

    for (const config::Diagnostic& diagnostic : m_diagnostics) {
        const auto [start, end] = range(diagnostic);
        QTextEdit::ExtraSelection mark;
        mark.cursor = QTextCursor(document());
        mark.cursor.setPosition(start);
        mark.cursor.setPosition(end, QTextCursor::KeepAnchor);
        const bool hint = diagnostic.severity == config::Severity::Hint;
        mark.format.setUnderlineStyle(hint ? QTextCharFormat::DotLine : QTextCharFormat::WaveUnderline);
        mark.format.setUnderlineColor(theme::color(severityColor(diagnostic.severity)));
        selections.append(mark);
    }

    setExtraSelections(selections);
    m_gutter->update();
}

void CodeEditor::setCompletionProvider(CompletionProvider provider)
{
    m_completionProvider = std::move(provider);
    closeCompletion();
}

void CodeEditor::scheduleCompletion(bool explicitly)
{
    m_pendingExplicit = explicitly;
    m_completionTimer->start();
}

void CodeEditor::flushCompletion()
{
    if (m_completionTimer->isActive()) {
        m_completionTimer->stop();
        refreshCompletion(m_pendingExplicit);
    }
}

std::vector<CompletionItem> CodeEditor::completionItems()
{
    flushCompletion();
    return m_completion->isVisible() ? m_completion->items() : std::vector<CompletionItem>{};
}

int CodeEditor::completionIndex()
{
    flushCompletion();
    return m_completion->isVisible() ? m_completion->index() : -1;
}

void CodeEditor::refreshCompletion(bool explicitly)
{
    if (!m_completionProvider || isReadOnly()) {
        closeCompletion();
        return;
    }

    const int position = textCursor().position();
    std::optional<Completion> found = m_completionProvider(toPlainText(), position, explicitly);

    if (!found || found->items.empty() || textCursor().hasSelection()) {
        closeCompletion();
        return;
    }

    m_completionStart = found->start;
    m_completionExplicit = explicitly;
    m_completion->setItems(std::move(found->items));

    // Under the start of the typed text, or above the line when there is no
    // room below; kept inside the editor.
    QTextCursor start = textCursor();
    start.setPosition(std::clamp(m_completionStart, 0, position));
    const QRect line = cursorRect(start).translated(viewport()->pos());
    const QRect area = contentsRect();
    int y = line.bottom() + 2;

    if (y + m_completion->height() > area.bottom() && line.top() - m_completion->height() - 2 >= area.top()) {
        y = line.top() - m_completion->height() - 2;
    }

    const int x = std::clamp(line.left() - CompletionList::kPadding * 3, area.left(), std::max(area.left(), area.right() - m_completion->width()));
    m_completion->move(x, y);
    m_completion->show();
    m_completion->raise();
}

void CodeEditor::closeCompletion()
{
    m_completionTimer->stop();
    m_completion->hide();
    m_completionExplicit = false;
}

void CodeEditor::acceptCompletion(int index)
{
    // The list as shown (not completionItems(): a pending refresh would
    // change the rows under a click made on this one).
    m_completionTimer->stop();
    const std::vector<CompletionItem> items = m_completion->isVisible() ? m_completion->items() : std::vector<CompletionItem>{};

    if (index < 0 || std::cmp_greater_equal(index, items.size())) {
        return;
    }

    closeCompletion();

    // The choice replaces what was typed; the string is closed (unless a
    // quote follows already) and the cursor goes after it.
    QTextCursor cursor = textCursor();
    const int end = cursor.position();
    cursor.beginEditBlock();
    cursor.setPosition(std::clamp(m_completionStart, 0, end));
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.insertText(items.at(static_cast<std::size_t>(index)).insert);

    if (document()->characterAt(cursor.position()) == QLatin1Char('"')) {
        cursor.movePosition(QTextCursor::NextCharacter);
    } else {
        cursor.insertText(QStringLiteral("\""));
    }

    cursor.endEditBlock();
    setTextCursor(cursor);

    // setTextCursor's position change mustn't reopen it.
    closeCompletion();
}

void CodeEditor::focusOutEvent(QFocusEvent* event)
{
    closeCompletion();
    QPlainTextEdit::focusOutEvent(event);
}

void CodeEditor::keyPressEvent(QKeyEvent* event)
{
    const bool control = event->modifiers().testFlag(Qt::ControlModifier);

    if (control && event->key() == Qt::Key_Space) {
        refreshCompletion(true);
        event->accept();
        return;
    }

    // A key the list may take acts on the list of the text as it is now.
    switch (event->key()) {
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Tab:
        flushCompletion();
        break;
    case Qt::Key_Escape:
        // Nothing opens after Escape (an open list is closed below).
        m_completionTimer->stop();
        break;
    default:
        break;
    }

    // Line commands (Alt+Up/Down included) win over the open list.
    if (lineCommandKey(event)) {
        closeCompletion();
        event->accept();
        return;
    }

    // The open list takes the keys that move through it or choose.
    if (m_completion->isVisible()) {
        switch (event->key()) {
        case Qt::Key_Up:
            m_completion->moveHighlight(-1);
            return;
        case Qt::Key_Down:
            m_completion->moveHighlight(1);
            return;
        case Qt::Key_PageUp:
            m_completion->moveHighlight(-CompletionList::kVisibleRows);
            return;
        case Qt::Key_PageDown:
            m_completion->moveHighlight(CompletionList::kVisibleRows);
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Tab:
            acceptCompletion(m_completion->index());
            return;
        case Qt::Key_Escape:
            closeCompletion();
            return;
        default:
            break;
        }
    }

    // Ctrl+/ toggles comments. Shift is allowed because some layouts only
    // type '/' with it (Shift+7 on Spanish and German ones).
    if (event->key() == Qt::Key_Slash && event->modifiers().testFlag(Qt::ControlModifier) && !isReadOnly()) {
        toggleComment();
        event->accept();
        return;
    }

    QPlainTextEdit::keyPressEvent(event);

    // Typing (or erasing) asks for choices; other keys leave the list to
    // the cursor's moves.
    const bool typed = !event->text().isEmpty() && event->text().front().isPrint() && !control;

    if (typed || event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete) {
        scheduleCompletion(m_completion->isVisible() && m_completionExplicit);
    }
}

void CodeEditor::mouseMoveEvent(QMouseEvent* event)
{
    // While a drag-selection has the pointer outside the text, Qt scrolls on a
    // timer and extends the selection with a mouse move it makes up at
    // QCursor::pos(). On Wayland that position is relative to whichever of
    // our windows the pointer entered last, so once the button is released
    // over another Matute window (the main window, beside the settings) a
    // tick that fires before the release is delivered reads that window's
    // coordinates as ours and the selection jumps there. Those made-up moves
    // (not spontaneous) are replayed at the last position the pointer really
    // reported instead: the same thing while the drag goes on, and harmless
    // after it.
    if (event->spontaneous()) {
        m_dragPosition = event->position();
        m_dragGlobalPosition = event->globalPosition();
        QPlainTextEdit::mouseMoveEvent(event);
        return;
    }

    QMouseEvent replay(
        QEvent::MouseMove,
        m_dragPosition,
        viewport()->mapTo(window(), m_dragPosition),
        m_dragGlobalPosition,
        event->button(),
        event->buttons(),
        event->modifiers()
    );

    QPlainTextEdit::mouseMoveEvent(&replay);
}

bool CodeEditor::event(QEvent* event)
{
    // While the list is open its keys (and Ctrl+Space) reach keyPressEvent
    // before any window shortcut (Escape, Enter in the search fields' bars).
    if (event->type() == QEvent::ShortcutOverride) {
        const auto* key = dynamic_cast<QKeyEvent*>(event);

        // Enter or Tab right after typing: the list those keys act on.
        if (key != nullptr && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Tab || key->key() == Qt::Key_Up || key->key() == Qt::Key_Down)) {
            flushCompletion();
        }

        const bool listKey = key != nullptr && m_completion->isVisible()
            && (key->key() == Qt::Key_Escape || key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Tab
                || key->key() == Qt::Key_Up || key->key() == Qt::Key_Down);
        const bool askKey = key != nullptr && key->key() == Qt::Key_Space && key->modifiers().testFlag(Qt::ControlModifier) && m_completionProvider;

        if (listKey || askKey) {
            event->accept();
            return true;
        }
    }

    // Hovering a marked range shows its message.
    if (auto* help = dynamic_cast<QHelpEvent*>(event); help != nullptr && event->type() == QEvent::ToolTip) {
        const QPoint point = help->pos() - QPoint(viewportMargins().left(), viewportMargins().top());
        const config::Diagnostic* diagnostic = diagnosticAt(cursorForPosition(point).position());

        if (diagnostic != nullptr) {
            QToolTip::showText(help->globalPos(), diagnostic->message.toHtmlEscaped(), this);
        } else {
            QToolTip::hideText();
        }

        return true;
    }

    return QPlainTextEdit::event(event);
}

} // namespace matute::client
