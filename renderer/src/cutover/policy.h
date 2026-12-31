// Package 11: stopping Arma's own 3D draws, one pass kind at a time, and answering its readbacks.
#pragma once
#include "capture/frame_data.h"

namespace rtg::cutover {
void setPassBlocked(PassKind kind, bool blocked);   // only when the renderer draws that pass kind
bool shouldSkip(const DrawRecord& d, PassKind pass); // called from the draw hook
// Readbacks Arma still expects when its draws are skipped: occlusion queries say "visible",
// luminance / exposure readbacks get the renderer's value. See hook::Listener::onGetData.
void installReadbackAnswers();
}  // namespace rtg::cutover
