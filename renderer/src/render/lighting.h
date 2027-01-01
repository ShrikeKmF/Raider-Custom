// Package 6: light for the frame. The aim is to match Arma's sun, ambient, night and overcast
// light before improving anything. Values come from Arma's own constant buffers where
// shader_table.json names them (sunColor, ambient, ambientGround, fogColor, exposure); the rest is
// an approximation from the script state, to be tuned against captures with the image-difference
// tool (docs/TESTING_B.md, package 6).
#pragma once
#include "render/gpu_types.h"
#include "capture/frame_data.h"

namespace rtg::render {

struct LightingSources {   // which values came from Arma's constant buffers this frame
    bool sunColor = false, ambient = false, ambientGround = false, fogColor = false, exposure = false;
};

LightingSources fillLighting(const FrameSnapshot& frame, FrameConstants& fc);

}  // namespace rtg::render
