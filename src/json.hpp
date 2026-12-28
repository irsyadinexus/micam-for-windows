// Minimal JSON value, parser and serializer (UTF-8).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    static Json null() { return Json(); }
    static Json boolean(bool value) {
        Json j;
        j.type_ = Type::Bool;
        j.bool_ = value;
        return j;
    }
    static Json number(double value) {
        Json j;
        j.type_ = Type::Number;
        j.number_ = value;
        j.is_int_ = false;
        return j;
    }
    static Json integer(int64_t value) {
        Json j;
        j.type_ = Type::Number;
        j.number_ = static_cast<double>(value);
        j.int_ = value;
        j.is_int_ = true;
        return j;
    }
    static Json str(std::string value) {
        Json j;
        j.type_ = Type::String;
        j.string_ = std::move(value);
        return j;
    }
    static Json array() {
        Json j;
        j.type_ = Type::Array;
        return j;
    }
    static Json object() {
        Json j;
        j.type_ = Type::Object;
        return j;
    }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool as_bool(bool fallback = false) const { return is_bool() ? bool_ : fallback; }
    double as_number(double fallback = 0) const { return is_number() ? number_ : fallback; }
    int64_t as_int(int64_t fallback = 0) const {
        if (!is_number()) return fallback;
        return is_int_ ? int_ : static_cast<int64_t>(number_);
    }
    const std::string& as_string() const { return string_; }

    std::vector<Json>& items() { return array_; }
    const std::vector<Json>& items() const { return array_; }
    std::vector<std::pair<std::string, Json>>& members() { return object_; }
    const std::vector<std::pair<std::string, Json>>& members() const { return object_; }

    void push(Json value) {
        if (type_ != Type::Array) {
            type_ = Type::Array;
            array_.clear();
        }
        array_.push_back(std::move(value));
    }

    // Object access: set() replaces an existing key or appends a new one.
    Json& set(const std::string& key, Json value) {
        if (type_ != Type::Object) {
            type_ = Type::Object;
            object_.clear();
        }
        for (auto& member : object_) {
            if (member.first == key) {
                member.second = std::move(value);
                return member.second;
            }
        }
        object_.emplace_back(key, std::move(value));
        return object_.back().second;
    }
    Json& set(const std::string& key, const char* value) { return set(key, Json::str(value)); }
    Json& set(const std::string& key, const std::string& value) { return set(key, Json::str(value)); }
    Json& set(const std::string& key, bool value) { return set(key, Json::boolean(value)); }
    Json& set(const std::string& key, int value) { return set(key, Json::integer(value)); }
    Json& set(const std::string& key, int64_t value) { return set(key, Json::integer(value)); }
    Json& set(const std::string& key, size_t value) { return set(key, Json::integer(static_cast<int64_t>(value))); }

    const Json* find(const std::string& key) const {
        if (type_ != Type::Object) return nullptr;
        for (const auto& member : object_) {
            if (member.first == key) return &member.second;
        }
        return nullptr;
    }
    Json* find(const std::string& key) {
        if (type_ != Type::Object) return nullptr;
        for (auto& member : object_) {
            if (member.first == key) return &member.second;
        }
        return nullptr;
    }
    bool has(const std::string& key) const { return find(key) != nullptr; }

    std::string string_or(const std::string& key, const std::string& fallback = "") const {
        const Json* value = find(key);
        return value && value->is_string() ? value->string_ : fallback;
    }
    bool bool_or(const std::string& key, bool fallback = false) const {
        const Json* value = find(key);
        return value && value->is_bool() ? value->bool_ : fallback;
    }
    int64_t int_or(const std::string& key, int64_t fallback = 0) const {
        const Json* value = find(key);
        return value && value->is_number() ? value->as_int(fallback) : fallback;
    }

    std::string dump() const {
        std::string out;
        dump_to(out);
        return out;
    }

    static bool parse(const std::string& text, Json& out) {
        Parser parser{text, 0};
        try {
            parser.skip_ws();
            out = parser.parse_value(0);
            parser.skip_ws();
            return parser.pos == text.size();
        } catch (...) {
            return false;
        }
    }

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    bool is_int_ = false;
    double number_ = 0;
    int64_t int_ = 0;
    std::string string_;
    std::vector<Json> array_;
    std::vector<std::pair<std::string, Json>> object_;

    static void escape_to(const std::string& text, std::string& out) {
        out.push_back('"');
        for (unsigned char ch : text) {
            switch (ch) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (ch < 0x20) {
                        char buffer[8];
                        std::snprintf(buffer, sizeof(buffer), "\\u%04x", ch);
                        out += buffer;
                    } else {
                        out.push_back(static_cast<char>(ch));
                    }
            }
        }
        out.push_back('"');
    }

    void dump_to(std::string& out) const {
        switch (type_) {
            case Type::Null: out += "null"; break;
            case Type::Bool: out += bool_ ? "true" : "false"; break;
            case Type::Number:
                if (is_int_) {
                    out += std::to_string(int_);
                } else if (!std::isfinite(number_)) {
                    out += "null";
                } else {
                    char buffer[64];
                    std::snprintf(buffer, sizeof(buffer), "%.15g", number_);
                    out += buffer;
                }
                break;
            case Type::String: escape_to(string_, out); break;
            case Type::Array: {
                out.push_back('[');
                for (size_t i = 0; i < array_.size(); i++) {
                    if (i) out.push_back(',');
                    array_[i].dump_to(out);
                }
                out.push_back(']');
                break;
            }
            case Type::Object: {
                out.push_back('{');
                for (size_t i = 0; i < object_.size(); i++) {
                    if (i) out.push_back(',');
                    escape_to(object_[i].first, out);
                    out.push_back(':');
                    object_[i].second.dump_to(out);
                }
                out.push_back('}');
                break;
            }
        }
    }

    struct Parser {
        const std::string& text;
        size_t pos = 0;

        void skip_ws() {
            while (pos < text.size()) {
                char ch = text[pos];
                if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
                    pos++;
                } else {
                    break;
                }
            }
        }

        char peek() const {
            if (pos >= text.size()) throw std::runtime_error("eof");
            return text[pos];
        }

        void expect(char ch) {
            if (pos >= text.size() || text[pos] != ch) throw std::runtime_error("unexpected char");
            pos++;
        }

        Json parse_value(int depth) {
            if (depth > 64) throw std::runtime_error("too deep");
            skip_ws();
            char ch = peek();
            if (ch == '{') return parse_object(depth);
            if (ch == '[') return parse_array(depth);
            if (ch == '"') return Json::str(parse_string());
            if (ch == 't') {
                literal("true");
                return Json::boolean(true);
            }
            if (ch == 'f') {
                literal("false");
                return Json::boolean(false);
            }
            if (ch == 'n') {
                literal("null");
                return Json::null();
            }
            if (ch == '-' || (ch >= '0' && ch <= '9')) return parse_number();
            throw std::runtime_error("bad value");
        }

        void literal(const char* word) {
            size_t len = std::char_traits<char>::length(word);
            if (text.compare(pos, len, word) != 0) throw std::runtime_error("bad literal");
            pos += len;
        }

        static void append_utf8(std::string& out, uint32_t cp) {
            if (cp <= 0x7F) {
                out.push_back(static_cast<char>(cp));
            } else if (cp <= 0x7FF) {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp <= 0xFFFF) {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }

        uint32_t parse_hex4() {
            if (pos + 4 > text.size()) throw std::runtime_error("bad unicode escape");
            uint32_t value = 0;
            for (int i = 0; i < 4; i++) {
                char c = text[pos++];
                int digit;
                if (c >= '0' && c <= '9') digit = c - '0';
                else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
                else throw std::runtime_error("bad unicode escape");
                value = (value << 4) | static_cast<uint32_t>(digit);
            }
            return value;
        }

        std::string parse_string() {
            expect('"');
            std::string out;
            while (true) {
                if (pos >= text.size()) throw std::runtime_error("unterminated string");
                unsigned char ch = static_cast<unsigned char>(text[pos++]);
                if (ch == '"') break;
                if (ch == '\\') {
                    if (pos >= text.size()) throw std::runtime_error("bad escape");
                    char esc = text[pos++];
                    switch (esc) {
                        case '"': out.push_back('"'); break;
                        case '\\': out.push_back('\\'); break;
                        case '/': out.push_back('/'); break;
                        case 'b': out.push_back('\b'); break;
                        case 'f': out.push_back('\f'); break;
                        case 'n': out.push_back('\n'); break;
                        case 'r': out.push_back('\r'); break;
                        case 't': out.push_back('\t'); break;
                        case 'u': {
                            uint32_t cp = parse_hex4();
                            if (cp >= 0xD800 && cp <= 0xDBFF) {
                                if (pos + 2 <= text.size() && text[pos] == '\\' && text[pos + 1] == 'u') {
                                    pos += 2;
                                    uint32_t low = parse_hex4();
                                    if (low >= 0xDC00 && low <= 0xDFFF) {
                                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                                    } else {
                                        cp = 0xFFFD;
                                    }
                                } else {
                                    cp = 0xFFFD;
                                }
                            }
                            append_utf8(out, cp);
                            break;
                        }
                        default: throw std::runtime_error("bad escape");
                    }
                } else if (ch < 0x20) {
                    throw std::runtime_error("control char in string");
                } else {
                    out.push_back(static_cast<char>(ch));
                }
            }
            return out;
        }

        Json parse_number() {
            size_t start = pos;
            if (text[pos] == '-') pos++;
            size_t digits_start = pos;
            while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') pos++;
            if (pos == digits_start) throw std::runtime_error("bad number");
            bool is_float = false;
            if (pos < text.size() && text[pos] == '.') {
                is_float = true;
                pos++;
                size_t frac_start = pos;
                while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') pos++;
                if (pos == frac_start) throw std::runtime_error("bad number");
            }
            if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
                is_float = true;
                pos++;
                if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) pos++;
                size_t exp_start = pos;
                while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') pos++;
                if (pos == exp_start) throw std::runtime_error("bad number");
            }
            std::string token = text.substr(start, pos - start);
            if (!is_float) {
                char* end = nullptr;
                errno = 0;
                long long value = std::strtoll(token.c_str(), &end, 10);
                if (errno == 0 && end && *end == '\0') return Json::integer(static_cast<int64_t>(value));
            }
            char* end = nullptr;
            double value = std::strtod(token.c_str(), &end);
            if (!end || *end != '\0') throw std::runtime_error("bad number");
            return Json::number(value);
        }

        Json parse_array(int depth) {
            expect('[');
            Json arr = Json::array();
            skip_ws();
            if (peek() == ']') {
                pos++;
                return arr;
            }
            while (true) {
                arr.push(parse_value(depth + 1));
                skip_ws();
                char ch = peek();
                if (ch == ',') {
                    pos++;
                    continue;
                }
                if (ch == ']') {
                    pos++;
                    return arr;
                }
                throw std::runtime_error("bad array");
            }
        }

        Json parse_object(int depth) {
            expect('{');
            Json obj = Json::object();
            skip_ws();
            if (peek() == '}') {
                pos++;
                return obj;
            }
            while (true) {
                skip_ws();
                if (peek() != '"') throw std::runtime_error("bad key");
                std::string key = parse_string();
                skip_ws();
                expect(':');
                obj.set(key, parse_value(depth + 1));
                skip_ws();
                char ch = peek();
                if (ch == ',') {
                    pos++;
                    continue;
                }
                if (ch == '}') {
                    pos++;
                    return obj;
                }
                throw std::runtime_error("bad object");
            }
        }
    };
};
