// Start-up, shutdown and the links between the modules. The order things start in lives here only.
#pragma once
#include <string>

namespace rtg::runtime {

using ExtensionCallback = int (*)(char const* name, char const* function, char const* data);
void setCallback(ExtensionCallback fn);

// "init": returns "ok" or "off:<reason>". Safe to call again (every mission start).
std::string init(const std::string& profileName, const std::string& productVersion, const std::string& world, const std::string& mapVersion);
// "shutdown": everything stopped and Arma's functions restored, in reverse order of init.
void shutdown();
// Process exit (DllMain): only what is safe under the loader lock.
void processExit();

bool initialised();
std::string stateText();          // "on" or "off:<reason>"
std::string statusJson();
std::string logPath();
// Reads shader_table_<game version>.json again and passes the roles on to the hooks.
bool reloadShaderTable();
// Development only, not saved: Renderer::setAllowPartialImage. Applied when the renderer starts if it has not yet.
void setAllowPartialImage(bool allow);
// After a setting changed: switches modes, saves settings.ini. Returns the value now in effect.
std::string settingChanged(const std::string& key);

}  // namespace rtg::runtime
