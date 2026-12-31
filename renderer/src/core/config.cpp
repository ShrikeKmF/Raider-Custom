// settings.ini: "key = value" lines, '#' or ';' comments. Unknown keys are kept out and logged.
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>

namespace rtg {
namespace {
std::mutex g_lock;

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool parseBool(const std::string& v, bool& out) {
    if (v == "1" || v == "true" || v == "on" || v == "yes") { out = true; return true; }
    if (v == "0" || v == "false" || v == "off" || v == "no") { out = false; return true; }
    return false;
}

bool parseInt(const std::string& v, int& out) {
    char* end = nullptr;
    long n = std::strtol(v.c_str(), &end, 0);   // base 0: accepts 0x7A for key codes
    if (end == v.c_str() || *end != 0) return false;
    out = static_cast<int>(n);
    return true;
}

bool parseFloat(const std::string& v, float& out) {
    char* end = nullptr;
    float f = std::strtof(v.c_str(), &end);
    if (end == v.c_str() || *end != 0) return false;
    out = f;
    return true;
}

int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Plain copy of every setting: what settings.ini holds.
struct Values {
    bool enabled = true, probeOnly = false, newImage = false, cutOver = false, logShaders = true;
    int toggleKey = 0x7A, objectViewDistance = 800, quality = 1;
    float imageDiffLimit = 0.0f;
};
Values g_saved;                          // the player's own choices; under g_lock
struct Forced { int enabled = -1, cutOver = -1, newImage = -1, quality = -1; };   // -1 = not forced
Forced g_forced;                         // under g_lock
std::atomic<int> g_forcedNewImage{-1};   // copy of g_forced.newImage for the per-frame check

bool applyLocked(Values& s, const std::string& key, const std::string& value) {
    if (key == "enabled") return parseBool(value, s.enabled);
    if (key == "probeOnly") return parseBool(value, s.probeOnly);
    if (key == "newImage") return parseBool(value, s.newImage);
    if (key == "cutOver") return parseBool(value, s.cutOver);
    if (key == "logShaders") return parseBool(value, s.logShaders);
    if (key == "imageDiffLimit") return parseFloat(value, s.imageDiffLimit);
    int n = 0;
    if (key == "toggleKey") { if (!parseInt(value, n)) return false; s.toggleKey = clampInt(n, 1, 254); return true; }
    if (key == "objectViewDistance") { if (!parseInt(value, n)) return false; s.objectViewDistance = clampInt(n, 100, 40000); return true; }
    if (key == "quality") { if (!parseInt(value, n)) return false; s.quality = clampInt(n, 0, 2); return true; }
    return false;
}

// Works out the values in effect and stores them where every thread reads them.
void publishLocked() {
    Values v = g_saved;
    if (g_forced.enabled >= 0) v.enabled = g_forced.enabled != 0;
    if (g_forced.cutOver >= 0) v.cutOver = g_forced.cutOver != 0;
    if (g_forced.newImage >= 0) v.newImage = g_forced.newImage != 0;
    if (g_forced.quality >= 0) v.quality = g_forced.quality;
    Settings& s = settings();
    s.enabled.store(v.enabled);
    s.probeOnly.store(v.probeOnly);
    s.newImage.store(v.newImage);
    s.cutOver.store(v.cutOver);
    s.logShaders.store(v.logShaders);
    s.toggleKey.store(v.toggleKey);
    s.objectViewDistance.store(v.objectViewDistance);
    s.quality.store(v.quality);
    s.imageDiffLimit.store(v.imageDiffLimit);
    g_forcedNewImage.store(g_forced.newImage, std::memory_order_relaxed);
}
}  // namespace

Settings& settings() {
    static Settings s;
    return s;
}

RuntimeFlags& runtimeFlags() {
    static RuntimeFlags f;
    return f;
}

void loadSettings(const wchar_t* iniPath) {
    FILE* f = nullptr;
    if (!iniPath || _wfopen_s(&f, iniPath, L"rb") != 0 || !f) {
        RTG_LOGI("config", "no settings file yet, using defaults");
        return;
    }
    std::lock_guard<std::mutex> guard(g_lock);
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        std::string text = trim(line);
        if (text.empty() || text[0] == '#' || text[0] == ';' || text[0] == '[') continue;
        size_t eq = text.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(text.substr(0, eq)), value = trim(text.substr(eq + 1));
        if (!applyLocked(g_saved, key, value)) RTG_LOGW("config", "ignored setting '%s = %s'", key.c_str(), value.c_str());
    }
    std::fclose(f);
    publishLocked();
    runtimeFlags().newImage.store(settings().newImage.load());   // the saved value is where the switch starts
}

void saveSettings(const wchar_t* iniPath) {
    if (!iniPath) return;
    Values s;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        s = g_saved;
    }
    // Written to a temporary file first so a crash mid-write cannot leave half a settings file.
    std::wstring tmp = std::wstring(iniPath) + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"wb") != 0 || !f) {
        RTG_LOGW("config", "could not write settings");
        return;
    }
    std::fprintf(f, "# RTG renderer settings. Edited by the in-game page; safe to edit by hand while the game is closed.\r\n");
    std::fprintf(f, "enabled = %d\r\nprobeOnly = %d\r\nnewImage = %d\r\ncutOver = %d\r\n", s.enabled, s.probeOnly, s.newImage, s.cutOver);
    std::fprintf(f, "toggleKey = 0x%X\r\nobjectViewDistance = %d\r\nimageDiffLimit = %g\r\nquality = %d\r\nlogShaders = %d\r\n",
                 static_cast<unsigned>(s.toggleKey), s.objectViewDistance, static_cast<double>(s.imageDiffLimit), s.quality, s.logShaders);
    std::fclose(f);
    MoveFileExW(tmp.c_str(), iniPath, MOVEFILE_REPLACE_EXISTING);
}

bool setSetting(const std::string& keyIn, const std::string& value) {
    const std::string key = trim(keyIn);
    std::lock_guard<std::mutex> guard(g_lock);
    if (!applyLocked(g_saved, key, trim(value))) return false;
    publishLocked();
    // The settings page moves the switch itself as well, unless the server holds it.
    if (key == "newImage" && g_forced.newImage < 0) runtimeFlags().newImage.store(g_saved.newImage);
    return true;
}

bool getSetting(const std::string& keyIn, std::string& value) {
    const std::string key = trim(keyIn);
    const Settings& s = settings();
    auto flag = [&](bool b) { value = b ? "1" : "0"; return true; };
    if (key == "enabled") return flag(s.enabled);
    if (key == "probeOnly") return flag(s.probeOnly);
    if (key == "newImage") return flag(s.newImage);
    if (key == "cutOver") return flag(s.cutOver);
    if (key == "logShaders") return flag(s.logShaders);
    if (key == "toggleKey") { value = std::to_string(s.toggleKey.load()); return true; }
    if (key == "objectViewDistance") { value = std::to_string(s.objectViewDistance.load()); return true; }
    if (key == "quality") { value = std::to_string(s.quality.load()); return true; }
    if (key == "imageDiffLimit") { value = std::to_string(s.imageDiffLimit.load()); return true; }
    return false;
}

bool forceSetting(const std::string& keyIn, const std::string& valueIn) {
    const std::string key = trim(keyIn), value = trim(valueIn);
    std::lock_guard<std::mutex> guard(g_lock);
    bool flag = false;
    int n = 0;
    if (key == "enabled") {
        if (!parseBool(value, flag) || flag) return false;   // off only: nobody else may switch the mod on for a player
        g_forced.enabled = 0;
    } else if (key == "cutOver") {
        if (!parseBool(value, flag)) return false;
        g_forced.cutOver = flag ? 1 : 0;
    } else if (key == "newImage") {
        if (!parseBool(value, flag)) return false;
        g_forced.newImage = flag ? 1 : 0;
        runtimeFlags().newImage.store(flag);
    } else if (key == "quality") {
        if (!parseInt(value, n) || n < 0 || n > 2) return false;
        g_forced.quality = n;
    } else {
        return false;
    }
    publishLocked();
    return true;
}

void clearForcedSettings() {
    std::lock_guard<std::mutex> guard(g_lock);
    const bool hadNewImage = g_forced.newImage >= 0;
    g_forced = Forced();
    publishLocked();
    if (hadNewImage) runtimeFlags().newImage.store(g_saved.newImage);
}

void enforceForcedFlags() {
    const int forced = g_forcedNewImage.load(std::memory_order_relaxed);
    if (forced < 0) return;
    std::atomic<bool>& live = runtimeFlags().newImage;
    if (live.load(std::memory_order_relaxed) != (forced != 0)) live.store(forced != 0, std::memory_order_relaxed);
}
}  // namespace rtg
