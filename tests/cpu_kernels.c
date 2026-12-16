#include "platform/vita/CpuKernels.h"
#include <assert.h>
#include <math.h>
#include <string.h>
#include <stdint.h>
int main(void){
    uint8_t src[64]={0};float p[3]={1,2,3},n[3]={0,1,0},u[2]={.5f,.75f},lut[256];uint32_t col=0x80402010;
    for(int i=0;i<256;++i)lut[i]=(float)i/255.f;
    memcpy(src,p,12);memcpy(src+12,n,12);memcpy(src+24,&col,4);memcpy(src+28,u,8);
    float xyz[3],norm[3],rgba[4],uv[2],unused[2];
    fut_pack_xyz(src,36,0,1,12,24,28,8,-1,0,xyz,norm,rgba,uv,unused,lut);
    assert(memcmp(xyz,p,12)==0&&memcmp(norm,n,12)==0&&memcmp(uv,u,8)==0);
    assert(rgba[0]==lut[64]&&rgba[1]==lut[32]&&rgba[2]==lut[16]&&rgba[3]==lut[128]);
    float mat[9]={1,0,0,0,1,0,0,0,1},tr[3]={2,4,6},out[3]={0},nn[3]={0};
    fut_skin_weight(p,n,mat,mat,tr,.5f,out,nn);
    assert(out[0]==1.5f&&out[1]==3&&out[2]==4.5f&&nn[1]==.5f);
    struct weight {uint16_t index;float value;} weights[2]={{0,.5f},{1,.25f}};
    float points[6]={1,2,3,4,8,12},normals[6]={0,1,0,1,0,0},positions[6]={0},ns[6]={0};
    fut_skin_bone(points,normals,2,weights,2,sizeof(weights[0]),offsetof(struct weight,value),mat,mat,tr,(uint8_t*)positions,(uint8_t*)ns,12);
    assert(positions[0]==1.5f&&positions[1]==3&&positions[2]==4.5f);
    assert(positions[3]==1.5f&&positions[4]==3&&positions[5]==4.5f);
    assert(ns[1]==.5f&&ns[3]==.25f);
    uint16_t indices[1031];uint32_t rng=1234;
    for(unsigned i=0;i<1031;++i){rng=rng*1664525u+1013904223u;indices[i]=(uint16_t)(rng>>16);}
    for(unsigned offset=0;offset<8;++offset)for(unsigned n=1;n<1024;++n){
        uint16_t lo=65535,hi=0,a,b;
        for(unsigned i=0;i<n;++i){uint16_t x=indices[offset+i];if(x<lo)lo=x;if(x>hi)hi=x;}
        fut_index_bounds(indices+offset,n,&a,&b);assert(a==lo&&b==hi);
    }
    indices[17]=65535;indices[29]=0;uint16_t a,b;fut_index_bounds(indices,31,&a,&b);assert(a==0&&b==65535);
    return 0;
}
