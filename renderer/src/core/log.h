// Logging to <Arma profile>/rtg_renderer/rtg_renderer.log, rotated per session. Thread safe.
#pragma once
#include <cstdarg>

namespace rtg::log {
enum class Level { Debug, Info, Warn, Error };
void init(const wchar_t* folder);   // called once from DllMain/extension init
void write(Level lvl, const char* module, const char* fmt, ...);
void flush();
// Added by the core owner. For process exit only: writes what is buffered if that can be done without waiting, else nothing.
void flushAtExit();
}  // namespace rtg::log

#define RTG_LOGD(mod, ...) ::rtg::log::write(::rtg::log::Level::Debug, mod, __VA_ARGS__)
#define RTG_LOGI(mod, ...) ::rtg::log::write(::rtg::log::Level::Info, mod, __VA_ARGS__)
#define RTG_LOGW(mod, ...) ::rtg::log::write(::rtg::log::Level::Warn, mod, __VA_ARGS__)
#define RTG_LOGE(mod, ...) ::rtg::log::write(::rtg::log::Level::Error, mod, __VA_ARGS__)
