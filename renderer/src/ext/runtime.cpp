#include "ext/runtime.h"
#include "assets/asset_cache.h"
#include "capture/recorder.h"
#include "core/config.h"
#include "core/jobs.h"
#include "core/json.h"
#include "core/log.h"
#include "cutover/policy.h"
#include "d3d12/image_diff.h"
#include "d3d12/interop.h"
#include "hook/hooks.h"
#include "hook/registry.h"
#include "probe/probe.h"
#include "probe/shader_registry.h"
#include "probe/shader_table.h"
#include "render/renderer.h"
#include "safety/safety.h"
#include "viewmodes/view_state.h"
#include "world/map_db.h"
#include <windows.h>
#include <process.h>
#include <dxgi.h>
#include <shlobj.h>
#include <atomic>
#include <mutex>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

namespace rtg::runtime {
namespace {

constexpr uint32_t kProbeSampleEvery = 30;   // frames between full samples in probe mode

std::mutex g_lock;                       // init / shutdown / settings, all from Arma's script thread
bool g_baseReady = false;                // log, settings, safety check done
bool g_started = false;                  // hooks in, threads running
std::wstring g_root;
std::string g_world;
std::atomic<ExtensionCallback> g_callback{nullptr};
std::atomic<bool> g_rendererReady{false};
std::atomic<bool> g_allowPartial{false};
std::atomic<bool> g_tripSeen{false};
std::atomic<bool> g_firstPresent{false};
std::atomic<bool> g_stopService{false};
HANDLE g_serviceEvent = nullptr;
HANDLE g_service = nullptr;              // a handle, not a std::thread: nothing to run a destructor on at process exit
constexpr uint32_t kDrainMs = 3000;      // how long shutdown waits for a callback that is still running
bool g_rendererTouched = false;          // interop / renderer init was called (service thread; read after it stopped)
bool g_trialListenerAdded = false;
bool g_watchStarted = false;
HANDLE g_watchEvent = nullptr;   // wakes the watch thread; made once, never closed
bool g_stoppedUntilInit = false;         // "shutdown" was called: nothing starts again before the next "init"
std::atomic<bool> g_firstResizeDue{false};   // interop and renderer are made; their first sizing waits for a Present
std::mutex g_resizeLock;                 // renderer start-up against a resize arriving from Arma's thread

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

bool isFolder(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

// Arma writes other profiles' folder names with URL escapes ("My Name" -> "My%20Name").
std::wstring urlEscaped(const std::wstring& name) {
    std::wstring out;
    for (wchar_t c : name) {
        const bool plain = (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_' || c == L'-' || c == L'.' || c > 127;
        if (plain) {
            out += c;
        } else {
            wchar_t hex[8];
            swprintf_s(hex, L"%%%02X", static_cast<unsigned>(c));
            out += hex;
        }
    }
    return out;
}

// The name comes from a script and becomes part of a path: nothing that could step out of the profiles folder.
bool safeProfileName(const std::wstring& name) {
    return !name.empty() && name.find_first_of(L"\\/:") == std::wstring::npos && name.find(L"..") == std::wstring::npos;
}

bool isWindowsUserName(const std::wstring& name) {
    wchar_t user[257] = {};
    DWORD size = static_cast<DWORD>(std::size(user));
    return GetUserNameW(user, &size) && _wcsicmp(user, name.c_str()) == 0;
}

// SQF cannot read the profile folder, only the profile's name. Where Arma keeps profiles:
//   -profiles=<dir> on the command line:  <dir>\Users\<escaped name>
//   otherwise:  Documents\Arma 3 - Other Profiles\<escaped name>, and Documents\Arma 3 for the default
//   profile, which carries the Windows user's name.
// Empty when the folder for exactly this profile is not there: never another profile's folder instead.
std::wstring findProfileFolder(const std::wstring& profileName) {
    if (!safeProfileName(profileName)) return {};
    const std::wstring escaped = urlEscaped(profileName);
    const std::wstring commandLine = GetCommandLineW();
    const size_t at = commandLine.find(L"-profiles=");
    if (at != std::wstring::npos) {
        size_t begin = at + 10;
        const bool quotedWhole = at > 0 && commandLine[at - 1] == L'"';
        wchar_t stop = quotedWhole ? L'"' : L' ';
        if (begin < commandLine.size() && commandLine[begin] == L'"') { stop = L'"'; ++begin; }
        size_t end = commandLine.find(stop, begin);
        if (end == std::wstring::npos) end = commandLine.size();
        const std::wstring candidate = commandLine.substr(begin, end - begin) + L"\\Users\\" + escaped;
        return isFolder(candidate) ? candidate : std::wstring();
    }
    std::wstring documents;
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &known)) && known) documents = known;
    if (known) CoTaskMemFree(known);
    if (documents.empty()) return {};
    const std::wstring other = documents + L"\\Arma 3 - Other Profiles\\" + escaped;
    if (isFolder(other)) return other;
    const std::wstring standard = documents + L"\\Arma 3";
    if (isWindowsUserName(profileName) && isFolder(standard)) return standard;
    return {};
}

bool probeMode() { return settings().probeOnly || safety::allowedLevel() == safety::Level::ProbeOnly; }

std::wstring settingsPath() { return g_root + L"\\settings.ini"; }

void saveSettingsFile() {
    // A version that only allows the probe forces probeOnly for the session; the player's own choice is what is saved.
    saveSettings(settingsPath().c_str());
}

void tell(const char* function, const std::string& data) {
    if (ExtensionCallback cb = g_callback.load(std::memory_order_acquire)) cb("rtg_renderer", function, data.c_str());
}

// ---- callbacks on Arma's render thread: signal only ----

void onTripped(safety::OffReason, const char*) {
    g_tripSeen.store(true, std::memory_order_release);
    if (g_serviceEvent) SetEvent(g_serviceEvent);
}

void beforeUi(ID3D11DeviceContext* ctx, uint64_t recordingFrame) {
    // The number of the frame being recorded, the same one the injection function gets earlier in the
    // frame, so interop can tell that this frame already has the new image. (The newest finished snapshot,
    // and so the newest image the renderer can have, is one less.)
    if (g_rendererReady.load(std::memory_order_acquire)) interop::composeBeforeUi(ctx, recordingFrame);
}

void published(uint64_t) {
    if (g_rendererReady.load(std::memory_order_acquire)) renderer().wake();
    if (!g_firstPresent.exchange(true) && g_serviceEvent) SetEvent(g_serviceEvent);
}

class ResizeListener final : public hook::Listener {
public:
    uint32_t interests() const override { return hook::InterestPresent; }
    // Both run inside Arma's own Present / ResizeBuffers call on this swap chain, so it is alive here:
    // interop::resize is only ever called from these two places.
    void onResize(IDXGISwapChain* sc, uint32_t width, uint32_t height) override {
        if (!g_rendererReady.load(std::memory_order_acquire) || !sc) return;
        DXGI_SWAP_CHAIN_DESC desc{};
        if (FAILED(sc->GetDesc(&desc))) return;
        size(width, height, static_cast<uint32_t>(desc.BufferDesc.Format));
    }
    void onPresentBegin(IDXGISwapChain* sc) override {
        if (!sc || !g_firstResizeDue.exchange(false, std::memory_order_acq_rel)) return;
        // Once per start: the first sizing of the shared textures, which the service thread cannot do
        // because it has no way to know the swap chain is still there.
        DXGI_SWAP_CHAIN_DESC desc{};
        if (!safety::checkHr(sc->GetDesc(&desc), "IDXGISwapChain::GetDesc")) return;
        size(desc.BufferDesc.Width, desc.BufferDesc.Height, static_cast<uint32_t>(desc.BufferDesc.Format));
        renderer().setAllowPartialImage(g_allowPartial.load());
        g_rendererReady.store(true, std::memory_order_release);
        RTG_LOGI("runtime", "renderer started at %ux%u", desc.BufferDesc.Width, desc.BufferDesc.Height);
    }

private:
    static void size(uint32_t width, uint32_t height, uint32_t format) {
        std::lock_guard<std::mutex> guard(g_resizeLock);
        if (interop::resize(width, height, format)) renderer().resize({width, height, format});
    }
};
ResizeListener g_resizeListener;

// ---- our service thread: slow start-up work and housekeeping, never on Arma's threads ----

void startRenderer() {
    ID3D11Device* device = hook::armaDevice();
    if (!device || !safety::active()) return;
    try {
        g_rendererTouched = true;
        if (!interop::init(device)) {
            safety::trip(safety::OffReason::D3D12Unavailable, "interop::init failed");
            return;
        }
        if (!renderer().init(interop::device12())) {
            safety::trip(safety::OffReason::D3D12Unavailable, "renderer init failed");
            return;
        }
        g_firstResizeDue.store(true, std::memory_order_release);   // the rest happens at Arma's next Present
    } catch (const std::exception& e) {
        safety::trip(safety::OffReason::Crashed, e.what());
    } catch (...) {
        safety::trip(safety::OffReason::Crashed, "renderer start-up threw");
    }
}

// BattlEye can load after us (joining a protected server), during a mission or between two: from then on
// we do nothing at all. This thread lives from the first start to the end of the process because the
// creation hooks can be in between missions, when the service thread is not running.
unsigned __stdcall battlEyeWatchMain(void*) {
    SetThreadDescription(GetCurrentThread(), L"rtg watch");
    hook::setThreadInternal(true);
    for (;;) {
        // Woken at once when Windows reports a BEClient module loading (the hooks already pass straight
        // through by then); the half-second poll is the backup.
        if (g_watchEvent) WaitForSingleObject(g_watchEvent, 500);
        else Sleep(500);
        if (safety::state() == safety::OffReason::None && safety::battlEyePresent())
            safety::trip(safety::OffReason::BattlEye, "BEClient was loaded during the session");
        if (!hook::anyHookIn() || safety::active()) continue;
        hook::uninstall();   // after any trip, also one between missions: nothing of ours stays in Arma's functions
        log::flush();
    }
}

unsigned __stdcall serviceMain(void*) {
    SetThreadDescription(GetCurrentThread(), L"rtg service");
    hook::setThreadInternal(true);
    bool rendererTried = false, tripHandled = false;
    while (!g_stopService.load(std::memory_order_acquire)) {
        WaitForSingleObject(g_serviceEvent, 500);   // also how soon BattlEye loading late is noticed
        if (g_stopService.load(std::memory_order_acquire)) break;
        if (g_tripSeen.load(std::memory_order_acquire) && !tripHandled) {
            tripHandled = true;
            // Hooks are already passive; now take our patches out of Arma's D3D11 functions as well.
            cutover::setEnabled(false);
            g_rendererReady.store(false, std::memory_order_release);
            hook::uninstall();
            tell("state", std::string("off:") + safety::describe(safety::state()));
        }
        if (!rendererTried && g_firstPresent.load(std::memory_order_acquire) && safety::active() && settings().enabled && !probeMode()) {
            rendererTried = true;
            startRenderer();
        }
        log::flush();
    }
    return 0;
}

// ---- modes ----

void applyModes() {
    const bool on = safety::active() && settings().enabled;
    if (!on) {
        capture::setMode(capture::Mode::Off);
        cutover::setEnabled(false);
        return;
    }
    if (probeMode()) {
        capture::setMode(capture::Mode::Stats);
        capture::setFullEvery(kProbeSampleEvery);
        cutover::setEnabled(false);
        probe::start(g_root, safety::gameVersion());
    } else {
        probe::stop();
        capture::setFullEvery(0);
        capture::setMode(capture::Mode::Full);
        // Cut-over needs the version marked "full" and a shader table: without roles nothing may be skipped.
        cutover::setEnabled(settings().cutOver && safety::allowedLevel() == safety::Level::Full && shaderTable().size() > 0);
    }
}

std::wstring tablePath(const std::wstring& folder) { return folder + L"\\shader_table_" + widen(safety::gameVersion()) + L".json"; }

bool loadShaderTable() {
    // The profile's copy (a person's corrections) wins over the one shipped next to the DLL.
    wchar_t modulePath[MAX_PATH * 2] = {};
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&loadShaderTable), &self);
    GetModuleFileNameW(self, modulePath, static_cast<DWORD>(std::size(modulePath) - 1));
    std::wstring dllFolder(modulePath);
    dllFolder = dllFolder.substr(0, dllFolder.find_last_of(L"\\/"));
    ShaderTable& table = shaderTable();
    const bool loaded = table.load(tablePath(g_root)) || table.load(tablePath(dllFolder));
    if (!loaded)
        RTG_LOGI("runtime", "no shader table for game version %s: the renderer draws nothing until the probe's draft has been checked", safety::gameVersion().c_str());
    table.setGameVersion(safety::gameVersion());
    hook::refreshShaderRoles();
    capture::setUiRolesKnown(table.hasRole(PassKind::Ui));
    return loaded;
}

// Hooks, recorder, threads. Only when safety allows and the master switch is on.
bool startLocked() {
    if (g_started) return true;
    // Asked again at every start, not only once per game session: BattlEye may have come in since.
    if (safety::battlEyePresent()) {
        safety::trip(safety::OffReason::BattlEye, "BattlEye was found before the hooks went in");
        return false;
    }
    const std::wstring cache = g_root + L"\\cache";
    CreateDirectoryW(cache.c_str(), nullptr);
    mapDb().setCacheFolder(cache);
    assetCache().open(cache + L"\\assets");
    loadShaderTable();
    probe::setDumpFolder(settings().logShaders ? g_root + L"\\probe\\shaders" : std::wstring());

    // Listener order is call order: the recorder first, then whoever reads what it recorded.
    capture::setBeforeUiCallback(&beforeUi);
    capture::setPublishedCallback(&published);
    capture::install();
    if (!g_trialListenerAdded) {
        assets::installTrialListener();
        g_trialListenerAdded = true;
    }
    cutover::installReadbackAnswers();
    hook::addListener(&g_resizeListener);
    applyModes();

    if (!hook::install()) {
        safety::trip(safety::OffReason::HookFailed, "see the lines above in the log");
        return false;
    }
    jobs::start();
    g_stopService.store(false);
    // Made once and never closed: a safety trip on any thread may signal it at any time.
    if (!g_serviceEvent) g_serviceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_firstResizeDue.store(false);
    g_tripSeen.store(false);
    g_rendererTouched = false;
    g_service = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, &serviceMain, nullptr, 0, nullptr));
    if (!g_watchStarted) {
        g_watchStarted = true;
        g_watchEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);   // never closed, as the thread never ends
        if (!safety::watchModuleLoads(g_watchEvent))
            RTG_LOGW("runtime", "Windows would not report module loads; BattlEye loading later is noticed by polling only");
        if (const uintptr_t watch = _beginthreadex(nullptr, 0, &battlEyeWatchMain, nullptr, 0, nullptr)) CloseHandle(reinterpret_cast<HANDLE>(watch));
    }
    g_started = true;
    return true;
}

// The reverse of startLocked, in the one order that is safe:
//   1. stop changing what Arma draws;  2. stop our service thread;  3. stop listener callbacks and wait
//   until none is running;  4. take the hooks out;  5. take the listeners out;  6. free what they used.
// After it "init" (or enabled = 1) starts everything again.
// betweenMissions: the hooks that note what Arma creates stay in (hook::suspend), so shaders and buffers
// made before the next "init" are known to it. Everything else is the same full stop.
void stopLocked(bool betweenMissions) {
    if (!g_started) {
        if (!betweenMissions) hook::uninstall();   // off means off: the creation hooks go as well
        return;
    }
    cutover::setEnabled(false);
    assets::trialAbort();
    g_stopService.store(true);
    if (g_serviceEvent) SetEvent(g_serviceEvent);
    if (g_service) {
        WaitForSingleObject(g_service, INFINITE);
        CloseHandle(g_service);
        g_service = nullptr;
    }

    const bool drained = hook::pauseListeners(kDrainMs);
    if (drained) probe::stop();   // releases its queries while Arma's device is still known to the hooks
    // A staging read answered by cut-over must get its Unmap while the hooks are still in to swallow it.
    if (!hook::waitAnsweredMaps(500)) RTG_LOGW("runtime", "a readback answered by cut-over was still mapped when the hooks came out");
    if (betweenMissions && drained) hook::suspend();
    else hook::uninstall();
    g_firstResizeDue.store(false);
    g_started = false;
    g_firstPresent.store(false);
    if (!drained) {
        // A callback of ours is still running on one of Arma's threads. Freeing what it uses would crash
        // the game, so nothing is freed and nothing starts again this session.
        g_rendererReady.store(false, std::memory_order_release);
        safety::trip(safety::OffReason::Crashed, "a hook callback did not finish during shutdown; nothing was freed");
        return;
    }
    capture::setMode(capture::Mode::Off);
    hook::removeListener(&g_resizeListener);
    capture::remove();
    cutover::reset();
    g_rendererReady.store(false, std::memory_order_release);
    if (g_rendererTouched) {
        std::lock_guard<std::mutex> resize(g_resizeLock);
        renderer().shutdown();
        interop::shutdown();
        g_rendererTouched = false;
    }
    assetCache().flushNow();
    mapDb().saveNow();
    jobs::stop();
    RTG_LOGI("runtime", "stopped: hooks out, renderer released");
}

// After settings or forced values changed: start, stop or switch modes to match.
void applySettingsLocked() {
    if (!g_baseReady) return;
    if (safety::active() && settings().enabled) {
        if (g_stoppedUntilInit) return;   // after "shutdown" only the next "init" starts anything
        if (startLocked()) applyModes();
    } else {
        stopLocked(false);   // off means off: as if the mod had never started
    }
}

}  // namespace

void setCallback(ExtensionCallback fn) { g_callback.store(fn, std::memory_order_release); }

std::string stateText() {
    if (!g_baseReady) return "off:not initialised";
    if (!safety::active()) return std::string("off:") + safety::describe(safety::state());
    if (!settings().enabled) return std::string("off:") + safety::describe(safety::OffReason::UserOff);
    return "on";
}

std::string init(const std::string& profileName, const std::string& productVersion, const std::string& world, const std::string& mapVersion) {
    std::lock_guard<std::mutex> guard(g_lock);
    g_world = world;
    g_stoppedUntilInit = false;
    clearForcedSettings();   // what another server forced does not carry over; this one sends its own after init
    if (g_baseReady && safety::active() && safety::battlEyePresent()) safety::trip(safety::OffReason::BattlEye, "BattlEye was found at init");
    if (!g_baseReady) {
        const std::wstring profile = findProfileFolder(widen(profileName));
        if (profile.empty()) {
            // No folder, so no log file: this line reaches a debugger only. The name is not repeated in it.
            RTG_LOGW("runtime", "the profile's folder was not found; the renderer stays off");
            return "off:could not find the profile folder";
        }
        g_root = profile + L"\\rtg_renderer";
        log::init(g_root.c_str());
        RTG_LOGI("runtime", "init: game %s, world %s, map version %s", productVersion.c_str(), world.c_str(), mapVersion.c_str());
        loadSettings(settingsPath().c_str());
        safety::setRootFolder(g_root.c_str());
        safety::setNotifier(&onTripped);
        safety::checkAtLoad();
        g_baseReady = true;
    } else {
        RTG_LOGI("runtime", "init again: world %s, map version %s", world.c_str(), mapVersion.c_str());
    }
    if (safety::active() && settings().enabled && startLocked()) applyModes();
    log::flush();
    const std::string state = stateText();
    return state == "on" ? "ok" : state;
}

void shutdown() {
    std::lock_guard<std::mutex> guard(g_lock);
    if (!g_baseReady) return;
    RTG_LOGI("runtime", "shutdown");
    stopLocked(true);
    g_stoppedUntilInit = true;
    clearForcedSettings();
    saveSettingsFile();
    safety::setCrashMarker(false);
    log::flush();
}

void processExit() {
    // Under the loader lock, with every other thread already ended wherever it happened to be: no lock
    // may be waited for, no thread joined, no D3D or hook touched. Reaching here means the game closed
    // in the normal way, so the crash marker goes; the log's last lines are written only if its lock is free.
    safety::clearCrashMarkerAtExit();
    log::flushAtExit();
}

bool initialised() { return g_baseReady; }

void setAllowPartialImage(bool allow) {
    g_allowPartial.store(allow);
    if (g_rendererReady.load(std::memory_order_acquire)) renderer().setAllowPartialImage(allow);
}

bool reloadShaderTable() {
    std::lock_guard<std::mutex> guard(g_lock);
    return g_started && loadShaderTable();
}

// For showing to the player. Relative to the profile: the full path holds the Windows user's name, and
// what SQF is told can end up in an .rpt file that gets passed around.
std::string logPath() { return "(profile folder)\\rtg_renderer\\rtg_renderer.log"; }

std::string settingChanged(const std::string& key) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_baseReady) {
        applySettingsLocked();
        saveSettingsFile();
    }
    std::string value;
    getSetting(key, value);
    return value;
}

void forceSettings(const std::vector<std::pair<std::string, std::string>>& pairs) {
    std::lock_guard<std::mutex> guard(g_lock);
    const std::vector<bool> accepted = replaceForcedSettings(pairs);
    for (size_t i = 0; i < pairs.size(); ++i) {
        const auto& pair = pairs[i];
        if (accepted[i]) RTG_LOGI("runtime", "forced by the server for this session: %s = %s", pair.first.c_str(), pair.second.c_str());
        else RTG_LOGW("runtime", "forced setting ignored (not on the list, or a value that is not allowed): %s = %s", pair.first.c_str(), pair.second.c_str());
    }
    if (pairs.empty()) RTG_LOGI("runtime", "forced settings cleared");
    applySettingsLocked();   // nothing is saved: settings.ini keeps the player's own values
}

std::string levelText() {
    if (!g_baseReady || safety::allowedLevel() == safety::Level::Off) return "off";
    return probeMode() ? "probe" : "full";
}

bool cutOverActive() {
    return runtimeFlags().cutOverActive.load(std::memory_order_relaxed) && safety::active() && g_rendererReady.load(std::memory_order_acquire);
}

std::string statusJson() {
    using json::Value;
    Value root = Value::object();
    const std::string state = stateText();
    root.set("state", state == "on" ? (probeMode() ? "probe" : "on") : "off");
    root.set("reason", state == "on" ? "" : state.substr(4));
    root.set("detail", safety::detail());
    root.set("gameVersion", safety::gameVersion());
    root.set("crashedLastTime", safety::crashedLastTime());
    root.set("hooks", hook::installed());
    const capture::FrameStats st = capture::lastStats();
    root.set("frame", static_cast<unsigned long long>(st.frameNumber));
    root.set("fps", st.frameMs > 0 ? 1000.0 / st.frameMs : 0.0);
    Value counts = Value::object();
    counts.set("draws", st.draws);
    counts.set("drawsDeferred", st.drawsDeferred);
    counts.set("passes", st.passes);
    counts.set("commandLists", st.commandLists);
    counts.set("drawsUnknownShader", st.drawsUnknownShader);
    counts.set("skippedDraws", st.skippedDraws);
    counts.set("shaders", static_cast<unsigned long long>(probe::shaderCount()));
    counts.set("shaderTableEntries", static_cast<unsigned long long>(shaderTable().size()));
    counts.set("workers", jobs::workerCount());
    counts.set("recordsMadeAtBind", static_cast<unsigned long long>(hook::recordsMadeAtBind()));
    root.set("counts", std::move(counts));
    Value timings = Value::object();
    timings.set("frameMs", st.frameMs);
    timings.set("uiFirstDraw", st.uiFirstDraw == UINT32_MAX ? Value() : Value(st.uiFirstDraw));
    timings.set("composed", st.composed);
    // Our own time inside Arma's D3D11 calls, from the newest timed frame (one in capture::kTimingEvery).
    timings.set("hookMsMainThread", st.hookMsMainThread);
    timings.set("hookMsOtherThreads", st.hookMsOtherThreads);
    timings.set("hookTimedFrame", static_cast<unsigned long long>(st.hookTimedFrame));
    if (g_rendererReady.load()) {
        const Renderer::Stats rs = renderer().lastStats();
        timings.set("rendererGpuMs", rs.gpuMs);
        timings.set("rendererCpuMs", rs.cpuMs);
        timings.set("instancesDrawn", rs.instancesDrawn);
        timings.set("instancesCulled", rs.instancesCulled);
        timings.set("unknownMaterials", rs.unknownMaterials);
    }
    root.set("timings", std::move(timings));
    if (g_rendererReady.load()) {
        const interop::ShellStats sh = interop::shellStats();
        Value shell = Value::object();
        shell.set("cpuMsAvg", sh.cpuMsAvg);
        shell.set("cpuMsMax", sh.cpuMsMax);
        shell.set("gpuMsAvg", sh.gpuMsAvg);
        shell.set("gpuMsMax", sh.gpuMsMax);
        shell.set("composed", static_cast<unsigned long long>(sh.composed));
        shell.set("kept", static_cast<unsigned long long>(sh.kept));
        root.set("shell", std::move(shell));

        const Renderer::DetailedStats d = renderer().detailedStats();
        Value r = Value::object();
        r.set("frame", static_cast<unsigned long long>(d.frame));
        r.set("imageComplete", d.imageComplete);
        r.set("reason", d.reason ? d.reason : "");
        Value stages = Value::array();
        for (double ms : d.gpuStageMs) stages.push(ms);
        r.set("gpuStageMs", std::move(stages));
        r.set("cpuFrameMs", d.cpuFrameMs);
        Value threads = Value::array();
        for (uint32_t i = 0; i < d.threadCount && i < 32; ++i) threads.push(d.threadMs[i]);
        r.set("threadMs", std::move(threads));
        r.set("instances", d.instances);
        r.set("instancesVisible", d.instancesVisible);
        r.set("clustersDrawn", d.clustersDrawn);
        r.set("drawsDropped", d.drawsDropped);
        r.set("movingItems", d.movingItems);
        r.set("effectDraws", d.effectDraws);
        r.set("worldDraws", d.worldDraws);
        r.set("coveredByStatic", d.coveredByStatic);
        r.set("loading", d.loading);
        r.set("notUnderstood", d.notUnderstood);
        r.set("keptByArma", d.keptByArma);
        r.set("staticObjects", d.staticObjects);
        r.set("staticModelsUsed", d.staticModelsUsed);
        r.set("staticModelsReady", d.staticModelsReady);
        r.set("meshesLoading", d.meshesLoading);
        r.set("texturesLoading", d.texturesLoading);
        r.set("meshesFailed", d.meshesFailed);
        r.set("unknownMaterials", d.unknownMaterials);
        r.set("geometryBytes", static_cast<unsigned long long>(d.geometryBytes));
        r.set("textureBytes", static_cast<unsigned long long>(d.textureBytes));
        Value light = Value::array();
        for (bool b : d.lightFromArma) light.push(b);
        r.set("lightFromArma", std::move(light));
        root.set("renderer", std::move(r));

        const imagediff::Result diff = imagediff::lastResult();
        Value dv = Value::object();
        dv.set("valid", diff.valid);
        dv.set("mean", static_cast<double>(diff.mean));
        dv.set("max", static_cast<double>(diff.max));
        dv.set("fractionOver", static_cast<double>(diff.fractionOver));
        dv.set("serial", static_cast<unsigned long long>(diff.serial));
        root.set("imageDiff", std::move(dv));
    }
    if (probe::running()) {
        const probe::Summary p = probe::summary();
        Value pv = Value::object();
        pv.set("frames", static_cast<unsigned long long>(p.frames));
        pv.set("sampledFrames", static_cast<unsigned long long>(p.sampledFrames));
        pv.set("gate2", p.gate2);
        pv.set("gate2Confirmed", p.gate2Confirmed);
        pv.set("shareUnknownShader", p.shareUnknownShader);
        pv.set("hookMsImmediate", p.avgHookMsImmediate);
        pv.set("hookNsPerCall", p.avgHookNsPerCall);
        root.set("probe", std::move(pv));
    }
    const cutover::Stats cs = cutover::stats();
    Value cut = Value::object();
    cut.set("enabled", cutover::enabled());
    cut.set("drawsSkipped", static_cast<unsigned long long>(cs.drawsSkipped));
    cut.set("queriesAnswered", static_cast<unsigned long long>(cs.queriesAnswered));
    cut.set("mapsAnswered", static_cast<unsigned long long>(cs.mapsAnswered));
    cut.set("skippingNow", cutover::skippingNow());
    cut.set("active", cutOverActive());
    cut.set("newImage", runtimeFlags().newImage.load());
    cut.set("framesInjected", static_cast<unsigned long long>(cs.framesInjected));
    cut.set("injectFailures", static_cast<unsigned long long>(cs.injectFailures));
    root.set("cutOver", std::move(cut));
    if (g_started) {
        const MapDb::Stats ms = mapDb().stats();
        Value map = Value::object();
        map.set("world", g_world);
        map.set("objects", static_cast<unsigned long long>(ms.objects));
        map.set("complete", ms.complete);
        root.set("map", std::move(map));
        root.set("viewMode", viewModeName(lastViewMode()));
    }
    return json::write(root, -1);
}

}  // namespace rtg::runtime
