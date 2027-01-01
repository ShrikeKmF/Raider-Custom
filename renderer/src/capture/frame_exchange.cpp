#include "capture/frame_data.h"
#include <mutex>

namespace rtg {
namespace {
// Three snapshots are enough when consumers let go within a frame; the pool grows to this many when
// a consumer holds on (a long analysis job), and past that a snapshot is made and dropped per frame.
constexpr size_t kPoolLimit = 8;

struct ExchangeState {
    // Held for a pointer copy only, by either side: the producer cannot be held up by a consumer's work.
    std::mutex lock;
    std::vector<std::shared_ptr<FrameSnapshot>> pool;
    std::shared_ptr<FrameSnapshot> writing;
    std::shared_ptr<FrameSnapshot> published;
};
ExchangeState& state() {
    static ExchangeState* s = new ExchangeState();
    return *s;
}

void resetForWrite(FrameSnapshot& f) {
    f.frameNumber = 0;
    f.cpuMsInD3D = 0;
    f.passes.clear();
    f.script = ScriptFrameState();
    f.camera.valid = false;
    f.backbufferWidth = f.backbufferHeight = 0;
    f.uiFirstDraw = UINT32_MAX;
}
}  // namespace

FrameSnapshot& FrameExchange::beginWrite() {
    ExchangeState& s = state();
    std::shared_ptr<FrameSnapshot> next;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        if (s.writing) return *s.writing;   // beginWrite twice without endWrite: keep writing the same frame
        for (auto& candidate : s.pool) {
            // use_count 1 = only the pool holds it. Consumers get references only from 'published', under
            // this lock, so a free snapshot cannot gain one behind our back.
            if (candidate != s.published && candidate.use_count() == 1) {
                next = candidate;
                break;
            }
        }
        if (!next) {
            next = std::make_shared<FrameSnapshot>();
            if (s.pool.size() < kPoolLimit) s.pool.push_back(next);
        }
        s.writing = next;
    }
    resetForWrite(*next);
    return *next;
}

void FrameExchange::endWrite() {
    ExchangeState& s = state();
    std::lock_guard<std::mutex> guard(s.lock);
    if (!s.writing) return;
    s.published = std::move(s.writing);
    s.writing.reset();
}

std::shared_ptr<const FrameSnapshot> FrameExchange::latest() {
    ExchangeState& s = state();
    std::lock_guard<std::mutex> guard(s.lock);
    return s.published;
}

FrameExchange& frameExchange() {
    static FrameExchange exchange;
    return exchange;
}
}  // namespace rtg
