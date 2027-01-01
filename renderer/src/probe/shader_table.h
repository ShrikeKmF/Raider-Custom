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

// How a draw's colour meets what is already in the target. Not visible in the shader itself.
enum class BlendMode : uint8_t { Unknown, Opaque, AlphaTest, Alpha, Additive, Decal };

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
    // Matrix kinds the probe writes: "float3x4" (axes in rows, translation in the 4th column), "float4x4"
    // (translation in the 4th row), "float4x4t" (translation in the 4th column), and "...[]" with count for arrays.
    // Added by the probe owner: free text kept across load/save ("notes" in the JSON). The probe writes
    // here what it could not put in a field: matrix layout, axis order, how sure a guess is.
    std::string notes;
    // "shared": true on a vertex shader that serves several kinds of object (the common object shader
    // draws buildings and trees): the role of a draw is then the pixel shader's, when that has one.
    bool shared = false;
    // "blend": "opaque" | "alphaTest" | "alpha" | "additive" | "decal"; left out = unknown.
    BlendMode blend = BlendMode::Unknown;
};

class ShaderTable {
public:
    bool load(const std::wstring& path);
    bool save(const std::wstring& path) const;
    const ShaderInfo* find(ShaderKey k) const;
    ShaderInfo& upsert(ShaderKey k);      // probe only
    size_t size() const;
    std::vector<const ShaderInfo*> all() const;
    // Role of a draw from its pair of shaders: the vertex shader's, except that the pixel shader's role
    // wins when the vertex shader is marked shared or has none.
    PassKind roleOf(const ShaderBinding& b) const;
    // Blend mode of the pair: the pixel shader's when it has one, else the vertex shader's.
    BlendMode blendOf(const ShaderBinding& b) const;
    // Added by the probe owner.
    // Entries are never freed and load() updates them in place, so a ShaderInfo* from find() stays valid
    // for the session. Load before the renderer starts reading; a reload while it runs is not synchronised
    // per field.
    std::string gameVersion() const;
    void setGameVersion(const std::string& v);
    bool hasRole(PassKind kind) const;   // any shader marked with this role
};
// Names used in the JSON ("opaque", "ui", ...) and back; unknown text gives PassKind::Unknown.
const char* blendModeName(BlendMode m);
BlendMode blendModeFromName(const std::string& name);
const char* passKindName(PassKind k);
PassKind passKindFromName(const std::string& name);
ShaderTable& shaderTable();

}  // namespace rtg
