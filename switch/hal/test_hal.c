// SPDX-License-Identifier: GPL-2.0-or-later
// Actual pinned Vulkan HAL headless resource and rendering tests.
#include <switch.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "gpu_vk_internal.h"
#include "gpu_vk_cmd.h"
static FILE* logf_;
static int unsafe_pending;
#define LOG(...) do {fprintf(logf_,__VA_ARGS__);fputc('\n',logf_);fflush(logf_);}while(0)
static int check(const char* n,int ok){LOG("%s=%s",n,ok?"PASS":"FAIL");return ok;}
static gpu_buffer buf(gpu_device* d,uint64_t size,uint32_t mem,gpu_state state){
    gpu_buffer_desc bd={0};bd.size=size;bd.memory=mem;bd.state=state;
    bd.use=GPU_USE_VERTEX|GPU_USE_INDEX|GPU_USE_CONSTANT|GPU_USE_RAW;
    return gpu_buffer_create(d,&bd);
}
static int run(gpu_device* d,gpu_cmd* c){
    gpu_submit_desc how={0};how.flags=GPU_SUBMIT_SIGNAL;gpu_cmd_end(d,c);
    gpu_fence f=gpu_submit(d,&c,1,&how);
    int ok=f&&gpu_fence_wait(d,f,10000)==0;
    LOG("submit fence=%llu wait=%s",(unsigned long long)f,ok?"PASS":"FAIL");
    if(!ok)unsafe_pending=1;
    return ok;
}
static int buffers(gpu_device* d){
    enum {N=65536};
    gpu_buffer up=buf(d,N,GPU_MEM_UPLOAD,GPU_STATE_GENERIC_READ);
    gpu_buffer mid=buf(d,N,GPU_MEM_GPU,GPU_STATE_COPY_DEST);
    gpu_buffer rb=buf(d,N,GPU_MEM_READBACK,GPU_STATE_COPY_DEST);
    int ok=check("HAL_BUFFER_CREATE",GPU_VALID(up)&&GPU_VALID(mid)&&GPU_VALID(rb));
    if(!ok)goto done;
    uint8_t* p=gpu_buffer_map(d,up,0,0);
    if(!check("HAL_UPLOAD_MAP",p!=NULL)){ok=0;goto done;}
    for(unsigned i=0;i<N;i++)p[i]=(uint8_t)(i*7+3);
    gpu_buffer_unmap(d,up,0,N);
    gpu_cmd* c=gpu_cmd_begin(d,0);
    if(!check("HAL_BUFFER_CMD",c!=NULL)){ok=0;goto done;}
    gpu_cmd_copy_buffer(c,mid,0,up,0,N);
    gpu_barrier b={0};b.type=GPU_BARRIER_TRANSITION;b.buffer=mid;b.sub=GPU_SUB_ALL;b.before=GPU_STATE_COPY_DEST;b.after=GPU_STATE_COPY_SOURCE;
    gpu_cmd_barrier_n(c,1,&b);gpu_cmd_copy_buffer(c,rb,0,mid,0,N);
    if(!check("HAL_BUFFER_SUBMIT",run(d,c)))return 0;
    const uint8_t* q=gpu_buffer_map(d,rb,0,N);
    unsigned bad=0;if(q)for(unsigned i=0;i<N;i++)bad+=q[i]!=(uint8_t)(i*7+3);
    LOG("buffer bytes=%u bad=%u",N,bad);
    ok &= check("HAL_BUFFER_READBACK",q&&!bad);
    if(q)gpu_buffer_unmap(d,rb,0,0);
done:
    if(GPU_VALID(up))gpu_buffer_destroy(d,up,0);
    if(GPU_VALID(mid))gpu_buffer_destroy(d,mid,0);
    if(GPU_VALID(rb))gpu_buffer_destroy(d,rb,0);
    return ok;
}
static int clears(gpu_device* d){
    gpu_texture_desc td={0};
    td.width=32;td.height=32;td.layers=1;td.mips=1;td.samples=1;
    td.format=GPU_FORMAT_R8G8B8A8_UNORM;td.clear_format=td.format;
    td.use=GPU_USE_RT|GPU_USE_COPY_SRC;td.state=GPU_STATE_RENDER_TARGET;
    td.clear_color[2]=td.clear_color[3]=1.0f;
    gpu_texture t=gpu_texture_create(d,&td);
    gpu_buffer rb={0};
    int ok=check("HAL_COLOR_TEXTURE",GPU_VALID(t));
    if(!ok)return 0;
    gpu_view_desc vd={0};vd.texture=t;vd.kind=GPU_VIEW_RTV;
    gpu_view rtv=gpu_view_get(d,&vd);
    if(!check("HAL_COLOR_VIEW",GPU_VALID(rtv))){ok=0;goto done;}
    const float blue[4]={0,0,1,1},red[4]={1,0,0,1};
    const gpu_rect left={0,0,16,32};
    gpu_pass pass={0};pass.nrt=1;pass.rt[0]=rtv;
    gpu_cmd* c=gpu_cmd_begin(d,0);
    if(!check("HAL_RENDER_CMD",c!=NULL)){ok=0;goto done;}
    gpu_cmd_pass_begin(c,&pass);
    gpu_cmd_clear_color(c,rtv,blue,NULL);
    gpu_cmd_clear_color(c,rtv,red,&left);
    gpu_cmd_pass_end(c);
    gpu_cmd_barrier(c,t,GPU_STATE_RENDER_TARGET,GPU_STATE_COPY_SOURCE);
    if(!check("HAL_RENDER_SUBMIT",run(d,c)))return 0;
    gpu_footprint fp={0};uint32_t rows=0;uint64_t row_bytes=0;
    uint64_t total=gpu_texture_footprints(d,&td,0,1,0,&fp,&rows,&row_bytes);
    if(!check("HAL_TEXTURE_FOOTPRINT",rows==32&&row_bytes==128&&fp.row_pitch>=128&&total>=(uint64_t)fp.row_pitch*31+128)){ok=0;goto done;}
    rb=buf(d,total,GPU_MEM_READBACK,GPU_STATE_COPY_DEST);
    if(!check("HAL_IMAGE_READBACK_BUFFER",GPU_VALID(rb))){ok=0;goto done;}
    c=gpu_cmd_begin(d,0);
    if(!c){ok=0;goto done;}
    gpu_cmd_copy_tex_to_buf(c,rb,&fp,t,0,NULL);
    if(!check("HAL_IMAGE_COPY",run(d,c)))return 0;
    const uint8_t* p=gpu_buffer_map(d,rb,0,total);
    unsigned bad=0;
    if(p)for(unsigned y=0;y<32;++y)for(unsigned x=0;x<32;++x){
        const uint8_t* q=p+fp.offset+(uint64_t)y*fp.row_pitch+x*4;
        if(q[0]!=(x<16?255:0)||q[1]!=0||q[2]!=(x<16?0:255)||q[3]!=255)++bad;
    }
    LOG("render pixels=1024 bad=%u row_pitch=%u",bad,fp.row_pitch);
    ok &= check("HAL_RENDER_PIXELS",p&&!bad);
    if(p)gpu_buffer_unmap(d,rb,0,0);
done:
    if(GPU_VALID(rb))gpu_buffer_destroy(d,rb,0);
    gpu_texture_destroy(d,t,0);
    return ok;
}
int main(void){
    logf_=fopen("sdmc:/switch/demonbrandt-hal.log","w");
    if(!logf_)return 1;
    LOG("Demonbrandt M0.3 | pinned Vulkan HAL headless");
    LOG("compiler=%s applet=%d",__VERSION__,(int)appletGetAppletType());
    if(setenv("NVK_I_WANT_A_BROKEN_VULKAN_DRIVER","1",1)!=0){fclose(logf_);return 1;}
    unsetenv("RSX_VK_MASK");unsetenv("RSX_VK_VALIDATION");
    gpu_device_desc desc={0};desc.cmd_slots=1;desc.flags=GPU_DEVICE_LOW_POWER;
    gpu_device* d=gpu_vk_create(&desc);
    int ok=check("HAL_DEVICE",d!=NULL);
    if(d){
        gpu_adapter_info info={0};gpu_adapter(d,&info);
        LOG("adapter=%s driver=%s caps=%08x",info.name,info.driver,d->caps.bits);
        ok &= check("HAL_TEGRA_DEVICE",info.vendor==0x10de);
        if(ok)ok &= buffers(d);
        if(ok)ok &= clears(d);
        ok &= check("HAL_DEVICE_NOT_LOST",gpu_lost(d)==0);
        if(!unsafe_pending){gpu_destroy(d);LOG("HAL_DESTROY_RETURNED=PASS");}
        else {LOG("HAL_DESTROY_SKIPPED_PENDING=FAIL");ok=0;}
    }
    LOG("M03_HAL_RESULT=%s",ok?"PASS":"FAIL");
    fclose(logf_);return ok?0:1;
}
