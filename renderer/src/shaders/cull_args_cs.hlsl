// Turns a list length into Dispatch arguments so the next culling stage runs over exactly that list.
// Root constants: c0 counter slot, c1 its limit, c2 which entry of the dispatch-argument buffer.
#include "common.hlsli"

[numthreads(1, 1, 1)]
void main() {
    RWStructuredBuffer<uint> counters = ResourceDescriptorHeap[gFrame.countersUav];
    RWStructuredBuffer<uint3> dispatchArgs = ResourceDescriptorHeap[gFrame.dispatchArgsUav];
    const uint count = min(counters[gRoot.c0], gRoot.c1);
    dispatchArgs[gRoot.c2] = uint3((count + 63) / 64, 1, 1);
}
