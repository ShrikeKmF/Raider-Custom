// Package 12: off unless everything is recognised, and off for the rest of the session after any failure.
#include "safety/safety.h"
#include "hook/context_state.h"
#include "core/log.h"
#include <windows.h>
#include <tlhelp32.h>
#include <cwctype>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#pragma comment(lib, "version.lib")

namespace rtg::safety {
namespace {
std::atomic<OffReason> g_state{OffReason::None};
std::atomic<bool> g_checked{false};
std::atomic<Level> g_level{Level::Off};
std::atomic<Notifier> g_notifier{nullptr};
std::atomic<bool> g_crashedLastTime{false};
std::mutex g_lock;   // strings below
std::string g_detail, g_gameVersion;
std::wstring g_markerPath;
// The same path for process exit, where no lock may be taken: written once, then published by the flag.
wchar_t g_exitMarkerPath[MAX_PATH * 2] = {};
std::atomic<bool> g_exitMarkerSet{false};

std::wstring lowered(std::wstring text) {
    for (wchar_t& c : text) c = static_cast<wchar_t>(std::towlower(c));
    return text;
}

// Image name of the process that started this one, lower case; empty if it has gone or cannot be read.
std::wstring parentImageName() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return {};
    const DWORD self = GetCurrentProcessId();
    DWORD parent = 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
        if (entry.th32ProcessID == self) { parent = entry.th32ParentProcessID; break; }
    std::wstring name;
    if (parent) {
        entry.dwSize = sizeof(entry);
        for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
            if (entry.th32ProcessID == parent) { name = lowered(entry.szExeFile); break; }
    }
    CloseHandle(snapshot);
    return name;
}

// Started by BattlEye's launcher, or with BattlEye named on the command line: BattlEye is about to load
// even if its client module is not in the process yet. Either sign is enough; a false alarm only keeps
// the renderer off.
const char* battlEyeLaunchSign() {
    if (parentImageName().find(L"battleye") != std::wstring::npos) return "the game was started by the BattlEye launcher";
    const std::wstring commandLine = lowered(GetCommandLineW());
    if (commandLine.find(L"battleye") != std::wstring::npos || commandLine.find(L"-bepath") != std::wstring::npos)
        return "the game's command line names BattlEye";
    return nullptr;
}

std::wstring moduleFolder() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&moduleFolder), &self);
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(self, path, static_cast<DWORD>(std::size(path) - 1));
    std::wstring folder(path);
    const size_t slash = folder.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : folder.substr(0, slash);
}

// File version of the running exe, from its version resource. Level 1: nothing of Arma's memory is read.
std::string exeVersion() {
    wchar_t path[MAX_PATH * 2] = {};
    if (!GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path) - 1))) return {};
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(path, &handle);
    if (!size) return {};
    std::vector<uint8_t> data(size);
    if (!GetFileVersionInfoW(path, 0, size, data.data())) return {};
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || !info || length < sizeof(*info)) return {};
    char text[64];
    std::snprintf(text, sizeof(text), "%u.%u.%u.%u", HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
                  HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
    return text;
}

bool versionMatches(const std::string& pattern, const std::string& version) {
    if (!pattern.empty() && pattern.back() == '*') return version.compare(0, pattern.size() - 1, pattern, 0, pattern.size() - 1) == 0;
    return pattern == version;
}

Level levelFor(const std::string& version) {
    FILE* f = nullptr;
    const std::wstring path = moduleFolder() + L"\\supported_versions.txt";
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) {
        RTG_LOGW("safety", "supported_versions.txt not found next to the DLL");
        return Level::Off;
    }
    Level level = Level::Off;
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        char pattern[64] = {}, word[16] = {};
        if (line[0] == '#' || sscanf_s(line, "%63s %15s", pattern, static_cast<unsigned>(sizeof(pattern)), word, static_cast<unsigned>(sizeof(word))) < 1) continue;
        if (pattern[0] == '#' || !versionMatches(pattern, version)) continue;
        level = strcmp(word, "full") == 0 ? Level::Full : Level::ProbeOnly;   // anything but "full" is the careful choice
        break;
    }
    std::fclose(f);
    return level;
}
}  // namespace

// --- told by Windows when a module is loaded (ntdll's documented LdrRegisterDllNotification) ---
struct LdrString {
    USHORT Length;          // bytes
    USHORT MaximumLength;
    const wchar_t* Buffer;  // not null-terminated
};
struct LdrLoadedData {
    ULONG Flags;
    const LdrString* FullDllName;
    const LdrString* BaseDllName;
    void* DllBase;
    ULONG SizeOfImage;
};
using LdrNotifyFn = void(CALLBACK*)(ULONG reason, const LdrLoadedData* data, void* context);
using LdrRegisterFn = LONG(NTAPI*)(ULONG flags, LdrNotifyFn fn, void* context, void** cookie);

std::atomic<bool> g_battlEyeLoading{false};
std::atomic<void*> g_loadWake{nullptr};

// Runs inside Windows' module loader, with its lock held: atomics and SetEvent only. No log, no lock
// of ours, nothing that could load a module or wait for another thread.
void CALLBACK moduleLoaded(ULONG reason, const LdrLoadedData* data, void*) {
    static const wchar_t kName[] = L"beclient";
    constexpr size_t kLength = sizeof(kName) / sizeof(kName[0]) - 1;
    if (reason != 1 || !data || !data->BaseDllName || !data->BaseDllName->Buffer) return;   // 1 = loaded
    const LdrString& name = *data->BaseDllName;
    if (name.Length / sizeof(wchar_t) < kLength) return;
    for (size_t i = 0; i < kLength; ++i) {
        wchar_t c = name.Buffer[i];
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
        if (c != kName[i]) return;
    }
    g_battlEyeLoading.store(true);
    hook::detail::setLive(false);   // from the next D3D11 call on, every hook is a plain jump to the original
    if (void* wake = g_loadWake.load()) SetEvent(wake);
}

bool watchModuleLoads(void* wakeEvent) {
    static std::atomic<int> registered{0};   // 0 not tried, 1 registered, 2 not available
    g_loadWake.store(wakeEvent);
    int expected = 0;
    if (!registered.compare_exchange_strong(expected, 2)) return registered.load() == 1;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    FARPROC entry = ntdll ? GetProcAddress(ntdll, "LdrRegisterDllNotification") : nullptr;
    if (!entry) return false;
    LdrRegisterFn reg = nullptr;
    memcpy(&reg, &entry, sizeof(reg));
    void* cookie = nullptr;   // never unregistered: this module is pinned once anything of ours is hooked
    if (reg(0, &moduleLoaded, nullptr, &cookie) != 0) return false;
    registered.store(1);
    return true;
}

bool battlEyePresent() {
    static const bool launchedWithIt = battlEyeLaunchSign() != nullptr;   // cannot change while the process lives
    return launchedWithIt || g_battlEyeLoading.load() || GetModuleHandleW(L"BEClient_x64.dll") != nullptr || GetModuleHandleW(L"BEClient.dll") != nullptr;
}

OffReason checkAtLoad() {
    // BattlEye first, and nothing after it if found: no hooks, no threads, no files but the log line.
    const char* launchSign = battlEyeLaunchSign();
    if (!launchSign && battlEyePresent()) launchSign = "BEClient is loaded in this process";
    if (launchSign) {
        g_checked.store(true);
        trip(OffReason::BattlEye, launchSign);
        return state();
    }
    const std::string version = exeVersion();
    const Level level = version.empty() ? Level::Off : levelFor(version);
    {
        std::lock_guard<std::mutex> guard(g_lock);
        g_gameVersion = version;
    }
    g_level.store(level);
    g_checked.store(true);
    RTG_LOGI("safety", "game version %s: %s", version.empty() ? "(could not be read)" : version.c_str(),
             level == Level::Full ? "full" : (level == Level::ProbeOnly ? "probe only" : "not in supported_versions.txt"));
    if (level == Level::Off) trip(OffReason::UnknownGameVersion, version.empty() ? "could not read the game's version" : version.c_str());
    return state();
}

OffReason state() { return g_state.load(std::memory_order_acquire); }

const char* describe(OffReason r) {
    switch (r) {
        case OffReason::None: return "on";
        case OffReason::BattlEye: return "BattlEye is running; the renderer does not load with BattlEye";
        case OffReason::UnknownGameVersion: return "this Arma 3 version is not in supported_versions.txt";
        case OffReason::UnknownMap: return "this map is not supported";
        case OffReason::HookFailed: return "could not attach to Arma's Direct3D 11 calls";
        case OffReason::D3D12Unavailable: return "Direct3D 12 could not be started";
        case OffReason::FeatureLevel: return "the graphics card lacks a required Direct3D 12 feature";
        case OffReason::Crashed: return "a failure in the new renderer; original renderer for the rest of the session";
        case OffReason::UserOff: return "switched off in the settings";
    }
    return "off";
}

void trip(OffReason r, const char* detailText) {
    if (r == OffReason::None) return;
    OffReason expected = OffReason::None;
    if (!g_state.compare_exchange_strong(expected, r)) return;   // the first reason stands
    hook::detail::setLive(false);   // from the next D3D11 call on, Arma's renderer runs untouched
    {
        std::lock_guard<std::mutex> guard(g_lock);
        g_detail = detailText ? detailText : "";
    }
    RTG_LOGE("safety", "OFF: %s (%s)", describe(r), detailText ? detailText : "");
    if (Notifier fn = g_notifier.load(std::memory_order_acquire)) fn(r, detailText ? detailText : "");
}

bool active() { return g_checked.load() && g_state.load() == OffReason::None && !g_battlEyeLoading.load(); }

bool crashedLastTime() { return g_crashedLastTime.load(); }

Level allowedLevel() { return g_level.load(); }

std::string gameVersion() {
    std::lock_guard<std::mutex> guard(g_lock);
    return g_gameVersion;
}

std::string detail() {
    std::lock_guard<std::mutex> guard(g_lock);
    return g_detail;
}

void setRootFolder(const wchar_t* folder) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (!folder || !g_markerPath.empty()) return;
    g_markerPath = std::wstring(folder) + L"\\cutover_active.marker";
    if (g_markerPath.size() < std::size(g_exitMarkerPath)) {
        wmemcpy(g_exitMarkerPath, g_markerPath.c_str(), g_markerPath.size() + 1);
        g_exitMarkerSet.store(true, std::memory_order_release);
    }
    if (GetFileAttributesW(g_markerPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        g_crashedLastTime.store(true);
        DeleteFileW(g_markerPath.c_str());
        RTG_LOGW("safety", "the last session ended while cut-over was on; the player's settings need restoring");
    }
}

void setCrashMarker(bool present) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_markerPath.empty()) return;
    if (present) {
        HANDLE h = CreateFileW(g_markerPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    } else {
        DeleteFileW(g_markerPath.c_str());
    }
}

void clearCrashMarkerAtExit() {
    if (g_exitMarkerSet.load(std::memory_order_acquire)) DeleteFileW(g_exitMarkerPath);
}

void setNotifier(Notifier fn) { g_notifier.store(fn, std::memory_order_release); }

bool checkHr(long hr, const char* what) {
    if (hr >= 0) return true;
    char text[160];
    std::snprintf(text, sizeof(text), "%s failed: 0x%08lX", what ? what : "call", static_cast<unsigned long>(hr));
    trip(OffReason::Crashed, text);
    return false;
}

}  // namespace rtg::safety
