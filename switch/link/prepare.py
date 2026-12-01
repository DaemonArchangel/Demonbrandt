#!/usr/bin/env python3
"""M2c2 platform adaptations, applied only to the pinned link frontier."""
import pathlib,sys
root=pathlib.Path(sys.argv[1]).resolve()
def edit(path,old,new):
    p=root/path
    s=p.read_text()
    assert s.count(old)==1,(path,old,s.count(old))
    p.write_text(s.replace(old,new,1))
# Reuse upstream polling implementation; no false successful locks.
edit("runtime/platform/darwin_compat.h","#if defined(__APPLE__)","#if defined(__APPLE__) || defined(__SWITCH__)")
# BSD network declarations are split across headers on libnx.
edit("libs/network/cellHttp.c","#include <netinet/in.h>","#include <netinet/in.h>\n#ifdef __SWITCH__\n#include <arpa/inet.h>\n#include <sys/endian.h>\n#endif")
edit("libs/network/cellNet.c","#include <netdb.h>","#ifdef __SWITCH__\n#include <sys/socket.h>\n#include <netinet/in.h>\n#endif\n#include <netdb.h>")
edit("libs/network/psnr/psnr.c","#  include <netinet/in.h>","#  include <netinet/in.h>\n#ifdef __SWITCH__\n#  include <arpa/inet.h>\n#  include <sys/endian.h>\n#endif")
# ifaddrs.h is unused here. Use the actual host address on NX, not a fake IP.
edit("libs/network/cellNetCtl.c","#include <ifaddrs.h>","#ifdef __SWITCH__\n#include <netinet/in.h>\n#else\n#include <ifaddrs.h>\n#endif")
edit("libs/network/cellNetCtl.c",'    snprintf(buf, buflen, "192.168.1.100");','''#ifdef __SWITCH__
    snprintf(buf,buflen,"0.0.0.0");
#else
    snprintf(buf, buflen, "192.168.1.100");
#endif''')
# RTC conversion without mutating process TZ. Explicitly reject invalid guest
# calendar fields on NX, instead of relying on libc normalization.
edit("libs/system/cellRtc.c","    time_t tt = _mkgmtime(&t);\n#else","""    time_t tt = _mkgmtime(&t);
#elif defined(__SWITCH__)
    int y=dt_g.year,m=dt_g.month,d=dt_g.day;
    if(y<1||y>9999||m<1||m>12||d<1||
       d>s_days_in_month[m-1]+(m==2&&is_leap_year(y))||
       dt_g.hour>23||dt_g.minute>59||dt_g.second>59||dt_g.microsecond>999999)
        return CELL_EINVAL;
    // Days before this year, then before this month; Gregorian UTC.
    int64_t z=y-1;
    int64_t days=365*z+z/4-z/100+z/400;
    for(int i=1;i<m;++i)days+=s_days_in_month[i-1]+(i==2&&is_leap_year(y));
    days+=d-1;
    int64_t seconds=(days-719162)*86400LL+dt_g.hour*3600LL+dt_g.minute*60LL+dt_g.second;
    time_t tt=(time_t)seconds;
    if((int64_t)tt!=seconds)return CELL_EINVAL;
#else""")
# The PSNR TLS integration uses its own socket BIO and clock callbacks,
# not mbedtls_net_* or the example signal/alarm timing module.
edit("third_party/mbedtls/include/mbedtls/mbedtls_config.h","#define MBEDTLS_NET_C","#ifndef __SWITCH__\n#define MBEDTLS_NET_C\n#endif")
edit("third_party/mbedtls/include/mbedtls/mbedtls_config.h","#define MBEDTLS_TIMING_C","#ifndef __SWITCH__\n#define MBEDTLS_TIMING_C\n#endif")
# Keep actual TLS entropy enabled. The native service returns an error if
# unavailable; never fall back to deterministic bytes or a wall-clock seed.
edit("third_party/mbedtls/library/entropy_poll.c","#if !defined(unix) && !defined(__unix__) && !defined(__unix) && \\","#if !defined(__SWITCH__) && !defined(unix) && !defined(__unix__) && !defined(__unix) && \\")
edit("third_party/mbedtls/library/entropy_poll.c","#if defined(_WIN32) && !defined(EFIX64) && !defined(EFI32)\n\n#include <windows.h>","""#if defined(__SWITCH__)
#include <switch.h>
int mbedtls_platform_entropy_poll(void *data,unsigned char *output,size_t len,size_t *olen)
{
    (void)data;
    *olen=0;
    if(!len)return 0;
    Result rc=csrngInitialize();
    if(R_FAILED(rc))return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    rc=csrngGetRandomBytes(output,len);
    csrngExit();
    if(R_FAILED(rc)){
        mbedtls_platform_zeroize(output,len);
        return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    }
    *olen=len;return 0;
}
#elif defined(_WIN32) && !defined(EFIX64) && !defined(EFI32)

#include <windows.h>""")
edit("third_party/mbedtls/library/entropy_poll.c","#include \"mbedtls/platform.h\"","#include \"mbedtls/platform.h\"\n#ifdef __SWITCH__\n#include \"mbedtls/platform_util.h\"\n#endif")
edit("third_party/mbedtls/library/platform_util.c","#if (defined(_POSIX_VERSION) && _POSIX_VERSION >= 199309L) || defined(__HAIKU__)","#if defined(__SWITCH__) || (defined(_POSIX_VERSION) && _POSIX_VERSION >= 199309L) || defined(__HAIKU__)")
print("Applied M2c2 timed-lock, network headers, Gregorian RTC, and native TLS platform adaptations.")


# Public SDL3's Switch backend is NDA-only (pinned SDL docs/README-switch.md).
# Keep native HLE mixer and clock; substitute libnx audout device operations.
edit("libs/audio/cellAudio.c","#if defined(PS3RECOMP_AUDIO_USE_SDL)","""#if defined(__SWITCH__)
  #define AUDIO_BACKEND_SDL 0
  #define AUDIO_BACKEND_WASAPI 0
  #include "nx_audio.h"
#elif defined(PS3RECOMP_AUDIO_USE_SDL)""")
edit("libs/audio/cellAudio.c","#if AUDIO_BACKEND_SDL\n\n/* The mix goes into",'''#if defined(__SWITCH__)
static int audio_backend_init(void){return nx_audio_init();}
static void audio_backend_shutdown(void){nx_audio_shutdown();}
static void audio_backend_submit(const float* samples,u32 n){
    static int mute=-1;
    PS3_KNOB(mute,getenv("AUDIO_MUTE")&&getenv("AUDIO_MUTE")[0]!='0'?1:0);
    (void)nx_audio_submit(samples,n,mute);
}
static int audio_backend_room(void){
    int q=nx_audio_queued();
    return q<0?-1:q<6*CELL_AUDIO_BLOCK_SAMPLES?CELL_AUDIO_BLOCK_SAMPLES:0;
}
static int audio_backend_starving(void){
    int q=nx_audio_queued();return q>=0&&q<CELL_AUDIO_BLOCK_SAMPLES;
}
static u32 audio_backend_queued_samples(void){
    int q=nx_audio_queued();return q<0?0:(u32)q;
}
static void audio_backend_follow(void){}
#elif AUDIO_BACKEND_SDL

/* The mix goes into''')
# Fiber context switches are ordinary cooperative AAPCS64 calls, not signal
# restoration. Keep one scheduler per host thread; never move contexts across
# threads. Native callback dispatch via guest OPD instead of calling low EA.
p=root/"libs/spurs/cellFiber.c"
s=p.read_text()
def once(old,new):
    global s
    assert s.count(old)==1,(old,s.count(old))
    s=s.replace(old,new,1)
once("#else\n#include <ucontext.h>","#elif defined(__SWITCH__)\n#include \"nx_fiber.h\"\nextern uint64_t ppu_guest_call(uint32_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t);\n#else\n#include <ucontext.h>")
once("    ucontext_t context;","#ifdef __SWITCH__\n    nx_fiber_context context;\n#else\n    ucontext_t context;\n#endif")
once("static FiberSlot s_fibers[CELL_FIBER_MAX_FIBERS];\nstatic int s_initialized = 0;\nstatic s32 s_current_fiber = -1;", """#ifdef __SWITCH__
#define NX_FIBER_TLS _Thread_local
#else
#define NX_FIBER_TLS
#endif
static NX_FIBER_TLS FiberSlot s_fibers[CELL_FIBER_MAX_FIBERS];
static NX_FIBER_TLS int s_initialized = 0;
static NX_FIBER_TLS s32 s_current_fiber = -1;""")
once("static ucontext_t s_scheduler_context;","#ifdef __SWITCH__\nstatic _Thread_local nx_fiber_context s_scheduler_context;\n#else\nstatic ucontext_t s_scheduler_context;\n#endif")
once("    f->entry(f->arg);\n    f->state = CELL_FIBER_STATE_TERMINATED;\n    s_current_fiber = -1;\n    setcontext(&s_scheduler_context);", """#ifdef __SWITCH__
    ppu_guest_call((uint32_t)(uintptr_t)f->entry,f->arg,0,0,0,0,0,0,0);
#else
    f->entry(f->arg);
#endif
    f->state = CELL_FIBER_STATE_TERMINATED;
    s_current_fiber = -1;
#ifdef __SWITCH__
    nx_fiber_swap(&f->context,&s_scheduler_context);
    abort();
#else
    setcontext(&s_scheduler_context);
#endif""")
once("#else\n    getcontext(&s_scheduler_context);","#elif defined(__SWITCH__)\n    memset(&s_scheduler_context,0,sizeof s_scheduler_context);\n#else\n    getcontext(&s_scheduler_context);")
once("    for (int i = 0; i < CELL_FIBER_MAX_FIBERS; i++) {\n        if (s_fibers[i].in_use)", "#ifdef __SWITCH__\n    if(s_current_fiber>=0)return (s32)CELL_FIBER_ERROR_BUSY;\n#endif\n    for (int i = 0; i < CELL_FIBER_MAX_FIBERS; i++) {\n        if (s_fibers[i].in_use)")
once("#else\n    f->stack = (u8*)malloc(f->stack_size);", """#else
#ifdef __SWITCH__
    if(f->stack_size>8u*1024*1024){f->in_use=0;return (s32)CELL_FIBER_ERROR_NOMEM;}
    if(f->stack_size<64u*1024)f->stack_size=64u*1024;
#endif
    f->stack = (u8*)malloc(f->stack_size);""")
once("    getcontext(&f->context);\n    f->context.uc_stack.ss_sp", "#ifdef __SWITCH__\n    nx_fiber_init(&f->context,f->stack,f->stack_size,fiber_trampoline,(unsigned)idx);\n#else\n    getcontext(&f->context);\n    f->context.uc_stack.ss_sp")
once("                (int)(idx & 0xFFFF), (int)(idx >> 16));\n#endif", "                (int)(idx & 0xFFFF), (int)(idx >> 16));\n#endif\n#endif")
once("    s32 prev = s_current_fiber;\n\n    /* Suspend", "    s32 prev = s_current_fiber;\n#ifdef __SWITCH__\n    if(prev==(s32)idx)return CELL_OK;\n#endif\n\n    /* Suspend")
once("    ucontext_t* from = (prev >= 0", "#ifdef __SWITCH__\n    nx_fiber_context* from=prev>=0?&s_fibers[prev].context:&s_scheduler_context;\n    nx_fiber_swap(from,&s_fibers[idx].context);\n#else\n    ucontext_t* from = (prev >= 0")
once("    swapcontext(from, &s_fibers[idx].context);\n#endif", "    swapcontext(from, &s_fibers[idx].context);\n#endif\n#endif")
assert s.count("    swapcontext(&s_fibers[prev].context, &s_scheduler_context);")==2
s=s.replace("    swapcontext(&s_fibers[prev].context, &s_scheduler_context);","#ifdef __SWITCH__\n    nx_fiber_swap(&s_fibers[prev].context,&s_scheduler_context);\n#else\n    swapcontext(&s_fibers[prev].context, &s_scheduler_context);\n#endif")
once("    s_fibers[s_current_fiber].state = CELL_FIBER_STATE_TERMINATED;\n    s_current_fiber = -1;", "#ifdef __SWITCH__\n    s32 exiting=s_current_fiber;\n#endif\n    s_fibers[s_current_fiber].state = CELL_FIBER_STATE_TERMINATED;\n    s_current_fiber = -1;")
once("#else\n    setcontext(&s_scheduler_context);\n#endif\n\n    return CELL_OK; /* unreachable */","#elif defined(__SWITCH__)\n    nx_fiber_swap(&s_fibers[exiting].context,&s_scheduler_context);\n    abort();\n#else\n    setcontext(&s_scheduler_context);\n#endif\n\n    return CELL_OK; /* unreachable */")
p.write_text(s)
print("Native audout and cooperative fiber overlays applied.")


# Native Npad input. Keep upstream guest-side data, remapping, device IDs,
# stick processing and scripted input. No invented SDL functions or devices.
edit("libs/input/pad_controller.h","RUMBLE_SDL = 2, RUMBLE_HID","RUMBLE_SDL = 2, RUMBLE_NX = 3, RUMBLE_HID")
edit("libs/input/pad_controller.h",'        return PAD_DEV(sdl ? RUMBLE_SDL : RUMBLE_XINPUT, last - \'1\');', '''#ifdef __SWITCH__
        return PAD_DEV(RUMBLE_NX,last-'1');
#else
        return PAD_DEV(sdl ? RUMBLE_SDL : RUMBLE_XINPUT, last - '1');
#endif''')
edit("libs/input/pad_controller.h","if ((dev & 0xFF) == RUMBLE_XINPUT || (dev & 0xFF) == RUMBLE_SDL)","if ((dev & 0xFF) == RUMBLE_XINPUT || (dev & 0xFF) == RUMBLE_SDL || (dev & 0xFF) == RUMBLE_NX)")
p=root/"libs/input/cellPad.c"
s=p.read_text()
once("#if defined(_WIN32) && !defined(PS3RECOMP_PAD_SDL3)",'''#if defined(__SWITCH__)
  #define PAD_BACKEND_XINPUT 0
  #define PAD_BACKEND_SDL3 0
  #include "nx_pad.h"
#elif defined(_WIN32) && !defined(PS3RECOMP_PAD_SDL3)''')
# Keep the shared stick processing, but not the desktop keyboard/mouse block.
once("#if PAD_BACKEND_HOST\n/* One stick,", "#if PAD_BACKEND_HOST || defined(__SWITCH__)\n/* One stick,")
once("#else\nint cellPad_host_key_down(int vk) { (void)vk; return 0; }", "#else\n#ifdef __SWITCH__\nstatic volatile int s_kb_fresh;\n#endif\nint cellPad_host_key_down(int vk) { (void)vk; return 0; }")
once("#endif /* PAD_BACKEND_SDL3 */\n\n/* ---------------------------------------------------------------------------\n * Poll dispatcher",'''#endif /* PAD_BACKEND_SDL3 */

#ifdef __SWITCH__
static int pad_nx_read(int index,PadHostState* hs,nx_pad_sample* raw)
{
    memset(hs,0,sizeof *hs);
    hs->analog_lx=hs->analog_ly=hs->analog_rx=hs->analog_ry=128;
    if(!nx_pad_read((unsigned)index,raw))return 0;
    hs->connected=1;hs->buttons=raw->buttons;
    hs->trigger_l2=(hs->buttons&CELL_PAD_CTRL_L2)?255:0;
    hs->trigger_r2=(hs->buttons&CELL_PAD_CTRL_R2)?255:0;
    pad_host_stick_to_u8(0,raw->lx,raw->ly,&hs->analog_lx,&hs->analog_ly);
    pad_host_stick_to_u8(1,raw->rx,raw->ry,&hs->analog_rx,&hs->analog_ry);
    pad_press_from_buttons(hs);
    return 1;
}
static void pad_poll_nx(void)
{
    for(int i=0;i<PAD_MAX_HOST_PORTS;++i){
        nx_pad_sample raw;
        s_poll_dev[i]=pad_nx_read(i,&s_host_state[i],&raw)?PAD_DEV(RUMBLE_NX,i):RUMBLE_NONE;
    }
}
// libnx manages the HID service lifetime; actual configuration is lazy.
static void pad_init_backend(void){}
static void pad_shutdown_backend(void){}
#endif

/* ---------------------------------------------------------------------------
 * Poll dispatcher''')
once("    out[0] = '\\0';\n#if PAD_BACKEND_XINPUT",'''    out[0] = '\\0';
#if defined(__SWITCH__)
    if((dev&0xFF)==RUMBLE_NX)snprintf(out,n,"Nintendo controller %d",pad_dev_index(dev)+1);
#elif PAD_BACKEND_XINPUT''')
once("    memset(v, 0, sizeof v);\n#if PAD_BACKEND_XINPUT",'''    memset(v, 0, sizeof v);
#if defined(__SWITCH__)
    for(int i=0;i<PAD_MAX_HOST_PORTS;++i){
        nx_pad_sample raw;
        if(!nx_pad_read((unsigned)i,&raw))continue;
        dev[i]=PAD_DEV(RUMBLE_NX,i);
        v[i][0]=raw.lx/32767.0f;v[i][1]=raw.ly/32767.0f;
        v[i][2]=raw.rx/32767.0f;v[i][3]=raw.ry/32767.0f;
    }
#elif PAD_BACKEND_XINPUT''')
once("    PadHostState hs;\n#if PAD_BACKEND_XINPUT",'''    PadHostState hs;
#if defined(__SWITCH__)
    if(!cellPad_host_pads_on())return 0;
    for(int i=0;i<PAD_MAX_HOST_PORTS&&n<max;++i){
        nx_pad_sample raw;
        if(pad_nx_read(i,&hs,&raw))pad_host_pad_out(&out[n++],PAD_DEV(RUMBLE_NX,i),&hs);
    }
#elif PAD_BACKEND_XINPUT''')
once("#if PAD_BACKEND_HOST\n    (void)path;\n    pad_host_stick_stage", "#if PAD_BACKEND_HOST || defined(__SWITCH__)\n    (void)path;\n    pad_host_stick_stage")
once("    if (dev == RUMBLE_NONE) return PAD_GLYPH_NONE;\n    if (dev & RUMBLE_HID)", "    if (dev == RUMBLE_NONE) return PAD_GLYPH_NONE;\n#ifdef __SWITCH__\n    if((dev&0xFF)==RUMBLE_NX)return PAD_GLYPH_NINTENDO;\n#endif\n    if (dev & RUMBLE_HID)")
once("#if PAD_BACKEND_XINPUT\n    pad_poll_xinput();\n    pad_poll_hid();", "#if defined(__SWITCH__)\n    pad_poll_nx();\n#elif PAD_BACKEND_XINPUT\n    pad_poll_xinput();\n    pad_poll_hid();")
# Advertise neither native motion nor native actuator until implemented.
assert s.count("| CELL_PAD_CAPABILITY_SENSOR_MODE")==3
assert s.count("| CELL_PAD_CAPABILITY_ACTUATOR")==3
# Wrap whole capability lines, leaving the expression terminator outside
# the conditional branch. Preserve the original indentation on desktop.
import re
s,n=re.subn(r"(?m)^([ \t]+)(\| CELL_PAD_CAPABILITY_(?:SENSOR_MODE|ACTUATOR))([;)]*)(\n)",r"#ifndef __SWITCH__\n\1\2\n#endif\n\1\3\4",s)
assert n==6,n
# Remove only the whitespace-only lines produced by this substitution.
s=re.sub(r"(?m)^([ \t]+)$","",s)
once("    param = GUEST_PTR(param, CellPadActParam*);\n    if (port_no < PAD_MAX_HOST_PORTS)",'''#ifdef __SWITCH__
    // No native vibration path yet. Do not launch a dummy rumble worker.
    return CELL_PAD_ERROR_INVALID_PARAMETER;
#endif
    param = GUEST_PTR(param, CellPadActParam*);
    if (port_no < PAD_MAX_HOST_PORTS)''')
p.write_text(s)
print("Native Npad reader overlay applied; motion and vibration not advertised.")
