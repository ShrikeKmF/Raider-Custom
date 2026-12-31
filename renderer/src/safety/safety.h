// Package 12: stay off unless everything is recognised; fall back on any failure.
#pragma once
#include <string>

namespace rtg::safety {
enum class OffReason { None, BattlEye, UnknownGameVersion, UnknownMap, HookFailed, D3D12Unavailable, FeatureLevel, Crashed, UserOff };
// Checks done once at load: BattlEye client module present -> refuse (no bypass, no hiding);
// arma3_x64.exe version not in the supported list -> off.
OffReason checkAtLoad();
OffReason state();
const char* describe(OffReason r);
void trip(OffReason r, const char* detail);   // any module calls this on failure; the frame after, original renderer only
bool active();                                  // false = act as if not installed
// Crash marker: written when cut-over starts, removed on clean exit. Found at next load = restore player settings.
bool crashedLastTime();
}  // namespace rtg::safety
