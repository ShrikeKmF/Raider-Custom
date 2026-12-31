// Settings from <Arma profile>/rtg_renderer/settings.ini, also set from the in-game page via callExtension.
#pragma once
#include <atomic>
#include <string>

namespace rtg {
// The values in effect now: the player's saved choice, or the server's forced value while one is set.
// Every field is an atomic, so any thread may read one at any time; they are written only inside
// core/config.cpp, under its lock. Read a field once into a local when two uses must agree.
struct Settings {
    std::atomic<bool> enabled{true};             // master switch; false = original renderer only
    std::atomic<bool> probeOnly{false};          // package 2: hooks measure, nothing else
    std::atomic<bool> newImage{false};           // start-up default of the one-key switch; the live state is runtimeFlags().newImage
    std::atomic<bool> cutOver{false};            // package 11: stop Arma's 3D draws for passes the renderer covers
    std::atomic<int> toggleKey{0x7A};            // F11
    std::atomic<int> objectViewDistance{800};    // set by SQF when cutOver is on; player's value restored on exit
    std::atomic<float> imageDiffLimit{0.0f};     // set in package 3 from two runs of the original
    std::atomic<int> quality{1};                 // 0 Low, 1 Medium, 2 High
    std::atomic<bool> logShaders{true};
};
Settings& settings();
void loadSettings(const wchar_t* iniPath);
void saveSettings(const wchar_t* iniPath);   // writes the player's own choices, never a forced value
bool setSetting(const std::string& key, const std::string& value);   // from SQF; false if unknown key
// Added by the core owner: the value in effect as text ("0"/"1" for switches); false if unknown key.
bool getSetting(const std::string& key, std::string& value);

// State of this game session only; never saved.
struct RuntimeFlags {
    std::atomic<bool> newImage{false};        // the one-key switch: the new renderer's image is shown
    std::atomic<bool> cutOverActive{false};   // cut-over is really in effect: Arma's draws are being skipped and replaced
};
RuntimeFlags& runtimeFlags();

// Values a server admin forces for this session ("force" from SQF). Only these are accepted:
// quality 0..2, cutOver 0/1, newImage 0/1, enabled 0 (the mod may be forced off, never on).
// They replace the player's values in settings() until cleared and are never written to settings.ini.
// False: key or value not allowed, nothing changed.
bool forceSetting(const std::string& key, const std::string& value);
void clearForcedSettings();
// Once a frame, on the render thread: a forced newImage keeps runtimeFlags().newImage at its value
// whatever the one-key switch did.
void enforceForcedFlags();
}  // namespace rtg
