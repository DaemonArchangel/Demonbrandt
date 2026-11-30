#include <switch.h>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
namespace { FILE* file=nullptr; }
extern "C" int nx_vm_test(void);
extern "C" void nx_log(const char* fmt,...){
    va_list a,b;va_start(a,fmt);va_copy(b,a);std::vprintf(fmt,a);
    if(file){std::vfprintf(file,fmt,b);std::fflush(file);}
    va_end(b);va_end(a);consoleUpdate(nullptr);
}
int main(){
    consoleInit(nullptr);file=std::fopen("sdmc:/switch/demonbrandt-pair.log","w");
    bool logging=file!=nullptr;
    nx_log("Demonbrandt M2b4 | concurrent SPU atomic core\ncompiler=%s applet=%d log=%s\n",__VERSION__,int(appletGetAppletType()),logging?"PASS":"FAIL");
    unsetenv("PS3_LOCAL_MB");unsetenv("PS3_SYSMEM_MB");unsetenv("PS3_SYSMEM_HIGH_MB");
    bool locked=setenv("SPU_GETLLAR_SEQ","0",1)==0;
    nx_log("GETLLAR_LOCKED_MODE=%s\n",locked?"PASS":"FAIL");
    bool pass=logging&&locked&&nx_vm_test();
    nx_log("M2B4_PAIR_RESULT=%s\nTwo native workers, locked snapshots, fixed shared line; no full channels, lock-free race validation, SPURS, GPU or game.\nPress + to exit.\n",pass?"PASS":"FAIL");
    if(file){std::fclose(file);file=nullptr;}
    PadState pad{};padConfigureInput(1,HidNpadStyleSet_NpadStandard);padInitializeDefault(&pad);
    while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_Plus)break;consoleUpdate(nullptr);}
    consoleExit(nullptr);return pass?0:1;
}
