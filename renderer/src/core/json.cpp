#include "core/json.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rtg::json {
namespace {
constexpr int kMaxDepth = 64;   // a corrupt file must not overflow the stack

struct Parser {
    const char* p;
    const char* end;
    std::string error;

    bool fail(const char* what) {
        if (error.empty()) error = what;
        return false;
    }
    void skipSpace() {
        for (;;) {
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
            // "//" comments are allowed so a person can annotate the shader table.
            if (p + 1 < end && p[0] == '/' && p[1] == '/') {
                while (p < end && *p != '\n') ++p;
                continue;
            }
            return;
        }
    }
    bool literal(const char* word) {
        size_t n = strlen(word);
        if (static_cast<size_t>(end - p) < n || strncmp(p, word, n) != 0) return false;
        p += n;
        return true;
    }
    static void appendUtf8(std::string& s, unsigned cp) {
        if (cp < 0x80) s += static_cast<char>(cp);
        else if (cp < 0x800) { s += static_cast<char>(0xC0 | (cp >> 6)); s += static_cast<char>(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { s += static_cast<char>(0xE0 | (cp >> 12)); s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); s += static_cast<char>(0x80 | (cp & 0x3F)); }
        else { s += static_cast<char>(0xF0 | (cp >> 18)); s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); s += static_cast<char>(0x80 | (cp & 0x3F)); }
    }
    bool hex4(unsigned& out) {
        if (end - p < 4) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *p++;
            unsigned d;
            if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<unsigned>(c - 'A' + 10);
            else return false;
            out = out * 16 + d;
        }
        return true;
    }
    bool string(std::string& out) {
        if (p >= end || *p != '"') return fail("expected a string");
        ++p;
        while (p < end && *p != '"') {
            char c = *p++;
            if (c != '\\') { out += c; continue; }
            if (p >= end) return fail("unfinished escape");
            char e = *p++;
            switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    unsigned cp = 0;
                    if (!hex4(cp)) return fail("bad \\u escape");
                    if (cp >= 0xD800 && cp < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        p += 2;
                        unsigned low = 0;
                        if (!hex4(low)) return fail("bad \\u escape");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: out += e; break;   // \" \\ \/
            }
        }
        if (p >= end) return fail("unfinished string");
        ++p;
        return true;
    }
    bool value(Value& out, int depth) {
        if (depth > kMaxDepth) return fail("nested too deeply");
        skipSpace();
        if (p >= end) return fail("unexpected end");
        if (*p == '{') {
            ++p;
            out = Value::object();
            skipSpace();
            if (p < end && *p == '}') { ++p; return true; }
            for (;;) {
                skipSpace();
                std::string key;
                if (!string(key)) return false;
                skipSpace();
                if (p >= end || *p != ':') return fail("expected ':'");
                ++p;
                Value member;
                if (!value(member, depth + 1)) return false;
                out.set(std::move(key), std::move(member));
                skipSpace();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; return true; }
                return fail("expected ',' or '}'");
            }
        }
        if (*p == '[') {
            ++p;
            out = Value::array();
            skipSpace();
            if (p < end && *p == ']') { ++p; return true; }
            for (;;) {
                Value item;
                if (!value(item, depth + 1)) return false;
                out.push(std::move(item));
                skipSpace();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; return true; }
                return fail("expected ',' or ']'");
            }
        }
        if (*p == '"') {
            std::string s;
            if (!string(s)) return false;
            out = Value(std::move(s));
            return true;
        }
        if (literal("true")) { out = Value(true); return true; }
        if (literal("false")) { out = Value(false); return true; }
        if (literal("null")) { out = Value(); return true; }
        // Number: copied out first because the input is not guaranteed to be NUL-terminated at 'end'.
        const char* start = p;
        while (p < end && (strchr("+-.eE", *p) || (*p >= '0' && *p <= '9'))) ++p;
        if (p == start || p - start > 63) return fail("unexpected character");
        char buf[64];
        memcpy(buf, start, static_cast<size_t>(p - start));
        buf[p - start] = 0;
        char* numEnd = nullptr;
        double n = std::strtod(buf, &numEnd);
        if (numEnd == buf || *numEnd != 0) return fail("bad number");
        out = Value(n);
        return true;
    }
};

void writeValue(const Value& v, int indent, int level, std::string& out) {
    auto newline = [&](int lv) {
        if (indent < 0) return;
        out += '\n';
        out.append(static_cast<size_t>(lv * indent), ' ');
    };
    switch (v.type()) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.asBool() ? "true" : "false"; break;
        case Value::Type::Number: {
            double n = v.asNumber();
            char buf[40];
            if (!std::isfinite(n)) std::snprintf(buf, sizeof(buf), "null");   // JSON has no NaN or infinity
            else if (n == std::floor(n) && std::fabs(n) < 9.0e15) std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(n));
            else std::snprintf(buf, sizeof(buf), "%.9g", n);
            out += buf;
            break;
        }
        case Value::Type::String: out += quote(v.asString()); break;
        case Value::Type::Array: {
            if (v.items().empty()) { out += "[]"; break; }
            out += '[';
            bool first = true;
            for (const Value& item : v.items()) {
                if (!first) out += ',';
                first = false;
                newline(level + 1);
                writeValue(item, indent, level + 1, out);
            }
            newline(level);
            out += ']';
            break;
        }
        case Value::Type::Object: {
            if (v.members().empty()) { out += "{}"; break; }
            // Objects with only plain values go on one line: a shader's fields then read as a table.
            bool flat = level >= 3;
            for (const auto& m : v.members())
                if (m.second.isObject() || m.second.isArray()) flat = false;
            out += '{';
            bool first = true;
            for (const auto& m : v.members()) {
                if (!first) out += flat ? ", " : ",";
                first = false;
                if (!flat) newline(level + 1);
                out += quote(m.first);
                out += indent < 0 ? ":" : ": ";
                writeValue(m.second, flat ? -1 : indent, level + 1, out);
            }
            if (!flat) newline(level);
            out += '}';
            break;
        }
    }
}
}  // namespace

const Value* Value::get(const char* key) const {
    if (type_ != Type::Object) return nullptr;
    for (const auto& m : members_)
        if (m.first == key) return &m.second;
    return nullptr;
}

bool parse(const std::string& text, Value& out, std::string* error) {
    Parser parser{text.data(), text.data() + text.size(), {}};
    bool ok = parser.value(out, 0);
    if (ok) {
        parser.skipSpace();
        if (parser.p != parser.end) ok = parser.fail("text after the end of the document");
    }
    if (!ok && error) {
        int line = 1;
        for (const char* c = text.data(); c < parser.p; ++c)
            if (*c == '\n') ++line;
        *error = parser.error + " at line " + std::to_string(line);
    }
    return ok;
}

std::string write(const Value& v, int indent) {
    std::string out;
    writeValue(v, indent, 0, out);
    return out;
}

std::string quote(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    out += '"';
    return out;
}

}  // namespace rtg::json
