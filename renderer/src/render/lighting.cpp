#include "render/lighting.h"
#include "render/shader_fields.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rtg::render {

namespace {

float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

void lerp3(const float a[3], const float b[3], float t, float out[3]) {
    for (int i = 0; i < 3; ++i) out[i] = a[i] + (b[i] - a[i]) * t;
}

// Looks for a named colour in the constant buffers of the first draws that have it.
bool findVec(const FrameSnapshot& frame, const char* name, float* out, uint32_t count) {
    const ShaderTable& table = shaderTable();
    const size_t limit = std::min<size_t>(frame.draws.size(), 2048);
    for (size_t i = 0; i < limit; ++i) {
        const DrawRecord& d = frame.draws[i];
        if (readVec(d, table.find(d.shaders.ps), name, out, count)) return true;
        if (readVec(d, table.find(d.shaders.vs), name, out, count)) return true;
    }
    return false;
}

}  // namespace

LightingSources fillLighting(const FrameSnapshot& frame, FrameConstants& fc) {
    LightingSources src;
    const ScriptFrameState& s = frame.script;

    // Sun direction from the script (map axes east, north, up; pointing at the sun) into render axes.
    float sun[3] = {s.sunDir[0], s.sunDir[2], s.sunDir[1]};
    float len = std::sqrt(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
    if (len < 1e-3f) {
        // No direction sent: a plain east-to-west arc from the time of day, so there is still a day and a night.
        const float angle = (static_cast<float>(s.dayTime) - 6.0f) / 12.0f * 3.14159265f;
        sun[0] = std::cos(angle); sun[1] = std::sin(angle); sun[2] = 0.25f;
        len = std::sqrt(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
    }
    for (float& v : sun) v /= len;
    const float elevation = sun[1];
    const float day = smooth(-0.10f, 0.12f, elevation);
    const float overcast = std::clamp(s.overcast, 0.0f, 1.0f);
    std::memcpy(fc.sunDir, sun, 12);
    fc.sunDir[3] = 1.0f - day;

    // Approximation: warm and weak near the horizon, cut down hard by overcast, gone at night
    // (moonlight is folded into the night ambient).
    float sunColor[3];
    src.sunColor = findVec(frame, "sunColor", sunColor, 3);
    if (!src.sunColor) {
        const float low[3] = {1.00f, 0.55f, 0.30f}, high[3] = {1.00f, 0.96f, 0.90f};
        lerp3(low, high, smooth(0.0f, 0.45f, elevation), sunColor);
        const float strength = 2.6f * day * (1.0f - 0.88f * overcast);
        for (float& v : sunColor) v *= strength;
    }
    std::memcpy(fc.sunColor, sunColor, 12);
    fc.sunColor[3] = overcast;

    float sky[3];
    src.ambient = findVec(frame, "ambient", sky, 3);
    if (!src.ambient) {
        const float night[3] = {0.012f, 0.018f, 0.035f};
        const float clear[3] = {0.30f, 0.40f, 0.58f}, grey[3] = {0.42f, 0.44f, 0.47f};
        float dayColor[3];
        lerp3(clear, grey, overcast, dayColor);
        lerp3(night, dayColor, day, sky);
    }
    std::memcpy(fc.ambientSky, sky, 12);
    float ground[3];
    src.ambientGround = findVec(frame, "ambientGround", ground, 3);
    if (!src.ambientGround) {
        const float tint[3] = {0.50f, 0.46f, 0.40f};
        for (int i = 0; i < 3; ++i) ground[i] = sky[i] * tint[i];
    }
    std::memcpy(fc.ambientGround, ground, 12);

    // Fog: exponential, density from the script's fog value. Arma's fog also has a height falloff
    // that this does not model yet.
    float fogColor[3];
    src.fogColor = findVec(frame, "fogColor", fogColor, 3);
    if (!src.fogColor) {
        for (int i = 0; i < 3; ++i) fogColor[i] = sky[i] * 1.35f + sunColor[i] * 0.05f;
    }
    std::memcpy(fc.fogColor, fogColor, 12);
    const float fog = std::clamp(s.fog, 0.0f, 1.0f);
    fc.fogColor[3] = 0.00004f + fog * fog * 0.03f + std::clamp(s.rain, 0.0f, 1.0f) * 0.0004f;

    float exposure = 1.0f;
    src.exposure = findVec(frame, "exposure", &exposure, 1);
    if (!src.exposure) exposure = 1.0f + (1.0f - day) * 5.0f;   // stand-in for Arma's eye adaptation at night
    fc.exposure = exposure;
    fc.windStrength = 0.25f + 0.75f * std::max(overcast, std::clamp(s.rain, 0.0f, 1.0f));
    return src;
}

}  // namespace rtg::render
