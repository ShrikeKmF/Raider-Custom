// The probe's look at one fully recorded frame: per-shader use, camera / object / bone matrix
// candidates in the constant buffers, and the Gate 2 share. Runs on a job worker.
#pragma once
#include "capture/frame_data.h"
#include "core/json.h"
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace rtg::probe {

struct MatrixCandidate {
    uint32_t slot = 0, offset = 0;
    uint8_t kind = 0;             // 0: float3x4 (axes in rows, translation in 4th column), 1: float4x4 translation in 4th row, 2: float4x4t translation in 4th column
    uint64_t draws = 0;           // draws of this shader that had the buffer
    uint64_t matches = 0;         // of those, how many held a plausible affine matrix here
    uint32_t frames = 0;          // sampled frames with any match
    uint32_t framesVaried = 0;    // frames where the value differed between draws (an object matrix does; a camera matrix does not)
    uint32_t maxRun = 0;          // longest run of consecutive plausible matrices from here (a bone palette)
};

struct CameraCandidate {
    uint32_t slot = 0, offset = 0;
    std::string field;            // "view", "proj", "viewProj", "cameraWorld"
    std::string layout;           // what matched: axes in rows or columns, world axis order, translation meaning
    bool transposed = false;      // written as kind "float4x4t"
    uint32_t hits = 0;
    bool directionVaried = false; // matched with the camera looking in clearly different directions
    float firstDir[3] = {};
};

struct ShaderUse {
    ShaderKey key = 0;
    int stage = 0;
    uint64_t seenFrames = 0, draws = 0;
    uint64_t lastFrame = 0;
    uint32_t inputLayoutId = 0;         // VS: the layout it was last drawn with
    uint32_t srvSlots = 0;              // PS: texture slots that were bound when it drew
    uint64_t depthOnlyDraws = 0, fullScreenDraws = 0;
    uint32_t targetWidth = 0, targetHeight = 0;   // last target it drew into
    double coverageSum = 0;             // measured pixels / target pixels, summed over measured frames
    uint64_t coverageFrames = 0;
    std::map<uint64_t, MatrixCandidate> matrices;   // key: slot, offset, kind
    std::map<uint64_t, CameraCandidate> cameras;    // key: slot, offset, field
};

struct Gate2Totals {
    uint64_t draws3d = 0, pass = 0, position = 0, positionGuessed = 0, material = 0, all = 0, allConfirmed = 0;
};

struct Analysis {
    std::mutex lock;
    std::unordered_map<ShaderKey, ShaderUse> shaders;
    Gate2Totals gate2;
    uint64_t framesAnalysed = 0, framesWithScript = 0;
};
Analysis& analysis();

void analyseFrame(const FrameSnapshot& frame);
// Adds one frame's measured coverage for a shader: pixels its draws passed / pixels of their target.
void addCoverage(ShaderKey key, double fraction);
// shader_table.json draft: the loaded table's entries, plus one entry per shader seen, with reflection and guesses.
json::Value buildShaderDraft(const std::string& gameVersion);

}  // namespace rtg::probe
