#include "render/moving.h"
#include "render/thread_stats.h"
#include "core/jobs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace rtg::render {

namespace {

constexpr uint32_t kMaxBones = 256;
constexpr uint32_t kMaxInstancesPerDraw = 1024;
constexpr double kMaxStep = 4.0;            // metres an item may be from its predicted place and still match
constexpr size_t kMaxPairs = 4096;          // above this a group is matched in draw order instead

struct Chunk {
    uint32_t begin = 0;
    std::vector<MovingItem> items;
    std::vector<Mat34> bones;
    uint32_t worldDraws = 0, taken = 0, covered = 0, loading = 0, notUnderstood = 0, kept = 0, onTop = 0;
};

bool mainViewPass(PassKind k) {
    return k != PassKind::ShadowMap && k != PassKind::PiP && k != PassKind::Ui && k != PassKind::PostProcess &&
           k != PassKind::ReadbackOnly;
}

void decodeDraw(const FrameSnapshot& frame, const DrawRecord& d, Scene& scene, const SpaceInfo& space, const InjectPlan& plan,
                Chunk& out) {
    if (d.index >= frame.uiFirstDraw) return;
    const PassKind passKind = d.passIndex < frame.passes.size() ? frame.passes[d.passIndex].kind : PassKind::Unknown;
    if (!mainViewPass(passKind)) return;
    const ShaderTable& table = shaderTable();
    const PassKind role = table.roleOf(d.shaders);
    // After the injection point Arma draws on top of the new image: its remaining pass kinds, and
    // draws nobody has named (those are never stopped). Such a draw is Arma's, not a gap in ours.
    const bool afterInjection = plan.active && d.index >= plan.firstDraw;
    const bool armaOnTop = afterInjection && (role == PassKind::Unknown || ((plan.remainingMask >> static_cast<uint32_t>(role)) & 1u));
    switch (role) {
        case PassKind::Opaque: case PassKind::Terrain: case PassKind::Vegetation:
        case PassKind::Transparent: case PassKind::Particles:
            // Drawing it as well would blend effects twice.
            if (armaOnTop) { ++out.onTop; return; }
            break;
        case PassKind::Water: case PassKind::Sky: case PassKind::Clouds:
            // Package 9: these stay Arma's until the table and the renderer cover them.
            armaOnTop ? ++out.onTop : ++out.kept;
            return;
        case PassKind::Unknown:
            // A draw into the scene that nobody has named yet is part of Arma's image all the same.
            if (passKind == PassKind::Unknown || passKind == PassKind::Opaque || passKind == PassKind::Transparent)
                armaOnTop ? ++out.onTop : ++out.kept;
            return;
        default:
            return;   // shadow maps, depth pre-pass, post-processing: not part of what we draw
    }
    ++out.worldDraws;
    const bool effectRole = role == PassKind::Transparent || role == PassKind::Particles;
    const ShaderInfo* vs = table.find(d.shaders.vs);
    const ShaderInfo* ps = table.find(d.shaders.ps);
    const CbField* worldField = vs ? vs->field("world") : nullptr;
    const auto leave = [&] { effectRole ? ++out.kept : ++out.notUnderstood; };
    // Effects must be confirmed by a person in the table: a wrong guess there changes what smoke hides.
    if (!vs || !ps || !worldField || !isMatrixKind(worldField->kind) || (effectRole && !(vs->confirmed && ps->confirmed))) {
        leave();
        return;
    }
    const uint32_t instances = d.instanceCount ? d.instanceCount : 1;
    const bool worldArray = worldField->kind.find("[]") != std::string::npos;
    if (d.indirect || instances > kMaxInstancesPerDraw || (instances > 1 && (!worldArray || worldField->count < instances))) {
        leave();
        return;
    }
    const MeshKey meshKey = meshKeyForDraw(d);
    if (meshKey == 0) {   // dynamic geometry: nothing cached to draw from
        leave();
        return;
    }
    bool loading = false;
    const uint32_t model = scene.modelForMesh(meshKey, d.shaders.vs, loading);
    if (model == kNone) {
        if (loading) ++out.loading;
        else leave();
        return;
    }

    MaterialDesc desc;
    desc.ps = d.shaders.ps;
    desc.family = familyFromName(ps->material, desc.familyKnown);
    describeTextures(ps, d.srvKey, desc);
    float v[4];
    if (readVec(d, ps, "baseColor", v, 4)) std::memcpy(desc.baseColor, v, 16);
    if (readVec(d, ps, "specular", v, 4)) std::memcpy(desc.specColor, v, 16);
    if (readVec(d, ps, "alphaRef", v, 1)) desc.alphaRef = v[0];
    const bool effect = desc.family == FamilyEffectAlpha || desc.family == FamilyEffectAdditive;
    if (effectRole && !effect && desc.family != FamilyGlass) {
        ++out.kept;   // a transparent draw whose material we have no blended family for
        return;
    }

    // Bones: "bones" are applied before the world transform, "bonesWorld" replace it.
    uint32_t boneFirst = 0, boneCount = 0;
    uint32_t flags = 0;
    const CbField* bonesField = vs->field("bonesWorld");
    const bool bonesAreWorld = bonesField != nullptr;
    if (!bonesField) bonesField = vs->field("bones");
    const VertexLayout layout = layoutFor(*vs);
    if (bonesField && isMatrixKind(bonesField->kind) && layout.boneIndices.format != VfNone) {
        boneFirst = static_cast<uint32_t>(out.bones.size());
        const uint32_t n = std::min(bonesField->count, kMaxBones);
        Mat34 bone;
        for (uint32_t b = 0; b < n && readMat34(d, *bonesField, b, bone); ++b) out.bones.push_back(bone);
        boneCount = static_cast<uint32_t>(out.bones.size()) - boneFirst;
        if (boneCount == 0) {
            leave();
            return;
        }
        flags |= kInstSkinned;
    }

    const uint32_t material = scene.materialFor(desc);
    struct { uint64_t mesh, ps; } trackData = {meshKey, d.shaders.ps};
    const Hash64 trackKey = hash64(&trackData, sizeof(trackData));
    for (uint32_t i = 0; i < instances; ++i) {
        MovingItem item;
        if (!readMat34(d, *worldField, worldArray ? i : 0, item.world)) {
            leave();
            return;
        }
        if (bonesAreWorld && boneCount) item.world = Mat34();
        // Arma also draws the nearby map objects; those we already draw from the map database.
        if (!effect && space.axesValid && boneCount == 0) {
            Mat34 mapSpace = item.world;
            mapSpace.m[3] -= static_cast<float>(space.staticOffset[0]);
            mapSpace.m[7] -= static_cast<float>(space.staticOffset[1]);
            mapSpace.m[11] -= static_cast<float>(space.staticOffset[2]);
            if (scene.coveredByStatic(meshKey, mapSpace)) {
                ++out.covered;
                continue;
            }
        }
        item.drawIndex = d.index;
        item.model = model;
        item.material = material;
        item.flags = flags;
        item.trackKey = trackKey;
        item.boneFirst = boneFirst;
        item.boneCount = boneCount;
        item.effect = effect;
        item.additive = desc.family == FamilyEffectAdditive;
        out.items.push_back(item);
    }
    ++out.taken;
}

}  // namespace

void MovingFrame::clear() {
    items.clear();
    bones.clear();
    prevBones.clear();
    worldDraws = taken = coveredByStatic = loading = notUnderstood = keptByArma = drawnOnTopByArma = 0;
}

InjectPlan makeInjectPlan(const FrameSnapshot& frame, uint32_t remainingMask) {
    InjectPlan plan;
    plan.active = true;
    plan.remainingMask = remainingMask & ~1u;   // Unknown is never a trigger
    if (plan.remainingMask == 0) return plan;
    const ShaderTable& table = shaderTable();
    for (const DrawRecord& d : frame.draws) {
        if (d.index >= frame.uiFirstDraw) break;
        if ((plan.remainingMask >> static_cast<uint32_t>(table.roleOf(d.shaders))) & 1u) {
            plan.firstDraw = d.index;
            break;
        }
    }
    return plan;
}

void buildMovingFrame(const FrameSnapshot& frame, Scene& scene, const SpaceInfo& space, MovingFrame& out, const InjectPlan& plan) {
    out.clear();
    const uint32_t count = static_cast<uint32_t>(frame.draws.size());
    if (count == 0) return;
    std::vector<Chunk> chunks;
    std::mutex chunkMutex;
    jobs::parallelFor(count, 256, [&](uint32_t begin, uint32_t end) {
        ScopedThreadTime timed;
        Chunk c;
        c.begin = begin;
        for (uint32_t i = begin; i < end; ++i) decodeDraw(frame, frame.draws[i], scene, space, plan, c);
        std::lock_guard<std::mutex> lock(chunkMutex);
        chunks.push_back(std::move(c));
    });
    // Chunks finish in any order; Arma's draw order is put back here.
    std::sort(chunks.begin(), chunks.end(), [](const Chunk& a, const Chunk& b) { return a.begin < b.begin; });
    for (Chunk& c : chunks) {
        const uint32_t boneBase = static_cast<uint32_t>(out.bones.size());
        out.bones.insert(out.bones.end(), c.bones.begin(), c.bones.end());
        for (MovingItem& item : c.items) {
            item.boneFirst += boneBase;
            out.items.push_back(item);
        }
        out.worldDraws += c.worldDraws;
        out.taken += c.taken;
        out.coveredByStatic += c.covered;
        out.loading += c.loading;
        out.notUnderstood += c.notUnderstood;
        out.keptByArma += c.kept;
        out.drawnOnTopByArma += c.onTop;
    }
}

void MotionTracker::reset() {
    prev_.clear();
    prevBones_.clear();
}

void MotionTracker::match(MovingFrame& frame, const SpaceInfo& space) {
    ScopedThreadTime timed;
    // Positions are compared in map space when we can get there: Arma's render space may move with the camera.
    const auto position = [&](const Mat34& w, double p[3]) {
        p[0] = w.m[3]; p[1] = w.m[7]; p[2] = w.m[11];
        if (space.axesValid) {
            for (int a = 0; a < 3; ++a) p[a] -= space.staticOffset[a];
        }
    };
    if (space.axesValid != prevAxesValid_) reset();   // positions from before are in the other space
    prevAxesValid_ = space.axesValid;

    std::unordered_map<Hash64, std::vector<uint32_t>> previousByKey, currentByKey;
    for (uint32_t j = 0; j < prev_.size(); ++j) previousByKey[prev_[j].key].push_back(j);
    for (uint32_t i = 0; i < frame.items.size(); ++i) currentByKey[frame.items[i].trackKey].push_back(i);

    std::vector<int32_t> matchOf(frame.items.size(), -1);
    struct Pair { float cost; uint32_t cur, prev; };
    std::vector<Pair> pairs;
    std::vector<uint8_t> prevTaken(prev_.size(), 0);
    for (const auto& [key, current] : currentByKey) {
        const auto found = previousByKey.find(key);
        if (found == previousByKey.end()) continue;
        const std::vector<uint32_t>& previous = found->second;
        const auto cost = [&](uint32_t cur, uint32_t prev) {
            double p[3];
            position(frame.items[cur].world, p);
            const Prev& q = prev_[prev];
            const double dx = p[0] - (q.pos[0] + q.vel[0]), dy = p[1] - (q.pos[1] + q.vel[1]), dz = p[2] - (q.pos[2] + q.vel[2]);
            return dx * dx + dy * dy + dz * dz;
        };
        if (current.size() * previous.size() <= kMaxPairs) {
            // Cheapest pairs first, each item used once: crossing soldiers keep their own history
            // because each is nearest to where its own last position was heading.
            pairs.clear();
            for (uint32_t c : current) {
                for (uint32_t p : previous) {
                    const double k = cost(c, p);
                    if (k <= kMaxStep * kMaxStep) pairs.push_back({static_cast<float>(k), c, p});
                }
            }
            std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
                return a.cost != b.cost ? a.cost < b.cost : (a.cur != b.cur ? a.cur < b.cur : a.prev < b.prev);
            });
            for (const Pair& pr : pairs) {
                if (matchOf[pr.cur] >= 0 || prevTaken[pr.prev]) continue;
                matchOf[pr.cur] = static_cast<int32_t>(pr.prev);
                prevTaken[pr.prev] = 1;
            }
        } else if (current.size() == previous.size()) {
            // Large groups of the same thing (clutter): Arma's draw order is stable enough to pair by,
            // and a pair that moved too far is simply left without history.
            for (size_t k = 0; k < current.size(); ++k) {
                if (cost(current[k], previous[k]) <= kMaxStep * kMaxStep) matchOf[current[k]] = static_cast<int32_t>(previous[k]);
            }
        }
    }

    frame.prevBones.clear();
    std::vector<Prev> next(frame.items.size());
    for (uint32_t i = 0; i < frame.items.size(); ++i) {
        MovingItem& item = frame.items[i];
        Prev& n = next[i];
        n.key = item.trackKey;
        position(item.world, n.pos);
        n.world = item.world;
        n.boneFirst = item.boneFirst;
        n.boneCount = item.boneCount;
        if (matchOf[i] < 0) continue;
        const Prev& q = prev_[static_cast<size_t>(matchOf[i])];
        for (int a = 0; a < 3; ++a) n.vel[a] = static_cast<float>(n.pos[a] - q.pos[a]);
        item.hasPrev = true;
        item.prevWorld = q.world;
        if (item.boneCount && q.boneCount == item.boneCount) {
            item.prevBoneFirst = static_cast<uint32_t>(frame.prevBones.size());
            frame.prevBones.insert(frame.prevBones.end(), prevBones_.begin() + q.boneFirst, prevBones_.begin() + q.boneFirst + q.boneCount);
        } else if (item.boneCount) {
            // No bone history: use this frame's bones so the motion vector is the body's motion only.
            item.prevBoneFirst = static_cast<uint32_t>(frame.prevBones.size());
            frame.prevBones.insert(frame.prevBones.end(), frame.bones.begin() + item.boneFirst,
                                   frame.bones.begin() + item.boneFirst + item.boneCount);
        }
    }
    // Items without a match still need previous bones to read.
    for (MovingItem& item : frame.items) {
        if (item.hasPrev || item.boneCount == 0) continue;
        item.prevBoneFirst = static_cast<uint32_t>(frame.prevBones.size());
        frame.prevBones.insert(frame.prevBones.end(), frame.bones.begin() + item.boneFirst,
                               frame.bones.begin() + item.boneFirst + item.boneCount);
    }
    prev_ = std::move(next);
    prevBones_ = frame.bones;
}

}  // namespace rtg::render
