// Pointer -> record map for the hooks. Lookups take no lock: they are on the path of every D3D11 call.
// Records are created once per distinct address and reused in place when the address comes back
// (D3D11 objects are heap blocks, so addresses recur), which is why nothing is ever removed.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace rtg {

template <class V>
class PtrMap {
public:
    explicit PtrMap(size_t initialCapacity = 1024) { table_.store(newTable(initialCapacity), std::memory_order_release); }
    ~PtrMap() {
        Table* t = table_.load(std::memory_order_acquire);
        for (size_t i = 0; i <= t->mask; ++i) delete t->slots[i].value.load(std::memory_order_relaxed);
    }
    PtrMap(const PtrMap&) = delete;
    PtrMap& operator=(const PtrMap&) = delete;

    V* find(const void* key) const {
        const Table* t = table_.load(std::memory_order_acquire);
        for (size_t i = hashOf(key) & t->mask;; i = (i + 1) & t->mask) {
            const void* k = t->slots[i].key.load(std::memory_order_acquire);
            if (k == key) return t->slots[i].value.load(std::memory_order_acquire);
            if (!k) return nullptr;
        }
    }

    // Returns the record for key, creating it if needed. 'existed' tells the caller to reset a reused record.
    V* obtain(const void* key, bool* existed = nullptr) {
        std::lock_guard<std::mutex> guard(writeLock_);
        Table* t = table_.load(std::memory_order_relaxed);
        size_t i = hashOf(key) & t->mask;
        for (;; i = (i + 1) & t->mask) {
            const void* k = t->slots[i].key.load(std::memory_order_relaxed);
            if (k == key) {
                if (existed) *existed = true;
                return t->slots[i].value.load(std::memory_order_relaxed);
            }
            if (!k) break;
        }
        if (existed) *existed = false;
        V* v = new V();
        t->slots[i].value.store(v, std::memory_order_release);   // value first: a reader that sees the key sees the value
        t->slots[i].key.store(key, std::memory_order_release);
        if (++used_ * 10 > (t->mask + 1) * 6) grow(t);
        return v;
    }

    template <class F>
    void forEach(F&& fn) {
        std::lock_guard<std::mutex> guard(writeLock_);
        Table* t = table_.load(std::memory_order_relaxed);
        for (size_t i = 0; i <= t->mask; ++i)
            if (const void* k = t->slots[i].key.load(std::memory_order_relaxed)) fn(k, *t->slots[i].value.load(std::memory_order_relaxed));
    }

    size_t size() const { return used_; }

private:
    struct Slot {
        std::atomic<const void*> key{nullptr};
        std::atomic<V*> value{nullptr};
    };
    struct Table {
        size_t mask = 0;
        std::unique_ptr<Slot[]> slots;
    };

    static size_t hashOf(const void* p) {
        uint64_t x = reinterpret_cast<uintptr_t>(p) >> 4;   // heap blocks are 16-byte aligned
        x *= 0x9E3779B97F4A7C15ULL;
        return static_cast<size_t>(x >> 20);
    }

    Table* newTable(size_t capacity) {
        size_t n = 16;
        while (n < capacity) n <<= 1;
        auto t = std::make_unique<Table>();
        t->mask = n - 1;
        t->slots = std::make_unique<Slot[]>(n);
        tables_.push_back(std::move(t));
        return tables_.back().get();
    }

    // The old table stays allocated: a reader may still be walking it. Sizes double, so the waste is bounded.
    void grow(Table* old) {
        Table* t = newTable((old->mask + 1) * 2);
        for (size_t i = 0; i <= old->mask; ++i) {
            const void* k = old->slots[i].key.load(std::memory_order_relaxed);
            if (!k) continue;
            size_t j = hashOf(k) & t->mask;
            while (t->slots[j].key.load(std::memory_order_relaxed)) j = (j + 1) & t->mask;
            t->slots[j].value.store(old->slots[i].value.load(std::memory_order_relaxed), std::memory_order_relaxed);
            t->slots[j].key.store(k, std::memory_order_relaxed);
        }
        table_.store(t, std::memory_order_release);
    }

    std::atomic<Table*> table_{nullptr};
    std::vector<std::unique_ptr<Table>> tables_;
    std::mutex writeLock_;
    size_t used_ = 0;
};

// Lock held for a few instructions only (copying a pointer, a small memcpy).
class SpinLock {
public:
    void lock() {
        while (flag_.test_and_set(std::memory_order_acquire)) {
            while (flag_.test(std::memory_order_relaxed)) pause();
        }
    }
    void unlock() { flag_.clear(std::memory_order_release); }

private:
    static void pause();
    std::atomic_flag flag_;
};

}  // namespace rtg

#include <immintrin.h>
inline void rtg::SpinLock::pause() { _mm_pause(); }
