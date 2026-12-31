// Package 2: the frame probe. Measures what Arma's renderer does and writes it to
// <profile>/rtg_renderer/probe/. Changes nothing Arma draws.
#pragma once
#include <cstdint>
#include <string>

namespace rtg::probe {

// Adds the probe's listener (after the recorder's) and opens the output files. Idempotent.
void start(const std::wstring& rootFolder, const std::string& gameVersion);
// Writes every output file and removes the listener.
void stop();
bool running();
// Queues a write of shaders.json, readbacks.csv and summary.txt now (they are also written every 10 s).
void writeOutputs();

struct Summary {
    uint64_t frames = 0, sampledFrames = 0;
    size_t shadersSeen = 0;
    // Gate 2: share of 3D draws in sampled frames where the pass, the object position and the material
    // inputs are all identified by shader_table.json. 'Confirmed' counts entries a person has confirmed only.
    double gate2 = 0, gate2Confirmed = 0;
    double sharePass = 0, sharePosition = 0, shareMaterial = 0, sharePositionGuessed = 0;
    double shareUnknownShader = 0;      // draws whose shader was created before the hooks went in
    double avgHookMsImmediate = 0, avgD3dMsImmediate = 0, avgHookNsPerCall = 0;
};
Summary summary();

}  // namespace rtg::probe
