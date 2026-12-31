// Settings from <Arma profile>/rtg_renderer/settings.ini, also set from the in-game page via callExtension.
#pragma once
#include <string>

namespace rtg {
struct Settings {
    bool enabled = true;             // master switch; false = original renderer only
    bool probeOnly = false;          // package 2: hooks measure, nothing else
    bool newImage = false;           // one-key switch state: show the new renderer's image
    bool cutOver = false;            // package 11: stop Arma's 3D draws for passes the renderer covers
    int toggleKey = 0x7A;            // F11
    int objectViewDistance = 800;    // set by SQF when cutOver is on; player's value restored on exit
    float imageDiffLimit = 0.0f;     // set in package 3 from two runs of the original
    int quality = 1;                 // 0 Low, 1 Medium, 2 High
    bool logShaders = true;
};
Settings& settings();
void loadSettings(const wchar_t* iniPath);
void saveSettings(const wchar_t* iniPath);
bool setSetting(const std::string& key, const std::string& value);   // from SQF; false if unknown key
// Added by the core owner: the value as text ("0"/"1" for switches); false if unknown key.
bool getSetting(const std::string& key, std::string& value);
}  // namespace rtg
