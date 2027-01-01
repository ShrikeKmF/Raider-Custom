// The recorder: the hook listener that turns Arma's D3D11 calls into FrameSnapshots.
#pragma once
#include "capture/frame_data.h"

struct ID3D11DeviceContext;

namespace rtg::capture {

enum class Mode {
    Off,     // hooks track state only; no snapshots
    Stats,   // draw counts per pass and timings (the probe); no DrawRecords
    Full     // every draw recorded with its constant buffers (the renderer)
};
void setMode(Mode m);
Mode mode();
// In Stats mode, record every n-th frame in full and time its D3D11 calls (probe sampling). 0 = never.
void setFullEvery(uint32_t n);

void install();   // adds the recorder to the hooks; idempotent
// Takes the recorder out and forgets the open frame and every recorded command list. Only with listener
// callbacks stopped (hook::pauseListeners returned true).
void remove();

// Latest state from SQF (ext command "frame"); copied into the snapshot being written at Present.
void setScriptState(const ScriptFrameState& s);
// True when shader_table.json marks at least one shader as "ui": the first-interface-draw test then
// uses roles only, and the structural guess is off.
void setUiRolesKnown(bool known);

// Called on Arma's render thread just before the first interface draw of the frame (or at Present if
// the frame had no interface draw), with hooks bypassed. This is where the new image is composed in.
using BeforeUiFn = void (*)(ID3D11DeviceContext* immediate, uint64_t frameNumber);
void setBeforeUiCallback(BeforeUiFn fn);
// Called on the immediate context's thread, with hooks bypassed, before a draw runs whose shaders have a
// role in kindMask (bit n = PassKind n) and whose colour target is the size of the back buffer (the main
// view, not a PiP or reflection target). Returns true when it did its work: it is then not called again
// this frame. On false it is tried again at the next pass (other targets or other role) that qualifies.
// For a command list the call comes before the whole list, and only if the immediate context already has
// the list's main-view targets bound (the callee works on what is bound). kindMask 0 = off.
using BeforePassFn = bool (*)(ID3D11DeviceContext* immediate, uint64_t frameNumber, PassKind next);
void setBeforePassCallback(BeforePassFn fn, uint32_t kindMask);
// Called on Arma's render thread at Present, when recording of frame 'frameNumber' starts. Must be cheap.
using FrameBeginFn = void (*)(uint64_t frameNumber);
void setFrameBeginCallback(FrameBeginFn fn);
// Called on Arma's render thread right after a snapshot was published. Must only signal.
using PublishedFn = void (*)(uint64_t frameNumber);
void setPublishedCallback(PublishedFn fn);

constexpr int kPassKinds = 15;
constexpr int kCallGroups = 7;   // hook::kCallGroups
const char* callGroupName(int group);
// One RVExtension call took this long (processor counter ticks). Any thread.
void noteExtensionCall(int64_t ticks);

struct FrameStats {
    uint64_t frameNumber = 0;
    bool full = false;                 // DrawRecords were made for this frame
    bool timed = false;                // per-call timings below are valid
    double frameMs = 0;                // Present to Present
    uint32_t draws = 0;                // all draws in submission order (immediate + executed command lists)
    uint32_t drawsDeferred = 0;        // of those, recorded on deferred contexts
    uint32_t commandLists = 0;
    uint32_t unrecordedDraws = 0;      // in command lists recorded before full recording was switched on; not in 'draws'
    uint32_t passes = 0;
    uint32_t dispatches = 0, clears = 0, bufferWrites = 0;
    uint64_t cbBytesCopied = 0;        // constant-buffer bytes the hooks copied this frame (0 on probe frames that are not samples)
    uint32_t drawsByKind[kPassKinds] = {};   // by the role of the draw's shaders; all Unknown until the table has roles
    uint32_t drawsToBackBuffer = 0, fullScreenDraws = 0, depthOnlyDraws = 0;
    uint32_t drawsUnknownShader = 0;   // a shader was bound that was created before the hooks went in
    uint32_t skippedDraws = 0;         // cut-over
    // Recorded draws whose vertex shader takes per-instance data from a vertex buffer (per the table), and
    // how many of them got that data in DrawRecord::instanceData.
    uint32_t instancedDraws = 0, instancedDrawsWithData = 0;
    uint32_t uiFirstDraw = UINT32_MAX;
    bool composed = false;             // the before-UI callback ran this frame
    // Timed frames only. "d3d" = inside hooked calls including Arma's own D3D11 work; "hook" = our share of it.
    double d3dMsImmediate = 0, d3dMsDeferred = 0, hookMsImmediate = 0, hookMsDeferred = 0;
    uint32_t callsImmediate = 0, callsDeferred = 0, deferredContexts = 0;
    // Timed frames, all contexts together: calls and our time by kind of call (hook::CallGroup order).
    uint32_t callsByGroup[kCallGroups] = {};
    double hookMsByGroup[kCallGroups] = {};
    // Estimate of what the timing itself added to hookMsImmediate + hookMsDeferred (see hook::detail::timingSelfTicks).
    double timingMs = 0;
    // Every frame. Our listeners' time at the start of the Present before this frame's (it falls partly in
    // this frame, partly in the one before), and Arma's calls into the extension since the last Present.
    double presentMs = 0, extensionMs = 0;
    uint32_t extensionCalls = 0;
    // In every mode one frame in kTimingEvery is timed (timing every call of every frame would cost more
    // than the hooks themselves). These are from the newest timed frame, whichever frame this is:
    // our own time inside hooked calls on Arma's render thread, and on its other threads together.
    uint64_t hookTimedFrame = 0;
    double hookMsMainThread = 0, hookMsOtherThreads = 0;
};
constexpr uint32_t kTimingEvery = 32;
// The probe (Stats mode) times its samples, and one plain frame in this many so the cost of a frame that
// is not a sample is known too.
constexpr uint32_t kPlainTimingEvery = 256;
FrameStats lastStats();
uint64_t currentFrame();   // number of the frame being recorded
// For listeners that run after the recorder, on the immediate context's thread only:
bool currentFrameSampled();      // the frame being recorded is a probe sample (full records + call timing)
uint32_t currentDrawOrdinal();   // draws of this frame so far, in submission order
// True when a target of this size is the main view: the size of the back buffer. A PiP or reflection
// target is smaller. Any thread. (With Arma's render scale not at 100 % the 3D scene has its own size
// and nothing is taken for the main view.)
bool isMainViewSize(uint32_t width, uint32_t height);
// The same test for a texture (an ID3D11Resource* as bound behind a render target view) the hooks know.
bool isMainViewTarget(void* colorResource);

}  // namespace rtg::capture
