// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone NXVK capability gate, not linked to Demonbrandt runtime.
#include "nvk_harness.h"
#include <inttypes.h>
static int check(const char* n,int pass){LOG("%s=%s",n,pass?"PASS":"FAIL");return pass;}
int main(void){
    nvk_log_open("sdmc:/switch/demonbrandt-gpu.log");
    if(!g_nvk_log)return 1;
    LOG("Demonbrandt M0.2 | NXVK 26.2.2 capability gate");
    LOG("compiler=%s applet=%d",__VERSION__,(int)appletGetAppletType());
    struct nvk_ctx c={0};
    int ok=check("NVK_BRINGUP",nvk_bringup(&c,NULL,0)==VK_SUCCESS);
    if(!ok)goto done;
    LOAD_INST(&c, GetPhysicalDeviceFeatures2);
    LOAD_INST(&c, GetPhysicalDeviceQueueFamilyProperties);
    LOAD_INST(&c, CreateDevice);
    if(!check("FEATURE_ENTRYPOINTS",GetPhysicalDeviceFeatures2&&GetPhysicalDeviceQueueFamilyProperties&&CreateDevice)){ok=0;goto done;}
    VkPhysicalDeviceVulkan13Features f13={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,.pNext=&f13};
    VkPhysicalDeviceFeatures2 f2={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,.pNext=&f12};
    GetPhysicalDeviceFeatures2(c.phys,&f2);
    ok &= check("API_1_3",c.props.apiVersion>=VK_API_VERSION_1_3);
    ok &= check("TIMELINE_SEMAPHORE",f12.timelineSemaphore);
    ok &= check("DESCRIPTOR_PARTIALLY_BOUND",f12.descriptorBindingPartiallyBound);
    ok &= check("DESCRIPTOR_UPDATE_UNUSED_PENDING",f12.descriptorBindingUpdateUnusedWhilePending);
    ok &= check("DYNAMIC_RENDERING",f13.dynamicRendering);
    ok &= check("SYNCHRONIZATION2",f13.synchronization2);
    uint32_t n=0,qfi=UINT32_MAX;
    GetPhysicalDeviceQueueFamilyProperties(c.phys,&n,NULL);
    VkQueueFamilyProperties q[16]={0};if(n>16)n=16;
    GetPhysicalDeviceQueueFamilyProperties(c.phys,&n,q);
    for(uint32_t i=0;i<n;++i){
        LOG("queue[%u] flags=%x count=%u",i,q[i].queueFlags,q[i].queueCount);
        if(qfi==UINT32_MAX&&q[i].queueCount&&(q[i].queueFlags&(VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT))==(VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT))qfi=i;
    }
    ok &= check("GRAPHICS_COMPUTE_QUEUE",qfi!=UINT32_MAX);
    LOG("optional BC=%u geometry=%u depthClamp=%u anisotropy=%u independentBlend=%u clipDistance=%u fragmentStores=%u float16=%u",
        f2.features.textureCompressionBC,f2.features.geometryShader,f2.features.depthClamp,f2.features.samplerAnisotropy,f2.features.independentBlend,f2.features.shaderClipDistance,f2.features.fragmentStoresAndAtomics,f12.shaderFloat16);
    LOG("limits image2D=%u colorAttachments=%u pushConstants=%u storageRange=%u",
        c.props.limits.maxImageDimension2D,c.props.limits.maxColorAttachments,c.props.limits.maxPushConstantsSize,c.props.limits.maxStorageBufferRange);
    for(uint32_t i=0;i<c.memp.memoryHeapCount;++i)LOG("heap[%u] bytes=%" PRIu64 " flags=%x",i,(uint64_t)c.memp.memoryHeaps[i].size,c.memp.memoryHeaps[i].flags);
    for(uint32_t i=0;i<c.memp.memoryTypeCount;++i)LOG("memory_type[%u] heap=%u flags=%x",i,c.memp.memoryTypes[i].heapIndex,c.memp.memoryTypes[i].propertyFlags);
    if(!ok)goto done;
    // Recreate the basic harness device enabling exactly the HAL hard gates.
    LOAD_DEV(&c, DestroyDevice);
    if(!check("DEVICE_DESTROY_ENTRYPOINT",DestroyDevice!=NULL)){ok=0;goto done;}
    DestroyDevice(c.dev,NULL);c.dev=VK_NULL_HANDLE;c.queue=VK_NULL_HANDLE;
    VkPhysicalDeviceVulkan13Features e13={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,.dynamicRendering=VK_TRUE,.synchronization2=VK_TRUE};
    VkPhysicalDeviceVulkan12Features e12={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,.pNext=&e13,.timelineSemaphore=VK_TRUE,.descriptorBindingPartiallyBound=VK_TRUE,.descriptorBindingUpdateUnusedWhilePending=VK_TRUE};
    float priority=1.0f;
    VkDeviceQueueCreateInfo qi={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=qfi,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.pNext=&e12,.queueCreateInfoCount=1,.pQueueCreateInfos=&qi};
    VkResult r=CreateDevice(c.phys,&di,NULL,&c.dev);
    LOG("HAL feature device result=%d",r);
    if(!check("HAL_FEATURE_DEVICE",r==VK_SUCCESS)){c.dev=VK_NULL_HANDLE;ok=0;goto done;}
    LOAD_DEV(&c, GetDeviceQueue);LOAD_DEV(&c, CreateSemaphore);LOAD_DEV(&c, DestroySemaphore);LOAD_DEV(&c, QueueSubmit2);LOAD_DEV(&c, WaitSemaphores);LOAD_DEV(&c, GetSemaphoreCounterValue);
    if(!check("SYNC_ENTRYPOINTS",GetDeviceQueue&&CreateSemaphore&&DestroySemaphore&&QueueSubmit2&&WaitSemaphores&&GetSemaphoreCounterValue)){ok=0;goto done;}
    GetDeviceQueue(c.dev,qfi,0,&c.queue);
    VkSemaphoreTypeCreateInfo ti={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE,.initialValue=0};
    VkSemaphoreCreateInfo si={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,.pNext=&ti};
    VkSemaphore sem=VK_NULL_HANDLE;
    r=CreateSemaphore(c.dev,&si,NULL,&sem);
    if(!check("TIMELINE_CREATE",r==VK_SUCCESS)){ok=0;goto done;}
    VkSemaphoreSubmitInfo signal={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,.semaphore=sem,.value=1,.stageMask=VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
    VkSubmitInfo2 submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO_2,.signalSemaphoreInfoCount=1,.pSignalSemaphoreInfos=&signal};
    r=QueueSubmit2(c.queue,1,&submit,VK_NULL_HANDLE);
    ok &= check("SUBMIT2",r==VK_SUCCESS);
    uint64_t value=1,actual=0;
    VkSemaphoreWaitInfo wi={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,.semaphoreCount=1,.pSemaphores=&sem,.pValues=&value};
    r=ok?WaitSemaphores(c.dev,&wi,5000000000ULL):VK_ERROR_INITIALIZATION_FAILED;
    ok &= check("TIMELINE_WAIT",r==VK_SUCCESS);
    ok &= check("TIMELINE_COUNTER",GetSemaphoreCounterValue(c.dev,sem,&actual)==VK_SUCCESS&&actual>=1);
    LOG("timeline counter=%" PRIu64,actual);
    if(ok)DestroySemaphore(c.dev,sem,NULL);
    // On failed wait, don't call blocking device-idle or destroy in-flight resources.
    if(!ok){LOG("M02_GPU_CAPS_RESULT=FAIL");fclose(g_nvk_log);return 1;}
done:
    nvk_teardown(&c);
    LOG("M02_GPU_CAPS_RESULT=%s",ok?"PASS":"FAIL");
    fclose(g_nvk_log);
    return ok?0:1;
}
