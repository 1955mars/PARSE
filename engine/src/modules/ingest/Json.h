#pragma once
// Minimal, dependency-free JSON parser, private to the ingest lane. Parses the
// SceneArtifact (cameras.json) so engine-core stays laptop-testable without pulling in
// a JSON library for the M0 slice. Throws std::runtime_error on malformed input; the
// module catches it and returns a Result::err (errors never cross the module boundary).
#include <cstddef>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace engine::ingest::json {

struct Value;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value>;

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::shared_ptr<Array> arr;   // shared_ptr keeps Value usable while incomplete
    std::shared_ptr<Object> obj;

    bool is_object() const { return type == Type::Object; }
    bool is_array() const { return type == Type::Array; }

    // Object member access; throws if this isn't an object or the key is absent.
    const Value& at(const std::string& key) const {
        if (type != Type::Object) throw std::runtime_error("json: expected object");
        auto it = obj->find(key);
        if (it == obj->end()) throw std::runtime_error("json: missing key '" + key + "'");
        return it->second;
    }
    bool contains(const std::string& key) const {
        return type == Type::Object && obj->find(key) != obj->end();
    }
    const Array& as_array() const {
        if (type != Type::Array) throw std::runtime_error("json: expected array");
        return *arr;
    }
    double as_number() const {
        if (type != Type::Number) throw std::runtime_error("json: expected number");
        return num;
    }
    const std::string& as_string() const {
        if (type != Type::String) throw std::runtime_error("json: expected string");
        return str;
    }
};

namespace detail {

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    Value parse() {
        skip_ws();
        Value v = parse_value();
        skip_ws();
        if (i_ != s_.size()) throw std::runtime_error("json: trailing characters");
        return v;
    }

private:
    const std::string& s_;
    std::size_t i_ = 0;

    [[noreturn]] void fail(const char* what) const {
        throw std::runtime_error(std::string("json: ") + what);
    }
    char peek() const {
        if (i_ >= s_.size()) throw std::runtime_error("json: unexpected end of input");
        return s_[i_];
    }
    char get() {
        char c = peek();
        ++i_;
        return c;
    }
    void skip_ws() {
        while (i_ < s_.size()) {
            char c = s_[i_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++i_;
            else break;
        }
    }
    void expect(char c) {
        if (get() != c) fail("unexpected character");
    }

    Value parse_value() {
        skip_ws();
        char c = peek();
        switch (c) {
            case '{': return parse_object();
            case '[': return parse_array();
            case '"': { Value v; v.type = Value::Type::String; v.str = parse_string(); return v; }
            case 't': case 'f': return parse_bool();
            case 'n': return parse_null();
            default: return parse_number();
        }
    }

    Value parse_object() {
        expect('{');
        Value v;
        v.type = Value::Type::Object;
        v.obj = std::make_shared<Object>();
        skip_ws();
        if (peek() == '}') { ++i_; return v; }
        while (true) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            expect(':');
            (*v.obj)[key] = parse_value();
            skip_ws();
            char c = get();
            if (c == '}') break;
            if (c != ',') fail("expected ',' or '}' in object");
        }
        return v;
    }

    Value parse_array() {
        expect('[');
        Value v;
        v.type = Value::Type::Array;
        v.arr = std::make_shared<Array>();
        skip_ws();
        if (peek() == ']') { ++i_; return v; }
        while (true) {
            v.arr->push_back(parse_value());
            skip_ws();
            char c = get();
            if (c == ']') break;
            if (c != ',') fail("expected ',' or ']' in array");
        }
        return v;
    }

    std::string parse_string() {
        expect('"');
        std::string out;
        while (true) {
            char c = get();
            if (c == '"') break;
            if (c == '\\') {
                char e = get();
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 't': out.push_back('\t'); break;
                    case 'r': out.push_back('\r'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'u': {
                        // Minimal \uXXXX: only the ASCII range is needed for this schema.
                        if (i_ + 4 > s_.size()) fail("bad \\u escape");
                        int code = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = get();
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= (h - '0');
                            else if (h >= 'a' && h <= 'f') code |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') code |= (h - 'A' + 10);
                            else fail("bad \\u hex digit");
                        }
                        out.push_back(static_cast<char>(code & 0x7F));
                        break;
                    }
                    default: fail("bad string escape");
                }
            } else {
                out.push_back(c);
            }
        }
        return out;
    }

    Value parse_number() {
        std::size_t start = i_;
        if (peek() == '-') ++i_;
        while (i_ < s_.size()) {
            char c = s_[i_];
            if ((c >= '0' && c <= '9') || c == '+' || c == '-' ||
                c == '.' || c == 'e' || c == 'E') ++i_;
            else break;
        }
        if (i_ == start) fail("invalid number");
        Value v;
        v.type = Value::Type::Number;
        v.num = std::strtod(s_.c_str() + start, nullptr);
        return v;
    }

    Value parse_bool() {
        Value v;
        v.type = Value::Type::Bool;
        if (s_.compare(i_, 4, "true") == 0) { i_ += 4; v.b = true; }
        else if (s_.compare(i_, 5, "false") == 0) { i_ += 5; v.b = false; }
        else fail("invalid literal");
        return v;
    }

    Value parse_null() {
        if (s_.compare(i_, 4, "null") == 0) { i_ += 4; return Value{}; }
        fail("invalid literal");
    }
};

}  // namespace detail

inline Value parse(const std::string& text) {
    return detail::Parser(text).parse();
}

}  // namespace engine::ingest::json
