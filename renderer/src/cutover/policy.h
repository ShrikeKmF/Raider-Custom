// Package 11: stopping Arma's own 3D draws, one pass kind at a time, and answering its readbacks.
#pragma once
#include "capture/frame_data.h"

struct ID3D11DeviceContext;

namespace rtg::cutover {
void setPassBlocked(PassKind kind, bool blocked);   // only when the renderer draws that pass kind
bool shouldSkip(const DrawRecord& d, PassKind pass); // called from the draw hook
// Readbacks Arma still expects when its draws are skipped: occlusion queries say "visible",
// luminance / exposure readbacks get the renderer's value. See hook::Listener::onGetData.
void installReadbackAnswers();

// --- Added by the cut-over owner ---
// Master switch (settings().cutOver and safety allow it). Off by default; while off nothing is skipped
// and no readback is answered, whatever setPassBlocked says. Turning it on writes the crash marker.
void setEnabled(bool on);
bool enabled();
bool passBlocked(PassKind kind);
// Draws issued inside an occlusion query or predicate are Arma testing visibility with cheap proxies.
// true (default): they are never skipped, so the query answers itself (against a depth buffer our
// skipping left empty, i.e. "visible"). false: they are skipped like any other draw and the query is
// answered here: occlusion -> its last real pixel count, or a fixed "visible" count; predicate -> true.
void setKeepQueriedDraws(bool keep);
// Small staging textures Arma maps for reading (exposure / luminance) are answered with their last
// contents from before cut-over. If a provider is set and returns true, its value replaces the first
// channel of 32-bit float formats: this is where the renderer gives its own scene luminance.
void setAnswerStagingReads(bool on);
using LuminanceProvider = bool (*)(float* luminanceOut);
void setLuminanceProvider(LuminanceProvider fn);

// Injection point. With some pass kinds blocked and others still drawn by Arma (sky, water, particles...),
// the new image has to be under Arma's remaining 3D passes, not only under the interface. The function set
// here is called on the immediate context, once per frame, just before the first draw of a pass kind that
// is a 3D kind and NOT blocked; it should copy the renderer's colour and depth into the targets bound on
// ctx at that moment. frame is the number of the frame being recorded (the newest snapshot is frame - 1).
// Only called while cut-over is on and at least one kind is blocked. Null = no injection.
using InjectFn = void (*)(ID3D11DeviceContext* immediate, uint64_t recordingFrame, PassKind nextArmaPass);
void setInjectFunction(InjectFn fn);

struct Stats { uint64_t drawsSkipped = 0, queriesAnswered = 0, mapsAnswered = 0, stagingLearned = 0; };
Stats stats();
}  // namespace rtg::cutover
