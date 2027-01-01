// The Arma 3 extension interface: "rtg_renderer" callExtension [command, [args]].
// Every entry catches everything: nothing may be thrown back into Arma, and the output buffer Arma
// gives is never written past its size.
#include "ext/runtime.h"
#include "ext/sqf_args.h"
#include "assets/asset_cache.h"
#include "capture/recorder.h"
#include "core/config.h"
#include "core/log.h"
#include "hook/hooks.h"
#include "probe/probe.h"
#include "safety/safety.h"
#include "world/map_db.h"
#include <windows.h>
#include <intrin.h>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace rtg::ext {
namespace {

constexpr const char* kVersion = "RTG renderer 0.1.0 (level 1)";

void put(char* output, unsigned size, const std::string& text) {
    if (!output || size == 0) return;
    const size_t n = text.size() < static_cast<size_t>(size) - 1 ? text.size() : static_cast<size_t>(size) - 1;
    memcpy(output, text.data(), n);
    output[n] = 0;
}

struct Args {
    std::vector<SqfValue> values;
    bool ok = true;
    double number(size_t i, double fallback = 0) const { return i < values.size() ? values[i].asNumber(fallback) : fallback; }
    std::string text(size_t i) const { return i < values.size() ? values[i].text : std::string(); }
};

float3 vec3(const Args& a, size_t first) {
    return {static_cast<float>(a.number(first)), static_cast<float>(a.number(first + 1)), static_cast<float>(a.number(first + 2))};
}

std::string commandFrame(const Args& a) {
    if (a.values.size() < 19) return "error:frame needs 19 values";
    ScriptFrameState s;
    s.cameraPos = {a.number(0), a.number(1), a.number(2)};
    s.cameraDir = vec3(a, 3);
    s.cameraUp = vec3(a, 6);
    s.fovY = static_cast<float>(a.number(9));
    s.viewMode = static_cast<int>(a.number(10));
    s.sunDir[0] = static_cast<float>(a.number(11));
    s.sunDir[1] = static_cast<float>(a.number(12));
    s.sunDir[2] = static_cast<float>(a.number(13));
    s.overcast = static_cast<float>(a.number(14));
    s.fog = static_cast<float>(a.number(15));
    s.rain = static_cast<float>(a.number(16));
    s.dayTime = a.number(17);
    s.frameNo = static_cast<uint32_t>(a.number(18));
    capture::setScriptState(s);
    return {};
}

bool objectFrom(const SqfValue& v, MapObject& o) {
    if (v.type != SqfValue::Type::Array || v.items.size() < 12) return false;
    const auto& f = v.items;
    o.modelPath = normaliseModelPath(f[0].text);
    if (o.modelPath.empty()) return false;
    o.pos = {f[1].asNumber(), f[2].asNumber(), f[3].asNumber()};
    o.dirVec = {static_cast<float>(f[4].asNumber()), static_cast<float>(f[5].asNumber()), static_cast<float>(f[6].asNumber())};
    o.upVec = {static_cast<float>(f[7].asNumber()), static_cast<float>(f[8].asNumber()), static_cast<float>(f[9].asNumber())};
    o.scale = static_cast<float>(f[10].asNumber(1));
    o.flags = static_cast<uint32_t>(f[11].asNumber());
    o.armaId = makeArmaId(o.modelPath, o.pos);
    return true;
}

std::string commandMapBatch(const Args& a) {
    std::vector<MapObject> objects;
    objects.reserve(a.values.size());
    for (const SqfValue& v : a.values) {
        MapObject o;
        if (objectFrom(v, o)) {
            objects.push_back(std::move(o));
        } else if (v.type == SqfValue::Type::Array) {
            // The whole batch arrived as one nested array.
            for (const SqfValue& inner : v.items)
                if (objectFrom(inner, o)) objects.push_back(std::move(o));
        }
    }
    if (!objects.empty()) mapDb().addBatch(objects);
    return std::to_string(objects.size());
}

std::string commandTerrain(const Args& a) {
    if (a.values.size() < 4) return "error:terrain needs cell size, samples, first index, heights";
    const float cellSize = static_cast<float>(a.number(0));
    const double samples = a.number(1), first = a.number(2, -1);
    if (!(cellSize > 0) || samples < 2 || samples > 16384 || first < 0) return "error:terrain arguments out of range";
    std::vector<float> heights;
    heights.reserve(a.values.size() - 3);
    for (size_t i = 3; i < a.values.size(); ++i) heights.push_back(static_cast<float>(a.values[i].asNumber()));
    mapDb().setTerrainSpan(cellSize, static_cast<uint32_t>(samples), static_cast<uint64_t>(first), heights);
    return {};
}

std::string commandGet(const Args& a) {
    const std::string key = a.text(0);
    if (key == "state") return runtime::stateText();
    if (key == "logPath") return runtime::logPath();
    if (key == "version") return kVersion;
    if (key == "gameVersion") return safety::gameVersion();
    if (key == "crashedLastTime") return safety::crashedLastTime() ? "1" : "0";
    if (key == "cutOverActive") return runtime::cutOverActive() ? "1" : "0";
    if (key == "level") return runtime::levelText();
    std::string value;
    return getSetting(key, value) ? value : std::string("error:unknown key");
}

std::string commandSet(const Args& a) {
    if (a.values.size() < 2) return "error:set needs key and value";
    if (a.text(0) == "allowPartialImage") {   // development only, never written to settings.ini
        runtime::setAllowPartialImage(a.number(1) != 0);
        return a.number(1) != 0 ? "1" : "0";
    }
    if (!setSetting(a.text(0), a.text(1))) return "error:unknown key or bad value";
    return runtime::settingChanged(a.text(0));
}

// One argument per pair, each ["key", value]; no arguments clears what was forced before.
std::string commandForce(const Args& a) {
    std::vector<std::pair<std::string, std::string>> pairs;
    for (const SqfValue& v : a.values) {
        if (v.type != SqfValue::Type::Array || v.items.size() != 2 || v.items[0].type != SqfValue::Type::String) {
            RTG_LOGW("ext", "force: an argument that is not a [key, value] pair was ignored");
            continue;
        }
        const SqfValue& value = v.items[1];
        std::string text = value.text;
        if (value.type == SqfValue::Type::Number) {
            // Whole numbers only are meaningful here; anything else becomes text the settings parser refuses.
            const bool usable = std::isfinite(value.number) && value.number >= -1000.0 && value.number <= 1000.0;
            text = usable ? std::to_string(static_cast<int>(value.number)) : std::string("out of range");
        }
        pairs.emplace_back(v.items[0].text, std::move(text));
    }
    runtime::forceSettings(pairs);
    return "ok";
}

// "ok", or "encrypted:<path>" for the first model that belongs to encrypted content.
std::string commandMapCheck(const Args& a) {
    for (const SqfValue& v : a.values)
        if (v.type == SqfValue::Type::String && isEncryptedModelPath(normaliseModelPath(v.text))) return "encrypted:" + v.text;
    return "ok";
}

// Commands that only make sense once init has answered "ok".
bool needsRuntime(const std::string& c) {
    return c == "frame" || c == "mapBegin" || c == "mapBatch" || c == "terrain" || c == "mapEnd" || c == "mapChange" ||
           c == "assetNext" || c == "assetBegin" || c == "assetEnd";
}

std::string dispatch(const std::string& command, const Args& a, int& code) {
    code = 0;
    if (command == "init") return runtime::init(a.text(0), a.text(1), a.text(2), a.text(3));
    if (command == "status") return runtime::statusJson();
    if (command == "get") return commandGet(a);
    if (command == "set") return commandSet(a);
    if (command == "version") return kVersion;
    if (command == "shutdown") { runtime::shutdown(); return "ok"; }
    if (command == "force") return commandForce(a);
    if (command == "mapCheck") return commandMapCheck(a);
    // Encrypted map content: off for the rest of this game session, never saved to settings.ini.
    if (command == "mapOff") {
        safety::trip(safety::OffReason::UnknownMap, ("encrypted map content: " + a.text(0)).c_str());
        return "ok";
    }
    if (needsRuntime(command)) {
        if (!safety::active() || !hook::installed()) return {};   // off: every per-frame and map command is a no-op
        if (command == "frame") return commandFrame(a);
        if (command == "mapBegin") return mapDb().open(a.text(0), a.text(1)) && mapDb().complete() ? "cached" : "scan";
        if (command == "mapBatch") return commandMapBatch(a);
        if (command == "terrain") return commandTerrain(a);
        if (command == "mapEnd") return mapDb().save() ? "ok" : "error:map cache not saved";
        if (command == "mapChange") {
            if (a.values.size() < 5) return "error:mapChange needs model, x, y, z, flags";
            mapDb().applyChange(normaliseModelPath(a.text(0)), {a.number(1), a.number(2), a.number(3)}, static_cast<uint32_t>(a.number(4)));
            return {};
        }
        if (command == "assetNext") return assets::trialNext();
        if (command == "assetBegin") return assets::trialBegin(normaliseModelPath(a.text(0))) ? "" : "refused";
        assets::trialEnd(normaliseModelPath(a.text(0)));
        return {};
    }
    if (command == "probeWrite") { probe::writeOutputs(); return "ok"; }
    if (command == "reloadTable") {
        // After a person edited shader_table_<version>.json: read it again without restarting the game.
        return runtime::reloadShaderTable() ? "ok" : "error:table not loaded";
    }
    RTG_LOGW("ext", "unknown command '%s'", command.c_str());
    code = 1;
    return "error:unknown command";
}

int call(char* output, unsigned size, const char* function, const char** argv, unsigned argc) {
    if (output && size) output[0] = 0;
    int code = 0;
    // Whatever our modules do with Arma's device from here is ours, not a call of Arma's to record.
    hook::Bypass bypass;
    try {
        Args args;
        args.values.resize(argc);
        for (unsigned i = 0; i < argc; ++i) args.ok = parseSqf(argv ? argv[i] : nullptr, args.values[i]) && args.ok;
        put(output, size, dispatch(function ? function : "", args, code));
    } catch (const std::exception& e) {
        safety::trip(safety::OffReason::Crashed, e.what());
        put(output, size, "error:exception");
        code = 2;
    } catch (...) {
        safety::trip(safety::OffReason::Crashed, "extension command threw");
        put(output, size, "error:exception");
        code = 2;
    }
    return code;
}

void pinModule() {
    // Hooks, listeners and threads of ours live in this module; it must stay until the process ends.
    static bool pinned = false;
    if (pinned) return;
    HMODULE self = nullptr;
    pinned = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&pinModule), &self) != 0;
}

}  // namespace
}  // namespace rtg::ext

extern "C" {

__declspec(dllexport) void __stdcall RVExtensionVersion(char* output, unsigned int outputSize) {
    rtg::ext::put(output, outputSize, rtg::ext::kVersion);
}

__declspec(dllexport) void __stdcall RVExtension(char* output, unsigned int outputSize, const char* function) {
    rtg::ext::pinModule();
    const unsigned long long before = __rdtsc();
    rtg::ext::call(output, outputSize, function, nullptr, 0);
    rtg::capture::noteExtensionCall(static_cast<long long>(__rdtsc() - before));
}

__declspec(dllexport) int __stdcall RVExtensionArgs(char* output, unsigned int outputSize, const char* function, const char** argv, unsigned int argc) {
    rtg::ext::pinModule();
    const unsigned long long before = __rdtsc();
    const int result = rtg::ext::call(output, outputSize, function, argv, argc);
    rtg::capture::noteExtensionCall(static_cast<long long>(__rdtsc() - before));
    return result;
}

__declspec(dllexport) void __stdcall RVExtensionRegisterCallback(int (*callbackProc)(char const* name, char const* function, char const* data)) {
    rtg::runtime::setCallback(callbackProc);
}

}  // extern "C"

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID reserved) {
    // The module is pinned on first use, so a detach only comes with the process ending.
    if (reason == DLL_PROCESS_DETACH && reserved != nullptr && rtg::runtime::initialised()) rtg::runtime::processExit();
    return TRUE;
}
