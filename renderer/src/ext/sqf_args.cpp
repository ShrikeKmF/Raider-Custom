#include "ext/sqf_args.h"
#include <cstdlib>
#include <cstring>

namespace rtg::ext {
namespace {
constexpr int kMaxDepth = 16;

void skipSpace(const char*& p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
}

bool parseValue(const char*& p, SqfValue& out, int depth) {
    skipSpace(p);
    if (*p == '[') {
        if (depth >= kMaxDepth) return false;
        ++p;
        out.type = SqfValue::Type::Array;
        skipSpace(p);
        if (*p == ']') { ++p; return true; }
        for (;;) {
            SqfValue item;
            if (!parseValue(p, item, depth + 1)) return false;
            out.items.push_back(std::move(item));
            skipSpace(p);
            if (*p == ',') { ++p; continue; }
            if (*p == ']') { ++p; return true; }
            return false;
        }
    }
    if (*p == '"' || *p == '\'') {
        const char quote = *p++;
        out.type = SqfValue::Type::String;
        for (;;) {
            if (*p == 0) return false;
            if (*p == quote) {
                if (p[1] == quote) { out.text += quote; p += 2; continue; }   // doubled quote = one quote
                ++p;
                return true;
            }
            out.text += *p++;
        }
    }
    // A number, or a bare word (true, false, any, nil, an object's name): kept as text, number if it parses.
    const char* start = p;
    while (*p && *p != ',' && *p != ']' && *p != ' ' && *p != '\t') ++p;
    if (p == start) return false;
    out.text.assign(start, static_cast<size_t>(p - start));
    char* end = nullptr;
    const double n = std::strtod(out.text.c_str(), &end);
    if (end != out.text.c_str() && *end == 0) {
        out.type = SqfValue::Type::Number;
        out.number = n;
    } else if (out.text == "true") {
        out.type = SqfValue::Type::Number;
        out.number = 1;
    } else if (out.text == "false") {
        out.type = SqfValue::Type::Number;
    } else {
        out.type = SqfValue::Type::String;
    }
    return true;
}
}  // namespace

double SqfValue::asNumber(double fallback) const {
    if (type == Type::Number) return number;
    if (type != Type::String || text.empty()) return fallback;
    char* end = nullptr;
    const double n = std::strtod(text.c_str(), &end);
    return end != text.c_str() && *end == 0 ? n : fallback;
}

bool parseSqf(const char* text, SqfValue& out) {
    out = SqfValue();
    if (!text) return false;
    const char* p = text;
    if (!parseValue(p, out, 0)) {
        out = SqfValue();
        return false;
    }
    skipSpace(p);
    return *p == 0;
}

}  // namespace rtg::ext
