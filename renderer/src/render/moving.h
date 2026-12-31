// Package 8: the moving world. Each frame, Arma's own draws of soldiers, vehicles, weapons and
// anything else not in the map database become instances for the new renderer, when
// shader_table.json says where their transform, bones and textures are. Draws the table does not
// explain are counted and left to Arma.
#pragma once
#include "render/scene.h"
#include "capture/frame_data.h"

#include <vector>

namespace rtg::render {

// How Arma's render space relates to map coordinates this frame (renderer.cpp works it out).
struct SpaceInfo {
    bool axesValid = false;      // render axes confirmed as (east, up, north)
    double staticOffset[3] = {}; // render space = map space + staticOffset
};

struct MovingItem {
    uint32_t drawIndex = 0;      // order in Arma's frame
    uint32_t model = kNone;
    uint32_t material = kNone;
    uint32_t flags = 0;
    Mat34 world;
    Hash64 trackKey = 0;         // mesh + pixel shader: only like is matched with like
    uint32_t boneFirst = 0, boneCount = 0;   // into MovingFrame::bones
    bool effect = false;         // drawn in Arma's order with blending, not through GPU culling
    bool additive = false;
    // Filled by the tracker.
    bool hasPrev = false;
    Mat34 prevWorld;
    uint32_t prevBoneFirst = 0;  // into MovingFrame::prevBones
};

struct MovingFrame {
    std::vector<MovingItem> items;       // in Arma's draw order
    std::vector<Mat34> bones, prevBones;
    uint32_t worldDraws = 0;             // draws of the passes the renderer covers
    uint32_t taken = 0;                  // became instances
    uint32_t coveredByStatic = 0;        // map objects Arma drew that we draw from the database
    uint32_t loading = 0;                // understood, data still on its way to the GPU
    uint32_t notUnderstood = 0;          // table or cache does not explain them: Arma keeps them
    uint32_t keptByArma = 0;             // sky, water, clouds and effects Arma keeps (package 9)
    uint32_t drawnOnTopByArma = 0;       // Arma draws them itself after the injection point (cut-over)
    void clear();
};

// Cut-over with some pass kinds stopped and others still Arma's: the new image goes into Arma's own
// targets before Arma's first remaining 3D draw, and everything Arma draws from there on lands on top.
struct InjectPlan {
    bool active = false;
    uint32_t remainingMask = 0;          // bit n = PassKind n is a 3D kind Arma still draws
    uint32_t firstDraw = UINT32_MAX;     // index of the first draw whose shader role is in remainingMask
};
// Finds the injection point in a recorded frame the way the recorder finds it live: by shader role.
InjectPlan makeInjectPlan(const FrameSnapshot& frame, uint32_t remainingMask);

// Builds the frame's moving instances on all cores.
void buildMovingFrame(const FrameSnapshot& frame, Scene& scene, const SpaceInfo& space, MovingFrame& out,
                      const InjectPlan& plan = InjectPlan());

// Frame-to-frame identity for motion vectors: an item is matched with last frame's item of the same
// mesh and pixel shader that is nearest to where that one was heading. Without this, two identical
// soldiers crossing would swap histories and smear.
class MotionTracker {
public:
    void match(MovingFrame& frame, const SpaceInfo& space);
    void reset();

private:
    struct Prev {
        Hash64 key = 0;
        double pos[3] = {};      // map space when the axes are known, else render space
        float vel[3] = {};
        Mat34 world;
        uint32_t boneFirst = 0, boneCount = 0;
    };
    std::vector<Prev> prev_;
    std::vector<Mat34> prevBones_;
    bool prevAxesValid_ = false;
};

}  // namespace rtg::render
