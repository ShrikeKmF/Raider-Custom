// shader_table.json: what each Arma shader means. Written by the probe (package 2), corrected by hand,
// read by the renderer (packages 6-9), capture and cut-over. One table per game version.
//
// {
//   "gameVersion": "2.22.154258",
//   "shaders": [
//     { "key": "0x1234abcd5678ef00", "stage": "vs", "role": "opaque",       // PassKind name, lower case
//       "material": "normal_specular",                                    // renderer material family, or "unknown"
//       "inputs": { "position": {"semantic":"POSITION","offset":0,"format":"R32G32B32_FLOAT"}, ... },
//       "cb": { "world":     {"stage":"vs","slot":1,"offset":0,  "kind":"float3x4"},
//               "viewProj":  {"stage":"vs","slot":0,"offset":64, "kind":"float4x4"},
//               "bones":     {"stage":"vs","slot":2,"offset":0,  "kind":"float3x4[]", "count":128},
//               "sunDir":    {"stage":"ps","slot":0,"offset":16, "kind":"float3"} },
//       "textures": { "albedo": 0, "normal": 1, "specular": 2 },
//       "confirmed": false, "coverage": 0.12, "seenFrames": 431 }
//   ]
// }
#pragma once
#include "capture/frame_data.h"
#include <string>
#include <vector>
#include <optional>

namespace rtg {

struct CbField { int stage = 0; uint32_t slot = 0, offset = 0, count = 1; std::string kind; };
struct ShaderInputField { std::string semantic; uint32_t semanticIndex = 0, offset = 0, format = 0, slot = 0; };

struct ShaderInfo {
    ShaderKey key = 0;
    int stage = 0;                 // 0 vs 1 ps 2 gs 3 hs 4 ds
    PassKind role = PassKind::Unknown;
    std::string material = "unknown";
    std::vector<std::pair<std::string, ShaderInputField>> inputs;
    std::vector<std::pair<std::string, CbField>> cb;           // named fields: world, viewProj, view, proj, bones, ...
    std::vector<std::pair<std::string, uint32_t>> textures;    // named PS texture slots
    bool confirmed = false;
    float coverage = 0;
    uint64_t seenFrames = 0;
    const CbField* field(const char* name) const;
};

class ShaderTable {
public:
    bool load(const std::wstring& path);
    bool save(const std::wstring& path) const;
    const ShaderInfo* find(ShaderKey k) const;
    ShaderInfo& upsert(ShaderKey k);      // probe only
    size_t size() const;
    std::vector<const ShaderInfo*> all() const;
    // Convenience used by renderer and capture: pass kind of a draw from its shaders (VS role, else PS role).
    PassKind roleOf(const ShaderBinding& b) const;
};
ShaderTable& shaderTable();

}  // namespace rtg
