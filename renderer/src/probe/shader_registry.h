// Every shader Arma creates while the hooks are in: its key (hash of the bytecode) and what D3DReflect
// says about it. Reflection runs on a job worker, never on the thread that created the shader.
#pragma once
#include "core/types.h"
#include <functional>
#include <string>
#include <vector>

namespace rtg::hook { struct ShaderRecord; }

namespace rtg::probe {

struct ReflectedVariable { std::string name, type; uint32_t offset = 0, size = 0, rows = 0, columns = 0, elements = 0; };
struct ReflectedBuffer { std::string name; uint32_t slot = 0, size = 0; std::vector<ReflectedVariable> variables; };
struct ReflectedTexture { std::string name; uint32_t slot = 0, dimension = 0; };
struct ReflectedInput { std::string semantic; uint32_t semanticIndex = 0, reg = 0, mask = 0; };

struct ShaderReflection {
    ShaderKey key = 0;
    int stage = 0;
    uint32_t bytecodeSize = 0;
    bool reflected = false;        // D3DReflect has run and the bytecode carried reflection data
    uint32_t instructionCount = 0;
    uint16_t cbMask = 0x3FFF;
    uint32_t srvMask = 0xFFFF;
    std::vector<ReflectedBuffer> buffers;
    std::vector<ReflectedTexture> textures;
    std::vector<ReflectedInput> inputs;
};

// Called by the hooks for each created shader.
void shaderCreated(hook::ShaderRecord* rec, ShaderKey key, int stage, const void* bytecode, size_t size);
bool reflection(ShaderKey key, ShaderReflection& out);
void forEachShader(const std::function<void(const ShaderReflection&)>& fn);
size_t shaderCount();
// Folder for bytecode dumps (<key>_<stage>.dxbc), written when settings().logShaders is on. Empty = no dumps.
// The dumps stay on this PC; they are for disassembling a shader while correcting shader_table.json.
void setDumpFolder(const std::wstring& folder);

}  // namespace rtg::probe
