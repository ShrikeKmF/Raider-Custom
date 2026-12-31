// Package 10: which view is on screen, and whether the new renderer handles it.
#pragma once
#include "capture/frame_data.h"

namespace rtg {
enum class ViewMode : int {
    World = 0, Optics, NightVision, Thermal, Map, Briefing, Zeus, Eden, Arsenal, Spectator, Loading, PiP, Mirror, Unknown
};
// True when the renderer is allowed to replace the image for this frame. Anything not ready
// falls back to the original renderer for that frame (no gap, no black screen).
bool rendererHandles(const FrameSnapshot& f);
void setModeReady(ViewMode m, bool ready);   // from settings / build flags as each mode is finished
}  // namespace rtg
