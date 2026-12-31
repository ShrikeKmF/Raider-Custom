// Cache files shared by the map database and the asset cache: a fixed header (magic, format version,
// payload size, payload checksum) and an atomic write (temp file, flush, rename), so a crash or power
// cut mid-write leaves the old file or no file, never half a file.
#pragma once
#include "core/types.h"
#include <cstring>
#include <string>
#include <vector>

namespace rtg::cachefile {

bool ensureFolder(const std::wstring& folder);   // creates every missing level
// Writes header + payload to path. False on any failure (the old file, if any, is left alone).
bool writeAtomic(const std::wstring& path, uint32_t magic, uint32_t formatVersion, const std::vector<uint8_t>& payload);
// Reads and checks a file. False if missing, wrong magic/version, short, or the checksum is wrong.
bool read(const std::wstring& path, uint32_t magic, uint32_t formatVersion, std::vector<uint8_t>& payload);
bool exists(const std::wstring& path);
bool remove(const std::wstring& path);

// For log lines: the path below the rtg_renderer folder ("cache\\Altis_....mapdb"), or just the file
// name when the path is somewhere else. Absolute paths and the profile name never go into the log.
std::string logName(const std::wstring& path);

std::wstring widen(const std::string& utf8);
std::string narrow(const std::wstring& wide);

// Append-only little-endian writer.
class Writer {
public:
    std::vector<uint8_t> bytes;
    void raw(const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        bytes.insert(bytes.end(), b, b + n);
    }
    template <class T> void pod(const T& v) { raw(&v, sizeof(T)); }
    void u32(uint32_t v) { pod(v); }
    void u64(uint64_t v) { pod(v); }
    void f32(float v) { pod(v); }
    void str(const std::string& s) { u32(static_cast<uint32_t>(s.size())); raw(s.data(), s.size()); }
    template <class T> void podVector(const std::vector<T>& v) {
        u64(v.size());
        if (!v.empty()) raw(v.data(), v.size() * sizeof(T));
    }
};

// Bounds-checked reader: after any failed read ok() is false and every later read returns zeros.
class Reader {
public:
    Reader(const uint8_t* data, size_t size) : p_(data), end_(data + size) {}
    bool ok() const { return ok_; }
    size_t remaining() const { return static_cast<size_t>(end_ - p_); }
    bool raw(void* out, size_t n) {
        if (!ok_ || n > remaining()) { ok_ = false; std::memset(out, 0, n); return false; }
        std::memcpy(out, p_, n);
        p_ += n;
        return true;
    }
    template <class T> T pod() { T v{}; raw(&v, sizeof(T)); return v; }
    uint32_t u32() { return pod<uint32_t>(); }
    uint64_t u64() { return pod<uint64_t>(); }
    float f32() { return pod<float>(); }
    std::string str() {
        const uint32_t n = u32();
        if (!ok_ || n > remaining()) { ok_ = false; return {}; }
        std::string s(reinterpret_cast<const char*>(p_), n);
        p_ += n;
        return s;
    }
    template <class T> bool podVector(std::vector<T>& v) {
        const uint64_t n = u64();
        if (!ok_ || n > remaining() / sizeof(T)) { ok_ = false; v.clear(); return false; }
        v.resize(static_cast<size_t>(n));
        return n == 0 || raw(v.data(), static_cast<size_t>(n) * sizeof(T));
    }
private:
    const uint8_t* p_;
    const uint8_t* end_;
    bool ok_ = true;
};

}  // namespace rtg::cachefile
