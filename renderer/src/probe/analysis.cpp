#include "probe/analysis.h"
#include "probe/shader_registry.h"
#include "probe/shader_table.h"
#include "probe/shader_table_json.h"
#include "capture/draw_meta.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_set>

namespace rtg::probe {
namespace {

struct V3 { float x, y, z; };
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

inline bool finite16(const float* m, int count) {
    for (int i = 0; i < count; ++i)
        if (!std::isfinite(m[i])) return false;
    return true;
}

// Rows of the upper-left 3x3 are orthogonal and of one length: a rotation with uniform scale.
// True for an object's world matrix, a bone matrix, and a view matrix alike.
bool rotationScale3x3(const float* m, float* scaleOut) {
    const V3 r0{m[0], m[1], m[2]}, r1{m[4], m[5], m[6]}, r2{m[8], m[9], m[10]};
    const float l0 = length(r0), l1 = length(r1), l2 = length(r2);
    if (!(l0 > 1e-3f && l0 < 1e3f)) return false;
    if (std::fabs(l1 - l0) > 0.02f * l0 || std::fabs(l2 - l0) > 0.02f * l0) return false;
    const float limit = 0.02f * l0 * l0;
    if (std::fabs(dot(r0, r1)) > limit || std::fabs(dot(r0, r2)) > limit || std::fabs(dot(r1, r2)) > limit) return false;
    *scaleOut = l0;
    return true;
}

// 0xFF: no. Otherwise MatrixCandidate::kind.
uint8_t affineKind(const float* m, size_t floats) {
    if (floats < 12 || !finite16(m, 12)) return 0xFF;
    float scale = 0;
    if (!rotationScale3x3(m, &scale)) return 0xFF;
    if (floats >= 16 && finite16(m + 12, 4) && m[15] == 1.0f) {
        if (m[3] == 0 && m[7] == 0 && m[11] == 0) return 1;
        if (m[12] == 0 && m[13] == 0 && m[14] == 0) return 2;
    }
    return 0;
}

// transposed: translation (or the w term) sits in the fourth column, i.e. column-vector layout ("float4x4t").
struct CameraMatch { const char* field; std::string layout; bool transposed = false; };

// Arma script vectors are (east, north, up). The engine may keep (east, up, north) internally; try both.
inline V3 permute(V3 v, int order) { return order == 0 ? v : V3{v.x, v.z, v.y}; }
const char* const kOrderName[] = {"world axes x,y,z = east,north,up", "world axes x,y,z = east,up,north"};

bool viewLike(const float* m, const ScriptFrameState& s, CameraMatch& out) {
    float scale = 0;
    if (!rotationScale3x3(m, &scale) || std::fabs(scale - 1.0f) > 0.01f) return false;
    const V3 rows[3] = {{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}};
    const V3 cols[3] = {{m[0], m[4], m[8]}, {m[1], m[5], m[9]}, {m[2], m[6], m[10]}};
    const V3 dir{s.cameraDir.x, s.cameraDir.y, s.cameraDir.z}, up{s.cameraUp.x, s.cameraUp.y, s.cameraUp.z};
    const V3 pos{static_cast<float>(s.cameraPos.x), static_cast<float>(s.cameraPos.y), static_cast<float>(s.cameraPos.z)};
    for (int set = 0; set < 2; ++set) {
        const V3* axes = set == 0 ? rows : cols;
        for (int order = 0; order < 2; ++order) {
            const V3 d = permute(dir, order), u = permute(up, order), p = permute(pos, order);
            int forward = -1;
            for (int i = 0; i < 3; ++i)
                if (std::fabs(dot(axes[i], d)) > 0.995f) forward = i;
            if (forward < 0) continue;
            bool upFound = false;
            for (int i = 0; i < 3; ++i)
                if (i != forward && std::fabs(dot(axes[i], u)) > 0.97f) upFound = true;
            if (!upFound) continue;
            // Where the translation sits and what it equals tells view from camera-to-world.
            const V3 col4{m[3], m[7], m[11]}, row4{m[12], m[13], m[14]};
            const V3 viewT{-dot(axes[0], p), -dot(axes[1], p), -dot(axes[2], p)};
            const float tolerance = 2.0f;   // the script's camera position can be a frame old
            const char* translation = "translation not recognised";
            const char* field = "view";
            for (int where = 0; where < 2; ++where) {
                const V3 t = where == 0 ? col4 : row4;
                const char* place = where == 0 ? "4th column" : "4th row";
                if (length(t) < 1e-4f) continue;
                if (length(sub(t, viewT)) < tolerance) { out.layout = std::string("translation = -R*cameraPos (absolute world) in ") + place; translation = nullptr; }
                else if (length(sub(t, p)) < tolerance) { out.layout = std::string("translation = cameraPos in ") + place; translation = nullptr; field = "cameraWorld"; }
                if (!translation) break;
            }
            if (translation) {
                const bool none = length(col4) < 1e-4f && length(row4) < 1e-4f;
                out.layout = none ? "no translation (rotation only, or camera-relative world)" : translation;
            }
            out.field = field;
            out.transposed = (set == 0) != (field[0] == 'c');   // axes in rows = column vectors for a view matrix; the reverse for camera-to-world
            out.layout = std::string(set == 0 ? "camera axes in rows; " : "camera axes in columns; ") + kOrderName[order] + "; " + out.layout;
            return true;
        }
    }
    return false;
}

bool projLike(const float* m, const ScriptFrameState& s, uint32_t width, uint32_t height, CameraMatch& out) {
    if (!width || !height || s.fovY <= 0.01f) return false;
    int zeros = 0;
    for (int i = 0; i < 16; ++i)
        if (m[i] == 0) ++zeros;
    if (zeros < 9 || m[0] == 0 || m[5] == 0) return false;
    if (std::fabs(std::fabs(m[11]) - 1.0f) > 1e-4f && std::fabs(std::fabs(m[14]) - 1.0f) > 1e-4f) return false;   // the w = +-z entry
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    if (std::fabs(std::fabs(m[5] / m[0]) - aspect) > 0.02f * aspect) return false;
    // The script's field of view is an estimate, so this check is loose; the aspect check above is the strict one.
    const float expected = 1.0f / std::tan(s.fovY * 0.5f);
    if (std::fabs(std::fabs(m[5]) - expected) > 0.15f * expected) return false;
    char text[160];
    std::snprintf(text, sizeof(text), "m[1][1] = %.4f (script field of view gives %.4f); w entry at %s", static_cast<double>(m[5]),
                  static_cast<double>(expected), std::fabs(std::fabs(m[11]) - 1.0f) <= 1e-4f ? "[2][3]" : "[3][2]");
    out.field = "proj";
    out.transposed = std::fabs(std::fabs(m[11]) - 1.0f) > 1e-4f;   // w entry at [3][2]: column vectors
    out.layout = text;
    return true;
}

// In a combined view-projection matrix, the row or column that produces clip-space w is the camera's
// forward direction (unit length) with -forward.cameraPos beside it.
bool viewProjLike(const float* m, const ScriptFrameState& s, CameraMatch& out) {
    const V3 dir{s.cameraDir.x, s.cameraDir.y, s.cameraDir.z};
    const V3 pos{static_cast<float>(s.cameraPos.x), static_cast<float>(s.cameraPos.y), static_cast<float>(s.cameraPos.z)};
    for (int set = 0; set < 2; ++set) {
        for (int i = 0; i < 4; ++i) {
            const V3 v = set == 0 ? V3{m[i * 4], m[i * 4 + 1], m[i * 4 + 2]} : V3{m[i], m[4 + i], m[8 + i]};
            const float w = set == 0 ? m[i * 4 + 3] : m[12 + i];
            if (std::fabs(length(v) - 1.0f) > 0.01f) continue;
            for (int order = 0; order < 2; ++order) {
                const V3 d = permute(dir, order), p = permute(pos, order);
                const float along = dot(v, d);
                if (std::fabs(along) < 0.995f) continue;
                const float absolute = -dot(v, p);
                const char* origin = std::fabs(w - absolute) < 2.0f ? "absolute world positions" : (std::fabs(w) < 2.0f ? "camera-relative positions" : "offset not recognised");
                char text[200];
                std::snprintf(text, sizeof(text), "clip w comes from %s %d; %s; %s", set == 0 ? "row" : "column", i, kOrderName[order], origin);
                out.field = "viewProj";
                out.transposed = set == 0;
                out.layout = text;
                return true;
            }
        }
    }
    return false;
}

inline uint64_t candidateKey(uint32_t slot, uint32_t offset, uint32_t extra) {
    return (static_cast<uint64_t>(slot) << 40) | (static_cast<uint64_t>(offset) << 8) | extra;
}

uint32_t cameraFieldId(const char* field) {
    if (!strcmp(field, "view")) return 0;
    if (!strcmp(field, "proj")) return 1;
    if (!strcmp(field, "viewProj")) return 2;
    return 3;
}

struct LocalMatrix {
    uint32_t draws = 0, matches = 0, maxRun = 0;
    Hash64 firstValue = 0;
    bool varied = false;
};

constexpr size_t kScanBytes = 16384;          // of each constant buffer
constexpr uint32_t kDrawsPerShader = 256;     // per frame, for the matrix scan

bool positionFreeRole(PassKind k) {
    return k == PassKind::Sky || k == PassKind::Clouds || k == PassKind::PostProcess || k == PassKind::Ui || k == PassKind::ReadbackOnly;
}

bool hasPosition(const ShaderInfo& vs) {
    if (vs.field("world") || vs.field("bones") || vs.field("instanceWorld")) return true;
    for (const auto& in : vs.inputs)
        if (in.first == "instanceWorld") return true;
    return false;
}

}  // namespace

Analysis& analysis() {
    static Analysis* a = new Analysis();
    return *a;
}

void addCoverage(ShaderKey key, double fraction) {
    if (!key) return;
    Analysis& a = analysis();
    std::lock_guard<std::mutex> guard(a.lock);
    ShaderUse& use = a.shaders[key];
    use.key = key;
    use.coverageSum += fraction;
    ++use.coverageFrames;
}

void analyseFrame(const FrameSnapshot& f) {
    const ScriptFrameState& script = f.script;
    const float dirLength = length({script.cameraDir.x, script.cameraDir.y, script.cameraDir.z});
    const bool scriptValid = script.frameNo != 0 && std::fabs(dirLength - 1.0f) < 0.01f;

    // Camera scan results per distinct buffer contents (many draws share the per-frame buffers).
    struct Found { uint32_t offset; CameraMatch match; };
    std::unordered_map<const void*, std::vector<Found>> cameraByData;
    // Matrix candidates of this frame, per shader.
    std::unordered_map<ShaderKey, std::unordered_map<uint64_t, LocalMatrix>> localMatrices;
    std::unordered_map<ShaderKey, uint32_t> drawsScanned;
    std::unordered_set<ShaderKey> seen;

    ShaderTable& table = shaderTable();
    Gate2Totals gate;
    Analysis& a = analysis();

    struct Touch { ShaderKey key; int stage; bool depthOnly, fullScreen; uint32_t w, h, layout, srvSlots; };
    std::vector<Touch> touches;
    touches.reserve(f.draws.size() * 2);
    struct CameraHit { ShaderKey vs; uint32_t slot; Found found; };
    std::vector<CameraHit> cameraHits;

    for (const DrawRecord& d : f.draws) {
        const PassRecord* pass = d.passIndex < f.passes.size() ? &f.passes[d.passIndex] : nullptr;
        const bool depthOnly = pass && !pass->colorTargets[0] && pass->depthTarget;
        const bool fullScreen = d.screenCoverage >= 1.0f;
        uint32_t srvSlots = 0;
        for (uint32_t i = 0; i < 16; ++i)
            if (d.srv[i]) srvSlots |= 1u << i;
        const uint32_t w = pass ? pass->width : 0, h = pass ? pass->height : 0;
        if (d.shaders.vs) touches.push_back({d.shaders.vs, 0, depthOnly, fullScreen, w, h, d.inputLayoutId, 0});
        if (d.shaders.ps) touches.push_back({d.shaders.ps, 1, depthOnly, fullScreen, w, h, 0, srvSlots});
        if (d.shaders.gs) touches.push_back({d.shaders.gs, 2, depthOnly, fullScreen, w, h, 0, 0});

        // Gate 2: a 3D draw is one before the interface starts that is not a full-screen step.
        const bool is3d = !fullScreen && (f.uiFirstDraw == UINT32_MAX || d.index < f.uiFirstDraw);
        if (is3d) {
            const ShaderInfo* vs = table.find(d.shaders.vs);
            const ShaderInfo* ps = table.find(d.shaders.ps);
            const PassKind role = vs && vs->role != PassKind::Unknown ? vs->role : (ps ? ps->role : PassKind::Unknown);
            const bool passKnown = role != PassKind::Unknown;
            const bool position = vs && (hasPosition(*vs) || (passKnown && positionFreeRole(role)));
            const bool material = ps ? (ps->material != "unknown" || !ps->textures.empty()) : depthOnly;   // depth-only draws have no material
            ++gate.draws3d;
            gate.pass += passKnown;
            gate.position += position;
            gate.material += material;
            gate.all += passKnown && position && material;
            gate.allConfirmed += passKnown && position && material && vs && vs->confirmed && (!ps || ps->confirmed);
        }

        if (!d.shaders.vs) continue;
        uint32_t& scanned = drawsScanned[d.shaders.vs];
        const bool scanMatrices = scanned < kDrawsPerShader;
        if (scanMatrices) ++scanned;
        auto& local = localMatrices[d.shaders.vs];
        for (const CbSnapshot& cb : d.cbs) {
            if (cb.stage != 0 || !cb.data || cb.data->size() < 48) continue;
            const size_t size = std::min(cb.data->size(), kScanBytes);
            const uint8_t* bytes = cb.data->data();

            if (scriptValid) {
                auto inserted = cameraByData.try_emplace(bytes);
                if (inserted.second) {
                    for (size_t offset = 0; offset + 64 <= size; offset += 16) {
                        float m[16];
                        memcpy(m, bytes + offset, 64);
                        if (!finite16(m, 16)) continue;
                        CameraMatch match{};
                        if (viewLike(m, script, match) || projLike(m, script, f.backbufferWidth, f.backbufferHeight, match) ||
                            viewProjLike(m, script, match))
                            inserted.first->second.push_back({static_cast<uint32_t>(offset), std::move(match)});
                    }
                }
                for (const Found& found : inserted.first->second) cameraHits.push_back({d.shaders.vs, cb.slot, found});
            }

            if (!scanMatrices) continue;
            const size_t units = size / 16;
            uint8_t kinds[kScanBytes / 16];
            for (size_t u = 0; u < units; ++u) {
                float m[16] = {};
                const size_t floats = std::min<size_t>(16, (size - u * 16) / 4);
                memcpy(m, bytes + u * 16, floats * 4);
                kinds[u] = affineKind(m, floats);
            }
            for (size_t u = 0; u < units; ++u) {
                if (kinds[u] == 0xFF) continue;
                const size_t stride = kinds[u] == 0 ? 3 : 4;   // in 16-byte units
                // Run length only from the first of a chain; members of a chain are part of that candidate.
                if (u >= stride && kinds[u - stride] == kinds[u]) continue;
                uint32_t run = 1;
                while (u + run * stride < units && kinds[u + run * stride] == kinds[u]) ++run;
                LocalMatrix& lm = local[candidateKey(cb.slot, static_cast<uint32_t>(u * 16), kinds[u])];
                const Hash64 value = hash64(bytes + u * 16, stride * 16);
                if (lm.matches == 0) lm.firstValue = value;
                else if (value != lm.firstValue) lm.varied = true;
                ++lm.matches;
                lm.maxRun = std::max(lm.maxRun, run);
            }
            // Every candidate at this slot counts the draw, matched or not, so matches/draws is a real ratio.
            for (auto& entry : local)
                if ((entry.first >> 40) == cb.slot) ++entry.second.draws;
        }
    }

    std::lock_guard<std::mutex> guard(a.lock);
    ++a.framesAnalysed;
    if (scriptValid) ++a.framesWithScript;
    a.gate2.draws3d += gate.draws3d;
    a.gate2.pass += gate.pass;
    a.gate2.position += gate.position;
    a.gate2.material += gate.material;
    a.gate2.all += gate.all;
    a.gate2.allConfirmed += gate.allConfirmed;

    for (const Touch& t : touches) {
        ShaderUse& use = a.shaders[t.key];
        use.key = t.key;
        use.stage = t.stage;
        ++use.draws;
        if (seen.insert(t.key).second) {
            ++use.seenFrames;
            use.lastFrame = f.frameNumber;
        }
        use.depthOnlyDraws += t.depthOnly;
        use.fullScreenDraws += t.fullScreen;
        use.targetWidth = t.w;
        use.targetHeight = t.h;
        if (t.layout) use.inputLayoutId = t.layout;
        use.srvSlots |= t.srvSlots;
    }
    for (const auto& perShader : localMatrices) {
        ShaderUse& use = a.shaders[perShader.first];
        for (const auto& entry : perShader.second) {
            const LocalMatrix& lm = entry.second;
            if (!lm.matches) continue;
            MatrixCandidate& c = use.matrices[entry.first];
            c.slot = static_cast<uint32_t>(entry.first >> 40);
            c.offset = static_cast<uint32_t>((entry.first >> 8) & 0xFFFFFFFFu);
            c.kind = static_cast<uint8_t>(entry.first & 0xFF);
            c.draws += lm.draws;
            c.matches += lm.matches;
            ++c.frames;
            c.framesVaried += lm.varied;
            c.maxRun = std::max(c.maxRun, lm.maxRun);
        }
    }
    // One hit per shader, slot, offset and frame.
    std::unordered_set<uint64_t> counted;
    for (const CameraHit& hit : cameraHits) {
        const uint64_t key = candidateKey(hit.slot, hit.found.offset, cameraFieldId(hit.found.match.field));
        if (!counted.insert(key ^ (hit.vs * 0x9E3779B97F4A7C15ULL)).second) continue;
        CameraCandidate& c = a.shaders[hit.vs].cameras[key];
        c.slot = hit.slot;
        c.offset = hit.found.offset;
        c.field = hit.found.match.field;
        c.layout = hit.found.match.layout;
        c.transposed = hit.found.match.transposed;
        const float dir[3] = {script.cameraDir.x, script.cameraDir.y, script.cameraDir.z};
        if (c.hits == 0) memcpy(c.firstDir, dir, sizeof(dir));
        else if (c.firstDir[0] * dir[0] + c.firstDir[1] * dir[1] + c.firstDir[2] * dir[2] < 0.95f) c.directionVaried = true;
        ++c.hits;
    }
    // Position guessed by the probe (not yet in the table): for the summary only, never counted towards the gate.
    for (const DrawRecord& d : f.draws) {
        const bool is3d = d.screenCoverage < 1.0f && (f.uiFirstDraw == UINT32_MAX || d.index < f.uiFirstDraw);
        if (!is3d || !d.shaders.vs) continue;
        auto it = a.shaders.find(d.shaders.vs);
        if (it == a.shaders.end()) continue;
        for (const auto& m : it->second.matrices)
            if (m.second.framesVaried) { ++a.gate2.positionGuessed; break; }
    }
}

namespace {
// "float4x4t": translation in the fourth column (column vectors); "float4x4": in the fourth row. render/ reads these.
const char* const kMatrixKind[] = {"float3x4", "float4x4", "float4x4t"};
const char* const kMatrixLayout[] = {"axes in rows, translation in 4th column", "translation in 4th row", "translation in 4th column"};

void addGuesses(const ShaderUse& use, ShaderInfo& info) {
    std::string notes;
    // Object matrix: the candidate that varies between draws most often and matches most draws.
    const MatrixCandidate* world = nullptr;
    const MatrixCandidate* bones = nullptr;
    for (const auto& entry : use.matrices) {
        const MatrixCandidate& c = entry.second;
        if (c.maxRun >= 4 && (!bones || c.maxRun > bones->maxRun)) bones = &c;
        if (!c.framesVaried || c.maxRun >= 4) continue;
        auto score = [](const MatrixCandidate& m) { return static_cast<double>(m.framesVaried) * static_cast<double>(m.matches) / static_cast<double>(m.draws ? m.draws : 1); };
        if (!world || score(c) > score(*world)) world = &c;
    }
    char text[256];
    if (world && !info.field("world")) {
        info.cb.emplace_back("world", CbField{0, world->slot, world->offset, 1, kMatrixKind[world->kind]});
        std::snprintf(text, sizeof(text), "world: guess, %s; matched %llu of %llu draws, varied in %u of %u frames. ", kMatrixLayout[world->kind],
                      static_cast<unsigned long long>(world->matches), static_cast<unsigned long long>(world->draws), world->framesVaried, world->frames);
        notes += text;
    }
    if (bones && !info.field("bones")) {
        info.cb.emplace_back("bones", CbField{0, bones->slot, bones->offset, bones->maxRun, std::string(kMatrixKind[bones->kind]) + "[]"});
        std::snprintf(text, sizeof(text), "bones: guess, %u consecutive matrices, %s. ", bones->maxRun, kMatrixLayout[bones->kind]);
        notes += text;
    }
    for (const auto& entry : use.cameras) {
        const CameraCandidate& c = entry.second;
        if (c.hits < 3 || info.field(c.field.c_str())) continue;
        info.cb.emplace_back(c.field, CbField{0, c.slot, c.offset, 1, c.transposed ? "float4x4t" : "float4x4"});
        std::snprintf(text, sizeof(text), "%s: guess from %u frames%s; %s. ", c.field.c_str(), c.hits,
                      c.directionVaried ? "" : " (camera direction did not change, weak)", c.layout.c_str());
        notes += text;
    }
    if (!notes.empty()) info.notes = info.notes.empty() ? notes : info.notes + " " + notes;
}

json::Value reflectionJson(const ShaderReflection& r) {
    json::Value v = json::Value::object();
    v.set("bytes", r.bytecodeSize);
    v.set("instructions", r.instructionCount);
    json::Value buffers = json::Value::array();
    for (const ReflectedBuffer& b : r.buffers) {
        json::Value jb = json::Value::object();
        jb.set("name", b.name);
        jb.set("slot", b.slot == UINT32_MAX ? json::Value() : json::Value(b.slot));
        jb.set("size", b.size);
        json::Value vars = json::Value::array();
        for (const ReflectedVariable& var : b.variables) {
            json::Value jv = json::Value::object();
            jv.set("name", var.name);
            jv.set("offset", var.offset);
            jv.set("size", var.size);
            std::string type = var.type;
            if (var.rows > 1 || var.columns > 1) type += std::to_string(var.rows) + "x" + std::to_string(var.columns);
            if (var.elements) type += "[" + std::to_string(var.elements) + "]";
            jv.set("type", type);
            vars.push(std::move(jv));
        }
        jb.set("variables", std::move(vars));
        buffers.push(std::move(jb));
    }
    v.set("buffers", std::move(buffers));
    json::Value textures = json::Value::array();
    for (const ReflectedTexture& t : r.textures) {
        json::Value jt = json::Value::object();
        jt.set("name", t.name);
        jt.set("slot", t.slot);
        textures.push(std::move(jt));
    }
    v.set("textures", std::move(textures));
    return v;
}
}  // namespace

json::Value buildShaderDraft(const std::string& gameVersion) {
    std::unordered_map<ShaderKey, ShaderUse> uses;
    {
        Analysis& a = analysis();
        std::lock_guard<std::mutex> guard(a.lock);
        uses = a.shaders;
    }
    json::Value root = json::Value::object();
    root.set("gameVersion", gameVersion);
    json::Value list = json::Value::array();
    std::unordered_set<ShaderKey> written;

    // Shaders seen drawing, most used first, so the ones that matter are at the top of the file.
    std::vector<const ShaderUse*> order;
    order.reserve(uses.size());
    for (const auto& entry : uses) order.push_back(&entry.second);
    std::sort(order.begin(), order.end(), [](const ShaderUse* x, const ShaderUse* y) { return x->draws > y->draws; });

    ShaderTable& table = shaderTable();
    for (const ShaderUse* use : order) {
        ShaderInfo info;
        const ShaderInfo* known = table.find(use->key);
        if (known) info = *known;   // what a person already wrote is kept as it is
        info.key = use->key;
        info.stage = use->stage;
        info.seenFrames = use->seenFrames;
        if (use->coverageFrames) info.coverage = static_cast<float>(use->coverageSum / static_cast<double>(use->coverageFrames));
        ShaderReflection refl;
        const bool haveReflection = reflection(use->key, refl);
        if (use->stage == 0 && info.inputs.empty() && use->inputLayoutId) {
            std::vector<InputElement> elements;
            if (inputLayout(use->inputLayoutId, elements)) {
                for (const InputElement& e : elements) {
                    std::string name = e.semantic;
                    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    if (e.semanticIndex) name += std::to_string(e.semanticIndex);
                    if (e.perInstance) name += "_instance";
                    info.inputs.emplace_back(name, ShaderInputField{e.semantic, e.semanticIndex, e.offset, e.format, e.slot});
                }
            }
        }
        if (!info.confirmed && use->stage == 0) addGuesses(*use, info);
        json::Value entry = shaderInfoToJson(info);
        json::Value seen = json::Value::object();
        seen.set("draws", static_cast<unsigned long long>(use->draws));
        seen.set("depthOnlyDraws", static_cast<unsigned long long>(use->depthOnlyDraws));
        seen.set("fullScreenDraws", static_cast<unsigned long long>(use->fullScreenDraws));
        seen.set("lastTarget", std::to_string(use->targetWidth) + "x" + std::to_string(use->targetHeight));
        if (use->stage == 1) seen.set("textureSlotsBound", use->srvSlots);
        entry.set("seen", std::move(seen));
        if (haveReflection && refl.reflected) entry.set("reflection", reflectionJson(refl));
        list.push(std::move(entry));
        written.insert(use->key);
    }
    // Table entries for shaders that did not draw this session are carried over untouched.
    for (const ShaderInfo* info : table.all())
        if (!written.count(info->key)) list.push(shaderInfoToJson(*info));
    root.set("shaders", std::move(list));
    return root;
}

}  // namespace rtg::probe
