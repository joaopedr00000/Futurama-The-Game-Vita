#include "platform/vita/CpuKernels.h"
#include <assert.h>
#include <math.h>
#include <string.h>
#include <stdint.h>
static void skin_range_test(void){
    struct W {uint16_t index;uint16_t pad;float weight;} w[]={{0,0,.5f},{1,0,.5f},{0,0,.25f},{2,0,1.f}};
    float v[9]={1,2,3,4,5,6,7,8,9},m[9]={1,0,0,0,1,0,0,0,1},t[3]={1,2,3},a[9]={0},b[9]={0};
    fut_skin_bone(v,0,3,w,4,sizeof(w[0]),4,m,m,t,(uint8_t*)a,0,12);
    fut_skin_bone_range(v,0,3,w,4,sizeof(w[0]),4,m,m,t,(uint8_t*)b,0,12,0,1);
    fut_skin_bone_range(v,0,3,w,4,sizeof(w[0]),4,m,m,t,(uint8_t*)b,0,12,1,3);
    for(unsigned i=0;i<9;++i)assert(a[i]==b[i]);
    // At the new crossover, three unequal ranges accumulate multiple bones
    // into interleaved positions/normals. Leave UV padding untouched.
    enum { count=128, weights=192 };
    struct W influences[weights];
    float src[count][3],norm[count][3],full[count][8]={0},split[count][8]={0};
    for(unsigned i=0;i<count;++i){
        for(unsigned k=0;k<3;++k){
            src[i][k]=((int)i-40)*(k+1.f);
            norm[i][k]=(i+k)%5*.125f;
        }
        full[i][6]=split[i][6]=123;
        full[i][7]=split[i][7]=-456;
    }
    for(unsigned i=0;i<weights;++i)
        influences[i]=(struct W){(uint16_t)(i*51%count),0,i%2?.25f:.5f};
    for(unsigned bone=0;bone<3;++bone){
        t[0]=(float)bone;
        fut_skin_bone(src,norm,count,influences,weights,sizeof(struct W),4,m,m,t,
                      (uint8_t*)full,(uint8_t*)full+12,sizeof full[0]);
        for(unsigned lane=0;lane<3;++lane)
            fut_skin_bone_range(src,norm,count,influences,weights,sizeof(struct W),4,m,m,t,
                                (uint8_t*)split,(uint8_t*)split+12,sizeof split[0],
                                count*lane/3,count*(lane+1)/3);
    }
    assert(!memcmp(full,split,sizeof full));
    for(unsigned i=0;i<count;++i)assert(split[i][6]==123 && split[i][7]==-456);
}
// Batch kernels
static void projection_test(void){
    float m[3][4][4],p[51],uv[34],ref[34];
    for(unsigned k=0;k<3;++k)for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)
        m[k][r][c]=((int)((r*3+c*2+k)%9)-4)/7.f;
    for(unsigned i=0;i<51;++i)p[i]=((int)i-25)/9.f;
    for(unsigned end=1;end<=17;++end)for(int flip=0;flip<2;++flip){
        for(unsigned i=0;i<34;++i)uv[i]=ref[i]=-77;
        for(unsigned i=1;i<end;++i){
            float v[3]={p[3*i],p[3*i+1],p[3*i+2]};
            for(unsigned k=0;k<3;++k){
                float x=v[0],y=v[1],z=v[2];
                for(unsigned c=0;c<3;++c)
                    v[c]=x*m[k][0][c]+y*m[k][1][c]+z*m[k][2][c]+m[k][3][c];
            }
            ref[2*i]=v[0];ref[2*i+1]=flip?1-v[1]:v[1];
        }
        fut_project_uv(p,uv,1,end,m[0],m[1],m[2],flip);
        assert(!memcmp(uv,ref,sizeof(uv)));
    }
}
static void batch_test(void){
    const float mat[3][3]={{0,-2,0},{2,0,0},{0,0,2}},trans[3]={1,-2,3};
    float verts[33],world[34];
    for(unsigned i=0;i<33;++i)verts[i]=(float)i;
    for(unsigned n=0;n<=11;++n){
        world[n*3]=-99.f;
        fut_outline_world(verts,world,n,mat,trans);
        for(unsigned i=0;i<3*n;i+=3){
            assert(world[i]==1-2*verts[i+1]&&world[i+1]==2*verts[i]-2&&world[i+2]==2*verts[i+2]+3);
        }
        assert(world[3*n]==-99.f);
    }
    uint16_t idx[41],dst[41];
    int64_t src[41];
    int32_t out[41];
    for(unsigned i=0;i<41;++i){
        idx[i]=(uint16_t)(i*1703);
        src[i]=(int64_t)((int)i-20)*1234567;
    }
    src[0]=INT64_MIN;src[1]=INT64_MAX;
    for(unsigned n=0;n<40;++n){
        dst[n]=123;out[n]=456;
        fut_rebase_indices(dst,idx+1,n,37);
        for(unsigned i=0;i<n;++i)assert(dst[i]==(uint16_t)(idx[i+1]-37));
        for(unsigned h=0;h<8;++h){
            fut_mix_bin(out,src,n,h);
            for(unsigned i=0;i<n;++i){
                int64_t x=src[i]>>h;
                assert(out[i]==(x < -8388608 ? -8388608 : x > 8388607 ? 8388607 : x));
            }
        }
        assert(dst[n]==123&&out[n]==456);
    }
    float e[]={-.5f,.25f,.75f,1},a[]={1,.5f,2,1},l[]={.25f,.75f,1,1};
    for(unsigned f=0;f<8;++f){
        float c[40],ref[40];
        for(unsigned i=0;i<40;++i)c[i]=ref[i]=i/40.f;
        for(unsigned i=1;i<9;++i){
            for(unsigned j=0;j<3;++j){
                float* v=ref+4*i+j;
                float x=(f&1?*v:e[j])+l[j]*(f&2?*v:a[j]);
                *v=x<0?0:x>1?1:x;
            }
            if(!(f&4))ref[4*i+3]=.625f;
        }
        fut_ambient(c,1,9,e,a,l,.625f,f);
        assert(!memcmp(c,ref,sizeof(c)));
    }
    float data[]={1,2,3,4,5,6},p[3],c[4],u[2],v[2];
    fut_pack_xyz((uint8_t*)data,24,0,1,-1,-1,12,4,16,8,p,0,c,u,v,0);
    assert(u[0]==4&&u[1]==0&&v[0]==5&&v[1]==6);
    float range[9]={0};
    fut_pack_xyz((uint8_t*)data,12,1,2,-1,-1,-1,0,-1,0,range,0,0,0,0,0);
    assert(!range[2]&&range[3]==4&&range[5]==6&&!range[6]);
    fut_pack_xyz((uint8_t*)data,24,0,1,-1,-1,-1,0,-1,0,range,0,0,0,0,0);
    assert(!memcmp(range,data,sizeof data));
}
int main(void){
    projection_test();
    batch_test();
    skin_range_test();
    uint8_t src[64]={0};float p[3]={1,2,3},n[3]={0,1,0},u[2]={.5f,.75f},lut[256];uint32_t col=0x80402010;
    for(int i=0;i<256;++i)lut[i]=(float)i/255.f;
    memcpy(src,p,12);memcpy(src+12,n,12);memcpy(src+24,&col,4);memcpy(src+28,u,8);
    float xyz[3],norm[3],rgba[4],uv[2],unused[2];
    fut_pack_xyz(src,36,0,1,12,24,28,8,-1,0,xyz,norm,rgba,uv,unused,lut);
    assert(memcmp(xyz,p,12)==0&&memcmp(norm,n,12)==0&&memcmp(uv,u,8)==0);
    assert(rgba[0]==lut[64]&&rgba[1]==lut[32]&&rgba[2]==lut[16]&&rgba[3]==lut[128]);
    memset(xyz,0,sizeof xyz);
    fut_pack_xyz(src,36,0,1,-1,24,28,8,-1,0,xyz,0,0,uv,0,0);
    assert(memcmp(xyz,p,12)==0&&memcmp(uv,u,8)==0);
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
