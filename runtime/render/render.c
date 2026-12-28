/* PES6PORT — motor gráfico propio en Vulkan 1.1 (primer hito 3D, docs/89-motor-3d.md).
 *
 * Independiente de ge.c/ge_vk.c: carga P6M/P6PAK (formato 3D propio), sube mallas y
 * texturas, dibuja con cámara/profundidad/una luz y devuelve píxeles RGBA o un PPM.
 * Sin ventana: target offscreen + readback; la swapchain/UI 2D se añadirán encima. */
#ifdef __ANDROID__
#define VK_USE_PLATFORM_ANDROID_KHR 1
#endif
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan.h>

#include "render.h"
#include "asset.h"
#include "p6m.h"
#include "render_spv.h"

#include <dlfcn.h>
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RENDER_VK_FUNCS(X) \
    X(CreateInstance) X(DestroyInstance) X(EnumeratePhysicalDevices) \
    X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(GetPhysicalDeviceMemoryProperties) X(CreateDevice) X(DestroyDevice) \
    X(GetDeviceQueue) X(DeviceWaitIdle) X(CreateCommandPool) X(DestroyCommandPool) \
    X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) \
    X(ResetCommandBuffer) X(QueueSubmit) X(QueueWaitIdle) \
    X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(BindImageMemory) \
    X(CreateImageView) X(DestroyImageView) X(CreateRenderPass) X(DestroyRenderPass) \
    X(CreateFramebuffer) X(DestroyFramebuffer) X(CreateBuffer) X(DestroyBuffer) \
    X(GetBufferMemoryRequirements) X(BindBufferMemory) X(AllocateMemory) X(FreeMemory) \
    X(MapMemory) X(UnmapMemory) X(CreateSampler) X(DestroySampler) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) \
    X(DestroyDescriptorSetLayout) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(AllocateDescriptorSets) \
    X(UpdateDescriptorSets) X(CreateGraphicsPipelines) X(DestroyPipeline) \
    X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdBindPipeline) X(CmdSetViewport) \
    X(CmdSetScissor) X(CmdBindDescriptorSets) X(CmdBindVertexBuffers) \
    X(CmdBindIndexBuffer) X(CmdPushConstants) X(CmdDrawIndexed) X(CmdDraw) \
    X(CmdPipelineBarrier) X(CmdCopyImageToBuffer) X(CmdCopyBufferToImage) X(CmdCopyImage) X(CmdNextSubpass) \
    X(CmdBlitImage) X(InvalidateMappedMemoryRanges) X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) \
    X(AcquireNextImageKHR) X(QueuePresentKHR) X(CreateSemaphore) X(DestroySemaphore) \
    X(DestroySurfaceKHR) X(GetPhysicalDeviceSurfaceSupportKHR) \
    X(GetPhysicalDeviceSurfaceCapabilitiesKHR) X(GetPhysicalDeviceSurfaceFormatsKHR) \
    X(GetPhysicalDeviceSurfacePresentModesKHR)

#define X(n) static PFN_vk##n p_vk##n;
RENDER_VK_FUNCS(X)
#undef X
#ifdef VK_EXT_rasterization_order_attachment_access
/* opcionales: sin ellas el 2D separa los solapes en la CPU */
static PFN_vkEnumerateDeviceExtensionProperties p_vkEnumerateDeviceExtensionProperties;
static PFN_vkGetPhysicalDeviceFeatures2 p_vkGetPhysicalDeviceFeatures2;
#endif
#ifdef __ANDROID__
static PFN_vkCreateAndroidSurfaceKHR p_vkCreateAndroidSurfaceKHR;
#endif
static void *g_vk_lib;

typedef struct {
    float mvp[16];
    float light[4];
    float base_color[4];
    float uv_xf[4];
    float params[4];
} render_pc;
_Static_assert(sizeof(render_pc) == 128, "push constants del motor: 128 B");

typedef struct {
    float pos[3], nrm[3], uv[2];
    uint8_t rgba[4], joints[4], weights[4], pad[4];
} render_vertex;
_Static_assert(sizeof(render_vertex) == 48, "vertice P6M: 48 B");

/* Bloque Lighting del shader (binding 2): std140, 432 B. */
typedef struct { float pos[4], att[4], amb[4], dif[4]; } render_light_gpu;
typedef struct {
    float model[16];
    float emissive_alpha[4];
    float ambient_g[4];
    float mat_amb[4];
    float mat_dif[4];
    float counts[4];              /* nlights, lit, fog, enabled */
    float fog_color[4];
    float fog_end_scale[4];       /* fog_end, fog_scale */
    render_light_gpu light[4];
} render_light_gpu_block;
_Static_assert(sizeof(render_light_gpu_block) == 432, "bloque de luces del shader: 432 B");

struct render_texture {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkDescriptorSet set2d;
    int w, h;
};

typedef struct { float x, y, u, v, r, g, b, a; } quad_vertex;

typedef struct {
    float base_color[4], uv_scale[2], uv_offset[2];
    uint8_t atest, atest_ref, blend, blend_a, blend_b, blend_eq;
    int32_t tex;
    uint8_t depth_test, depth_write;
    VkDescriptorSet set;
    VkPipeline pipe;
} render_material;

typedef struct {
    uint32_t first, count, mat;
} render_section;

typedef struct {
    uint32_t count, flags;
    float weight;
    uint32_t *vidx;
    float *dv, *dnv, *duv;
} render_morph;

typedef struct {
    uint32_t parent;
    char name[32];
    float t[3], r[4], s[3], inv_bind[16];
    uint8_t rig_kind, rig_t1;      /* 1 = t1_NN (rig vivo), 2 = t2_NN (local en rig_local) */
    float rig_local[16];           /* local t2 con traslacion /2048 (espacio del rig vivo) */
} render_bone;

typedef struct {
    uint32_t bone, path, nkeys;
    float *times, *vals;
} render_chan;

typedef struct {
    float duration, fps;
    uint32_t nch;
    render_chan *ch;
} render_anim;

struct render_mesh {
    VkBuffer vbuf, ibuf, bbuf, lbuf;
    VkDeviceMemory vmem, imem, bmem, lmem;
    void *bmap, *lmap;
    render_vertex *base;
    render_vertex *obase;
    uint32_t *olist;
    uint32_t onum;
    const void *osrc;               /* ultimo vidx aplicado (si es el mismo, no hay que limpiar) */
    void *vmap;
    render_morph *morph;
    uint32_t nmorph;
    render_bone *bones;
    render_anim *anims;
    uint32_t nanims;
    uint32_t nv, nindices, nbones;
    int rig_ok;                     /* huesos t1_00..18 + t2_NN con padre valido */
    render_texture *tex;
    uint32_t ntex;
    render_material *mat;
    uint32_t nmat;
    render_section *sec;
    uint32_t nsec;
    float lo[3], hi[3];
};

struct render_engine {
    void *vk_lib;
    VkInstance inst;
    VkPhysicalDevice phys;
    VkDevice dev;
    VkQueue queue;
    uint32_t qfam;
    VkPhysicalDeviceMemoryProperties mem;
    int width, height;
    VkCommandPool cmdpool;
    VkCommandBuffer cmd;
    VkImage color_img;
    VkDeviceMemory color_mem;
    VkImageView color_view;
    VkImage depth_img;
    VkDeviceMemory depth_mem;
    VkImageView depth_view;
    VkRenderPass rp;
    VkFramebuffer fb;
    VkBuffer rb;
    VkDeviceMemory rb_mem;
    void *rb_map;
    int rb_nc;                      /* rb en memoria cacheada no coherente: invalidar antes de leer */
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkDescriptorPool dpool;
    struct { int blend, src, dst, eq, depth_test, depth_write; VkPipeline pipe; } mpipes[64];
    int nmpipes;
    VkShaderModule vs, fs;
    VkDescriptorSetLayout dsl2d;
    VkPipelineLayout pl2d;
    VkPipeline pipe2d;
    VkShaderModule vs2d, fs2d;
    VkBuffer qvbuf;
    VkDeviceMemory qvmem;
    void *qvmap;
    uint32_t max_quads;
    VkPipeline pipe_ov, pipe_ov_nz;
    VkPipelineLayout pl_ov;
    VkShaderModule vs_ov, fs_ov;
    VkBuffer ovbuf;
    VkDeviceMemory ovmem;
    void *ovmap;
    uint32_t ovcap;
    VkSampler sampler;
    VkSampler samplers2d[8];        /* bit0 lineal, bit1 clamp u, bit2 clamp v */
    const render_p2d_batch *p2d;
    uint32_t np2d;
    int p2d_target;                 /* -1: sobre el cuadro; 0..3: framebuffer PSP guardado */
    float p2d_pad;
    VkRenderPass rp_keep;           /* como rp, pero conserva color y profundidad */
    VkDescriptorSetLayout p2d_dsl;
    VkDescriptorPool p2d_dpool;
    VkDescriptorSet p2d_set;
    VkPipelineLayout p2d_pl;
    VkShaderModule p2d_vs, p2d_fs;
    VkPipeline p2d_pipe[32];
    int p2d_ordered;                 /* subpase 2D con acceso en orden de rasterizado */
    VkBuffer p2d_vbuf;
    VkDeviceMemory p2d_vmem;
    void *p2d_vmap;
    VkImage p2d_slot_img[4];
    VkDeviceMemory p2d_slot_mem[4];
    VkImageView p2d_slot_view[4];
    int p2d_valid[4];
    render_texture white;
    VkSurfaceKHR surf;
    VkSwapchainKHR sc;
    VkFormat sc_fmt;
    VkExtent2D sc_ext;
    uint32_t sc_n;
    VkImage sc_img[8];
    VkImageView sc_view[8];
    VkSemaphore sc_sem[8];
    VkSemaphore acquire_sem;
    uint8_t *pixels;
    int readback;
    uint64_t draws;
};

static int fail(char *err, size_t errlen, const char *fmt, ...) {
    if (err && errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static int vk_load(char *err, size_t errlen) {
    if (g_vk_lib) return 0;
    const char *want = getenv("PES6_VK_LIB");
    const char *lib = want && *want ? want : "libvulkan.so";
    void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    if (!h) return fail(err, errlen, "render: no puedo cargar %s: %s", lib, dlerror());
#define X(n) do { \
        p_vk##n = (PFN_vk##n)dlsym(h, "vk" #n); \
        if (!p_vk##n) { fail(err, errlen, "render: falta vk%s", #n); dlclose(h); return -1; } \
    } while (0);
    RENDER_VK_FUNCS(X)
#undef X
#ifdef VK_EXT_rasterization_order_attachment_access
    p_vkEnumerateDeviceExtensionProperties =
        (PFN_vkEnumerateDeviceExtensionProperties)dlsym(h, "vkEnumerateDeviceExtensionProperties");
    p_vkGetPhysicalDeviceFeatures2 = (PFN_vkGetPhysicalDeviceFeatures2)dlsym(h, "vkGetPhysicalDeviceFeatures2");
#endif
#ifdef __ANDROID__
    p_vkCreateAndroidSurfaceKHR = (PFN_vkCreateAndroidSurfaceKHR)dlsym(h, "vkCreateAndroidSurfaceKHR");
    if (!p_vkCreateAndroidSurfaceKHR) { fail(err, errlen, "render: falta vkCreateAndroidSurfaceKHR"); dlclose(h); return -1; }
#endif
    g_vk_lib = h;
    return 0;
}

static uint32_t find_mem(const render_engine *e, uint32_t bits, VkMemoryPropertyFlags flags) {
    for (uint32_t i = 0; i < e->mem.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (e->mem.memoryTypes[i].propertyFlags & flags) == flags) return i;
    return UINT32_MAX;
}

/* Buffer de lectura CPU->pixels: en Adreno el tipo HOST_VISIBLE|HOST_COHERENT (coherente)
 * es write-combined y leerlo son ~25 ms por 2 MB; el tipo HOST_VISIBLE|HOST_CACHED sin
 * coherencia lee ~140x mas rapido, pero exige vkInvalidateMappedMemoryRanges tras la GPU. */
static int make_readback_buffer(render_engine *e, VkDeviceSize size, char *err, size_t errlen) {
    VkBufferCreateInfo bi = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
                              .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    VkResult r = p_vkCreateBuffer(e->dev, &bi, NULL, &e->rb);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateBuffer (%d)", (int)r);
    VkMemoryRequirements rq;
    p_vkGetBufferMemoryRequirements(e->dev, e->rb, &rq);
    uint32_t ti = UINT32_MAX;
    for (uint32_t i = 0; i < e->mem.memoryTypeCount && ti == UINT32_MAX; i++) {
        const VkMemoryPropertyFlags f = e->mem.memoryTypes[i].propertyFlags;
        if (!(rq.memoryTypeBits & (1u << i))) continue;
        if ((f & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) ==
                (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT) &&
            !(f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ti = i;
    }
    if (ti == UINT32_MAX) {
        const uint32_t c = find_mem(e, rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        if (c != UINT32_MAX) ti = c;
    }
    if (ti == UINT32_MAX) ti = find_mem(e, rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (ti == UINT32_MAX) return fail(err, errlen, "render: tipo de memoria de lectura no encontrado");
    e->rb_nc = !(e->mem.memoryTypes[ti].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = rq.size, .memoryTypeIndex = ti };
    r = p_vkAllocateMemory(e->dev, &ai, NULL, &e->rb_mem);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkAllocateMemory lectura (%d)", (int)r);
    r = p_vkBindBufferMemory(e->dev, e->rb, e->rb_mem, 0);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkBindBufferMemory lectura (%d)", (int)r);
    e->rb_map = NULL;
    r = p_vkMapMemory(e->dev, e->rb_mem, 0, VK_WHOLE_SIZE, 0, &e->rb_map);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkMapMemory lectura (%d)", (int)r);
    return 0;
}

static void rb_invalidate(render_engine *e) {
    if (!e || !e->rb_nc || !e->rb_mem) return;
    VkMappedMemoryRange mr = { .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = e->rb_mem,
                               .offset = 0, .size = VK_WHOLE_SIZE };
    p_vkInvalidateMappedMemoryRanges(e->dev, 1, &mr);
}

static int make_buffer(render_engine *e, VkDeviceSize size, VkBufferUsageFlags usage,
                       VkMemoryPropertyFlags props, VkBuffer *buf, VkDeviceMemory *mem, void **map,
                       char *err, size_t errlen) {
    VkBufferCreateInfo bi = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
                              .usage = usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    VkResult r = p_vkCreateBuffer(e->dev, &bi, NULL, buf);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateBuffer (%d)", (int)r);
    VkMemoryRequirements rq;
    p_vkGetBufferMemoryRequirements(e->dev, *buf, &rq);
    const uint32_t ti = find_mem(e, rq.memoryTypeBits, props);
    if (ti == UINT32_MAX) return fail(err, errlen, "render: tipo de memoria de buffer no encontrado");
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                .allocationSize = rq.size, .memoryTypeIndex = ti };
    r = p_vkAllocateMemory(e->dev, &ai, NULL, mem);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkAllocateMemory (%d)", (int)r);
    r = p_vkBindBufferMemory(e->dev, *buf, *mem, 0);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkBindBufferMemory (%d)", (int)r);
    if (map) {
        *map = NULL;
        r = p_vkMapMemory(e->dev, *mem, 0, VK_WHOLE_SIZE, 0, map);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkMapMemory (%d)", (int)r);
    }
    return 0;
}

static void free_buffer(render_engine *e, VkBuffer *buf, VkDeviceMemory *mem) {
    if (*buf) { p_vkDestroyBuffer(e->dev, *buf, NULL); *buf = VK_NULL_HANDLE; }
    if (*mem) { p_vkFreeMemory(e->dev, *mem, NULL); *mem = VK_NULL_HANDLE; }
}

static int make_image(render_engine *e, int w, int h, VkFormat fmt, VkImageUsageFlags usage,
                      VkImageAspectFlags aspect, VkImage *img, VkDeviceMemory *mem, VkImageView *view,
                      char *err, size_t errlen) {
    VkImageCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                             .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
                             .extent = { (uint32_t)w, (uint32_t)h, 1 }, .mipLevels = 1,
                             .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                             .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage,
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                             .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    VkResult r = p_vkCreateImage(e->dev, &ii, NULL, img);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateImage (%d)", (int)r);
    VkMemoryRequirements rq;
    p_vkGetImageMemoryRequirements(e->dev, *img, &rq);
    uint32_t ti = find_mem(e, rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ti == UINT32_MAX) ti = find_mem(e, rq.memoryTypeBits, 0);
    if (ti == UINT32_MAX) return fail(err, errlen, "render: tipo de memoria de imagen no encontrado");
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                .allocationSize = rq.size, .memoryTypeIndex = ti };
    r = p_vkAllocateMemory(e->dev, &ai, NULL, mem);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkAllocateMemory imagen (%d)", (int)r);
    r = p_vkBindImageMemory(e->dev, *img, *mem, 0);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkBindImageMemory (%d)", (int)r);
    if (view) {
        VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                     .image = *img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                     .format = fmt,
                                     .subresourceRange = { aspect, 0, 1, 0, 1 } };
        r = p_vkCreateImageView(e->dev, &vi, NULL, view);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateImageView (%d)", (int)r);
    }
    return 0;
}

static void free_image(render_engine *e, VkImage *img, VkDeviceMemory *mem, VkImageView *view) {
    if (*view) { p_vkDestroyImageView(e->dev, *view, NULL); *view = VK_NULL_HANDLE; }
    if (*img) { p_vkDestroyImage(e->dev, *img, NULL); *img = VK_NULL_HANDLE; }
    if (*mem) { p_vkFreeMemory(e->dev, *mem, NULL); *mem = VK_NULL_HANDLE; }
}

static void img_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect,
                        VkImageLayout oldl, VkImageLayout newl,
                        VkAccessFlags src, VkAccessFlags dst,
                        VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
    VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                               .srcAccessMask = src, .dstAccessMask = dst,
                               .oldLayout = oldl, .newLayout = newl,
                               .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .image = img,
                               .subresourceRange = { aspect, 0, 1, 0, 1 } };
    p_vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
}

static int begin_once(render_engine *e, char *err, size_t errlen) {
    VkResult r = p_vkResetCommandBuffer(e->cmd, 0);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkResetCommandBuffer (%d)", (int)r);
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                    .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    r = p_vkBeginCommandBuffer(e->cmd, &bi);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkBeginCommandBuffer (%d)", (int)r);
    return 0;
}

static int submit_wait(render_engine *e, char *err, size_t errlen) {
    VkResult r = p_vkEndCommandBuffer(e->cmd);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkEndCommandBuffer (%d)", (int)r);
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                        .commandBufferCount = 1, .pCommandBuffers = &e->cmd };
    r = p_vkQueueSubmit(e->queue, 1, &si, VK_NULL_HANDLE);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkQueueSubmit (%d)", (int)r);
    r = p_vkQueueWaitIdle(e->queue);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkQueueWaitIdle (%d)", (int)r);
    return 0;
}

static int upload_tex(render_engine *e, const uint8_t *rgba, int w, int h, int force_linear,
                      render_texture *t, char *err, size_t errlen) {
    memset(t, 0, sizeof *t);
    if (!rgba || w <= 0 || h <= 0) return fail(err, errlen, "render: textura invalida");
    t->w = w; t->h = h;
    const VkDeviceSize bytes = (VkDeviceSize)w * (VkDeviceSize)h * 4u;
    (void)force_linear;
    if (make_image(e, w, h, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, &t->img, &t->mem, &t->view, err, errlen) != 0) return -1;
    VkBuffer stage = VK_NULL_HANDLE;
    VkDeviceMemory smem = VK_NULL_HANDLE;
    void *map = NULL;
    if (make_buffer(e, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &stage, &smem, &map, err, errlen) != 0) return -1;
    memcpy(map, rgba, (size_t)bytes);
    p_vkUnmapMemory(e->dev, smem);
    if (begin_once(e, err, errlen) != 0) { free_buffer(e, &stage, &smem); return -1; }
    img_barrier(e->cmd, t->img, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy bc = { .bufferOffset = 0, .bufferRowLength = 0, .bufferImageHeight = 0,
                             .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                             .imageOffset = { 0, 0, 0 },
                             .imageExtent = { (uint32_t)w, (uint32_t)h, 1 } };
    p_vkCmdCopyBufferToImage(e->cmd, stage, t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc);
    img_barrier(e->cmd, t->img, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    if (submit_wait(e, err, errlen) != 0) { free_buffer(e, &stage, &smem); return -1; }
    free_buffer(e, &stage, &smem);
    return 0;
}

/* Sube varias texturas RGBA de una malla con un solo staging, un command buffer y un
 * vkQueueWaitIdle. Antes cada textura hacia su propio submit+wait (una malla de cuerpo con 8
 * texturas y 42 cabezas al entrar al partido sumaban cientos de esperas). */
static int upload_tex_batch(render_engine *e, const p6m_tex *src, uint32_t n, render_texture *out,
                            char *err, size_t errlen) {
    if (!e || !out) return fail(err, errlen, "render: textura invalida");
    if (!n) return 0;
    if (!src) return fail(err, errlen, "render: textura invalida");
    VkDeviceSize *offs = (VkDeviceSize *)calloc(n, sizeof *offs);
    if (!offs) return fail(err, errlen, "sin memoria");
    VkDeviceSize total = 0;
    int made = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (!src[i].data || src[i].w <= 0 || src[i].h <= 0) {
            free(offs);
            for (uint32_t k = 0; k < (uint32_t)made; k++) free_image(e, &out[k].img, &out[k].mem, &out[k].view);
            return fail(err, errlen, "render: textura invalida");
        }
        offs[i] = (total + 15u) & ~(VkDeviceSize)15u;
        out[i].w = src[i].w; out[i].h = src[i].h;
        if (make_image(e, src[i].w, src[i].h, VK_FORMAT_R8G8B8A8_UNORM,
                       VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &out[i].img, &out[i].mem, &out[i].view,
                       err, errlen) != 0) {
            free(offs);
            for (uint32_t k = 0; k < (uint32_t)made; k++) free_image(e, &out[k].img, &out[k].mem, &out[k].view);
            return -1;
        }
        made++;
        total = offs[i] + (VkDeviceSize)src[i].w * (VkDeviceSize)src[i].h * 4u;
    }
    VkBuffer stage = VK_NULL_HANDLE;
    VkDeviceMemory smem = VK_NULL_HANDLE;
    void *map = NULL;
    if (make_buffer(e, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &stage, &smem, &map, err, errlen) != 0) {
        free(offs);
        for (uint32_t k = 0; k < (uint32_t)made; k++) free_image(e, &out[k].img, &out[k].mem, &out[k].view);
        return -1;
    }
    for (uint32_t i = 0; i < n; i++) {
        const size_t bytes = (size_t)src[i].w * (size_t)src[i].h * 4u;
        memcpy((uint8_t *)map + offs[i], src[i].data, bytes);
    }
    p_vkUnmapMemory(e->dev, smem);
    if (begin_once(e, err, errlen) != 0) {
        free_buffer(e, &stage, &smem); free(offs);
        for (uint32_t k = 0; k < (uint32_t)made; k++) free_image(e, &out[k].img, &out[k].mem, &out[k].view);
        return -1;
    }
    for (uint32_t i = 0; i < n; i++) {
        img_barrier(e->cmd, out[i].img, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    0, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy bc = { .bufferOffset = offs[i], .bufferRowLength = 0, .bufferImageHeight = 0,
                                 .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                                 .imageOffset = { 0, 0, 0 },
                                 .imageExtent = { (uint32_t)src[i].w, (uint32_t)src[i].h, 1 } };
        p_vkCmdCopyBufferToImage(e->cmd, stage, out[i].img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc);
        img_barrier(e->cmd, out[i].img, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }
    const int rc = submit_wait(e, err, errlen);
    free_buffer(e, &stage, &smem);
    free(offs);
    if (rc != 0) {
        for (uint32_t k = 0; k < (uint32_t)made; k++) {
            free_image(e, &out[k].img, &out[k].mem, &out[k].view);
            memset(&out[k], 0, sizeof out[k]);
        }
        return -1;
    }
    return 0;
}

static int bind_tex2d(render_engine *e, render_texture *t, char *err, size_t errlen) {
    VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                       .descriptorPool = e->dpool, .descriptorSetCount = 1,
                                       .pSetLayouts = &e->dsl2d };
    VkResult r = p_vkAllocateDescriptorSets(e->dev, &ai, &t->set2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkAllocateDescriptorSets 2D (%d)", (int)r);
    VkDescriptorImageInfo di = { .sampler = e->sampler, .imageView = t->view,
                                 .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet wr = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                .dstSet = t->set2d, .dstBinding = 0, .dstArrayElement = 0,
                                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                .descriptorCount = 1, .pImageInfo = &di };
    p_vkUpdateDescriptorSets(e->dev, 1, &wr, 0, NULL);
    return 0;
}

static int make_pipeline_overlay(render_engine *e, int depth_test, VkPipeline *out,
                                 char *err, size_t errlen) {
    VkResult r = VK_SUCCESS;
    if (!e->pl_ov) {
        VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_VERTEX_BIT, .offset = 0, .size = 80 };
        VkPipelineLayoutCreateInfo pli = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                           .setLayoutCount = 1, .pSetLayouts = &e->dsl2d,
                                           .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
        r = p_vkCreatePipelineLayout(e->dev, &pli, NULL, &e->pl_ov);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreatePipelineLayout overlay (%d)", (int)r);
        VkShaderModuleCreateInfo vmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                         .codeSize = sizeof render_overlay_vert_spv,
                                         .pCode = render_overlay_vert_spv };
        r = p_vkCreateShaderModule(e->dev, &vmi, NULL, &e->vs_ov);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule overlay vert (%d)", (int)r);
        VkShaderModuleCreateInfo fmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                         .codeSize = sizeof render_overlay_frag_spv,
                                         .pCode = render_overlay_frag_spv };
        r = p_vkCreateShaderModule(e->dev, &fmi, NULL, &e->fs_ov);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule overlay frag (%d)", (int)r);
    }
    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = e->vs_ov, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = e->fs_ov, .pName = "main" } };
    VkVertexInputBindingDescription bd = { .binding = 0, .stride = sizeof(render_overlay_vertex),
                                           .inputRate = VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription ad[4] = {
        { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = 0 },
        { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 12 },
        { .location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = 20 },
        { .location = 3, .binding = 0, .format = VK_FORMAT_R32_SFLOAT, .offset = 36 } };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &bd,
                                                .vertexAttributeDescriptionCount = 4, .pVertexAttributeDescriptions = ad };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                  .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                             .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                  .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                  .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineDepthStencilStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                                                 .depthTestEnable = depth_test ? VK_TRUE : VK_FALSE,
                                                 .depthWriteEnable = VK_FALSE,
                                                 .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL };
    VkPipelineColorBlendAttachmentState ba = { .blendEnable = VK_TRUE,
                                               .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
                                               .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                               .colorBlendOp = VK_BLEND_OP_ADD,
                                               .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                                               .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                               .alphaBlendOp = VK_BLEND_OP_ADD,
                                               .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT };
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                               .attachmentCount = 1, .pAttachments = &ba };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                            .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                         .stageCount = 2, .pStages = stages,
                                         .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                                         .pViewportState = &vp, .pRasterizationState = &rs,
                                         .pMultisampleState = &ms, .pDepthStencilState = &ds,
                                         .pColorBlendState = &cb, .pDynamicState = &dy,
                                         .layout = e->pl_ov, .renderPass = e->rp, .subpass = 0 };
    r = p_vkCreateGraphicsPipelines(e->dev, VK_NULL_HANDLE, 1, &pci, NULL, out);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateGraphicsPipelines overlay (%d)", (int)r);
    return 0;
}

#include "p2d.inc.c"

static void destroy_engine_resources(render_engine *e) {
    if (!e) return;
    if (e->dev) {
        p_vkDeviceWaitIdle(e->dev);
        p2d_destroy(e);
        for (int i = 0; i < e->nmpipes; i++) p_vkDestroyPipeline(e->dev, e->mpipes[i].pipe, NULL);
        if (e->pipe2d) p_vkDestroyPipeline(e->dev, e->pipe2d, NULL);
        if (e->pipe_ov) p_vkDestroyPipeline(e->dev, e->pipe_ov, NULL);
        if (e->pipe_ov_nz) p_vkDestroyPipeline(e->dev, e->pipe_ov_nz, NULL);
        if (e->pl_ov) p_vkDestroyPipelineLayout(e->dev, e->pl_ov, NULL);
        if (e->vs_ov) p_vkDestroyShaderModule(e->dev, e->vs_ov, NULL);
        if (e->fs_ov) p_vkDestroyShaderModule(e->dev, e->fs_ov, NULL);
        free_buffer(e, &e->ovbuf, &e->ovmem);
        if (e->pl2d) p_vkDestroyPipelineLayout(e->dev, e->pl2d, NULL);
        if (e->dsl2d) p_vkDestroyDescriptorSetLayout(e->dev, e->dsl2d, NULL);
        if (e->vs2d) p_vkDestroyShaderModule(e->dev, e->vs2d, NULL);
        if (e->fs2d) p_vkDestroyShaderModule(e->dev, e->fs2d, NULL);
        free_buffer(e, &e->qvbuf, &e->qvmem);
        if (e->pl) p_vkDestroyPipelineLayout(e->dev, e->pl, NULL);
        if (e->dsl) p_vkDestroyDescriptorSetLayout(e->dev, e->dsl, NULL);
        if (e->dpool) p_vkDestroyDescriptorPool(e->dev, e->dpool, NULL);
        if (e->sampler) p_vkDestroySampler(e->dev, e->sampler, NULL);
        for (int k = 0; k < 8; k++) if (e->samplers2d[k]) p_vkDestroySampler(e->dev, e->samplers2d[k], NULL);
        if (e->vs) p_vkDestroyShaderModule(e->dev, e->vs, NULL);
        if (e->fs) p_vkDestroyShaderModule(e->dev, e->fs, NULL);
        if (e->fb) p_vkDestroyFramebuffer(e->dev, e->fb, NULL);
        if (e->rp) p_vkDestroyRenderPass(e->dev, e->rp, NULL);
        free_image(e, &e->white.img, &e->white.mem, &e->white.view);
        free_image(e, &e->color_img, &e->color_mem, &e->color_view);
        free_image(e, &e->depth_img, &e->depth_mem, &e->depth_view);
        free_buffer(e, &e->rb, &e->rb_mem);
        if (e->cmdpool) p_vkDestroyCommandPool(e->dev, e->cmdpool, NULL);
        if (e->sc) {
            for (uint32_t i = 0; i < e->sc_n && i < 8; i++) {
                if (e->sc_view[i]) p_vkDestroyImageView(e->dev, e->sc_view[i], NULL);
                if (e->sc_sem[i]) p_vkDestroySemaphore(e->dev, e->sc_sem[i], NULL);
            }
            if (e->acquire_sem) p_vkDestroySemaphore(e->dev, e->acquire_sem, NULL);
            p_vkDestroySwapchainKHR(e->dev, e->sc, NULL);
        }
        p_vkDestroyDevice(e->dev, NULL);
    }
    if (e->surf && e->inst) p_vkDestroySurfaceKHR(e->inst, e->surf, NULL);
    if (e->inst) p_vkDestroyInstance(e->inst, NULL);
    free(e->pixels);
    free(e);
}

static VkBlendFactor blend_factor_sel(int sel, int is_src) {
    switch (sel) {
    case 0: return is_src ? VK_BLEND_FACTOR_DST_COLOR : VK_BLEND_FACTOR_SRC_COLOR;
    case 1: return is_src ? VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 2: case 6: return VK_BLEND_FACTOR_SRC_ALPHA;
    case 3: case 7: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 4: case 8: return VK_BLEND_FACTOR_DST_ALPHA;
    case 5: case 9: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    default: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    }
}

static VkBlendOp blend_eq_op(int eq) {
    static const VkBlendOp EQ[6] = { VK_BLEND_OP_ADD, VK_BLEND_OP_SUBTRACT, VK_BLEND_OP_REVERSE_SUBTRACT,
                                     VK_BLEND_OP_MIN, VK_BLEND_OP_MAX, VK_BLEND_OP_ADD };
    return EQ[eq < 0 ? 0 : eq > 5 ? 5 : eq];
}

static int make_pipeline(render_engine *e, int blend, VkBlendFactor src, VkBlendFactor dst, VkBlendOp eq,
                         int depth_test, int depth_write, VkPipeline *out, char *err, size_t errlen) {
    VkResult r = VK_SUCCESS;
    if (!e->vs) {
        VkShaderModuleCreateInfo vmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                         .codeSize = sizeof render_mesh_vert_spv,
                                         .pCode = render_mesh_vert_spv };
        r = p_vkCreateShaderModule(e->dev, &vmi, NULL, &e->vs);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule vert (%d)", (int)r);
    }
    if (!e->fs) {
        VkShaderModuleCreateInfo fmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                         .codeSize = sizeof render_mesh_frag_spv,
                                         .pCode = render_mesh_frag_spv };
        r = p_vkCreateShaderModule(e->dev, &fmi, NULL, &e->fs);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule frag (%d)", (int)r);
    }

    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = e->vs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = e->fs, .pName = "main" } };
    VkVertexInputBindingDescription bd = { .binding = 0, .stride = sizeof(render_vertex),
                                           .inputRate = VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription ad[6] = {
        { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = 0 },
        { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = 12 },
        { .location = 2, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 24 },
        { .location = 3, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = 32 },
        { .location = 4, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UINT, .offset = 36 },
        { .location = 5, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = 40 } };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &bd,
                                                .vertexAttributeDescriptionCount = 6, .pVertexAttributeDescriptions = ad };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                  .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                             .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                  .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                  .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineDepthStencilStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                                                 .depthTestEnable = depth_test ? VK_TRUE : VK_FALSE,
                                                 .depthWriteEnable = depth_write ? VK_TRUE : VK_FALSE,
                                                 .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL };
    VkPipelineColorBlendAttachmentState ba = { .blendEnable = blend ? VK_TRUE : VK_FALSE,
                                               .srcColorBlendFactor = blend ? src : VK_BLEND_FACTOR_ONE,
                                               .dstColorBlendFactor = blend ? dst : VK_BLEND_FACTOR_ZERO,
                                               .colorBlendOp = eq,
                                               .srcAlphaBlendFactor = blend ? src : VK_BLEND_FACTOR_ONE,
                                               .dstAlphaBlendFactor = blend ? dst : VK_BLEND_FACTOR_ZERO,
                                               .alphaBlendOp = eq,
                                               .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT };
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                               .attachmentCount = 1, .pAttachments = &ba };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                            .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                         .stageCount = 2, .pStages = stages,
                                         .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                                         .pViewportState = &vp, .pRasterizationState = &rs,
                                         .pMultisampleState = &ms, .pDepthStencilState = &ds,
                                         .pColorBlendState = &cb, .pDynamicState = &dy,
                                         .layout = e->pl, .renderPass = e->rp, .subpass = 0 };
    r = p_vkCreateGraphicsPipelines(e->dev, VK_NULL_HANDLE, 1, &pci, NULL, out);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateGraphicsPipelines (%d)", (int)r);
    return 0;
}

static int get_mesh_pipeline_ex(render_engine *e, const p6m_mat *m, int depth_test, int depth_write,
                                VkPipeline *out, char *err, size_t errlen) {
    int blend = m->blend ? 1 : 0;
    VkBlendFactor src = VK_BLEND_FACTOR_ONE, dst = VK_BLEND_FACTOR_ZERO;
    VkBlendOp eq = VK_BLEND_OP_ADD;
    if (blend) {
        src = blend_factor_sel(m->blend_a, 1);
        dst = blend_factor_sel(m->blend_b, 0);
        eq = blend_eq_op(m->blend_eq);
    }
    depth_test = depth_test ? 1 : 0; depth_write = depth_write ? 1 : 0;
    for (int i = 0; i < e->nmpipes; i++)
        if (e->mpipes[i].blend == blend && e->mpipes[i].src == (int)src &&
            e->mpipes[i].dst == (int)dst && e->mpipes[i].eq == (int)eq &&
            e->mpipes[i].depth_test == depth_test && e->mpipes[i].depth_write == depth_write) {
            *out = e->mpipes[i].pipe;
            return 0;
        }
    if (e->nmpipes >= 64) return fail(err, errlen, "render: demasiadas variantes de pipeline de malla");
    VkPipeline p = VK_NULL_HANDLE;
    if (make_pipeline(e, blend, src, dst, eq, depth_test, depth_write, &p, err, errlen) != 0) return -1;
    e->mpipes[e->nmpipes].blend = blend;
    e->mpipes[e->nmpipes].src = (int)src;
    e->mpipes[e->nmpipes].dst = (int)dst;
    e->mpipes[e->nmpipes].eq = (int)eq;
    e->mpipes[e->nmpipes].depth_test = depth_test;
    e->mpipes[e->nmpipes].depth_write = depth_write;
    e->mpipes[e->nmpipes].pipe = p;
    e->nmpipes++;
    *out = p;
    return 0;
}

static int get_mesh_pipeline(render_engine *e, const p6m_mat *m, VkPipeline *out,
                             char *err, size_t errlen) {
    return get_mesh_pipeline_ex(e, m, 1, 1, out, err, errlen);
}

static int make_pipeline2d(render_engine *e, char *err, size_t errlen) {
    VkDescriptorSetLayoutBinding lb = { .binding = 0,
                                        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                        .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayoutCreateInfo dli = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                            .bindingCount = 1, .pBindings = &lb };
    VkResult r = p_vkCreateDescriptorSetLayout(e->dev, &dli, NULL, &e->dsl2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateDescriptorSetLayout 2D (%d)", (int)r);
    VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_VERTEX_BIT, .offset = 0, .size = 8 };
    VkPipelineLayoutCreateInfo pli = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                       .setLayoutCount = 1, .pSetLayouts = &e->dsl2d,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    r = p_vkCreatePipelineLayout(e->dev, &pli, NULL, &e->pl2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreatePipelineLayout 2D (%d)", (int)r);
    VkShaderModuleCreateInfo vmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                     .codeSize = sizeof render_quad_vert_spv,
                                     .pCode = render_quad_vert_spv };
    r = p_vkCreateShaderModule(e->dev, &vmi, NULL, &e->vs2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule quad vert (%d)", (int)r);
    VkShaderModuleCreateInfo fmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                     .codeSize = sizeof render_quad_frag_spv,
                                     .pCode = render_quad_frag_spv };
    r = p_vkCreateShaderModule(e->dev, &fmi, NULL, &e->fs2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule quad frag (%d)", (int)r);
    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = e->vs2d, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = e->fs2d, .pName = "main" } };
    VkVertexInputBindingDescription bd = { .binding = 0, .stride = sizeof(quad_vertex),
                                           .inputRate = VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription ad[3] = {
        { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 0 },
        { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 8 },
        { .location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = 16 } };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &bd,
                                                .vertexAttributeDescriptionCount = 3, .pVertexAttributeDescriptions = ad };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                  .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                             .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                  .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                  .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineDepthStencilStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                                                 .depthTestEnable = VK_FALSE, .depthWriteEnable = VK_FALSE };
    VkPipelineColorBlendAttachmentState ba = { .blendEnable = VK_TRUE,
                                               .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
                                               .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                               .colorBlendOp = VK_BLEND_OP_ADD,
                                               .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                                               .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                               .alphaBlendOp = VK_BLEND_OP_ADD,
                                               .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT };
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                               .attachmentCount = 1, .pAttachments = &ba };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                            .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                         .stageCount = 2, .pStages = stages,
                                         .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                                         .pViewportState = &vp, .pRasterizationState = &rs,
                                         .pMultisampleState = &ms, .pDepthStencilState = &ds,
                                         .pColorBlendState = &cb, .pDynamicState = &dy,
                                         .layout = e->pl2d, .renderPass = e->rp, .subpass = 0 };
    r = p_vkCreateGraphicsPipelines(e->dev, VK_NULL_HANDLE, 1, &pci, NULL, &e->pipe2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateGraphicsPipelines 2D (%d)", (int)r);
    e->max_quads = 4096;
    if (make_buffer(e, (VkDeviceSize)e->max_quads * 6u * sizeof(quad_vertex),
                    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &e->qvbuf, &e->qvmem, &e->qvmap, err, errlen) != 0) return -1;
    return 0;
}

static int make_swapchain(render_engine *e, int width, int height, char *err, size_t errlen) {
    if (!e->surf) return fail(err, errlen, "render: sin superficie");
    VkSurfaceCapabilitiesKHR cap;
    VkResult r = p_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(e->phys, e->surf, &cap);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR (%d)", (int)r);
    uint32_t nf = 0;
    p_vkGetPhysicalDeviceSurfaceFormatsKHR(e->phys, e->surf, &nf, NULL);
    VkSurfaceFormatKHR fm[32];
    if (nf > 32) nf = 32;
    if (nf) p_vkGetPhysicalDeviceSurfaceFormatsKHR(e->phys, e->surf, &nf, fm);
    if (!nf) return fail(err, errlen, "render: la superficie no ofrece formatos");
    VkSurfaceFormatKHR pick = fm[0];
    for (uint32_t i = 0; i < nf; i++)
        if (fm[i].format == VK_FORMAT_R8G8B8A8_UNORM || fm[i].format == VK_FORMAT_B8G8R8A8_UNORM) { pick = fm[i]; break; }
    uint32_t nm = 0;
    p_vkGetPhysicalDeviceSurfacePresentModesKHR(e->phys, e->surf, &nm, NULL);
    VkPresentModeKHR pm[16];
    if (nm > 16) nm = 16;
    if (nm) p_vkGetPhysicalDeviceSurfacePresentModesKHR(e->phys, e->surf, &nm, pm);
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    for (uint32_t i = 0; i < nm; i++) if (pm[i] == VK_PRESENT_MODE_MAILBOX_KHR) mode = VK_PRESENT_MODE_MAILBOX_KHR;
    if (mode == VK_PRESENT_MODE_FIFO_KHR)
        for (uint32_t i = 0; i < nm; i++) if (pm[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    uint32_t n = cap.minImageCount + 1u;
    if (cap.maxImageCount && n > cap.maxImageCount) n = cap.maxImageCount;
    if (n > 8u) n = 8u;
    if (n < 1u) n = 1u;
    VkExtent2D ext = cap.currentExtent;
    if (ext.width == 0 || ext.height == 0 || ext.width == UINT32_MAX) {
        ext.width = (uint32_t)(width < 16 ? 16 : width);
        ext.height = (uint32_t)(height < 16 ? 16 : height);
    }
    VkSwapchainCreateInfoKHR si = { .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
                                    .surface = e->surf, .minImageCount = n,
                                    .imageFormat = pick.format, .imageColorSpace = pick.colorSpace,
                                    .imageExtent = ext, .imageArrayLayers = 1,
                                    .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                    .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                    .preTransform = (cap.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                                                        ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : cap.currentTransform,
                                    .compositeAlpha = (cap.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                                                          ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                                    .presentMode = mode, .clipped = VK_TRUE, .oldSwapchain = VK_NULL_HANDLE };
    e->sc_n = 0;
    r = p_vkCreateSwapchainKHR(e->dev, &si, NULL, &e->sc);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateSwapchainKHR (%d)", (int)r);
    e->sc_fmt = pick.format;
    e->sc_ext = ext;
    uint32_t count = 8;
    r = p_vkGetSwapchainImagesKHR(e->dev, e->sc, &count, e->sc_img);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) return fail(err, errlen, "vkGetSwapchainImagesKHR (%d)", (int)r);
    if (count > 8u) count = 8u;
    e->sc_n = count;
    for (uint32_t i = 0; i < count; i++) {
        VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                     .image = e->sc_img[i], .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                     .format = pick.format,
                                     .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        r = p_vkCreateImageView(e->dev, &vi, NULL, &e->sc_view[i]);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateImageView swapchain (%d)", (int)r);
        VkSemaphoreCreateInfo sm = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        r = p_vkCreateSemaphore(e->dev, &sm, NULL, &e->sc_sem[i]);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateSemaphore swapchain (%d)", (int)r);
    }
    VkSemaphoreCreateInfo sm = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    r = p_vkCreateSemaphore(e->dev, &sm, NULL, &e->acquire_sem);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateSemaphore acquire (%d)", (int)r);
    fprintf(stderr, "render: swapchain %ux%u, %u imagenes, formato %d, present %d\n",
            ext.width, ext.height, count, (int)pick.format, (int)mode);
    return 0;
}

/* La extension que da lectura del destino en orden de rasterizado (EXT o la de ARM, mismos valores),
 * o NULL. PES6_P6VK_ORDERED=0 la apaga. */
static const char *ordered_access_ext(VkPhysicalDevice phys) {
#ifdef VK_EXT_rasterization_order_attachment_access
    const char *env = getenv("PES6_P6VK_ORDERED");
    if ((env && *env == '0') || !p_vkEnumerateDeviceExtensionProperties || !p_vkGetPhysicalDeviceFeatures2)
        return NULL;
    uint32_t n = 0;
    p_vkEnumerateDeviceExtensionProperties(phys, NULL, &n, NULL);
    VkExtensionProperties *x = n ? (VkExtensionProperties *)malloc((size_t)n * sizeof *x) : NULL;
    if (!x) return NULL;
    p_vkEnumerateDeviceExtensionProperties(phys, NULL, &n, x);
    const char *found = NULL;
    for (uint32_t i = 0; i < n; i++) {
        if (!strcmp(x[i].extensionName, "VK_EXT_rasterization_order_attachment_access")) {
            found = "VK_EXT_rasterization_order_attachment_access";
            break;
        }
        if (!strcmp(x[i].extensionName, "VK_ARM_rasterization_order_attachment_access"))
            found = "VK_ARM_rasterization_order_attachment_access";
    }
    free(x);
    if (!found) return NULL;
    VkPhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT f = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_FEATURES_EXT };
    VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f };
    p_vkGetPhysicalDeviceFeatures2(phys, &f2);
    return f.rasterizationOrderColorAttachmentAccess ? found : NULL;
#else
    (void)phys;
    return NULL;
#endif
}

static render_engine *engine_create(int width, int height, void *window, char *err, size_t errlen) {
    if (width < 16 || height < 16 || width > 4096 || height > 4096) {
        fail(err, errlen, "render: tamano invalido %dx%d", width, height);
        return NULL;
    }
    if (vk_load(err, errlen) != 0) return NULL;
    render_engine *e = (render_engine *)calloc(1, sizeof *e);
    if (!e) { fail(err, errlen, "sin memoria"); return NULL; }
    e->width = width;
    e->height = height;
    e->readback = 1;
    e->pixels = (uint8_t *)malloc((size_t)width * (size_t)height * 4u);
    if (!e->pixels) { render_engine_destroy(e); fail(err, errlen, "sin memoria"); return NULL; }

    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                              .pApplicationName = "PES6Render", .applicationVersion = 1,
                              .apiVersion = VK_API_VERSION_1_1 };
    const char *iext[2] = { "VK_KHR_surface", "VK_KHR_android_surface" };
    VkInstanceCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
                                .enabledExtensionCount = window ? 2u : 0u,
                                .ppEnabledExtensionNames = window ? iext : NULL };
    VkResult r = p_vkCreateInstance(&ii, NULL, &e->inst);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateInstance (%d)", (int)r); return NULL; }
#ifdef __ANDROID__
    if (window) {
        VkAndroidSurfaceCreateInfoKHR ssi = { .sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
                                              .window = (struct ANativeWindow *)window };
        r = p_vkCreateAndroidSurfaceKHR(e->inst, &ssi, NULL, &e->surf);
        if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateAndroidSurfaceKHR (%d)", (int)r); return NULL; }
    }
#else
    (void)window;
#endif

    uint32_t np = 0;
    p_vkEnumeratePhysicalDevices(e->inst, &np, NULL);
    if (!np) { render_engine_destroy(e); fail(err, errlen, "render: no hay dispositivo Vulkan"); return NULL; }
    VkPhysicalDevice *devs = (VkPhysicalDevice *)malloc((size_t)np * sizeof *devs);
    if (!devs) { render_engine_destroy(e); fail(err, errlen, "sin memoria"); return NULL; }
    p_vkEnumeratePhysicalDevices(e->inst, &np, devs);
    e->phys = devs[0];
    free(devs);
    VkPhysicalDeviceProperties props;
    p_vkGetPhysicalDeviceProperties(e->phys, &props);
    if (props.limits.maxPushConstantsSize < sizeof(render_pc)) {
        render_engine_destroy(e);
        fail(err, errlen, "render: push constants %u < 128", props.limits.maxPushConstantsSize);
        return NULL;
    }
    fprintf(stderr, "render: %s, Vulkan %u.%u\n", props.deviceName,
            VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion));

    uint32_t nq = 0;
    p_vkGetPhysicalDeviceQueueFamilyProperties(e->phys, &nq, NULL);
    VkQueueFamilyProperties *qp = nq ? (VkQueueFamilyProperties *)malloc((size_t)nq * sizeof *qp) : NULL;
    if (!qp) { render_engine_destroy(e); fail(err, errlen, "sin memoria"); return NULL; }
    p_vkGetPhysicalDeviceQueueFamilyProperties(e->phys, &nq, qp);
    e->qfam = UINT32_MAX;
    for (uint32_t i = 0; i < nq; i++) {
        if (!(qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !qp[i].queueCount) continue;
        if (e->surf) {
            VkBool32 pres = VK_FALSE;
            p_vkGetPhysicalDeviceSurfaceSupportKHR(e->phys, i, e->surf, &pres);
            if (!pres) continue;
        }
        e->qfam = i;
        break;
    }
    free(qp);
    if (e->qfam == UINT32_MAX) { render_engine_destroy(e); fail(err, errlen, "render: no hay cola grafica"); return NULL; }
    p_vkGetPhysicalDeviceMemoryProperties(e->phys, &e->mem);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                   .queueFamilyIndex = e->qfam, .queueCount = 1, .pQueuePriorities = &prio };
    const char *dext[2];
    uint32_t ndext = 0;
    if (e->surf) dext[ndext++] = "VK_KHR_swapchain";
    const char *ordered = ordered_access_ext(e->phys);
    if (ordered) dext[ndext++] = ordered;
    e->p2d_ordered = ordered != NULL;
    fprintf(stderr, "render: 2D con lectura en orden de rasterizado: %s\n", ordered ? ordered : "no (solapes en CPU)");
    VkDeviceCreateInfo di = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                              .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi,
                              .enabledExtensionCount = ndext,
                              .ppEnabledExtensionNames = ndext ? dext : NULL };
#ifdef VK_EXT_rasterization_order_attachment_access
    VkPhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT rof = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_FEATURES_EXT,
        .rasterizationOrderColorAttachmentAccess = VK_TRUE };
    if (ordered) di.pNext = &rof;
#endif
    r = p_vkCreateDevice(e->phys, &di, NULL, &e->dev);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateDevice (%d)", (int)r); return NULL; }
    p_vkGetDeviceQueue(e->dev, e->qfam, 0, &e->queue);
    if (e->surf && make_swapchain(e, width, height, err, errlen) != 0) {
        render_engine_destroy(e);
        return NULL;
    }

    VkCommandPoolCreateInfo cpi = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                    .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                    .queueFamilyIndex = e->qfam };
    r = p_vkCreateCommandPool(e->dev, &cpi, NULL, &e->cmdpool);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateCommandPool (%d)", (int)r); return NULL; }
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                        .commandPool = e->cmdpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                        .commandBufferCount = 1 };
    r = p_vkAllocateCommandBuffers(e->dev, &cai, &e->cmd);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkAllocateCommandBuffers (%d)", (int)r); return NULL; }

    if (make_image(e, width, height, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, &e->color_img, &e->color_mem, &e->color_view, err, errlen) != 0 ||
        make_image(e, width, height, VK_FORMAT_D24_UNORM_S8_UINT,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                   VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                   &e->depth_img, &e->depth_mem, &e->depth_view, err, errlen) != 0) {
        render_engine_destroy(e); return NULL;
    }
    e->p2d_target = -1;

    VkAttachmentDescription att[2] = {
        { .format = VK_FORMAT_R8G8B8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT,
          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
          .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
          .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL },
        { .format = VK_FORMAT_D24_UNORM_S8_UINT, .samples = VK_SAMPLE_COUNT_1_BIT,
          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
          .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
          .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL } };
    VkAttachmentReference cr = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference dr = { .attachment = 1, .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    /* subpase 0: la escena; subpase 1: el 2D de P6VK, que lee el destino (p2d.frag) */
    VkAttachmentReference gr = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_GENERAL };
    VkSubpassDescription sp[2] = {
        { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1,
          .pColorAttachments = &cr, .pDepthStencilAttachment = &dr },
        { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .inputAttachmentCount = 1,
          .pInputAttachments = &gr, .colorAttachmentCount = 1, .pColorAttachments = &gr,
          .pDepthStencilAttachment = &dr } };
#ifdef VK_EXT_rasterization_order_attachment_access
    if (e->p2d_ordered) sp[1].flags = VK_SUBPASS_DESCRIPTION_RASTERIZATION_ORDER_ATTACHMENT_COLOR_ACCESS_BIT_EXT;
#endif
    const VkPipelineStageFlags outz = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags wr_cz = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkAccessFlags rw_cz = wr_cz | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    VkSubpassDependency dep[4] = {
        { VK_SUBPASS_EXTERNAL, 0, outz | VK_PIPELINE_STAGE_TRANSFER_BIT, outz,
          wr_cz | VK_ACCESS_TRANSFER_WRITE_BIT, rw_cz, 0 },
        { 0, 1, outz, outz | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, wr_cz,
          rw_cz | VK_ACCESS_INPUT_ATTACHMENT_READ_BIT, VK_DEPENDENCY_BY_REGION_BIT },
        { 1, 1, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
          VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_INPUT_ATTACHMENT_READ_BIT, VK_DEPENDENCY_BY_REGION_BIT },
        { 1, VK_SUBPASS_EXTERNAL, outz, VK_PIPELINE_STAGE_TRANSFER_BIT, wr_cz, VK_ACCESS_TRANSFER_READ_BIT, 0 } };
    VkRenderPassCreateInfo rpi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                   .attachmentCount = 2, .pAttachments = att,
                                   .subpassCount = 2, .pSubpasses = sp,
                                   .dependencyCount = 4, .pDependencies = dep };
    r = p_vkCreateRenderPass(e->dev, &rpi, NULL, &e->rp);
    if (r == VK_SUCCESS) {
        att[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        att[0].initialLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        att[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        att[1].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        r = p_vkCreateRenderPass(e->dev, &rpi, NULL, &e->rp_keep);
    }
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateRenderPass (%d)", (int)r); return NULL; }
    VkImageView fbv[2] = { e->color_view, e->depth_view };
    VkFramebufferCreateInfo fbi = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                    .renderPass = e->rp, .attachmentCount = 2, .pAttachments = fbv,
                                    .width = (uint32_t)width, .height = (uint32_t)height, .layers = 1 };
    r = p_vkCreateFramebuffer(e->dev, &fbi, NULL, &e->fb);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateFramebuffer (%d)", (int)r); return NULL; }

    if (make_readback_buffer(e, (VkDeviceSize)width * (VkDeviceSize)height * 4u, err, errlen) != 0) {
        render_engine_destroy(e); return NULL;
    }

    VkDescriptorSetLayoutBinding lbs[3] = {
        { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT },
        { .binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_VERTEX_BIT },
        { .binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT } };
    VkDescriptorSetLayoutCreateInfo dli = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                            .bindingCount = 3, .pBindings = lbs };
    r = p_vkCreateDescriptorSetLayout(e->dev, &dli, NULL, &e->dsl);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateDescriptorSetLayout (%d)", (int)r); return NULL; }
    VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                .offset = 0, .size = sizeof(render_pc) };
    VkPipelineLayoutCreateInfo pli = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                       .setLayoutCount = 1, .pSetLayouts = &e->dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    r = p_vkCreatePipelineLayout(e->dev, &pli, NULL, &e->pl);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreatePipelineLayout (%d)", (int)r); return NULL; }
    VkDescriptorPoolSize ps[2] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4096 } };
    VkDescriptorPoolCreateInfo dpi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                       .maxSets = 4096, .poolSizeCount = 2, .pPoolSizes = ps };
    r = p_vkCreateDescriptorPool(e->dev, &dpi, NULL, &e->dpool);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateDescriptorPool (%d)", (int)r); return NULL; }

    VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
                                .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                                .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .maxLod = 0.0f };
    r = p_vkCreateSampler(e->dev, &sci, NULL, &e->sampler);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateSampler (%d)", (int)r); return NULL; }

    if (make_pipeline2d(e, err, errlen) != 0 ||
        make_pipeline_overlay(e, 1, &e->pipe_ov, err, errlen) != 0 ||
        make_pipeline_overlay(e, 0, &e->pipe_ov_nz, err, errlen) != 0) {
        render_engine_destroy(e); return NULL;
    }
    e->ovcap = 65536;   /* 22 sombras LOD0 (786 v) + balon + clima */
    if (make_buffer(e, (VkDeviceSize)e->ovcap * sizeof(render_overlay_vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &e->ovbuf, &e->ovmem, &e->ovmap, err, errlen) != 0) {
        render_engine_destroy(e); return NULL;
    }
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    if (upload_tex(e, white, 1, 1, 1, &e->white, err, errlen) != 0 ||
        bind_tex2d(e, &e->white, err, errlen) != 0) { render_engine_destroy(e); return NULL; }
    if (p2d_init(e, err, errlen) != 0) { render_engine_destroy(e); return NULL; }
    return e;
}

render_engine *render_engine_create(int width, int height, char *err, size_t errlen) {
    return engine_create(width, height, NULL, err, errlen);
}

render_engine *render_engine_create_window(void *native_window, int width, int height, char *err, size_t errlen) {
#ifndef __ANDROID__
    (void)native_window; (void)width; (void)height;
    fail(err, errlen, "render: create_window solo esta implementado en Android");
    return NULL;
#else
    if (!native_window) { fail(err, errlen, "render: ventana nula"); return NULL; }
    return engine_create(width, height, native_window, err, errlen);
#endif
}

void render_engine_destroy(render_engine *e) {
    if (!e) return;
    if (!e->dev) {
        if (e->surf && e->inst && p_vkDestroySurfaceKHR) p_vkDestroySurfaceKHR(e->inst, e->surf, NULL);
        if (e->inst && p_vkDestroyInstance) p_vkDestroyInstance(e->inst, NULL);
        free(e->pixels);
        free(e);
        return;
    }
    destroy_engine_resources(e);
}

#define RENDER_MAX_BONES 64

static void mat4_identity(float m[16]) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void mat4_mul_f(float out[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}

static void mat4_trs(const float t[3], const float q_in[4], const float s[3], float m[16]) {
    float q[4] = { q_in[0], q_in[1], q_in[2], q_in[3] };
    float len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (len < 1e-12f) { q[0] = q[1] = q[2] = 0.0f; q[3] = 1.0f; len = 1.0f; }
    const float x = q[0] / len, y = q[1] / len, z = q[2] / len, w = q[3] / len;
    m[0] = (1.0f - 2.0f * y * y - 2.0f * z * z) * s[0];
    m[1] = (2.0f * x * y + 2.0f * z * w) * s[0];
    m[2] = (2.0f * x * z - 2.0f * y * w) * s[0];
    m[3] = 0.0f;
    m[4] = (2.0f * x * y - 2.0f * z * w) * s[1];
    m[5] = (1.0f - 2.0f * x * x - 2.0f * z * z) * s[1];
    m[6] = (2.0f * y * z + 2.0f * x * w) * s[1];
    m[7] = 0.0f;
    m[8] = (2.0f * x * z + 2.0f * y * w) * s[2];
    m[9] = (2.0f * y * z - 2.0f * x * w) * s[2];
    m[10] = (1.0f - 2.0f * x * x - 2.0f * y * y) * s[2];
    m[11] = 0.0f;
    m[12] = t[0]; m[13] = t[1]; m[14] = t[2]; m[15] = 1.0f;
}

static int bone_rest_matrices(const p6m_model *M, float skin[RENDER_MAX_BONES][16],
                              char *err, size_t errlen) {
    for (uint32_t i = 0; i < RENDER_MAX_BONES; i++) mat4_identity(skin[i]);
    if (M->nbones > RENDER_MAX_BONES) {
        return fail(err, errlen, "render: %u huesos supera el maximo %d", M->nbones, RENDER_MAX_BONES);
    }
    if (!M->nbones) return 0;
    float local[RENDER_MAX_BONES][16], glob[RENDER_MAX_BONES][16];
    uint8_t state[RENDER_MAX_BONES];
    memset(state, 0, sizeof state);
    for (uint32_t i = 0; i < M->nbones; i++)
        mat4_trs(M->bones[i].t, M->bones[i].r, M->bones[i].s, local[i]);
    for (uint32_t k = 0; k < M->nbones; k++) {
        uint32_t chain[RENDER_MAX_BONES];
        int n = 0;
        uint32_t b = k;
        while (state[b] != 1) {
            if (n >= RENDER_MAX_BONES) return fail(err, errlen, "render: ciclo de huesos");
            chain[n++] = b;
            const uint32_t p = M->bones[b].parent;
            if (p == 0xFFFFFFFFu || p >= M->nbones) break;
            b = p;
        }
        for (int j = n - 1; j >= 0; j--) {
            const uint32_t bi = chain[j];
            const uint32_t p = M->bones[bi].parent;
            if (p == 0xFFFFFFFFu || p >= M->nbones) memcpy(glob[bi], local[bi], 64);
            else mat4_mul_f(glob[bi], glob[p], local[bi]);
            state[bi] = 1;
        }
    }
    for (uint32_t i = 0; i < M->nbones; i++)
        mat4_mul_f(skin[i], glob[i], M->bones[i].inv_bind);
    return 0;
}

static void bounds_of(const p6m_model *m, float lo[3], float hi[3]) {
    for (int k = 0; k < 3; k++) { lo[k] = FLT_MAX; hi[k] = -FLT_MAX; }
    for (uint32_t i = 0; i < m->nv; i++)
        for (int k = 0; k < 3; k++) {
            const float v = m->pos[3u * i + (uint32_t)k];
            if (v < lo[k]) lo[k] = v;
            if (v > hi[k]) hi[k] = v;
        }
}

static render_mesh *mesh_from_model(render_engine *e, p6m_model M, const char *path,
                                    int filter, uint64_t cat_bits, char *err, size_t errlen) {
    if (!e || !path) { p6m_model_free(&M); fail(err, errlen, "render: argumentos invalidos"); return NULL; }
    if (!M.nv || !M.nt || !M.idx || !M.pos || !M.nrm || !M.uv || !M.sec || !M.nsec || !M.nmats || !M.mats) {
        p6m_model_free(&M);
        fail(err, errlen, "%s: P6M sin geometria/materiales", path);
        return NULL;
    }
    render_mesh *m = (render_mesh *)calloc(1, sizeof *m);
    if (!m) { p6m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
    m->nv = M.nv;
    m->nindices = M.nt * 3u;
    m->nbones = M.nbones;
    bounds_of(&M, m->lo, m->hi);
    if (M.nbones > RENDER_MAX_BONES) {
        render_mesh_destroy(e, m);
        p6m_model_free(&M);
        fail(err, errlen, "%s: %u huesos supera %d", path, M.nbones, RENDER_MAX_BONES);
        return NULL;
    }
    if (make_buffer(e, (VkDeviceSize)RENDER_MAX_BONES * 16u * sizeof(float),
                    VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &m->bbuf, &m->bmem, &m->bmap, err, errlen) != 0) {
        render_mesh_destroy(e, m);
        p6m_model_free(&M);
        return NULL;
    }
    if (make_buffer(e, (VkDeviceSize)sizeof(render_light_gpu_block), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &m->lbuf, &m->lmem, &m->lmap, err, errlen) != 0) {
        render_mesh_destroy(e, m);
        p6m_model_free(&M);
        return NULL;
    }
    memset(m->lmap, 0, sizeof(render_light_gpu_block));
    {
        float skin[RENDER_MAX_BONES][16];
        if (bone_rest_matrices(&M, skin, err, errlen) != 0) {
            render_mesh_destroy(e, m);
            p6m_model_free(&M);
            return NULL;
        }
        memcpy(m->bmap, skin, sizeof skin);
    }

    if (M.nbones) {
        m->bones = (render_bone *)calloc(M.nbones, sizeof *m->bones);
        if (!m->bones) { render_mesh_destroy(e, m); p6m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
        for (uint32_t i = 0; i < M.nbones; i++) {
            const p6m_bone *src = &M.bones[i];
            render_bone *dst = &m->bones[i];
            dst->parent = src->parent;
            memcpy(dst->name, src->name, sizeof dst->name);
            memcpy(dst->t, src->t, sizeof dst->t);
            memcpy(dst->r, src->r, sizeof dst->r);
            memcpy(dst->s, src->s, sizeof dst->s);
            memcpy(dst->inv_bind, src->inv_bind, sizeof dst->inv_bind);
        }
        /* Mapa de huesos al rig vivo (una vez al cargar; set_live_rig no analiza nombres). */
        unsigned seen = 0;
        int rig_ok = 1;
        for (uint32_t i = 0; i < M.nbones; i++) {
            render_bone *dst = &m->bones[i];
            int idx = -1;
            if (sscanf(dst->name, "t1_%d", &idx) == 1 && idx >= 0 && idx < 19) {
                dst->rig_kind = 1; dst->rig_t1 = (uint8_t)idx;
                seen |= 1u << idx;
            } else if (sscanf(dst->name, "t2_%d", &idx) == 1) {
                if (dst->parent >= M.nbones) { rig_ok = 0; break; }
                dst->rig_kind = 2;
                mat4_trs(dst->t, dst->r, dst->s, dst->rig_local);
                dst->rig_local[12] /= 2048.0f; dst->rig_local[13] /= 2048.0f; dst->rig_local[14] /= 2048.0f;
            } else {
                rig_ok = 0; break;
            }
        }
        m->rig_ok = rig_ok && seen == 0x7FFFFu;
    }
    if (M.nanims) {
        m->anims = (render_anim *)calloc(M.nanims, sizeof *m->anims);
        if (!m->anims) { render_mesh_destroy(e, m); p6m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
        m->nanims = M.nanims;
        for (uint32_t a = 0; a < M.nanims; a++) {
            const p6m_anim *sa = &M.anims[a];
            render_anim *da = &m->anims[a];
            da->duration = sa->duration; da->fps = sa->fps; da->nch = sa->nch;
            if (!sa->nch) continue;
            da->ch = (render_chan *)calloc(sa->nch, sizeof *da->ch);
            if (!da->ch) { render_mesh_destroy(e, m); p6m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
            for (uint32_t c = 0; c < sa->nch; c++) {
                const p6m_chan *sc = &sa->ch[c];
                render_chan *dc = &da->ch[c];
                dc->bone = sc->bone; dc->path = sc->path; dc->nkeys = sc->nkeys;
                if (!sc->nkeys) continue;
                dc->times = (float *)malloc((size_t)sc->nkeys * sizeof(float));
                dc->vals = (float *)malloc((size_t)sc->nkeys * 4u * sizeof(float));
                if (!dc->times || !dc->vals) {
                    render_mesh_destroy(e, m); p6m_model_free(&M);
                    fail(err, errlen, "sin memoria"); return NULL;
                }
                memcpy(dc->times, sc->times, (size_t)sc->nkeys * sizeof(float));
                memcpy(dc->vals, sc->vals, (size_t)sc->nkeys * 4u * sizeof(float));
            }
        }
    }

    render_vertex *verts = (render_vertex *)calloc(M.nv, sizeof *verts);
    if (!verts) { render_mesh_destroy(e, m); p6m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
    for (uint32_t i = 0; i < M.nv; i++) {
        render_vertex *v = &verts[i];
        for (int k = 0; k < 3; k++) { v->pos[k] = M.pos[3u * i + (uint32_t)k]; v->nrm[k] = M.nrm[3u * i + (uint32_t)k]; }
        v->uv[0] = M.uv[2u * i]; v->uv[1] = M.uv[2u * i + 1u];
        if (M.rgba) memcpy(v->rgba, M.rgba + 4u * i, 4);
        else memset(v->rgba, 255, 4);
        if (M.joints) memcpy(v->joints, M.joints + 4u * i, 4);
        if (M.weights) memcpy(v->weights, M.weights + 4u * i, 4);
    }
    /* Agrupa los indices por material: una seccion P6M por material en vez de una por
     * trozo/node (el estadio pasa de 183 a 32 draw calls y un cuerpo de 75 a 1). */
    m->sec = (render_section *)calloc(M.nmats ? M.nmats : 1u, sizeof *m->sec);
    uint32_t *sorted_idx = (uint32_t *)malloc((size_t)M.nt * 3u * sizeof(uint32_t));
    if (!m->sec || !sorted_idx) {
        free(sorted_idx); free(verts);
        render_mesh_destroy(e, m); p6m_model_free(&M);
        fail(err, errlen, "sin memoria"); return NULL;
    }
    uint32_t out_idx = 0;
    for (uint32_t mat = 0; mat < M.nmats; mat++) {
        const uint32_t first = out_idx;
        for (uint32_t k = 0; k < M.nsec; k++) {
            const p6m_section *sec = &M.sec[k];
            if (sec->mat != mat) continue;
            if (filter && (sec->cat >= 64u || !((cat_bits >> sec->cat) & 1ull))) continue;
            if (sec->first_index > M.nt * 3u || sec->index_count > M.nt * 3u - sec->first_index) continue;
            uint32_t count = sec->index_count - sec->index_count % 3u;
            if (count < 3u) continue;
            memcpy(sorted_idx + out_idx, M.idx + sec->first_index, (size_t)count * sizeof(uint32_t));
            out_idx += count;
        }
        if (out_idx > first) {
            m->sec[m->nsec].first = first;
            m->sec[m->nsec].count = out_idx - first;
            m->sec[m->nsec].mat = mat;
            m->nsec++;
        }
    }
    if (!m->nsec) {
        if (filter) {
            free(sorted_idx); free(verts);
            render_mesh_destroy(e, m); p6m_model_free(&M);
            fail(err, errlen, "%s: ninguna seccion P6M con las categorias pedidas", path);
            return NULL;
        }
        const uint32_t count = M.nt * 3u;
        memcpy(sorted_idx, M.idx, (size_t)count * sizeof(uint32_t));
        out_idx = count;
        m->sec[0].first = 0; m->sec[0].count = count; m->sec[0].mat = 0;
        m->nsec = 1;
    }
    m->nindices = out_idx;

    void *vmap = NULL, *imap = NULL;
    if (make_buffer(e, (VkDeviceSize)M.nv * sizeof *verts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &m->vbuf, &m->vmem, &vmap, err, errlen) != 0 ||
        make_buffer(e, (VkDeviceSize)m->nindices * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &m->ibuf, &m->imem, &imap, err, errlen) != 0) {
        free(sorted_idx); free(verts); render_mesh_destroy(e, m); p6m_model_free(&M); return NULL;
    }
    m->vmap = vmap;
    if (M.nmorph) {
        m->base = verts;
        m->nmorph = M.nmorph;
        m->morph = (render_morph *)calloc(M.nmorph, sizeof *m->morph);
        if (!m->morph) {
            render_mesh_destroy(e, m); p6m_model_free(&M);
            fail(err, errlen, "sin memoria"); return NULL;
        }
        for (uint32_t i = 0; i < M.nmorph; i++) {
            const p6m_morph_chan *src = &M.morph[i];
            render_morph *dst = &m->morph[i];
            dst->count = src->count;
            dst->flags = src->flags;
            dst->weight = src->weight;
            if (src->count) {
                dst->vidx = (uint32_t *)malloc((size_t)src->count * sizeof(uint32_t));
                dst->dv = (float *)malloc((size_t)src->count * 3u * sizeof(float));
                if (src->dnv) dst->dnv = (float *)malloc((size_t)src->count * 3u * sizeof(float));
                if (src->duv) dst->duv = (float *)malloc((size_t)src->count * 2u * sizeof(float));
                if (!dst->vidx || !dst->dv || (src->dnv && !dst->dnv) || (src->duv && !dst->duv)) {
                    render_mesh_destroy(e, m); p6m_model_free(&M);
                    fail(err, errlen, "sin memoria"); return NULL;
                }
                memcpy(dst->vidx, src->vidx, (size_t)src->count * sizeof(uint32_t));
                memcpy(dst->dv, src->dv, (size_t)src->count * 3u * sizeof(float));
                if (src->dnv) memcpy(dst->dnv, src->dnv, (size_t)src->count * 3u * sizeof(float));
                if (src->duv) memcpy(dst->duv, src->duv, (size_t)src->count * 2u * sizeof(float));
            }
        }
        (void)render_mesh_set_morph(m, 0, m->morph[0].weight);
    } else {
        memcpy(m->vmap, verts, (size_t)M.nv * sizeof *verts);
        free(verts);
    }
    memcpy(imap, sorted_idx, (size_t)m->nindices * sizeof(uint32_t));
    p_vkUnmapMemory(e->dev, m->imem);
    free(sorted_idx);

    m->ntex = M.ntex;
    m->tex = M.ntex ? (render_texture *)calloc(M.ntex, sizeof *m->tex) : NULL;
    if (M.ntex && !m->tex) { render_mesh_destroy(e, m); p6m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
    if (M.ntex && upload_tex_batch(e, M.tex, M.ntex, m->tex, err, errlen) != 0) {
        render_mesh_destroy(e, m); p6m_model_free(&M); return NULL;
    }

    m->nmat = M.nmats;
    m->mat = (render_material *)calloc(m->nmat, sizeof *m->mat);
    if (!m->mat) { render_mesh_destroy(e, m); p6m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
    for (uint32_t i = 0; i < M.nmats; i++) {
        const p6m_mat *src = &M.mats[i];
        render_material *dst = &m->mat[i];
        memcpy(dst->base_color, src->base_color, sizeof dst->base_color);
        memcpy(dst->uv_scale, src->uv_scale, sizeof dst->uv_scale);
        memcpy(dst->uv_offset, src->uv_offset, sizeof dst->uv_offset);
        dst->atest = src->atest;
        dst->atest_ref = src->atest_ref;
        dst->blend = src->blend;
        dst->blend_a = src->blend_a;
        dst->blend_b = src->blend_b;
        dst->blend_eq = src->blend_eq;
        dst->tex = src->tex;
        dst->depth_test = dst->depth_write = 1;
        if (get_mesh_pipeline_ex(e, src, 1, 1, &dst->pipe, err, errlen) != 0) {
            render_mesh_destroy(e, m); p6m_model_free(&M);
            return NULL;
        }
        VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                           .descriptorPool = e->dpool, .descriptorSetCount = 1,
                                           .pSetLayouts = &e->dsl };
        VkResult r = p_vkAllocateDescriptorSets(e->dev, &ai, &dst->set);
        if (r != VK_SUCCESS) {
            render_mesh_destroy(e, m); p6m_model_free(&M);
            fail(err, errlen, "vkAllocateDescriptorSets material (%d)", (int)r);
            return NULL;
        }
        const VkImageView view = (src->tex >= 0 && (uint32_t)src->tex < m->ntex)
                                     ? m->tex[src->tex].view : e->white.view;
        VkDescriptorImageInfo di = { .sampler = e->sampler, .imageView = view,
                                     .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkDescriptorBufferInfo bi = { .buffer = m->bbuf, .offset = 0,
                                      .range = RENDER_MAX_BONES * 16u * sizeof(float) };
        VkDescriptorBufferInfo bl = { .buffer = m->lbuf, .offset = 0,
                                      .range = sizeof(render_light_gpu_block) };
        VkWriteDescriptorSet wr[3] = {
            { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dst->set,
              .dstBinding = 0, .descriptorCount = 1,
              .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &di },
            { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dst->set,
              .dstBinding = 1, .descriptorCount = 1,
              .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &bi },
            { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dst->set,
              .dstBinding = 2, .descriptorCount = 1,
              .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &bl } };
        p_vkUpdateDescriptorSets(e->dev, 3, wr, 0, NULL);
    }

    fprintf(stderr, "render: %s: %u vertices, %u triangulos, %u grupos (secciones P6M %u), %u materiales, %u texturas\n",
            path, M.nv, M.nt, m->nsec, M.nsec, m->nmat, m->ntex);
    p6m_model_free(&M);
    return m;
}

static render_mesh *mesh_load_ex(render_engine *e, const char *path, long entry_id,
                                 int filter, uint64_t cat_bits, char *err, size_t errlen) {
    if (!e || !path) { fail(err, errlen, "render: argumentos invalidos"); return NULL; }
    p6m_model M;
    if (render_asset_load_p6m(path, entry_id, &M, err, errlen) != 0) return NULL;
    return mesh_from_model(e, M, path, filter, cat_bits, err, errlen);
}

render_mesh *render_mesh_from_model(render_engine *e, p6m_model *src, const char *label,
                                    char *err, size_t errlen) {
    if (!src) { fail(err, errlen, "render: modelo nulo"); return NULL; }
    p6m_model M = *src;
    memset(src, 0, sizeof *src);
    return mesh_from_model(e, M, label && *label ? label : "modelo", 0, 0, err, errlen);
}

render_mesh *render_mesh_load(render_engine *e, const char *path, long entry_id, char *err, size_t errlen) {
    return mesh_load_ex(e, path, entry_id, 0, 0, err, errlen);
}

render_mesh *render_mesh_load_cats(render_engine *e, const char *path, long entry_id,
                                   uint64_t cat_bits, char *err, size_t errlen) {
    return mesh_load_ex(e, path, entry_id, 1, cat_bits, err, errlen);
}

uint32_t render_mesh_morph_count(const render_mesh *m) { return m ? m->nmorph : 0; }

static void mesh_apply_morphs(render_mesh *m) {
    memcpy(m->vmap, m->base, (size_t)m->nv * sizeof *m->base);
    render_vertex *dst = (render_vertex *)m->vmap;
    for (uint32_t c = 0; c < m->nmorph; c++) {
        const render_morph *mc = &m->morph[c];
        const float w = mc->weight;
        if (w == 0.0f) continue;
        for (uint32_t k = 0; k < mc->count; k++) {
            const uint32_t vi = mc->vidx[k];
            if (vi >= m->nv) continue;
            render_vertex *v = &dst[vi];
            for (int a = 0; a < 3; a++) v->pos[a] += w * mc->dv[3u * k + (uint32_t)a];
            if (mc->dnv) for (int a = 0; a < 3; a++) v->nrm[a] += w * mc->dnv[3u * k + (uint32_t)a];
            if (mc->duv) for (int a = 0; a < 2; a++) v->uv[a] += w * mc->duv[2u * k + (uint32_t)a];
        }
    }
}

int render_mesh_set_morph(render_mesh *m, uint32_t index, float weight) {
    if (!m || !m->morph || index >= m->nmorph || !m->base || !m->vmap) return -1;
    m->morph[index].weight = weight;
    mesh_apply_morphs(m);
    return 0;
}

int render_mesh_set_morphs(render_mesh *m, const float *weights, uint32_t count) {
    if (!m || !m->morph || !m->base || !m->vmap) return -1;
    if (count && !weights) return -1;
    int changed = 0;
    const uint32_t n = count < m->nmorph ? count : m->nmorph;
    for (uint32_t i = 0; i < n; i++) {
        if (m->morph[i].weight != weights[i]) { m->morph[i].weight = weights[i]; changed = 1; }
    }
    if (changed) mesh_apply_morphs(m);
    return 0;
}

uint32_t render_mesh_anim_count(const render_mesh *m) { return m ? m->nanims : 0; }

static void sample_chan(const render_chan *c, float t, float out[4]) {
    if (!c || !c->nkeys) return;
    if (t <= c->times[0]) { memcpy(out, c->vals, 16); return; }
    if (t >= c->times[c->nkeys - 1]) { memcpy(out, c->vals + 4u * (c->nkeys - 1), 16); return; }
    uint32_t hi = 1;
    while (hi < c->nkeys && c->times[hi] < t) hi++;
    const uint32_t lo = hi - 1u;
    const float dt = c->times[hi] - c->times[lo];
    const float a = dt > 1e-9f ? (t - c->times[lo]) / dt : 0.0f;
    for (int k = 0; k < 4; k++) out[k] = c->vals[4u * lo + (uint32_t)k] * (1.0f - a) + c->vals[4u * hi + (uint32_t)k] * a;
    if (c->path == 1) {
        const float l = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
        if (l > 1e-12f) for (int k = 0; k < 4; k++) out[k] /= l;
    }
}

int render_mesh_set_animation(render_mesh *m, uint32_t index, float time) {
    if (!m || !m->bmap || !m->bones || !m->anims || index >= m->nanims || m->nbones == 0) return -1;
    const render_anim *a = &m->anims[index];
    const uint32_t nb = m->nbones;
    float local[RENDER_MAX_BONES][16], glob[RENDER_MAX_BONES][16], skin[RENDER_MAX_BONES][16];
    for (uint32_t i = 0; i < nb; i++) {
        const render_bone *b = &m->bones[i];
        float t[3] = { b->t[0], b->t[1], b->t[2] };
        float r[4] = { b->r[0], b->r[1], b->r[2], b->r[3] };
        float s[3] = { b->s[0], b->s[1], b->s[2] };
        for (uint32_t c = 0; c < a->nch; c++) {
            const render_chan *ch = &a->ch[c];
            if (ch->bone != i) continue;
            float o[4];
            sample_chan(ch, time, o);
            if (ch->path == 0) { t[0] = o[0]; t[1] = o[1]; t[2] = o[2]; }
            else if (ch->path == 1) { r[0] = o[0]; r[1] = o[1]; r[2] = o[2]; r[3] = o[3]; }
            else if (ch->path == 2) { s[0] = o[0]; s[1] = o[1]; s[2] = o[2]; }
        }
        mat4_trs(t, r, s, local[i]);
    }
    uint8_t done[RENDER_MAX_BONES];
    memset(done, 0, sizeof done);
    for (uint32_t pass = 0; pass < nb; pass++) {
        int progress = 0;
        for (uint32_t i = 0; i < nb; i++) {
            if (done[i]) continue;
            const uint32_t p = m->bones[i].parent;
            if (p == 0xFFFFFFFFu || p >= nb) { memcpy(glob[i], local[i], 64); done[i] = 1; progress = 1; }
            else if (done[p]) { mat4_mul_f(glob[i], glob[p], local[i]); done[i] = 1; progress = 1; }
        }
        if (!progress) break;
    }
    for (uint32_t i = 0; i < nb; i++) {
        if (!done[i]) mat4_identity(glob[i]);
        mat4_mul_f(skin[i], glob[i], m->bones[i].inv_bind);
    }
    return render_mesh_set_bones(m, &skin[0][0], nb);
}

int render_mesh_set_live_rig_lod(render_mesh *m, const float *t1, int low13) {
    if (!m || !m->bmap || !m->bones || !t1 || !m->rig_ok || m->nbones > RENDER_MAX_BONES) return -1;
    const uint32_t nb = m->nbones;
    float live[RENDER_MAX_BONES][16], out[RENDER_MAX_BONES][16];
    uint8_t done[RENDER_MAX_BONES];
    memset(done, 0, sizeof done);
    for (uint32_t i = 0; i < nb; i++) {
        if (m->bones[i].rig_kind == 1) {
            memcpy(live[i], t1 + 16u * (size_t)m->bones[i].rig_t1, 64);
            done[i] = 1;
        }
    }
    uint32_t left = 0;
    for (uint32_t i = 0; i < nb; i++) if (!done[i]) left++;
    for (uint32_t pass = 0; pass < nb && left; pass++) {
        int progress = 0;
        for (uint32_t i = 0; i < nb; i++) {
            if (done[i] || m->bones[i].rig_kind != 2) continue;
            const uint32_t p = m->bones[i].parent;
            if (!done[p]) continue;
            mat4_mul_f(live[i], live[p], m->bones[i].rig_local);
            done[i] = 1; left--; progress = 1;
        }
        if (!progress) return -1;
    }
    if (left) return -1;
    for (uint32_t i = 0; i < nb; i++) {
        float m2[16];
        memcpy(m2, live[i], 64);
        for (int k = 0; k < 12; k++) m2[k] /= 2048.0f;
        mat4_mul_f(out[i], m2, m->bones[i].inv_bind);
    }
    if (low13) {
        for (uint32_t i = 0; i < nb; i++) {
            if (m->bones[i].rig_kind != 1) continue;
            const int j = m->bones[i].rig_t1;
            if (j <= 11 || j == 16) continue;       /* presentes en el rig de 13 */
            /* ancestro presente: 12->4, 13->5, 14->9, 15->10, 17->9, 18->10 (cadena de padres) */
            uint32_t p = m->bones[i].parent;
            while (p < nb) {
                if (m->bones[p].rig_kind == 1 &&
                    (m->bones[p].rig_t1 <= 11 || m->bones[p].rig_t1 == 16)) break;
                p = m->bones[p].parent;
            }
            if (p < nb) memcpy(out[i], out[p], 64);
        }
    }
    return render_mesh_set_bones(m, &out[0][0], nb);
}

int render_mesh_set_live_rig(render_mesh *m, const float *t1) {
    return render_mesh_set_live_rig_lod(m, t1, 0);
}

uint32_t render_mesh_get_bones(const render_mesh *m, float *mats, uint32_t max) {
    if (!m || !m->bmap || !mats) return 0;
    const uint32_t n = m->nbones < max ? m->nbones : max;
    if (n) memcpy(mats, m->bmap, (size_t)n * 16u * sizeof(float));
    return n;
}

int render_mesh_update_texture_abgr(render_engine *e, render_mesh *m, uint32_t index,
                                    const uint32_t *abgr, int w, int h, char *err, size_t errlen) {
    if (!e || !m || !m->tex || index >= m->ntex || !abgr || w <= 0 || h <= 0)
        return fail(err, errlen, "render: textura de malla invalida");
    const size_t n = (size_t)w * (size_t)h;
    uint8_t *rgba = (uint8_t *)malloc(n * 4u);
    if (!rgba) return fail(err, errlen, "sin memoria");
    for (size_t i = 0; i < n; i++) {
        const uint32_t c = abgr[i];
        rgba[4u * i + 0] = (uint8_t)(c & 0xFFu);
        rgba[4u * i + 1] = (uint8_t)((c >> 8) & 0xFFu);
        rgba[4u * i + 2] = (uint8_t)((c >> 16) & 0xFFu);
        rgba[4u * i + 3] = (uint8_t)((c >> 24) & 0xFFu);
    }
    render_texture nt;
    const int rc = upload_tex(e, rgba, w, h, 0, &nt, err, errlen);
    free(rgba);
    if (rc != 0) return -1;
    free_image(e, &m->tex[index].img, &m->tex[index].mem, &m->tex[index].view);
    m->tex[index] = nt;
    for (uint32_t i = 0; i < m->nmat; i++) {
        render_material *mat = &m->mat[i];
        if (mat->tex != (int32_t)index) continue;
        VkDescriptorImageInfo di = { .sampler = e->sampler, .imageView = m->tex[index].view,
                                     .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet wr = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = mat->set,
                                    .dstBinding = 0, .dstArrayElement = 0,
                                    .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    .descriptorCount = 1, .pImageInfo = &di };
        p_vkUpdateDescriptorSets(e->dev, 1, &wr, 0, NULL);
    }
    return 0;
}

int render_mesh_set_vertex_offsets(render_mesh *m, const uint32_t *vidx, const float *off3, uint32_t count) {
    if (!m || !m->vmap || (count && (!vidx || !off3))) return -1;
    if (!m->obase) {
        m->obase = (render_vertex *)malloc((size_t)m->nv * sizeof *m->obase);
        if (!m->obase) return -1;
        memcpy(m->obase, m->vmap, (size_t)m->nv * sizeof *m->obase);
    }
    render_vertex *dst = (render_vertex *)m->vmap;
    /* La tela de un cuerpo usa siempre la misma lista de vertices: si coincide con la
     * anterior no hace falta restaurar las posiciones viejas ni rehacer olist. */
    if (count && vidx && m->osrc == (const void *)vidx && m->onum == count) {
        for (uint32_t k = 0; k < count; k++) {
            const uint32_t vi = vidx[k];
            if (vi >= m->nv) continue;
            for (int a = 0; a < 3; a++) dst[vi].pos[a] = m->obase[vi].pos[a] + off3[3u * k + (uint32_t)a];
        }
        return 0;
    }
    for (uint32_t i = 0; i < m->onum; i++) {
        const uint32_t vi = m->olist[i];
        if (vi < m->nv) memcpy(dst[vi].pos, m->obase[vi].pos, 3u * sizeof(float));
    }
    if (count) {
        uint32_t *lst = (uint32_t *)realloc(m->olist, (size_t)count * sizeof(uint32_t));
        if (!lst) return -1;
        m->olist = lst;
        uint32_t keep = 0;
        for (uint32_t k = 0; k < count; k++) {
            const uint32_t vi = vidx[k];
            if (vi >= m->nv) continue;
            for (int a = 0; a < 3; a++) dst[vi].pos[a] = m->obase[vi].pos[a] + off3[3u * k + (uint32_t)a];
            m->olist[keep++] = vi;
        }
        m->onum = keep;
        m->osrc = keep == count ? (const void *)vidx : NULL;
    } else {
        m->onum = 0;
        m->osrc = NULL;
    }
    return 0;
}

int render_mesh_update_vertices(render_mesh *m, const float *pos, const float *nrm, const float *uv,
                                const uint8_t *rgba, uint32_t nv) {
    if (!m || !m->vmap || !pos || !nrm || !uv || m->nv != nv || m->nmorph || m->base) return -1;
    render_vertex *dst = (render_vertex *)m->vmap;
    for (uint32_t i = 0; i < nv; i++) {
        render_vertex *v = &dst[i];
        for (int k = 0; k < 3; k++) { v->pos[k] = pos[3u * i + (uint32_t)k]; v->nrm[k] = nrm[3u * i + (uint32_t)k]; }
        v->uv[0] = uv[2u * i]; v->uv[1] = uv[2u * i + 1u];
        if (rgba) memcpy(v->rgba, rgba + 4u * i, 4);
        else memset(v->rgba, 255, 4);
        memset(v->joints, 0, 4);
        memset(v->weights, 0, 4);
    }
    for (int k = 0; k < 3; k++) { m->lo[k] = FLT_MAX; m->hi[k] = -FLT_MAX; }
    for (uint32_t i = 0; i < nv; i++)
        for (int k = 0; k < 3; k++) {
            const float q = pos[3u * i + (uint32_t)k];
            if (q < m->lo[k]) m->lo[k] = q;
            if (q > m->hi[k]) m->hi[k] = q;
        }
    return 0;
}

int render_mesh_set_lighting(render_mesh *m, const render_lighting *l, const float model[16]) {
    if (!m || !m->lmap) return -1;
    render_light_gpu_block b;
    memset(&b, 0, sizeof b);
    if (!l || !l->enabled) { memcpy(m->lmap, &b, sizeof b); return 0; }
    if (model) memcpy(b.model, model, 16 * sizeof(float));
    else for (int k = 0; k < 4; k++) b.model[5u * k] = 1.0f;
    for (int k = 0; k < 3; k++) {
        b.emissive_alpha[k] = l->emissive[k];
        b.ambient_g[k] = l->ambient_g[k];
        b.mat_amb[k] = l->mat_amb[k];
        b.mat_dif[k] = l->mat_dif[k];
        b.fog_color[k] = l->fog_color[k];
    }
    b.emissive_alpha[3] = l->mat_alpha;
    b.ambient_g[3] = l->nsign;
    b.counts[0] = (float)(l->nlights < 0 ? 0 : l->nlights > 4 ? 4 : l->nlights);
    b.counts[1] = l->lit ? 1.0f : 0.0f;
    b.counts[2] = l->fog ? 1.0f : 0.0f;
    b.counts[3] = 1.0f;
    b.fog_end_scale[0] = l->fog_end;
    b.fog_end_scale[1] = l->fog_scale;
    for (int i = 0; i < 4; i++) {
        const render_light_src *s = &l->light[i];
        for (int k = 0; k < 3; k++) {
            b.light[i].pos[k] = s->pos[k];
            b.light[i].att[k] = s->att[k];
            b.light[i].amb[k] = s->amb[k];
            b.light[i].dif[k] = s->dif[k];
        }
        b.light[i].pos[3] = s->point ? 1.0f : 0.0f;
    }
    memcpy(m->lmap, &b, sizeof b);
    return 0;
}

int render_mesh_set_material_uv(render_mesh *m, uint32_t mat, float su, float sv, float ou, float ov) {
    if (!m || !m->mat || mat >= m->nmat) return -1;
    m->mat[mat].uv_scale[0] = su; m->mat[mat].uv_scale[1] = sv;
    m->mat[mat].uv_offset[0] = ou; m->mat[mat].uv_offset[1] = ov;
    return 0;
}

int render_mesh_set_material_depth(render_engine *e, render_mesh *m, uint32_t mat, int test, int write,
                                   char *err, size_t errlen) {
    if (!e || !m || !m->mat || mat >= m->nmat) return fail(err, errlen, "render: material invalido");
    render_material *dst = &m->mat[mat];
    test = test ? 1 : 0; write = write ? 1 : 0;
    if (dst->depth_test == test && dst->depth_write == write) return 0;
    p6m_mat tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.blend = dst->blend; tmp.blend_a = dst->blend_a; tmp.blend_b = dst->blend_b; tmp.blend_eq = dst->blend_eq;
    VkPipeline pipe = VK_NULL_HANDLE;
    if (get_mesh_pipeline_ex(e, &tmp, test, write, &pipe, err, errlen) != 0) return -1;
    dst->depth_test = (uint8_t)test; dst->depth_write = (uint8_t)write; dst->pipe = pipe;
    return 0;
}

void render_mesh_destroy(render_engine *e, render_mesh *m) {
    if (!m) return;
    if (e && e->dev) {
        for (uint32_t i = 0; i < m->ntex; i++) free_image(e, &m->tex[i].img, &m->tex[i].mem, &m->tex[i].view);
        if (m->vmap && m->vmem) { p_vkUnmapMemory(e->dev, m->vmem); m->vmap = NULL; }
        free_buffer(e, &m->vbuf, &m->vmem);
        free_buffer(e, &m->ibuf, &m->imem);
        free_buffer(e, &m->bbuf, &m->bmem);
        if (m->lmap) { p_vkUnmapMemory(e->dev, m->lmem); m->lmap = NULL; }
        free_buffer(e, &m->lbuf, &m->lmem);
    }
    free(m->base);
    free(m->obase);
    free(m->olist);
    for (uint32_t i = 0; i < m->nmorph; i++) {
        free(m->morph[i].vidx); free(m->morph[i].dv);
        free(m->morph[i].dnv); free(m->morph[i].duv);
    }
    free(m->morph);
    free(m->bones);
    for (uint32_t a = 0; a < m->nanims; a++) {
        for (uint32_t c = 0; c < m->anims[a].nch; c++) {
            free(m->anims[a].ch[c].times); free(m->anims[a].ch[c].vals);
        }
        free(m->anims[a].ch);
    }
    free(m->anims);
    free(m->tex);
    free(m->mat);
    free(m->sec);
    free(m);
}

void render_mesh_bounds(const render_mesh *m, float lo[3], float hi[3]) {
    for (int k = 0; k < 3; k++) { lo[k] = m->lo[k]; hi[k] = m->hi[k]; }
}

uint32_t render_mesh_bone_count(const render_mesh *m) { return m ? m->nbones : 0; }

int render_mesh_set_bones(render_mesh *m, const float *mats, uint32_t count) {
    if (!m || !m->bmap || count > RENDER_MAX_BONES || (count && !mats)) return -1;
    if (count) memcpy(m->bmap, mats, (size_t)count * 16u * sizeof(float));
    return 0;
}

static VkSampler sampler_2d(render_engine *e, int linear, int cu, int cv) {
    const int k = (linear ? 1 : 0) | (cu ? 2 : 0) | (cv ? 4 : 0);
    if (!e->samplers2d[k]) {
        const VkSamplerAddressMode au = cu ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        const VkSamplerAddressMode av = cv ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        const VkFilter f = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        VkSamplerCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                   .magFilter = f, .minFilter = f,
                                   .addressModeU = au, .addressModeV = av, .addressModeW = au };
        if (p_vkCreateSampler(e->dev, &ci, NULL, &e->samplers2d[k]) != VK_SUCCESS) return e->sampler;
    }
    return e->samplers2d[k];
}

render_texture *render_texture_create_sampled(render_engine *e, const uint8_t *rgba, int w, int h,
                                              int linear, int clamp_u, int clamp_v,
                                              char *err, size_t errlen) {
    render_texture *t = render_texture_create(e, rgba, w, h, err, errlen);
    if (!t) return NULL;
    VkDescriptorImageInfo di = { .sampler = sampler_2d(e, linear, clamp_u, clamp_v), .imageView = t->view,
                                 .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet wr = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                .dstSet = t->set2d, .dstBinding = 0,
                                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                .descriptorCount = 1, .pImageInfo = &di };
    p_vkUpdateDescriptorSets(e->dev, 1, &wr, 0, NULL);
    return t;
}

int render_engine_p2d_ordered(const render_engine *e) { return e && e->p2d_ordered; }

void render_engine_size(const render_engine *e, int *w, int *h) {
    if (w) *w = e ? e->width : 0;
    if (h) *h = e ? e->height : 0;
}

render_texture *render_texture_create(render_engine *e, const uint8_t *rgba, int w, int h,
                                      char *err, size_t errlen) {
    if (!e || !rgba || w <= 0 || h <= 0) { fail(err, errlen, "render: textura invalida"); return NULL; }
    render_texture *t = (render_texture *)calloc(1, sizeof *t);
    if (!t) { fail(err, errlen, "sin memoria"); return NULL; }
    if (upload_tex(e, rgba, w, h, 0, t, err, errlen) != 0 ||
        bind_tex2d(e, t, err, errlen) != 0) {
        render_texture_destroy(e, t);
        return NULL;
    }
    return t;
}

void render_texture_destroy(render_engine *e, render_texture *t) {
    if (!t) return;
    if (e && e->dev) free_image(e, &t->img, &t->mem, &t->view);
    free(t);
}

int render_frame_scene_quads(render_engine *e, const render_instance *inst, uint32_t count,
                             const float view_proj[16], const float light_dir[3], float light_strength,
                             const render_quad *quads, uint32_t nquads, char *err, size_t errlen) {
    if (!e) return fail(err, errlen, "render: frame sin motor");
    if (count && (!inst || !view_proj || !light_dir)) return fail(err, errlen, "render: escena invalida");
    if (nquads > e->max_quads) return fail(err, errlen, "render: demasiados quads 2D (%u > %u)", nquads, e->max_quads);
    if (begin_once(e, err, errlen) != 0) return -1;
    VkClearValue clears[2];
    memset(clears, 0, sizeof clears);
    clears[0].color.float32[0] = 0.07f; clears[0].color.float32[1] = 0.09f;
    clears[0].color.float32[2] = 0.13f; clears[0].color.float32[3] = 1.0f;
    clears[1].depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                  .renderPass = e->rp, .framebuffer = e->fb,
                                  .renderArea = { { 0, 0 }, { (uint32_t)e->width, (uint32_t)e->height } },
                                  .clearValueCount = 2, .pClearValues = clears };
    p_vkCmdBeginRenderPass(e->cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp = { 0.0f, 0.0f, (float)e->width, (float)e->height, 0.0f, 1.0f };
    VkRect2D sc = { { 0, 0 }, { (uint32_t)e->width, (uint32_t)e->height } };
    p_vkCmdSetViewport(e->cmd, 0, 1, &vp);
    p_vkCmdSetScissor(e->cmd, 0, 1, &sc);
    VkPipeline cur_pipe = VK_NULL_HANDLE;
    for (uint32_t ii = 0; ii < count; ii++) {
        const render_mesh *m = inst[ii].mesh;
        if (!m) continue;
        float mvp[16];
        mat4_mul_f(mvp, view_proj, inst[ii].model);
        VkDeviceSize voff = 0;
        p_vkCmdBindVertexBuffers(e->cmd, 0, 1, &m->vbuf, &voff);
        p_vkCmdBindIndexBuffer(e->cmd, m->ibuf, 0, VK_INDEX_TYPE_UINT32);
        for (uint32_t i = 0; i < m->nsec; i++) {
            const render_section *sec = &m->sec[i];
            const render_material *mat = &m->mat[sec->mat];
            render_pc pc;
            memset(&pc, 0, sizeof pc);
            memcpy(pc.mvp, mvp, sizeof pc.mvp);
            pc.light[0] = light_dir[0]; pc.light[1] = light_dir[1]; pc.light[2] = light_dir[2];
            pc.light[3] = light_strength;
            memcpy(pc.base_color, mat->base_color, sizeof pc.base_color);
            pc.uv_xf[0] = mat->uv_scale[0]; pc.uv_xf[1] = mat->uv_scale[1];
            pc.uv_xf[2] = mat->uv_offset[0]; pc.uv_xf[3] = mat->uv_offset[1];
            pc.params[0] = mat->atest_ref / 255.0f;
            pc.params[1] = mat->atest ? 1.0f : 0.0f;
            const VkPipeline want = mat->pipe;
            if (want != cur_pipe) { p_vkCmdBindPipeline(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, want); cur_pipe = want; }
            p_vkCmdBindDescriptorSets(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->pl, 0, 1, &mat->set, 0, NULL);
            p_vkCmdPushConstants(e->cmd, e->pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                 0, sizeof pc, &pc);
            p_vkCmdDrawIndexed(e->cmd, sec->count, 1, sec->first, 0, 0);
            e->draws++;
        }
    }
    if (quads && nquads) {
        quad_vertex *qv = (quad_vertex *)e->qvmap;
        for (uint32_t i = 0; i < nquads; i++) {
            const render_quad *q = &quads[i];
            const float x0 = q->x, y0 = q->y, x1 = q->x + q->w, y1 = q->y + q->h;
            const float u0 = q->u0, v0 = q->v0, u1 = q->u1, v1 = q->v1;
            const float r = q->color[0], g = q->color[1], b = q->color[2], a = q->color[3];
            const quad_vertex v[6] = {
                { x0, y0, u0, v0, r, g, b, a }, { x1, y0, u1, v0, r, g, b, a },
                { x1, y1, u1, v1, r, g, b, a }, { x0, y0, u0, v0, r, g, b, a },
                { x1, y1, u1, v1, r, g, b, a }, { x0, y1, u0, v1, r, g, b, a } };
            memcpy(&qv[(size_t)i * 6u], v, sizeof v);
        }
        p_vkCmdBindPipeline(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->pipe2d);
        VkDeviceSize qoff = 0;
        p_vkCmdBindVertexBuffers(e->cmd, 0, 1, &e->qvbuf, &qoff);
        const float size[2] = { (float)e->width, (float)e->height };
        for (uint32_t i = 0; i < nquads; i++) {
            const render_quad *q = &quads[i];
            const VkDescriptorSet set = q->tex ? q->tex->set2d : e->white.set2d;
            p_vkCmdBindDescriptorSets(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->pl2d, 0, 1, &set, 0, NULL);
            p_vkCmdPushConstants(e->cmd, e->pl2d, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof size, size);
            p_vkCmdDraw(e->cmd, 6, 1, i * 6u, 0);
            e->draws++;
        }
    }
    p_vkCmdNextSubpass(e->cmd, VK_SUBPASS_CONTENTS_INLINE);
    p_vkCmdEndRenderPass(e->cmd);
    if (e->readback) {
        VkBufferImageCopy bc = { .bufferOffset = 0, .bufferRowLength = 0, .bufferImageHeight = 0,
                                 .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                                 .imageOffset = { 0, 0, 0 },
                                 .imageExtent = { (uint32_t)e->width, (uint32_t)e->height, 1 } };
        p_vkCmdCopyImageToBuffer(e->cmd, e->color_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 e->rb, 1, &bc);
    }
    if (submit_wait(e, err, errlen) != 0) return -1;
    if (e->readback) {
        rb_invalidate(e);
        const uint8_t *src = (const uint8_t *)e->rb_map;
        const size_t row = (size_t)e->width * 4u;
        for (int y = 0; y < e->height; y++)
            memcpy(e->pixels + (size_t)y * row, src + (size_t)(e->height - 1 - y) * row, row);
    }
    return 0;
}

static void draw_instances_range(render_engine *e, const render_instance *inst, uint32_t from,
                                 uint32_t to, const float view_proj[16], VkPipeline *cur_pipe) {
    for (uint32_t ii = from; ii < to; ii++) {
        const render_mesh *m = inst[ii].mesh;
        if (!m) continue;
        float mvp[16];
        mat4_mul_f(mvp, view_proj, inst[ii].model);
        VkDeviceSize voff = 0;
        p_vkCmdBindVertexBuffers(e->cmd, 0, 1, &m->vbuf, &voff);
        p_vkCmdBindIndexBuffer(e->cmd, m->ibuf, 0, VK_INDEX_TYPE_UINT32);
        for (uint32_t i = 0; i < m->nsec; i++) {
            const render_section *sec = &m->sec[i];
            const render_material *mat = &m->mat[sec->mat];
            render_pc pc;
            memset(&pc, 0, sizeof pc);
            memcpy(pc.mvp, mvp, sizeof pc.mvp);
            pc.light[1] = -1.0f; pc.light[2] = 0.2f;
            memcpy(pc.base_color, mat->base_color, sizeof pc.base_color);
            pc.uv_xf[0] = mat->uv_scale[0]; pc.uv_xf[1] = mat->uv_scale[1];
            pc.uv_xf[2] = mat->uv_offset[0]; pc.uv_xf[3] = mat->uv_offset[1];
            pc.params[0] = mat->atest_ref / 255.0f;
            pc.params[1] = mat->atest ? 1.0f : 0.0f;
            const VkPipeline want = mat->pipe;
            if (want != *cur_pipe) { p_vkCmdBindPipeline(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, want); *cur_pipe = want; }
            p_vkCmdBindDescriptorSets(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->pl, 0, 1, &mat->set, 0, NULL);
            p_vkCmdPushConstants(e->cmd, e->pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                 0, sizeof pc, &pc);
            p_vkCmdDrawIndexed(e->cmd, sec->count, 1, sec->first, 0, 0);
            e->draws++;
        }
    }
}

static void draw_overlay_batches(render_engine *e, const render_overlay_batch *batches,
                                 uint32_t nbatches, const uint32_t *offs, const float view_proj[16],
                                 VkPipeline *ovp) {
    if (!nbatches) return;
    *ovp = VK_NULL_HANDLE;           /* entre llamadas se enlazan otras tuberias (jugadores) */
    VkDeviceSize voff0 = 0;
    p_vkCmdBindVertexBuffers(e->cmd, 0, 1, &e->ovbuf, &voff0);
    for (uint32_t i = 0; i < nbatches; i++) {
        const render_overlay_batch *b = &batches[i];
        if (b->count < 3) continue;
        const VkPipeline want = b->depth_test ? e->pipe_ov : e->pipe_ov_nz;
        if (want != *ovp) { p_vkCmdBindPipeline(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, want); *ovp = want; }
        const VkDescriptorSet set = b->tex ? b->tex->set2d : e->white.set2d;
        p_vkCmdBindDescriptorSets(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->pl_ov, 0, 1, &set, 0, NULL);
        p_vkCmdPushConstants(e->cmd, e->pl_ov, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, view_proj);
        const float fog[4] = { b->fog_rgb[0], b->fog_rgb[1], b->fog_rgb[2], b->fog ? 1.0f : 0.0f };
        p_vkCmdPushConstants(e->cmd, e->pl_ov, VK_SHADER_STAGE_VERTEX_BIT, 64, 16, fog);
        VkRect2D sc = { { 0, 0 }, { (uint32_t)e->width, (uint32_t)e->height } };
        if (b->scissor) { sc.offset.x = b->sc_x; sc.offset.y = b->sc_y;
                          sc.extent.width = (uint32_t)b->sc_w; sc.extent.height = (uint32_t)b->sc_h; }
        p_vkCmdSetScissor(e->cmd, 0, 1, &sc);
        p_vkCmdDraw(e->cmd, b->count, 1, offs[i], 0);
        e->draws++;
    }
}

int render_frame_scene_overlay_split(render_engine *e, const render_instance *inst, uint32_t count,
                                     uint32_t split, const float view_proj[16],
                                     const render_overlay_batch *mid_batches, uint32_t nmid,
                                     const render_overlay_batch *batches, uint32_t nbatches,
                                     char *err, size_t errlen) {
    if (!e) return fail(err, errlen, "render: frame sin motor");
    if (count && (!inst || !view_proj)) return fail(err, errlen, "render: escena invalida");
    if (!view_proj) return fail(err, errlen, "render: overlay sin proyeccion");
    if (split > count) return fail(err, errlen, "render: split de escena invalido");
    if ((nmid && !mid_batches) || (nbatches && !batches)) return fail(err, errlen, "render: overlay invalido");
    if (nmid > 256) return fail(err, errlen, "render: demasiados lotes de sombra (%u)", nmid);
    if (nbatches > 256) return fail(err, errlen, "render: demasiados lotes de overlay (%u)", nbatches);
    uint32_t offm[256], offb[256];
    uint32_t total_mid = 0, total_all = 0;
    for (uint32_t i = 0; i < nmid; i++) {
        const render_overlay_batch *b = &mid_batches[i];
        if (b->count % 3u || (b->count && !b->verts)) return fail(err, errlen, "render: sombra invalida");
        offm[i] = total_mid;
        if (b->count > e->ovcap - total_mid) return fail(err, errlen, "render: demasiados vertices de sombra");
        total_mid += b->count;
    }
    total_all = total_mid;
    for (uint32_t i = 0; i < nbatches; i++) {
        const render_overlay_batch *b = &batches[i];
        if (b->count % 3u || (b->count && !b->verts)) return fail(err, errlen, "render: overlay invalido");
        offb[i] = total_all;
        if (b->count > e->ovcap - total_all) return fail(err, errlen, "render: demasiados vertices de overlay");
        total_all += b->count;
    }
    if (total_all) {
        render_overlay_vertex *dst = (render_overlay_vertex *)e->ovmap;
        for (uint32_t i = 0; i < nmid; i++)
            if (mid_batches[i].count) memcpy(dst + offm[i], mid_batches[i].verts, (size_t)mid_batches[i].count * sizeof *dst);
        for (uint32_t i = 0; i < nbatches; i++)
            if (batches[i].count) memcpy(dst + offb[i], batches[i].verts, (size_t)batches[i].count * sizeof *dst);
    }
    static int rtim = -1;
    static double rt[3];
    static unsigned rtn;
    struct timespec rts[5];
    if (rtim < 0) rtim = getenv("PES6_RENDER_TIMING") != NULL;
    if (rtim) clock_gettime(CLOCK_MONOTONIC, &rts[0]);
    if (begin_once(e, err, errlen) != 0) return -1;
    VkClearValue clears[2];
    memset(clears, 0, sizeof clears);
    clears[0].color.float32[0] = 0.07f; clears[0].color.float32[1] = 0.09f;
    clears[0].color.float32[2] = 0.13f; clears[0].color.float32[3] = 1.0f;
    clears[1].depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                  .renderPass = e->rp, .framebuffer = e->fb,
                                  .renderArea = { { 0, 0 }, { (uint32_t)e->width, (uint32_t)e->height } },
                                  .clearValueCount = 2, .pClearValues = clears };
    const int slot = e->p2d_target;
    if (slot >= 0 && !e->p2d_slot_view[slot]) {
        if (make_image(e, e->width, e->height, VK_FORMAT_R8G8B8A8_UNORM,
                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &e->p2d_slot_img[slot], &e->p2d_slot_mem[slot],
                       &e->p2d_slot_view[slot], err, errlen) != 0) return -1;
    }
    if (slot >= 0) {
        if (e->p2d_valid[slot]) {
            p2d_copy(e, e->p2d_slot_img[slot], e->color_img, 1);
            rbi.renderPass = e->rp_keep;
        } else {                                /* VRAM sin escribir: negro */
            memset(&clears[0], 0, sizeof clears[0]);
        }
    }
    p_vkCmdBeginRenderPass(e->cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp = { 0.0f, 0.0f, (float)e->width, (float)e->height, 0.0f, 1.0f };
    VkRect2D sc = { { 0, 0 }, { (uint32_t)e->width, (uint32_t)e->height } };
    p_vkCmdSetViewport(e->cmd, 0, 1, &vp);
    p_vkCmdSetScissor(e->cmd, 0, 1, &sc);
    VkPipeline cur_pipe = VK_NULL_HANDLE, ovp = VK_NULL_HANDLE;
    draw_instances_range(e, inst, 0, split, view_proj, &cur_pipe);
    draw_overlay_batches(e, mid_batches, nmid, offm, view_proj, &ovp);
    draw_instances_range(e, inst, split, count, view_proj, &cur_pipe);
    draw_overlay_batches(e, batches, nbatches, offb, view_proj, &ovp);
    p_vkCmdNextSubpass(e->cmd, VK_SUBPASS_CONTENTS_INLINE);
    p2d_draw(e);
    p_vkCmdEndRenderPass(e->cmd);
    if (slot >= 0) {
        p2d_copy(e, e->color_img, e->p2d_slot_img[slot], e->p2d_valid[slot]);
        e->p2d_valid[slot] = 1;
    }
    if (rtim) clock_gettime(CLOCK_MONOTONIC, &rts[1]);
    if (e->readback) {
        VkBufferImageCopy bc = { .bufferOffset = 0, .bufferRowLength = 0, .bufferImageHeight = 0,
                                 .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                                 .imageOffset = { 0, 0, 0 },
                                 .imageExtent = { (uint32_t)e->width, (uint32_t)e->height, 1 } };
        p_vkCmdCopyImageToBuffer(e->cmd, e->color_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 e->rb, 1, &bc);
    }
    if (rtim) clock_gettime(CLOCK_MONOTONIC, &rts[2]);
    if (submit_wait(e, err, errlen) != 0) return -1;
    if (rtim) clock_gettime(CLOCK_MONOTONIC, &rts[3]);
    if (e->readback) {
        rb_invalidate(e);
        const uint8_t *src = (const uint8_t *)e->rb_map;
        const size_t row = (size_t)e->width * 4u;
        for (int y = 0; y < e->height; y++)
            memcpy(e->pixels + (size_t)y * row, src + (size_t)(e->height - 1 - y) * row, row);
    }
    if (rtim) {
        clock_gettime(CLOCK_MONOTONIC, &rts[4]);
        const double a = (double)(rts[1].tv_sec - rts[0].tv_sec) * 1000.0 + (double)(rts[1].tv_nsec - rts[0].tv_nsec) / 1e6;
        const double b = (double)(rts[2].tv_sec - rts[1].tv_sec) * 1000.0 + (double)(rts[2].tv_nsec - rts[1].tv_nsec) / 1e6;
        const double c = (double)(rts[3].tv_sec - rts[2].tv_sec) * 1000.0 + (double)(rts[3].tv_nsec - rts[2].tv_nsec) / 1e6;
        const double d = (double)(rts[4].tv_sec - rts[3].tv_sec) * 1000.0 + (double)(rts[4].tv_nsec - rts[3].tv_nsec) / 1e6;
        rt[0] += a; rt[1] += c; rt[2] += d;
        (void)b;
        if (++rtn % 120u == 0) {
            fprintf(stderr, "[render-time] %u: encode %.2f submit_wait %.2f readback %.2f ms (%.2f draws)\n",
                    rtn, rt[0] / 120.0, rt[1] / 120.0, rt[2] / 120.0, (double)(e->draws) / 120.0);
            memset(rt, 0, sizeof rt);
        }
    }
    return 0;
}

int render_frame_scene_overlay(render_engine *e, const render_instance *inst, uint32_t count,
                               const float view_proj[16], const render_overlay_batch *batches,
                               uint32_t nbatches, char *err, size_t errlen) {
    return render_frame_scene_overlay_split(e, inst, count, count, view_proj, NULL, 0,
                                            batches, nbatches, err, errlen);
}

int render_frame_scene(render_engine *e, const render_instance *inst, uint32_t count,
                       const float view_proj[16], const float light_dir[3], float light_strength,
                       char *err, size_t errlen) {
    return render_frame_scene_quads(e, inst, count, view_proj, light_dir, light_strength,
                                    NULL, 0, err, errlen);
}

int render_frame_2d(render_engine *e, const render_quad *quads, uint32_t nquads,
                    char *err, size_t errlen) {
    const float light_dir[3] = { 0.0f, 1.0f, 0.0f };
    return render_frame_scene_quads(e, NULL, 0, NULL, light_dir, 0.0f, quads, nquads, err, errlen);
}

int render_frame(render_engine *e, const render_mesh *m, const float mvp[16],
                 const float light_dir[3], float light_strength, char *err, size_t errlen) {
    if (!e || !m) return fail(err, errlen, "render: frame sin motor/malla");
    render_instance inst;
    memset(&inst, 0, sizeof inst);
    inst.mesh = m;
    inst.model[0] = inst.model[5] = inst.model[10] = inst.model[15] = 1.0f;
    return render_frame_scene(e, &inst, 1, mvp, light_dir, light_strength, err, errlen);
}

int render_engine_present(render_engine *e, char *err, size_t errlen) {
    if (!e || !e->sc) return fail(err, errlen, "render: present sin swapchain");
    uint32_t idx = 0;
    VkResult r = p_vkAcquireNextImageKHR(e->dev, e->sc, UINT64_MAX, e->acquire_sem, VK_NULL_HANDLE, &idx);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return fail(err, errlen, "vkAcquireNextImageKHR (%d)", (int)r);
    if (idx >= e->sc_n) return fail(err, errlen, "render: imagen de swapchain fuera de rango");
    if (begin_once(e, err, errlen) != 0) return -1;
    img_barrier(e->cmd, e->sc_img[idx], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageBlit blit = { 0 };
    blit.srcSubresource = (VkImageSubresourceLayers){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.dstSubresource = (VkImageSubresourceLayers){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.srcOffsets[1] = (VkOffset3D){ e->width, e->height, 1 };
    blit.dstOffsets[1] = (VkOffset3D){ (int32_t)e->sc_ext.width, (int32_t)e->sc_ext.height, 1 };
    p_vkCmdBlitImage(e->cmd, e->color_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     e->sc_img[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    img_barrier(e->cmd, e->sc_img[idx], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_ACCESS_TRANSFER_WRITE_BIT, 0,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    r = p_vkEndCommandBuffer(e->cmd);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkEndCommandBuffer (%d)", (int)r);
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                        .waitSemaphoreCount = 1, .pWaitSemaphores = &e->acquire_sem,
                        .pWaitDstStageMask = &wait_stage,
                        .commandBufferCount = 1, .pCommandBuffers = &e->cmd,
                        .signalSemaphoreCount = 1, .pSignalSemaphores = &e->sc_sem[idx] };
    r = p_vkQueueSubmit(e->queue, 1, &si, VK_NULL_HANDLE);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkQueueSubmit present (%d)", (int)r);
    r = p_vkQueueWaitIdle(e->queue);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkQueueWaitIdle present (%d)", (int)r);
    VkPresentInfoKHR pi = { .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                            .waitSemaphoreCount = 1, .pWaitSemaphores = &e->sc_sem[idx],
                            .swapchainCount = 1, .pSwapchains = &e->sc, .pImageIndices = &idx };
    r = p_vkQueuePresentKHR(e->queue, &pi);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
        return fail(err, errlen, "vkQueuePresentKHR (%d)", (int)r);
    return 0;
}

void render_engine_set_readback(render_engine *e, int on) { if (e) e->readback = on != 0; }

const uint8_t *render_engine_pixels(const render_engine *e, int *w, int *h) {
    if (w) *w = e ? e->width : 0;
    if (h) *h = e ? e->height : 0;
    return e ? e->pixels : NULL;
}

int render_engine_save_ppm(const render_engine *e, const char *path, char *err, size_t errlen) {
    if (!e || !path) return fail(err, errlen, "render: argumentos invalidos");
    FILE *f = fopen(path, "wb");
    if (!f) return fail(err, errlen, "no puedo escribir %s", path);
    fprintf(f, "P6\n%d %d\n255\n", e->width, e->height);
    const size_t n = (size_t)e->width * (size_t)e->height;
    for (size_t i = 0; i < n; i++) fwrite(e->pixels + i * 4u, 1, 3, f);
    if (fclose(f) != 0) return fail(err, errlen, "error cerrando %s", path);
    return 0;
}

uint64_t render_engine_draw_calls(const render_engine *e) { return e ? e->draws : 0; }
