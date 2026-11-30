#!/usr/bin/env python3
"""Exact-pin headless HAL overlay; no changes to desktop branches."""
import pathlib,subprocess,sys
root=pathlib.Path(sys.argv[1])
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
def edit(path,changes):
    p=root/path
    s=p.read_text()
    for old,new in changes:
        assert s.count(old)==1,(path,old,s.count(old))
        s=s.replace(old,new,1)
    p.write_text(s)
edit("third_party/volk/volk.c",[
    ("#else\n#\tinclude <dlfcn.h>\n#endif","#elif !defined(__SWITCH__)\n#\tinclude <dlfcn.h>\n#endif"),
    ("VkResult volkInitialize(void)\n{\n#if defined(_WIN32)","""#ifdef __SWITCH__
extern VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance,const char*);
#endif
VkResult volkInitialize(void)
{
#if defined(__SWITCH__)
    volkInitializeCustom(vk_icdGetInstanceProcAddr);
    return vkCreateInstance && vkEnumerateInstanceExtensionProperties ? VK_SUCCESS : VK_ERROR_INITIALIZATION_FAILED;
#else
#if defined(_WIN32)"""),
    ("\tloadedModule = module;\n\tvolkGenLoadLoader(NULL, vkGetInstanceProcAddrStub);\n\n\treturn VK_SUCCESS;\n}","\tloadedModule = module;\n\tvolkGenLoadLoader(NULL, vkGetInstanceProcAddrStub);\n\n\treturn VK_SUCCESS;\n#endif\n}"),
    ("#else\n\t\tdlclose(loadedModule);\n#endif","#elif !defined(__SWITCH__)\n\t\tdlclose(loadedModule);\n#endif"),
])
edit("libs/video/gpu/gpu_vk_swap.c",[
    ("#include <SDL3/SDL.h>\n#include <SDL3/SDL_vulkan.h>","#ifndef __SWITCH__\n#include <SDL3/SDL.h>\n#include <SDL3/SDL_vulkan.h>\n#endif"),
    ("#ifdef _WIN32\n    static const char* const k[]", "#if defined(__SWITCH__)\n    static const char* const k[] = {NULL}; /* intentionally headless */\n#elif defined(_WIN32)\n    static const char* const k[]"),
    ("#else\n    const SDL_DisplayMode* dm", "#elif defined(__SWITCH__)\n    (void)window; /* no display in this test */\n#else\n    const SDL_DisplayMode* dm"),
    ("#else\n    if (!SDL_Vulkan_CreateSurface", "#elif defined(__SWITCH__)\n    (void)dd; (void)window; return VK_NULL_HANDLE;\n#else\n    if (!SDL_Vulkan_CreateSurface"),
])
print("Headless static-ICD HAL overlay applied; no SDL or dynamic loader on NX.")
