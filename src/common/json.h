#pragma once

// A small JSON reader and writer, shared by the app and the backend.

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0;
    std::string string;
    std::vector<Value> items;                            // Array elements.
    std::vector<std::pair<std::string, Value>> members;  // Object members.

    Value() = default;
    Value(bool b) : type(Type::Bool), boolean(b) {}
    Value(double n) : type(Type::Number), number(n) {}
    Value(int n) : type(Type::Number), number(n) {}
    Value(long long n) : type(Type::Number), number(static_cast<double>(n)) {}
    Value(const char* s) : type(Type::String), string(s) {}
    Value(std::string s) : type(Type::String), string(std::move(s)) {}
    static Value array() { Value v; v.type = Type::Array; return v; }
    static Value object() { Value v; v.type = Type::Object; return v; }

    // Missing members and wrong types read as empty, so callers need no checks.
    const Value& operator[](std::string_view key) const {
        static const Value none;
        for (const auto& member : members)
            if (member.first == key) return member.second;
        return none;
    }
    const std::string& str() const { return string; }
    bool truth() const { return type == Type::Bool && boolean; }
    long long integer() const { return type == Type::Number ? static_cast<long long>(number) : 0; }

    Value& set(std::string key, Value value) {
        type = Type::Object;
        for (auto& member : members)
            if (member.first == key) return member.second = std::move(value), *this;
        members.emplace_back(std::move(key), std::move(value));
        return *this;
    }
    Value& add(Value value) {
        type = Type::Array;
        items.push_back(std::move(value));
        return *this;
    }
};

namespace detail {

struct Parser {
    const char* p;
    const char* end;
    bool ok = true;

    void space() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    }
    bool eat(char c) {
        space();
        if (p < end && *p == c) return ++p, true;
        return false;
    }
    unsigned hex4() {
        unsigned code = 0;
        for (int i = 0; i < 4 && p < end; ++i, ++p) {
            const char c = *p;
            code = code * 16 + (c >= '0' && c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
        }
        return code;
    }
    static void utf8(std::string& out, unsigned code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 63));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 63));
            out += static_cast<char>(0x80 | (code & 63));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 63));
            out += static_cast<char>(0x80 | ((code >> 6) & 63));
            out += static_cast<char>(0x80 | (code & 63));
        }
    }
    std::string string() {
        std::string out;
        while (p < end && *p != '"') {
            const char* run = p;
            while (p < end && *p != '"' && *p != '\\') ++p;
            out.append(run, p);
            if (p >= end || *p == '"') break;
            if (++p >= end) break;
            const char c = *p++;
            if (c == 'n') out += '\n';
            else if (c == 't') out += '\t';
            else if (c == 'r') out += '\r';
            else if (c == 'b' || c == 'f') out += ' ';
            else if (c == 'u') {
                unsigned code = hex4();
                if (code >= 0xD800 && code < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    p += 2;
                    code = 0x10000 + ((code - 0xD800) << 10) + (hex4() - 0xDC00);
                }
                utf8(out, code >= 0xD800 && code < 0xE000 ? 0xFFFD : code);
            } else out += c;
        }
        if (p < end) ++p; else ok = false;
        return out;
    }
    Value value(int depth) {
        space();
        if (p >= end || depth > 64) return ok = false, Value();
        if (*p == '"') { ++p; return Value(string()); }
        if (*p == '{') {
            ++p;
            Value object = Value::object();
            if (eat('}')) return object;
            do {
                if (!eat('"')) return ok = false, object;
                std::string key = string();
                if (!eat(':')) return ok = false, object;
                object.members.emplace_back(std::move(key), value(depth + 1));
            } while (ok && eat(','));
            if (!eat('}')) ok = false;
            return object;
        }
        if (*p == '[') {
            ++p;
            Value array = Value::array();
            if (eat(']')) return array;
            do array.items.push_back(value(depth + 1));
            while (ok && eat(','));
            if (!eat(']')) ok = false;
            return array;
        }
        const std::string_view rest(p, static_cast<size_t>(end - p));
        if (rest.starts_with("true")) return p += 4, Value(true);
        if (rest.starts_with("false")) return p += 5, Value(false);
        if (rest.starts_with("null")) return p += 4, Value();
        const char* start = p;
        while (p < end && (*p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E' ||
                           (*p >= '0' && *p <= '9')))
            ++p;
        if (p == start) return ok = false, Value();
        return Value(std::strtod(std::string(start, p).c_str(), nullptr));
    }
};

inline void quote(std::string& out, const std::string& s) {
    out += '"';
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\', out += c;
        else if (c == '\n') out += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", c);
            out += buffer;
        } else out += c;
    }
    out += '"';
}

inline void write(std::string& out, const Value& v) {
    switch (v.type) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.boolean ? "true" : "false"; break;
        case Value::Type::Number: {
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "%.15g", v.number);
            out += buffer;
            break;
        }
        case Value::Type::String: quote(out, v.string); break;
        case Value::Type::Array:
            out += '[';
            for (size_t i = 0; i < v.items.size(); ++i) {
                if (i) out += ',';
                write(out, v.items[i]);
            }
            out += ']';
            break;
        case Value::Type::Object:
            out += '{';
            for (size_t i = 0; i < v.members.size(); ++i) {
                if (i) out += ',';
                quote(out, v.members[i].first);
                out += ':';
                write(out, v.members[i].second);
            }
            out += '}';
            break;
    }
}

}  // namespace detail

// Returns null for text that is not one complete JSON value.
inline Value parse(std::string_view text) {
    detail::Parser parser{text.data(), text.data() + text.size()};
    Value value = parser.value(0);
    parser.space();
    return parser.ok && parser.p == parser.end ? value : Value();
}

inline std::string dump(const Value& value) {
    std::string out;
    detail::write(out, value);
    return out;
}

}  // namespace json
