// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/json_document.h"


#include <algorithm>
#include <optional>

namespace matute::ctl::json {

namespace {

// Recursive descent over a byte view, by index (no pointer arithmetic).
class Parser {
public:
    explicit Parser(QByteArrayView text)
        : m_text(text)
    {
    }

    std::expected<Value, ParseError> document()
    {
        skipWhitespace();
        auto value = parseValue(0);

        if (!value) {
            return value;
        }

        skipWhitespace();

        if (m_pos != m_text.size()) {
            return fail(QStringLiteral("unexpected text after the JSON value"));
        }

        return value;
    }

private:
    [[nodiscard]] bool atEnd() const { return m_pos >= m_text.size(); }
    [[nodiscard]] char peek() const { return atEnd() ? '\0' : m_text.at(m_pos); }

    std::unexpected<ParseError> fail(const QString& message) const
    {
        const qsizetype line = m_text.first(std::min(m_pos, m_text.size())).count('\n') + 1;
        return std::unexpected(ParseError{message, static_cast<int>(line)});
    }

    void skipWhitespace()
    {
        while (!atEnd()) {
            const char c = peek();

            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                return;
            }

            ++m_pos;
        }
    }

    bool consume(QByteArrayView word)
    {
        if (m_text.sliced(m_pos).startsWith(word)) {
            m_pos += word.size();
            return true;
        }

        return false;
    }

    std::expected<Value, ParseError> parseValue(int depth)
    {
        if (depth >= kMaxDepth) {
            return fail(QStringLiteral("nested too deeply"));
        }

        switch (peek()) {
        case '{':
            return parseObject(depth);
        case '[':
            return parseArray(depth);
        case '"': {
            auto text = parseString();

            if (!text) {
                return std::unexpected(text.error());
            }

            return Value{std::move(*text)};
        }
        case 't':
            if (consume("true")) {
                return Value{true};
            }

            break;
        case 'f':
            if (consume("false")) {
                return Value{false};
            }

            break;
        case 'n':
            if (consume("null")) {
                return Value{nullptr};
            }

            break;
        default:
            if (peek() == '-' || (peek() >= '0' && peek() <= '9')) {
                return parseNumber();
            }

            break;
        }

        return fail(atEnd() ? QStringLiteral("unexpected end of file") : QStringLiteral("unexpected character"));
    }

    std::expected<Value, ParseError> parseObject(int depth)
    {
        ++m_pos;
        Object object;
        skipWhitespace();

        if (peek() == '}') {
            ++m_pos;
            return Value{std::move(object)};
        }

        while (true) {
            skipWhitespace();

            if (peek() != '"') {
                return fail(QStringLiteral("expected a member name"));
            }

            auto key = parseString();

            if (!key) {
                return std::unexpected(key.error());
            }

            skipWhitespace();

            if (peek() != ':') {
                return fail(QStringLiteral("expected ':'"));
            }

            ++m_pos;
            skipWhitespace();
            auto value = parseValue(depth + 1);

            if (!value) {
                return value;
            }

            object.push_back(Member{std::move(*key), std::move(*value)});
            skipWhitespace();

            if (peek() == ',') {
                ++m_pos;
                continue;
            }

            if (peek() == '}') {
                ++m_pos;
                return Value{std::move(object)};
            }

            return fail(QStringLiteral("expected ',' or '}'"));
        }
    }

    std::expected<Value, ParseError> parseArray(int depth)
    {
        ++m_pos;
        Array array;
        skipWhitespace();

        if (peek() == ']') {
            ++m_pos;
            return Value{std::move(array)};
        }

        while (true) {
            skipWhitespace();
            auto value = parseValue(depth + 1);

            if (!value) {
                return value;
            }

            array.push_back(std::move(*value));
            skipWhitespace();

            if (peek() == ',') {
                ++m_pos;
                continue;
            }

            if (peek() == ']') {
                ++m_pos;
                return Value{std::move(array)};
            }

            return fail(QStringLiteral("expected ',' or ']'"));
        }
    }

    // Four hex digits after \u.
    std::optional<char32_t> hex4()
    {
        if (m_pos + 4 > m_text.size()) {
            return std::nullopt;
        }

        char32_t out = 0;

        for (int i = 0; i < 4; ++i) {
            const char c = m_text.at(m_pos++);
            out <<= 4U;

            if (c >= '0' && c <= '9') {
                out |= static_cast<char32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                out |= static_cast<char32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                out |= static_cast<char32_t>(c - 'A' + 10);
            } else {
                return std::nullopt;
            }
        }

        return out;
    }

    // The code point of a \u escape, joining a surrogate pair. Lone
    // surrogates become U+FFFD.
    std::optional<char32_t> unicodeEscape()
    {
        const auto first = hex4();

        if (!first) {
            return std::nullopt;
        }

        if (*first < 0xD800 || *first > 0xDFFF) {
            return first;
        }

        if (*first <= 0xDBFF && m_text.sliced(m_pos).startsWith("\\u")) {
            const qsizetype mark = m_pos;
            m_pos += 2;
            const auto second = hex4();

            if (!second) {
                return std::nullopt;
            }

            if (*second >= 0xDC00 && *second <= 0xDFFF) {
                return 0x10000 + ((*first - 0xD800) << 10U) + (*second - 0xDC00);
            }

            // Not a low surrogate: leave it to be read as its own escape.
            m_pos = mark;
        }

        return U'�';
    }

    std::expected<QString, ParseError> parseString()
    {
        ++m_pos;
        QString out;
        qsizetype runStart = m_pos;

        // Raw bytes between escapes are decoded as one UTF-8 run.
        const auto flushRun = [&]() -> bool {
            const QByteArrayView run = m_text.sliced(runStart, m_pos - runStart);

            if (!run.isValidUtf8()) {
                return false;
            }

            out.append(QString::fromUtf8(run));
            return true;
        };

        while (true) {
            if (atEnd()) {
                return fail(QStringLiteral("unterminated string"));
            }

            const char c = peek();

            if (c == '"') {
                if (!flushRun()) {
                    return fail(QStringLiteral("invalid UTF-8 in a string"));
                }

                ++m_pos;
                return out;
            }

            if (static_cast<unsigned char>(c) < 0x20) {
                return fail(QStringLiteral("control character in a string"));
            }

            if (c != '\\') {
                ++m_pos;
                continue;
            }

            if (!flushRun()) {
                return fail(QStringLiteral("invalid UTF-8 in a string"));
            }

            ++m_pos;
            const char escape = peek();
            ++m_pos;

            switch (escape) {
            case '"':
                out.append(QLatin1Char('"'));
                break;
            case '\\':
                out.append(QLatin1Char('\\'));
                break;
            case '/':
                out.append(QLatin1Char('/'));
                break;
            case 'b':
                out.append(QLatin1Char('\b'));
                break;
            case 'f':
                out.append(QLatin1Char('\f'));
                break;
            case 'n':
                out.append(QLatin1Char('\n'));
                break;
            case 'r':
                out.append(QLatin1Char('\r'));
                break;
            case 't':
                out.append(QLatin1Char('\t'));
                break;
            case 'u': {
                const auto code = unicodeEscape();

                if (!code) {
                    return fail(QStringLiteral("invalid \\u escape"));
                }

                out.append(QString::fromUcs4(&*code, 1));
                break;
            }
            default:
                return fail(QStringLiteral("invalid escape"));
            }

            runStart = m_pos;
        }
    }

    // RFC 8259 number grammar; the text is kept as written.
    std::expected<Value, ParseError> parseNumber()
    {
        const qsizetype start = m_pos;

        const auto digits = [this] {
            const qsizetype from = m_pos;

            while (peek() >= '0' && peek() <= '9') {
                ++m_pos;
            }

            return m_pos > from;
        };

        if (peek() == '-') {
            ++m_pos;
        }

        if (peek() == '0') {
            ++m_pos;
        } else if (!digits()) {
            return fail(QStringLiteral("invalid number"));
        }

        if (peek() == '.') {
            ++m_pos;

            if (!digits()) {
                return fail(QStringLiteral("invalid number"));
            }
        }

        if (peek() == 'e' || peek() == 'E') {
            ++m_pos;

            if (peek() == '+' || peek() == '-') {
                ++m_pos;
            }

            if (!digits()) {
                return fail(QStringLiteral("invalid number"));
            }
        }

        return Value{Number{QString::fromLatin1(m_text.sliced(start, m_pos - start))}};
    }

    QByteArrayView m_text;
    qsizetype m_pos = 0;
};

// The escape for a UTF-16 unit, or null if it is written as is.
QByteArray escapeFor(char16_t code)
{
    switch (code) {
    case u'"':
        return "\\\"";
    case u'\\':
        return "\\\\";
    case u'\b':
        return "\\b";
    case u'\f':
        return "\\f";
    case u'\n':
        return "\\n";
    case u'\r':
        return "\\r";
    case u'\t':
        return "\\t";
    default:
        break;
    }

    if (code < 0x20) {
        return QStringLiteral("\\u%1").arg(static_cast<int>(code), 4, 16, QLatin1Char('0')).toLatin1();
    }

    return {};
}

void writeString(QByteArray& out, const QString& text)
{
    out.append('"');
    qsizetype runStart = 0;

    // Unescaped runs are converted as a whole so surrogate pairs stay intact.
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QByteArray escape = escapeFor(text.at(i).unicode());

        if (escape.isNull()) {
            continue;
        }

        out.append(QStringView(text).sliced(runStart, i - runStart).toUtf8());
        out.append(escape);
        runStart = i + 1;
    }

    out.append(QStringView(text).sliced(runStart).toUtf8());
    out.append('"');
}

void writeValue(QByteArray& out, const Value& value, int indent)
{
    const auto newline = [&out](int level) {
        out.append('\n');
        out.append(QByteArray(qsizetype{2} * level, ' '));
    };

    if (std::holds_alternative<std::nullptr_t>(value.data)) {
        out.append("null");
    } else if (const auto* flag = std::get_if<bool>(&value.data)) {
        out.append(*flag ? "true" : "false");
    } else if (const auto* number = std::get_if<Number>(&value.data)) {
        out.append(number->text.toLatin1());
    } else if (const auto* text = std::get_if<QString>(&value.data)) {
        writeString(out, *text);
    } else if (const Array* array = value.array()) {
        if (array->empty()) {
            out.append("[]");
            return;
        }

        out.append('[');

        for (std::size_t i = 0; i < array->size(); ++i) {
            newline(indent + 1);
            writeValue(out, (*array)[i], indent + 1);

            if (i + 1 < array->size()) {
                out.append(',');
            }
        }

        newline(indent);
        out.append(']');
    } else if (const Object* object = value.object()) {
        if (object->empty()) {
            out.append("{}");
            return;
        }

        out.append('{');

        for (std::size_t i = 0; i < object->size(); ++i) {
            newline(indent + 1);
            writeString(out, (*object)[i].key);
            out.append(": ");
            writeValue(out, (*object)[i].value, indent + 1);

            if (i + 1 < object->size()) {
                out.append(',');
            }
        }

        newline(indent);
        out.append('}');
    }
}

} // namespace

Value* find(Object& object, QStringView key)
{
    const auto it = std::ranges::find_if(object, [key](const Member& member) {
        return member.key == key;
    });

    return it == object.end() ? nullptr : &it->value;
}

const Value* find(const Object& object, QStringView key)
{
    const auto it = std::ranges::find_if(object, [key](const Member& member) {
        return member.key == key;
    });

    return it == object.end() ? nullptr : &it->value;
}

Value& findOrAppend(Object& object, QStringView key)
{
    if (Value* existing = find(object, key)) {
        return *existing;
    }

    object.push_back(Member{key.toString(), Value{}});
    return object.back().value;
}

bool remove(Object& object, QStringView key)
{
    return std::erase_if(object, [key](const Member& member) {
               return member.key == key;
           })
        > 0;
}

std::expected<Value, ParseError> parse(QByteArrayView text)
{
    return Parser(text).document();
}

QByteArray serialize(const Value& value)
{
    QByteArray out;
    writeValue(out, value, 0);
    out.append('\n');
    return out;
}

} // namespace matute::ctl::json
