// Shared plain types. No Windows headers here.
#pragma once
#include <cstdint>
#include <cstddef>
#include <array>
#include <string>

namespace rtg {

struct float2 { float x = 0, y = 0; };
struct float3 { float x = 0, y = 0, z = 0; };
struct float4 { float x = 0, y = 0, z = 0, w = 0; };
// Row-major 4x4, row-vector convention (v * M), matching HLSL "row_major" packing used in our shaders.
struct float4x4 { std::array<float, 16> m{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; };
struct float3x4 { std::array<float, 12> m{1,0,0,0, 0,1,0,0, 0,0,1,0}; };  // affine world transform, rows = X,Y,Z axes + translation in .w

using Hash64 = uint64_t;
Hash64 hash64(const void* data, size_t size, Hash64 seed = 0);   // core/hash.cpp, xxHash64-compatible

// Arma world coordinates: X east, Y north, Z up (ASL), metres. The renderer converts once, in render/.
struct WorldPos { double x = 0, y = 0, z = 0; };

// Content keys. A mesh/texture/material is named by the hash of its GPU data so the same thing
// seen in two frames, or on two PCs, gets the same key.
using MeshKey = Hash64;
using TextureKey = Hash64;
using ShaderKey = Hash64;    // hash of shader bytecode
using MaterialKey = Hash64;  // hash of (shader keys, texture keys, material constants)

}  // namespace rtg
