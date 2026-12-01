#include <switch.h>
#include <cstdio>
#include <cstdarg>
namespace { FILE* file=nullptr; }
extern "C" int nx_checked_copy_test(void);
extern "C" void nx_log(const char* fmt,...){
    va_list a,b;va_start(a,fmt);va_copy(b,a);
    std::vprintf(fmt,a);
    if(file){std::vfprintf(file,fmt,b);std::fflush(file);}
    va_end(b);va_end(a);consoleUpdate(nullptr);
}
int main(){
    consoleInit(nullptr);
    file=std::fopen("sdmc:/switch/demonbrandt-copy.log","w");
    nx_log("M2c5 checked guest copies; compiler=%s applet=%d\n",__VERSION__,int(appletGetAppletType()));
    bool pass=file&&nx_checked_copy_test();
    nx_log("M2C5_COPY_RESULT=%s\nPress + to exit.\n",pass?"PASS":"FAIL");
    if(file){std::fclose(file);file=nullptr;}
    PadState pad{};padConfigureInput(1,HidNpadStyleSet_NpadStandard);padInitializeDefault(&pad);
    while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_Plus)break;consoleUpdate(nullptr);}
    consoleExit(nullptr);return pass?0:1;
}
