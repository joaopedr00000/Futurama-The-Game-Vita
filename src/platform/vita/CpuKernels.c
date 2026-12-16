#include "platform/vita/CpuKernels.h"
#include <string.h>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif
void fut_pack_xyz(const uint8_t* src,unsigned stride,unsigned begin,unsigned end,
    int normal,int color,int uv0,unsigned uv0bytes,int uv1,unsigned uv1bytes,
    float* xyz,float* normals,float* rgba,float* st0,float* st1,const float* lut){
    for(unsigned i=begin;i<end;++i){
        const uint8_t* p=src+(size_t)i*stride;
        memcpy(xyz+3*i,p,12);
        if(normal>=0)memcpy(normals+3*i,p+normal,12);
        float* d=rgba+4*i;
        if(color>=0){uint32_t a;memcpy(&a,p+color,4);d[0]=lut[(a>>16)&255];d[1]=lut[(a>>8)&255];d[2]=lut[a&255];d[3]=lut[a>>24];}
        else {d[0]=1;d[1]=1;d[2]=1;d[3]=1;}
        if(uv0>=0){float* u=st0+2*i;u[1]=0;memcpy(u,p+uv0,uv0bytes);}
        if(uv1>=0){float* u=st1+2*i;u[1]=0;memcpy(u,p+uv1,uv1bytes);}
    }
}
/* Rendering only. Single precision instead of emulated x87 accumulation.
 * Read/write exactly three floats; no fourth-component overread. */
void fut_skin_weight(const float* p,const float* n,const float* s,const float* r,
    const float* t,float w,float* dst,float* nd){
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const float a[4]={s[0],s[3],s[6],0}, b[4]={s[1],s[4],s[7],0}, c[4]={s[2],s[5],s[8],0};
    const float tr[4]={t[0],t[1],t[2],0}, old[4]={dst[0],dst[1],dst[2],0};
    float32x4_t x=vmulq_n_f32(vld1q_f32(a),p[0]);
    x=vaddq_f32(x,vmulq_n_f32(vld1q_f32(b),p[1]));
    x=vaddq_f32(x,vmulq_n_f32(vld1q_f32(c),p[2]));
    x=vaddq_f32(x,vld1q_f32(tr));
    x=vaddq_f32(vld1q_f32(old),vmulq_n_f32(x,w));
    dst[0]=vgetq_lane_f32(x,0);dst[1]=vgetq_lane_f32(x,1);dst[2]=vgetq_lane_f32(x,2);
    if(n&&nd){
        const float aa[4]={r[0],r[3],r[6],0},bb[4]={r[1],r[4],r[7],0},cc[4]={r[2],r[5],r[8],0},oo[4]={nd[0],nd[1],nd[2],0};
        float32x4_t y=vaddq_f32(vmulq_n_f32(vld1q_f32(bb),n[1]),vmulq_n_f32(vld1q_f32(cc),n[2]));
        y=vaddq_f32(y,vmulq_n_f32(vld1q_f32(aa),n[0]));
        y=vaddq_f32(vld1q_f32(oo),vmulq_n_f32(y,w));
        nd[0]=vgetq_lane_f32(y,0);nd[1]=vgetq_lane_f32(y,1);nd[2]=vgetq_lane_f32(y,2);
    }
#else
    for(int i=0;i<3;++i){dst[i]+=(((s[i*3]*p[0]+s[i*3+1]*p[1])+s[i*3+2]*p[2])+t[i])*w;
        if(n&&nd)nd[i]+=((r[i*3+1]*n[1]+r[i*3+2]*n[2])+r[i*3]*n[0])*w;}
#endif
}

/* A whole bone per dispatch. NEON matrix columns are loaded once; original
 * bone/weight order is preserved, no extra allocation or shared writes. */
void fut_skin_bone_range(const void* vertices,const void* normals,unsigned count,const void* weights,unsigned nweights,
    unsigned weight_stride,unsigned weight_offset,const float* s,const float* r,const float* t,
    uint8_t* pos,uint8_t* nrm,unsigned stride,unsigned begin,unsigned end){
    const uint8_t* wp=(const uint8_t*)weights;
    const uint8_t* pp=(const uint8_t*)vertices;
    const uint8_t* np=(const uint8_t*)normals;
    const int with_normals=np&&nrm;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const float aa[4]={s[0],s[3],s[6],0},bb[4]={s[1],s[4],s[7],0},cc[4]={s[2],s[5],s[8],0},tt[4]={t[0],t[1],t[2],0};
    const float ra[4]={r[0],r[3],r[6],0},rb[4]={r[1],r[4],r[7],0},rc[4]={r[2],r[5],r[8],0};
    const float32x4_t a=vld1q_f32(aa),b=vld1q_f32(bb),c=vld1q_f32(cc),tr=vld1q_f32(tt);
    const float32x4_t na=vld1q_f32(ra),nb=vld1q_f32(rb),nc=vld1q_f32(rc);
#endif
    for(unsigned i=0;i<nweights;++i,wp+=weight_stride){
        uint16_t index;float weight;memcpy(&index,wp,2);if(index>=count||index<begin||index>=end)continue;
        memcpy(&weight,wp+weight_offset,4);
        float p[3]={0},n[3]={0};
        if(pp)memcpy(p,pp+(size_t)index*12,12);
        if(with_normals)memcpy(n,np+(size_t)index*12,12);
        float* dst=(float*)(pos+(size_t)index*stride);
        float* nd=with_normals?(float*)(nrm+(size_t)index*stride):0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        float32x4_t x=vaddq_f32(vmulq_n_f32(a,p[0]),vmulq_n_f32(b,p[1]));
        x=vaddq_f32(vaddq_f32(x,vmulq_n_f32(c,p[2])),tr);
        x=vmulq_n_f32(x,weight);
        dst[0]+=vgetq_lane_f32(x,0);dst[1]+=vgetq_lane_f32(x,1);dst[2]+=vgetq_lane_f32(x,2);
        if(with_normals){
            float32x4_t y=vaddq_f32(vmulq_n_f32(nb,n[1]),vmulq_n_f32(nc,n[2]));
            y=vmulq_n_f32(vaddq_f32(y,vmulq_n_f32(na,n[0])),weight);
            nd[0]+=vgetq_lane_f32(y,0);nd[1]+=vgetq_lane_f32(y,1);nd[2]+=vgetq_lane_f32(y,2);
        }
#else
        fut_skin_weight(p,with_normals?n:0,s,r,t,weight,dst,nd);
#endif
    }
}

void fut_skin_bone(const void* vertices,const void* normals,unsigned count,const void* weights,unsigned nweights,
    unsigned weight_stride,unsigned weight_offset,const float* s,const float* r,const float* t,
    uint8_t* pos,uint8_t* nrm,unsigned stride){
    fut_skin_bone_range(vertices,normals,count,weights,nweights,weight_stride,weight_offset,s,r,t,pos,nrm,stride,0,count);
}

void fut_index_bounds(const uint16_t* p,unsigned n,uint16_t* lo,uint16_t* hi){
    uint16_t a=65535,b=0;unsigned i=0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    if(n>=32){
        uint16x8_t mn=vdupq_n_u16(65535),mx=vdupq_n_u16(0);
        for(;i+8<=n;i+=8){uint16x8_t x=vld1q_u16(p+i);mn=vminq_u16(mn,x);mx=vmaxq_u16(mx,x);}
        uint16x4_t x=vmin_u16(vget_low_u16(mn),vget_high_u16(mn));
        uint16x4_t y=vmax_u16(vget_low_u16(mx),vget_high_u16(mx));
        x=vpmin_u16(x,x);x=vpmin_u16(x,x);
        y=vpmax_u16(y,y);y=vpmax_u16(y,y);
        a=vget_lane_u16(x,0);b=vget_lane_u16(y,0);
    }
#endif
    for(;i<n;++i){uint16_t x=p[i];if(x<a)a=x;if(x>b)b=x;}
    *lo=a;*hi=b;
}
