/* PES6PORT — GE rasterization on the GPU through Vulkan (docs/43-vulkan.md, phase 1).
 *
 * The same job and the same interface as ge_gl.c: this file is #included by ge.c (instead of ge_gl.c
 * when the host defines PES6_USE_VK) and keeps the function names pes6_ge_gl_*, so ge.c and the hosts
 * change as little as possible. The front half -- gl_draw: vertices, state, command merging, the
 * widescreen stretch, gl_settle_opaque -- is the one of ge_gl.c unchanged. The back half is Vulkan:
 *
 *   targets     a VkImage (RGBA8) + a D16 depth image + a framebuffer per guest framebuffer address; one
 *               render pass (LOAD/STORE) for all of them; a pass per run of commands on one target
 *   pipelines   made on demand, keyed by blend / depth / mask / shader variant; viewport, scissor and the
 *               blend constant are dynamic. ATEST and FAST_MOD are specialization constants.
 *   textures    decoded on the CPU as in the GL path, one VkImage each, 4 descriptor sets (the 4 samplers)
 *   frames      two slots, each with a command pool, a vertex buffer and a fence; flush records and submits
 *   present     vkCmdBlitImage from the target to the swapchain image (letterboxed, filtered)
 *
 * Differences that matter: depth is 0..1 (the vertex shader divides by 65535), +y goes down the picture so
 * nothing is flipped, a scissor's origin is the top left. Shaders: shaders/ge.vert, ge.frag, compiled with
 * glslc into ge_vk_spv.h (tools/spv2c.py; runtime/android/CMakeLists.txt).
 *
 * Mid-frame uploads (a new texture, a new target, a read-back) flush and wait for the queue: simple and
 * correct first; making them asynchronous is a later phase.
 */
#if defined(__ANDROID__) || defined(PES6_VK_HEADLESS)      /* headless tests: only for the surface types */
#define VK_USE_PLATFORM_ANDROID_KHR 1
#endif
#define VK_NO_PROTOTYPES 1
#include <stdatomic.h>
#include <time.h>
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pthread.h>
#ifdef __ANDROID__
#include <android/native_window.h>
#endif
#include "ge_vk_spv.h"

/* Vulkan is resolved at run time through the system's libvulkan.so: every call below is a function
 * pointer with the usual name. The port does not load third-party drivers (decision 11/12/2026). */
static PFN_vkAcquireNextImageKHR pf_vkAcquireNextImageKHR;
static PFN_vkCreatePipelineCache pf_vkCreatePipelineCache;
static PFN_vkGetPipelineCacheData pf_vkGetPipelineCacheData;
static PFN_vkDestroyPipelineCache pf_vkDestroyPipelineCache;
static PFN_vkAllocateCommandBuffers pf_vkAllocateCommandBuffers;
static PFN_vkAllocateDescriptorSets pf_vkAllocateDescriptorSets;
static PFN_vkFreeDescriptorSets pf_vkFreeDescriptorSets;
static PFN_vkCreateQueryPool pf_vkCreateQueryPool;
static PFN_vkCmdResetQueryPool pf_vkCmdResetQueryPool;
static PFN_vkCmdWriteTimestamp pf_vkCmdWriteTimestamp;
static PFN_vkGetQueryPoolResults pf_vkGetQueryPoolResults;
static unsigned g_perf_idle;                /* vkQueueWaitIdle, para [vkperf] */
static PFN_vkAllocateMemory pf_vkAllocateMemory;
static PFN_vkBeginCommandBuffer pf_vkBeginCommandBuffer;
static PFN_vkBindBufferMemory pf_vkBindBufferMemory;
static PFN_vkBindImageMemory pf_vkBindImageMemory;
static PFN_vkCmdBeginRenderPass pf_vkCmdBeginRenderPass;
static PFN_vkCmdBindDescriptorSets pf_vkCmdBindDescriptorSets;
static PFN_vkCmdBindPipeline pf_vkCmdBindPipeline;
static PFN_vkCmdBindVertexBuffers pf_vkCmdBindVertexBuffers;
static PFN_vkCmdBlitImage pf_vkCmdBlitImage;
static PFN_vkCmdClearAttachments pf_vkCmdClearAttachments;
static PFN_vkCmdClearColorImage pf_vkCmdClearColorImage;
static PFN_vkCmdClearDepthStencilImage pf_vkCmdClearDepthStencilImage;
static PFN_vkCmdCopyBufferToImage pf_vkCmdCopyBufferToImage;
static PFN_vkCmdCopyImageToBuffer pf_vkCmdCopyImageToBuffer;
static PFN_vkCmdDraw pf_vkCmdDraw;
static PFN_vkCmdDrawIndexed pf_vkCmdDrawIndexed;
static PFN_vkCmdDispatch pf_vkCmdDispatch;
static PFN_vkDestroyShaderModule pf_vkDestroyShaderModule;
static PFN_vkCreateComputePipelines pf_vkCreateComputePipelines;
static PFN_vkCmdBindIndexBuffer pf_vkCmdBindIndexBuffer;
static PFN_vkCmdEndRenderPass pf_vkCmdEndRenderPass;
static PFN_vkCmdPipelineBarrier pf_vkCmdPipelineBarrier;
static PFN_vkCmdPushConstants pf_vkCmdPushConstants;
static PFN_vkCmdSetBlendConstants pf_vkCmdSetBlendConstants;
static PFN_vkCmdSetScissor pf_vkCmdSetScissor;
static PFN_vkCmdSetViewport pf_vkCmdSetViewport;
static PFN_vkCreateAndroidSurfaceKHR pf_vkCreateAndroidSurfaceKHR;
static PFN_vkCreateBuffer pf_vkCreateBuffer;
static PFN_vkCreateCommandPool pf_vkCreateCommandPool;
static PFN_vkCreateDescriptorPool pf_vkCreateDescriptorPool;
static PFN_vkCreateDescriptorSetLayout pf_vkCreateDescriptorSetLayout;
static PFN_vkCreateDevice pf_vkCreateDevice;
static PFN_vkCreateFence pf_vkCreateFence;
static PFN_vkCreateFramebuffer pf_vkCreateFramebuffer;
static PFN_vkCreateGraphicsPipelines pf_vkCreateGraphicsPipelines;
static PFN_vkCreateImage pf_vkCreateImage;
static PFN_vkCreateImageView pf_vkCreateImageView;
static PFN_vkCreateInstance pf_vkCreateInstance;
static PFN_vkCreatePipelineLayout pf_vkCreatePipelineLayout;
static PFN_vkCreateRenderPass pf_vkCreateRenderPass;
static PFN_vkCreateSampler pf_vkCreateSampler;
static PFN_vkCreateSemaphore pf_vkCreateSemaphore;
static PFN_vkCreateShaderModule pf_vkCreateShaderModule;
static PFN_vkCreateSwapchainKHR pf_vkCreateSwapchainKHR;
static PFN_vkDestroyBuffer pf_vkDestroyBuffer;
static PFN_vkDestroyFramebuffer pf_vkDestroyFramebuffer;
static PFN_vkDestroyImage pf_vkDestroyImage;
static PFN_vkDestroyImageView pf_vkDestroyImageView;
static PFN_vkDestroyInstance pf_vkDestroyInstance;
static PFN_vkDestroyPipeline pf_vkDestroyPipeline;
static PFN_vkDestroyRenderPass pf_vkDestroyRenderPass;
static PFN_vkDestroySampler pf_vkDestroySampler;
static PFN_vkDestroySemaphore pf_vkDestroySemaphore;
static PFN_vkDestroySurfaceKHR pf_vkDestroySurfaceKHR;
static PFN_vkDestroySwapchainKHR pf_vkDestroySwapchainKHR;
static PFN_vkDeviceWaitIdle pf_vkDeviceWaitIdle;
static PFN_vkEndCommandBuffer pf_vkEndCommandBuffer;
static PFN_vkEnumeratePhysicalDevices pf_vkEnumeratePhysicalDevices;
static PFN_vkFreeCommandBuffers pf_vkFreeCommandBuffers;
static PFN_vkFreeMemory pf_vkFreeMemory;
static PFN_vkGetBufferMemoryRequirements pf_vkGetBufferMemoryRequirements;
static PFN_vkGetDeviceQueue pf_vkGetDeviceQueue;
static PFN_vkGetImageMemoryRequirements pf_vkGetImageMemoryRequirements;
static PFN_vkGetPhysicalDeviceFeatures pf_vkGetPhysicalDeviceFeatures;
static PFN_vkGetPhysicalDeviceMemoryProperties pf_vkGetPhysicalDeviceMemoryProperties;
static PFN_vkGetPhysicalDeviceProperties pf_vkGetPhysicalDeviceProperties;
static PFN_vkGetPhysicalDeviceQueueFamilyProperties pf_vkGetPhysicalDeviceQueueFamilyProperties;
static PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR pf_vkGetPhysicalDeviceSurfaceCapabilitiesKHR;
static PFN_vkGetPhysicalDeviceSurfaceFormatsKHR pf_vkGetPhysicalDeviceSurfaceFormatsKHR;
static PFN_vkGetPhysicalDeviceSurfacePresentModesKHR pf_vkGetPhysicalDeviceSurfacePresentModesKHR;
static PFN_vkGetPhysicalDeviceSurfaceSupportKHR pf_vkGetPhysicalDeviceSurfaceSupportKHR;
static PFN_vkGetSwapchainImagesKHR pf_vkGetSwapchainImagesKHR;
static PFN_vkMapMemory pf_vkMapMemory;
static PFN_vkQueuePresentKHR pf_vkQueuePresentKHR;
static PFN_vkQueueSubmit pf_vkQueueSubmit;
static PFN_vkQueueWaitIdle pf_vkQueueWaitIdle;
static PFN_vkResetCommandPool pf_vkResetCommandPool;
static PFN_vkResetCommandBuffer pf_vkResetCommandBuffer;
static PFN_vkResetFences pf_vkResetFences;
static PFN_vkUnmapMemory pf_vkUnmapMemory;
static PFN_vkUpdateDescriptorSets pf_vkUpdateDescriptorSets;
static PFN_vkWaitForFences pf_vkWaitForFences;
#define vkAcquireNextImageKHR pf_vkAcquireNextImageKHR
#define vkCreatePipelineCache pf_vkCreatePipelineCache
#define vkGetPipelineCacheData pf_vkGetPipelineCacheData
#define vkDestroyPipelineCache pf_vkDestroyPipelineCache
#define vkAllocateCommandBuffers pf_vkAllocateCommandBuffers
#define vkAllocateDescriptorSets pf_vkAllocateDescriptorSets
#define vkFreeDescriptorSets pf_vkFreeDescriptorSets
#define vkCreateQueryPool pf_vkCreateQueryPool
#define vkCmdResetQueryPool pf_vkCmdResetQueryPool
#define vkCmdWriteTimestamp pf_vkCmdWriteTimestamp
#define vkGetQueryPoolResults pf_vkGetQueryPoolResults
#define vkAllocateMemory pf_vkAllocateMemory
#define vkBeginCommandBuffer pf_vkBeginCommandBuffer
#define vkBindBufferMemory pf_vkBindBufferMemory
#define vkBindImageMemory pf_vkBindImageMemory
#define vkCmdBeginRenderPass pf_vkCmdBeginRenderPass
#define vkCmdBindDescriptorSets pf_vkCmdBindDescriptorSets
#define vkCmdBindPipeline pf_vkCmdBindPipeline
#define vkCmdBindVertexBuffers pf_vkCmdBindVertexBuffers
#define vkCmdBlitImage pf_vkCmdBlitImage
#define vkCmdClearAttachments pf_vkCmdClearAttachments
#define vkCmdClearColorImage pf_vkCmdClearColorImage
#define vkCmdClearDepthStencilImage pf_vkCmdClearDepthStencilImage
#define vkCmdCopyBufferToImage pf_vkCmdCopyBufferToImage
#define vkCmdCopyImageToBuffer pf_vkCmdCopyImageToBuffer
#define vkCmdDraw pf_vkCmdDraw
#define vkCmdDrawIndexed pf_vkCmdDrawIndexed
#define vkCmdDispatch pf_vkCmdDispatch
#define vkDestroyShaderModule pf_vkDestroyShaderModule
#define vkCreateComputePipelines pf_vkCreateComputePipelines
#define vkCmdBindIndexBuffer pf_vkCmdBindIndexBuffer
#define vkCmdEndRenderPass pf_vkCmdEndRenderPass
#define vkCmdPipelineBarrier pf_vkCmdPipelineBarrier
#define vkCmdPushConstants pf_vkCmdPushConstants
#define vkCmdSetBlendConstants pf_vkCmdSetBlendConstants
#define vkCmdSetScissor pf_vkCmdSetScissor
#define vkCmdSetViewport pf_vkCmdSetViewport
#define vkCreateAndroidSurfaceKHR pf_vkCreateAndroidSurfaceKHR
#define vkCreateBuffer pf_vkCreateBuffer
#define vkCreateCommandPool pf_vkCreateCommandPool
#define vkCreateDescriptorPool pf_vkCreateDescriptorPool
#define vkCreateDescriptorSetLayout pf_vkCreateDescriptorSetLayout
#define vkCreateDevice pf_vkCreateDevice
#define vkCreateFence pf_vkCreateFence
#define vkCreateFramebuffer pf_vkCreateFramebuffer
#define vkCreateGraphicsPipelines pf_vkCreateGraphicsPipelines
#define vkCreateImage pf_vkCreateImage
#define vkCreateImageView pf_vkCreateImageView
#define vkCreateInstance pf_vkCreateInstance
#define vkCreatePipelineLayout pf_vkCreatePipelineLayout
#define vkCreateRenderPass pf_vkCreateRenderPass
#define vkCreateSampler pf_vkCreateSampler
#define vkCreateSemaphore pf_vkCreateSemaphore
#define vkCreateShaderModule pf_vkCreateShaderModule
#define vkCreateSwapchainKHR pf_vkCreateSwapchainKHR
#define vkDestroyBuffer pf_vkDestroyBuffer
#define vkDestroyFramebuffer pf_vkDestroyFramebuffer
#define vkDestroyImage pf_vkDestroyImage
#define vkDestroyImageView pf_vkDestroyImageView
#define vkDestroyInstance pf_vkDestroyInstance
#define vkDestroyPipeline pf_vkDestroyPipeline
#define vkDestroyRenderPass pf_vkDestroyRenderPass
#define vkDestroySampler pf_vkDestroySampler
#define vkDestroySemaphore pf_vkDestroySemaphore
#define vkDestroySurfaceKHR pf_vkDestroySurfaceKHR
#define vkDestroySwapchainKHR pf_vkDestroySwapchainKHR
#define vkDeviceWaitIdle pf_vkDeviceWaitIdle
#define vkEndCommandBuffer pf_vkEndCommandBuffer
#define vkEnumeratePhysicalDevices pf_vkEnumeratePhysicalDevices
#define vkFreeCommandBuffers pf_vkFreeCommandBuffers
#define vkFreeMemory pf_vkFreeMemory
#define vkGetBufferMemoryRequirements pf_vkGetBufferMemoryRequirements
#define vkGetDeviceQueue pf_vkGetDeviceQueue
#define vkGetImageMemoryRequirements pf_vkGetImageMemoryRequirements
#define vkGetPhysicalDeviceFeatures pf_vkGetPhysicalDeviceFeatures
#define vkGetPhysicalDeviceMemoryProperties pf_vkGetPhysicalDeviceMemoryProperties
#define vkGetPhysicalDeviceProperties pf_vkGetPhysicalDeviceProperties
#define vkGetPhysicalDeviceQueueFamilyProperties pf_vkGetPhysicalDeviceQueueFamilyProperties
#define vkGetPhysicalDeviceSurfaceCapabilitiesKHR pf_vkGetPhysicalDeviceSurfaceCapabilitiesKHR
#define vkGetPhysicalDeviceSurfaceFormatsKHR pf_vkGetPhysicalDeviceSurfaceFormatsKHR
#define vkGetPhysicalDeviceSurfacePresentModesKHR pf_vkGetPhysicalDeviceSurfacePresentModesKHR
#define vkGetPhysicalDeviceSurfaceSupportKHR pf_vkGetPhysicalDeviceSurfaceSupportKHR
#define vkGetSwapchainImagesKHR pf_vkGetSwapchainImagesKHR
#define vkMapMemory pf_vkMapMemory
#define vkQueuePresentKHR pf_vkQueuePresentKHR
#define vkQueueSubmit pf_vkQueueSubmit
#define vkQueueWaitIdle(q) (g_perf_idle++, pf_vkQueueWaitIdle(q))
#define vkResetCommandPool pf_vkResetCommandPool
#define vkResetCommandBuffer pf_vkResetCommandBuffer
#define vkResetFences pf_vkResetFences
#define vkUnmapMemory pf_vkUnmapMemory
#define vkUpdateDescriptorSets pf_vkUpdateDescriptorSets
#define vkWaitForFences pf_vkWaitForFences
static PFN_vkGetInstanceProcAddr pf_gipa;
/* The system's Vulkan loader. PES6_VK_LIB allows forcing another loader (e.g. Android's in Termux). */
static int vk_open(void) {
    const char *lib = getenv("PES6_VK_LIB");
    void *h = dlopen(lib && *lib ? lib : "libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "ge_vk: %s not found\n", lib && *lib ? lib : "libvulkan.so"); return -1; }
    pf_gipa = (PFN_vkGetInstanceProcAddr)dlsym(h, "vkGetInstanceProcAddr");
    if (!pf_gipa) return -1;
    pf_vkCreateInstance = (PFN_vkCreateInstance)pf_gipa(NULL, "vkCreateInstance");
    return pf_vkCreateInstance ? 0 : -1;
}

static void vk_resolve(VkInstance inst) {
    pf_vkAcquireNextImageKHR = (PFN_vkAcquireNextImageKHR)pf_gipa(inst, "vkAcquireNextImageKHR");
    pf_vkCreatePipelineCache = (PFN_vkCreatePipelineCache)pf_gipa(inst, "vkCreatePipelineCache");
    pf_vkGetPipelineCacheData = (PFN_vkGetPipelineCacheData)pf_gipa(inst, "vkGetPipelineCacheData");
    pf_vkDestroyPipelineCache = (PFN_vkDestroyPipelineCache)pf_gipa(inst, "vkDestroyPipelineCache");
    pf_vkAllocateCommandBuffers = (PFN_vkAllocateCommandBuffers)pf_gipa(inst, "vkAllocateCommandBuffers");
    pf_vkAllocateDescriptorSets = (PFN_vkAllocateDescriptorSets)pf_gipa(inst, "vkAllocateDescriptorSets");
    pf_vkFreeDescriptorSets = (PFN_vkFreeDescriptorSets)pf_gipa(inst, "vkFreeDescriptorSets");
    pf_vkCreateQueryPool = (PFN_vkCreateQueryPool)pf_gipa(inst, "vkCreateQueryPool");
    pf_vkCmdResetQueryPool = (PFN_vkCmdResetQueryPool)pf_gipa(inst, "vkCmdResetQueryPool");
    pf_vkCmdWriteTimestamp = (PFN_vkCmdWriteTimestamp)pf_gipa(inst, "vkCmdWriteTimestamp");
    pf_vkGetQueryPoolResults = (PFN_vkGetQueryPoolResults)pf_gipa(inst, "vkGetQueryPoolResults");
    pf_vkAllocateMemory = (PFN_vkAllocateMemory)pf_gipa(inst, "vkAllocateMemory");
    pf_vkBeginCommandBuffer = (PFN_vkBeginCommandBuffer)pf_gipa(inst, "vkBeginCommandBuffer");
    pf_vkBindBufferMemory = (PFN_vkBindBufferMemory)pf_gipa(inst, "vkBindBufferMemory");
    pf_vkBindImageMemory = (PFN_vkBindImageMemory)pf_gipa(inst, "vkBindImageMemory");
    pf_vkCmdBeginRenderPass = (PFN_vkCmdBeginRenderPass)pf_gipa(inst, "vkCmdBeginRenderPass");
    pf_vkCmdBindDescriptorSets = (PFN_vkCmdBindDescriptorSets)pf_gipa(inst, "vkCmdBindDescriptorSets");
    pf_vkCmdBindPipeline = (PFN_vkCmdBindPipeline)pf_gipa(inst, "vkCmdBindPipeline");
    pf_vkCmdBindVertexBuffers = (PFN_vkCmdBindVertexBuffers)pf_gipa(inst, "vkCmdBindVertexBuffers");
    pf_vkCmdBlitImage = (PFN_vkCmdBlitImage)pf_gipa(inst, "vkCmdBlitImage");
    pf_vkCmdClearAttachments = (PFN_vkCmdClearAttachments)pf_gipa(inst, "vkCmdClearAttachments");
    pf_vkCmdClearColorImage = (PFN_vkCmdClearColorImage)pf_gipa(inst, "vkCmdClearColorImage");
    pf_vkCmdClearDepthStencilImage = (PFN_vkCmdClearDepthStencilImage)pf_gipa(inst, "vkCmdClearDepthStencilImage");
    pf_vkCmdCopyBufferToImage = (PFN_vkCmdCopyBufferToImage)pf_gipa(inst, "vkCmdCopyBufferToImage");
    pf_vkCmdCopyImageToBuffer = (PFN_vkCmdCopyImageToBuffer)pf_gipa(inst, "vkCmdCopyImageToBuffer");
    pf_vkCmdDraw = (PFN_vkCmdDraw)pf_gipa(inst, "vkCmdDraw");
    pf_vkCmdDrawIndexed = (PFN_vkCmdDrawIndexed)pf_gipa(inst, "vkCmdDrawIndexed");
    pf_vkCmdDispatch = (PFN_vkCmdDispatch)pf_gipa(inst, "vkCmdDispatch");
    pf_vkDestroyShaderModule = (PFN_vkDestroyShaderModule)pf_gipa(inst, "vkDestroyShaderModule");
    pf_vkCreateComputePipelines = (PFN_vkCreateComputePipelines)pf_gipa(inst, "vkCreateComputePipelines");
    pf_vkCmdBindIndexBuffer = (PFN_vkCmdBindIndexBuffer)pf_gipa(inst, "vkCmdBindIndexBuffer");
    pf_vkCmdEndRenderPass = (PFN_vkCmdEndRenderPass)pf_gipa(inst, "vkCmdEndRenderPass");
    pf_vkCmdPipelineBarrier = (PFN_vkCmdPipelineBarrier)pf_gipa(inst, "vkCmdPipelineBarrier");
    pf_vkCmdPushConstants = (PFN_vkCmdPushConstants)pf_gipa(inst, "vkCmdPushConstants");
    pf_vkCmdSetBlendConstants = (PFN_vkCmdSetBlendConstants)pf_gipa(inst, "vkCmdSetBlendConstants");
    pf_vkCmdSetScissor = (PFN_vkCmdSetScissor)pf_gipa(inst, "vkCmdSetScissor");
    pf_vkCmdSetViewport = (PFN_vkCmdSetViewport)pf_gipa(inst, "vkCmdSetViewport");
    pf_vkCreateAndroidSurfaceKHR = (PFN_vkCreateAndroidSurfaceKHR)pf_gipa(inst, "vkCreateAndroidSurfaceKHR");
    pf_vkCreateBuffer = (PFN_vkCreateBuffer)pf_gipa(inst, "vkCreateBuffer");
    pf_vkCreateCommandPool = (PFN_vkCreateCommandPool)pf_gipa(inst, "vkCreateCommandPool");
    pf_vkCreateDescriptorPool = (PFN_vkCreateDescriptorPool)pf_gipa(inst, "vkCreateDescriptorPool");
    pf_vkCreateDescriptorSetLayout = (PFN_vkCreateDescriptorSetLayout)pf_gipa(inst, "vkCreateDescriptorSetLayout");
    pf_vkCreateDevice = (PFN_vkCreateDevice)pf_gipa(inst, "vkCreateDevice");
    pf_vkCreateFence = (PFN_vkCreateFence)pf_gipa(inst, "vkCreateFence");
    pf_vkCreateFramebuffer = (PFN_vkCreateFramebuffer)pf_gipa(inst, "vkCreateFramebuffer");
    pf_vkCreateGraphicsPipelines = (PFN_vkCreateGraphicsPipelines)pf_gipa(inst, "vkCreateGraphicsPipelines");
    pf_vkCreateImage = (PFN_vkCreateImage)pf_gipa(inst, "vkCreateImage");
    pf_vkCreateImageView = (PFN_vkCreateImageView)pf_gipa(inst, "vkCreateImageView");
    pf_vkCreatePipelineLayout = (PFN_vkCreatePipelineLayout)pf_gipa(inst, "vkCreatePipelineLayout");
    pf_vkCreateRenderPass = (PFN_vkCreateRenderPass)pf_gipa(inst, "vkCreateRenderPass");
    pf_vkCreateSampler = (PFN_vkCreateSampler)pf_gipa(inst, "vkCreateSampler");
    pf_vkCreateSemaphore = (PFN_vkCreateSemaphore)pf_gipa(inst, "vkCreateSemaphore");
    pf_vkCreateShaderModule = (PFN_vkCreateShaderModule)pf_gipa(inst, "vkCreateShaderModule");
    pf_vkCreateSwapchainKHR = (PFN_vkCreateSwapchainKHR)pf_gipa(inst, "vkCreateSwapchainKHR");
    pf_vkDestroyBuffer = (PFN_vkDestroyBuffer)pf_gipa(inst, "vkDestroyBuffer");
    pf_vkDestroyFramebuffer = (PFN_vkDestroyFramebuffer)pf_gipa(inst, "vkDestroyFramebuffer");
    pf_vkDestroyImage = (PFN_vkDestroyImage)pf_gipa(inst, "vkDestroyImage");
    pf_vkDestroyImageView = (PFN_vkDestroyImageView)pf_gipa(inst, "vkDestroyImageView");
    pf_vkDestroyInstance = (PFN_vkDestroyInstance)pf_gipa(inst, "vkDestroyInstance");
    pf_vkDestroyPipeline = (PFN_vkDestroyPipeline)pf_gipa(inst, "vkDestroyPipeline");
    pf_vkDestroyRenderPass = (PFN_vkDestroyRenderPass)pf_gipa(inst, "vkDestroyRenderPass");
    pf_vkDestroySampler = (PFN_vkDestroySampler)pf_gipa(inst, "vkDestroySampler");
    pf_vkDestroySemaphore = (PFN_vkDestroySemaphore)pf_gipa(inst, "vkDestroySemaphore");
    pf_vkDestroySurfaceKHR = (PFN_vkDestroySurfaceKHR)pf_gipa(inst, "vkDestroySurfaceKHR");
    pf_vkDestroySwapchainKHR = (PFN_vkDestroySwapchainKHR)pf_gipa(inst, "vkDestroySwapchainKHR");
    pf_vkDeviceWaitIdle = (PFN_vkDeviceWaitIdle)pf_gipa(inst, "vkDeviceWaitIdle");
    pf_vkEndCommandBuffer = (PFN_vkEndCommandBuffer)pf_gipa(inst, "vkEndCommandBuffer");
    pf_vkEnumeratePhysicalDevices = (PFN_vkEnumeratePhysicalDevices)pf_gipa(inst, "vkEnumeratePhysicalDevices");
    pf_vkFreeCommandBuffers = (PFN_vkFreeCommandBuffers)pf_gipa(inst, "vkFreeCommandBuffers");
    pf_vkFreeMemory = (PFN_vkFreeMemory)pf_gipa(inst, "vkFreeMemory");
    pf_vkGetBufferMemoryRequirements = (PFN_vkGetBufferMemoryRequirements)pf_gipa(inst, "vkGetBufferMemoryRequirements");
    pf_vkGetDeviceQueue = (PFN_vkGetDeviceQueue)pf_gipa(inst, "vkGetDeviceQueue");
    pf_vkGetImageMemoryRequirements = (PFN_vkGetImageMemoryRequirements)pf_gipa(inst, "vkGetImageMemoryRequirements");
    pf_vkGetPhysicalDeviceFeatures = (PFN_vkGetPhysicalDeviceFeatures)pf_gipa(inst, "vkGetPhysicalDeviceFeatures");
    pf_vkGetPhysicalDeviceMemoryProperties = (PFN_vkGetPhysicalDeviceMemoryProperties)pf_gipa(inst, "vkGetPhysicalDeviceMemoryProperties");
    pf_vkGetPhysicalDeviceProperties = (PFN_vkGetPhysicalDeviceProperties)pf_gipa(inst, "vkGetPhysicalDeviceProperties");
    pf_vkGetPhysicalDeviceQueueFamilyProperties = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)pf_gipa(inst, "vkGetPhysicalDeviceQueueFamilyProperties");
    pf_vkGetPhysicalDeviceSurfaceCapabilitiesKHR = (PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)pf_gipa(inst, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    pf_vkGetPhysicalDeviceSurfaceFormatsKHR = (PFN_vkGetPhysicalDeviceSurfaceFormatsKHR)pf_gipa(inst, "vkGetPhysicalDeviceSurfaceFormatsKHR");
    pf_vkGetPhysicalDeviceSurfacePresentModesKHR = (PFN_vkGetPhysicalDeviceSurfacePresentModesKHR)pf_gipa(inst, "vkGetPhysicalDeviceSurfacePresentModesKHR");
    pf_vkGetPhysicalDeviceSurfaceSupportKHR = (PFN_vkGetPhysicalDeviceSurfaceSupportKHR)pf_gipa(inst, "vkGetPhysicalDeviceSurfaceSupportKHR");
    pf_vkGetSwapchainImagesKHR = (PFN_vkGetSwapchainImagesKHR)pf_gipa(inst, "vkGetSwapchainImagesKHR");
    pf_vkMapMemory = (PFN_vkMapMemory)pf_gipa(inst, "vkMapMemory");
    pf_vkQueuePresentKHR = (PFN_vkQueuePresentKHR)pf_gipa(inst, "vkQueuePresentKHR");
    pf_vkQueueSubmit = (PFN_vkQueueSubmit)pf_gipa(inst, "vkQueueSubmit");
    pf_vkQueueWaitIdle = (PFN_vkQueueWaitIdle)pf_gipa(inst, "vkQueueWaitIdle");
    pf_vkResetCommandPool = (PFN_vkResetCommandPool)pf_gipa(inst, "vkResetCommandPool");
    pf_vkResetCommandBuffer = (PFN_vkResetCommandBuffer)pf_gipa(inst, "vkResetCommandBuffer");
    pf_vkResetFences = (PFN_vkResetFences)pf_gipa(inst, "vkResetFences");
    pf_vkUnmapMemory = (PFN_vkUnmapMemory)pf_gipa(inst, "vkUnmapMemory");
    pf_vkUpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)pf_gipa(inst, "vkUpdateDescriptorSets");
    pf_vkWaitForFences = (PFN_vkWaitForFences)pf_gipa(inst, "vkWaitForFences");
}

enum {
    GLX_CLEAR    = 1,                /* a frame's full-screen clear is a clear, not a draw */
    GLX_OPAQUE   = 2,                /* draws that can't show through lose blending and alpha test */
    GLX_FAST_MOD = 4,                /* a short shader for the commonest draw */
};
static int g_glx = GLX_CLEAR | GLX_OPAQUE | GLX_FAST_MOD;
/* Vertex ring: a mid-frame wrap waits the GPU (a hitch); growing it does not. Counted for the log. */
static unsigned g_vwrap, g_vgrow;
void pes6_ge_vb_stats(unsigned *wrap, unsigned *grow) { if (wrap) *wrap = g_vwrap; if (grow) *grow = g_vgrow; }
/* Contadores de la ruta P6M (lotes fijos) para el log [p6m] del partido. */
static uint64_t g_vk_p6m_cmds, g_vk_p6m_draws, g_vk_p6m_pipe, g_vk_p6m_set, g_vk_p6m_pc, g_vk_p6m_vbuf;
static uint64_t g_vk_p6m_vp, g_vk_p6m_sc, g_vk_p6m_bc;

#define GL_MAX_TARGETS  8
#define GL_TEX_CACHE    1024
/* Descriptor sets: 24 per texture (clamp u/v, linear; no mips, mips, mips with linear minification), and the pool must also hold the
 * sets of the overlay's picture, the dummy and the font, one group each. It was sized for 1024 + 2, so
 * those three took the headroom and, once a mode had streamed a thousand textures (the Master
 * League: crests, menus), the last ones got no sets at all: vkAllocateDescriptorSets returned
 * VK_ERROR_OUT_OF_POOL_MEMORY and the draws bound set 0, i.e. other pictures (docs/43 §sets). */
#define VK_DS_PER_TEX   24
#define VK_DS_TOTAL     (VK_DS_PER_TEX * (GL_TEX_CACHE + 8))
#define GL_MAX_VERTS    (MAX_VERTS * 10)  /* one frame, as triangles (18 MB) */
/* 10/12/2026: the smaller buffers (2 frames, 8 MB of staging) bought RAM at the price of stalls, and
 * the user prefers smoothness and temperature over memory. Back to three frames in flight (a late
 * frame has one more slot before it waits) and 24 MB of staging per slot (a load does not wrap the
 * ring and wait the queue). The vertex buffer grows on demand (gl_flush), so it is never a wait. */
#define VK_NFRAMES      3
#define VK_TSTAGE_BYTES ((VkDeviceSize)8 << 20)    /* texture staging per frame slot (a big one takes the slow path) */
#define VK_VBUF_BYTES   ((VkDeviceSize)sizeof(gl_vert) * GL_MAX_VERTS)
/* This frame's draws are indexed: a strip's vertex is converted and copied once, not once per
 * triangle. first/count of a command that is not fixed are indices into g_idx. */
static uint32_t *g_idx, g_nidx;
#define VK_MAX_PIPES    4096          /* grown on demand; never wiped (each new one is a compile) */
#define VK_MAX_SC       8
#define OV_STRIDE       40                /* the touch controls' vertex: 10 floats (main.c ov_vert) */

/* The vertex the GPU sees. x/y/z/w are clip space, or the model position (w = 1) with the hardware
 * transform on; wt/nrm are the skinning weights and the model normal for its second stage. */
typedef struct {
    float x, y, z, w, u, v;
    uint32_t col;
    float fog;
    uint8_t wt[8];               /* weights 0..7, 0..255 (PES6_GPU_XFORM=2) */
    int16_t nrm[4];              /* the model normal, 16-bit signed */
} gl_vert;

typedef struct {
    uint32_t addr;
    int valid, w, h;
    int depth_valid;                 /* the depth buffer was stored by the pass before (else it is cleared, not loaded) */
    VkImage color, depth;
    VkDeviceMemory cmem, dmem;
    VkImageView cview, dview;
    VkFramebuffer fb;
    uint64_t drawn_at;
} gl_target;

typedef struct {
    int img_valid;
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkDescriptorSet set[VK_DS_PER_TEX];   /* clamp u, clamp v, linear; + 8 mipmapped, + 16 linear minification */
    int levels;
    int iw, ih;
    uint32_t addr, clut_hash, data_hash;
    int w, h, fmt, bufw, swizzled;
    const uint32_t *repl;
    const uint32_t *hd;
    uint64_t used_at;
    int slab;                        /* 1 + the texture slab holding the image (0: it has its own memory) */
    VkDeviceSize soff, ssize;
    uint64_t queued;                 /* g_flush_seq when a queued draw last used it */
    int opaque;
} gl_tex;

/* Push constants, the state of one draw. `xm`/`gx` are the hardware vertex transform (docs/43):
 * with gx.x != 0 a_pos is a model-space position and the vertex shader multiplies it by xm. */
typedef struct {
    float xf[4], zw[4], ts[4];
    int32_t tm[4], at[4];
    float env2[4];
    uint32_t dither[4];
} vk_pc;
/* What the device takes; == sizeof(vk_pc) unless it is one of the rare ones with 128 bytes. */
static uint32_t g_pc_bytes = sizeof(vk_pc);

typedef struct {
    int blend, eq, src, dst, cmask, ztest, zfunc, zwrite, variant;
} vk_key;

enum { PROG_ATEST = 1, PROG_FAST = 2, PROG_CLIP = 4, PROG_COUNT = 8 };

typedef struct {
    VkCommandPool pool;
    VkFence fence;
    VkBuffer vbuf, stage, tstage;
    VkDeviceMemory vmem, smem, tmem;
    void *vmap, *smap, *tmap;
    VkDeviceSize voff, ssize, toff, vsize;
    VkDeviceSize xoff;               /* bytes written so far */
    VkCommandBuffer upcb;            /* the frame's texture uploads: one command buffer, one submit */
    VkCommandBuffer dcb[8];          /* the draws' command buffers, made once and reused: allocating them
                                      * from the pool every frame left the Adreno driver's host memory
                                      * growing ~2,4 MB/s (PES6_VK_STATS) */
    int dcb_n;
    VkCommandBuffer pcb;             /* the present: the same, one per frame slot */
    VkFence ufence;
    int up_open, up_pending;
    int ready;
} vk_frame;

static struct {
    int on, scale, ready;
    int wide, wide_max;
    int smooth_tex, smooth_present;
    VkInstance inst;
    VkPhysicalDevice phys;
    VkDevice dev;
    VkQueue queue;
    int compute;                 /* the queue runs compute too */
    uint32_t qfam;
    VkPhysicalDeviceMemoryProperties mem;
    int depth_clamp;
    VkSurfaceKHR surf;
    VkSwapchainKHR sc;
    VkFormat sc_fmt;
    VkExtent2D sc_ext;
    uint32_t sc_n;
    VkImage sc_img[VK_MAX_SC];
    VkSemaphore sc_done[VK_MAX_SC];
    VkSemaphore acquire;
    VkRenderPass rp;                 /* load both, store both: the one pipelines and framebuffers are made with */
    VkRenderPass rpv[8];             /* its compatible variants, see vk_rp_index */
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkDescriptorPool dpool;
    VkShaderModule vs, fs;
    VkSampler sampler[VK_DS_PER_TEX];
    VkPipeline *pipe;
    vk_key *pkey;
    int npipes_cap;
    int npipes;
    vk_frame fr[VK_NFRAMES];
    int fidx;
    VkCommandPool once_pool;
    VkBuffer tstage;
    VkDeviceMemory tstage_mem;
    void *tstage_map;
    VkDeviceSize tstage_size;
    VkBuffer rbuf;
    VkDeviceMemory rbuf_mem;
    void *rbuf_map;
    VkDeviceSize rbuf_size;
    VkImage cpu_img;                 /* the picture presented from memory (menu, intro) */
    VkDeviceMemory cpu_mem;
    int cpu_w, cpu_h;
    gl_tex dummy, font;              /* a white texel; the touch controls' lettering (distance field) */
    gl_tex img;                      /* the overlay's picture (the ball preview, docs/45) */
    gl_tex canvas;                   /* and the one that lasts: the mini-kits */
    int img_use;                     /* the next pes6_vk_overlay draws with: 1 img, 2 canvas */
    VkImageView sc_view[VK_MAX_SC];  /* the touch controls are drawn onto the swapchain image */
    VkFramebuffer sc_fb[VK_MAX_SC];
    VkRenderPass ov_rp;
    VkPipelineLayout ov_pl;
    VkBuffer xfbuf;                  /* the skinned draws' blocks (docs/43) */
    VkDeviceMemory xfmem;
    void *xfmap;
    VkPipeline ov_pipe, ov_alpha_pipe;
    VkShaderModule ov_vs, ov_fs;
    VkSampler font_samp;
    int rot;                         /* pre-rotated swapchain: 0 none, 1/2/3 = ROTATE_90/180/270 */
    int lg_w, lg_h;                  /* the window as the player holds the phone (what the host draws in) */
    gl_tex rtex;                     /* the letterboxed picture, upright, in lg_w x lg_h: turned onto the swapchain by a quad */
    int rtex_w, rtex_h;
    char gpu_name[256];
    struct {                         /* the picture blitted to the window and not yet presented (pes6_vk_swap) */
        int active, in_ov;
        VkCommandBuffer cb;
        uint32_t idx;
    } pend;
    gl_target target[GL_MAX_TARGETS];
    gl_tex tex[GL_TEX_CACHE];
    uint64_t tick;
    VkPipelineCache pcache;          /* compiled shaders kept between runs (the file g_pc_path) */
    uint64_t draws, prims, tex_uploads, target_switches;
    gl_vert *verts;
} G;

void *pes6_vk_window;                /* the ANativeWindow, set by the host before pes6_ge_gl_enable */

static void gl_flush(void);
static void vk_frame_ready(void);
static void p2d_frame_begin(int slot);
static int p2d_init(void);
void pes6_vk_swap(void);

#define VKOK(x) do { VkResult _r = (x); if (_r != VK_SUCCESS) { fprintf(stderr, "ge_vk: %s failed (%d) at %s:%d\n", #x, (int)_r, __FILE__, __LINE__); return -1; } } while (0)
#define VKOKV(x) do { VkResult _r = (x); if (_r != VK_SUCCESS) { fprintf(stderr, "ge_vk: %s failed (%d) at %s:%d\n", #x, (int)_r, __FILE__, __LINE__); return; } } while (0)

static int vk_memtype(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < G.mem.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (G.mem.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}

static int vk_make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer *b, VkDeviceMemory *m, void **map) {
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VKOK(vkCreateBuffer(G.dev, &bi, NULL, b));
    VkMemoryRequirements rq;
    vkGetBufferMemoryRequirements(G.dev, *b, &rq);
    /* Cached host memory when the device has it: the vertex buffer and the draw blocks are written
     * every frame, and uncached (write-combined) writes are ~6x slower (docs/43). */
    int t = vk_memtype(rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (t < 0) t = vk_memtype(rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (t < 0) return -1;
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = rq.size; ai.memoryTypeIndex = (uint32_t)t;
    VKOK(vkAllocateMemory(G.dev, &ai, NULL, m));
    VKOK(vkBindBufferMemory(G.dev, *b, *m, 0));
    VKOK(vkMapMemory(G.dev, *m, 0, VK_WHOLE_SIZE, 0, map));
    return 0;
}

static void vk_free_buffer(VkBuffer *b, VkDeviceMemory *m) {
    if (*b) vkDestroyBuffer(G.dev, *b, NULL);
    if (*m) { vkUnmapMemory(G.dev, *m); vkFreeMemory(G.dev, *m, NULL); }
    *b = VK_NULL_HANDLE; *m = VK_NULL_HANDLE;
}

static int vk_make_image_mips(int w, int h, int levels, VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                              VkImage *img, VkDeviceMemory *mem, VkImageView *view) {
    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = fmt; ii.extent.width = (uint32_t)w; ii.extent.height = (uint32_t)h; ii.extent.depth = 1;
    ii.mipLevels = (uint32_t)levels; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VKOK(vkCreateImage(G.dev, &ii, NULL, img));
    VkMemoryRequirements rq;
    vkGetImageMemoryRequirements(G.dev, *img, &rq);
    int t = vk_memtype(rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (t < 0) t = vk_memtype(rq.memoryTypeBits, 0);
    if (t < 0) return -1;
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = rq.size; ai.memoryTypeIndex = (uint32_t)t;
    VKOK(vkAllocateMemory(G.dev, &ai, NULL, mem));
    VKOK(vkBindImageMemory(G.dev, *img, *mem, 0));
    if (view) {
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = *img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = fmt;
        vi.subresourceRange.aspectMask = aspect; vi.subresourceRange.levelCount = (uint32_t)levels; vi.subresourceRange.layerCount = 1;
        VKOK(vkCreateImageView(G.dev, &vi, NULL, view));
    }
    return 0;
}

static int vk_make_image(int w, int h, VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                         VkImage *img, VkDeviceMemory *mem, VkImageView *view) {
    return vk_make_image_mips(w, h, 1, fmt, usage, aspect, img, mem, view);
}

static void vk_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
                       VkPipelineStageFlags s0, VkAccessFlags a0, VkPipelineStageFlags s1, VkAccessFlags a1) {
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.srcAccessMask = a0; b.dstAccessMask = a1; b.oldLayout = from; b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img; b.subresourceRange.aspectMask = aspect; b.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS; b.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(cb, s0, s1, 0, 0, NULL, 0, NULL, 1, &b);
}

/* A one-off command buffer, run to completion. Used for uploads, new targets and read-backs. */
static VkCommandBuffer vk_once_begin(void) {
    VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    ai.commandPool = G.once_pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
    VkCommandBuffer cb;
    if (vkAllocateCommandBuffers(G.dev, &ai, &cb) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    return cb;
}

static void vk_once_end(VkCommandBuffer cb) {
    vkEndCommandBuffer(cb);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    vkQueueSubmit(G.queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(G.queue);
    vkFreeCommandBuffers(G.dev, G.once_pool, 1, &cb);
}

static int vk_ensure(VkBuffer *b, VkDeviceMemory *m, void **map, VkDeviceSize *have, VkDeviceSize need, VkBufferUsageFlags usage) {
    if (*have >= need) return 0;
    vkDeviceWaitIdle(G.dev);
    vk_free_buffer(b, m);
    *have = 0;
    if (vk_make_buffer(need, usage, b, m, map) != 0) return -1;
    *have = need;
    return 0;
}

#define COLOR_FMT VK_FORMAT_R8G8B8A8_UNORM
#define DEPTH_FMT VK_FORMAT_D16_UNORM

static int gl_make_target(gl_target *t, int w, int h) {
    memset(t, 0, sizeof *t);
    t->w = w; t->h = h;
    if (vk_make_image(w, h, COLOR_FMT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                      VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT,
                      &t->color, &t->cmem, &t->cview) != 0) return -1;
    if (vk_make_image(w, h, DEPTH_FMT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                      VK_IMAGE_ASPECT_DEPTH_BIT, &t->depth, &t->dmem, &t->dview) != 0) return -1;
    VkImageView att[2] = { t->cview, t->dview };
    VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    fi.renderPass = G.rp; fi.attachmentCount = 2; fi.pAttachments = att; fi.width = (uint32_t)w; fi.height = (uint32_t)h; fi.layers = 1;
    VKOK(vkCreateFramebuffer(G.dev, &fi, NULL, &t->fb));
    /* black, alpha 1, depth 1: then into the layouts the render pass expects */
    VkCommandBuffer cb = vk_once_begin();
    if (!cb) return -1;
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    vk_barrier(cb, t->depth, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkClearColorValue cc = { { 0, 0, 0, 1 } };
    VkImageSubresourceRange cr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 }, dr = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
    VkClearDepthStencilValue dc = { 1.0f, 0 };
    vkCmdClearDepthStencilImage(cb, t->depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &dr);
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    vk_barrier(cb, t->depth, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
               VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    vk_once_end(cb);
    t->valid = 1;
    t->depth_valid = 1;
    return 0;
}

static void gl_drop_target(gl_target *t) {
    if (t->fb) vkDestroyFramebuffer(G.dev, t->fb, NULL);
    if (t->cview) vkDestroyImageView(G.dev, t->cview, NULL);
    if (t->dview) vkDestroyImageView(G.dev, t->dview, NULL);
    if (t->color) vkDestroyImage(G.dev, t->color, NULL);
    if (t->depth) vkDestroyImage(G.dev, t->depth, NULL);
    if (t->cmem) vkFreeMemory(G.dev, t->cmem, NULL);
    if (t->dmem) vkFreeMemory(G.dev, t->dmem, NULL);
    memset(t, 0, sizeof *t);
}

static void gl_drop_all_targets(void) {
    gl_flush();
    vkDeviceWaitIdle(G.dev);
    for (int i = 0; i < GL_MAX_TARGETS; i++) gl_drop_target(&G.target[i]);
}

static void vk_make_samplers(void) {
    for (int i = 0; i < VK_DS_PER_TEX; i++) {
        VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = (G.smooth_tex || (i & 4)) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        /* mipmapped (i >= 8): minified as the draw asks (TEXFILTER bit 0): nearest, or linear (i >= 16),
         * blended between levels */
        if (i >= 8 && i < 16 && !G.smooth_tex) si.minFilter = VK_FILTER_NEAREST;
        if (i >= 16) si.minFilter = VK_FILTER_LINEAR;
        si.mipmapMode = i >= 8 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = (i & 1) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeV = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.maxLod = i >= 8 ? 8.0f : 0.25f;
        vkCreateSampler(G.dev, &si, NULL, &G.sampler[i]);
    }
}

/* ---- the skinned draws' block (docs/43) ----
 * One host-visible buffer with a fixed region per frame. Every skinned draw of a flush gets a block
 * with its bones, lights and fog, and the draw binds it with a dynamic offset: no descriptor set is
 * touched per draw. */
#define VK_XF_BLOCK  1024
/* One ring for every frame: block 0 is kept zero (a draw with no transform reads it as "mode 0")
 * and each flush takes the blocks after the last. It wraps only when the GPU is done with it. */
#define VK_XF_RING   ((VkDeviceSize)VK_XF_BLOCK * (XF_MAX_BLOCKS + 1))
static VkDeviceSize g_xf_used = VK_XF_BLOCK;   /* first free block */
static int g_xf_wraps, g_xf_warn;

static void vk_write_sets(gl_tex *e) {
    VkDescriptorBufferInfo bi = { G.xfbuf, 0, VK_XF_BLOCK };
    for (int i = 0; i < VK_DS_PER_TEX; i++) {
        VkDescriptorImageInfo di = { G.sampler[i], e->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet w[2] = { { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET }, { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET } };
        w[0].dstSet = e->set[i]; w[0].dstBinding = 0; w[0].descriptorCount = 1;
        w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &di;
        w[1].dstSet = e->set[i]; w[1].dstBinding = 1; w[1].descriptorCount = 1;
        w[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; w[1].pBufferInfo = &bi;
        vkUpdateDescriptorSets(G.dev, 2, w, 0, NULL);
    }
}

/* ---- texture memory ---------------------------------------------------------------------------
 * The images of the textures live in a few big blocks (slabs) instead of one allocation each: phones allow
 * only a few thousand allocations and each costs a kernel call. Like PPSSPP the total has a limit: past
 * VK_TEX_SOFT the textures not used for a good while are freed (see vk_tex_trim). */
#define VK_SLAB_BYTES   ((VkDeviceSize)16 << 20)
#define VK_MAX_SLABS    12            /* 192 MB: the old 40 (640 MB) grew to 900 MB of RSS */
#define VK_SLAB_SPANS   256
#define VK_TEX_SOFT     ((VkDeviceSize)96 << 20)
#define VK_TEX_HARD     ((VkDeviceSize)144 << 20)
typedef struct { VkDeviceMemory mem; VkDeviceSize size; int type; int n; struct { VkDeviceSize off, size; } fr[VK_SLAB_SPANS]; } vk_slab;
static vk_slab g_slab[VK_MAX_SLABS];
static int g_nslab;
static VkDeviceSize g_tex_bytes;

static VkDeviceSize vk_align(VkDeviceSize v, VkDeviceSize a) { return (v + a - 1) / a * a; }

/* A place for an image of these requirements; 0 and slab/off filled, or -1. */
static void vk_drop_tex_image(gl_tex *e);

static int vk_slab_alloc(const VkMemoryRequirements *rq, int type, int *slab, VkDeviceSize *off, VkDeviceSize *size) {
    const VkDeviceSize al = rq->alignment ? rq->alignment : 1;
    int room = 0;
    for (int attempt = 0; attempt < 2 && !room; attempt++) {
    for (int i = 0; i < g_nslab; i++) {
        vk_slab *b = &g_slab[i];
        if (b->type != type || !b->mem) continue;
        for (int j = 0; j < b->n; j++) {
            const VkDeviceSize a = vk_align(b->fr[j].off, al);
            if (a + rq->size > b->fr[j].off + b->fr[j].size) continue;
            const VkDeviceSize head = a - b->fr[j].off, tail = b->fr[j].off + b->fr[j].size - (a + rq->size);
            if (head && tail) {
                if (b->n == VK_SLAB_SPANS) continue;                 /* no room to split this hole */
                memmove(&b->fr[j + 2], &b->fr[j + 1], (size_t)(b->n - j - 1) * sizeof b->fr[0]);
                b->fr[j + 1].off = a + rq->size; b->fr[j + 1].size = tail; b->fr[j].size = head; b->n++;
            } else if (tail) { b->fr[j].off = a + rq->size; b->fr[j].size = tail; }
            else if (head) b->fr[j].size = head;
            else { memmove(&b->fr[j], &b->fr[j + 1], (size_t)(b->n - j - 1) * sizeof b->fr[0]); b->n--; }
            *slab = i + 1; *off = a; *size = rq->size;
            return 0;
        }
    }
    if (g_nslab < VK_MAX_SLABS) { room = 1; break; }
    /* No hole and no room for another block: free the textures nobody is drawing (this is what the
     * 640 MB of slabs was: images dropped, holes never rejoined into a whole block) and retry once. */
    if (attempt == 0) {
        int freed = 0;
        for (int k = 0; k < GL_TEX_CACHE; k++) {
            gl_tex *e = &G.tex[k];
            if (!e->img_valid || !e->slab || G.tick - e->used_at < 2) continue;
            vk_drop_tex_image(e);
            freed++;
        }
        if (!freed) break;
    }
    }
    if (!room) return -1;
    int i = -1;
    for (int k = 0; k < g_nslab; k++) if (!g_slab[k].mem) { i = k; break; }
    if (i < 0) { if (g_nslab == VK_MAX_SLABS) return -1; i = g_nslab++; }
    vk_slab *b = &g_slab[i];
    const VkDeviceSize sz = rq->size > VK_SLAB_BYTES / 2 ? vk_align(rq->size, 65536) : VK_SLAB_BYTES;
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = sz; ai.memoryTypeIndex = (uint32_t)type;
    if (vkAllocateMemory(G.dev, &ai, NULL, &b->mem) != VK_SUCCESS) { b->mem = VK_NULL_HANDLE; return -1; }
    b->size = sz; b->type = type; b->n = 0;
    if (sz > rq->size) { b->fr[0].off = rq->size; b->fr[0].size = sz - rq->size; b->n = 1; }
    *slab = i + 1; *off = 0; *size = rq->size;
    return 0;
}

static void vk_slab_free(int slab, VkDeviceSize off, VkDeviceSize size) {
    vk_slab *b = &g_slab[slab - 1];
    int j = 0;
    while (j < b->n && b->fr[j].off < off) j++;
    if (j > 0 && b->fr[j - 1].off + b->fr[j - 1].size == off) { b->fr[j - 1].size += size; j--; }          /* joins the one before */
    else if (b->n < VK_SLAB_SPANS) { memmove(&b->fr[j + 1], &b->fr[j], (size_t)(b->n - j) * sizeof b->fr[0]); b->fr[j].off = off; b->fr[j].size = size; b->n++; }
    else return;                                                    /* table full: that hole stays lost until the slab empties */
    if (j + 1 < b->n && b->fr[j].off + b->fr[j].size == b->fr[j + 1].off) {                            /* and the one after */
        b->fr[j].size += b->fr[j + 1].size;
        memmove(&b->fr[j + 1], &b->fr[j + 2], (size_t)(b->n - j - 2) * sizeof b->fr[0]);
        b->n--;
    }
    if (b->n == 1 && b->fr[0].off == 0 && b->fr[0].size == b->size) {      /* the whole slab is free: give it back */
        vkFreeMemory(G.dev, b->mem, NULL);
        b->mem = VK_NULL_HANDLE; b->n = 0;
    }
}

/* A sampled RGBA image for a texture, in a slab. */
/* PES6_VK_STATS=1: que objetos crea y destruye Vulkan por segundo (la fuga de host del driver). */
static uint64_t g_st_tex, g_st_tex_d, g_st_sets, g_st_sets_d, g_st_cb;
static int vk_tex_image(gl_tex *e, int w, int h, int levels) {
    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = COLOR_FMT; ii.extent.width = (uint32_t)w; ii.extent.height = (uint32_t)h; ii.extent.depth = 1;
    ii.mipLevels = (uint32_t)levels; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VKOK(vkCreateImage(G.dev, &ii, NULL, &e->img));
    VkMemoryRequirements rq;
    vkGetImageMemoryRequirements(G.dev, e->img, &rq);
    int t = vk_memtype(rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (t < 0) t = vk_memtype(rq.memoryTypeBits, 0);
    if (t < 0) { vkDestroyImage(G.dev, e->img, NULL); e->img = VK_NULL_HANDLE; return -1; }
    if (vk_slab_alloc(&rq, t, &e->slab, &e->soff, &e->ssize) != 0) {
        /* The blocks are full and nothing could be evicted: this image gets memory of its own
         * (before it was dropped and the texture went missing). */
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = rq.size; ai.memoryTypeIndex = (uint32_t)t;
        if (vkAllocateMemory(G.dev, &ai, NULL, &e->mem) != VK_SUCCESS) { e->mem = VK_NULL_HANDLE; vkDestroyImage(G.dev, e->img, NULL); e->img = VK_NULL_HANDLE; return -1; }
        if (vkBindImageMemory(G.dev, e->img, e->mem, 0) != VK_SUCCESS) { vkFreeMemory(G.dev, e->mem, NULL); e->mem = VK_NULL_HANDLE; vkDestroyImage(G.dev, e->img, NULL); e->img = VK_NULL_HANDLE; return -1; }
        e->slab = 0; e->soff = 0; e->ssize = rq.size;
    } else if (vkBindImageMemory(G.dev, e->img, g_slab[e->slab - 1].mem, e->soff) != VK_SUCCESS) {
        vk_slab_free(e->slab, e->soff, e->ssize); e->slab = 0; vkDestroyImage(G.dev, e->img, NULL); e->img = VK_NULL_HANDLE; return -1;
    }
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = e->img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = COLOR_FMT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; vi.subresourceRange.levelCount = (uint32_t)levels; vi.subresourceRange.layerCount = 1;
    VKOK(vkCreateImageView(G.dev, &vi, NULL, &e->view));
    g_tex_bytes += e->ssize;
    g_st_tex++;
    return 0;
}

static void vk_drop_tex_image(gl_tex *e) {
    g_st_tex_d++;
    /* The 16 descriptor sets of the texture come from the shared pool and were never given back: every
     * texture evicted from the cache (the game streams textures) left its sets allocated, and the Adreno
     * driver keeps them in host memory (scudo) forever. That is the leak the GL backend does not have
     * (docs/43). Free them with the image. */
    if (e->set[0]) { vkFreeDescriptorSets(G.dev, G.dpool, VK_DS_PER_TEX, e->set); memset(e->set, 0, sizeof e->set); g_st_sets_d += VK_DS_PER_TEX; }
    if (e->view) vkDestroyImageView(G.dev, e->view, NULL);
    if (e->img) vkDestroyImage(G.dev, e->img, NULL);
    if (e->slab) { vk_slab_free(e->slab, e->soff, e->ssize); g_tex_bytes -= e->ssize; e->slab = 0; }
    else if (e->mem) { vkFreeMemory(G.dev, e->mem, NULL); g_tex_bytes -= e->ssize; }
    e->view = VK_NULL_HANDLE; e->img = VK_NULL_HANDLE; e->mem = VK_NULL_HANDLE; e->img_valid = 0;
}

/* Fill `e` with w x h RGBA texels (top row first), without stopping the GPU: the texels go to this
 * frame slot's staging ring and a small command buffer copies them, ordered after the draws already
 * submitted (the barrier's first scope is everything earlier in the queue) and before the ones to come.
 * The ring is ours again when the slot's fence says the frame is over. Only a texture changing size
 * (its image and descriptors are replaced) and a ring that runs out wait for the queue. */
/* What a stall is made of, for pes6.log: textures sent to the GPU and shaders built, and their time. */
static _Atomic uint64_t g_load[4];           /* textures, their usec, pipelines, their usec */
static uint64_t vk_usec(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}
static void vk_load_add(int what, uint64_t since) { g_load[what]++; g_load[what + 1] += vk_usec() - since; }
void pes6_vk_load_stats(uint64_t out[4]) { for (int i = 0; i < 4; i++) out[i] = g_load[i]; }

/* The frame's texture uploads go in one command buffer and one submit (before: one command buffer and
 * one submit per texture; a burst of ten on a camera turn was ten of each). */
static void vk_up_flush(void) {
    vk_frame *f = &G.fr[G.fidx];
    if (!f->up_open) return;
    vkEndCommandBuffer(f->upcb);
    f->up_open = 0;
    if (f->up_pending) { vkWaitForFences(G.dev, 1, &f->ufence, VK_TRUE, UINT64_MAX); f->up_pending = 0; }
    vkResetFences(G.dev, 1, &f->ufence);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1; si.pCommandBuffers = &f->upcb;
    if (vkQueueSubmit(G.queue, 1, &si, f->ufence) == VK_SUCCESS) f->up_pending = 1;
}

static void vk_up_wait(void) {
    vk_frame *f = &G.fr[G.fidx];
    if (!f->up_pending) return;
    vkWaitForFences(G.dev, 1, &f->ufence, VK_TRUE, UINT64_MAX);
    f->up_pending = 0;
}

static int vk_upload_mips(gl_tex *e, const uint32_t *px, int w, int h, int levels) {
    const uint64_t t0 = vk_usec();
    vk_frame_ready();
    vk_frame *f = &G.fr[G.fidx];
    if (e->img_valid && (e->iw != w || e->ih != h || e->levels != levels)) { vkQueueWaitIdle(G.queue); vk_drop_tex_image(e); }
    const int fresh = !e->img_valid;
    if (fresh) {
        if (vk_tex_image(e, w, h, levels) != 0) return -1;
        e->img_valid = 1; e->iw = w; e->ih = h; e->levels = levels;
        if (!e->set[0]) {
            VkDescriptorSetLayout l16[VK_DS_PER_TEX];
            for (int k = 0; k < VK_DS_PER_TEX; k++) l16[k] = G.dsl;
            VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            ai.descriptorPool = G.dpool; ai.descriptorSetCount = VK_DS_PER_TEX; ai.pSetLayouts = l16;
            /* No sets, no texture: the draw falls back to the dummy one (gl_texture's 0) instead of
             * binding set 0, which shows another picture (the pool's first set). */
            if (vkAllocateDescriptorSets(G.dev, &ai, e->set) != VK_SUCCESS) {
                static int warned;
                if (!warned) { warned = 1; fprintf(stderr, "ge_vk: out of descriptor sets (%d), textures will be untextured\n", VK_DS_TOTAL); }
                memset(e->set, 0, sizeof e->set);
                vk_drop_tex_image(e);        /* give the image and the memory back too */
                return -1;
            }
            g_st_sets += VK_DS_PER_TEX;
        }
        vk_write_sets(e);
    }
    VkDeviceSize bytes = 0;
    for (int i = 0; i < levels; i++) bytes += (VkDeviceSize)(w >> i ? w >> i : 1) * (VkDeviceSize)(h >> i ? h >> i : 1) * 4;
    VkBuffer src;
    VkDeviceSize off = 0;
    int oversize = bytes > VK_TSTAGE_BYTES;
    if (oversize) {                                  /* a huge replacement texture: the slow, one-off way */
        vk_up_flush(); vk_up_wait();
        vkQueueWaitIdle(G.queue);
        if (vk_ensure(&G.tstage, &G.tstage_mem, &G.tstage_map, &G.tstage_size, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT) != 0) return -1;
        memcpy(G.tstage_map, px, (size_t)bytes);
        src = G.tstage;
    } else {
        if (f->toff + bytes > VK_TSTAGE_BYTES) { vk_up_flush(); vk_up_wait(); vkQueueWaitIdle(G.queue); f->toff = 0; }   /* the ring wrapped */
        off = f->toff;
        memcpy((char *)f->tmap + off, px, (size_t)bytes);
        f->toff = (off + bytes + 255) & ~(VkDeviceSize)255;
        src = f->tstage;
    }
    if (!f->up_open) {
        VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkBeginCommandBuffer(f->upcb, &bi) != VK_SUCCESS) return -1;
        f->up_open = 1;
    }
    VkCommandBuffer cb = f->upcb;
    /* The old texels are not wanted (UNDEFINED); wait for the shaders that read them and for an earlier copy. */
    vk_barrier(cb, e->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               fresh ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : (VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT),
               fresh ? 0 : VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkDeviceSize at = off;
    for (int i = 0; i < levels; i++) {
        VkBufferImageCopy bc = { 0 };
        bc.bufferOffset = at;
        bc.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bc.imageSubresource.layerCount = 1;
        bc.imageSubresource.mipLevel = (uint32_t)i;
        bc.imageExtent.width = (uint32_t)(w >> i ? w >> i : 1); bc.imageExtent.height = (uint32_t)(h >> i ? h >> i : 1);
        bc.imageExtent.depth = 1;
        vkCmdCopyBufferToImage(cb, src, e->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc);
        at += (VkDeviceSize)bc.imageExtent.width * bc.imageExtent.height * 4;
    }
    vk_barrier(cb, e->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    if (oversize) { vk_up_flush(); vk_up_wait(); }   /* its staging buffer is shared: read before the next */
    vk_load_add(0, t0);
    return 0;
}

static int vk_upload_texture(gl_tex *e, const uint32_t *px, int w, int h) { return vk_upload_mips(e, px, w, h, 1); }

static int vk_make_overlay(void);

/* ---- swapchain -------------------------------------------------------------------------------- */

static void vk_destroy_swapchain(void) {
    if (!G.dev) return;
    vkDeviceWaitIdle(G.dev);
    if (G.pend.active) { vkEndCommandBuffer(G.pend.cb); G.pend.active = G.pend.in_ov = 0; }
    for (uint32_t i = 0; i < VK_MAX_SC; i++) {
        if (G.sc_fb[i]) { vkDestroyFramebuffer(G.dev, G.sc_fb[i], NULL); G.sc_fb[i] = VK_NULL_HANDLE; }
        if (G.sc_view[i]) { vkDestroyImageView(G.dev, G.sc_view[i], NULL); G.sc_view[i] = VK_NULL_HANDLE; }
    }
    if (G.ov_pipe) { vkDestroyPipeline(G.dev, G.ov_pipe, NULL); G.ov_pipe = VK_NULL_HANDLE; }
    if (G.ov_alpha_pipe) { vkDestroyPipeline(G.dev, G.ov_alpha_pipe, NULL); G.ov_alpha_pipe = VK_NULL_HANDLE; }
    if (G.ov_rp) { vkDestroyRenderPass(G.dev, G.ov_rp, NULL); G.ov_rp = VK_NULL_HANDLE; }
    for (uint32_t i = 0; i < G.sc_n; i++)
        if (G.sc_done[i]) { vkDestroySemaphore(G.dev, G.sc_done[i], NULL); G.sc_done[i] = VK_NULL_HANDLE; }
    if (G.acquire) { vkDestroySemaphore(G.dev, G.acquire, NULL); G.acquire = VK_NULL_HANDLE; }
    if (G.sc) { vkDestroySwapchainKHR(G.dev, G.sc, NULL); G.sc = VK_NULL_HANDLE; }
    G.sc_n = 0;
}

static int vk_make_swapchain(void) {
    if (!G.surf) return -1;
    VkSurfaceCapabilitiesKHR cap;
    VKOK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(G.phys, G.surf, &cap));
    if (cap.currentExtent.width == 0 || cap.currentExtent.height == 0) return -1;
    uint32_t nf = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(G.phys, G.surf, &nf, NULL);
    VkSurfaceFormatKHR fm[32];
    if (nf > 32) nf = 32;
    vkGetPhysicalDeviceSurfaceFormatsKHR(G.phys, G.surf, &nf, fm);
    VkSurfaceFormatKHR pick = fm[0];
    for (uint32_t i = 0; i < nf; i++)
        if (fm[i].format == VK_FORMAT_R8G8B8A8_UNORM || fm[i].format == VK_FORMAT_B8G8R8A8_UNORM) { pick = fm[i]; break; }
    uint32_t nm = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(G.phys, G.surf, &nm, NULL);
    VkPresentModeKHR pm[16];
    if (nm > 16) nm = 16;
    vkGetPhysicalDeviceSurfacePresentModesKHR(G.phys, G.surf, &nm, pm);
    /* The same pace the OpenGL backend keeps (eglSwapInterval(0)): the scheduler's emulated vblank is what
     * sets the frame rate, so the present must not block inside the driver waiting for the display. Only
     * PES6_VK_PRESENT=fifo goes back to blocking on vsync (docs/43). */
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    const char *want = getenv("PES6_VK_PRESENT");            /* fifo | mailbox (default) | immediate */
    if (!(want && *want && !strcmp(want, "fifo"))) {
        for (uint32_t i = 0; i < nm; i++) if (pm[i] == VK_PRESENT_MODE_MAILBOX_KHR) mode = VK_PRESENT_MODE_MAILBOX_KHR;
        if (mode == VK_PRESENT_MODE_FIFO_KHR)
            for (uint32_t i = 0; i < nm; i++) if (pm[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
    fprintf(stderr, "ge_vk: present mode %s\n", mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox, no vsync wait"
                                               : mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate, no vsync wait"
                                               : "fifo, vsync (PES6_VK_PRESENT=fifo)");
    /* One extra image on top of minImageCount (the usual 4 at 1080p): with mailbox the compositor has
     * one to take while we draw into the next, and a hitch does not stall the acquire. */
    uint32_t n = cap.minImageCount + 1;
    if (cap.maxImageCount && n > cap.maxImageCount) n = cap.maxImageCount;
    if (n > VK_MAX_SC) n = VK_MAX_SC;
    VkSwapchainCreateInfoKHR si = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    si.surface = G.surf; si.minImageCount = n; si.imageFormat = pick.format; si.imageColorSpace = pick.colorSpace;
    si.imageExtent = cap.currentExtent; si.imageArrayLayers = 1;
    /* The game draws upright, so ask for IDENTITY and let the compositor rotate. With IDENTITY the extent is
     * the window's own (currentExtent, unswapped); swapping it is only for a pre-rotated swapchain. */
    VkSurfaceTransformFlagBitsKHR pre = cap.currentTransform;
    const char *vp = getenv("PES6_VK_PRE");                 /* test: 0 auto, 1 identity + swapped extent, 2 the current one, 3 no pre-rotation */
    const int mode_pre = vp ? atoi(vp) : 0;
    G.rot = 0; G.lg_w = (int)cap.currentExtent.width; G.lg_h = (int)cap.currentExtent.height;
    /* Phones report the panel's own (portrait) extent with ROTATE_90/270 when the game is held sideways: an
     * IDENTITY swapchain then comes out turned and stretched. Match the transform and turn the picture
     * ourselves (a quad in the overlay pass). The emulator reports a landscape extent: it keeps IDENTITY. */
    const int tq = pre == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ? 1 : pre == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? 2
                 : pre == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR ? 3 : 0;
    const int portrait = cap.currentExtent.height > cap.currentExtent.width;
    if (mode_pre == 0 && tq && ((tq != 2 && portrait) || tq == 2)) {
        G.rot = tq;
        if (tq != 2) { G.lg_w = (int)cap.currentExtent.height; G.lg_h = (int)cap.currentExtent.width; }
    } else {
        if (mode_pre != 2 && (cap.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)) pre = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        if (mode_pre == 1) { si.imageExtent.width = cap.currentExtent.height; si.imageExtent.height = cap.currentExtent.width; }
    }
    fprintf(stderr, "ge_vk: surface current=%dx%d transform=0x%x supported=0x%x -> pre=0x%x extent=%ux%u rot=%d logical=%dx%d (mode %d)\n",
            (int)cap.currentExtent.width, (int)cap.currentExtent.height, (unsigned)cap.currentTransform,
            (unsigned)cap.supportedTransforms, (unsigned)pre, si.imageExtent.width, si.imageExtent.height, G.rot, G.lg_w, G.lg_h, mode_pre);
    si.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; si.preTransform = pre;
    si.compositeAlpha = (cap.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                                                                            : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    si.presentMode = mode; si.clipped = VK_TRUE; si.oldSwapchain = VK_NULL_HANDLE;
    vk_destroy_swapchain();
    VKOK(vkCreateSwapchainKHR(G.dev, &si, NULL, &G.sc));
    G.sc_fmt = pick.format; G.sc_ext = si.imageExtent;
    G.sc_n = VK_MAX_SC;
    VKOK(vkGetSwapchainImagesKHR(G.dev, G.sc, &G.sc_n, G.sc_img));
    VkSemaphoreCreateInfo sm = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; i < G.sc_n; i++) VKOK(vkCreateSemaphore(G.dev, &sm, NULL, &G.sc_done[i]));
    VKOK(vkCreateSemaphore(G.dev, &sm, NULL, &G.acquire));
    if (vk_make_overlay() != 0) return -1;
    fprintf(stderr, "ge_vk: swapchain %ux%u, %u images, format %d, present mode %d\n", G.sc_ext.width, G.sc_ext.height, G.sc_n, (int)pick.format, (int)mode);
    return 0;
}

/* The host's window came (w != NULL) or went (NULL): Android pauses and resumes the surface. */
void pes6_vk_set_window(void *w) {
    pes6_vk_window = w;
    if (!G.dev) return;
    vk_destroy_swapchain();
    if (G.surf) { vkDestroySurfaceKHR(G.inst, G.surf, NULL); G.surf = VK_NULL_HANDLE; }
#ifdef __ANDROID__
    if (w) {
        VkAndroidSurfaceCreateInfoKHR si = { VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR };
        si.window = (struct ANativeWindow *)w;
        if (vkCreateAndroidSurfaceKHR(G.inst, &si, NULL, &G.surf) == VK_SUCCESS) vk_make_swapchain();
    }
#endif
}

/* ---- pipelines -------------------------------------------------------------------------------- */

/* The pipeline cache lives in a file next to the settings: the driver rejects data from another driver
 * or GPU by itself, so a changed Turnip simply starts a new one. */
static char g_pc_path[720];
/* The file is named after the shaders: a new shader means a new cache, so a driver can never reuse a
 * pipeline compiled for an older layout (a black screen after changing the vertex layout). */
static char g_pc_legacy[720];        /* the old, unhashed name: its .keys list is still useful */
static uint8_t *g_pc_preload;        /* the cache file, read before the GE thread starts (main.c) */
static size_t g_pc_preload_len;
void pes6_vk_set_cache(const char *path) {
    free(g_pc_preload); g_pc_preload = NULL; g_pc_preload_len = 0;
    if (!path || !*path) { g_pc_path[0] = 0; return; }
    snprintf(g_pc_legacy, sizeof g_pc_legacy, "%s", path);
    uint32_t h = 2166136261u;
    const uint32_t *w[2] = { ge_vert_spv, ge_frag_spv };
    const size_t n[2] = { sizeof ge_vert_spv, sizeof ge_frag_spv };
    for (int k = 0; k < 2; k++)
        for (size_t i = 0; i < n[k]; i++) { h ^= w[k][i]; h *= 16777619u; }
    snprintf(g_pc_path, sizeof g_pc_path, "%s.%08x", path, h);
    /* Read the pipeline cache here, on the main thread during app start: reading it from the GE
     * thread on the first draw stalled menus on slow storage. */
    FILE *f = fopen(g_pc_path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        const long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 0 && sz < (64 << 20)) {
            g_pc_preload = (uint8_t *)malloc((size_t)sz);
            if (g_pc_preload && fread(g_pc_preload, 1, (size_t)sz, f) == (size_t)sz) g_pc_preload_len = (size_t)sz;
            else { free(g_pc_preload); g_pc_preload = NULL; }
        }
        fclose(f);
    }
}

static void vk_cache_open(void) {
    if (G.pcache) return;
    void *data = g_pc_preload;
    size_t n = g_pc_preload_len;
    g_pc_preload = NULL; g_pc_preload_len = 0;
    VkPipelineCacheCreateInfo ci = { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
    ci.initialDataSize = n; ci.pInitialData = data;
    if (vkCreatePipelineCache(G.dev, &ci, NULL, &G.pcache) != VK_SUCCESS) {
        ci.initialDataSize = 0; ci.pInitialData = NULL;
        if (vkCreatePipelineCache(G.dev, &ci, NULL, &G.pcache) != VK_SUCCESS) G.pcache = VK_NULL_HANDLE;
    }
    free(data);
    fprintf(stderr, "ge_vk: pipeline cache %s (%zu bytes loaded)\n", G.pcache ? "on" : "unavailable", n);
}

static unsigned g_pgen;                                        /* bumps when the table is emptied */
static pthread_mutex_t g_pmx = PTHREAD_MUTEX_INITIALIZER;     /* guards G.pipe / G.pkey / G.npipes */

/* The list of pipeline states for the next session's background warm-up is written off the GE
 * thread: on this phone even a small storage write on that thread is a visible hitch. */
static _Atomic int g_keys_want, g_keys_busy;
static void *vk_keys_thread(void *arg) {
    (void)arg;
    for (;;) {
        atomic_store_explicit(&g_keys_want, 0, memory_order_relaxed);
        vk_key *keys = NULL;
        int n = 0;
        pthread_mutex_lock(&g_pmx);
        n = G.npipes;
        if (n > 0 && (keys = (vk_key *)malloc(sizeof *keys * (size_t)n)) != NULL)
            memcpy(keys, G.pkey, sizeof *keys * (size_t)n);
        else n = 0;
        pthread_mutex_unlock(&g_pmx);
        if (g_pc_path[0]) {
            char path[760], tmp[770];
            snprintf(path, sizeof path, "%s.keys", g_pc_path);
            snprintf(tmp, sizeof tmp, "%s.tmp", path);
            FILE *f = fopen(tmp, "wb");
            if (f) {
                const int ok = !n || fwrite(keys, sizeof *keys, (size_t)n, f) == (size_t)n;
                if (fclose(f) == 0 && ok) rename(tmp, path); else remove(tmp);
            }
        }
        free(keys);
        if (!atomic_load_explicit(&g_keys_want, memory_order_acquire)) {
            atomic_store_explicit(&g_keys_busy, 0, memory_order_release);
            if (!atomic_load_explicit(&g_keys_want, memory_order_acquire)) break;
            if (atomic_exchange_explicit(&g_keys_busy, 1, memory_order_acq_rel)) break;
        }
    }
    return NULL;
}
static void vk_keys_request(void) {
    if (!g_pc_path[0]) return;
    atomic_store_explicit(&g_keys_want, 1, memory_order_release);
    if (atomic_exchange_explicit(&g_keys_busy, 1, memory_order_acq_rel)) return;
    pthread_t t;
    if (pthread_create(&t, NULL, vk_keys_thread, NULL) == 0) pthread_detach(t);
    else atomic_store_explicit(&g_keys_busy, 0, memory_order_release);
}

/* The index of the key in the table, or -1. The caller holds g_pmx. */
/* The pipelines are looked up by hash, not by walking the table: a match frame swaps state between a
 * few dozen pipelines thousands of times, and the linear scan was milliseconds of the GE thread. The
 * table only holds indices, so it is rebuilt (256 entries at most) when a pipeline is added. */
#define VK_PHASH 8192
static int16_t g_ph[VK_PHASH];          /* index + 1, 0 = free */

static uint32_t vk_key_hash(const vk_key *k) {
    const uint8_t *b = (const uint8_t *)k;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof *k; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

static void vk_pipe_rehash(void) {       /* the caller holds g_pmx */
    memset(g_ph, 0, sizeof g_ph);
    for (int i = 0; i < G.npipes; i++) {
        uint32_t h = vk_key_hash(&G.pkey[i]) & (VK_PHASH - 1);
        while (g_ph[h]) h = (h + 1) & (VK_PHASH - 1);
        g_ph[h] = (int16_t)(i + 1);
    }
}

static int vk_pipe_find(const vk_key *k) {
    uint32_t h = vk_key_hash(k) & (VK_PHASH - 1);
    for (int n = 0; n < VK_PHASH; n++, h = (h + 1) & (VK_PHASH - 1)) {
        const int16_t e = g_ph[h];
        if (!e) return -1;
        if (memcmp(&G.pkey[e - 1], k, sizeof *k) == 0) return e - 1;
    }
    return -1;
}

/* Compile one pipeline (no table, no lock). The shader cache is thread safe in Vulkan. */
static VkPipeline vk_pipeline_make(const vk_key *k) {
    VkBool32 spec[3] = { (k->variant & PROG_ATEST) != 0, (k->variant & PROG_FAST) != 0, (k->variant & PROG_CLIP) != 0 };
    VkSpecializationMapEntry me[3] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 } };
    VkSpecializationInfo sp = { 3, me, sizeof spec, spec };
    VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = G.vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = G.fs; st[1].pName = "main"; st[1].pSpecializationInfo = &sp;
    VkVertexInputBindingDescription bd = { 0, sizeof(gl_vert), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription ad[7] = {
        { 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
        { 1, 0, VK_FORMAT_R32G32_SFLOAT, 4 * sizeof(float) },
        { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, 6 * sizeof(float) },
        { 3, 0, VK_FORMAT_R32_SFLOAT, 7 * sizeof(float) },
        { 4, 0, VK_FORMAT_R8G8B8A8_UNORM, 8 * sizeof(float) },      /* weights 0..3 */
        { 5, 0, VK_FORMAT_R8G8B8A8_UNORM, 9 * sizeof(float) },      /* weights 4..7 */
        { 6, 0, VK_FORMAT_R16G16B16A16_SNORM, 10 * sizeof(float) } };/* the model normal */
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bd;
    vi.vertexAttributeDescriptionCount = 7; vi.pVertexAttributeDescriptions = ad;
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f; rs.depthClampEnable = G.depth_clamp ? VK_TRUE : VK_FALSE;   /* the GE clamps depth */
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable = k->ztest ? VK_TRUE : VK_FALSE; ds.depthWriteEnable = (k->ztest && k->zwrite) ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = (VkCompareOp)k->zfunc; ds.maxDepthBounds = 1.0f;
    VkPipelineColorBlendAttachmentState ba = { 0 };
    ba.blendEnable = k->blend ? VK_TRUE : VK_FALSE;
    ba.srcColorBlendFactor = ba.srcAlphaBlendFactor = (VkBlendFactor)k->src;
    ba.dstColorBlendFactor = ba.dstAlphaBlendFactor = (VkBlendFactor)k->dst;
    ba.colorBlendOp = ba.alphaBlendOp = (VkBlendOp)k->eq;
    ba.colorWriteMask = (VkColorComponentFlags)k->cmask;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1; cb.pAttachments = &ba;
    VkDynamicState dyn[3] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 3; dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vi; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms; pi.pDepthStencilState = &ds; pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy; pi.layout = G.pl; pi.renderPass = G.rp;
    VkPipeline p;
    const uint64_t t0 = vk_usec();
    if (vkCreateGraphicsPipelines(G.dev, G.pcache, 1, &pi, NULL, &p) != VK_SUCCESS) {
        fprintf(stderr, "ge_vk: pipeline creation failed\n");
        return VK_NULL_HANDLE;
    }
    vk_load_add(2, t0);
    return p;
}

/* Put a finished pipeline in the table (unless another thread already did); returns the one to use. */
static VkPipeline vk_pipe_add(const vk_key *k, VkPipeline p) {
    pthread_mutex_lock(&g_pmx);
    const int i = vk_pipe_find(k);
    if (i >= 0) { VkPipeline q = G.pipe[i]; pthread_mutex_unlock(&g_pmx); vkDestroyPipeline(G.dev, p, NULL); return q; }
    if (G.npipes == G.npipes_cap) {              /* grow: wiping the table meant recompiling the match */
        int cap = G.npipes_cap ? G.npipes_cap * 2 : 256;
        if (cap > VK_MAX_PIPES) cap = VK_MAX_PIPES;
        if (cap > G.npipes_cap) {
            VkPipeline *p2 = (VkPipeline *)realloc(G.pipe, sizeof *p2 * (size_t)cap);
            vk_key *k2 = (vk_key *)realloc(G.pkey, sizeof *k2 * (size_t)cap);
            if (!p2 || !k2) { if (p2) G.pipe = p2; if (k2) G.pkey = k2; pthread_mutex_unlock(&g_pmx); vkDestroyPipeline(G.dev, p, NULL); return VK_NULL_HANDLE; }
            G.pipe = p2; G.pkey = k2; G.npipes_cap = cap;
        } else if (G.npipes >= VK_MAX_PIPES) {     /* the hard ceiling: use it, do not keep it */
            pthread_mutex_unlock(&g_pmx);
            return p;
        }
    }
    G.pkey[G.npipes] = *k;
    G.pipe[G.npipes++] = p;
    vk_pipe_rehash();
    pthread_mutex_unlock(&g_pmx);
    return p;
}

/* The states the player's earlier sessions needed, compiled in the background so the match does not stutter
 * when each shows up for the first time. The file beside the shader cache lists them. */
static void *vk_warm_thread(void *arg) {
    (void)arg;
    char path[760];
    snprintf(path, sizeof path, "%s.keys", g_pc_path);
    FILE *f = fopen(path, "rb");
    if (!f && g_pc_legacy[0]) {                       /* the states learnt before the file was hashed */
        char was[760];
        snprintf(was, sizeof was, "%s.keys", g_pc_legacy);
        if (rename(was, path) == 0) f = fopen(path, "rb");
    }
    if (!f) return NULL;
    vk_key k;
    int n = 0;
    while (n < VK_MAX_PIPES / 2 && fread(&k, sizeof k, 1, f) == 1) {
        pthread_mutex_lock(&g_pmx);
        const int have = vk_pipe_find(&k) >= 0;
        pthread_mutex_unlock(&g_pmx);
        if (have) continue;
        VkPipeline p = vk_pipeline_make(&k);
        if (p) { vk_pipe_add(&k, p); n++; }
    }
    fclose(f);
    fprintf(stderr, "ge_vk: %d pipelines compiled in the background\n", n);
    return NULL;
}

static void vk_warm_start(void) {
    static int started;
    if (started || !g_pc_path[0]) return;
    started = 1;
    pthread_t t;
    if (pthread_create(&t, NULL, vk_warm_thread, NULL) == 0) pthread_detach(t);
}

static VkPipeline vk_pipeline(const vk_key *k) {
    static vk_key last_k;
    static VkPipeline last_p;
    static unsigned last_gen;
    if (last_p && last_gen == g_pgen && memcmp(&last_k, k, sizeof *k) == 0) return last_p;       /* the same state as the draw before */
    vk_cache_open();
    vk_warm_start();
    pthread_mutex_lock(&g_pmx);
    const int i = vk_pipe_find(k);
    VkPipeline have = i >= 0 ? G.pipe[i] : VK_NULL_HANDLE;
    pthread_mutex_unlock(&g_pmx);
    if (have) { last_k = *k; last_p = have; last_gen = g_pgen; return have; }
    VkPipeline p = vk_pipeline_make(k);
    if (!p) return VK_NULL_HANDLE;
    p = vk_pipe_add(k, p);
    vk_keys_request();                                   /* remember the state for next session, off this thread */
    last_k = *k; last_p = p; last_gen = g_pgen;
    return p;
}

/* The touch controls' render pass (onto a swapchain image that was just blitted to), framebuffers and
 * pipeline: made with every swapchain, which can change format. */
static int vk_make_overlay(void) {
    VkAttachmentDescription at = { 0 };
    at.format = G.sc_fmt; at.samples = VK_SAMPLE_COUNT_1_BIT;
    at.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at.initialLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; at.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference cr = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp = { 0 };
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &cr;
    VkSubpassDependency dep = { 0 };
    dep.srcSubpass = VK_SUBPASS_EXTERNAL; dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT; dep.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo rpi = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    rpi.attachmentCount = 1; rpi.pAttachments = &at; rpi.subpassCount = 1; rpi.pSubpasses = &sp; rpi.dependencyCount = 1; rpi.pDependencies = &dep;
    VKOK(vkCreateRenderPass(G.dev, &rpi, NULL, &G.ov_rp));
    for (uint32_t i = 0; i < G.sc_n; i++) {
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = G.sc_img[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = G.sc_fmt;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
        VKOK(vkCreateImageView(G.dev, &vi, NULL, &G.sc_view[i]));
        VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fi.renderPass = G.ov_rp; fi.attachmentCount = 1; fi.pAttachments = &G.sc_view[i];
        fi.width = G.sc_ext.width; fi.height = G.sc_ext.height; fi.layers = 1;
        VKOK(vkCreateFramebuffer(G.dev, &fi, NULL, &G.sc_fb[i]));
    }
    if (!G.ov_pl) {
        VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT, 0, 3 * sizeof(float) };
        VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pli.setLayoutCount = 1; pli.pSetLayouts = &G.dsl; pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pcr;
        VKOK(vkCreatePipelineLayout(G.dev, &pli, NULL, &G.ov_pl));
    }
    VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = G.ov_vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = G.ov_fs; st[1].pName = "main";
    VkVertexInputBindingDescription bd = { 0, OV_STRIDE, VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription ad[4] = {
        { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 }, { 1, 0, VK_FORMAT_R32G32_SFLOAT, 8 },
        { 2, 0, VK_FORMAT_R32G32B32_SFLOAT, 16 }, { 3, 0, VK_FORMAT_R32G32B32_SFLOAT, 28 } };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bd;
    vi.vertexAttributeDescriptionCount = 4; vi.pVertexAttributeDescriptions = ad;
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ba = { 0 };
    ba.blendEnable = VK_TRUE;
    ba.srcColorBlendFactor = ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    ba.dstColorBlendFactor = ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.colorBlendOp = ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.colorWriteMask = 15;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1; cb.pAttachments = &ba;
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vi; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms; pi.pColorBlendState = &cb; pi.pDynamicState = &dy;
    pi.layout = G.ov_pl; pi.renderPass = G.ov_rp;
    vk_cache_open();
    VKOK(vkCreateGraphicsPipelines(G.dev, G.pcache, 1, &pi, NULL, &G.ov_pipe));
    ba.blendEnable = VK_FALSE;                           /* the same, writing nothing but alpha (vk_opaque) */
    ba.colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
    VKOK(vkCreateGraphicsPipelines(G.dev, G.pcache, 1, &pi, NULL, &G.ov_alpha_pipe));
    return 0;
}

/* ---- init ------------------------------------------------------------------------------------- */

static int gl_fixed_ready(uint32_t n);

/* Gesture offsets on the GPU (ge.vert, mode 3): 15 x 3 floats a vertex, written once per mesh. */
#define GL_MORPH_VERTS  (1u << 17)               /* 22,5 MB */
#define GL_MORPH_MESHES 512
static VkBuffer g_morph_buf;
static VkDeviceMemory g_morph_mem;
static void *g_morph_map;
static VkDescriptorSetLayout g_morph_dsl;
static VkDescriptorSet g_morph_set;
static struct { uint64_t uid; uint32_t base; } g_morph_mesh[GL_MORPH_MESHES];
static uint32_t g_morph_n, g_morph_used, g_morph_resets;

#define GL_FIXED_VERTS (1u << 19)                /* 24 MB of distinct vertices: all the kits of a match */
static void gl_flush(void);

static int vk_init_morph(void) {
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool = G.dpool; ai.descriptorSetCount = 1; ai.pSetLayouts = &g_morph_dsl;
    VKOK(vkAllocateDescriptorSets(G.dev, &ai, &g_morph_set));
    if (vk_make_buffer((VkDeviceSize)GL_MORPH_VERTS * 45 * sizeof(float), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                       &g_morph_buf, &g_morph_mem, &g_morph_map) != 0) return -1;
    VkDescriptorBufferInfo bi = { g_morph_buf, 0, VK_WHOLE_SIZE };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstSet = g_morph_set; w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo = &bi;
    vkUpdateDescriptorSets(G.dev, 1, &w, 0, NULL);
    g_morph_n = g_morph_used = 0;
    return 0;
}

static int vk_init_frames(void) {
    VkCommandPoolCreateInfo pi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    pi.queueFamilyIndex = G.qfam;
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VKOK(vkCreateCommandPool(G.dev, &pi, NULL, &G.once_pool));
    for (int i = 0; i < VK_NFRAMES; i++) {
        vk_frame *f = &G.fr[i];
        VKOK(vkCreateCommandPool(G.dev, &pi, NULL, &f->pool));
        VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VKOK(vkCreateFence(G.dev, &fi, NULL, &f->fence));
        /* A frame's scratch starts small and grows when a frame needs more: three buffers of the
         * worst case at 48 B a vertex were 94 MB of resident memory for nothing (docs/43). */
        const VkDeviceSize vstart = (VkDeviceSize)4 << 20;    /* 16 MB x 3 cuadros + 48 MB de mallas fijas cerraba el juego al entrar al partido; crece solo si hace falta */
        if (vk_make_buffer(vstart, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &f->vbuf, &f->vmem, &f->vmap) != 0) return -1;
        f->vsize = vstart;
        VKOK(vkCreateFence(G.dev, &fi, NULL, &f->ufence));
        {
            VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
            ai.commandPool = f->pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
            VKOK(vkAllocateCommandBuffers(G.dev, &ai, &f->upcb));
            VKOK(vkAllocateCommandBuffers(G.dev, &ai, &f->pcb));
            VkCommandBuffer dcb[8];
            ai.commandBufferCount = 8;
            VKOK(vkAllocateCommandBuffers(G.dev, &ai, dcb));
            memcpy(f->dcb, dcb, sizeof dcb);
            f->dcb_n = 0;
        }
        if (vk_make_buffer(VK_TSTAGE_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &f->tstage, &f->tmem, &f->tmap) != 0) return -1;
        f->ready = 0;
    }
    return 0;
}

#include "ge_vk_perf.h"

static int g_gl_timing;                       /* defined with PES6_GL_TIMING below */
static uint64_t g_gl_ns[6];
static inline uint64_t gl_now(void);

/* Esperas del hilo del GE para el registro ([waits]): siempre activas, dos relojes por cuadro. */
static uint64_t g_wait_gpu_ns, g_wait_screen_ns;
static uint64_t wait_clock(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
void pes6_ge_wait_stats(uint64_t *gpu_ns, uint64_t *screen_ns) {
    *gpu_ns = __atomic_load_n(&g_wait_gpu_ns, __ATOMIC_RELAXED);
    *screen_ns = __atomic_load_n(&g_wait_screen_ns, __ATOMIC_RELAXED);
}

/* The slot's previous frame is over: its pool, vertex space and staging are ours again. */
static void vk_frame_ready(void) {
    vk_frame *f = &G.fr[G.fidx];
    if (f->ready) return;
    const uint64_t _w = g_gl_timing > 0 ? gl_now() : 0;
    const uint64_t fence0 = wait_clock();
    vkWaitForFences(G.dev, 1, &f->fence, VK_TRUE, UINT64_MAX);
    __atomic_fetch_add(&g_wait_gpu_ns, wait_clock() - fence0, __ATOMIC_RELAXED);
    if (_w) g_gl_ns[5] += gl_now() - _w;          /* waiting for the GPU: the frame is GPU-bound */
    perf_collect(G.fidx, g_wait_gpu_ns, g_wait_screen_ns, G.draws, g_perf_idle);
    if (f->up_open) vk_up_flush();
    vkResetCommandPool(G.dev, f->pool, 0);
    f->up_open = 0;
    f->dcb_n = 0;
    f->voff = 0;
    f->toff = 0;
    p2d_frame_begin(G.fidx);

    f->ready = 1;
}

int pes6_ge_gl_enable(int scale) {
    G.scale = scale < 1 ? 1 : scale > 4 ? 4 : scale;
    if (!G.wide_max) G.wide = G.wide_max = 480;
    {
        const char *mask = getenv("PES6_GLX");
        if (mask) g_glx = (int)strtol(mask, NULL, 0);
        fprintf(stderr, "ge_vk: fill-rate options 0x%X\n", g_glx);
    }
#if !defined(__ANDROID__) && !defined(PES6_VK_HEADLESS)
    fprintf(stderr, "ge_vk: only the Android surface is implemented\n");
    return -1;
#else
#ifndef PES6_VK_HEADLESS
    if (!pes6_vk_window) { fprintf(stderr, "ge_vk: no window\n"); return -1; }
    const char *iext[2] = { "VK_KHR_surface", "VK_KHR_android_surface" };
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.pApplicationName = "PES6"; app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ii = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ii.pApplicationInfo = &app; ii.enabledExtensionCount = 2; ii.ppEnabledExtensionNames = iext;
#else
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.pApplicationName = "PES6"; app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ii = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ii.pApplicationInfo = &app;                  /* tests (tools/ge_dump): no window, no surface */
#endif
    uint32_t np = 1;
    VkResult r;
    for (;;) {
        if (vk_open() != 0) return -1;
        r = vkCreateInstance(&ii, NULL, &G.inst);
        if (r == VK_SUCCESS) {
            vk_resolve(G.inst);
#ifndef PES6_VK_HEADLESS
            VkAndroidSurfaceCreateInfoKHR si = { VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR };
            si.window = (struct ANativeWindow *)pes6_vk_window;
            r = vkCreateAndroidSurfaceKHR(G.inst, &si, NULL, &G.surf);
#endif
            if (r == VK_SUCCESS) {
                np = 1;
                r = vkEnumeratePhysicalDevices(G.inst, &np, &G.phys);
                if ((r == VK_SUCCESS || r == VK_INCOMPLETE) && np >= 1) break;
                if (G.surf) vkDestroySurfaceKHR(G.inst, G.surf, NULL);
                G.surf = VK_NULL_HANDLE;
            }
            vkDestroyInstance(G.inst, NULL);
            G.inst = VK_NULL_HANDLE;
        }
        fprintf(stderr, "ge_vk: no Vulkan device (%d)\n", (int)r);
        return -1;
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(G.phys, &props);
    snprintf(G.gpu_name, sizeof G.gpu_name, "%s", props.deviceName);
    fprintf(stderr, "ge_vk: %s, Vulkan %u.%u\n", props.deviceName, VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion));
    /* Push constants have to take the whole draw state. The minimum a Vulkan device must offer is 128
     * bytes, which is the state before the hardware transform; a device that small keeps that and the
     * transform stays on the CPU (docs/43). */
    if (props.limits.maxPushConstantsSize < sizeof(vk_pc)) {
        g_pc_bytes = props.limits.maxPushConstantsSize & ~3u;
        fprintf(stderr, "ge_vk: push constants %u < %u: PES6_GPU_XFORM not available\n",
                props.limits.maxPushConstantsSize, (unsigned)sizeof(vk_pc));
    } else {
        g_xf_backend = 2;                    /* unskinned and skinned (docs/43) */
        _Static_assert(sizeof(vk_pc) <= 128, "a Vulkan device must take the draw state");
    }
    if (getenv("PES6_GPU_XFORM"))
        fprintf(stderr, "ge_vk: hardware vertex transform %s (push constants %u)\n",
                g_xf_backend ? "on" : "unavailable", g_pc_bytes);
    vkGetPhysicalDeviceMemoryProperties(G.phys, &G.mem);
    VkPhysicalDeviceFeatures feat;
    vkGetPhysicalDeviceFeatures(G.phys, &feat);
    G.depth_clamp = feat.depthClamp != 0;
    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(G.phys, &nq, NULL);
    VkQueueFamilyProperties qp[16];
    if (nq > 16) nq = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(G.phys, &nq, qp);
    G.qfam = UINT32_MAX;
    for (uint32_t i = 0; i < nq && G.qfam == UINT32_MAX; i++) {
        VkBool32 pres = VK_TRUE;
        if (G.surf) vkGetPhysicalDeviceSurfaceSupportKHR(G.phys, i, G.surf, &pres);
        if ((qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && pres) G.qfam = i;
    }
    if (G.qfam == UINT32_MAX) { fprintf(stderr, "ge_vk: no graphics queue that presents\n"); return -1; }
    G.compute = (qp[G.qfam].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    qi.queueFamilyIndex = G.qfam; qi.queueCount = 1; qi.pQueuePriorities = &prio;
    const char *dext[1] = { "VK_KHR_swapchain" };
    VkPhysicalDeviceFeatures en = { 0 };
    en.depthClamp = feat.depthClamp;
    VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi; di.enabledExtensionCount = G.surf ? 1 : 0; di.ppEnabledExtensionNames = dext;
    di.pEnabledFeatures = &en;
    VKOK(vkCreateDevice(G.phys, &di, NULL, &G.dev));
    vkGetDeviceQueue(G.dev, G.qfam, 0, &G.queue);
    perf_init(qp[G.qfam].timestampValidBits, props.limits.timestampPeriod);

    /* the one render pass: colour + depth, loaded and stored, always in their attachment layouts */
    VkAttachmentDescription at[2] = { { 0 }, { 0 } };
    at[0].format = COLOR_FMT; at[0].samples = VK_SAMPLE_COUNT_1_BIT;
    at[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; at[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at[0].initialLayout = at[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    at[1] = at[0];
    at[1].format = DEPTH_FMT;
    at[1].initialLayout = at[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    /* The colour is also the input attachment P6VK reads its destination from: GENERAL in the pass. */
    VkAttachmentReference cr = { 0, VK_IMAGE_LAYOUT_GENERAL }, dr = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp = { 0 };
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &cr; sp.pDepthStencilAttachment = &dr;
    sp.inputAttachmentCount = 1; sp.pInputAttachments = &cr;
    VkSubpassDependency dep[3] = { { 0 }, { 0 }, { 0 } };
    const VkPipelineStageFlags ST = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags AC = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[0].srcSubpass = VK_SUBPASS_EXTERNAL; dep[0].dstSubpass = 0; dep[0].srcStageMask = ST | VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep[0].dstStageMask = ST; dep[0].srcAccessMask = AC | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT; dep[0].dstAccessMask = AC;
    dep[1].srcSubpass = 0; dep[1].dstSubpass = VK_SUBPASS_EXTERNAL; dep[1].srcStageMask = ST;
    dep[1].dstStageMask = ST | VK_PIPELINE_STAGE_TRANSFER_BIT; dep[1].srcAccessMask = AC;
    dep[1].dstAccessMask = AC | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    dep[2].srcSubpass = 0; dep[2].dstSubpass = 0; dep[2].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
    dep[2].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT; dep[2].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep[2].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; dep[2].dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
    VkRenderPassCreateInfo rpi = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    rpi.attachmentCount = 2; rpi.pAttachments = at; rpi.subpassCount = 1; rpi.pSubpasses = &sp; rpi.dependencyCount = 3; rpi.pDependencies = dep;
    /* Variants that differ only in load/store actions are compatible with each other (same formats, same
     * layouts): the pipelines work with all of them. Index bits: 1 clear the colour, 2 clear the depth,
     * 4 do not keep the depth afterwards. On a tiler a CLEAR load never reads the image from memory and a
     * DONT_CARE store never writes it back. */
    for (int v = 0; v < 8; v++) {
        VkAttachmentDescription av[2] = { at[0], at[1] };
        av[0].loadOp = (v & 1) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        av[1].loadOp = (v & 2) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        av[1].storeOp = (v & 4) ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderPassCreateInfo rv = rpi;
        rv.pAttachments = av;
        VKOK(vkCreateRenderPass(G.dev, &rv, NULL, &G.rpv[v]));
    }
    G.rp = G.rpv[0];

    /* Binding 0 the texture; binding 1 the skinned draw's bones, lights and fog (dynamic offset). */
    VkDescriptorSetLayoutBinding lb[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL } };
    VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = 2; li.pBindings = lb;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &li, NULL, &G.dsl));
    VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, g_pc_bytes };
    VkDescriptorSetLayoutBinding mb[1] = {       /* gestures */
        { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL } };
    VkDescriptorSetLayoutCreateInfo mli = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    mli.bindingCount = 1; mli.pBindings = mb;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &mli, NULL, &g_morph_dsl));
    const VkDescriptorSetLayout sets[2] = { G.dsl, g_morph_dsl };
    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount = 2; pli.pSetLayouts = sets; pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pcr;
    VKOK(vkCreatePipelineLayout(G.dev, &pli, NULL, &G.pl));
    VkDescriptorPoolSize ps[3] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DS_TOTAL },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, VK_DS_TOTAL },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
    VkDescriptorPoolCreateInfo dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    /* vkFreeDescriptorSets only returns the sets to the pool when it was created with
     * FREE_DESCRIPTOR_SET_BIT. Without it the frees in vk_drop_tex_image were ignored: after
     * streaming ~16 500 textures (balls preview, match) the pool ran dry and every later draw
     * fell back to the dummy white texture (black text blocks, missing menus). */
    dpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dpi.maxSets = VK_DS_TOTAL + 2; dpi.poolSizeCount = 3; dpi.pPoolSizes = ps;
    VKOK(vkCreateDescriptorPool(G.dev, &dpi, NULL, &G.dpool));
    if (vk_make_buffer(VK_XF_RING, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                       &G.xfbuf, &G.xfmem, &G.xfmap) != 0) return -1;
    memset(G.xfmap, 0, VK_XF_BLOCK);             /* block 0: "no hardware transform" */
    if (vk_init_morph() != 0) return -1;
    VkShaderModuleCreateInfo mi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    mi.codeSize = sizeof ge_vert_spv; mi.pCode = ge_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.vs));
    mi.codeSize = sizeof ge_frag_spv; mi.pCode = ge_frag_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.fs));
    mi.codeSize = sizeof ov_vert_spv; mi.pCode = ov_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.ov_vs));
    mi.codeSize = sizeof ov_frag_spv; mi.pCode = ov_frag_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.ov_fs));
    vk_make_samplers();
    {   /* the lettering's: linear, clamped, whatever the player's choice for the game's textures */
        VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_LINEAR; si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; si.maxLod = 0.25f;
        VKOK(vkCreateSampler(G.dev, &si, NULL, &G.font_samp));
    }
    if (vk_init_frames() != 0) return -1;
    {   /* a 1x1 white texture for the draws without one: the pipeline layout always has a set */
        static const uint32_t white = 0xFFFFFFFFu;
        if (vk_upload_texture(&G.dummy, &white, 1, 1) != 0) return -1;
    }
    G.verts = (gl_vert *)malloc(sizeof(gl_vert) * GL_MAX_VERTS);
    if (!G.verts) return -1;
    g_idx = (uint32_t *)malloc(sizeof(uint32_t) * GL_MAX_VERTS);
    if (!g_idx) return -1;
    if (G.surf && vk_make_swapchain() != 0) return -1;
    gl_fixed_ready(0);     /* las mallas fijas de los cuerpos P6M: 130 ms si se crean en el saque */
    if (p2d_init() != 0) return -1;
    G.ready = 1;
    G.on = 1;
    return 0;
#endif
}

void pes6_ge_gl_raster(int on) { G.on = on && G.ready; }

void pes6_ge_gl_configure(int scale, int smooth_textures, int smooth_present) {
    if (scale > 0 && (scale > 4 ? 4 : scale) != G.scale) {
        G.scale = scale > 4 ? 4 : scale;
        gl_drop_all_targets();
    }
    if (G.smooth_tex != !!smooth_textures || !G.sampler[0]) {
        G.smooth_tex = !!smooth_textures;
        vkDeviceWaitIdle(G.dev);
        for (int i = 0; i < VK_DS_PER_TEX; i++) if (G.sampler[i]) vkDestroySampler(G.dev, G.sampler[i], NULL);
        vk_make_samplers();
        for (int i = 0; i < GL_TEX_CACHE; i++) if (G.tex[i].img_valid) vk_write_sets(&G.tex[i]);
        vk_write_sets(&G.dummy);
    }
    G.smooth_present = !!smooth_present;
    fprintf(stderr, "ge_vk: internal resolution %dx%d, textures %s, picture scaled %s\n", 480 * G.scale, 272 * G.scale,
            smooth_textures ? "smoothed" : "sharp", smooth_present ? "smoothly" : "sharp");
}

void pes6_ge_gl_set_wide_max(int max) {
    max = max < 480 ? 480 : max > 1024 ? 1024 : max & ~1;
    if (max == G.wide_max) return;
    if (G.ready) gl_drop_all_targets();
    G.wide_max = max;
    if (G.wide > max) G.wide = max;
}

static void set_wide_job(uint64_t w, uint64_t unused) {
    (void)unused;
    G.wide = (int)w < 480 ? 480 : (int)w > G.wide_max ? G.wide_max : (int)w;
    g_view_wide = G.wide;
}

void pes6_ge_gl_set_wide(int w) {
    static int last = -1;                /* the host asks every vblank */
    w &= ~1;
    if (w != last) { last = w; pes6_ge_post(set_wide_job, (uint64_t)w, 0); }
}

static uint32_t gl_fb_key(uint32_t addr) { return addr & 0x00FFFFFFu; }

static gl_target *gl_find_target(uint32_t addr, int create) {
    const uint32_t key = gl_fb_key(addr);
    gl_target *victim = NULL;
    for (int i = 0; i < GL_MAX_TARGETS; i++) {
        gl_target *t = &G.target[i];
        if (t->valid && t->addr == key) return t;
        if (!victim || (victim->valid && (!t->valid || t->drawn_at < victim->drawn_at))) victim = t;
    }
    if (!create) return NULL;
    if (victim->valid) {
        gl_flush();                      /* queued commands may still draw into it */
        vkDeviceWaitIdle(G.dev);
        gl_drop_target(victim);
    }
    if (gl_make_target(victim, G.wide_max * G.scale, 272 * G.scale) != 0) { gl_drop_target(victim); return NULL; }
    victim->addr = key;
    victim->drawn_at = 0;
    return victim;
}
static inline void gl_put(gl_vert *o, float x, float y, float z, float w, float u, float v, uint32_t col,
                          float fog) {
    o->x = x; o->y = y; o->z = z; o->w = w; o->u = u; o->v = v; o->col = col; o->fog = fog;
}

static int vk_blend_factor(int sel, int is_src) {
    switch (sel) {
    case 0:  return is_src ? VK_BLEND_FACTOR_DST_COLOR : VK_BLEND_FACTOR_SRC_COLOR;
    case 1:  return is_src ? VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 2: case 6:  return VK_BLEND_FACTOR_SRC_ALPHA;                 /* 6 is 2x: approximated */
    case 3: case 7:  return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 4: case 8:  return VK_BLEND_FACTOR_DST_ALPHA;
    case 5: case 9:  return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    default: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    }
}

/* Everything a draw call depends on. Consecutive primitives whose state is byte-for-byte equal are
 * merged into one call (see ge_gl.c). `fbo` and `tex` are 1 + an index into G.target / G.tex. */
typedef struct {
    int fbo, tex;
    int clamp_u, clamp_v;
    int sx0, sy0, sx1, sy1;
    float xf[4], zf[2], tex_size[2];
    float mx[16];                    /* model -> clip, when gx: the shader does the transform (docs/43) */
    int gx;                          /* 0 off, 1 unskinned, 2 skinned (the shader does the bones too) */
    int bone;                        /* the block with the bones, lights and fog of a skinned draw */
    int flat, clear, clear_color, clear_alpha, clear_depth;
    int tex_func, tex_alpha, linear, mip, min_linear;
    int dither;                  /* store as 5 bits a channel, after the GE's matrix */
    uint16_t dmx[4];
    uint32_t env, fix, mask, fog_col;
    int atest, atest_func, atest_ref, atest_mask;
    int ztest, ztest_func, zwrite;
    int blend, blend_a, blend_b, blend_eq;
    int wide;                        /* the frame's width in PSP pixels (480, or more in widescreen) */
    int keep_alpha;                  /* blending was dropped (gl_settle_opaque): destination alpha stays */
    int near_clip;                   /* a vertex crosses the near plane: the shader clips (PROG_CLIP) */
} gl_state;
/* PES6_GL_TIMING=1: wall time spent in each stage of gl_flush, printed every
 * 300 presents. The way to find which GL call a mobile driver stalls on. */
#include <time.h>
static int g_gl_timing = -1;
static uint64_t g_gl_flushes;
static inline uint64_t gl_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#define GL_T(i) do { if (g_gl_timing) { uint64_t _n = gl_now(); g_gl_ns[i] += _n - _t; _t = _n; } } while (0)

/* The frame so far: draw commands over one CPU-side vertex array. Nothing is
 * sent to the GPU until gl_flush() -- once per presented frame -- because on
 * a mobile driver (measured on Adreno 610) every write to a vertex buffer in
 * mid-frame costs ~0.7 ms, however it is done (glBufferData, glBufferSubData
 * or an unsynchronized map): ~200 batches made a match frame take 180 ms. */
typedef struct { gl_state st; uint32_t first, count; int fixed; uint32_t vbase; uint8_t p6m; uint32_t p2d; } gl_cmd;   /* fixed: indexed, from g_fix (vbase = its first vertex) */
#define GL_MAX_CMDS 16384
static gl_cmd *g_cmds;
static uint32_t g_ncmds, g_nverts;
/* The texture the draw_ctx describes, as a GL texture: decoded once and kept
 * until its address is seen with different parameters, palette or content.
 *
 * This runs for every textured primitive, so the common case must be nearly
 * free: what identifies the content (tex_hash, ge.c) is worked out once per
 * draw, entries are found through a small hash index (not a scan). */
static uint64_t g_flush_seq = 1;     /* counts the submissions of queued draws (gl_tex.queued) */
static int g_tex_opaque;             /* of the texture gl_texture just returned */

/* Past the soft limit, free the textures nobody has used for a while (PPSSPP: 200 frames, 6 for the palette
 * variants); past the hard limit, anything older than the frames still in flight. Runs every 13 frames.
 * A slot a queued draw points at is never touched. */
static void vk_tex_trim(void) {
    if (g_tex_bytes <= VK_TEX_SOFT) return;
    const uint64_t age_old = 200, age_clut = 6, age_min = 8;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1 && g_tex_bytes <= VK_TEX_HARD) break;
        for (int i = 0; i < GL_TEX_CACHE; i++) {
            gl_tex *e = &G.tex[i];
            if (!e->img_valid || !e->slab || e->queued == g_flush_seq) continue;
            const uint64_t idle = G.tick - e->used_at;
            if (idle >= (pass == 0 ? (e->clut_hash ? age_clut : age_old) : age_min)) vk_drop_tex_image(e);
            if (pass == 1 && g_tex_bytes <= VK_TEX_HARD) break;
        }
    }
}

GE_STAGE static int gl_texture(const draw_ctx *c) {
    const texture *t = &c->tex;
    const uint32_t addr = ((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0];
    tex_hash((texture *)t);
    const uint32_t ch = t->clut_hash;
    if (t->w > 512 || t->h > 512) return 0;
    /* Vulkan wants each level half the one above: stop at the first that is not. Las texturas
     * de reemplazo P6M con c->nmip>0 generan su propia cadena (hasta 1x1). */
    int levels = 1;
    if (t->repl && c->nmip > 0) {
        while (levels < 16 && ((t->w >> levels) > 0 || (t->h >> levels) > 0)) levels++;
    } else {
        while (levels <= c->nmip && c->mip[levels - 1].w == (t->w >> levels ? t->w >> levels : 1) &&
               c->mip[levels - 1].h == (t->h >> levels ? t->h >> levels : 1))
            levels++;
    }

    /* Open addressing on (address, palette, shape and replacement pointer). Las texturas P6M
     * comparten direccion/tamano/formato y solo cambian por `repl`; sin el puntero en el hash
     * las 34 de 128x128 caian en el mismo cubo y con 8 sondas se pisaban cada cuadro. */
    const uintptr_t rp = (uintptr_t)t->repl;
    uint32_t h = (addr * 2654435761u) ^ (ch * 40503u) ^ (uint32_t)(t->w << 4 | t->h << 16 | t->fmt);
    h ^= ((uint32_t)rp ^ (uint32_t)(rp >> 32)) * 2246822519u;
    h ^= h >> 15;
    gl_tex *e = NULL, *victim = NULL;
    for (int probe = 0; probe < 8; probe++) {
        gl_tex *x = &G.tex[(h + (uint32_t)probe) % GL_TEX_CACHE];
        if (x->img_valid && x->addr == addr && x->clut_hash == ch && x->w == t->w && x->h == t->h &&
            x->fmt == t->fmt && x->bufw == t->bufw && x->swizzled == t->swizzled && x->repl == t->repl && x->hd == t->hd) {
            e = x;
            break;
        }
        if (!victim || (victim->img_valid && (!x->img_valid || x->used_at < victim->used_at))) victim = x;
    }

    /* Content check on every use (a game may redraw a texture in place between
     * two primitives): the 48-sample hash of tex_hash (ge.c), once per draw. */
    const uint32_t dh = t->sample;
    if (e && e->data_hash == dh && e->levels >= levels) { e->used_at = G.tick; e->queued = g_flush_seq; g_tex_opaque = e->opaque; return (int)(e - G.tex) + 1; }
    if (!e) e = victim;

    static uint32_t pixels[512 * 512 * 2];      /* all the levels, one after another */
    const uint32_t *up = pixels;
    int uw = t->w, uh = t->h;
    pes6_mips mm = { 0 };
    uint32_t *hdbuf = NULL;
    int own_chain = 0;
    if (t->hd && t->hd_w <= 4096 && t->hd_h <= 4096) {
        up = t->hd; uw = t->hd_w; uh = t->hd_h;      /* a larger replacement, as it is (sampled 0..1) */
        if (levels > 1) {                            /* its own mips: the game's are sized for 256x128 */
            hdbuf = pes6_ge_mip_chain(t->hd, t->hd_w, t->hd_h, levels, &mm);
            if (hdbuf) { up = hdbuf; levels = mm.n; own_chain = 1; }
            else levels = 1;                         /* no chain: level 0 only, never mismatched mips */
        }
    } else if (t->repl && levels > 1) {
        hdbuf = pes6_ge_mip_chain(t->repl, t->w, t->h, levels, &mm);
        if (hdbuf) { up = hdbuf; uw = mm.w[0]; uh = mm.h[0]; levels = mm.n; own_chain = 1; }
        else levels = 1;
    } else {
        for (int y = 0; y < t->h; y++)
            for (int x = 0; x < t->w; x++) pixels[y * t->w + x] = tex_fetch(t, x, y);
    }
    size_t texels = (size_t)uw * (size_t)uh;
    for (int i = 1; i < levels; i++) {
        if (own_chain) {
            texels += (size_t)mm.w[i] * (size_t)mm.h[i];
            continue;
        }
        const texture l = mip_level(c, i);
        for (int y = 0; y < l.h; y++)
            for (int x = 0; x < l.w; x++) pixels[texels + (size_t)(y * l.w + x)] = tex_fetch(&l, x, y);
        texels += (size_t)l.w * (size_t)l.h;
    }
    /* Only a slot a queued draw still points at must wait for those draws to be sent: the copy is ordered
     * after everything already submitted and before what is submitted later, so any other slot can be
     * filled in the middle of a batch (one render pass per frame instead of one per texture). */
    if (e->queued == g_flush_seq) gl_flush();
    const int up_rc = vk_upload_mips(e, up, uw, uh, levels);
    if (up_rc != 0) { free(hdbuf); return 0; }
    e->queued = g_flush_seq;
    e->addr = addr; e->w = t->w; e->h = t->h; e->fmt = t->fmt; e->bufw = t->bufw;
    e->swizzled = t->swizzled; e->clut_hash = ch; e->data_hash = dh; e->repl = t->repl; e->hd = t->hd;
    e->used_at = G.tick;
    {
        uint32_t all = 0xFF000000u;
        for (size_t i = 0; i < texels; i++) all &= up[i];
        e->opaque = g_tex_opaque = (all >> 24) == 0xFF;
    }
    free(hdbuf);
    G.tex_uploads++;
    return (int)(e - G.tex) + 1;
}

/* A clear of colour, alpha and depth over the whole frame, in one flat colour: the game's way to start
 * one (eight 64 wide strips). Becomes vkCmdClearAttachments. Returns 1 if it was that. */
static int gl_full_clear(const gl_cmd *cmd) {
    const gl_state *st = &cmd->st;
    if (!(g_glx & GLX_CLEAR) || !st->clear_color || !st->clear_alpha || !st->clear_depth) return 0;
    if (st->sx0 > 0 || st->sy0 > 0 || st->sx1 < 479 || st->sy1 < 271 || cmd->count < 3) return 0;
    const uint32_t *ix = &g_idx[cmd->first];
    const gl_vert *v = G.verts, *v0 = &G.verts[ix[0]];
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, area = 0;
    for (uint32_t i = 0; i < cmd->count; i++) {
        const gl_vert *a = &v[ix[i]];
        if (a->col != v0->col || a->z != v0->z || a->w != 1.0f) return 0;
        x0 = fminf(x0, a->x); x1 = fmaxf(x1, a->x);
        y0 = fminf(y0, a->y); y1 = fmaxf(y1, a->y);
    }
    for (uint32_t i = 0; i + 2 < cmd->count; i += 3) {
        const gl_vert *a = &v[ix[i]], *b = &v[ix[i + 1]], *c = &v[ix[i + 2]];
        area += fabsf((b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y)) * 0.5f;
    }
    const float pad = (float)(st->wide - 480) / 2.0f;
    if (x0 > -pad || x1 < 480.0f + pad || y0 > 0.0f || y1 < 272.0f) return 0;
    if (area < (x1 - x0) * (y1 - y0) - 1.0f) return 0;           /* strips with gaps between them */
    return 1;
}

/* Where the commands being recorded stand: the open pass and what is bound in it. */
typedef struct {
    int tgt; VkPipeline pipe; VkDescriptorSet set; VkBuffer vbuf; VkDeviceSize vbase, ibase;
    VkDeviceSize xbase;              /* this flush's first block in the ring */
    uint32_t xoff;                   /* the dynamic offset bound for binding 1 */
    int have_vp, have_sc, have_bc, have_pc;                 /* dynamic state already set in this command buffer */
    int idx;                                                 /* the command being run (its place in g_cmds) */
    int end_frame;                                           /* this flush ends the frame: last passes need not keep their depth */
    const int *last;                                         /* last command of each target in this flush */
    VkViewport vp; VkRect2D sc; float bc[4]; vk_pc pc;
    int fixed;                       /* the bound vertex buffer is g_fix */
    int morph;                       /* set 1 (the gesture offsets) is bound in this command buffer */
} vk_rs;

static void vk_end_pass(VkCommandBuffer cb, vk_rs *rs) {
    if (!rs->tgt) return;
    vkCmdEndRenderPass(cb);
    perf_end(cb);
    rs->tgt = 0; rs->pipe = VK_NULL_HANDLE; rs->set = VK_NULL_HANDLE; rs->xoff = ~0u;
}

static VkBuffer g_fix, g_fix_idx;         /* fixed meshes and their 16-bit indices (below, gl_fixed_add) */
static uint32_t g_fix_used, g_fix_iused, g_fix_n;   /* (defined again below) */

#include "p6vk2d.c"          /* the 2D: P6VK's own renderer */

/* A P6VK 2D draw in the command order: opens its target's pass if needed, and leaves the GE's
 * bindings to be made again. */
static void p2d_run(VkCommandBuffer cb, vk_rs *rs, const gl_cmd *cmd) {
    const p2d_draw *d = &P2.draws[cmd->p2d - 1];
    gl_target *tg = &G.target[cmd->st.fbo - 1];
    if (rs->tgt != cmd->st.fbo) {
        vk_end_pass(cb, rs);
        int end = rs->idx;
        while (end < (int)g_ncmds && (int)g_cmds[end].st.fbo == cmd->st.fbo) end++;
        const int final_pass = rs->end_frame && rs->last[cmd->st.fbo] < end;
        const int clear = d->full_clear && (g_glx & GLX_CLEAR);
        int v = 0;
        if (clear) v |= 3; else if (!tg->depth_valid) v |= 2;
        if (final_pass) v |= 4;
        tg->depth_valid = !final_pass;
        VkClearValue cv[2];
        memset(cv, 0, sizeof cv);
        cv[0].color.float32[3] = 1.0f;
        cv[1].depthStencil.depth = 1.0f;
        if (clear) {
            memcpy(cv[0].color.float32, d->clear_rgba, sizeof d->clear_rgba);
            cv[1].depthStencil.depth = d->clear_z;
        }
        VkRenderPassBeginInfo bi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        bi.renderPass = G.rpv[v]; bi.framebuffer = tg->fb; bi.renderArea.extent.width = (uint32_t)tg->w; bi.renderArea.extent.height = (uint32_t)tg->h;
        bi.clearValueCount = 2; bi.pClearValues = cv;
        perf_pass(cb, v);
        vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
        B3.valid = 0;
        rs->tgt = cmd->st.fbo;
        G.target_switches++;
        if (clear) { rs->pipe = VK_NULL_HANDLE; rs->set = VK_NULL_HANDLE; rs->xoff = ~0u; rs->fixed = -1; G.draws++; return; }
    }
    p2d_record(cb, cmd->p2d - 1, cmd->st.fbo - 1);
    rs->pipe = VK_NULL_HANDLE; rs->set = VK_NULL_HANDLE; rs->xoff = ~0u;
    rs->have_vp = rs->have_sc = rs->have_bc = rs->have_pc = 0;
    rs->morph = 0;
    rs->fixed = -1;                     /* the vertex buffer bound is P6VK's */
    G.draws++;
}

/* Apply one command's state and draw it from the bound vertex buffer. */
static void gl_run(VkCommandBuffer cb, vk_rs *rs, const gl_cmd *cmd) {
    if (cmd->p2d) { p2d_run(cb, rs, cmd); return; }
    B3.valid = 0;
    const gl_state *st = &cmd->st;
    const int s = G.scale;
    gl_target *tg = &G.target[st->fbo - 1];
    const int clear_now = st->clear && gl_full_clear(cmd);
    int began_cleared = 0;
    if (rs->tgt != st->fbo) {
        vk_end_pass(cb, rs);
        /* The pass starts with a full clear: no load at all. If it is the last pass of this target in the frame's
         * last flush, its depth is not kept; the next pass then clears the depth instead of loading it. */
        int end = rs->idx;
        while (end < (int)g_ncmds && (int)g_cmds[end].st.fbo == st->fbo) end++;
        const int final_pass = rs->end_frame && rs->last[st->fbo] < end;
        int v = 0;
        if (clear_now) v |= 3; else if (!tg->depth_valid) v |= 2;
        if (final_pass) v |= 4;
        tg->depth_valid = !final_pass;
        VkClearValue cv[2];
        memset(cv, 0, sizeof cv);
        cv[0].color.float32[3] = 1.0f;
        cv[1].depthStencil.depth = 1.0f;
        if (clear_now) {
            const gl_vert *cvv = &G.verts[g_idx[cmd->first]];
            cv[0].color.float32[0] = CR(cvv[0].col) / 255.0f; cv[0].color.float32[1] = CG(cvv[0].col) / 255.0f;
            cv[0].color.float32[2] = CB(cvv[0].col) / 255.0f; cv[0].color.float32[3] = (cvv[0].col >> 24) / 255.0f;
            cv[1].depthStencil.depth = fminf(fmaxf(cvv[0].z / 65535.0f, 0.0f), 1.0f);
            began_cleared = 1;
        }
        VkRenderPassBeginInfo bi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        bi.renderPass = G.rpv[v]; bi.framebuffer = tg->fb; bi.renderArea.extent.width = (uint32_t)tg->w; bi.renderArea.extent.height = (uint32_t)tg->h;
        bi.clearValueCount = 2; bi.pClearValues = cv;
        perf_pass(cb, v);
        vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
        rs->tgt = st->fbo;
        VkDeviceSize off = rs->vbase;
        if (cmd->p6m) g_vk_p6m_vbuf++;
        vkCmdBindVertexBuffers(cb, 0, 1, &rs->vbuf, &off);
        rs->fixed = -1;             /* the first draw binds its indices (a pass may open with only a clear) */
        G.target_switches++;
    }
    if (clear_now && began_cleared) { G.draws++; return; }          /* the pass itself cleared */
    if (clear_now) {
        const gl_vert *v = &G.verts[g_idx[cmd->first]];
        VkClearAttachment ca[2] = { { 0 }, { 0 } };
        ca[0].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; ca[0].colorAttachment = 0;
        ca[0].clearValue.color.float32[0] = CR(v[0].col) / 255.0f; ca[0].clearValue.color.float32[1] = CG(v[0].col) / 255.0f;
        ca[0].clearValue.color.float32[2] = CB(v[0].col) / 255.0f; ca[0].clearValue.color.float32[3] = (v[0].col >> 24) / 255.0f;
        ca[1].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        ca[1].clearValue.depthStencil.depth = fminf(fmaxf(v[0].z / 65535.0f, 0.0f), 1.0f);
        VkClearRect cr = { { { 0, 0 }, { (uint32_t)tg->w, (uint32_t)tg->h } }, 0, 1 };
        vkCmdClearAttachments(cb, 2, ca, 1, &cr);
        G.draws++;
        return;
    }
    if (cmd->p6m) g_vk_p6m_cmds++;
    const int fast = (g_glx & GLX_FAST_MOD) && !st->clear && st->tex && st->tex_func == 0 && st->tex_alpha && !st->flat;
    vk_key k;
    memset(&k, 0, sizeof k);
    k.variant = (st->atest || !(g_glx & GLX_OPAQUE) ? PROG_ATEST : 0) | (fast ? PROG_FAST : 0) | (st->near_clip ? PROG_CLIP : 0);
    vk_pc pc;
    memset(&pc, 0, sizeof pc);
    const int pad = (st->wide - 480) / 2;            /* the 480 wide picture sits in the middle */
    memcpy(pc.xf, st->xf, sizeof pc.xf);
    pc.zw[0] = st->zf[0]; pc.zw[1] = st->zf[1]; pc.zw[2] = (float)pad; pc.zw[3] = st->wide * 0.5f;
    pc.tm[3] = st->flat;
    float blendc[4] = { 0, 0, 0, 1 };
    if (st->clear) {
        k.cmask = (st->clear_color ? 7 : 0) | (st->clear_alpha ? 8 : 0);
        k.ztest = st->clear_depth; k.zfunc = VK_COMPARE_OP_ALWAYS; k.zwrite = 1;
    } else {
        pc.tm[0] = st->tex != 0; pc.tm[1] = st->tex_func; pc.tm[2] = st->tex_alpha;
        pc.ts[0] = st->tex_size[0]; pc.ts[1] = st->tex_size[1];
        pc.ts[2] = CR(st->env) / 255.0f; pc.ts[3] = CG(st->env) / 255.0f; pc.env2[0] = CB(st->env) / 255.0f;
        pc.env2[1] = CR(st->fog_col) / 255.0f; pc.env2[2] = CG(st->fog_col) / 255.0f; pc.env2[3] = CB(st->fog_col) / 255.0f;
        if (st->dither) for (int y = 0; y < 4; y++) pc.dither[y] = st->dmx[y] | 0x10000u | (st->dither == 2 ? 0x20000u : 0) | ((uint32_t)s << 24);
        pc.at[0] = st->atest; pc.at[1] = st->atest_func; pc.at[2] = st->atest_ref; pc.at[3] = st->atest_mask;
        static const int ZF[8] = { VK_COMPARE_OP_NEVER, VK_COMPARE_OP_ALWAYS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_NOT_EQUAL,
                                   VK_COMPARE_OP_LESS, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_GREATER_OR_EQUAL };
        k.ztest = st->ztest; k.zfunc = ZF[st->ztest_func & 7]; k.zwrite = st->zwrite;
        const uint32_t m = st->mask;
        int wa = (m >> 24) != 0xFF && !st->keep_alpha;
        if (st->blend) {
            static const int EQ[6] = { VK_BLEND_OP_ADD, VK_BLEND_OP_SUBTRACT, VK_BLEND_OP_REVERSE_SUBTRACT,
                                       VK_BLEND_OP_MIN, VK_BLEND_OP_MAX, VK_BLEND_OP_ADD };
            k.blend = 1; k.eq = EQ[st->blend_eq > 5 ? 5 : st->blend_eq];
            k.src = vk_blend_factor(st->blend_a, 1); k.dst = vk_blend_factor(st->blend_b, 0);
            blendc[0] = CR(st->fix) / 255.0f; blendc[1] = CG(st->fix) / 255.0f; blendc[2] = CB(st->fix) / 255.0f;
            wa = 0;                  /* blending never touches destination alpha on a GE */
        }
        k.cmask = ((m & 0xFF) != 0xFF ? 1 : 0) | (((m >> 8) & 0xFF) != 0xFF ? 2 : 0) | (((m >> 16) & 0xFF) != 0xFF ? 4 : 0) | (wa ? 8 : 0);
    }
    VkPipeline p = vk_pipeline(&k);
    if (!p) return;
    if (p != rs->pipe) { if (cmd->p6m) g_vk_p6m_pipe++; vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p); rs->pipe = p; VKP.pipes++; }
    VkViewport vp = { 0, 0, (float)(st->wide * s), (float)(272 * s), 0.0f, 1.0f };
    if (!rs->have_vp || memcmp(&rs->vp, &vp, sizeof vp)) { if (cmd->p6m) g_vk_p6m_vp++; vkCmdSetViewport(cb, 0, 1, &vp); rs->vp = vp; rs->have_vp = 1; }
    VkRect2D sc;
    if (pad && st->sx0 <= 0 && st->sx1 >= 479) {     /* the whole screen: the whole wide frame */
        sc.offset.x = 0; sc.extent.width = (uint32_t)(st->wide * s);
    } else {
        sc.offset.x = (st->sx0 + pad) * s; sc.extent.width = (uint32_t)((st->sx1 - st->sx0 + 1) * s);
    }
    sc.offset.y = st->sy0 * s; sc.extent.height = (uint32_t)((st->sy1 - st->sy0 + 1) * s);
    if (!rs->have_sc || memcmp(&rs->sc, &sc, sizeof sc)) { if (cmd->p6m) g_vk_p6m_sc++; vkCmdSetScissor(cb, 0, 1, &sc); rs->sc = sc; rs->have_sc = 1; }
    if (!rs->have_bc || memcmp(rs->bc, blendc, sizeof blendc)) { if (cmd->p6m) g_vk_p6m_bc++; vkCmdSetBlendConstants(cb, blendc); memcpy(rs->bc, blendc, sizeof blendc); rs->have_bc = 1; }
    const gl_tex *tx = (!st->clear && st->tex) ? &G.tex[st->tex - 1] : &G.dummy;
    VkDescriptorSet ds = tx->set[(st->clamp_u ? 1 : 0) | (st->clamp_v ? 2 : 0) | (st->linear ? 4 : 0) | (st->mip ? (st->min_linear ? 16 : 8) : 0)];
    /* Without a block the draw reads the zeroed first one: mode 0, the CPU did everything. */
    const uint32_t xoff = st->bone >= 0
        ? (uint32_t)(rs->xbase + (VkDeviceSize)st->bone * VK_XF_BLOCK)
        : 0;                                     /* the zero block */
    if (!rs->morph) {          /* the pipelines declare it: bound once, whether a draw reads it or not */
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.pl, 1, 1, &g_morph_set, 0, NULL);
        rs->morph = 1;
    }
    if (ds != rs->set || xoff != rs->xoff) {
        if (cmd->p6m) g_vk_p6m_set++;
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.pl, 0, 1, &ds, 1, &xoff);
        rs->set = ds; rs->xoff = xoff;
        VKP.sets++;
    }
    if (!rs->have_pc || memcmp(&rs->pc, &pc, sizeof pc)) {
        if (cmd->p6m) g_vk_p6m_pc++;
        vkCmdPushConstants(cb, G.pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, g_pc_bytes, &pc);
        rs->pc = pc; rs->have_pc = 1;
    }
    if (cmd->fixed != rs->fixed) {          /* between this frame's vertices and the fixed ones */
        if (cmd->p6m) g_vk_p6m_vbuf++;
        const VkDeviceSize off = cmd->fixed ? 0 : rs->vbase;
        vkCmdBindVertexBuffers(cb, 0, 1, cmd->fixed ? &g_fix : &rs->vbuf, &off);
        if (cmd->fixed) vkCmdBindIndexBuffer(cb, g_fix_idx, 0, VK_INDEX_TYPE_UINT16);
        else            vkCmdBindIndexBuffer(cb, rs->vbuf, rs->ibase, VK_INDEX_TYPE_UINT32);
        rs->fixed = cmd->fixed;
    }
    if (cmd->p6m) g_vk_p6m_draws++;
    if (cmd->fixed) vkCmdDrawIndexed(cb, cmd->count, 1, cmd->first, (int32_t)cmd->vbase, 0);
    else            vkCmdDrawIndexed(cb, cmd->count, 1, cmd->first, 0, 0);
    G.draws++;
}
/* A primitive whose every pixel comes out with alpha 255 replaces what's behind it, whatever the
 * game's state says: an alpha test that 255 passes and "source alpha, one minus source alpha"
 * blending change nothing, and cost the GPU its early depth rejection and a read of the target.
 * Nearly all of a match frame is drawn with both on (docs/32 §10). */
GE_STAGE static void gl_settle_opaque(gl_state *st, const gl_vert *v, uint32_t count) {
    if (!(g_glx & GLX_OPAQUE) || st->clear || (!st->blend && !st->atest)) return;
    const int alpha_of_tex = st->tex && st->tex_alpha && st->tex_func != 1;
    if (alpha_of_tex && !g_tex_opaque) return;
    if (!(st->tex && st->tex_alpha && st->tex_func == 3))        /* "replace" ignores the vertices' alpha */
        for (uint32_t i = 0; i < count; i++)
            if ((v[i].col >> 24) != 0xFF) return;
    if (st->atest) {
        const int a = 255 & st->atest_mask, r = st->atest_ref & st->atest_mask, f = st->atest_func;
        const int pass = f == 1 || (f == 2 && a == r) || (f == 3 && a != r) || (f == 4 && a < r) ||
                         (f == 5 && a <= r) || (f == 6 && a > r) || (f == 7 && a >= r);
        if (pass) st->atest = st->atest_func = st->atest_ref = st->atest_mask = 0;
    }
    if (st->blend && st->blend_a == 2 && st->blend_b == 3 && st->blend_eq == 0) {
        st->blend = st->blend_a = st->blend_b = 0;
        st->fix = 0;
        st->keep_alpha = 1;
    }
}

/* PES6_GL_TIMING: what a frame is made of, for the fill-rate work (docs/32). */
static uint64_t g_gl_mix[8];         /* triangles: all, alpha tested, blended, no depth test; clears */
static char g_gl_first[160];
static void gl_note_frame(void) {
    for (uint32_t i = 0; i < g_ncmds; i++) {
        if (g_cmds[i].p2d) continue;
        const gl_state *st = &g_cmds[i].st;
        const uint64_t tris = g_cmds[i].count / 3;
        if (st->clear) { g_gl_mix[4]++; continue; }
        g_gl_mix[0] += tris;
        if (st->atest) g_gl_mix[1] += tris;
        if (st->blend) g_gl_mix[2] += tris;
        if (!st->ztest) g_gl_mix[3] += tris;
    }
    const gl_cmd *c = &g_cmds[0];
    if (c->fixed || c->p2d) return;
    const gl_vert *v = G.verts;
    const uint32_t *ix = &g_idx[c->first], last = c->count - 2 < c->count ? c->count - 2 : 0;
    snprintf(g_gl_first, sizeof g_gl_first, "first clear=%d c%d a%d d%d scissor %d,%d-%d,%d verts %u x %.0f..%.0f y %.0f..%.0f z %.0f col %08X",
             c->st.clear, c->st.clear_color, c->st.clear_alpha, c->st.clear_depth, c->st.sx0, c->st.sy0, c->st.sx1, c->st.sy1,
             c->count, v[ix[0]].x, v[ix[last]].x, v[ix[0]].y, v[ix[last]].y, v[ix[0]].z, v[ix[0]].col);
}

/* Send the frame so far: the vertices into this slot's buffer, then every command, in one command
 * buffer. Submitted at once; the fence of the frame's last submission (the present) says when it is over. */
static int g_end_frame;              /* set while the flush at the frame's end runs */
static void gl_flush(void) {
    if (!g_ncmds && !P2.nup) return;
    if (g_gl_timing < 0) g_gl_timing = getenv("PES6_GL_TIMING") != NULL;
    uint64_t _t = g_gl_timing ? gl_now() : 0;
    vk_frame_ready();
    vk_frame *f = &G.fr[G.fidx];
    const uint64_t rec0 = VKP.on ? wait_clock() : 0;     /* despues de la valla */
    const VkDeviceSize vbytes = (VkDeviceSize)g_nverts * sizeof(gl_vert);
    const VkDeviceSize ibytes = (VkDeviceSize)g_nidx * sizeof(uint32_t);
    const VkDeviceSize bytes = vbytes + ibytes;          /* the indices right after the vertices */
    /* Room for this flush in the slot's vertex buffer. A frame that needs more than the buffer grows
     * it once (a queue wait, once) instead of waiting the GPU every frame; a mid-frame wrap (several
     * flushes in one frame) waits, and it is counted so the log says whether it happens. */
    if (f->voff + bytes > f->vsize) {
        if (bytes > f->vsize) {
            VkDeviceSize need = 1;
            while (need < bytes * 2) need <<= 1;
            vkQueueWaitIdle(G.queue);
            vk_free_buffer(&f->vbuf, &f->vmem);
            if (vk_make_buffer(need, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &f->vbuf, &f->vmem, &f->vmap) != 0) return;
            f->vsize = need;
            g_vgrow++;
            fprintf(stderr, "ge_vk: vertex buffer %llu MB (%d grows)\n", (unsigned long long)(need >> 20), g_vgrow);
        } else {
            vkQueueWaitIdle(G.queue);
            g_vwrap++;
        }
        f->voff = 0;
    }
    memcpy((char *)f->vmap + f->voff, G.verts, (size_t)vbytes);
    memcpy((char *)f->vmap + f->voff + vbytes, g_idx, (size_t)ibytes);
    /* The skinned blocks of this flush go into the frame's region; the draw binds its own. */
    const VkDeviceSize xbytes = (VkDeviceSize)g_xf_nblocks * VK_XF_BLOCK;
    if (g_xf_used + xbytes > VK_XF_RING) {       /* the ring is full: wait for the GPU, start over */
        vkQueueWaitIdle(G.queue);
        g_xf_used = VK_XF_BLOCK;
        g_xf_wraps++;
        if (G.xfmap) memset(G.xfmap, 0, VK_XF_BLOCK);
    }
    const VkDeviceSize xbase = g_xf_used;
    if (xbytes) memcpy((char *)G.xfmap + xbase, g_xf_blocks, (size_t)xbytes);
    g_xf_used += xbytes;
    if (g_xf_capped && !g_xf_warn) {
        g_xf_warn = 1;
        fprintf(stderr, "ge_vk: the transform ring filled (%d blocks): %d primitives on the CPU\n",
                XF_MAX_BLOCKS, g_xf_capped);
        if (g_xf_wraps) fprintf(stderr, "ge_vk: transform ring wraps %d\n", g_xf_wraps);
    }
    vk_rs rs = { 0 };
    rs.vbuf = f->vbuf; rs.vbase = f->voff; rs.ibase = f->voff + vbytes; rs.xoff = ~0u;
    rs.xbase = xbase;
    f->voff += (bytes + 15) & ~(VkDeviceSize)15;
    GL_T(3);                         /* vertex copy */
    VkCommandBuffer cb;
    if (f->dcb_n < 8) {
        cb = f->dcb[f->dcb_n++];
        vkResetCommandBuffer(cb, 0);
    } else {                                 /* more flushes than buffers: one of its own (rare) */
        VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        ai.commandPool = f->pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(G.dev, &ai, &cb) != VK_SUCCESS) {
            g_ncmds = g_nverts = g_nidx = g_xf_nblocks = 0; g_xf_last1 = -1; g_flush_seq++;
            p2d_batch_done();
            return;
        }
    }
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    if (g_gl_timing) gl_note_frame();
    int last_of[GL_MAX_TARGETS + 1];
    for (int t = 0; t <= GL_MAX_TARGETS; t++) last_of[t] = -1;
    for (uint32_t i = 0; i < g_ncmds; i++) last_of[g_cmds[i].st.fbo] = (int)i;
    rs.last = last_of; rs.end_frame = g_end_frame;
    p2d_record_uploads(cb);
    for (uint32_t i = 0; i < g_ncmds; i++) { rs.idx = (int)i; gl_run(cb, &rs, &g_cmds[i]); }
    vk_end_pass(cb, &rs);
    vkEndCommandBuffer(cb);
    vk_up_flush();                   /* the textures this frame needed, one submit, before the draws */
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    {   /* con cuerpos PS2: una linea por envio, para ver en el log que pasaba justo antes de un cierre */
        static int trace = -1;
        static unsigned n_trace;
        if (trace < 0) trace = getenv("PES6_VK_TRACE") != NULL;
        if (trace && n_trace < 3000 && (g_fix_n || g_nverts > 20000)) {
            n_trace++;
            fprintf(stderr, "[vk] envio %u: %u vertices, %u ordenes, %u bloques de huesos, buffer %u/%u KB, fijas %u v %u i, %u mallas\n",
                    n_trace, (unsigned)g_nverts, (unsigned)g_ncmds, (unsigned)g_xf_nblocks, (unsigned)(f->voff >> 10),
                    (unsigned)(f->vsize >> 10), g_fix_used, g_fix_iused, g_fix_n);
        }
    }
    {
        const VkResult sr = vkQueueSubmit(G.queue, 1, &si, VK_NULL_HANDLE);
        if (sr != VK_SUCCESS) fprintf(stderr, "ge_vk: vkQueueSubmit devolvio %d\n", (int)sr);
    }
    GL_T(4);                         /* record + submit */
    if (VKP.on) VKP.rec_ns += (double)(wait_clock() - rec0);
    g_gl_flushes++;
    g_gl_ns[0] += g_ncmds;           /* reused as a command counter */
    p2d_batch_done();
    g_ncmds = g_nverts = g_nidx = g_xf_nblocks = 0;
    g_xf_last1 = -1;
    g_flush_seq++;
}
/* The state a primitive is drawn with, from the draw_ctx and the GE registers. */
GE_STAGE static int gl_state_of(const draw_ctx *c, uint32_t type, gl_state *out) {
    const int through = (int)((S.cmd[C_VTYPE] >> 23) & 1);
    const int screen = through || type == 6;     /* sprites are projected on the CPU */

    gl_state st;
    memset(&st, 0, sizeof st);                   /* padding too: states are compared with memcmp */
    st.bone = -1;                                /* no block: the draw reads the zero one */
    const uint32_t fbp = ((S.cmd[C_FBW] & 0xFF0000u) << 8) | S.cmd[C_FBP];
    gl_target *tg = gl_find_target(fbp, 1);
    if (!tg) return 0;
    tg->drawn_at = G.tick + 1;
    st.fbo = (int)(tg - G.target) + 1;
    st.sx0 = c->sx0; st.sy0 = c->sy0; st.sx1 = c->sx1; st.sy1 = c->sy1;
    st.wide = G.wide;
    if (!screen && g_xf_prim) {          /* the matrix and the mode travel in the draw's block */
        st.gx = g_xf_prim;
        st.bone = g_xf_bone;
    }
    const float pad = (float)(G.wide - 480) / 2.0f;
    if (screen) {
        st.xf[0] = 1; st.xf[2] = 1; st.zf[0] = 1;
    } else {
        st.xf[0] = vp_xscale();
        st.xf[1] = f24(S.cmd[C_VPXCENTER]) - (float)(S.cmd[C_OFFSETX] & 0xFFFF) / 16.0f;
        st.xf[2] = f24(S.cmd[C_VPYSCALE]);
        st.xf[3] = f24(S.cmd[C_VPYCENTER]) - (float)(S.cmd[C_OFFSETY] & 0xFFFF) / 16.0f;
        st.zf[0] = f24(S.cmd[C_VPZSCALE]);
        st.zf[1] = f24(S.cmd[C_VPZCENTER]);
    }
    st.flat = !c->gouraud;
    st.tex_size[0] = st.tex_size[1] = 1;
    if (c->clear) {
        st.clear = 1; st.clear_color = c->clear_color; st.clear_alpha = c->clear_alpha; st.clear_depth = c->clear_depth;
    } else {
        if (c->textured) {
            /* A cache miss uploads a texture, which flushes the queued commands: do it
             * before anything is queued under the new state. */
            st.tex = gl_texture(c);
            if (st.tex) {
                st.clamp_u = c->tex.clamp_u; st.clamp_v = c->tex.clamp_v;
                st.tex_size[0] = (float)c->tex.w; st.tex_size[1] = (float)c->tex.h;
                st.tex_func = c->tex_func; st.tex_alpha = c->tex_alpha; st.linear = c->linear; st.mip = c->nmip > 0; st.min_linear = c->min_linear;
                if (c->tex_func == 2) st.env = c->env & 0xFFFFFFu;
            }
        }
        if (c->atest) { st.atest = 1; st.atest_func = c->atest_func; st.atest_ref = c->atest_ref; st.atest_mask = c->atest_mask; }
        if (c->ztest) { st.ztest = 1; st.ztest_func = c->ztest_func; st.zwrite = c->zwrite; }
        if (c->blend) {
            st.blend = 1; st.blend_a = c->blend_a; st.blend_b = c->blend_b; st.blend_eq = c->blend_eq;
            if (c->blend_a >= 10 || c->blend_b >= 10) st.fix = (c->blend_a >= 10 ? c->fix_a : c->fix_b) & 0xFFFFFFu;
        }
        st.mask = c->write_mask;
        if (c->fog) st.fog_col = c->fog_col;
        /* The target is RGBA8, so the quantization is ours, and it is right only for a pixel that
         * nothing is mixed into: unblended draws, and the opaque pixels of ordinary alpha blending
         * (a match frame is drawn entirely with blending on). */
        const int over = c->blend && c->blend_a == 2 && c->blend_b == 3 && c->blend_eq == 0;
        if (c->dither && c->fb_fmt == 1 && (!c->blend || over)) {
            st.dither = over ? 2 : 1;
            for (int y = 0; y < 4; y++) st.dmx[y] = (uint16_t)S.cmd[C_DITHER0 + y];
        }
    }

    *out = st;                                   /* whole bytes: compared with memcmp */
    return 1;
}

/* One transformed vertex as the GPU reads it (model space when the shader transforms). */
static inline void gl_put_vert(gl_vert *o, const svert *v, int through) {
    if (through) gl_put(o, v->x, v->y, v->z, 1, v->u, v->v, v->col, 1.0f);
    else         gl_put(o, v->cx, v->cy, v->cz, v->cw, v->u, v->v, v->col, v->fog);
    if (g_xf_prim) { memcpy(o->nrm, v->nrm, sizeof o->nrm); if (g_xf_prim == 2) memcpy(o->wt, v->wt, sizeof o->wt); }
}

/* Meshes that never change (the PS2 bodies: model space, the bones travel in the draw's block) live in
 * a buffer of their own: written once, then drawn every frame without the CPU touching a vertex.
 * They are indexed: a body repeats each vertex in about three triangles, so only the distinct ones are
 * stored (3x less memory) and the triangles are 16-bit indices into them. */
#define GL_FIXED_IDX   (1u << 21)                /* 4 MB of 16-bit indices */
#define GL_FIXED_SLOTS 4096
typedef struct { uint64_t key; uint32_t first, count, vfirst; int opaque; float bb[6]; } gl_fixed;   /* first/count: indices; bb: model bounds */
static VkBuffer g_fix, g_fix_idx;
static VkDeviceMemory g_fix_mem, g_fix_idx_mem;
static void *g_fix_map, *g_fix_idx_map;
static gl_fixed g_fixed[GL_FIXED_SLOTS];
static uint32_t g_fix_used, g_fix_iused, g_fix_n;
static uint32_t g_fix_peak_v, g_fix_peak_i, g_fix_resets;     /* for the memory line of the log */

static const gl_fixed *gl_fixed_find(uint64_t key) {
    for (uint32_t i = 0; i < 16; i++) {
        const gl_fixed *e = &g_fixed[(key + i) % GL_FIXED_SLOTS];
        if (e->key == key) return e;
    }
    return NULL;
}

/* Room for one more draw, and for up to n new vertices (the triangles' corners: the distinct ones are
 * fewer): called before the draw's bone block is made, because a flush here forgets the blocks. */
static int gl_fixed_ready(uint32_t n) {
    if (!g_cmds && !(g_cmds = (gl_cmd *)malloc(sizeof(gl_cmd) * GL_MAX_CMDS))) return 0;
    if (!g_fix) {
        if (vk_make_buffer(sizeof(gl_vert) * (VkDeviceSize)GL_FIXED_VERTS, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                           &g_fix, &g_fix_mem, &g_fix_map) != 0) { g_fix = VK_NULL_HANDLE; return 0; }
        if (vk_make_buffer(sizeof(uint16_t) * (VkDeviceSize)GL_FIXED_IDX, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                           &g_fix_idx, &g_fix_idx_mem, &g_fix_idx_map) != 0) {
            vk_free_buffer(&g_fix, &g_fix_mem);
            g_fix = g_fix_idx = VK_NULL_HANDLE;
            return 0;
        }
        fprintf(stderr, "ge_vk: fixed meshes: %u MB of vertices, %u MB of indices\n",
                (unsigned)((sizeof(gl_vert) * GL_FIXED_VERTS) >> 20), (unsigned)((sizeof(uint16_t) * GL_FIXED_IDX) >> 20));
    }
    if (g_ncmds == GL_MAX_CMDS) gl_flush();
    if (g_fix_used + n > GL_FIXED_VERTS || g_fix_iused + n > GL_FIXED_IDX || g_fix_n >= GL_FIXED_SLOTS / 2) {     /* full: start over */
        gl_flush();
        vkQueueWaitIdle(G.queue);
        memset(g_fixed, 0, sizeof g_fixed);
        g_fix_used = g_fix_iused = g_fix_n = 0;
        g_fix_resets++;
    }
    return n <= GL_FIXED_VERTS && n <= GL_FIXED_IDX;
}

/* Where mesh `uid`'s offsets start in the gesture buffer, uploading them the first time; -1 if they
 * don't fit. `morph` is pes6_ge_mesh's: 15 blocks of nv x 3 floats. Call before gl_fixed_ready: making
 * room starts the fixed meshes over too (their vertices hold slots of this buffer). */
static int64_t gl_morph_ready(uint64_t uid, uint32_t nv, const float *morph) {
    for (uint32_t i = 0; i < g_morph_n; i++)
        if (g_morph_mesh[i].uid == uid) return g_morph_mesh[i].base;
    if (!g_morph_map || nv > GL_MORPH_VERTS) return -1;
    if (g_morph_used + nv > GL_MORPH_VERTS || g_morph_n == GL_MORPH_MESHES) {
        gl_flush();
        vkQueueWaitIdle(G.queue);
        memset(g_fixed, 0, sizeof g_fixed);
        g_fix_used = g_fix_iused = g_fix_n = 0;
        g_morph_n = g_morph_used = 0;
        fprintf(stderr, "ge_vk: gesture buffer full, started over (%u)\n", ++g_morph_resets);
    }
    const uint32_t base = g_morph_used;
    float *out = (float *)g_morph_map + (size_t)base * 45;
    for (uint32_t v = 0; v < nv; v++)                /* by vertex, as the shader reads them */
        for (int t = 0; t < 15; t++)
            memcpy(out + (size_t)v * 45 + t * 3, morph + ((size_t)t * nv + v) * 3, 3 * sizeof(float));
    g_morph_mesh[g_morph_n].uid = uid;
    g_morph_mesh[g_morph_n++].base = base;
    g_morph_used += nv;
    if (g_morph_n == 1 && !g_morph_resets) fprintf(stderr, "ge_vk: face gestures on the GPU (%u vertices)\n", nv);
    return base;
}

/* Keep the triangles in g_verts[0..n) (g_xf_prim set) under `key`; gl_fixed_ready(n) came first.
 * morph_base >= 0 (mode 3): each vertex carries its slot in the gesture buffer.
 * src[k] is the mesh vertex that corner k was made from (0xFFFFFFFF: no sharing): corners from the
 * same one are the same vertex, so it is stored once. */
static const gl_fixed *gl_fixed_add(uint64_t key, uint32_t n, const uint32_t *src, int64_t morph_base) {
    static uint32_t slot_of[65536], stamp_of[65536], gen;
    for (uint32_t i = 0; i < 16; i++) {
        gl_fixed *e = &g_fixed[(key + i) % GL_FIXED_SLOTS];
        if (e->key) continue;
        gl_vert *out = (gl_vert *)g_fix_map + g_fix_used;
        uint16_t *idx = (uint16_t *)g_fix_idx_map + g_fix_iused;
        uint32_t nv = 0;
        int opaque = 1;
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        gen++;
        for (uint32_t k = 0; k < n; k++) {
            const uint32_t s = src[k];
            if (s < 65536 && stamp_of[s] == gen) { idx[k] = (uint16_t)slot_of[s]; continue; }
            if (nv >= 65536) return NULL;                   /* does not fit 16 bits: drawn the plain way */
            gl_vert v;
            memset(&v, 0, sizeof v);
            gl_put_vert(&v, &g_verts[k], 0);
            if (morph_base >= 0) {
                if (s == 0xFFFFFFFFu) return NULL;
                const uint32_t slot = (uint32_t)morph_base + s;
                for (int i = 0; i < 4; i++) v.wt[i] = (uint8_t)(slot >> (8 * i));
            }
            opaque &= (v.col >> 24) == 0xFF;
            out[nv] = v;
            if (v.x < lo[0]) lo[0] = v.x; if (v.x > hi[0]) hi[0] = v.x;
            if (v.y < lo[1]) lo[1] = v.y; if (v.y > hi[1]) hi[1] = v.y;
            if (v.z < lo[2]) lo[2] = v.z; if (v.z > hi[2]) hi[2] = v.z;
            if (s < 65536) { stamp_of[s] = gen; slot_of[s] = nv; }
            idx[k] = (uint16_t)nv++;
        }
        *e = (gl_fixed){ key, g_fix_iused, n, g_fix_used, opaque, { lo[0], hi[0], lo[1], hi[1], lo[2], hi[2] } };
        g_fix_used += nv;
        g_fix_iused += n;
        g_fix_n++;
        if (g_fix_used > g_fix_peak_v) g_fix_peak_v = g_fix_used;
        if (g_fix_iused > g_fix_peak_i) g_fix_peak_i = g_fix_iused;
        return e;
    }
    return NULL;
}

GE_STAGE static void gl_draw_fixed(const draw_ctx *c, const gl_fixed *e) {
    gl_state st;
    if (!gl_state_of(c, 3, &st)) return;
    if (g_ncmds == GL_MAX_CMDS) return;
    if (st.gx == 1) {          /* mode 1: the matrix is the same pvw used by ge.vert (g_xf_m) */
        const float ax = g_xf_m[2] + g_xf_m[3], ay = g_xf_m[6] + g_xf_m[7],
                    az = g_xf_m[10] + g_xf_m[11], ac = g_xf_m[14] + g_xf_m[15];
        const float lo = ac + (ax >= 0.0f ? ax * e->bb[0] : ax * e->bb[1]) +
                              (ay >= 0.0f ? ay * e->bb[2] : ay * e->bb[3]) +
                              (az >= 0.0f ? az * e->bb[4] : az * e->bb[5]);
        st.near_clip = lo < 0.0f;
    } else {
        st.near_clip = 1;      /* bones or face gestures: the shader computes the position */
    }
    gl_vert probe;
    probe.col = e->opaque ? 0xFF000000u : 0;
    gl_settle_opaque(&st, &probe, 1);
    g_cmds[g_ncmds].st = st;
    g_cmds[g_ncmds].first = e->first;
    g_cmds[g_ncmds].count = e->count;
    g_cmds[g_ncmds].fixed = 1;
    g_cmds[g_ncmds].vbase = e->vfirst;
    g_cmds[g_ncmds].p2d = 0;                 /* the slot is reused: it may hold an earlier P6VK draw */
    g_cmds[g_ncmds].p6m = (uint8_t)(g_p6m_scene_active != 0);
    g_ncmds++;
    G.prims++;
}

/* Queue the n transformed vertices in g_verts as primitive `type`. */
GE_STAGE static void gl_draw(const draw_ctx *c, uint32_t type, uint32_t n) {
    const int through = (int)((S.cmd[C_VTYPE] >> 23) & 1);
    const int screen = through || type == 6;
    const float pad = (float)(G.wide - 480) / 2.0f;
    gl_state st;
    if (!gl_state_of(c, type, &st)) return;

    if (!g_cmds && !(g_cmds = (gl_cmd *)malloc(sizeof(gl_cmd) * GL_MAX_CMDS))) return;
    if (g_nverts + n * 3 > GL_MAX_VERTS || g_nidx + n * 3 > GL_MAX_VERTS || g_ncmds == GL_MAX_CMDS) gl_flush();
    gl_vert *out = G.verts + g_nverts;
    uint32_t *ix = g_idx + g_nidx;
    const uint32_t base = g_nverts;
    uint32_t nv = 0, count = 0;       /* vertices written; indices written */
    /* 2D in a wide frame is stretched triangle by triangle below: there each corner stays its own. */
    const int share = type != 6 && !(screen && pad > 0);
#define PUT(SRC) gl_put_vert(&out[nv++], (SRC), through)
#define TRI(A, B, C) do { if (share) { ix[count++] = base + (A); ix[count++] = base + (B); ix[count++] = base + (C); } \
        else { PUT(&g_verts[A]); PUT(&g_verts[B]); PUT(&g_verts[C]); } } while (0)
    if (share && n >= 3)
        for (uint32_t i = 0, used = (type == 4 || type == 5) ? n : n - n % 3; i < used; i++) PUT(&g_verts[i]);
    if (type == 6) {
        for (uint32_t i = 0; i + 1 < n; i += 2) {
            const svert *a = &g_verts[i], *b = &g_verts[i + 1];
            if (a->clipped || b->clipped) continue;
            float x0 = a->x, x1 = b->x, y0 = a->y, y1 = b->y, u0 = a->u, u1 = b->u, v0 = a->v, v1 = b->v;
            if (x0 > x1) { float t = x0; x0 = x1; x1 = t; t = u0; u0 = u1; u1 = t; }
            if (y0 > y1) { float t = y0; y0 = y1; y1 = t; t = v0; v0 = v1; v1 = t; }
            gl_put(&out[nv++], x0, y0, b->z, 1, u0, v0, b->col, b->fog);
            gl_put(&out[nv++], x1, y0, b->z, 1, u1, v0, b->col, b->fog);
            gl_put(&out[nv++], x0, y1, b->z, 1, u0, v1, b->col, b->fog);
            gl_put(&out[nv++], x1, y0, b->z, 1, u1, v0, b->col, b->fog);
            gl_put(&out[nv++], x1, y1, b->z, 1, u1, v1, b->col, b->fog);
            gl_put(&out[nv++], x0, y1, b->z, 1, u0, v1, b->col, b->fog);
        }
    } else if (type == 4) {
        /* Strips and fans become plain triangles so they can share a call.
         * The last vertex stays last: it is the one flat shading takes. */
        if (share) {
            uint32_t *q = ix;
            for (uint32_t i = 0, v = base; i + 2 < n; i++, v++, q += 3) { q[0] = v; q[1] = v + 1; q[2] = v + 2; }
            count = (uint32_t)(q - ix);
        } else for (uint32_t i = 0; i + 2 < n; i++) TRI(i, i + 1, i + 2);
    } else if (type == 5) {
        for (uint32_t i = 1; i + 1 < n; i++) TRI(0, i, i + 1);
    } else {
        for (uint32_t i = 0; i + 2 < n; i += 3) TRI(i, i + 1, i + 2);
    }
    if (!share)
        for (; count < nv; count++) ix[count] = base + count;
#undef TRI
#undef PUT
    /* Widescreen: 2D across the whole screen (a backdrop, a fade, a title bar) is stretched to the
     * whole wide frame; the rest of the 2D stays in the middle 480 (docs/31). Across the whole
     * screen: one triangle, or a draw of pieces at least 32 wide that together are (backdrops and
     * clears come in 64-wide slices; a line of text is narrower pieces). */
    if (screen && pad > 0 && count >= 3) {
        const float k = (240.0f + pad) / 240.0f;
        float all_lo = 1e9f, all_hi = -1e9f, narrowest = 1e9f;
        for (uint32_t i = 0; i + 2 < count; i += 3) {
            const gl_vert *t = &out[i];
            const float lo = fminf(t[0].x, fminf(t[1].x, t[2].x)), hi = fmaxf(t[0].x, fmaxf(t[1].x, t[2].x));
            all_lo = fminf(all_lo, lo); all_hi = fmaxf(all_hi, hi); narrowest = fminf(narrowest, hi - lo);
        }
        const int whole = all_lo <= 0.0f && all_hi >= 480.0f && narrowest >= 32.0f;
        for (uint32_t i = 0; i + 2 < count; i += 3) {
            gl_vert *t = &out[i];
            const float lo = fminf(t[0].x, fminf(t[1].x, t[2].x)), hi = fmaxf(t[0].x, fmaxf(t[1].x, t[2].x));
            if (whole || (lo <= 0.0f && hi >= 480.0f))
                for (int m = 0; m < 3; m++) t[m].x = (t[m].x - 240.0f) * k + 240.0f;
        }
    }
    if (count) {
        if (!screen) {
            if (st.gx == 0) {
                for (uint32_t i = 0; i < nv; i++)
                    if (out[i].z + out[i].w < 0.0f) { st.near_clip = 1; break; }
            } else if (st.gx == 1) {
                const float ax = g_xf_m[2] + g_xf_m[3], ay = g_xf_m[6] + g_xf_m[7],
                            az = g_xf_m[10] + g_xf_m[11], ac = g_xf_m[14] + g_xf_m[15];
                for (uint32_t i = 0; i < nv; i++)
                    if (out[i].x * ax + out[i].y * ay + out[i].z * az + ac < 0.0f) { st.near_clip = 1; break; }
            } else {
                st.near_clip = 1;      /* bones o gestos: la posición la calcula el shader */
            }
        }
        gl_settle_opaque(&st, out, nv);
        /* Same state as the previous command: it simply grows. */
        const uint8_t p6m_tag = (uint8_t)(g_p6m_scene_active != 0);
        if (g_ncmds && !g_cmds[g_ncmds - 1].fixed && g_cmds[g_ncmds - 1].p6m == p6m_tag && !g_cmds[g_ncmds - 1].p2d &&
            memcmp(&st, &g_cmds[g_ncmds - 1].st, sizeof st) == 0) {
            g_cmds[g_ncmds - 1].count += count;
        } else {
            g_cmds[g_ncmds].st = st;
            g_cmds[g_ncmds].first = g_nidx;
            g_cmds[g_ncmds].count = count;
            g_cmds[g_ncmds].fixed = 0;
            g_cmds[g_ncmds].p6m = p6m_tag;
            g_cmds[g_ncmds].p2d = 0;
            g_ncmds++;
        }
        g_nverts += nv;
        g_nidx += count;
    }
    G.prims++;
}

/* ---- presenting and reading back --------------------------------------------------------------- */

/* The upright picture's image (lg_w x lg_h), made when the window changes; leaves it in TRANSFER_DST. */
static int vk_rot_target(VkCommandBuffer cb, int w, int h) {
    if (G.rtex.img_valid && (G.rtex_w != w || G.rtex_h != h)) { vkDeviceWaitIdle(G.dev); vk_drop_tex_image(&G.rtex); }
    if (!G.rtex.img_valid) {
        if (vk_make_image(w, h, COLOR_FMT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                          &G.rtex.img, &G.rtex.mem, &G.rtex.view) != 0) return -1;
        G.rtex.img_valid = 1; G.rtex_w = w; G.rtex_h = h;
        if (!G.rtex.set[0]) {
            VkDescriptorSetLayout l16[VK_DS_PER_TEX];
            for (int k = 0; k < VK_DS_PER_TEX; k++) l16[k] = G.dsl;
            VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            ai.descriptorPool = G.dpool; ai.descriptorSetCount = VK_DS_PER_TEX; ai.pSetLayouts = l16;
            VKOK(vkAllocateDescriptorSets(G.dev, &ai, G.rtex.set));
        }
        vk_write_sets(&G.rtex);
    }
    vk_barrier(cb, G.rtex.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    return 0;
}

static void vk_ov_begin(VkCommandBuffer cb) {
    VkRenderPassBeginInfo bi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    bi.renderPass = G.ov_rp; bi.framebuffer = G.sc_fb[G.pend.idx]; bi.renderArea.extent = G.sc_ext;
    vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_pipe);
    VkViewport vp = { 0, 0, (float)G.sc_ext.width, (float)G.sc_ext.height, 0.0f, 1.0f };
    VkRect2D sc = { { 0, 0 }, G.sc_ext };
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    G.pend.in_ov = 1;
}

/* Turn the upright picture onto the pre-rotated swapchain: one quad over the window (ov.frag shape 20). */
static void vk_rot_quad(VkCommandBuffer cb) {
    vk_frame *f = &G.fr[G.fidx];
    float v[6][10];
    static const float c[6][2] = { {0,0}, {1,0}, {1,1}, {0,0}, {1,1}, {0,1} };
    for (int i = 0; i < 6; i++) {
        v[i][0] = c[i][0] * (float)G.lg_w; v[i][1] = c[i][1] * (float)G.lg_h;
        v[i][2] = c[i][0]; v[i][3] = c[i][1];
        v[i][4] = v[i][5] = v[i][6] = 1.0f;
        v[i][7] = 20.0f; v[i][8] = 0.0f; v[i][9] = 1.0f;
    }
    const VkDeviceSize bytes = sizeof v, off = f->voff;
    if (off + bytes > f->vsize) return;
    memcpy((char *)f->vmap + off, v, sizeof v);
    f->voff += (bytes + 15) & ~(VkDeviceSize)15;
    vk_ov_begin(cb);
    const uint32_t zero_off = 0;             /* binding 1 is dynamic; the overlay does not read it */
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_pl, 0, 1, &G.rtex.set[0], 1, &zero_off);
    const float pc[3] = { (float)G.lg_w, (float)G.lg_h, (float)G.rot };
    vkCmdPushConstants(cb, G.ov_pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof pc, pc);
    vkCmdBindVertexBuffers(cb, 0, 1, &f->vbuf, &off);
    vkCmdDraw(cb, 6, 1, 0, 0);
}

/* The window changed shape without being destroyed (left the ISO picker, came back from portrait,
 * split screen): Adreno's WSI does not always report OUT_OF_DATE, and the old swapchain (e.g. the
 * portrait 1080x2396 made while the picker was up) would be stretched over the landscape window
 * (the launcher in a letterboxed band). Compare the window with the swapchain's extent (the
 * window's own with IDENTITY, even when the picture is turned) and remake it before presenting;
 * runs on the thread that presents. */
static int vk_window_changed(int *ww, int *wh) {
#ifdef __ANDROID__
    if (!pes6_vk_window || !G.sc_ext.width || !G.sc_ext.height) return 0;
    const int w = ANativeWindow_getWidth((struct ANativeWindow *)pes6_vk_window);
    const int h = ANativeWindow_getHeight((struct ANativeWindow *)pes6_vk_window);
    if (w <= 0 || h <= 0) return 0;
    if (ww) *ww = w;
    if (wh) *wh = h;
    return w != (int)G.sc_ext.width || h != (int)G.sc_ext.height;
#else
    (void)ww; (void)wh;
    return 0;
#endif
}

/* Show a picture on the window: a GPU target (`t`) or w x h RGBA from memory, letterboxed to the
 * picture's shape and filtered. One command buffer: [upload], blit, present. */
static void vk_present_picture(gl_target *t, const uint32_t *rgba, int w, int h, int sw, int sh) {
    if (getenv("PES6_VK_STATS")) {
        static time_t t; static uint64_t a, b, c, d, e_;
        const time_t now = time(NULL);
        if (now != t) {
            if (t) fprintf(stderr, "[vkstats] tex +%llu/-%llu  sets +%llu/-%llu  cmd buffers +%llu\n",
                           (unsigned long long)(g_st_tex - a), (unsigned long long)(g_st_tex_d - b),
                           (unsigned long long)(g_st_sets - c), (unsigned long long)(g_st_sets_d - d),
                           (unsigned long long)(g_st_cb - e_));
            t = now; a = g_st_tex; b = g_st_tex_d; c = g_st_sets; d = g_st_sets_d; e_ = g_st_cb;
        }
    }
    if (!G.sc) {                     /* the window came back (from the background) but its swapchain could not be made yet: retry */
        if (G.surf) vk_make_swapchain();
        else if (pes6_vk_window) pes6_vk_set_window(pes6_vk_window);
        if (!G.sc) return;
    }
    {   /* the window changed shape behind the swapchain's back: remake it before drawing */
        int ww = 0, wh = 0;
        if (vk_window_changed(&ww, &wh)) {
            fprintf(stderr, "ge_vk: window %dx%d != swapchain %ux%u: remaking\n", ww, wh, G.sc_ext.width, G.sc_ext.height);
            vk_make_swapchain();
            if (!G.sc) return;
        }
    }
    pes6_vk_swap();                  /* a picture still waiting (the host did not swap): show it first */
    vk_frame_ready();
    vk_frame *f = &G.fr[G.fidx];
    uint32_t idx = 0;
    const uint64_t acquire0 = wait_clock();
    VkResult r = vkAcquireNextImageKHR(G.dev, G.sc, UINT64_MAX, G.acquire, VK_NULL_HANDLE, &idx);
    __atomic_fetch_add(&g_wait_screen_ns, wait_clock() - acquire0, __ATOMIC_RELAXED);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) { vk_make_swapchain(); return; }
    if (r == VK_ERROR_SURFACE_LOST_KHR) { pes6_vk_set_window(pes6_vk_window); return; }       /* the surface died: a new one */
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return;
    VkImage src;
    if (rgba) {
        const VkDeviceSize bytes = (VkDeviceSize)w * (VkDeviceSize)h * 4;
        if (G.cpu_w != w || G.cpu_h != h) {
            vkDeviceWaitIdle(G.dev);
            if (G.cpu_img) { vkDestroyImage(G.dev, G.cpu_img, NULL); vkFreeMemory(G.dev, G.cpu_mem, NULL); G.cpu_img = VK_NULL_HANDLE; }
            if (vk_make_image(w, h, COLOR_FMT, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                              &G.cpu_img, &G.cpu_mem, NULL) != 0) return;
            G.cpu_w = w; G.cpu_h = h;
        }
        if (vk_ensure(&f->stage, &f->smem, &f->smap, &f->ssize, bytes < 1048576 ? 1048576 : bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT) != 0) return;
        memcpy(f->smap, rgba, (size_t)bytes);
        src = G.cpu_img;
        sw = w; sh = h;
    } else {
        src = t->color;
    }
    VkCommandBuffer cb = f->pcb;
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    perf_begin(cb);
    if (rgba) {
        vk_barrier(cb, src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy bc = { 0 };
        bc.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bc.imageSubresource.layerCount = 1;
        bc.imageExtent.width = (uint32_t)w; bc.imageExtent.height = (uint32_t)h; bc.imageExtent.depth = 1;
        vkCmdCopyBufferToImage(cb, f->stage, src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc);
        vk_barrier(cb, src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    } else {
        vk_barrier(cb, src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    }
    VkImage dst = G.sc_img[idx];
    vk_barrier(cb, dst, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkClearColorValue black = { { 0, 0, 0, 1 } };
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    /* letterbox to the picture's shape */
    const int ww = G.rot ? G.lg_w : (int)G.sc_ext.width, wh = G.rot ? G.lg_h : (int)G.sc_ext.height;
    int bw = ww, bh = (int)((long long)ww * sh / sw);
    if (bh > wh) { bh = wh; bw = (int)((long long)wh * sw / sh); }
    const int bx = (ww - bw) / 2, by = (wh - bh) / 2;
    VkImageBlit blit = { 0 };
    blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; blit.srcSubresource.layerCount = 1;
    blit.dstSubresource = blit.srcSubresource;
    blit.srcOffsets[1].x = sw; blit.srcOffsets[1].y = sh; blit.srcOffsets[1].z = 1;
    blit.dstOffsets[0].x = bx; blit.dstOffsets[0].y = by;
    blit.dstOffsets[1].x = bx + bw; blit.dstOffsets[1].y = by + bh; blit.dstOffsets[1].z = 1;
    if (G.rot) {
        if (vk_rot_target(cb, ww, wh) != 0) { vkEndCommandBuffer(cb); return; }
        VkClearColorValue blk = { { 0, 0, 0, 1 } };
        vkCmdClearColorImage(cb, G.rtex.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &blk, 1, &range);
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        vkCmdBlitImage(cb, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, G.rtex.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                       G.smooth_present ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
        vk_barrier(cb, G.rtex.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    } else
    vkCmdBlitImage(cb, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                   G.smooth_present ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    if (!rgba)
        vk_barrier(cb, src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    /* The frame stays open: the host may draw the touch controls over it (pes6_vk_overlay), then
     * pes6_vk_swap() submits and presents -- the place eglSwapBuffers had. */
    G.pend.active = 1; G.pend.in_ov = 0; G.pend.cb = cb; G.pend.idx = idx;
    if (G.rot) vk_rot_quad(cb);
}

/* The blit carries the game's own alpha (the PSP keeps its stencil there) to the window. Android
 * leaves it alone on screen but not in the recent apps' thumbnail, which came out see-through. */
static void vk_opaque(VkCommandBuffer cb) {
    vk_frame *f = &G.fr[G.fidx];
    float v[6][10] = { { 0 } };
    static const float c[6][2] = { {0,0}, {1,0}, {1,1}, {0,0}, {1,1}, {0,1} };
    for (int i = 0; i < 6; i++) {
        v[i][0] = c[i][0]; v[i][1] = c[i][1];
        v[i][7] = 21.0f; v[i][9] = 1.0f;
    }
    const VkDeviceSize bytes = sizeof v, off = f->voff;
    if (!G.ov_alpha_pipe || off + bytes > f->vsize) return;
    memcpy((char *)f->vmap + off, v, sizeof v);
    f->voff += (bytes + 15) & ~(VkDeviceSize)15;
    if (!G.pend.in_ov) vk_ov_begin(cb);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_alpha_pipe);
    const uint32_t zero_off = 0;
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_pl, 0, 1, &G.dummy.set[0], 1, &zero_off);
    const float pc[3] = { 1.0f, 1.0f, 0.0f };
    vkCmdPushConstants(cb, G.ov_pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof pc, pc);
    vkCmdBindVertexBuffers(cb, 0, 1, &f->vbuf, &off);
    vkCmdDraw(cb, 6, 1, 0, 0);
}

/* The picture (and the controls, if any) go to the window. */
void pes6_vk_swap(void) {
    if (!G.pend.active) return;
    VkCommandBuffer cb = G.pend.cb;
    const uint32_t idx = G.pend.idx;
    vk_frame *f = &G.fr[G.fidx];
    vk_opaque(cb);
    if (G.pend.in_ov) vkCmdEndRenderPass(cb);           /* its final layout is the one to present */
    else vk_barrier(cb, G.sc_img[idx], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
    perf_end(cb);
    vkEndCommandBuffer(cb);
    G.pend.active = G.pend.in_ov = 0;
    const VkPipelineStageFlags wait = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.waitSemaphoreCount = 1; si.pWaitSemaphores = &G.acquire; si.pWaitDstStageMask = &wait;
    si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1; si.pSignalSemaphores = &G.sc_done[idx];
    vkResetFences(G.dev, 1, &f->fence);
    {
        const VkResult sr = vkQueueSubmit(G.queue, 1, &si, f->fence);
        if (sr != VK_SUCCESS) fprintf(stderr, "ge_vk: vkQueueSubmit (fin de cuadro) devolvio %d\n", (int)sr);
    }
    f->ready = 0;
    G.fidx = (G.fidx + 1) % VK_NFRAMES;
    VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &G.sc_done[idx]; pi.swapchainCount = 1; pi.pSwapchains = &G.sc; pi.pImageIndices = &idx;
    const uint64_t present0 = wait_clock();
    VkResult r = vkQueuePresentKHR(G.queue, &pi);
    __atomic_fetch_add(&g_wait_screen_ns, wait_clock() - present0, __ATOMIC_RELAXED);
    if (r < 0 && r != VK_ERROR_OUT_OF_DATE_KHR) fprintf(stderr, "ge_vk: vkQueuePresentKHR devolvio %d\n", (int)r);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) vk_make_swapchain();      /* SUBOPTIMAL stays: with the surface rotated (transform 0x2) it is returned by every present, and remaking the swapchain each frame cost ~half the speed */
}

/* The touch controls' lettering: a w x h distance field, one byte a texel (main.c font_init). */
void pes6_vk_overlay_font(const uint8_t *r8, int w, int h) {
    if (!G.ready) return;
    uint32_t *px = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
    if (!px) return;
    for (int i = 0; i < w * h; i++) px[i] = 0xFF000000u | r8[i];
    if (vk_upload_texture(&G.font, px, w, h) == 0) {
        VkDescriptorImageInfo di = { G.font_samp, G.font.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet wr = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        wr.dstSet = G.font.set[0]; wr.descriptorCount = 1; wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; wr.pImageInfo = &di;
        vkUpdateDescriptorSets(G.dev, 1, &wr, 0, NULL);
    }
    free(px);
}

/* The overlay's picture: the RGBA texels of the ball preview (main.c, docs/45). The next
 * pes6_vk_overlay draws with it; uploading mid-frame is what the game's own texture swaps do. */
void pes6_vk_overlay_image(const uint32_t *px, int w, int h) {
    if (!G.ready || !px || w <= 0 || h <= 0) return;
    if (vk_upload_texture(&G.img, px, w, h) != 0) return;
    vk_up_flush();          /* ahead of the frame: pes6_vk_swap submits only the draws */
    G.img_use = 1;
}

/* A second picture that lasts between frames (the mini-kits): uploaded when `changed`. */
void pes6_vk_overlay_canvas(const uint32_t *px, int w, int h, int changed) {
    if (!G.ready || !px || w <= 0 || h <= 0) return;
    if (changed || !G.canvas.img_valid) {
        if (vk_upload_texture(&G.canvas, px, w, h) != 0) return;
        vk_up_flush();
    }
    G.img_use = 2;
}

/* The window's name for the GPU (settings.c pes6_gpu_scale_cap), after pes6_ge_gl_enable. */
const char *pes6_vk_gpu_name(void) { return G.gpu_name; }

/* Draw `n` vertices of the touch controls (OV_STRIDE bytes each, main.c ov_vert) over the picture that
 * is waiting for pes6_vk_swap, in a w x h pixel space. */
void pes6_vk_overlay(const void *verts, int n, int w, int h) {
    if (!G.pend.active || n <= 0 || !G.ov_pipe) return;
    vk_frame *f = &G.fr[G.fidx];
    const VkDeviceSize bytes = (VkDeviceSize)n * OV_STRIDE;
    if (f->voff + bytes > f->vsize) return;
    memcpy((char *)f->vmap + f->voff, verts, (size_t)bytes);
    const VkDeviceSize off = f->voff;
    f->voff += (bytes + 15) & ~(VkDeviceSize)15;
    VkCommandBuffer cb = G.pend.cb;
    if (!G.pend.in_ov) vk_ov_begin(cb);
    VkDescriptorSet ds = G.img_use == 1 && G.img.img_valid ? G.img.set[0]
                        : G.img_use == 2 && G.canvas.img_valid ? G.canvas.set[0]
                        : G.font.img_valid ? G.font.set[0] : G.dummy.set[0];
    G.img_use = 0;
    const uint32_t zero_off = 0;
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_pl, 0, 1, &ds, 1, &zero_off);
    const float size[3] = { (float)w, (float)h, (float)G.rot };
    vkCmdPushConstants(cb, G.ov_pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof size, size);
    vkCmdBindVertexBuffers(cb, 0, 1, &f->vbuf, &off);
    vkCmdDraw(cb, (uint32_t)n, 1, 0, 0);
}

/* PES6_GPU_FINISH=1: the GPU's real time per frame, for measuring. It waits for the GPU after the
 * game's pass and after the picture reaches the window, so it costs frames: not for playing. */
static void gl_finish_report(double pass_ms, double show_ms) {
    enum { N = 300 };
    static float pass[N], show[N];
    static int n;
    pass[n] = (float)pass_ms; show[n] = (float)show_ms;
    if (++n < N) return;
    n = 0;
    float s[N], worst = 0, sum = 0, sum_show = 0;
    for (int i = 0; i < N; i++) {
        s[i] = pass[i]; sum += pass[i]; sum_show += show[i];
        if (pass[i] > worst) worst = pass[i];
    }
    for (int i = 1; i < N; i++) {                /* insertion sort: 300 floats, once in 10 s */
        float x = s[i];
        int j = i;
        for (; j > 0 && s[j - 1] > x; j--) s[j] = s[j - 1];
        s[j] = x;
    }
    fprintf(stderr, "[gpu] pass ms: mean %.1f median %.1f p95 %.1f max %.1f; picture to window %.1f\n", sum / N, s[N / 2],
            s[N * 95 / 100], worst, sum_show / N);
}

/* Show the guest framebuffer at `display_addr`. Returns 1 if the GPU held it (drawn recently), 0 if the
 * caller must supply the pixels from guest memory with pes6_ge_gl_present_pixels. */
/* What the process's memory is made of (PES6_MEM_MAP=1): /proc/self/smaps, grouped by mapping name
 * and summed by RESIDENT pages (Size is address space, and dalvik reserves 512 MB of it). kgsl-3d0 is
 * the GPU driver and [anon:libc_malloc] our own mallocs, so it says what to trim (docs/43). */
static void mem_dump(const char *why) {
    FILE *f = fopen("/proc/self/smaps", "r");
    if (!f) return;
    static struct { char name[40]; unsigned long long kb; } top[8];
    memset(top, 0, sizeof top);
    char line[256], cur[40] = "(noname)";
    int have = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] != ' ' && strchr(line, '-')) {
            const char *br = strchr(line, '[');
            if (br) snprintf(cur, sizeof cur, "%s", br);
            else snprintf(cur, sizeof cur, "%s", "(anon)");
            have = 1;
            continue;
        }
        if (have && !strncmp(line, "Rss:", 4)) {
            const unsigned long long kb = strtoull(line + 4, NULL, 10);
            int i2 = 0, n = (int)(sizeof top / sizeof top[0]);
            for (; i2 < n; i2++) if (top[i2].kb && !strcmp(top[i2].name, cur)) break;
            if (i2 == n) {
                int m = 0;
                for (int j2 = 1; j2 < n; j2++) if (top[j2].kb < top[m].kb) m = j2;
                i2 = m;
                snprintf(top[i2].name, sizeof top[i2].name, "%s", cur);
                top[i2].kb = 0;
            }
            top[i2].kb += kb;
            have = 0;
        }
    }
    fclose(f);
    fprintf(stderr, "ge_vk: memory map (%s):", why);
    for (int i2 = 0; i2 < (int)(sizeof top / sizeof top[0]); i2++)
        if (top[i2].kb) fprintf(stderr, " %s %.0f MB;", top[i2].name, (double)top[i2].kb / 1024.0);
    fputc('\n', stderr);
}


int pes6_ge_gl_present(uint32_t display_addr, int win_w, int win_h) {
    (void)win_w; (void)win_h;
    static int finish = -1;
    if (finish < 0) finish = getenv("PES6_GPU_FINISH") != NULL;
    const int new_frame = g_ncmds != 0;
    const uint64_t t0 = finish ? gl_now() : 0;
    g_end_frame = 1;
    gl_flush();
    g_end_frame = 0;
    if (finish) vkQueueWaitIdle(G.queue);
    const uint64_t t1 = finish ? gl_now() : 0;
    G.tick++;
    if (G.tick % 13 == 0) vk_tex_trim();

    {   static int mm = -1;
        if (mm < 0) mm = getenv("PES6_MEM_MAP") != NULL;
        if (mm && G.tick % 1800 == 0) mem_dump("30 s");
    }
    if (G.tick % 300 == 0) {                        /* where the memory is going (docs/43) */
        VkDeviceSize vb = 0;
        for (int i = 0; i < VK_NFRAMES; i++) vb += G.fr[i].vsize;
        fprintf(stderr, "ge_vk: memory: textures %.0f MB, vertex buffers %.0f MB, xf blocks %.0f MB, "
                "pipelines %d; fixed meshes: %u of %u vertices, %u of %u indices at most, %u restarts\n",
                (double)g_tex_bytes / (1024.0 * 1024.0), (double)vb / (1024.0 * 1024.0),
                (double)g_xf_maxblocks * XF_BLOCK_FLOATS * sizeof(float) / (1024.0 * 1024.0),
                G.npipes, g_fix_peak_v, GL_FIXED_VERTS, g_fix_peak_i, GL_FIXED_IDX, g_fix_resets);
    }
    if (g_gl_timing > 0 && G.tick % 300 == 0) {
        fprintf(stderr, "[vk] %llu flushes, %llu commands; ms: copy %.0f  record+submit %.0f  GPU wait %.0f\n",
                (unsigned long long)g_gl_flushes, (unsigned long long)g_gl_ns[0], g_gl_ns[3] / 1e6, g_gl_ns[4] / 1e6, g_gl_ns[5] / 1e6);
        fprintf(stderr, "[vk] per frame: %llu tris, %llu alpha tested, %llu blended, %llu no depth, %llu clears; %s\n",
                (unsigned long long)g_gl_mix[0] / 300, (unsigned long long)g_gl_mix[1] / 300, (unsigned long long)g_gl_mix[2] / 300,
                (unsigned long long)g_gl_mix[3] / 300, (unsigned long long)g_gl_mix[4] / 300, g_gl_first);
        memset(g_gl_mix, 0, sizeof g_gl_mix);
        memset(g_gl_ns, 0, sizeof g_gl_ns);
        g_gl_flushes = 0;
    }
#ifdef PES6_VK_HEADLESS
    /* Sin superficie: se termina el cuadro como haría la presentación (espera y siguiente ranura). */
    vkQueueWaitIdle(G.queue);
    G.fr[G.fidx].ready = 0;     /* como al presentar: la ranura se reinicia al volver */
    G.fidx = (G.fidx + 1) % VK_NFRAMES;
    if (finish && new_frame) gl_finish_report((t1 - t0) / 1e6, (gl_now() - t1) / 1e6);
    return 1;
#endif
    gl_target *t = gl_find_target(display_addr, 0);
    if (!t || t->drawn_at + 30 < G.tick) return 0;
    vk_present_picture(t, NULL, 0, 0, G.wide * G.scale, 272 * G.scale);
    if (finish && new_frame) {
        vkQueueWaitIdle(G.queue);
        gl_finish_report((t1 - t0) / 1e6, (gl_now() - t1) / 1e6);
    }
    return 1;
}

void pes6_ge_gl_present_pixels(const uint32_t *rgba, int win_w, int win_h) {
    (void)win_w; (void)win_h;
    vk_present_picture(NULL, rgba, 480, 272, 480, 272);
}

/* Any w x h RGBA picture (top row first), letterboxed and filtered to the window: the pre-game menu. */
void pes6_ge_gl_present_image(const uint32_t *rgba, int w, int h, int win_w, int win_h) {
    (void)win_w; (void)win_h;
    vk_present_picture(NULL, rgba, w, h, w, h);
}

/* The w x h top-left part of a target, as RGBA, into G.rbuf_map (top row first). */
static int vk_read_target(gl_target *t, int w, int h) {
    gl_flush();
    const VkDeviceSize bytes = (VkDeviceSize)w * (VkDeviceSize)h * 4;
    if (vk_ensure(&G.rbuf, &G.rbuf_mem, &G.rbuf_map, &G.rbuf_size, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT) != 0) return -1;
    VkCommandBuffer cb = vk_once_begin();
    if (!cb) return -1;
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy bc = { 0 };
    bc.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bc.imageSubresource.layerCount = 1;
    bc.imageExtent.width = (uint32_t)w; bc.imageExtent.height = (uint32_t)h; bc.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, G.rbuf, 1, &bc);
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    vk_once_end(cb);
    return 0;
}

/* Read a GPU-held framebuffer back as 480x272 RGBA (top row first), or with `width` its whole width
 * (widescreen: *width gets it, up to 1024). Returns 0 on success, -1 if the GPU does not hold that buffer. */
static int gl_read_rgba_w(uint32_t *out, uint32_t addr, int *width) {
    gl_target *t = G.on ? gl_find_target(addr, 0) : NULL;
    if (!t || t->drawn_at + 30 < G.tick) return -1;
    const int s = G.scale, w = G.wide * s, h = 272 * s, ow = width ? G.wide : 480;
    const int pad = width ? 0 : (G.wide - 480) / 2 * s;
    if (vk_read_target(t, w, h) != 0) return -1;
    if (width) *width = ow;
    const uint32_t *buf = (const uint32_t *)G.rbuf_map;
    for (int y = 0; y < 272; y++)
        for (int x = 0; x < ow; x++) out[y * ow + x] = buf[(size_t)(y * s) * (size_t)w + (size_t)(pad + x * s)];
    return 0;
}

static int gl_read_rgba(uint32_t *out, uint32_t addr) { return gl_read_rgba_w(out, addr, NULL); }

/* PES6_CAPTURE_FULL=1: a GPU-held framebuffer at the internal resolution, as a PPM. */
static int gl_capture_full(const char *path, uint32_t addr) {
    gl_target *t = G.on ? gl_find_target(addr, 0) : NULL;
    if (!t || t->drawn_at + 30 < G.tick) return -1;
    const int w = G.wide * G.scale, h = 272 * G.scale;
    if (vk_read_target(t, w, h) != 0) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    const uint8_t *buf = (const uint8_t *)G.rbuf_map;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) fwrite(buf + ((size_t)y * w + x) * 4, 1, 3, f);
    fclose(f);
    return 0;
}

static void gl_p6m_extra(FILE *f, uint64_t frames) {
    if (!frames) frames = 1;
    const double d = (double)frames;
    fprintf(f, "; VK: %.1f draws P6M, %.1f cmds, %.1f binds pipeline, %.1f set, %.1f push, %.1f vbuf, "
               "%.1f vp/sc/bc",
            (double)g_vk_p6m_draws / d, (double)g_vk_p6m_cmds / d, (double)g_vk_p6m_pipe / d,
            (double)g_vk_p6m_set / d, (double)g_vk_p6m_pc / d, (double)g_vk_p6m_vbuf / d,
            (double)(g_vk_p6m_vp + g_vk_p6m_sc + g_vk_p6m_bc) / d);
    g_vk_p6m_cmds = g_vk_p6m_draws = g_vk_p6m_pipe = g_vk_p6m_set = g_vk_p6m_pc = g_vk_p6m_vbuf = 0;
    g_vk_p6m_vp = g_vk_p6m_sc = g_vk_p6m_bc = 0;
}

static void gl_report(FILE *f) {
    if (G.on) {
        fprintf(f, "ge gpu (vulkan): %llu primitives in %llu draw calls, %llu texture uploads, %llu target switches, "
                "%llu presents, internal resolution %dx%d, %d pipelines\n",
                (unsigned long long)G.prims, (unsigned long long)G.draws, (unsigned long long)G.tex_uploads,
                (unsigned long long)G.target_switches, (unsigned long long)G.tick, 480 * G.scale, 272 * G.scale, G.npipes);
        fprintf(f, "ge gpu targets:");
        for (int i = 0; i < GL_MAX_TARGETS; i++)
            if (G.target[i].valid) fprintf(f, " 0x%06X", G.target[i].addr);
        fprintf(f, "\n");
    }
}
