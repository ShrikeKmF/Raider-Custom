#include "d3d12/shell_util.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <mutex>

namespace rtg::shell {

const std::wstring& dllFolder() {
    static std::wstring folder;
    static std::once_flag once;
    std::call_once(once, [] {
        HMODULE module = nullptr;
        // The address of any function in this DLL identifies the module.
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&nowMs), &module)) {
            wchar_t path[1024];
            const DWORD n = GetModuleFileNameW(module, path, 1024);
            if (n > 0 && n < 1024) {
                folder.assign(path, n);
                const size_t slash = folder.find_last_of(L"\\/");
                folder = slash == std::wstring::npos ? std::wstring() : folder.substr(0, slash + 1);
            }
        }
    });
    return folder;
}

std::vector<uint8_t> loadShaderBlob(const char* name) {
    std::wstring path = dllFolder() + L"shaders\\";
    for (const char* c = name; *c; ++c) path.push_back(static_cast<wchar_t>(*c));
    path += L".cso";
    std::vector<uint8_t> bytes;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) {
        RTG_LOGE("shell", "shader %s.cso not found next to the DLL (shaders\\)", name);
        return bytes;
    }
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0) {
        bytes.resize(static_cast<size_t>(size));
        if (fread(bytes.data(), 1, bytes.size(), f) != bytes.size()) bytes.clear();
    }
    fclose(f);
    if (bytes.empty()) RTG_LOGE("shell", "shader %s.cso could not be read", name);
    return bytes;
}

double nowMs() {
    static const double toMs = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1000.0 / static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * toMs;
}

}  // namespace rtg::shell
