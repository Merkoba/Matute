// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <expected>
#include <variant>
#include <vector>

namespace matute::ctl::json {

// A JSON value that keeps object members in file order and numbers as their
// original text. QJsonObject sorts keys, which would reorder a user's
// settings.json on every edit; this type exists so `install-hooks` changes
// only what it means to change.
struct Value;
struct Member;

using Array = std::vector<Value>;
using Object = std::vector<Member>;

// A number kept as written ("1.50" stays "1.50"), already validated.
struct Number {
    QString text;

    friend bool operator==(const Number&, const Number&) = default;
};

struct Value {
    // Default-constructed: null (the first alternative). No initializer here:
    // it would instantiate the variant while Member is still incomplete.
    std::variant<std::nullptr_t, bool, Number, QString, Array, Object> data;

    [[nodiscard]] bool isObject() const { return std::holds_alternative<Object>(data); }
    [[nodiscard]] bool isArray() const { return std::holds_alternative<Array>(data); }
    [[nodiscard]] bool isString() const { return std::holds_alternative<QString>(data); }

    // The contained value, or null if it has another type.
    [[nodiscard]] Object* object() { return std::get_if<Object>(&data); }
    [[nodiscard]] const Object* object() const { return std::get_if<Object>(&data); }
    [[nodiscard]] Array* array() { return std::get_if<Array>(&data); }
    [[nodiscard]] const Array* array() const { return std::get_if<Array>(&data); }
    [[nodiscard]] const QString* string() const { return std::get_if<QString>(&data); }

    friend bool operator==(const Value&, const Value&) = default;
};

struct Member {
    QString key;
    Value value;

    friend bool operator==(const Member&, const Member&) = default;
};

// The first member named key, or null.
Value* find(Object& object, QStringView key);
const Value* find(const Object& object, QStringView key);

// The member named key, appended as null at the end if missing.
Value& findOrAppend(Object& object, QStringView key);

// Removes every member named key; returns whether one existed.
bool remove(Object& object, QStringView key);

struct ParseError {
    QString message;
    int line = 0;
};

// Maximum nesting depth accepted by parse().
inline constexpr int kMaxDepth = 256;

// Parses one JSON document (RFC 8259; whitespace around it allowed). Duplicate
// keys are kept as they are. Strings must be valid UTF-8.
std::expected<Value, ParseError> parse(QByteArrayView text);

// Writes value with 2-space indentation, like JSON.stringify(value, null, 2)
// (what Claude Code itself writes), plus a final newline.
QByteArray serialize(const Value& value);

} // namespace matute::ctl::json
