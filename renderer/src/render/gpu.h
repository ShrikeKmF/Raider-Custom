// D3D12 plumbing for the renderer: memory (D3D12MA), the bindless descriptor heap, per-frame upload
// memory, growing tables, and delayed release. Used only by render/.
#pragma once
#include "render/gpu_types.h"

#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <D3D12MemAlloc.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <vector>

namespace rtg::render {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kFrameCount = 3;                       // frame resources in flight
constexpr uint32_t kDescriptorCount = 1u << 17;           // bindless heap size
constexpr uint64_t kUploadRingBytes = 24ull << 20;        // per frame resource

// States tables and pools rest in between uploads.
constexpr D3D12_RESOURCE_STATES kReadState =
    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

struct Buffer {
    ComPtr<D3D12MA::Allocation> alloc;
    uint64_t size = 0;
    ID3D12Resource* res() const { return alloc ? alloc->GetResource() : nullptr; }
    D3D12_GPU_VIRTUAL_ADDRESS va() const { return alloc->GetResource()->GetGPUVirtualAddress(); }
};

struct UploadSlice {
    uint8_t* cpu = nullptr;
    ID3D12Resource* res = nullptr;
    uint64_t offset = 0;
};

D3D12_RESOURCE_BARRIER transitionBarrier(ID3D12Resource* r, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after,
                                         uint32_t subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES);

class Gpu {
public:
    bool init(ID3D12Device* device);
    void shutdown();

    ID3D12Device* device = nullptr;
    ComPtr<D3D12MA::Allocator> allocator;
    ComPtr<ID3D12DescriptorHeap> resourceHeap;   // CBV/SRV/UAV, indexed directly by the shaders

    // --- resources ---
    bool createBuffer(uint64_t size, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, D3D12_HEAP_TYPE heap,
                      const wchar_t* name, Buffer& out);
    bool createTexture(const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
                       const wchar_t* name, ComPtr<D3D12MA::Allocation>& out);

    // --- descriptors (thread safe) ---
    uint32_t allocSlot();
    void freeSlot(uint32_t slot);                // reusable once frames in flight have finished
    D3D12_CPU_DESCRIPTOR_HANDLE slotCpu(uint32_t slot) const;
    void structuredSrv(uint32_t slot, ID3D12Resource* r, uint64_t firstElement, uint32_t count, uint32_t stride);
    void rawSrv(uint32_t slot, ID3D12Resource* r, uint64_t firstByte, uint64_t bytes);
    void structuredUav(uint32_t slot, ID3D12Resource* r, uint32_t count, uint32_t stride);

    // --- delayed release: objects the GPU may still use are kept until their frame has finished ---
    void retire(ComPtr<IUnknown> object);
    void setFrameSerial(uint64_t serial) { serial_.store(serial); }
    uint64_t frameSerial() const { return serial_.load(); }
    void collect(uint64_t completedSerial);

private:
    uint32_t descriptorSize_ = 0;
    std::mutex mutex_;
    std::vector<uint32_t> freeSlots_;
    uint32_t nextSlot_ = 0;
    std::atomic<uint64_t> serial_{0};
    std::deque<std::pair<uint64_t, ComPtr<IUnknown>>> retired_;
    std::deque<std::pair<uint64_t, uint32_t>> retiredSlots_;
};

// Upload memory for one frame. alloc() is lock-free and may be called from jobs; what does not fit
// gets its own buffer, released with the frame.
class UploadRing {
public:
    bool init(Gpu& gpu, uint64_t bytes);
    void shutdown();
    void reset();                                   // when the frame resource is reused
    UploadSlice alloc(uint64_t bytes, uint64_t align = 16);
    uint64_t used() const { return offset_.load(); }

private:
    Gpu* gpu_ = nullptr;
    Buffer buffer_;
    uint8_t* mapped_ = nullptr;
    std::atomic<uint64_t> offset_{0};
    std::mutex overflowMutex_;
    std::vector<Buffer> overflow_;
};

// A buffer that only grows, written through copies from upload memory. Used for the scene tables,
// the static instances and the index pool. Growing copies the old contents on the GPU.
class Table {
public:
    bool init(Gpu& gpu, uint32_t stride, uint64_t initialBytes, bool raw, const wchar_t* name,
              D3D12_RESOURCE_STATES restState = kReadState);
    void shutdown();
    // Gives the buffer up while lists that read it may still be running.
    void retire();

    uint64_t bytes() const { return used_; }
    uint32_t count() const { return static_cast<uint32_t>(used_ / stride_); }
    uint32_t srv() const { return srv_; }
    ID3D12Resource* res() const { return buffer_.res(); }
    D3D12_GPU_VIRTUAL_ADDRESS va() const { return buffer_.va(); }

    // Reserves space at the end and returns its byte offset. Contents arrive with write().
    uint64_t append(uint64_t bytes);
    // Queues a copy into [offset, offset + bytes). The source must stay valid until flush() has
    // been executed (upload ring slices and retired buffers do).
    void write(uint64_t offset, ID3D12Resource* src, uint64_t srcOffset, uint64_t bytes);
    // Copies data through the ring and queues the write.
    void writeData(UploadRing& ring, uint64_t offset, const void* data, uint64_t bytes);
    bool dirty() const { return !pending_.empty() || capacity_ < used_; }
    // Render thread, on the frame's first list: grows if needed and performs the queued copies.
    bool flush(ID3D12GraphicsCommandList* cmd);

private:
    struct Pending { uint64_t offset; ID3D12Resource* src; uint64_t srcOffset, bytes; };
    void makeView();
    Gpu* gpu_ = nullptr;
    Buffer buffer_;
    uint32_t stride_ = 0;
    bool raw_ = false;
    const wchar_t* name_ = L"";
    D3D12_RESOURCE_STATES rest_ = kReadState;
    uint64_t capacity_ = 0, used_ = 0;
    uint32_t srv_ = kNone;
    std::vector<Pending> pending_;
};

}  // namespace rtg::render
