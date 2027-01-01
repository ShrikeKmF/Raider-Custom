// Start-up, shutdown and the links between the modules. The order things start in lives here only.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace rtg::runtime {

using ExtensionCallback = int (*)(char const* name, char const* function, char const* data);
void setCallback(ExtensionCallback fn);

// "init": returns "ok" or "off:<reason>". Safe to call again (every mission start).
std::string init(const std::string& profileName, const std::string& productVersion, const std::string& world, const std::string& mapVersion);
// "shutdown": safe at any time. Threads stopped, renderer and D3D12 device released, hooks out except the
// ones that note what Arma creates (so the next mission knows shaders made in between); a later "init"
// starts everything again. A safety trip still lasts for the game session. enabled = 0 takes every hook out.
void shutdown();
// Process exit (DllMain): only what is safe under the loader lock.
void processExit();

bool initialised();
std::string stateText();          // "on" or "off:<reason>"
std::string statusJson();
std::string logPath();           // "(profile folder)\\rtg_renderer\\rtg_renderer.log": for display, never an absolute path
// "force": the server's values for this session replace the ones forced before (an empty list clears them).
// Keys and values outside core/config.h's allow-list are ignored and logged. Nothing is saved.
void forceSettings(const std::vector<std::pair<std::string, std::string>>& pairs);
// "get cutOverActive": the renderer runs and cut-over is really replacing Arma's draws (see cutover/policy.h).
bool cutOverActive();
// "get level": "probe" (the version allows only the probe, or probeOnly is set), "full", or "off"
// (version not listed, or init has not run). SQF skips the map scan and the asset trial unless "full".
std::string levelText();
// Reads shader_table_<game version>.json again and passes the roles on to the hooks.
bool reloadShaderTable();
// Development only, not saved: Renderer::setAllowPartialImage. Applied when the renderer starts if it has not yet.
void setAllowPartialImage(bool allow);
// After a setting changed: starts, stops (enabled = 0 is a full shutdown) or switches modes, and saves
// settings.ini. Returns the value now in effect.
std::string settingChanged(const std::string& key);

}  // namespace rtg::runtime
