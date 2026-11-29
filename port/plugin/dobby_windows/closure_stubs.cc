// DobbyInstrument's closure trampolines: Dobby's assembly for them is GAS, which clang-cl does not assemble, so
// it is not built. DobbyHook never calls them; the plugin interface has no DobbyInstrument.
#include <stdlib.h>
extern "C" void closure_trampoline_asm() { abort(); }
extern "C" void closure_trampoline_asm_end() { abort(); }
extern "C" void closure_bridge_asm() { abort(); }
