#pragma once
// Render-thread only: raw movie GL calls invalidate the D3D backend's cache.
// No atomics needed: both paths execute on the engine thread.
namespace fut::vita_render {
inline unsigned externalEpoch=0;
inline void ExternalGL(){++externalEpoch;}
}
