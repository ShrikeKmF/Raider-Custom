// Settings from <Arma profile>/rtg_renderer/settings.ini, also set from the in-game page via callExtension.
#pragma once
#include <atomic>
#include <string>
#include <utility>
#include <vector>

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

// Optional parts of the new image ("fx.<name>" keys). Each has a level from 0 (off) to its highest, and a
// level per preset. A new one is a line here and a row in the table in config.cpp; set, get, force,
// presets and settings.ini then know it.
enum class Fx : int { Smaa, ReversedDepth, TerrainToEdge, Count };
constexpr int kFxCount = static_cast<int>(Fx::Count);
// The level in effect now, for the renderer: one relaxed atomic read, any thread, every frame if wanted.
// It is the player's level, or the preset's; while the server forces the key it is the forced level,
// or lower if the player has since set it lower (a forced level is a ceiling). 0 while the master
// switch is off. It only ever tells the renderer what to draw: a PC where the renderer is off or
// cannot run a part shows Arma's own image, whatever is forced.
int fxLevel(Fx fx);
// Keys, all through set / get / force / settings.ini:
//   fx.<name>          level, 0..highest ("get" gives the level in effect)
//   preset             0 Low, 1 Medium, 2 High: sets every fx key to that preset's level. "get" gives the preset in
//                      effect (the forced one while the server forces a preset), -1 if the levels in effect are no preset's
//   preset.forced      ("get" only) the preset the server forces, -1 if none
// "get" only:
//   fx.<name>.max      the highest level the player can have now (the forced level while forced)
//   fx.<name>.forced   the forced level, -1 if not forced
//   fxKeys             "name:highest" for every key, comma separated (for the settings page)

// State of this game session only; never saved.
struct RuntimeFlags {
    std::atomic<bool> newImage{false};        // the one-key switch: the new renderer's image is shown
    std::atomic<bool> cutOverActive{false};   // cut-over is really in effect: Arma's draws are being skipped and replaced
};
RuntimeFlags& runtimeFlags();

// Values a server admin forces for this session ("force" from SQF). Only these are accepted:
// quality 0..2, cutOver 0/1, newImage 0/1, enabled 0 (the mod may be forced off, never on),
// any fx.<name> at any of its levels, and preset 0..2 (every fx key at that preset's level).
// They replace the player's values in settings() until cleared and are never written to settings.ini.
// False: key or value not allowed, nothing changed.
bool forceSetting(const std::string& key, const std::string& value);
void clearForcedSettings();
// The server's whole list at once: what was forced before goes and these take its place in one step,
// so no thread ever sees the values of neither list. One flag per pair: accepted or not.
std::vector<bool> replaceForcedSettings(const std::vector<std::pair<std::string, std::string>>& pairs);
// Once a frame, on the render thread: a forced newImage keeps runtimeFlags().newImage at its value
// whatever the one-key switch did.
void enforceForcedFlags();
}  // namespace rtg
