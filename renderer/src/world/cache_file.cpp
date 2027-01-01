#include "world/cache_file.h"
#include "core/log.h"
#include <windows.h>
#include <algorithm>

namespace rtg::cachefile {
namespace {

#pragma pack(push, 1)
struct Header {
    uint32_t magic = 0;
    uint32_t formatVersion = 0;
    uint64_t payloadSize = 0;
    uint64_t payloadHash = 0;
};
#pragma pack(pop)

// Closes the handle on every path out of a function.
struct FileHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    ~FileHandle() { close(); }
    void close() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); h = INVALID_HANDLE_VALUE; }
    bool valid() const { return h != INVALID_HANDLE_VALUE; }
};

bool writeAll(HANDLE h, const uint8_t* data, size_t size) {
    constexpr size_t kChunk = 16u << 20;   // WriteFile takes a DWORD; chunks also keep each call short
    while (size > 0) {
        const DWORD want = static_cast<DWORD>(std::min(size, kChunk));
        DWORD done = 0;
        if (!WriteFile(h, data, want, &done, nullptr) || done != want) return false;
        data += done;
        size -= done;
    }
    return true;
}

bool readAll(HANDLE h, uint8_t* data, size_t size) {
    constexpr size_t kChunk = 16u << 20;
    while (size > 0) {
        const DWORD want = static_cast<DWORD>(std::min(size, kChunk));
        DWORD done = 0;
        if (!ReadFile(h, data, want, &done, nullptr) || done != want) return false;
        data += done;
        size -= done;
    }
    return true;
}

}  // namespace

std::wstring widen(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& wide) {
    if (wide.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string logName(const std::wstring& path) {
    static const std::wstring kRoot = L"rtg_renderer";
    size_t start = std::wstring::npos;
    for (size_t at = path.find(kRoot); at != std::wstring::npos; at = path.find(kRoot, at + 1)) {
        const size_t after = at + kRoot.size();
        const bool wholeName = (at == 0 || path[at - 1] == L'\\' || path[at - 1] == L'/') &&
                               after < path.size() && (path[after] == L'\\' || path[after] == L'/');
        if (wholeName) start = after + 1;   // the last such folder wins
    }
    if (start == std::wstring::npos) {
        const size_t slash = path.find_last_of(L"\\/");
        start = slash == std::wstring::npos ? 0 : slash + 1;
    }
    return narrow(path.substr(start));
}

bool ensureFolder(const std::wstring& folder) {
    if (folder.empty()) return false;
    const DWORD attr = GetFileAttributesW(folder.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES) return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const size_t slash = folder.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0 && folder[slash - 1] != L':') {
        if (!ensureFolder(folder.substr(0, slash))) return false;
    }
    return CreateDirectoryW(folder.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool exists(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool remove(const std::wstring& path) {
    return DeleteFileW(path.c_str()) != 0 || GetLastError() == ERROR_FILE_NOT_FOUND;
}

bool writeAtomic(const std::wstring& path, uint32_t magic, uint32_t formatVersion, const std::vector<uint8_t>& payload) {
    // The temp name carries the thread id so two workers writing different files never collide,
    // and two writing the same file each rename a complete one.
    const std::wstring temp = path + L"." + std::to_wstring(GetCurrentThreadId()) + L".tmp";
    Header header;
    header.magic = magic;
    header.formatVersion = formatVersion;
    header.payloadSize = payload.size();
    header.payloadHash = hash64(payload.data(), payload.size());
    {
        FileHandle f;
        f.h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (!f.valid()) {
            RTG_LOGW("cache", "cannot create %s (error %lu)", logName(temp).c_str(), GetLastError());
            return false;
        }
        const bool written = writeAll(f.h, reinterpret_cast<const uint8_t*>(&header), sizeof(header)) &&
                             writeAll(f.h, payload.data(), payload.size()) && FlushFileBuffers(f.h);
        if (!written) {
            RTG_LOGW("cache", "write failed for %s (error %lu)", logName(temp).c_str(), GetLastError());
            f.close();
            DeleteFileW(temp.c_str());
            return false;
        }
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        RTG_LOGW("cache", "rename to %s failed (error %lu)", logName(path).c_str(), GetLastError());
        DeleteFileW(temp.c_str());
        return false;
    }
    return true;
}

bool read(const std::wstring& path, uint32_t magic, uint32_t formatVersion, std::vector<uint8_t>& payload) {
    payload.clear();
    FileHandle f;
    f.h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (!f.valid()) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(f.h, &size) || size.QuadPart < static_cast<LONGLONG>(sizeof(Header))) return false;
    Header header;
    if (!readAll(f.h, reinterpret_cast<uint8_t*>(&header), sizeof(header))) return false;
    if (header.magic != magic || header.formatVersion != formatVersion) {
        RTG_LOGI("cache", "%s: other format (version %u, want %u), ignored", logName(path).c_str(), header.formatVersion, formatVersion);
        return false;
    }
    if (header.payloadSize != static_cast<uint64_t>(size.QuadPart) - sizeof(Header)) {
        RTG_LOGW("cache", "%s: size does not match its header, ignored", logName(path).c_str());
        return false;
    }
    payload.resize(static_cast<size_t>(header.payloadSize));
    if (!readAll(f.h, payload.data(), payload.size()) || hash64(payload.data(), payload.size()) != header.payloadHash) {
        RTG_LOGW("cache", "%s: checksum wrong, ignored", logName(path).c_str());
        payload.clear();
        return false;
    }
    return true;
}

}  // namespace rtg::cachefile
