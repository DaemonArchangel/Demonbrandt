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
