// settings.ini: "key = value" lines, '#' or ';' comments. Unknown keys are kept out and logged.
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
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

bool applyLocked(Settings& s, const std::string& key, const std::string& value) {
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
}  // namespace

Settings& settings() {
    static Settings s;
    return s;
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
        if (!applyLocked(settings(), key, value)) RTG_LOGW("config", "ignored setting '%s = %s'", key.c_str(), value.c_str());
    }
    std::fclose(f);
}

void saveSettings(const wchar_t* iniPath) {
    if (!iniPath) return;
    Settings s;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        s = settings();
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
                 s.toggleKey, s.objectViewDistance, static_cast<double>(s.imageDiffLimit), s.quality, s.logShaders);
    std::fclose(f);
    MoveFileExW(tmp.c_str(), iniPath, MOVEFILE_REPLACE_EXISTING);
}

bool setSetting(const std::string& key, const std::string& value) {
    std::lock_guard<std::mutex> guard(g_lock);
    return applyLocked(settings(), trim(key), trim(value));
}

bool getSetting(const std::string& keyIn, std::string& value) {
    const std::string key = trim(keyIn);
    std::lock_guard<std::mutex> guard(g_lock);
    const Settings& s = settings();
    auto flag = [&](bool b) { value = b ? "1" : "0"; return true; };
    if (key == "enabled") return flag(s.enabled);
    if (key == "probeOnly") return flag(s.probeOnly);
    if (key == "newImage") return flag(s.newImage);
    if (key == "cutOver") return flag(s.cutOver);
    if (key == "logShaders") return flag(s.logShaders);
    if (key == "toggleKey") { value = std::to_string(s.toggleKey); return true; }
    if (key == "objectViewDistance") { value = std::to_string(s.objectViewDistance); return true; }
    if (key == "quality") { value = std::to_string(s.quality); return true; }
    if (key == "imageDiffLimit") { value = std::to_string(s.imageDiffLimit); return true; }
    return false;
}
}  // namespace rtg
