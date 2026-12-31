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
#include <dxgi.h>
#include <shlobj.h>
#include <atomic>
#include <mutex>
#include <thread>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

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
std::thread g_service;
std::mutex g_resizeLock;                 // renderer start-up against a resize arriving from Arma's thread

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string narrow(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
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

// SQF cannot read the profile folder, only the profile's name. Where Arma keeps profiles:
//   -profiles=<dir> on the command line:  <dir>\Users\<name>  (or <dir> itself)
//   otherwise:  Documents\Arma 3 - Other Profiles\<name>, or Documents\Arma 3 for the default profile.
std::wstring findProfileFolder(const std::wstring& profileName) {
    const std::wstring commandLine = GetCommandLineW();
    const size_t at = commandLine.find(L"-profiles=");
    if (at != std::wstring::npos) {
        size_t begin = at + 10;
        const bool quotedWhole = at > 0 && commandLine[at - 1] == L'"';
        wchar_t stop = quotedWhole ? L'"' : L' ';
        if (begin < commandLine.size() && commandLine[begin] == L'"') { stop = L'"'; ++begin; }
        size_t end = commandLine.find(stop, begin);
        if (end == std::wstring::npos) end = commandLine.size();
        const std::wstring base = commandLine.substr(begin, end - begin);
        for (const std::wstring& candidate : {base + L"\\Users\\" + profileName, base + L"\\Users\\" + urlEscaped(profileName), base})
            if (isFolder(candidate)) return candidate;
    }
    std::wstring documents;
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &known)) && known) documents = known;
    if (known) CoTaskMemFree(known);
    if (documents.empty()) return {};
    for (const std::wstring& candidate : {documents + L"\\Arma 3 - Other Profiles\\" + urlEscaped(profileName),
                                          documents + L"\\Arma 3 - Other Profiles\\" + profileName, documents + L"\\Arma 3"})
        if (isFolder(candidate)) return candidate;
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
    // The newest finished snapshot is the frame before the one being recorded; that is the image the
    // renderer can have ready.
    if (g_rendererReady.load(std::memory_order_acquire)) interop::composeBeforeUi(ctx, recordingFrame ? recordingFrame - 1 : 0);
}

void published(uint64_t) {
    if (g_rendererReady.load(std::memory_order_acquire)) renderer().wake();
    if (!g_firstPresent.exchange(true) && g_serviceEvent) SetEvent(g_serviceEvent);
}

class ResizeListener final : public hook::Listener {
public:
    uint32_t interests() const override { return hook::InterestPresent; }
    void onResize(IDXGISwapChain* sc, uint32_t width, uint32_t height) override {
        if (!g_rendererReady.load(std::memory_order_acquire) || !sc) return;
        DXGI_SWAP_CHAIN_DESC desc{};
        if (FAILED(sc->GetDesc(&desc))) return;
        std::lock_guard<std::mutex> guard(g_resizeLock);
        if (interop::resize(width, height, static_cast<uint32_t>(desc.BufferDesc.Format)))
            renderer().resize({width, height, static_cast<uint32_t>(desc.BufferDesc.Format)});
    }
};
ResizeListener g_resizeListener;

// ---- our service thread: slow start-up work and housekeeping, never on Arma's threads ----

void startRenderer() {
    ID3D11Device* device = hook::armaDevice();
    IDXGISwapChain* swapChain = hook::armaSwapChain();
    if (!device || !swapChain || !safety::active()) return;
    try {
        if (!interop::init(device)) {
            safety::trip(safety::OffReason::D3D12Unavailable, "interop::init failed");
            return;
        }
        if (!renderer().init(interop::device12())) {
            safety::trip(safety::OffReason::D3D12Unavailable, "renderer init failed");
            return;
        }
        DXGI_SWAP_CHAIN_DESC desc{};
        if (!safety::checkHr(swapChain->GetDesc(&desc), "IDXGISwapChain::GetDesc")) return;
        std::lock_guard<std::mutex> guard(g_resizeLock);
        if (interop::resize(desc.BufferDesc.Width, desc.BufferDesc.Height, static_cast<uint32_t>(desc.BufferDesc.Format)))
            renderer().resize({desc.BufferDesc.Width, desc.BufferDesc.Height, static_cast<uint32_t>(desc.BufferDesc.Format)});
        renderer().setAllowPartialImage(g_allowPartial.load());
        g_rendererReady.store(true, std::memory_order_release);
        RTG_LOGI("runtime", "renderer started at %ux%u", desc.BufferDesc.Width, desc.BufferDesc.Height);
    } catch (const std::exception& e) {
        safety::trip(safety::OffReason::Crashed, e.what());
    } catch (...) {
        safety::trip(safety::OffReason::Crashed, "renderer start-up threw");
    }
}

void serviceMain() {
    SetThreadDescription(GetCurrentThread(), L"rtg service");
    hook::setThreadInternal(true);
    bool rendererTried = false, tripHandled = false;
    while (!g_stopService.load(std::memory_order_acquire)) {
        WaitForSingleObject(g_serviceEvent, 2000);
        if (g_stopService.load(std::memory_order_acquire)) break;
        // BattlEye can load after us (joining a protected server): from then on we do nothing at all.
        if (safety::active() && safety::battlEyePresent()) safety::trip(safety::OffReason::BattlEye, "BEClient was loaded during the session");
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
        cutover::setEnabled(settings().cutOver && safety::allowedLevel() == safety::Level::Full);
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
    assets::installTrialListener();
    cutover::installReadbackAnswers();
    hook::addListener(&g_resizeListener);
    applyModes();

    if (!hook::install()) {
        safety::trip(safety::OffReason::HookFailed, "see the lines above in the log");
        return false;
    }
    jobs::start();
    g_stopService.store(false);
    g_serviceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_service = std::thread(serviceMain);
    g_started = true;
    return true;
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
    if (!g_baseReady) {
        const std::wstring profile = findProfileFolder(widen(profileName));
        if (profile.empty()) return "off:could not find the profile folder";   // nowhere to log, either
        g_root = profile + L"\\rtg_renderer";
        log::init(g_root.c_str());
        RTG_LOGI("runtime", "init: profile '%s', game %s, world %s, map version %s", profileName.c_str(), productVersion.c_str(), world.c_str(), mapVersion.c_str());
        loadSettings(settingsPath().c_str());
        safety::setRootFolder(g_root.c_str());
        safety::setNotifier(&onTripped);
        safety::checkAtLoad();
        g_baseReady = true;
    }
    if (safety::active() && settings().enabled) startLocked();
    log::flush();
    const std::string state = stateText();
    return state == "on" ? "ok" : state;
}

void shutdown() {
    std::lock_guard<std::mutex> guard(g_lock);
    if (!g_baseReady) return;
    RTG_LOGI("runtime", "shutdown");
    if (g_started) {
        // Reverse of start: stop changing Arma first, then our threads, then the hooks.
        cutover::setEnabled(false);
        capture::setMode(capture::Mode::Off);
        g_stopService.store(true);
        SetEvent(g_serviceEvent);
        if (g_service.joinable()) g_service.join();
        CloseHandle(g_serviceEvent);
        g_serviceEvent = nullptr;
        probe::stop();
        if (g_rendererReady.exchange(false)) {
            std::lock_guard<std::mutex> resize(g_resizeLock);
            renderer().shutdown();
            interop::shutdown();
        }
        hook::removeListener(&g_resizeListener);
        capture::remove();
        hook::uninstall();
        assetCache().flushNow();
        mapDb().saveNow();
        jobs::stop();
        g_started = false;
        g_firstPresent.store(false);
    }
    saveSettingsFile();
    safety::setCrashMarker(false);
    log::flush();
}

void processExit() {
    // Under the loader lock with every other thread already gone: no joins, no D3D, no hooks touched.
    // Reaching here means the game closed in the normal way, so the crash marker goes.
    safety::setCrashMarker(false);
    log::flush();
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

std::string logPath() { return narrow(g_root + L"\\rtg_renderer.log"); }

std::string settingChanged(const std::string& key) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_baseReady) {
        if (safety::active() && settings().enabled) startLocked();
        if (g_started) applyModes();
        saveSettingsFile();
    }
    std::string value;
    getSetting(key, value);
    return value;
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
    root.set("counts", std::move(counts));
    Value timings = Value::object();
    timings.set("frameMs", st.frameMs);
    timings.set("uiFirstDraw", st.uiFirstDraw == UINT32_MAX ? Value() : Value(st.uiFirstDraw));
    timings.set("composed", st.composed);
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
