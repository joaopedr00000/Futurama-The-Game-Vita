#include "platform/vita/CpuKernels.h"
#include <string.h>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif
// Render-only world coordinates for the outline edge classifier. Process four
// consecutive XYZ triples together, including unaligned starts and short tails.
void fut_outline_world(const void* input,void* output,unsigned count,
                       const float m[3][3],const float translation[3]){
    unsigned i=0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    for(;count-i>=4;i+=4){
        const float32x4x3_t p=vld3q_f32((const float*)input+3*i);
        float32x4x3_t out;
        for(unsigned r=0;r<3;++r){
            float32x4_t x=vmulq_n_f32(p.val[0],m[r][0]);
            x=vmlaq_n_f32(x,p.val[1],m[r][1]);
            x=vmlaq_n_f32(x,p.val[2],m[r][2]);
            out.val[r]=vaddq_f32(x,vdupq_n_f32(translation[r]));
        }
        vst3q_f32((float*)output+3*i,out);
    }
#endif
    for(;i<count;++i){
        float p[3],out[3];
        memcpy(p,(const uint8_t*)input+12*i,12);
        for(unsigned r=0;r<3;++r)
            out[r]=p[0]*m[r][0]+p[1]*m[r][1]+p[2]*m[r][2]+translation[r];
        memcpy((uint8_t*)output+12*i,out,12);
    }
}
static inline void pack_uv(float* dst,const uint8_t* p,unsigned bytes){
    if(bytes==8){
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        vst1_u8((uint8_t*)dst,vld1_u8(p));
#else
        memcpy(dst,p,8);
#endif
    }else{dst[1]=0;memcpy(dst,p,4);}
}
void fut_pack_xyz(const uint8_t* src,unsigned stride,unsigned begin,unsigned end,
    int normal,int color,int uv0,unsigned uv0bytes,int uv1,unsigned uv1bytes,
    float* xyz,float* normals,float* rgba,float* st0,float* st1,const float* lut){
    /* Uniform materials: no normal or colour loads, one layout check per
       draw. Copy only the active range of a worker's interleaved stream. */
    if(!rgba&&normal<0&&uv1<0&&(uv0<0||uv0bytes==8)){
        if(begin>=end)return;
        if(uv0<0&&stride==12){
            memcpy(xyz+3*begin,src+(size_t)begin*stride,(size_t)(end-begin)*12);
        }else if(uv0<0){
            for(unsigned i=begin;i<end;++i)memcpy(xyz+3*i,src+(size_t)i*stride,12);
        }else{
            for(unsigned i=begin;i<end;++i){
                const uint8_t* p=src+(size_t)i*stride;
                memcpy(xyz+3*i,p,12);
                pack_uv(st0+2*i,p+uv0,8);
            }
        }
        return;
    }
    for(unsigned i=begin;i<end;++i){
        const uint8_t* p=src+(size_t)i*stride;
        memcpy(xyz+3*i,p,12);
        if(normal>=0)memcpy(normals+3*i,p+normal,12);
        if(rgba){
            float* d=rgba+4*i;
            if(color>=0){uint32_t a;memcpy(&a,p+color,4);d[0]=lut[(a>>16)&255];d[1]=lut[(a>>8)&255];d[2]=lut[a&255];d[3]=lut[a>>24];}
            else {d[0]=1;d[1]=1;d[2]=1;d[3]=1;}
        }
        if(uv0>=0)pack_uv(st0+2*i,p+uv0,uv0bytes);
        if(uv1>=0)pack_uv(st1+2*i,p+uv1,uv1bytes);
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
void fut_rebase_indices(uint16_t* dst,const uint16_t* src,unsigned n,uint16_t base){
    unsigned i=0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const uint16x8_t shift=vdupq_n_u16(base);
    for(;n-i>=8;i+=8)vst1q_u16(dst+i,vsubq_u16(vld1q_u16(src+i),shift));
#endif
    for(;i<n;++i)dst[i]=(uint16_t)(src[i]-base);
}

void fut_mix_bin(int32_t* dst,const int64_t* src,unsigned n,unsigned headroom){
    unsigned i=0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const int64x2_t shift=vdupq_n_s64(-(int64_t)headroom);
    const int32x4_t lo=vdupq_n_s32(-8388608),hi=vdupq_n_s32(8388607);
    for(;n-i>=4;i+=4){
        int32x2_t a=vqmovn_s64(vshlq_s64(vld1q_s64(src+i),shift));
        int32x2_t b=vqmovn_s64(vshlq_s64(vld1q_s64(src+i+2),shift));
        vst1q_s32(dst+i,vminq_s32(hi,vmaxq_s32(lo,vcombine_s32(a,b))));
    }
#endif
    for(;i<n;++i){
        int64_t x=src[i]>>headroom;
        dst[i]=x < -8388608 ? -8388608 : x > 8388607 ? 8388607 : (int32_t)x;
    }
}

// flags: vertex emission, ambient and diffuse alpha respectively.
void fut_ambient(float* colors,unsigned begin,unsigned end,const float* emission,
                 const float* material,const float* light,float alpha,unsigned flags){
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const float32x4_t e=vld1q_f32(emission),a=vld1q_f32(material),l=vld1q_f32(light);
    const float32x4_t zero=vdupq_n_f32(0),one=vdupq_n_f32(1);
    if(!flags){
        float32x4_t c=vminq_f32(one,vmaxq_f32(zero,vaddq_f32(e,vmulq_f32(l,a))));
        c=vsetq_lane_f32(alpha,c,3);
        for(unsigned i=begin;i<end;++i)vst1q_f32(colors+4*i,c);
        return;
    }
    for(unsigned i=begin;i<end;++i){
        float32x4_t v=vld1q_f32(colors+4*i);
        float32x4_t c=vaddq_f32(flags&1?v:e,vmulq_f32(l,flags&2?v:a));
        c=vminq_f32(one,vmaxq_f32(zero,c));
        vst1q_f32(colors+4*i,flags&4?vsetq_lane_f32(vgetq_lane_f32(v,3),c,3):vsetq_lane_f32(alpha,c,3));
    }
#else
    for(unsigned i=begin;i<end;++i){
        float* v=colors+4*i;
        for(unsigned j=0;j<3;++j){
            float x=(flags&1?v[j]:emission[j])+light[j]*(flags&2?v[j]:material[j]);
            v[j]=x<0?0:x>1?1:x;
        }
        if(!(flags&4))v[3]=alpha;
    }
#endif
}

// Preserve D3D row-vector evaluation order. No input mesh UVs are required.
void fut_project_uv(const float* xyz,float* uv,unsigned begin,unsigned end,
                    const float world[4][4],const float view[4][4],const float tex[4][4],int flip){
    unsigned i=begin;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    // Keep matrix rows in registers. Each vector computes all four
    // components of a row-vector transform without gathering columns.
    const float32x4_t w0=vld1q_f32(world[0]),w1=vld1q_f32(world[1]),w2=vld1q_f32(world[2]),w3=vld1q_f32(world[3]);
    const float32x4_t v0=vld1q_f32(view[0]),v1=vld1q_f32(view[1]),v2=vld1q_f32(view[2]),v3=vld1q_f32(view[3]);
    const float32x2_t t0=vld1_f32(tex[0]),t1=vld1_f32(tex[1]),t2=vld1_f32(tex[2]),t3=vld1_f32(tex[3]);
    for(;i<end;++i){
        const float* p=xyz+3*i;
        float32x4_t w=vmulq_n_f32(w0,p[0]);
        w=vmlaq_n_f32(w,w1,p[1]);
        w=vaddq_f32(vmlaq_n_f32(w,w2,p[2]),w3);
        float32x4_t v=vmulq_lane_f32(v0,vget_low_f32(w),0);
        v=vmlaq_lane_f32(v,v1,vget_low_f32(w),1);
        v=vaddq_f32(vmlaq_lane_f32(v,v2,vget_high_f32(w),0),v3);
        float32x2_t t=vmul_lane_f32(t0,vget_low_f32(v),0);
        t=vmla_lane_f32(t,t1,vget_low_f32(v),1);
        t=vadd_f32(vmla_lane_f32(t,t2,vget_high_f32(v),0),t3);
        if(flip)t=vset_lane_f32(1-vget_lane_f32(t,1),t,1);
        vst1_f32(uv+2*i,t);
    }
#else
    const float (*mat[3])[4]={world,view,tex};
    for(;i<end;++i){
        float v[3]={xyz[3*i],xyz[3*i+1],xyz[3*i+2]};
        for(unsigned k=0;k<3;++k){
            const float (*m)[4]=mat[k];
            float x=v[0],y=v[1],z=v[2];
            for(unsigned c=0;c<(k==2?2u:3u);++c)
                v[c]=x*m[0][c]+y*m[1][c]+z*m[2][c]+m[3][c];
        }
        uv[2*i]=v[0];uv[2*i+1]=flip?1-v[1]:v[1];
    }
#endif
}
