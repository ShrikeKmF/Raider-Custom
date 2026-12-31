// Package 12: stay off unless everything is recognised; fall back on any failure.
#pragma once
#include <string>

namespace rtg::safety {
enum class OffReason { None, BattlEye, UnknownGameVersion, UnknownMap, HookFailed, D3D12Unavailable, FeatureLevel, Crashed, UserOff };
// Checks done once at load: BattlEye client module present, or the game started through BattlEye's
// launcher or with BattlEye on its command line -> refuse (no bypass, no hiding);
// arma3_x64.exe version not in the supported list -> off.
OffReason checkAtLoad();
OffReason state();
const char* describe(OffReason r);
void trip(OffReason r, const char* detail);   // any module calls this on failure; the frame after, original renderer only
bool active();                                  // false = act as if not installed
// Crash marker: written when cut-over starts, removed on clean exit. Found at next load = restore player settings.
bool crashedLastTime();

// --- Added by the safety owner ---
// What supported_versions.txt (next to the DLL) allows for this arma3_x64.exe:
//   Off        version not listed: nothing is hooked
//   ProbeOnly  listed with "probe": hooks measure and record, nothing Arma draws is changed
//   Full       listed with "full"
enum class Level { Off, ProbeOnly, Full };
Level allowedLevel();
std::string gameVersion();        // file version of the running exe, "a.b.c.d"; empty before checkAtLoad
std::string detail();             // the detail text of the trip, for the log line and "status"
bool battlEyePresent();           // BattlEye's client module is in this process right now, or the game was launched with BattlEye
// Folder for the crash marker (<profile>/rtg_renderer). Reads and clears a marker left by the last session.
void setRootFolder(const wchar_t* folder);
// Written when cut-over starts changing what Arma draws, removed when it stops or the game exits normally.
void setCrashMarker(bool present);
// The same removal for process exit (DllMain): takes no lock, because a thread that held one may be gone.
void clearCrashMarkerAtExit();
// Called once on every trip, on the thread that tripped (which may be inside a D3D11 hook): only signal.
using Notifier = void (*)(OffReason reason, const char* detail);
void setNotifier(Notifier fn);
// Asks Windows (LdrRegisterDllNotification) to tell us the moment a BEClient module is loaded, once
// per process. From inside that call only flags are set: active() is false and battlEyePresent() true
// at once, and every hook passes straight through. wakeEvent (a Windows event, may be null) is
// signalled so the watching thread can trip, log and take the hooks out; none of that is safe to do
// while Windows is in the middle of loading a module. False: not available; polling is all there is.
bool watchModuleLoads(void* wakeEvent);
// For code on our own path: a failed HRESULT trips and returns false.
bool checkHr(long hr, const char* what);
}  // namespace rtg::safety
