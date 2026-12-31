// Job system: one worker per logical core minus two (Arma's main and render threads keep theirs).
// Used for streaming, decompression, culling prep, LOD generation and D3D12 command recording.
#pragma once
#include <cstdint>
#include <functional>

namespace rtg::jobs {
struct Counter;   // opaque; wait() blocks until every job added with it has run

void start(unsigned workers = 0);   // 0 = automatic
void stop();
unsigned workerCount();

enum class Priority { High, Normal, Background };
void run(std::function<void()> fn, Counter* counter = nullptr, Priority p = Priority::Normal);
// Splits [0, count) into chunks of at least minChunk and runs fn(begin, end) on workers.
void parallelFor(uint32_t count, uint32_t minChunk, const std::function<void(uint32_t, uint32_t)>& fn);

Counter* newCounter();
void wait(Counter* c);          // the calling thread helps run jobs while it waits
void freeCounter(Counter* c);
}  // namespace rtg::jobs
