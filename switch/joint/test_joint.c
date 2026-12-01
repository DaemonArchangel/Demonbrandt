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

// Original synthetic SPIR-V shipped by the exact upstream pin, not game shaders.
#include "test_gpu_vk_spv.h"
#include "nx_draw_helpers.inc"
static gpu_shader shader(gpu_device* d,uint32_t stage,const uint32_t* words,size_t size){
    gpu_shader_desc sd={0};sd.stage=stage;sd.code=GPU_CODE_SPIRV;sd.bytes=words;sd.size=size;
    return gpu_shader_create(d,&sd);
}
static int upload(gpu_device* d,gpu_buffer b,const void* data,size_t size){
    if(!GPU_VALID(b))return 0;
    void* p=gpu_buffer_map(d,b,0,0);if(!p)return 0;
    memcpy(p,data,size);gpu_buffer_unmap(d,b,0,size);return 1;
}
static gpu_texture_desc draw_tex(uint32_t w,uint32_t h,uint32_t use,gpu_state state){
    gpu_texture_desc td={0};td.width=w;td.height=h;td.layers=1;td.mips=1;td.samples=1;
    td.format=GPU_FORMAT_R8G8B8A8_UNORM;td.use=use;td.state=state;return td;
}
static int pixel_match(const uint8_t* p,const int want[4]){
    for(unsigned i=0;i<4;++i)if(abs((int)p[i]-want[i])>2)return 0;
    return 1;
}
static int shader_draws(gpu_device* d){
    gpu_layout layout=guest_layout(d);
    if(!check("DRAW_GUEST_LAYOUT",GPU_VALID(layout)))return 0;
    const gpu_vk_layout* l=&GPU_VK_DEV(d)->layout[GPU_HANDLE_INDEX(layout.id)];
    if(!check("DRAW_LAYOUT_BINDINGS",l->nsets==3&&l->ndyn==3&&l->push_size==4&&
        l->slot[1].set==1&&l->slot[3].set==2&&
        l->dyn_binding[l->slot[0].dyn]==0&&l->dyn_binding[l->slot[2].dyn]==1&&
        l->dyn_binding[l->slot[4].dyn]==36&&l->dyn_raw[l->slot[4].dyn]==1))return 0;
    gpu_shader vs=shader(d,GPU_STAGE_VS,k_spv_guest_vs,sizeof k_spv_guest_vs);
    gpu_shader ps=shader(d,GPU_STAGE_PS,k_spv_guest_ps,sizeof k_spv_guest_ps);
    if(!check("DRAW_SHADER_MODULES",GPU_VALID(vs)&&GPU_VALID(ps)))return 0;
    gpu_pipeline_desc pd;draw_desc(&pd,layout,vs,ps);
    gpu_pipeline pso=gpu_pipeline_create(d,&pd,0,NULL);
    if(!check("DRAW_PIPELINE",pso.v!=0))return 0;
    gpu_texture_desc td=draw_tex(16,16,GPU_USE_RT|GPU_USE_COPY_SRC,GPU_STATE_RENDER_TARGET);
    gpu_texture rt=gpu_texture_create(d,&td);
    gpu_view_desc vd={0};vd.texture=rt;vd.kind=GPU_VIEW_RTV;
    if(!GPU_VALID(rt))return check("DRAW_TARGET",0);
    gpu_view rtv=gpu_view_get(d,&vd);
    if(!check("DRAW_TARGET",GPU_VALID(rtv)))return 0;
    gpu_texture_desc texd=draw_tex(1,1,GPU_USE_SAMPLED|GPU_USE_COPY_DST,GPU_STATE_COPY_DEST);
    gpu_texture tex=gpu_texture_create(d,&texd);
    gpu_footprint fp={0};
    uint64_t total=gpu_texture_footprints(d,&texd,0,1,0,&fp,NULL,NULL);
    if(!check("DRAW_TEXTURE",GPU_VALID(tex)&&fp.offset==0&&total>=4))return 0;
    gpu_buffer up=buf(d,total,GPU_MEM_UPLOAD,GPU_STATE_GENERIC_READ);
    const uint8_t texel[4]={128,255,255,255};
    if(!check("DRAW_TEXEL_UPLOAD",upload(d,up,texel,sizeof texel)))return 0;
    gpu_table_pool_desc tp={0};tp.kind=GPU_TABLE_TEX;tp.count=64;tp.nregions=1;
    tp.region[0].first=16;tp.region[0].tables=3;tp.region[0].size=16;
    gpu_table_pool tex_pool=gpu_table_pool_create(d,&tp);
    tp.kind=GPU_TABLE_SAMPLER;tp.count=32;tp.region[0].tables=1;
    gpu_table_pool samp_pool=gpu_table_pool_create(d,&tp);
    gpu_sampler_desc sd={0};sd.filter=GPU_FILTER(0,0,0,0);
    sd.address_u=sd.address_v=sd.address_w=GPU_ADDRESS_CLAMP;
    sd.max_aniso=1;sd.compare=GPU_CMP_NEVER;sd.max_lod=GPU_LOD_MAX;
    gpu_sampler samp=gpu_sampler_get(d,&sd);
    if(!check("DRAW_DESCRIPTOR_POOLS",GPU_VALID(tex_pool)&&GPU_VALID(samp_pool)&&GPU_VALID(samp)))return 0;
    memset(&vd,0,sizeof vd);vd.texture=tex;
    gpu_fast_table_write_tex(d,tex_pool,16,&vd);
    vd.swizzle=GPU_SWIZZLE(GPU_SWZ_A,GPU_SWZ_ZERO,GPU_SWZ_ONE,GPU_SWZ_B);
    gpu_fast_table_write_tex(d,tex_pool,32,&vd);
    for(uint32_t i=1;i<16;++i){
        gpu_fast_table_write_tex(d,tex_pool,16+i,NULL);
        gpu_fast_table_write_tex(d,tex_pool,32+i,NULL);
    }
    gpu_fast_table_write_sampler(d,samp_pool,16,samp);
    gpu_table tables[2]={gpu_fast_table_ref(d,tex_pool,16),gpu_fast_table_ref(d,tex_pool,32)};
    gpu_table st=gpu_fast_table_ref(d,samp_pool,16);
    if(!check("DRAW_DESCRIPTOR_TABLES",tables[0].v&&tables[1].v&&st.v))return 0;
    const float verts[6][8]={
        {-1,-1,0,1,1,.5f,.25f,1},{-1,3,0,1,1,.5f,.25f,1},{3,-1,0,1,1,.5f,.25f,1},
        {-1,1,0,1,1,.5f,.25f,1},{0,1,0,1,1,.5f,.25f,1},{-1,0,0,1,1,.5f,.25f,1}
    };
    uint32_t step=d->caps.cb_align;
    if(!check("DRAW_CB_ALIGNMENT",step>=256&&!(step&(step-1))&&step<=65536))return 0;
    gpu_buffer vb=buf(d,sizeof verts,GPU_MEM_UPLOAD,GPU_STATE_GENERIC_READ);
    gpu_buffer cb=buf(d,3ull*step,GPU_MEM_UPLOAD,GPU_STATE_GENERIC_READ);
    gpu_buffer raw=buf(d,256,GPU_MEM_UPLOAD,GPU_STATE_GENERIC_READ);
    float rawv[2]={0,1};
    if(!check("DRAW_INPUT_BUFFERS",upload(d,vb,verts,sizeof verts)&&upload(d,raw,rawv,sizeof rawv)&&GPU_VALID(cb)))return 0;
    uint8_t* cp=gpu_buffer_map(d,cb,0,0);
    if(!cp)return check("DRAW_CONSTANT_UPLOAD",0);
    const float tint[4]={1,1,1,1};
    memset(cp,0,3ull*step);memcpy(cp+step,tint,sizeof tint);
    gpu_buffer_unmap(d,cb,0,3ull*step);
    check("DRAW_CONSTANT_UPLOAD",1);
    gpu_cmd* c=gpu_cmd_begin(d,0);if(!c)return check("DRAW_UPLOAD_CMD",0);
    gpu_cmd_copy_buf_to_tex(c,tex,0,0,0,0,up,&fp);
    gpu_cmd_barrier(c,tex,GPU_STATE_COPY_DEST,GPU_STATE_PIXEL_SHADER_RESOURCE);
    if(!check("DRAW_TEXTURE_TRANSFER",run(d,c)))return 0;
    gpu_buffer_destroy(d,up,0);
    uint32_t rows=0;uint64_t rowbytes=0;
    total=gpu_texture_footprints(d,&td,0,1,0,&fp,&rows,&rowbytes);
    if(!check("DRAW_READBACK_FOOTPRINT",rows==16&&rowbytes==64&&fp.row_pitch>=64&&total>=fp.offset+(uint64_t)fp.row_pitch*15+64))return 0;
    gpu_buffer rb=buf(d,total,GPU_MEM_READBACK,GPU_STATE_COPY_DEST);
    if(!check("DRAW_READBACK_BUFFER",GPU_VALID(rb)))return 0;
    int ok=1;
    const int expected[2][4]={{128,128,64,255},{255,0,64,255}};
    const int zero[4]={0,0,0,0};
    const char* labels[3]={"DRAW_SAMPLED_PIXELS","DRAW_SWIZZLED_PIXELS","DRAW_ORIENTATION"};
    for(unsigned trial=0;trial<3;++trial){
        c=gpu_cmd_begin(d,0);if(!c)return check("DRAW_RECORD_CMD",0);
        if(trial)gpu_cmd_barrier(c,rt,GPU_STATE_COPY_SOURCE,GPU_STATE_RENDER_TARGET);
        const float clear[4]={0,0,0,0},bf[4]={1,1,1,1};
        const gpu_viewport vp={0,0,16,16,0,1};const gpu_rect sc={0,0,16,16};
        gpu_pass pass={0};pass.nrt=1;pass.rt[0]=rtv;
        gpu_cmd_pass_begin(c,&pass);gpu_cmd_clear_color(c,rtv,clear,NULL);
        gpu_cmd_set_table_pools(c,tex_pool,samp_pool);
        gpu_cmd_set_layout(c,layout);gpu_cmd_set_pipeline(c,pso);
        gpu_cmd_set_topology(c,GPU_TOPO_TRIANGLELIST);
        gpu_cmd_set_viewport(c,&vp);gpu_cmd_set_scissor(c,&sc);
        gpu_cmd_set_stencil_ref(c,0);gpu_cmd_set_blend_factor(c,bf);
        gpu_cmd_bind_cb(c,0,gpu_fast_buffer_addr(d,cb));
        gpu_cmd_bind_table(c,1,tables[trial==1]);
        gpu_cmd_bind_cb(c,2,gpu_fast_buffer_addr(d,cb)+step);
        gpu_cmd_bind_table(c,3,st);
        gpu_cmd_bind_raw(c,4,gpu_fast_buffer_addr(d,raw));
        gpu_cmd_push_const1(c,5,1,0);
        gpu_cmd_set_vb(c,0,gpu_fast_buffer_addr(d,vb)+(trial==2?96:0),96,32);
        gpu_cmd_draw(c,3,1,0,0);gpu_cmd_pass_end(c);
        gpu_cmd_barrier(c,rt,GPU_STATE_RENDER_TARGET,GPU_STATE_COPY_SOURCE);
        if(!run(d,c))return check("DRAW_RENDER_SUBMIT",0);
        c=gpu_cmd_begin(d,0);if(!c)return check("DRAW_COPY_CMD",0);
        // Same readback buffer reused only after the prior fence/CPU read.
        gpu_cmd_copy_tex_to_buf(c,rb,&fp,rt,0,NULL);
        if(!run(d,c))return check("DRAW_READBACK_SUBMIT",0);
        const uint8_t* p=gpu_buffer_map(d,rb,0,total);if(!p)return check(labels[trial],0);
        const uint8_t* center=p+fp.offset+8ull*fp.row_pitch+32;
        LOG("draw trial=%u center=%u/%u/%u/%u",trial,center[0],center[1],center[2],center[3]);
        if(trial<2){
            unsigned bad=0;
            for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x)
                bad+=!pixel_match(p+fp.offset+(uint64_t)y*fp.row_pitch+4*x,expected[trial]);
            LOG("draw trial=%u pixels=256 bad=%u tolerance=2",trial,bad);
            ok &= check(labels[trial],bad==0);
        }else{
            const uint8_t* top=p+fp.offset+fp.row_pitch+4;
            const uint8_t* bottom=p+fp.offset+14ull*fp.row_pitch+4;
            LOG("orientation top=%u/%u/%u/%u bottom=%u/%u/%u/%u",top[0],top[1],top[2],top[3],bottom[0],bottom[1],bottom[2],bottom[3]);
            ok &= check(labels[trial],pixel_match(top,expected[0])&&pixel_match(bottom,zero));
        }
        gpu_buffer_unmap(d,rb,0,0);
    }
    gpu_buffer_destroy(d,rb,0);gpu_buffer_destroy(d,vb,0);gpu_buffer_destroy(d,cb,0);gpu_buffer_destroy(d,raw,0);
    gpu_texture_destroy(d,rt,0);gpu_texture_destroy(d,tex,0);
    return ok;
}


#include "joint.h"
#include <stdarg.h>
// Bridge diagnostics from the real VM adapter and its C fixture.
void nx_log(const char* fmt,...){
    va_list ap;va_start(ap,fmt);vfprintf(logf_,fmt,ap);va_end(ap);fflush(logf_);
}
static void memory_note(const char* stage){
    u64 total=0,used=0;
    Result a=svcGetInfo(&total,InfoType_TotalMemorySize,CUR_PROCESS_HANDLE,0);
    Result b=svcGetInfo(&used,InfoType_UsedMemorySize,CUR_PROCESS_HANDLE,0);
    LOG("memory %s total=%llu used=%llu total_rc=%08x used_rc=%08x (kernel accounting; loader heap reservation included)",
        stage,(unsigned long long)total,(unsigned long long)used,(unsigned)a,(unsigned)b);
}
static int joint_transfer(gpu_device* d){
    // 128 MiB device buffer plus two 16 MiB staging buffers. Distinct
    // guest regions, explicit copies (no unsafe host import assumptions).
    LOG("joint allocating GPU buffer=%u upload=%u readback=%u",JOINT_TOTAL,JOINT_CHUNK,JOINT_CHUNK);
    gpu_buffer up=buf(d,JOINT_CHUNK,GPU_MEM_UPLOAD,GPU_STATE_GENERIC_READ);
    gpu_buffer mid=buf(d,JOINT_TOTAL,GPU_MEM_GPU,GPU_STATE_COPY_DEST);
    gpu_buffer rb=buf(d,JOINT_CHUNK,GPU_MEM_READBACK,GPU_STATE_COPY_DEST);
    if(!check("JOINT_GPU_BUFFERS",GPU_VALID(up)&&GPU_VALID(mid)&&GPU_VALID(rb)))return 0;
    memory_note("gpu_buffers");
    unsigned writes=0,reads=0;
    for(uint32_t off=0;off<JOINT_TOTAL;off+=JOINT_CHUNK){
        if(!upload(d,up,joint_guest_source(off),JOINT_CHUNK))return check("JOINT_UPLOAD",0);
        gpu_cmd* c=gpu_cmd_begin(d,0);if(!c)return check("JOINT_WRITE_CMD",0);
        gpu_cmd_copy_buffer(c,mid,off,up,0,JOINT_CHUNK);
        if(!run(d,c))return check("JOINT_GPU_WRITE",0);
        ++writes;
    }
    check("JOINT_GPU_WRITE",writes==8);
    for(uint32_t off=0;off<JOINT_TOTAL;off+=JOINT_CHUNK){
        gpu_cmd* c=gpu_cmd_begin(d,0);if(!c)return check("JOINT_READ_CMD",0);
        if(!off){
            gpu_barrier b={0};b.type=GPU_BARRIER_TRANSITION;b.buffer=mid;b.sub=GPU_SUB_ALL;
            b.before=GPU_STATE_COPY_DEST;b.after=GPU_STATE_COPY_SOURCE;
            gpu_cmd_barrier_n(c,1,&b);
        }
        gpu_cmd_copy_buffer(c,rb,0,mid,off,JOINT_CHUNK);
        if(!run(d,c))return check("JOINT_GPU_READ",0);
        const void* p=gpu_buffer_map(d,rb,0,JOINT_CHUNK);
        if(!p)return check("JOINT_READ_MAP",0);
        memcpy(joint_guest_dest(off),p,JOINT_CHUNK);
        gpu_buffer_unmap(d,rb,0,0);++reads;
    }
    LOG("joint chunks uploaded=%u downloaded=%u bytes=%u",writes,reads,JOINT_TOTAL);
    int ok=check("JOINT_GPU_READ",reads==8);
    gpu_buffer_destroy(d,rb,0);gpu_buffer_destroy(d,mid,0);gpu_buffer_destroy(d,up,0);
    return ok;
}

int main(void){
    logf_=fopen("sdmc:/switch/demonbrandt-joint.log","w");
    if(!logf_)return 1;
    LOG("Demonbrandt M0.5 | combined guest VM and Vulkan HAL");
    LOG("compiler=%s applet=%d",__VERSION__,(int)appletGetAppletType());
    if(setenv("NVK_I_WANT_A_BROKEN_VULKAN_DRIVER","1",1)!=0){fclose(logf_);return 1;}
    unsetenv("RSX_VK_MASK");unsetenv("RSX_VK_VALIDATION");
    memory_note("before_vm");
    if(!joint_guest_begin()){
        joint_guest_end();LOG("M05_JOINT_RESULT=FAIL");fclose(logf_);return 1;
    }
    memory_note("after_vm");
    gpu_device_desc desc={0};desc.cmd_slots=1;desc.flags=GPU_DEVICE_LOW_POWER;
    gpu_device* d=gpu_vk_create(&desc);
    int ok=check("HAL_DEVICE",d!=NULL);
    if(d){
        memory_note("after_hal_init");
        gpu_adapter_info info={0};gpu_adapter(d,&info);
        LOG("adapter=%s driver=%s caps=%08x",info.name,info.driver,d->caps.bits);
        ok &= check("HAL_TEGRA_DEVICE",info.vendor==0x10de);
        if(ok)ok &= buffers(d);
        if(ok)ok &= clears(d);
        if(ok)ok &= shader_draws(d);
        if(ok)ok &= joint_transfer(d);
        if(ok)ok &= joint_guest_verify();
        ok &= check("HAL_DEVICE_NOT_LOST",gpu_lost(d)==0);
        if(!unsafe_pending){gpu_destroy(d);LOG("HAL_DESTROY_RETURNED=PASS");}
        else {LOG("HAL_DESTROY_SKIPPED_PENDING=FAIL");ok=0;}
    }
    if(!unsafe_pending){
        memory_note("after_hal_destroy");
        if(ok)ok &= check("JOINT_POST_GPU_GUEST",joint_guest_verify());
        ok &= joint_guest_end();
        memory_note("after_vm_shutdown");
    }else{
        LOG("JOINT_VM_SHUTDOWN_SKIPPED_PENDING=FAIL");ok=0;
    }
    LOG("M05_JOINT_RESULT=%s",ok?"PASS":"FAIL");
    fclose(logf_);return ok?0:1;
}
