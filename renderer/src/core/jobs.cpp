// Job system: three priority queues behind one lock, one worker per spare logical core.
// A locked queue is enough here: jobs are coarse (a chunk of instances, one asset, one command list),
// so the lock is taken a few thousand times a frame at most and is never held while a job runs.
#include "core/jobs.h"
#include "core/log.h"
#include "hook/hooks.h"
#include <windows.h>
#include <process.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace rtg::jobs {

struct Counter {
    std::atomic<uint32_t> pending{0};
};

namespace {
struct Job {
    std::function<void()> fn;
    Counter* counter = nullptr;
};

constexpr int kPriorities = 3;

std::mutex g_lock;
std::condition_variable g_wake;       // workers: a job was queued, or stop
std::condition_variable g_finished;   // waiters: some counter reached zero
std::deque<Job> g_queue[kPriorities];
// Thread handles, not std::thread objects: a global std::thread that is still joinable when the process
// exits ends the process in its destructor. A handle left open at exit costs nothing.
std::vector<HANDLE> g_workers;
bool g_stopping = false;
std::atomic<unsigned> g_workerCount{0};

// Takes the most urgent job at or above 'lowest'. Caller holds g_lock.
bool popLocked(Job& out, int lowest) {
    for (int p = 0; p <= lowest; ++p) {
        if (!g_queue[p].empty()) {
            out = std::move(g_queue[p].front());
            g_queue[p].pop_front();
            return true;
        }
    }
    return false;
}

void execute(Job& job) {
    try {
        job.fn();
    } catch (const std::exception& e) {
        RTG_LOGE("jobs", "job threw: %s", e.what());
    } catch (...) {
        RTG_LOGE("jobs", "job threw an unknown exception");
    }
    job.fn = nullptr;   // release captures before waiters are told the work is done
    if (job.counter && job.counter->pending.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        std::lock_guard<std::mutex> guard(g_lock);   // taken so a waiter cannot miss the wake between its check and its sleep
        g_finished.notify_all();
    }
}

unsigned __stdcall workerMain(void* indexValue) {
    const unsigned index = static_cast<unsigned>(reinterpret_cast<uintptr_t>(indexValue));
    wchar_t name[32];
    swprintf_s(name, L"rtg job %u", index);
    SetThreadDescription(GetCurrentThread(), name);
    // Slightly below normal so Arma's own threads win when every core is busy.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    hook::setThreadInternal(true);   // D3D11 calls made by our jobs are not Arma's and must not be recorded
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(g_lock);
            g_wake.wait(lock, [&] { return g_stopping || popLocked(job, kPriorities - 1); });
            if (!job.fn) return 0;   // stopping and nothing was taken
        }
        execute(job);
    }
}
}  // namespace

void start(unsigned workers) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (!g_workers.empty()) return;
    if (workers == 0) {
        unsigned logical = std::thread::hardware_concurrency();
        workers = logical > 3 ? logical - 2 : 1;   // Arma's main and render threads keep a core each
    }
    g_stopping = false;
    g_workers.reserve(workers);
    for (unsigned i = 0; i < workers; ++i) {
        const uintptr_t handle = _beginthreadex(nullptr, 0, &workerMain, reinterpret_cast<void*>(static_cast<uintptr_t>(i)), 0, nullptr);
        if (handle) g_workers.push_back(reinterpret_cast<HANDLE>(handle));
    }
    g_workerCount.store(static_cast<unsigned>(g_workers.size()), std::memory_order_release);
    RTG_LOGI("jobs", "%u workers on %u logical cores", static_cast<unsigned>(g_workers.size()), std::thread::hardware_concurrency());
}

void stop() {
    std::vector<HANDLE> workers;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        g_stopping = true;
        workers.swap(g_workers);
        g_workerCount.store(0, std::memory_order_release);
    }
    g_wake.notify_all();
    for (HANDLE t : workers) {
        WaitForSingleObject(t, INFINITE);
        CloseHandle(t);
    }
    // Jobs still queued run here so no counter is left waiting for ever.
    for (;;) {
        Job job;
        {
            std::lock_guard<std::mutex> guard(g_lock);
            if (!popLocked(job, kPriorities - 1)) break;
        }
        execute(job);
    }
}

unsigned workerCount() { return g_workerCount.load(std::memory_order_acquire); }

void run(std::function<void()> fn, Counter* counter, Priority p) {
    Job job{std::move(fn), counter};
    if (counter) counter->pending.fetch_add(1, std::memory_order_acq_rel);
    {
        std::unique_lock<std::mutex> lock(g_lock);
        if (!g_workers.empty()) {
            g_queue[static_cast<int>(p)].push_back(std::move(job));
            lock.unlock();
            g_wake.notify_one();
            return;
        }
    }
    execute(job);   // not started (or stopped): the caller does the work so nothing is lost
}

void parallelFor(uint32_t count, uint32_t minChunk, const std::function<void(uint32_t, uint32_t)>& fn) {
    if (count == 0) return;
    if (minChunk == 0) minChunk = 1;
    const unsigned workers = workerCount();
    // About four chunks per thread evens out chunks that take different times.
    uint32_t chunk = count / ((workers + 1) * 4);
    if (chunk < minChunk) chunk = minChunk;
    if (workers == 0 || chunk >= count) {
        fn(0, count);
        return;
    }
    std::atomic<uint32_t> next{0};
    auto drain = [&next, &fn, count, chunk] {
        for (;;) {
            uint32_t begin = next.fetch_add(chunk, std::memory_order_relaxed);
            if (begin >= count) return;
            uint32_t end = count - begin < chunk ? count : begin + chunk;
            fn(begin, end);
        }
    };
    const uint32_t chunks = (count + chunk - 1) / chunk;
    const uint32_t helpers = chunks - 1 < workers ? chunks - 1 : workers;
    Counter counter;   // on the stack: wait() below returns only after every helper has finished
    for (uint32_t i = 0; i < helpers; ++i) run(drain, &counter, Priority::High);
    drain();
    wait(&counter);
}

Counter* newCounter() { return new Counter(); }

void wait(Counter* c) {
    if (!c) return;
    while (c->pending.load(std::memory_order_acquire) != 0) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(g_lock);
            // Help with High and Normal work only: a Background job could hold the waiter for seconds.
            if (!popLocked(job, static_cast<int>(Priority::Normal))) {
                g_finished.wait_for(lock, std::chrono::milliseconds(1),
                                    [c] { return c->pending.load(std::memory_order_acquire) == 0; });
                continue;
            }
        }
        execute(job);
    }
}

void freeCounter(Counter* c) { delete c; }

}  // namespace rtg::jobs
