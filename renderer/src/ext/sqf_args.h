// Arguments of callExtension as Arma passes them: each one is SQF text ("string" with doubled quotes,
// a number, or a nested [array]).
#pragma once
#include <string>
#include <vector>

namespace rtg::ext {

struct SqfValue {
    enum class Type { Nil, Number, String, Array } type = Type::Nil;
    double number = 0;
    std::string text;
    std::vector<SqfValue> items;

    // Numbers are also accepted as quoted text: SQF sends positions and frame numbers through toFixed,
    // because a plain SQF number is cut to six significant digits on the way.
    double asNumber(double fallback = 0) const;
    const std::string& asString() const { return text; }
};

// False on malformed text; out is then Nil.
bool parseSqf(const char* text, SqfValue& out);

}  // namespace rtg::ext
