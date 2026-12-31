// Constant-buffer snapshots (CbSnapshot::data) come from here. A frame can need thousands, so the byte
// vectors and the shared_ptr control blocks are recycled: in steady state making a snapshot does not
// touch the heap. Safe from any thread; the last reference may be dropped on any thread.
#pragma once
#include <cstdint>
#include <cstddef>
#include <memory>
#include <vector>

namespace rtg::capture {
// A vector of exactly 'size' bytes with unspecified contents. Fill it, then share it as const.
std::shared_ptr<std::vector<uint8_t>> acquireCbVector(size_t size);
}  // namespace rtg::capture
