// Image-difference tool (packages 3 and 6). Compares two images on the GPU and reports the mean and
// the largest per-pixel difference, in 0..1 colour units.
//
// Gate 3 uses it twice: Arma's image against a reference captured earlier at the same fixed view
// (two runs of the original give the limit that "no visible difference" means), then the new
// image against Arma's. Package 6 uses it for the 20 fixed views.
#pragma once
#include <cstdint>

struct ID3D12Device;

namespace rtg::imagediff {

enum class Source { NewImage, ArmaImage, Reference };

struct Result {
    bool valid = false;
    float mean = 0;           // mean over pixels of the mean absolute RGB difference
    float max = 0;            // largest absolute difference of any channel of any pixel
    float fractionOver = 0;   // share of pixels whose largest channel difference is above settings().imageDiffLimit
    uint32_t width = 0, height = 0;
    uint64_t serial = 0;      // goes up by one per finished comparison
};

bool init(ID3D12Device* device);   // after interop::init
void shutdown();

// Both may be called from any thread; the work happens in service().
void requestCaptureReference();                 // keep Arma's current image as the reference
void requestCompare(Source a, Source b);

// Runs pending requests and waits for the GPU. Called by the renderer's thread; never call it on
// one of Arma's threads.
void service();

Result lastResult();

}  // namespace rtg::imagediff
