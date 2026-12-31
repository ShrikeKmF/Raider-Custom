// Small helpers shared by the shell (d3d12/) and the renderer (render/).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace rtg::shell {

// Folder the DLL was loaded from, with a trailing backslash. Shaders (shaders\*.cso) and the
// Agility SDK runtime (D3D12\D3D12Core.dll) sit next to the DLL.
const std::wstring& dllFolder();

// Reads shaders\<name>.cso from the DLL folder. Empty on failure (logged).
std::vector<uint8_t> loadShaderBlob(const char* name);

// Milliseconds from the performance counter.
double nowMs();

}  // namespace rtg::shell
