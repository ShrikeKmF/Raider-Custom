// Log file writer. One file per session: the previous sessions are kept as .1.log to .3.log.
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <string>

namespace rtg::log {
namespace {
constexpr size_t kBufferSize = 64 * 1024;
constexpr int kKeptSessions = 3;

SRWLOCK g_lock = SRWLOCK_INIT;
HANDLE g_file = INVALID_HANDLE_VALUE;
char g_buffer[kBufferSize];
size_t g_used = 0;

void flushLocked() {
    if (g_file != INVALID_HANDLE_VALUE && g_used > 0) {
        DWORD written = 0;
        WriteFile(g_file, g_buffer, static_cast<DWORD>(g_used), &written, nullptr);
    }
    g_used = 0;
}

std::wstring sessionName(const std::wstring& folder, int n) {
    return n == 0 ? folder + L"\\rtg_renderer.log" : folder + L"\\rtg_renderer." + std::to_wstring(n) + L".log";
}
}  // namespace

void init(const wchar_t* folder) {
    AcquireSRWLockExclusive(&g_lock);
    if (g_file == INVALID_HANDLE_VALUE && folder) {
        std::wstring dir(folder);
        CreateDirectoryW(dir.c_str(), nullptr);
        DeleteFileW(sessionName(dir, kKeptSessions).c_str());
        for (int n = kKeptSessions; n > 0; --n)
            MoveFileW(sessionName(dir, n - 1).c_str(), sessionName(dir, n).c_str());
        g_file = CreateFileW(sessionName(dir, 0).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void write(Level lvl, const char* module, const char* fmt, ...) {
    static const char* const kNames[] = {"DBG", "INF", "WRN", "ERR"};
    char line[2048];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int head = std::snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u %s [%5lu] %-8s ", t.wHour, t.wMinute, t.wSecond,
                             t.wMilliseconds, kNames[static_cast<int>(lvl) & 3], GetCurrentThreadId(), module ? module : "");
    if (head < 0) return;
    va_list args;
    va_start(args, fmt);
    int body = std::vsnprintf(line + head, sizeof(line) - static_cast<size_t>(head) - 2, fmt, args);
    va_end(args);
    if (body < 0) body = 0;
    size_t len = static_cast<size_t>(head) + static_cast<size_t>(body);
    if (len > sizeof(line) - 2) len = sizeof(line) - 2;   // a long message is cut, never overflows
    line[len++] = '\r';
    line[len++] = '\n';

    AcquireSRWLockExclusive(&g_lock);
    if (g_file == INVALID_HANDLE_VALUE) {
        // Before init there is no folder yet; the debugger output is the only place to say anything.
        line[len - 2] = '\n';
        line[len - 1] = 0;
        OutputDebugStringA(line);
    } else {
        if (g_used + len > kBufferSize) flushLocked();
        memcpy(g_buffer + g_used, line, len);
        g_used += len;
        if (lvl >= Level::Warn) flushLocked();   // problems must survive a crash that follows them
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void flush() {
    AcquireSRWLockExclusive(&g_lock);
    flushLocked();
    ReleaseSRWLockExclusive(&g_lock);
}

void flushAtExit() {
    // The other threads are gone; one of them may have been stopped while it held the lock. Never wait for it.
    if (!TryAcquireSRWLockExclusive(&g_lock)) return;
    flushLocked();
    ReleaseSRWLockExclusive(&g_lock);
}
}  // namespace rtg::log
