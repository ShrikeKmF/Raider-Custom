// The part of cut-over the recorder calls for every recorded draw. Internal to capture/ and cutover/.
#pragma once
#include "cutover/policy.h"
#include <atomic>

namespace rtg::hook { struct ContextState; }

namespace rtg::cutover::detail {
extern std::atomic<bool> g_skipping;   // enabled, and at least one pass kind is blocked
inline bool enabled() { return g_skipping.load(std::memory_order_relaxed); }
// Decides for one draw on this context, and keeps the open queries' "tainted" flags in step.
bool skipDraw(hook::ContextState& s, const DrawRecord& d, PassKind role);
}  // namespace rtg::cutover::detail
