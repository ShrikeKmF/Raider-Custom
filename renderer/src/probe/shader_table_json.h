// JSON form of one shader_table.json entry, shared by ShaderTable and the probe's draft writer.
#pragma once
#include "probe/shader_table.h"
#include "core/json.h"

namespace rtg {
json::Value shaderInfoToJson(const ShaderInfo& info);
bool shaderInfoFromJson(const json::Value& v, ShaderInfo& info);
const char* dxgiFormatName(uint32_t format);        // null if not in the short list
uint32_t dxgiFormatFromName(const std::string& name);   // 0 if unknown
std::string shaderKeyText(ShaderKey k);              // "0x" + 16 hex digits
bool readTextFile(const std::wstring& path, std::string& out);
bool writeTextFile(const std::wstring& path, const std::string& text);   // via a temporary file, then rename
}  // namespace rtg
