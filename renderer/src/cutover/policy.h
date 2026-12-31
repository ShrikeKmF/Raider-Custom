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

// Injection point. The function set here is called on the immediate context just before the first
// main-view draw (colour target the size of the back buffer) of a 3D pass kind, blocked or not; it copies
// the renderer's colour and depth into the targets bound on ctx and returns true, or returns false when it
// left the targets alone (wrong target, no fresh image, the player switched to Arma's image); it is then
// asked again at the next pass that qualifies. recordingFrame: the frame being recorded, the same number
// composeBeforeUi gets later in that frame (the newest finished snapshot is one less).
//
// Arma's draws are only skipped while injection is proven to work:
//  - injection is attempted every frame while cut-over is on and something is blocked, skipping or not;
//  - a frame is a skipping frame only after kWarmUpFrames injected frames in a row, and only if at its start
//    runtimeFlags().newImage and settings().cutOver are on, the renderer handles the view of the newest
//    snapshot, and the ready function says an image is there;
//  - in a skipping frame, a blocked draw with a colour target is skipped only if its colour and depth
//    targets are the ones that frame's injection went into, so a refusal leaves no hole on screen; a
//    depth-only draw is skipped if it goes into that injected depth buffer, or into a shadow-like texture
//    (one that has existed for a whole frame and was never bound together with a colour target);
//  - a refusal ends skipping for the rest of that frame;
//  - draws recorded on deferred contexts are never skipped;
//  - a skipping frame that ends with draws skipped and nothing injected is a failure, unless the player or
//    the view asked for Arma's image meanwhile: skipping resumes after a cool-down and a new warm-up, the
//    third failure unblocks every pass (the renderer must block again), kTripFailures failures trip safety.
//    Failures are forgotten after 600 frames without one.
// With no inject function or no ready function nothing is ever skipped.
using InjectFn = bool (*)(ID3D11DeviceContext* immediate, uint64_t recordingFrame, PassKind nextArmaPass);
void setInjectFunction(InjectFn fn);
// "Is an image ready to be injected in this frame?" Asked at Present, on Arma's render thread.
using InjectReadyFn = bool (*)(uint64_t recordingFrame);
void setInjectReadyFunction(InjectReadyFn fn);
bool skippingNow();   // Arma's blocked draws are being skipped in the frame being recorded
// Forgets what was learned (staging contents, warm-up). Only with listener callbacks stopped.
void reset();

struct Stats { uint64_t drawsSkipped = 0, queriesAnswered = 0, mapsAnswered = 0, stagingLearned = 0, framesInjected = 0, injectFailures = 0; };
Stats stats();
}  // namespace rtg::cutover
