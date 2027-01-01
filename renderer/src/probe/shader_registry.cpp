#include "probe/shader_registry.h"
#include "hook/registry.h"
#include "core/config.h"
#include "core/jobs.h"
#include "core/log.h"
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace rtg::probe {
namespace {
struct RegistryState {
    std::mutex lock;
    std::unordered_map<ShaderKey, ShaderReflection> shaders;
    std::wstring dumpFolder;
};
RegistryState& state() {
    static RegistryState* s = new RegistryState();
    return *s;
}

// DXBC container: "DXBC", 16-byte checksum, u32 one, u32 total size, u32 chunk count, u32 offsets[].
bool hasChunk(const uint8_t* data, size_t size, const char* fourcc) {
    if (size < 32 || memcmp(data, "DXBC", 4) != 0) return false;
    uint32_t count;
    memcpy(&count, data + 28, 4);
    if (count > 64 || 32 + static_cast<size_t>(count) * 4 > size) return false;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t offset;
        memcpy(&offset, data + 32 + i * 4, 4);
        if (static_cast<size_t>(offset) + 8 <= size && memcmp(data + offset, fourcc, 4) == 0) return true;
    }
    return false;
}

const char* variableTypeName(D3D_SHADER_VARIABLE_TYPE t) {
    switch (t) {
        case D3D_SVT_FLOAT: return "float";
        case D3D_SVT_INT: return "int";
        case D3D_SVT_UINT: return "uint";
        case D3D_SVT_BOOL: return "bool";
        default: return "other";
    }
}

void reflect(const std::vector<uint8_t>& code, ShaderReflection& out) {
    // Without an RDEF chunk D3DReflect reports no buffers at all, which would read as "uses none".
    if (!hasChunk(code.data(), code.size(), "RDEF")) return;
    ID3D11ShaderReflection* refl = nullptr;
    if (FAILED(D3DReflect(code.data(), code.size(), IID_ID3D11ShaderReflection, reinterpret_cast<void**>(&refl))) || !refl) return;
    D3D11_SHADER_DESC desc{};
    if (SUCCEEDED(refl->GetDesc(&desc))) {
        out.instructionCount = desc.InstructionCount;
        uint16_t cbMask = 0;
        uint32_t srvMask = 0;
        std::unordered_map<std::string, uint32_t> bufferSlot;
        for (UINT i = 0; i < desc.BoundResources; ++i) {
            D3D11_SHADER_INPUT_BIND_DESC bind{};
            if (FAILED(refl->GetResourceBindingDesc(i, &bind))) continue;
            if (bind.Type == D3D_SIT_CBUFFER) {
                if (bind.BindPoint < hook::kCbSlots) cbMask = static_cast<uint16_t>(cbMask | (1u << bind.BindPoint));
                bufferSlot[bind.Name ? bind.Name : ""] = bind.BindPoint;
            } else if (bind.Type == D3D_SIT_TEXTURE) {
                for (UINT n = 0; n < (bind.BindCount ? bind.BindCount : 1); ++n)
                    if (bind.BindPoint + n < 32) srvMask |= 1u << (bind.BindPoint + n);
                out.textures.push_back({bind.Name ? bind.Name : "", bind.BindPoint, static_cast<uint32_t>(bind.Dimension)});
            }
        }
        for (UINT i = 0; i < desc.ConstantBuffers; ++i) {
            ID3D11ShaderReflectionConstantBuffer* cb = refl->GetConstantBufferByIndex(i);
            D3D11_SHADER_BUFFER_DESC bd{};
            if (!cb || FAILED(cb->GetDesc(&bd)) || bd.Type != D3D_CT_CBUFFER) continue;
            ReflectedBuffer buffer;
            buffer.name = bd.Name ? bd.Name : "";
            buffer.size = bd.Size;
            auto slot = bufferSlot.find(buffer.name);
            buffer.slot = slot == bufferSlot.end() ? UINT32_MAX : slot->second;
            for (UINT v = 0; v < bd.Variables; ++v) {
                ID3D11ShaderReflectionVariable* var = cb->GetVariableByIndex(v);
                D3D11_SHADER_VARIABLE_DESC vd{};
                if (!var || FAILED(var->GetDesc(&vd))) continue;
                ReflectedVariable rv;
                rv.name = vd.Name ? vd.Name : "";
                rv.offset = vd.StartOffset;
                rv.size = vd.Size;
                D3D11_SHADER_TYPE_DESC td{};
                if (ID3D11ShaderReflectionType* type = var->GetType(); type && SUCCEEDED(type->GetDesc(&td))) {
                    rv.type = variableTypeName(td.Type);
                    rv.rows = td.Rows;
                    rv.columns = td.Columns;
                    rv.elements = td.Elements;
                }
                buffer.variables.push_back(std::move(rv));
            }
            out.buffers.push_back(std::move(buffer));
        }
        for (UINT i = 0; i < desc.InputParameters; ++i) {
            D3D11_SIGNATURE_PARAMETER_DESC pd{};
            if (FAILED(refl->GetInputParameterDesc(i, &pd))) continue;
            out.inputs.push_back({pd.SemanticName ? pd.SemanticName : "", pd.SemanticIndex, pd.Register, pd.Mask});
        }
        out.cbMask = cbMask;
        out.srvMask = srvMask;
        out.reflected = true;
    }
    refl->Release();
}

void applyMasks(ShaderKey key, uint16_t cbMask, uint32_t srvMask) {
    // The same bytecode can back several shader objects; all of them get the result.
    hook::registry().shaders.forEach([&](const void*, hook::ShaderRecord& rec) {
        if (rec.key != key) return;
        rec.cbMask.store(cbMask, std::memory_order_relaxed);
        rec.srvMask.store(srvMask, std::memory_order_relaxed);
    });
}

void dump(const std::wstring& folder, ShaderKey key, int stage, const std::vector<uint8_t>& code) {
    static const wchar_t* const kStage[] = {L"vs", L"ps", L"gs", L"hs", L"ds"};
    wchar_t name[64];
    swprintf_s(name, L"\\%016llx_%s.dxbc", static_cast<unsigned long long>(key), kStage[stage >= 0 && stage < 5 ? stage : 0]);
    const std::wstring path = folder + name;
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return;   // same key = same bytes
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return;
    std::fwrite(code.data(), 1, code.size(), f);
    std::fclose(f);
}
}  // namespace

void shaderCreated(hook::ShaderRecord* rec, ShaderKey key, int stage, const void* bytecode, size_t size) {
    RegistryState& s = state();
    std::wstring dumpFolder;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        auto found = s.shaders.find(key);
        if (found != s.shaders.end()) {
            if (found->second.reflected) {
                rec->cbMask.store(found->second.cbMask, std::memory_order_relaxed);
                rec->srvMask.store(found->second.srvMask, std::memory_order_relaxed);
            }
            return;   // seen before; if its reflection is still running, applyMasks will reach this record too
        }
        ShaderReflection& entry = s.shaders[key];
        entry.key = key;
        entry.stage = stage;
        entry.bytecodeSize = static_cast<uint32_t>(size);
        if (settings().logShaders) dumpFolder = s.dumpFolder;
    }
    const uint8_t* bytes = static_cast<const uint8_t*>(bytecode);
    auto code = std::make_shared<std::vector<uint8_t>>(bytes, bytes + size);
    jobs::run([code, key, stage, dumpFolder] {
        ShaderReflection result;
        reflect(*code, result);
        if (!dumpFolder.empty()) dump(dumpFolder, key, stage, *code);
        if (!result.reflected) return;   // masks stay "every slot": more is captured than needed, nothing is missed
        {
            RegistryState& st = state();
            std::lock_guard<std::mutex> guard(st.lock);
            ShaderReflection& entry = st.shaders[key];
            result.key = key;
            result.stage = stage;
            result.bytecodeSize = entry.bytecodeSize;
            entry = std::move(result);
        }
        ShaderReflection done;
        if (reflection(key, done)) applyMasks(key, done.cbMask, done.srvMask);
    }, nullptr, jobs::Priority::Background);
}

bool reflection(ShaderKey key, ShaderReflection& out) {
    RegistryState& s = state();
    std::lock_guard<std::mutex> guard(s.lock);
    auto found = s.shaders.find(key);
    if (found == s.shaders.end()) return false;
    out = found->second;
    return true;
}

void forEachShader(const std::function<void(const ShaderReflection&)>& fn) {
    RegistryState& s = state();
    std::lock_guard<std::mutex> guard(s.lock);
    for (const auto& entry : s.shaders) fn(entry.second);
}

size_t shaderCount() {
    RegistryState& s = state();
    std::lock_guard<std::mutex> guard(s.lock);
    return s.shaders.size();
}

void setDumpFolder(const std::wstring& folder) {
    if (!folder.empty()) CreateDirectoryW(folder.c_str(), nullptr);
    RegistryState& s = state();
    std::lock_guard<std::mutex> guard(s.lock);
    s.dumpFolder = folder;
}

}  // namespace rtg::probe
