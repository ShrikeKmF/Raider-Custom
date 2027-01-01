// Vertex shader for everything the renderer draws. Vertices are read straight from Arma's own
// vertex data (as captured) using the layout shader_table.json gave for the mesh.
// Root constants: c0 draw slot (written per draw by ExecuteIndirect), c1 draw-record buffer.
#define RTG_VERTEX
#include "common.hlsli"

VsOut main(uint vertexId : SV_VertexID) {
    return worldVertex(vertexId);
}
