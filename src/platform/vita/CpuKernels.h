#ifndef FUT_CPU_KERNELS_H
#define FUT_CPU_KERNELS_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void fut_project_uv(const float* xyz,float* uv,unsigned begin,unsigned end,
                    const float world[4][4],const float view[4][4],const float tex[4][4],int flip);
void fut_outline_world(const void* input,void* output,unsigned count,
                       const float m[3][3],const float translation[3]);
void fut_rebase_indices(uint16_t* dst,const uint16_t* src,unsigned n,uint16_t base);
void fut_mix_bin(int32_t* dst,const int64_t* src,unsigned n,unsigned headroom);
void fut_ambient(float* colors,unsigned begin,unsigned end,const float* emission,
                 const float* material,const float* light,float alpha,unsigned flags);
/* Exact bounds, arbitrary count and alignment, no read beyond input. */
void fut_index_bounds(const uint16_t* p,unsigned n,uint16_t* lo,uint16_t* hi);
/* All offsets are checked by the caller's FVF validation. -1 = absent. */
void fut_pack_xyz(const uint8_t* src, unsigned stride, unsigned begin, unsigned end,
    int normal, int color, int uv0, unsigned uv0bytes, int uv1, unsigned uv1bytes,
    float* xyz, float* normals, float* rgba, float* st0, float* st1, const float* lut);
void fut_skin_weight(const float* p, const float* n, const float* scaled, const float* rotation,
    const float* translation, float weight, float* dst, float* normaldst);
void fut_skin_bone_range(const void* vertices,const void* normals,unsigned count,const void* weights,unsigned nweights,
    unsigned weight_stride,unsigned weight_offset,const float* scaled,const float* rotation,const float* translation,
    uint8_t* pos,uint8_t* nrm,unsigned stride,unsigned begin,unsigned end);
void fut_skin_bone(const void* vertices,const void* normals,unsigned count,const void* weights,unsigned nweights,
    unsigned weight_stride,unsigned weight_offset,const float* scaled,const float* rotation,const float* translation,
    uint8_t* pos,uint8_t* nrm,unsigned stride);
#ifdef __cplusplus
}
#endif
#endif
