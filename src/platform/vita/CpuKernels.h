#ifndef FUT_CPU_KERNELS_H
#define FUT_CPU_KERNELS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* All offsets are checked by the caller's FVF validation. -1 = absent. */
void fut_pack_xyz(const uint8_t* src, unsigned stride, unsigned begin, unsigned end,
    int normal, int color, int uv0, unsigned uv0bytes, int uv1, unsigned uv1bytes,
    float* xyz, float* normals, float* rgba, float* st0, float* st1, const float* lut);
void fut_skin_weight(const float* p, const float* n, const float* scaled, const float* rotation,
    const float* translation, float weight, float* dst, float* normaldst);
#ifdef __cplusplus
}
#endif
#endif
