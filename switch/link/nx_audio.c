#include <switch.h>
#include "nx_audio.h"
#include <stdio.h>
#include <string.h>
// Eight fixed, page-aligned, separately owned buffers. Never overwrite queued
// PCM. Upstream mixer is the only producer; init/exit bracket its lifetime.
enum { N=8, FRAMES=256 };
static _Alignas(4096) int16_t samples[N][2048];
static AudioOutBuffer buffers[N];
static unsigned busy[N];
static int live;
static int reap(void)
{
    if(!live)return 0;
    for(unsigned n=0;n<N;++n){
        AudioOutBuffer* b=NULL;u32 count=0;
        Result rc=audoutGetReleasedAudioOutBuffer(&b,&count);
        if(R_FAILED(rc)){fprintf(stderr,"[NX audio] release query failed %08x\n",(unsigned)rc);return -1;}
        if(!count)break;
        unsigned found=0;
        for(unsigned i=0;i<N;++i)if(b==&buffers[i]){busy[i]=0;found=1;break;}
        if(!found)return -1;
    }
    int q=0;for(unsigned i=0;i<N;++i)q+=busy[i]!=0;
    return q;
}
int nx_audio_init(void)
{
    if(live)return 0;
    Result rc=audoutInitialize();
    if(R_FAILED(rc))return -1;
    if(audoutGetSampleRate()!=48000||audoutGetChannelCount()!=2||
       audoutGetPcmFormat()!=PcmFormat_Int16){audoutExit();return -1;}
    memset(busy,0,sizeof busy);memset(buffers,0,sizeof buffers);
    for(unsigned i=0;i<N;++i){
        buffers[i].buffer=samples[i];buffers[i].buffer_size=sizeof samples[i];
        buffers[i].data_size=FRAMES*2*sizeof(int16_t);
    }
    rc=audoutStartAudioOut();
    if(R_FAILED(rc)){audoutExit();return -1;}
    live=1;fprintf(stderr,"[NX audio] audout 48000 Hz stereo PCM16\n");return 0;
}
void nx_audio_shutdown(void)
{
    if(!live)return;
    Result rc=audoutStopAudioOut();
    if(R_FAILED(rc))fprintf(stderr,"[NX audio] stop failed %08x\n",(unsigned)rc);
    audoutExit();live=0;
}
int nx_audio_queued(void)
{
    if(!live)return -1;
    int n=reap();return n<0?-1:n*FRAMES;
}
int nx_audio_submit(const float* stereo,uint32_t frames,int mute)
{
    if(!live||!stereo||frames!=FRAMES||reap()<0)return -1;
    unsigned i=0;while(i<N&&busy[i])++i;
    if(i==N)return 0;
    for(unsigned j=0;j<2*FRAMES;++j){
        float x=mute?0:stereo[j];
        // NaNs become silence, clip before float-to-int conversion.
        if(!(x==x))x=0;
        if(x>1)x=1;if(x<-1)x=-1;
        samples[i][j]=(int16_t)(x*32767.0f);
    }
    armDCacheFlush(samples[i],sizeof samples[i]);
    Result rc=audoutAppendAudioOutBuffer(&buffers[i]);
    if(R_FAILED(rc)){fprintf(stderr,"[NX audio] append failed %08x\n",(unsigned)rc);return -1;}
    busy[i]=1;return 1;
}
