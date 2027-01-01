#include "probe/shader_table.h"
#include "probe/shader_table_json.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <shared_mutex>
#include <unordered_map>

namespace rtg {
namespace {
struct TableState {
    mutable std::shared_mutex lock;
    std::unordered_map<ShaderKey, std::unique_ptr<ShaderInfo>> shaders;
    std::string gameVersion;
};
TableState& state() {
    static TableState* s = new TableState();
    return *s;
}

const char* const kKindNames[] = {"unknown", "shadowmap", "depthprepass", "opaque", "terrain", "vegetation", "water", "sky",
                                  "clouds", "transparent", "particles", "postprocess", "pip", "ui", "readbackonly"};
const char* const kStageNames[] = {"vs", "ps", "gs", "hs", "ds"};

int stageFromName(const std::string& s) {
    for (int i = 0; i < 5; ++i)
        if (s == kStageNames[i]) return i;
    return 0;
}

struct FormatName { uint32_t format; const char* name; };
const FormatName kFormats[] = {
    {2, "R32G32B32A32_FLOAT"}, {6, "R32G32B32_FLOAT"}, {10, "R16G16B16A16_FLOAT"}, {11, "R16G16B16A16_UNORM"},
    {13, "R16G16B16A16_SNORM"}, {14, "R16G16B16A16_SINT"}, {12, "R16G16B16A16_UINT"}, {16, "R32G32_FLOAT"},
    {24, "R10G10B10A2_UNORM"}, {26, "R11G11B10_FLOAT"}, {28, "R8G8B8A8_UNORM"}, {29, "R8G8B8A8_UNORM_SRGB"},
    {30, "R8G8B8A8_UINT"}, {31, "R8G8B8A8_SNORM"}, {32, "R8G8B8A8_SINT"}, {34, "R16G16_FLOAT"}, {35, "R16G16_UNORM"},
    {37, "R16G16_SNORM"}, {38, "R16G16_SINT"}, {36, "R16G16_UINT"}, {41, "R32_FLOAT"}, {42, "R32_UINT"}, {43, "R32_SINT"},
    {49, "R8G8_UNORM"}, {54, "R16_FLOAT"}, {56, "R16_UNORM"}, {57, "R16_UINT"}, {61, "R8_UNORM"}, {62, "R8_UINT"},
    {71, "BC1_UNORM"}, {72, "BC1_UNORM_SRGB"}, {74, "BC2_UNORM"}, {75, "BC2_UNORM_SRGB"}, {77, "BC3_UNORM"},
    {78, "BC3_UNORM_SRGB"}, {80, "BC4_UNORM"}, {83, "BC5_UNORM"}, {87, "B8G8R8A8_UNORM"}, {88, "B8G8R8X8_UNORM"},
    {91, "B8G8R8A8_UNORM_SRGB"}, {95, "BC6H_UF16"}, {98, "BC7_UNORM"}, {99, "BC7_UNORM_SRGB"},
};

uint32_t numberOf(const json::Value* v, uint32_t fallback = 0) {
    return v && v->isNumber() ? static_cast<uint32_t>(v->asNumber()) : fallback;
}
}  // namespace

const char* const kBlendNames[] = {"unknown", "opaque", "alphaTest", "alpha", "additive", "decal"};

const char* blendModeName(BlendMode m) {
    const size_t i = static_cast<size_t>(m);
    return i < std::size(kBlendNames) ? kBlendNames[i] : kBlendNames[0];
}

BlendMode blendModeFromName(const std::string& name) {
    for (size_t i = 0; i < std::size(kBlendNames); ++i)
        if (name == kBlendNames[i]) return static_cast<BlendMode>(i);
    return BlendMode::Unknown;
}

const char* passKindName(PassKind k) {
    const size_t i = static_cast<size_t>(k);
    return i < std::size(kKindNames) ? kKindNames[i] : kKindNames[0];
}

PassKind passKindFromName(const std::string& name) {
    for (size_t i = 0; i < std::size(kKindNames); ++i)
        if (name == kKindNames[i]) return static_cast<PassKind>(i);
    return PassKind::Unknown;
}

const char* dxgiFormatName(uint32_t format) {
    for (const FormatName& f : kFormats)
        if (f.format == format) return f.name;
    return nullptr;
}

uint32_t dxgiFormatFromName(const std::string& name) {
    for (const FormatName& f : kFormats)
        if (name == f.name) return f.format;
    return 0;
}

std::string shaderKeyText(ShaderKey k) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(k));
    return buf;
}

bool readTextFile(const std::wstring& path, std::string& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    char buf[65536];
    size_t n;
    out.clear();
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    std::fclose(f);
    return true;
}

bool writeTextFile(const std::wstring& path, const std::string& text) {
    const std::wstring tmp = path + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"wb") != 0 || !f) return false;
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    std::fclose(f);
    return ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

json::Value shaderInfoToJson(const ShaderInfo& info) {
    json::Value v = json::Value::object();
    v.set("key", shaderKeyText(info.key));
    v.set("stage", kStageNames[info.stage >= 0 && info.stage < 5 ? info.stage : 0]);
    v.set("role", passKindName(info.role));
    v.set("material", info.material);
    json::Value inputs = json::Value::object();
    for (const auto& in : info.inputs) {
        json::Value e = json::Value::object();
        e.set("semantic", in.second.semantic);
        if (in.second.semanticIndex) e.set("semanticIndex", in.second.semanticIndex);
        e.set("offset", in.second.offset);
        if (const char* name = dxgiFormatName(in.second.format)) e.set("format", name);
        else e.set("format", in.second.format);
        if (in.second.slot) e.set("slot", in.second.slot);
        inputs.set(in.first, std::move(e));
    }
    v.set("inputs", std::move(inputs));
    json::Value cb = json::Value::object();
    for (const auto& field : info.cb) {
        json::Value e = json::Value::object();
        e.set("stage", kStageNames[field.second.stage >= 0 && field.second.stage < 5 ? field.second.stage : 0]);
        e.set("slot", field.second.slot);
        e.set("offset", field.second.offset);
        e.set("kind", field.second.kind);
        if (field.second.count != 1) e.set("count", field.second.count);
        cb.set(field.first, std::move(e));
    }
    v.set("cb", std::move(cb));
    json::Value textures = json::Value::object();
    for (const auto& t : info.textures) textures.set(t.first, t.second);
    v.set("textures", std::move(textures));
    v.set("confirmed", info.confirmed);
    v.set("coverage", static_cast<double>(info.coverage));
    v.set("seenFrames", static_cast<unsigned long long>(info.seenFrames));
    if (!info.notes.empty()) v.set("notes", info.notes);
    if (info.shared) v.set("shared", true);
    if (info.blend != BlendMode::Unknown) v.set("blend", blendModeName(info.blend));
    return v;
}

bool shaderInfoFromJson(const json::Value& v, ShaderInfo& info) {
    const json::Value* key = v.get("key");
    if (!key || !key->isString()) return false;
    info.key = std::strtoull(key->asString().c_str(), nullptr, 16);
    if (!info.key) return false;
    if (const json::Value* s = v.get("stage"); s && s->isString()) info.stage = stageFromName(s->asString());
    if (const json::Value* r = v.get("role"); r && r->isString()) info.role = passKindFromName(r->asString());
    if (const json::Value* m = v.get("material"); m && m->isString()) info.material = m->asString();
    info.inputs.clear();
    if (const json::Value* inputs = v.get("inputs"); inputs && inputs->isObject()) {
        for (const auto& m : inputs->members()) {
            ShaderInputField f;
            if (const json::Value* s = m.second.get("semantic"); s && s->isString()) f.semantic = s->asString();
            f.semanticIndex = numberOf(m.second.get("semanticIndex"));
            f.offset = numberOf(m.second.get("offset"));
            f.slot = numberOf(m.second.get("slot"));
            if (const json::Value* fmt = m.second.get("format")) f.format = fmt->isString() ? dxgiFormatFromName(fmt->asString()) : numberOf(fmt);
            info.inputs.emplace_back(m.first, std::move(f));
        }
    }
    info.cb.clear();
    if (const json::Value* cb = v.get("cb"); cb && cb->isObject()) {
        for (const auto& m : cb->members()) {
            CbField f;
            if (const json::Value* s = m.second.get("stage"); s && s->isString()) f.stage = stageFromName(s->asString());
            f.slot = numberOf(m.second.get("slot"));
            f.offset = numberOf(m.second.get("offset"));
            f.count = numberOf(m.second.get("count"), 1);
            if (const json::Value* k = m.second.get("kind"); k && k->isString()) f.kind = k->asString();
            info.cb.emplace_back(m.first, std::move(f));
        }
    }
    info.textures.clear();
    if (const json::Value* textures = v.get("textures"); textures && textures->isObject())
        for (const auto& m : textures->members()) info.textures.emplace_back(m.first, numberOf(&m.second));
    if (const json::Value* c = v.get("confirmed")) info.confirmed = c->asBool();
    if (const json::Value* c = v.get("coverage")) info.coverage = static_cast<float>(c->asNumber());
    if (const json::Value* c = v.get("seenFrames")) info.seenFrames = static_cast<uint64_t>(c->asNumber());
    if (const json::Value* n = v.get("notes"); n && n->isString()) info.notes = n->asString();
    const json::Value* shared = v.get("shared");
    info.shared = shared && shared->asBool();
    const json::Value* blend = v.get("blend");
    info.blend = blend && blend->isString() ? blendModeFromName(blend->asString()) : BlendMode::Unknown;
    return true;
}

const CbField* ShaderInfo::field(const char* name) const {
    for (const auto& f : cb)
        if (f.first == name) return &f.second;
    return nullptr;
}

bool ShaderTable::load(const std::wstring& path) {
    std::string text;
    if (!readTextFile(path, text)) return false;
    json::Value root;
    std::string error;
    if (!json::parse(text, root, &error)) {
        RTG_LOGE("table", "shader table not loaded: %s", error.c_str());
        return false;
    }
    const json::Value* shaders = root.get("shaders");
    if (!shaders || !shaders->isArray()) {
        RTG_LOGE("table", "shader table has no \"shaders\" array");
        return false;
    }
    TableState& s = state();
    std::unique_lock<std::shared_mutex> guard(s.lock);
    if (const json::Value* v = root.get("gameVersion"); v && v->isString()) s.gameVersion = v->asString();
    size_t loaded = 0;
    for (const json::Value& entry : shaders->items()) {
        ShaderInfo parsed;
        if (!shaderInfoFromJson(entry, parsed)) continue;
        std::unique_ptr<ShaderInfo>& slot = s.shaders[parsed.key];
        if (!slot) slot = std::make_unique<ShaderInfo>();
        *slot = std::move(parsed);   // in place: pointers handed out earlier stay valid
        ++loaded;
    }
    RTG_LOGI("table", "shader table: %zu entries loaded, game version '%s'", loaded, s.gameVersion.c_str());
    return true;
}

bool ShaderTable::save(const std::wstring& path) const {
    json::Value root = json::Value::object();
    json::Value shaders = json::Value::array();
    {
        TableState& s = state();
        std::shared_lock<std::shared_mutex> guard(s.lock);
        root.set("gameVersion", s.gameVersion);
        for (const auto& entry : s.shaders) shaders.push(shaderInfoToJson(*entry.second));
    }
    root.set("shaders", std::move(shaders));
    return writeTextFile(path, json::write(root));
}

const ShaderInfo* ShaderTable::find(ShaderKey k) const {
    if (!k) return nullptr;
    TableState& s = state();
    std::shared_lock<std::shared_mutex> guard(s.lock);
    auto it = s.shaders.find(k);
    return it == s.shaders.end() ? nullptr : it->second.get();
}

ShaderInfo& ShaderTable::upsert(ShaderKey k) {
    TableState& s = state();
    std::unique_lock<std::shared_mutex> guard(s.lock);
    std::unique_ptr<ShaderInfo>& slot = s.shaders[k];
    if (!slot) {
        slot = std::make_unique<ShaderInfo>();
        slot->key = k;
    }
    return *slot;
}

size_t ShaderTable::size() const {
    TableState& s = state();
    std::shared_lock<std::shared_mutex> guard(s.lock);
    return s.shaders.size();
}

std::vector<const ShaderInfo*> ShaderTable::all() const {
    TableState& s = state();
    std::shared_lock<std::shared_mutex> guard(s.lock);
    std::vector<const ShaderInfo*> out;
    out.reserve(s.shaders.size());
    for (const auto& entry : s.shaders) out.push_back(entry.second.get());
    return out;
}

PassKind ShaderTable::roleOf(const ShaderBinding& b) const {
    const ShaderInfo* vs = find(b.vs);
    const ShaderInfo* ps = find(b.ps);
    const PassKind fromVertex = vs ? vs->role : PassKind::Unknown;
    const PassKind fromPixel = ps ? ps->role : PassKind::Unknown;
    if (fromPixel != PassKind::Unknown && (fromVertex == PassKind::Unknown || vs->shared)) return fromPixel;
    return fromVertex;
}

BlendMode ShaderTable::blendOf(const ShaderBinding& b) const {
    const ShaderInfo* ps = find(b.ps);
    if (ps && ps->blend != BlendMode::Unknown) return ps->blend;
    const ShaderInfo* vs = find(b.vs);
    return vs ? vs->blend : BlendMode::Unknown;
}

std::string ShaderTable::gameVersion() const {
    TableState& s = state();
    std::shared_lock<std::shared_mutex> guard(s.lock);
    return s.gameVersion;
}

void ShaderTable::setGameVersion(const std::string& v) {
    TableState& s = state();
    std::unique_lock<std::shared_mutex> guard(s.lock);
    s.gameVersion = v;
}

bool ShaderTable::hasRole(PassKind kind) const {
    TableState& s = state();
    std::shared_lock<std::shared_mutex> guard(s.lock);
    for (const auto& entry : s.shaders)
        if (entry.second->role == kind) return true;
    return false;
}

ShaderTable& shaderTable() {
    static ShaderTable table;
    return table;
}
}  // namespace rtg
