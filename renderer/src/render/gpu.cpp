#include "render/gpu.h"
#include "core/log.h"

#include <dxgi1_6.h>
#include <cstring>

namespace rtg::render {

D3D12_RESOURCE_BARRIER transitionBarrier(ID3D12Resource* r, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after,
                                         uint32_t subresource) {
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.Subresource = subresource;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    return b;
}

bool Gpu::init(ID3D12Device* dev) {
    device = dev;
    // D3D12MA wants the adapter the device was made on.
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) ||
        FAILED(factory->EnumAdapterByLuid(dev->GetAdapterLuid(), IID_PPV_ARGS(&adapter)))) {
        RTG_LOGE("render", "adapter of the D3D12 device not found");
        return false;
    }
    D3D12MA::ALLOCATOR_DESC ad = {};
    ad.pDevice = dev;
    ad.pAdapter = adapter.Get();
    if (FAILED(D3D12MA::CreateAllocator(&ad, &allocator))) {
        RTG_LOGE("render", "memory allocator could not be created");
        return false;
    }
    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = kDescriptorCount;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&resourceHeap)))) {
        RTG_LOGE("render", "descriptor heap could not be created");
        return false;
    }
    descriptorSize_ = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return true;
}

void Gpu::shutdown() {
    retired_.clear();
    retiredSlots_.clear();
    resourceHeap.Reset();
    allocator.Reset();
    device = nullptr;
}

bool Gpu::createBuffer(uint64_t size, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, D3D12_HEAP_TYPE heap,
                       const wchar_t* name, Buffer& out) {
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = size;
    d.Height = 1;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = flags;
    D3D12MA::ALLOCATION_DESC ad = {};
    ad.HeapType = heap;
    out = Buffer();
    if (FAILED(allocator->CreateResource(&ad, &d, state, nullptr, &out.alloc, IID_NULL, nullptr))) {
        RTG_LOGE("render", "buffer of %llu bytes could not be created", static_cast<unsigned long long>(size));
        return false;
    }
    out.size = size;
    out.res()->SetName(name);
    return true;
}

bool Gpu::createTexture(const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
                        const wchar_t* name, ComPtr<D3D12MA::Allocation>& out) {
    D3D12MA::ALLOCATION_DESC ad = {};
    ad.HeapType = D3D12_HEAP_TYPE_DEFAULT;
    out.Reset();
    if (FAILED(allocator->CreateResource(&ad, &desc, state, clear, &out, IID_NULL, nullptr))) {
        RTG_LOGE("render", "texture %ux%u could not be created", static_cast<unsigned>(desc.Width), desc.Height);
        return false;
    }
    out->GetResource()->SetName(name);
    return true;
}

uint32_t Gpu::allocSlot() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!freeSlots_.empty()) {
        const uint32_t s = freeSlots_.back();
        freeSlots_.pop_back();
        return s;
    }
    if (nextSlot_ >= kDescriptorCount) {
        RTG_LOGE("render", "descriptor heap is full");
        return kNone;
    }
    return nextSlot_++;
}

void Gpu::freeSlot(uint32_t slot) {
    if (slot == kNone) return;
    std::lock_guard<std::mutex> lock(mutex_);
    retiredSlots_.emplace_back(serial_.load(), slot);
}

D3D12_CPU_DESCRIPTOR_HANDLE Gpu::slotCpu(uint32_t slot) const {
    D3D12_CPU_DESCRIPTOR_HANDLE h = resourceHeap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(slot) * descriptorSize_;
    return h;
}

void Gpu::structuredSrv(uint32_t slot, ID3D12Resource* r, uint64_t firstElement, uint32_t count, uint32_t stride) {
    if (slot == kNone) return;
    D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
    d.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    d.Buffer.FirstElement = firstElement;
    d.Buffer.NumElements = count;
    d.Buffer.StructureByteStride = stride;
    device->CreateShaderResourceView(r, &d, slotCpu(slot));
}

void Gpu::rawSrv(uint32_t slot, ID3D12Resource* r, uint64_t firstByte, uint64_t bytes) {
    if (slot == kNone) return;
    D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
    d.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    d.Format = DXGI_FORMAT_R32_TYPELESS;
    d.Buffer.FirstElement = firstByte / 4;
    d.Buffer.NumElements = static_cast<UINT>(bytes / 4);
    d.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
    device->CreateShaderResourceView(r, &d, slotCpu(slot));
}

void Gpu::structuredUav(uint32_t slot, ID3D12Resource* r, uint32_t count, uint32_t stride) {
    if (slot == kNone) return;
    D3D12_UNORDERED_ACCESS_VIEW_DESC d = {};
    d.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    d.Buffer.NumElements = count;
    d.Buffer.StructureByteStride = stride;
    device->CreateUnorderedAccessView(r, nullptr, &d, slotCpu(slot));
}

void Gpu::retire(ComPtr<IUnknown> object) {
    if (!object) return;
    std::lock_guard<std::mutex> lock(mutex_);
    retired_.emplace_back(serial_.load(), std::move(object));
}

void Gpu::collect(uint64_t completedSerial) {
    std::lock_guard<std::mutex> lock(mutex_);
    while (!retired_.empty() && retired_.front().first <= completedSerial) retired_.pop_front();
    while (!retiredSlots_.empty() && retiredSlots_.front().first <= completedSerial) {
        freeSlots_.push_back(retiredSlots_.front().second);
        retiredSlots_.pop_front();
    }
}

// ---- UploadRing ----

bool UploadRing::init(Gpu& gpu, uint64_t bytes) {
    gpu_ = &gpu;
    if (!gpu.createBuffer(bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_HEAP_TYPE_UPLOAD,
                          L"rtg upload ring", buffer_)) return false;
    void* p = nullptr;
    const D3D12_RANGE none = {0, 0};
    if (FAILED(buffer_.res()->Map(0, &none, &p))) return false;
    mapped_ = static_cast<uint8_t*>(p);
    return true;
}

void UploadRing::shutdown() {
    reset();
    buffer_ = Buffer();
    mapped_ = nullptr;
}

void UploadRing::reset() {
    offset_.store(0);
    std::lock_guard<std::mutex> lock(overflowMutex_);
    overflow_.clear();
}

UploadSlice UploadRing::alloc(uint64_t bytes, uint64_t align) {
    UploadSlice s;
    if (bytes == 0) bytes = align;
    // Reserve with a compare-and-swap so a failed large request does not waste the ring.
    uint64_t start = 0, old = offset_.load();
    for (;;) {
        start = (old + align - 1) / align * align;
        if (start + bytes > buffer_.size) break;
        if (offset_.compare_exchange_weak(old, start + bytes)) {
            s.cpu = mapped_ + start;
            s.res = buffer_.res();
            s.offset = start;
            return s;
        }
    }
    Buffer extra;
    if (!gpu_->createBuffer(bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_HEAP_TYPE_UPLOAD,
                            L"rtg upload overflow", extra)) return s;
    void* p = nullptr;
    const D3D12_RANGE none = {0, 0};
    if (FAILED(extra.res()->Map(0, &none, &p))) return s;
    s.cpu = static_cast<uint8_t*>(p);
    s.res = extra.res();
    s.offset = 0;
    std::lock_guard<std::mutex> lock(overflowMutex_);
    overflow_.push_back(std::move(extra));
    return s;
}

// ---- Table ----

bool Table::init(Gpu& gpu, uint32_t stride, uint64_t initialBytes, bool raw, const wchar_t* name, D3D12_RESOURCE_STATES restState) {
    gpu_ = &gpu;
    stride_ = stride;
    raw_ = raw;
    name_ = name;
    rest_ = restState;
    capacity_ = initialBytes;
    if (!gpu.createBuffer(capacity_, D3D12_RESOURCE_FLAG_NONE, rest_, D3D12_HEAP_TYPE_DEFAULT, name, buffer_)) return false;
    makeView();
    return srv_ != kNone;
}

void Table::shutdown() {
    buffer_ = Buffer();
    pending_.clear();
}

void Table::retire() {
    if (buffer_.alloc) gpu_->retire(buffer_.alloc);
    gpu_->freeSlot(srv_);
    srv_ = kNone;
    buffer_ = Buffer();
    pending_.clear();
}

void Table::makeView() {
    // A new slot each time: lists already submitted may still read the old view.
    if (srv_ != kNone) gpu_->freeSlot(srv_);
    srv_ = gpu_->allocSlot();
    if (raw_) gpu_->rawSrv(srv_, buffer_.res(), 0, capacity_);
    else gpu_->structuredSrv(srv_, buffer_.res(), 0, static_cast<uint32_t>(capacity_ / stride_), stride_);
}

uint64_t Table::append(uint64_t bytes) {
    const uint64_t at = used_;
    used_ += bytes;
    return at;
}

void Table::write(uint64_t offset, ID3D12Resource* src, uint64_t srcOffset, uint64_t bytes) {
    if (bytes) pending_.push_back({offset, src, srcOffset, bytes});
}

void Table::writeData(UploadRing& ring, uint64_t offset, const void* data, uint64_t bytes) {
    if (!bytes) return;
    const UploadSlice s = ring.alloc(bytes);
    if (!s.cpu) return;
    std::memcpy(s.cpu, data, bytes);
    write(offset, s.res, s.offset, bytes);
}

bool Table::flush(ID3D12GraphicsCommandList* cmd) {
    if (!dirty()) return true;
    D3D12_RESOURCE_BARRIER b;
    if (capacity_ < used_) {
        uint64_t grown = capacity_;
        while (grown < used_) grown *= 2;
        Buffer bigger;
        if (!gpu_->createBuffer(grown, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_HEAP_TYPE_DEFAULT, name_, bigger)) {
            pending_.clear();
            return false;
        }
        b = transitionBarrier(buffer_.res(), rest_, D3D12_RESOURCE_STATE_COPY_SOURCE);
        cmd->ResourceBarrier(1, &b);
        cmd->CopyBufferRegion(bigger.res(), 0, buffer_.res(), 0, capacity_);
        gpu_->retire(buffer_.alloc);
        buffer_ = std::move(bigger);
        capacity_ = grown;
        makeView();
    } else {
        b = transitionBarrier(buffer_.res(), rest_, D3D12_RESOURCE_STATE_COPY_DEST);
        cmd->ResourceBarrier(1, &b);
    }
    for (const Pending& p : pending_) cmd->CopyBufferRegion(buffer_.res(), p.offset, p.src, p.srcOffset, p.bytes);
    pending_.clear();
    b = transitionBarrier(buffer_.res(), D3D12_RESOURCE_STATE_COPY_DEST, rest_);
    cmd->ResourceBarrier(1, &b);
    return true;
}

}  // namespace rtg::render
