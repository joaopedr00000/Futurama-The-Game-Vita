#pragma once
// Raw movie GL calls invalidate the D3D backend's cache. EndScene drains
// indexed world draws before the engine can hand control to a movie.
namespace fut::vita_render {
inline unsigned externalEpoch=0;
inline void ExternalGL(){++externalEpoch;}
}
