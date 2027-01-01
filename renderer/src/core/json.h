// Small JSON reader/writer for shader_table.json and the status reply. No external dependency.
// Objects keep the order of their keys so a hand-edited file stays readable after a save.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace rtg::json {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    Value() = default;
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(double n) : type_(Type::Number), number_(n) {}
    Value(int n) : type_(Type::Number), number_(n) {}
    Value(unsigned n) : type_(Type::Number), number_(n) {}
    Value(long long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Value(unsigned long long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Value(const char* s) : type_(Type::String), string_(s) {}
    Value(std::string s) : type_(Type::String), string_(std::move(s)) {}
    static Value array() { Value v; v.type_ = Type::Array; return v; }
    static Value object() { Value v; v.type_ = Type::Object; return v; }

    Type type() const { return type_; }
    bool isObject() const { return type_ == Type::Object; }
    bool isArray() const { return type_ == Type::Array; }
    bool isString() const { return type_ == Type::String; }
    bool isNumber() const { return type_ == Type::Number; }

    bool asBool(bool fallback = false) const { return type_ == Type::Bool ? bool_ : fallback; }
    double asNumber(double fallback = 0) const { return type_ == Type::Number ? number_ : fallback; }
    const std::string& asString() const { return string_; }

    const std::vector<Value>& items() const { return items_; }
    const std::vector<std::pair<std::string, Value>>& members() const { return members_; }
    const Value* get(const char* key) const;     // null if absent or not an object

    void push(Value v) { items_.push_back(std::move(v)); }
    void set(std::string key, Value v) { members_.emplace_back(std::move(key), std::move(v)); }

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Value> items_;
    std::vector<std::pair<std::string, Value>> members_;
};

// Returns false and fills error (with a line number) on malformed input.
bool parse(const std::string& text, Value& out, std::string* error = nullptr);
// indent < 0 writes one line.
std::string write(const Value& v, int indent = 2);
std::string quote(const std::string& s);

}  // namespace rtg::json
