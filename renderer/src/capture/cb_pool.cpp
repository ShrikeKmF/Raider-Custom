#include "capture/cb_pool.h"
#include "core/ptr_map.h"   // SpinLock

namespace rtg::capture {
namespace {
constexpr size_t kMaxPooled = 32768;         // vectors kept for reuse
constexpr size_t kMaxPooledBytes = 65536;    // the largest constant buffer D3D11 allows: every snapshot comes from the pool
constexpr size_t kSmallBytes = 4096;         // vectors up to this size are kept whatever their number
constexpr size_t kMaxLargeBytes = 16u << 20; // all larger vectors in the pool together

struct VectorPool {
    SpinLock lock;
    std::vector<std::vector<uint8_t>*> free;
    size_t largeBytes = 0;   // capacity of the pooled vectors over kSmallBytes
};
VectorPool& vectorPool() {
    static VectorPool* p = new VectorPool();   // never destroyed: snapshots can outlive static destruction order
    return *p;
}

struct Recycle {
    void operator()(std::vector<uint8_t>* v) const noexcept {
        if (v->capacity() <= kMaxPooledBytes) {
            VectorPool& pool = vectorPool();
            pool.lock.lock();
            // Only while there is room without growing the list: no allocation may happen under the spin lock.
            const size_t large = v->capacity() > kSmallBytes ? v->capacity() : 0;
            const bool keep = pool.free.size() < pool.free.capacity() && pool.largeBytes + large <= kMaxLargeBytes;
            if (keep) {
                pool.free.push_back(v);
                pool.largeBytes += large;
            }
            pool.lock.unlock();
            if (keep) return;
        }
        delete v;
    }
};

// Free list of same-sized blocks for the shared_ptr control blocks.
struct BlockList {
    SpinLock lock;
    void* head = nullptr;
};
template <size_t Size>
BlockList& blockList() {
    static BlockList* list = new BlockList();
    return *list;
}

template <class T>
struct BlockAllocator {
    using value_type = T;
    BlockAllocator() = default;
    template <class U> BlockAllocator(const BlockAllocator<U>&) noexcept {}
    static constexpr size_t kSize = sizeof(T) < sizeof(void*) ? sizeof(void*) : sizeof(T);
    T* allocate(size_t n) {
        if (n != 1) return static_cast<T*>(::operator new(n * sizeof(T)));
        BlockList& list = blockList<kSize>();
        list.lock.lock();
        void* block = list.head;
        if (block) list.head = *static_cast<void**>(block);
        list.lock.unlock();
        return static_cast<T*>(block ? block : ::operator new(kSize));
    }
    void deallocate(T* p, size_t n) noexcept {
        if (n != 1) {
            ::operator delete(p);
            return;
        }
        BlockList& list = blockList<kSize>();
        list.lock.lock();
        *reinterpret_cast<void**>(p) = list.head;
        list.head = p;
        list.lock.unlock();
    }
    template <class U> bool operator==(const BlockAllocator<U>&) const noexcept { return true; }
    template <class U> bool operator!=(const BlockAllocator<U>&) const noexcept { return false; }
};
}  // namespace

std::shared_ptr<std::vector<uint8_t>> acquireCbVector(size_t size) {
    VectorPool& pool = vectorPool();
    std::vector<uint8_t>* v = nullptr;
    pool.lock.lock();
    if (!pool.free.empty()) {
        v = pool.free.back();
        pool.free.pop_back();
        if (v->capacity() > kSmallBytes) pool.largeBytes -= v->capacity();
    }
    const bool needRoom = pool.free.capacity() == 0;
    pool.lock.unlock();
    if (needRoom) {
        // First use: size the list once, outside the spin lock, then swap it in.
        std::vector<std::vector<uint8_t>*> room;
        room.reserve(kMaxPooled);
        pool.lock.lock();
        if (pool.free.capacity() == 0) pool.free.swap(room);
        pool.lock.unlock();
    }
    if (!v) v = new std::vector<uint8_t>();
    try {
        v->resize(size);
    } catch (...) {
        delete v;
        throw;
    }
    // If making the control block throws, shared_ptr itself hands v to Recycle.
    return std::shared_ptr<std::vector<uint8_t>>(v, Recycle{}, BlockAllocator<uint8_t>{});
}
}  // namespace rtg::capture
