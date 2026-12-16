// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/code_editor.h"

#include "client/theme.h"

#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTextBlock>
#include <QToolTip>

#include <algorithm>
#include <limits>

namespace matute::client {

namespace {

// Pixel size of the editor text and the gutter's side padding.
constexpr int kEditorTextPx = 13;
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
{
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
    const QTextBlock first = document()->findBlock(current.selectionStart());
    QTextBlock last = document()->findBlock(current.selectionEnd());

    // A selection ending at the start of a line doesn't take that line.
    if (current.hasSelection() && last != first && current.selectionEnd() == last.position()) {
        last = last.previous();
    }

    const int lastNumber = last.blockNumber();

    const auto forEachLine = [&first, lastNumber](auto run) {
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

void CodeEditor::keyPressEvent(QKeyEvent* event)
{
    // Ctrl+/ toggles comments. Shift is allowed because some layouts only
    // type '/' with it (Shift+7 on Spanish and German ones).
    if (event->key() == Qt::Key_Slash && event->modifiers().testFlag(Qt::ControlModifier) && !isReadOnly()) {
        toggleComment();
        event->accept();
        return;
    }

    QPlainTextEdit::keyPressEvent(event);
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
