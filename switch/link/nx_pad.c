// Keep libnx's types separate from guest PS3 typedefs.
#include <switch.h>
#include <pthread.h>
#include <string.h>
#include "nx_pad.h"
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static PadState pads[4];
static int configured;
int nx_pad_read(unsigned index,nx_pad_sample* out)
{
    if(!out||index>=4)return 0;
    memset(out,0,sizeof *out);
    pthread_mutex_lock(&lock);
    if(!configured){
        padConfigureInput(4,HidNpadStyleSet_NpadFullCtrl);
        padInitializeDefault(&pads[0]);
        padInitialize(&pads[1],HidNpadIdType_No2);
        padInitialize(&pads[2],HidNpadIdType_No3);
        padInitialize(&pads[3],HidNpadIdType_No4);
        configured=1;
    }
    PadState* p=&pads[index];
    padUpdate(p);
    int connected=padIsConnected(p);
    if(connected){
        uint64_t b=padGetButtons(p);
        // Match physical PS3 button positions, not Nintendo letter labels.
        static const uint64_t keys[16]={
            HidNpadButton_Minus,HidNpadButton_StickL,HidNpadButton_StickR,HidNpadButton_Plus,
            HidNpadButton_Up,HidNpadButton_Right,HidNpadButton_Down,HidNpadButton_Left,
            HidNpadButton_ZL,HidNpadButton_ZR,HidNpadButton_L,HidNpadButton_R,
            HidNpadButton_X,HidNpadButton_A,HidNpadButton_B,HidNpadButton_Y
        };
        for(unsigned i=0;i<16;++i)if(b&keys[i])out->buttons|=(uint16_t)(1u<<i);
        HidAnalogStickState l=padGetStickPos(p,0),r=padGetStickPos(p,1);
        out->lx=l.x;out->ly=-l.y;out->rx=r.x;out->ry=-r.y;
    }
    pthread_mutex_unlock(&lock);
    return connected;
}
