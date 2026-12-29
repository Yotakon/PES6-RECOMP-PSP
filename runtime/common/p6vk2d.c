/* P6VK 2D: the game's through-mode primitives (menus, HUD, text, fades, 2D clears) drawn by P6VK
 * instead of the GE rasterizer. Its own vertex and texel decoding, shaders, pipelines and buffers.
 *
 * Included by ge_vk.c: the render targets, the render pass and the frame's command order belong to
 * the host, so 2D and 3D compose in the order the game issued them (a 2D draw is one entry of the
 * host's command list). The mods' texture replacements and swaps come through texture_setup (ge.c).
 * PES6_P6VK=0 turns it off (everything back through the GE); PES6_P6VK=exact keeps every primitive
 * on the exact shader instead of the native path (p6vk2d_fast.c). */

#include <stddef.h>

#define P2D_MAX_DRAWS   8192
#define P2D_VB_BYTES    ((VkDeviceSize)4 << 20)     /* per frame slot */
#define P2D_UP_BYTES    ((VkDeviceSize)8 << 20)     /* per frame slot */
#define P2D_MAX_UP      512
#define P2D_MAX_TEX     1024
#define P2D_MAX_PIPES   32
#define P2D_WRITTEN     64          /* rectangles tracked between two barriers */

typedef struct { float x, y, z, u, v; uint32_t col; } p2d_vert;
/* One primitive as the shaders take it (p2d.vert), all integers: positions in 1/16 pixel, and for
 * every interpolated value a plane {dx, dy, value at the anchor} as the GE computes it. */
#define P2D_ATTRS 9
typedef struct {
    int32_t v01[4];                             /* x0 y0 x1 y1 (sprite: its two corners) */
    int32_t v2a[4];                             /* x2 y2, anchor x y */
    int32_t u[4];                               /* plane of u, flags */
    int32_t v[4];                               /* plane of v, flat colour */
    int32_t r[4], g[4], b[4], a[4];             /* colour planes; r.w: depth dx, g.w: depth dy, b.w: depth */
    int32_t ex[4];                              /* level of detail (float bits), exponents of u and v */
} p2d_inst;
typedef struct { float screen[4]; uint32_t tex[4], atest[4], dither[4], blend[4], mip[4]; float extra[4]; } p2d_pc;
typedef struct { uint8_t ztest, zfunc, zwrite, unused; } p2d_key;

typedef struct { float screen[4]; uint32_t tex[4], atest[4], dither[4]; } p2df_pc;
typedef struct { uint8_t ztest, zfunc, zwrite, blend, src, dst, op, mask; } p2df_key;

typedef struct {
    p2d_key key;
    int tex;                                    /* 0: none (the white texel), else entry + 1 */
    int sx0, sy0, sx1, sy1, wide;
    int reads;                                  /* the shader's result depends on the destination */
    p2d_pc pc;
    int full_clear; float clear_rgba[4], clear_z;
    uint32_t first, count;                      /* in the frame slot's vertex buffer */
    int slot;
    int fast;                                   /* the native path: `first` is a byte offset */
    p2df_key fkey; p2df_pc fpc; float blendc[4]; int smp;
    uint32_t ioff, uoff;                        /* 3D (fast 2): its indices and uniform block */
} p2d_draw;

typedef struct {
    uint64_t data_hash, clut_hash, repl_hash, mip_hash;
    int nmip;
    const uint32_t *repl, *hd;
    int w, h, bufw, fmt, swz, clut_fmt, clut_shift, clut_mask, clut_start;
    int chain;                                  /* 3D: real mip levels, not the exact shader's atlas */
} p2d_texkey;

typedef struct {
    int valid;
    p2d_texkey key;
    VkImage img; VkDeviceMemory mem; VkImageView view;
    VkDescriptorSet set;
    uint64_t used;                              /* G.tick of the last draw */
} p2d_tex;

static struct {
    int on, checked;
    VkDescriptorSetLayout dsl, dsl_dst;
    struct { VkImageView view; VkDescriptorSet set; } dst[GL_MAX_TARGETS];
    VkPipelineLayout pl;
    VkDescriptorPool pool;
    VkShaderModule vs, fs;
    struct { p2d_key key; VkPipeline pipe; } pipes[P2D_MAX_PIPES];
    int npipes;
    struct { VkBuffer vb, up; VkDeviceMemory vmem, umem; void *vmap, *umap; VkDeviceSize vused, uused; } fr[VK_NFRAMES];
    p2d_draw *draws;
    uint32_t ndraws;
    struct { int tex, w, h, levels; VkDeviceSize off; } up[P2D_MAX_UP];
    int nup;
    p2d_tex tex[P2D_MAX_TEX];
    VkImage white; VkDeviceMemory white_mem; VkImageView white_view; VkDescriptorSet white_set;
    int white_ready;
    uint64_t prims, verts, uploads;
    uint32_t warned;
} P2;

static int p2d_on(void) { return P2.on && G.on && !g_med_old; }

static void p2d_warn(uint32_t bit, const char *what, uint32_t value) {
    if (P2.warned & bit) return;
    P2.warned |= bit;
    fprintf(stderr, "p6vk2d: unsupported state: %s (0x%X)\n", what, value);
}

/* The input attachment set of a render target's colour image. */
static VkDescriptorSet p2d_dst_set(int target) {
    const VkImageView view = G.target[target].cview;
    if (P2.dst[target].view == view) return P2.dst[target].set;
    if (P2.dst[target].set) { vkQueueWaitIdle(G.queue); vkFreeDescriptorSets(G.dev, P2.pool, 1, &P2.dst[target].set); P2.dst[target].set = VK_NULL_HANDLE; }
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool = P2.pool; ai.descriptorSetCount = 1; ai.pSetLayouts = &P2.dsl_dst;
    if (vkAllocateDescriptorSets(G.dev, &ai, &P2.dst[target].set) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkDescriptorImageInfo di = { VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstSet = P2.dst[target].set; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT; w.pImageInfo = &di;
    vkUpdateDescriptorSets(G.dev, 1, &w, 0, NULL);
    P2.dst[target].view = view;
    return P2.dst[target].set;
}

static VkDescriptorSet p2d_new_set(VkImageView view) {
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool = P2.pool; ai.descriptorSetCount = 1; ai.pSetLayouts = &P2.dsl;
    VkDescriptorSet s = VK_NULL_HANDLE;
    if (vkAllocateDescriptorSets(G.dev, &ai, &s) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkDescriptorImageInfo di = { VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstSet = s; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; w.pImageInfo = &di;
    vkUpdateDescriptorSets(G.dev, 1, &w, 0, NULL);
    return s;
}

#include "p6vk2d_fast.c"
static void p2d_drain(void);
static int p2d_texture(const texture *t, const draw_ctx *mc, int chain);
static void p2d_append(const p2d_draw *nd, int fbo);
#include "p6vk3d.c"

static int p2d_init(void) {
    const char *e = getenv("PES6_P6VK");
    if (e && *e == '0') { fprintf(stderr, "p6vk2d: off (PES6_P6VK=0)\n"); return 0; }
    VkDescriptorSetLayoutBinding b = { 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = 1; li.pBindings = &b;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &li, NULL, &P2.dsl));
    b.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &li, NULL, &P2.dsl_dst));
    const VkDescriptorSetLayout sets[2] = { P2.dsl, P2.dsl_dst };
    VkPushConstantRange pr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p2d_pc) };
    VkPipelineLayoutCreateInfo pl = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pl.setLayoutCount = 2; pl.pSetLayouts = sets; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pr;
    VKOK(vkCreatePipelineLayout(G.dev, &pl, NULL, &P2.pl));
    const VkDescriptorPoolSize ps[4] = { { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, P2D_MAX_TEX + 1 },
                                         { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, GL_MAX_TARGETS },
                                         { VK_DESCRIPTOR_TYPE_SAMPLER, 4 + 16 },
                                         { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, VK_NFRAMES } };
    VkDescriptorPoolCreateInfo pi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pi.maxSets = P2D_MAX_TEX + 1 + GL_MAX_TARGETS + 4 + 16 + VK_NFRAMES; pi.poolSizeCount = 4; pi.pPoolSizes = ps;
    VKOK(vkCreateDescriptorPool(G.dev, &pi, NULL, &P2.pool));
    VkShaderModuleCreateInfo mi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    mi.codeSize = sizeof p2d_vert_spv; mi.pCode = p2d_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &P2.vs));
    mi.codeSize = sizeof p2d_frag_spv; mi.pCode = p2d_frag_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &P2.fs));
    for (int i = 0; i < VK_NFRAMES; i++) {
        if (vk_make_buffer(P2D_VB_BYTES, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &P2.fr[i].vb, &P2.fr[i].vmem, &P2.fr[i].vmap) != 0) return -1;
        if (vk_make_buffer(P2D_UP_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &P2.fr[i].up, &P2.fr[i].umem, &P2.fr[i].umap) != 0) return -1;
    }
    P2.draws = (p2d_draw *)malloc(sizeof *P2.draws * P2D_MAX_DRAWS);
    if (!P2.draws) return -1;
    if (vk_make_image(1, 1, COLOR_FMT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT, &P2.white, &P2.white_mem, &P2.white_view) != 0) return -1;
    P2.white_set = p2d_new_set(P2.white_view);
    if (!P2.white_set) return -1;
    if (p2df_init() != 0 || p3d_init() != 0) return -1;
    P2.on = 1;
    fprintf(stderr, "p6vk2d: on (2D through-mode primitives)\n");
    return 0;
}

/* The frame slot is free again (its fence signalled). */
static void p2d_frame_begin(int slot) {
    if (!P2.on) return;
    P2.fr[slot].vused = P2.fr[slot].uused = 0;
    p3d_reset(slot);
    med_frame(P2.on);
}

/* ---- textures --------------------------------------------------------------------------------- */

/* Every byte counts, as before; four chains run side by side so the CPU does not wait on each multiply. */
static uint64_t p2d_hash(const void *p, size_t n, uint64_t h) {
    const uint8_t *b = (const uint8_t *)p;
    const uint64_t K = 1099511628211ull;
    size_t i = 0;
    if (n >= 32) {
        uint64_t a = h, c = h ^ 0x9E3779B97F4A7C15ull, d = h ^ 0xC2B2AE3D27D4EB4Full, e = h ^ 0x165667B19E3779F9ull;
        for (; i + 32 <= n; i += 32) {
            uint64_t w[4]; memcpy(w, b + i, 32);
            a = (a ^ w[0]) * K; c = (c ^ w[1]) * K; d = (d ^ w[2]) * K; e = (e ^ w[3]) * K;
        }
        h = (((((a * K) ^ c) * K) ^ d) * K) ^ e;
    }
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); h = (h ^ w) * K; }
    for (; i < n; i++) h = (h ^ b[i]) * K;
    return h;
}

static uint32_t p2d_expand(int fmt, uint32_t v) {            /* 565, 5551, 4444 -> 0xAABBGGRR */
    uint32_t r, g, b, a = 255;
    if (fmt == 0) {
        r = v & 31; g = (v >> 5) & 63; b = (v >> 11) & 31;
        r = r << 3 | r >> 2; g = g << 2 | g >> 4; b = b << 3 | b >> 2;
    } else if (fmt == 1) {
        r = v & 31; g = (v >> 5) & 31; b = (v >> 10) & 31; a = (v & 0x8000) ? 255 : 0;
        r = r << 3 | r >> 2; g = g << 3 | g >> 2; b = b << 3 | b >> 2;
    } else {
        r = (v & 15) * 17; g = ((v >> 4) & 15) * 17; b = ((v >> 8) & 15) * 17; a = ((v >> 12) & 15) * 17;
    }
    return r | g << 8 | b << 16 | a << 24;
}

/* Texels of a guest texture to RGBA8. A swizzled one is 16-byte x 8-row blocks in raster order. */
static void p2d_decode(const texture *t, uint32_t *out) {
    static const int BITS[8] = { 16, 16, 16, 32, 4, 8, 16, 32 };
    /* The GE takes the buffer width in whole 16-byte units (PPSSPP's GetTextureBufw). */
    const int unit = 128 / BITS[t->fmt];
    const int bufw = (t->bufw & 0x7FF & ~(unit - 1)) ? (t->bufw & 0x7FF & ~(unit - 1)) : unit;
    uint32_t pal[512];
    if (t->fmt >= 4) {
        const int n = t->clut_fmt == 3 ? 256 : 512;
        for (int i = 0; i < n; i++) {
            if (t->clut_fmt == 3) memcpy(&pal[i], S.clut + i * 4, 4);
            else { uint16_t v; memcpy(&v, S.clut + i * 2, 2); pal[i] = p2d_expand(t->clut_fmt, v); }
        }
    }
    const uint32_t pal_wrap = t->clut_fmt == 3 ? 255u : 511u;
#define P2D_PAL(i) pal[((((uint32_t)(i) >> t->clut_shift) & (uint32_t)t->clut_mask) | (uint32_t)t->clut_start) & pal_wrap]
    const int rowbytes = bufw * BITS[t->fmt] / 8;
    const int linebytes = (t->w * BITS[t->fmt] + 7) / 8;
    uint8_t line[4096 + 16];
    for (int y = 0; y < t->h; y++) {
        const uint8_t *src;
        if (!t->swizzled) src = t->data + (size_t)y * (size_t)rowbytes;
        else {
            const size_t row = (size_t)(y >> 3) * (size_t)(rowbytes >> 4) * 128 + (size_t)((y & 7) << 4);
            for (int bx = 0; bx < linebytes; bx += 16) memcpy(line + bx, t->data + row + (size_t)(bx >> 4) * 128, 16);
            src = line;
        }
        uint32_t *o = out + (size_t)y * (size_t)t->w;
        switch (t->fmt) {
        case 0: case 1: case 2:
            for (int x = 0; x < t->w; x++) { uint16_t v; memcpy(&v, src + x * 2, 2); o[x] = p2d_expand(t->fmt, v); }
            break;
        case 3: memcpy(o, src, (size_t)t->w * 4); break;
        case 4: for (int x = 0; x < t->w; x++) o[x] = P2D_PAL((src[x >> 1] >> ((x & 1) * 4)) & 15); break;
        case 5: for (int x = 0; x < t->w; x++) o[x] = P2D_PAL(src[x]); break;
        case 6: for (int x = 0; x < t->w; x++) { uint16_t v; memcpy(&v, src + x * 2, 2); o[x] = P2D_PAL(v); } break;
        default: for (int x = 0; x < t->w; x++) { uint32_t v; memcpy(&v, src + x * 4, 4); o[x] = P2D_PAL(v); } break;
        }
    }
#undef P2D_PAL
}

static void p2d_drop_tex(p2d_tex *e) {
    if (e->set) vkFreeDescriptorSets(G.dev, P2.pool, 1, &e->set);
    if (e->view) vkDestroyImageView(G.dev, e->view, NULL);
    if (e->img) vkDestroyImage(G.dev, e->img, NULL);
    if (e->mem) vkFreeMemory(G.dev, e->mem, NULL);
    memset(e, 0, sizeof *e);
}

/* Send what is queued and wait: staging, vertices and textures are free afterwards. */
static void p2d_drain(void) {
    gl_flush();
    vkQueueWaitIdle(G.queue);
    P2.fr[G.fidx].vused = P2.fr[G.fidx].uused = 0;
    p3d_reset(G.fidx);
}

/* The bound texture as entry + 1 (0: untextured). Entries are keyed by the whole content and never
 * rewritten, so a queued draw keeps what it was issued with. */
static int p2d_texture(const texture *t, const draw_ctx *mc, int chain) {
    static const int BITS[8] = { 16, 16, 16, 32, 4, 8, 16, 32 };
    static struct { p2d_texkey reg; uint32_t epoch, addr; int entry; } memo[256];
    if (t->w > 1024 || t->h > 1024 || t->fmt > 7) return 0;
    p2d_texkey k;
    memset(&k, 0, sizeof k);
    k.w = t->w; k.h = t->h; k.bufw = t->bufw; k.fmt = t->fmt; k.swz = t->swizzled;
    k.repl = t->repl; k.hd = t->hd;
    if (t->fmt >= 4) { k.clut_fmt = t->clut_fmt; k.clut_shift = t->clut_shift; k.clut_mask = t->clut_mask; k.clut_start = t->clut_start; }
    /* Hashed once per epoch (ge.c: a new list or a block transfer is when texels may have changed). */
    if (t->fmt >= 4 && !t->repl) k.clut_hash = clut_content_hash();
    const uint32_t m = ((t->addr >> 4) ^ (t->addr >> 12) ^ (uint32_t)(k.clut_hash >> 32)) & 255;
    k.nmip = mc->nmip;
    k.chain = chain;
    if (!t->repl && memo[m].entry && memo[m].addr == t->addr && memo[m].epoch == g_tex_epoch &&
        memo[m].reg.nmip == mc->nmip && memo[m].reg.chain == chain && !memcmp(&memo[m].reg, &k, sizeof k) && P2.tex[memo[m].entry - 1].valid) {
        P2.tex[memo[m].entry - 1].used = G.tick;
        return memo[m].entry;
    }
    const p2d_texkey reg = k;
    const int nmip = mc->nmip;
    const int uw = t->hd ? t->hd_w : t->w, uh = t->hd ? t->hd_h : t->h;
    if (uw > 2048 || uh > 2048) return 0;
    if (t->repl) k.repl_hash = p2d_hash(t->hd ? t->hd : t->repl, (size_t)uw * (size_t)uh * 4, 1469598103934665603ull);
    else {
        const int unit = 128 / BITS[t->fmt];
        const int bw = (t->bufw & 0x7FF & ~(unit - 1)) ? (t->bufw & 0x7FF & ~(unit - 1)) : unit;
        size_t rowbytes = (size_t)bw * (size_t)BITS[t->fmt] / 8, bytes;
        if (t->swizzled) bytes = rowbytes * (size_t)((t->h + 7) & ~7);
        else bytes = rowbytes * (size_t)(t->h - 1) + ((size_t)t->w * (size_t)BITS[t->fmt] + 7) / 8;
        /* Texels and palette hashed apart: the game changes palette thousands of times a second and
         * the texels stay. Texels once per epoch (VRAM always), palette once per generation. */
        static struct { uint32_t addr, epoch; const void *data; size_t bytes; int nmip; uint64_t data_hash, mip_hash; } th[1024];
        const uint32_t q = ((t->addr >> 4) ^ (t->addr >> 14)) & 1023;
        const uint32_t va = t->addr & 0x0FFFFFFFu;
        const int vram = va >= 0x04000000u && va < 0x04800000u;
        if (!vram && th[q].data == t->data && th[q].addr == t->addr && th[q].epoch == g_tex_epoch &&
            th[q].bytes == bytes && th[q].nmip == nmip) {
            k.data_hash = th[q].data_hash; k.mip_hash = th[q].mip_hash;
        } else {
            k.data_hash = p2d_hash(t->data, bytes, 1469598103934665603ull);
            for (int i = 0; i < nmip; i++) {
                const int mw = (mc->mip[i].bufw & 0x7FF & ~(128 / BITS[t->fmt] - 1)) ? (mc->mip[i].bufw & 0x7FF & ~(128 / BITS[t->fmt] - 1)) : 128 / BITS[t->fmt];
                const size_t lb = (size_t)mw * (size_t)mc->mip[i].h * (size_t)BITS[t->fmt] / 8;
                k.mip_hash = p2d_hash(mc->mip[i].data, lb, k.mip_hash * 31 + (uint64_t)(mc->mip[i].w * 4096 + mc->mip[i].h));
            }
            th[q].data = t->data; th[q].addr = t->addr; th[q].epoch = g_tex_epoch; th[q].bytes = bytes;
            th[q].nmip = nmip; th[q].data_hash = k.data_hash; th[q].mip_hash = k.mip_hash;
        }
    }
    const uint32_t h = (uint32_t)((k.data_hash ^ k.clut_hash * 31 ^ k.repl_hash * 131 ^ k.mip_hash * 17) >> 7) + (uint32_t)(k.w * 7 + k.h * 13 + k.fmt);
    int free_i = -1, old_i = -1;
    for (int p = 0; p < 16; p++) {
        const int i = (int)((h + (uint32_t)p) % P2D_MAX_TEX);
        p2d_tex *e = &P2.tex[i];
        if (e->valid && !memcmp(&e->key, &k, sizeof k)) {
            e->used = G.tick;
            memo[m].reg = reg; memo[m].epoch = g_tex_epoch; memo[m].addr = t->addr; memo[m].entry = i + 1;
            return i + 1;
        }
        if (!e->valid) { if (free_i < 0) free_i = i; }
        else if (old_i < 0 || e->used < P2.tex[old_i].used) old_i = i;
    }
    int slot = free_i;
    if (slot < 0) {
        slot = old_i;
        if (P2.tex[slot].used + VK_NFRAMES + 1 >= G.tick) p2d_drain();     /* may still be in flight */
        p2d_drop_tex(&P2.tex[slot]);
    }
    /* 3D: real levels. The game's own while each is half the one above; a replacement makes its own
     * chain, as the GE's path does (ge_vk.c, gl_texture). */
    int levels = 1;
    pes6_mips mm = { 0 };
    uint32_t *own = NULL;
    if (chain && nmip > 0) {
        if (t->repl) {
            int want = 1;
            while (want < 16 && ((uw >> want) > 0 || (uh >> want) > 0)) want++;
            own = pes6_ge_mip_chain(t->hd ? t->hd : t->repl, uw, uh, want, &mm);
            if (own) levels = mm.n;
        } else {
            while (levels <= nmip && mc->mip[levels - 1].w == (t->w >> levels ? t->w >> levels : 1) &&
                   mc->mip[levels - 1].h == (t->h >> levels ? t->h >> levels : 1))
                levels++;
        }
    }
    int aw = uw, ah = uh;                       /* 2D: the levels one under the other */
    for (int i = 0; !chain && i < nmip; i++) { if (mc->mip[i].w > aw) aw = mc->mip[i].w; ah += mc->mip[i].h; }
    VkDeviceSize bytes = (VkDeviceSize)aw * (VkDeviceSize)ah * 4;
    for (int i = 1; i < levels; i++) bytes += (VkDeviceSize)(uw >> i ? uw >> i : 1) * (VkDeviceSize)(uh >> i ? uh >> i : 1) * 4;
    if (bytes > P2D_UP_BYTES) { free(own); return 0; }
    if (P2.nup == P2D_MAX_UP || P2.fr[G.fidx].uused + bytes > P2D_UP_BYTES) p2d_drain();
    p2d_tex *e = &P2.tex[slot];
    if (vk_make_image_mips(aw, ah, levels, COLOR_FMT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &e->img, &e->mem, &e->view) != 0 ||
        !(e->set = p2d_new_set(e->view))) {
        p2d_drop_tex(e);
        free(own);
        return 0;
    }
    uint32_t *out = (uint32_t *)((char *)P2.fr[G.fidx].umap + P2.fr[G.fidx].uused);
    if (own) memcpy(out, own, (size_t)bytes);
    else if (t->repl) memcpy(out, t->hd ? t->hd : t->repl, (size_t)bytes);
    else if (!nmip || levels == 1 && chain) p2d_decode(t, out);
    else if (chain) {
        uint32_t *at = out;
        for (int i = 0; i < levels; i++) {
            texture lt = *t;
            if (i) { lt.data = mc->mip[i - 1].data; lt.w = mc->mip[i - 1].w; lt.h = mc->mip[i - 1].h; lt.bufw = mc->mip[i - 1].bufw; }
            p2d_decode(&lt, at);
            at += (size_t)lt.w * (size_t)lt.h;
        }
    }
    else {
        static uint32_t level[1024 * 1024];
        memset(out, 0, (size_t)bytes);
        int y0 = 0;
        for (int i = 0; i <= nmip; i++) {
            texture lt = *t;
            if (i) { lt.data = mc->mip[i - 1].data; lt.w = mc->mip[i - 1].w; lt.h = mc->mip[i - 1].h; lt.bufw = mc->mip[i - 1].bufw; }
            p2d_decode(&lt, level);
            for (int y = 0; y < lt.h; y++) memcpy(out + (size_t)(y0 + y) * (size_t)aw, level + (size_t)y * (size_t)lt.w, (size_t)lt.w * 4);
            y0 += lt.h;
        }
    }
    P2.up[P2.nup].tex = slot; P2.up[P2.nup].w = aw; P2.up[P2.nup].h = ah; P2.up[P2.nup].levels = levels; P2.up[P2.nup].off = P2.fr[G.fidx].uused;
    free(own);
    P2.nup++;
    P2.fr[G.fidx].uused += (bytes + 15) & ~(VkDeviceSize)15;
    e->valid = 1; e->key = k; e->used = G.tick;
    P2.uploads++;
    memo[m].reg = reg; memo[m].epoch = g_tex_epoch; memo[m].addr = t->addr; memo[m].entry = slot + 1;
    return slot + 1;
}

/* ---- vertices --------------------------------------------------------------------------------- */

typedef struct { int tc, col, pos, stride, idx, tc_off, col_off, pos_off; } p2d_fmt;

static void p2d_format(uint32_t vt, p2d_fmt *f) {
    static const int SZ[4] = { 0, 1, 2, 4 };
    const int tc = (int)(vt & 3), col = (int)((vt >> 2) & 7), nrm = (int)((vt >> 5) & 3),
              pos = (int)((vt >> 7) & 3), wt = (int)((vt >> 9) & 3), nw = (int)((vt >> 14) & 7) + 1,
              morph = (int)((vt >> 18) & 7) + 1;
    int off = 0, big = 1, a;
#define P2D_PUT(at, size, n) do { a = (size); off = (off + a - 1) & ~(a - 1); (at) = off; off += a * (n); if (a > big) big = a; } while (0)
    int skip = 0;
    f->tc_off = f->col_off = f->pos_off = 0;
    if (wt) P2D_PUT(skip, SZ[wt], nw);
    if (tc) P2D_PUT(f->tc_off, SZ[tc], 2);
    if (col) P2D_PUT(f->col_off, col == 7 ? 4 : 2, 1);
    if (nrm) P2D_PUT(skip, SZ[nrm], 3);
    if (pos) P2D_PUT(f->pos_off, SZ[pos], 3);
#undef P2D_PUT
    (void)skip;
    f->tc = tc; f->col = col; f->pos = pos; f->idx = (int)((vt >> 11) & 3);
    f->stride = ((off + big - 1) & ~(big - 1)) * morph;
}

static void p2d_vertex(const p2d_fmt *f, const uint8_t *p, uint32_t no_col, p2d_vert *o) {
    o->x = o->y = o->z = o->u = o->v = 0;
    if (f->pos == 1) {
        o->x = (int8_t)p[f->pos_off]; o->y = (int8_t)p[f->pos_off + 1]; o->z = (int8_t)p[f->pos_off + 2];
    } else if (f->pos == 2) {
        int16_t x, y; uint16_t z;
        memcpy(&x, p + f->pos_off, 2); memcpy(&y, p + f->pos_off + 2, 2); memcpy(&z, p + f->pos_off + 4, 2);
        o->x = x; o->y = y; o->z = z;
    } else {
        memcpy(&o->x, p + f->pos_off, 12);
    }
    if (f->tc == 1) { o->u = p[f->tc_off]; o->v = p[f->tc_off + 1]; }
    else if (f->tc == 2) { uint16_t u, v; memcpy(&u, p + f->tc_off, 2); memcpy(&v, p + f->tc_off + 2, 2); o->u = u; o->v = v; }
    else if (f->tc == 3) memcpy(&o->u, p + f->tc_off, 8);
    if (f->col >= 4) {
        if (f->col == 7) memcpy(&o->col, p + f->col_off, 4);
        else { uint16_t c; memcpy(&c, p + f->col_off, 2); o->col = p2d_expand(f->col - 4, c); }
    } else o->col = no_col;
}

/* ---- one primitive ---------------------------------------------------------------------------- */

static uint32_t p2d_stored(int fmt, uint32_t c) { return fmt == 3 ? c : from16(fmt, to16(fmt, c)); }

/* The arithmetic below follows PPSSPP's software rasterizer (GPL-2.0+, GPU/Software/Rasterizer.cpp and
 * GEMath), which was measured on the PSP's GE. */

/* The GE's reciprocal of a triangle's doubled area (GESetupRecip), 256 linear segments {k, m}. */
static const int32_t P2D_RECIP[256][2] = {
#include "p6vk2d_recip.h"
};

typedef struct { int32_t dx, dy, val; } p2d_plane;          /* gradients << 14 per 1/16 pixel */
typedef struct { int64_t x[3], y[3]; int anchor; int64_t det, q; int e; } p2d_setup;

static void p2d_setup_init(p2d_setup *s) {
    const int64_t *X = s->x, *Y = s->y;
    s->det = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
    s->anchor = 0; s->q = 0; s->e = 0;
    if (!s->det) return;
    const uint64_t d = (uint64_t)(s->det < 0 ? -s->det : s->det);
    s->e = 63 - __builtin_clzll(d);
    const int index = (int)((d << 16) >> s->e) - 65536;
    s->q = (2 * (int64_t)P2D_RECIP[index >> 8][0] + (int64_t)P2D_RECIP[index >> 8][1] * (index & 255)) >> 8;
    /* The plane is anchored at the leftmost vertex, or the rightmost when the long edge is the right side. */
    int top = 0, mid = 1, bot = 2, t;
#define P2D_ABOVE(a, b) (Y[a] < Y[b] || (Y[a] == Y[b] && X[a] < X[b]))
    if (P2D_ABOVE(mid, top)) { t = mid; mid = top; top = t; }
    if (P2D_ABOVE(bot, mid)) { t = bot; bot = mid; mid = t; }
    if (P2D_ABOVE(mid, top)) { t = mid; mid = top; top = t; }
#undef P2D_ABOVE
    const int64_t cross = (X[bot] - X[top]) * (Y[mid] - Y[top]) - (Y[bot] - Y[top]) * (X[mid] - X[top]);
    const int right = cross > 0 && Y[top] != Y[mid] && Y[mid] != Y[bot];
    for (int i = 1; i < 3; i++) {
        const int a = s->anchor;
        if ((right ? X[i] > X[a] : X[i] < X[a]) || (X[i] == X[a] && Y[i] < Y[a])) s->anchor = i;
    }
}

static p2d_plane p2d_make_plane(const p2d_setup *s, int64_t z0, int64_t z1, int64_t z2) {
    const int64_t z[3] = { z0, z1, z2 };
    p2d_plane p = { 0, 0, (int32_t)z0 };
    if (!s->det) return p;
    const int64_t *X = s->x, *Y = s->y, sign = s->det < 0 ? -1 : 1;
    const int64_t nx = (z1 - z0) * (Y[2] - Y[0]) - (z2 - z0) * (Y[1] - Y[0]);
    const int64_t ny = (z2 - z0) * (X[1] - X[0]) - (z1 - z0) * (X[2] - X[0]);
    p.dx = (int32_t)(uint32_t)((sign * nx * s->q) >> (s->e + 2));
    p.dy = (int32_t)(uint32_t)((sign * ny * s->q) >> (s->e + 2));
    p.val = (int32_t)z[s->anchor];
    return p;
}

static float p2d_float24(float f) { uint32_t b; memcpy(&b, &f, 4); b &= 0xFFFFFF00u; memcpy(&f, &b, 4); return f; }

/* Three texture coordinates as 15-bit integers at the largest one's exponent: value * 2^(e - 14). */
static int p2d_fixed_uv(const float uv[3], int64_t out[3]) {
    int e = -1000;
    for (int i = 0; i < 3; i++) {
        const float f = p2d_float24(uv[i]);
        if (f != 0.0f && isfinite(f) && ilogbf(f) > e) e = ilogbf(f);
    }
    if (e == -1000) e = 14;
    if (e > 24) e = 24;
    if (e < -24) e = -24;
    for (int i = 0; i < 3; i++) {
        const double f = (double)p2d_float24(uv[i]);
        out[i] = isfinite(f) ? (int64_t)ldexp(f, 14 - e) : 0;
    }
    return e;
}

static int32_t p2d_sub(float v) {                           /* a through-mode coordinate in 1/16 pixel */
    v *= 16.0f;
    if (!(v > -1048576.0f)) return -1048576;
    return v < 1048576.0f ? (int32_t)v : 1048576;
}
static int32_t p2d_depth(float z) { return !(z > 0) ? 0 : z > 65535.0f ? 65535 : (int32_t)z; }

static void p2d_put(int32_t *o, p2d_plane p) { o[0] = p.dx; o[1] = p.dy; o[2] = p.val; }

/* The texture's level and filter for a primitive, as PPSSPP's CalculateSamplingParams in through mode
 * (q is 1): level | sixteenths towards the next << 4 | linear << 8. */
static struct { int mode, bias, slope, nmip, between, min_linear, mag_linear; } P2L;

static int p2d_log16(float f) { uint32_t u; memcpy(&u, &f, 4); return (int)((u >> 19) & 0xFFF) - 127 * 16; }

static int32_t p2d_sampling(const p2d_inst *o) {
    int detail = 0;
    if (P2L.mode == 0) {                        /* auto: the planes' largest gradient, texels per pixel */
        const int64_t ux = llabs((long long)o->u[0]), uy = llabs((long long)o->u[1]);
        const int64_t vx = llabs((long long)o->v[0]), vy = llabs((long long)o->v[1]);
        const double gu = ldexp((double)(ux > uy ? ux : uy), o->ex[1] - 24);
        const double gv = ldexp((double)(vx > vy ? vx : vy), o->ex[2] - 24);
        detail = p2d_log16((float)(gu > gv ? gu : gv));
    } else if (P2L.mode == 2) detail = 16 + P2L.slope;
    detail += P2L.bias;
    int level = 0, frac = 0;
    if (detail > 0 && P2L.nmip > 0) {
        int l = detail < P2L.nmip * 16 ? detail : P2L.nmip * 16;
        if (!P2L.between) l += 8;
        level = l >> 4; frac = P2L.between ? l & 15 : 0;
    }
    const int linear = detail > 0 ? P2L.min_linear : P2L.mag_linear;
    return level | frac << 4 | linear << 8;
}

#define P2D_F_SPRITE 1
#define P2D_F_ROTATED 16

/* A sprite: the second vertex's colour and depth, UV planes from three corners. 0 if it covers nothing. */
static int p2d_sprite(const p2d_vert *a, const p2d_vert *b, p2d_inst *o) {
    const int32_t x0 = p2d_sub(a->x), y0 = p2d_sub(a->y), x1 = p2d_sub(b->x), y1 = p2d_sub(b->y);
    if (x0 == x1 || y0 == y1) return 0;
    memset(o, 0, sizeof *o);
    const int32_t left = x0 < x1 ? x0 : x1, right = x0 < x1 ? x1 : x0, top = y0 < y1 ? y0 : y1, bottom = y0 < y1 ? y1 : y0;
    const int to_right = x0 < x1, down = y0 < y1, swap = to_right != down, bl_first = to_right && !down;
    o->v01[0] = left; o->v01[1] = top; o->v01[2] = right; o->v01[3] = bottom;
    o->u[3] = P2D_F_SPRITE | (bl_first ? P2D_F_ROTATED : 0);
    p2d_setup s;
    s.x[0] = left; s.x[1] = right; s.x[2] = bl_first ? right : left;
    s.y[0] = bl_first ? bottom : top; s.y[1] = top; s.y[2] = bottom;
    p2d_setup_init(&s);
    float cu[3], cv[3];
    for (int k = 0; k < 3; k++) {
        const int xs = s.x[k] == x0 ? 0 : 1, ys = s.y[k] == y0 ? 0 : 1;
        cu[k] = (swap ? ys : xs) ? b->u : a->u;
        cv[k] = (swap ? xs : ys) ? b->v : a->v;
    }
    int64_t iu[3], iv[3];
    o->ex[1] = p2d_fixed_uv(cu, iu);
    o->ex[2] = p2d_fixed_uv(cv, iv);
    o->v2a[2] = (int32_t)s.x[s.anchor]; o->v2a[3] = (int32_t)s.y[s.anchor];
    p2d_put(o->u, p2d_make_plane(&s, iu[0], iu[1], iu[2]));
    p2d_put(o->v, p2d_make_plane(&s, iv[0], iv[1], iv[2]));
    o->v[3] = (int32_t)b->col;
    o->b[3] = p2d_depth(b->z);
    o->ex[0] = p2d_sampling(o);
    return 1;
}

/* A triangle: wound one way, edges that are top or left include their pixels, planes for all values. */
static int p2d_triangle(const p2d_vert *a, const p2d_vert *b, const p2d_vert *c, int flat, p2d_inst *o) {
    const p2d_vert *v[3] = { a, b, c };
    const uint32_t fc = c->col;
    p2d_setup s;
    for (int i = 0; i < 3; i++) { s.x[i] = p2d_sub(v[i]->x); s.y[i] = p2d_sub(v[i]->y); }
    p2d_setup_init(&s);
    if (!s.det) return 0;
    if (s.det < 0) {
        v[1] = c; v[2] = b;
        for (int i = 1; i < 3; i++) { s.x[i] = p2d_sub(v[i]->x); s.y[i] = p2d_sub(v[i]->y); }
        p2d_setup_init(&s);
    }
    memset(o, 0, sizeof *o);
    o->v01[0] = (int32_t)s.x[0]; o->v01[1] = (int32_t)s.y[0]; o->v01[2] = (int32_t)s.x[1]; o->v01[3] = (int32_t)s.y[1];
    o->v2a[0] = (int32_t)s.x[2]; o->v2a[1] = (int32_t)s.y[2];
    o->v2a[2] = (int32_t)s.x[s.anchor]; o->v2a[3] = (int32_t)s.y[s.anchor];
    for (int i = 0; i < 3; i++) {               /* bit 1 + i: edge opposite vertex i is top or left */
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        const int64_t dy = s.y[k] - s.y[j], dx = s.x[k] - s.x[j];
        if (dy < 0 || (dy == 0 && dx > 0)) o->u[3] |= 2 << i;
    }
    const float us[3] = { v[0]->u, v[1]->u, v[2]->u }, vs[3] = { v[0]->v, v[1]->v, v[2]->v };
    int64_t iu[3], iv[3];
    o->ex[1] = p2d_fixed_uv(us, iu);
    o->ex[2] = p2d_fixed_uv(vs, iv);
    p2d_put(o->u, p2d_make_plane(&s, iu[0], iu[1], iu[2]));
    p2d_put(o->v, p2d_make_plane(&s, iv[0], iv[1], iv[2]));
    int32_t *col[4] = { o->r, o->g, o->b, o->a };
    for (int ch = 0; ch < 4; ch++) {
        const int sh = ch * 8;
        if (flat) col[ch][2] = (int32_t)((fc >> sh) & 255);
        else p2d_put(col[ch], p2d_make_plane(&s, (v[0]->col >> sh) & 255, (v[1]->col >> sh) & 255, (v[2]->col >> sh) & 255));
    }
    const p2d_plane z = p2d_make_plane(&s, p2d_depth(v[0]->z), p2d_depth(v[1]->z), p2d_depth(v[2]->z));
    o->r[3] = z.dx; o->g[3] = z.dy; o->b[3] = z.val;
    o->ex[0] = p2d_sampling(o);
    return 1;
}

/* A sprite's two corners or a triangle's three vertices: the box they span, in 1/16 pixel. */
static void p2d_bounds(const p2d_inst *q, int32_t r[4]) {
    r[0] = q->v01[0] < q->v01[2] ? q->v01[0] : q->v01[2]; r[2] = q->v01[0] ^ q->v01[2] ^ r[0];
    r[1] = q->v01[1] < q->v01[3] ? q->v01[1] : q->v01[3]; r[3] = q->v01[1] ^ q->v01[3] ^ r[1];
    if (q->u[3] & P2D_F_SPRITE) return;
    if (q->v2a[0] < r[0]) r[0] = q->v2a[0];
    if (q->v2a[0] > r[2]) r[2] = q->v2a[0];
    if (q->v2a[1] < r[1]) r[1] = q->v2a[1];
    if (q->v2a[1] > r[3]) r[3] = q->v2a[1];
}

/* Draws `count` vertices of a through-mode primitive (type 3..6) from the registers' vertex and
 * index addresses. The caller advances those. */
static void p2d_append(const p2d_draw *nd, int fbo);
static void p2d_prim(uint32_t type, uint32_t count) {
    static draw_ctx mc;                         /* only the texture's levels */
    p2d_fmt f;
    p2d_format(S.cmd[C_VTYPE], &f);
    if (!count || !f.stride || !f.pos || type < 3 || type > 6) return;
    vk_frame_ready();
    if (count > 65535) return;

    static const uint32_t ISZ[4] = { 0, 1, 2, 4 };
    const uint8_t *ip = f.idx ? (const uint8_t *)psp_mem_ptr(S.iaddr, count * ISZ[f.idx]) : NULL;
    if (f.idx && !ip) return;
    static p2d_vert in[65536];
    const uint32_t no_col = (S.cmd[C_MATAMBIENT] & 0xFFFFFFu) | ((S.cmd[C_MATALPHA] & 0xFFu) << 24);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t n = i;
        if (f.idx == 1) n = ip[i];
        else if (f.idx == 2) { uint16_t v; memcpy(&v, ip + i * 2, 2); n = v; }
        else if (f.idx == 3) memcpy(&n, ip + i * 4, 4);
        const uint8_t *p = (const uint8_t *)psp_mem_ptr(S.vaddr + n * (uint32_t)f.stride, (uint32_t)f.stride);
        if (!p) return;
        p2d_vertex(&f, p, no_col, &in[i]);
    }

    /* pes6_ge_hide_2d: the game's own mini-kit under a mod's. */
    const int nhide = __atomic_load_n(&g_hide2d_n, __ATOMIC_ACQUIRE);
    if (nhide && !f.idx && count <= 64) {
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (uint32_t i = 0; i < count; i++) {
            x0 = fminf(x0, in[i].x); x1 = fmaxf(x1, in[i].x); y0 = fminf(y0, in[i].y); y1 = fmaxf(y1, in[i].y);
        }
        for (int r = 0; r < nhide; r++)
            if (x0 >= g_hide2d[r][0] && y0 >= g_hide2d[r][1] && x1 <= g_hide2d[r][2] && y1 <= g_hide2d[r][3]) return;
    }

    const uint32_t fbp = ((S.cmd[C_FBW] & 0xFF0000u) << 8) | S.cmd[C_FBP];
    if (!(S.cmd[C_FBW] & 0xFFFF)) return;

    /* Room first: a drain after the texture's upload would hand its staging bytes to the next one. */
    const VkDeviceSize max = (VkDeviceSize)count * 3 * sizeof(p2d_inst);
    if (max > P2D_VB_BYTES) return;
    if (P2.fr[G.fidx].vused + max > P2D_VB_BYTES || P2.ndraws == P2D_MAX_DRAWS || g_ncmds == GL_MAX_CMDS) p2d_drain();

    p2d_draw d;
    memset(&d, 0, sizeof d);
    const int clear = (int)(S.cmd[C_CLEARMODE] & 1);
    const int fbfmt = (int)(S.cmd[C_FBFORMAT] & 3);
    d.sx0 = (int)(S.cmd[C_SCISSOR1] & 0x3FF);
    d.sy0 = (int)((S.cmd[C_SCISSOR1] >> 10) & 0x3FF);
    d.sx1 = (int)(S.cmd[C_SCISSOR2] & 0x3FF);
    d.sy1 = (int)((S.cmd[C_SCISSOR2] >> 10) & 0x3FF);
    if (d.sx1 > 479) d.sx1 = 479;
    if (d.sy1 > 271) d.sy1 = 271;
    if (d.sx1 >= (int)(S.cmd[C_FBW] & 0xFFFF)) d.sx1 = (int)(S.cmd[C_FBW] & 0xFFFF) - 1;
    if (d.sx0 > d.sx1 || d.sy0 > d.sy1) return;
    d.wide = G.wide;

    int textured = 0, clear_bits = 0;
    float tsx = 1, tsy = 1;
    mc.nmip = 0;
    if (clear) {
        clear_bits = (int)((S.cmd[C_CLEARMODE] >> 8) & 7);        /* colour, alpha, depth */
        d.pc.tex[0] |= 1024u | ((clear_bits & 1) ? 256u : 0u) | ((clear_bits & 2) ? 512u : 0u);
        d.key.ztest = d.key.zwrite = (clear_bits & 4) != 0;
        d.key.zfunc = VK_COMPARE_OP_ALWAYS;
        d.reads = (clear_bits & 3) != 3;
    } else {
        texture t;
        textured = texture_setup(&t);
        if (textured && g_mesh_skip && (t.addr & 0x0FFFFFFFu) == g_mesh_tex) return;
        if (textured) {
            mc.tex = t; mc.textured = 1; mc.clear = 0;
            mip_setup(&mc);
            d.tex = p2d_texture(&t, &mc, 0);
            textured = d.tex != 0;
            if (textured && t.hd) { tsx = (float)t.hd_w / (float)t.w; tsy = (float)t.hd_h / (float)t.h; }
        }
        if (textured) {
            const uint32_t tf = S.cmd[C_TEXFUNC];
            d.pc.tex[0] |= 1u | (((tf >> 8) & 1) ? 2u : 0u);
            d.pc.tex[1] = ((tf & 7) > 4 ? 4 : (tf & 7)) | (((tf >> 16) & 1) << 3);   /* colour doubling */
            d.pc.tex[2] = S.cmd[C_TEXENVCOLOR] & 0xFFFFFFu;
            P2L.mode = (int)(S.cmd[C_TEXLEVEL] & 3);
            P2L.bias = (int8_t)((S.cmd[C_TEXLEVEL] >> 16) & 0xFF);
            const uint32_t sl = (S.cmd[C_TEXLODSLOPE] & 0xFFFFFFu) << 8;
            float slope; memcpy(&slope, &sl, 4);
            P2L.slope = p2d_log16(slope);
            P2L.nmip = mc.nmip; P2L.between = mc.mip_linear;
            P2L.min_linear = G.smooth_tex || (S.cmd[C_TEXFILTER] & 1);
            P2L.mag_linear = G.smooth_tex || ((S.cmd[C_TEXFILTER] >> 8) & 1);
            if (S.cmd[C_TEXWRAP] & 1) d.pc.tex[0] |= 8u;
            if ((S.cmd[C_TEXWRAP] >> 8) & 1) d.pc.tex[0] |= 16u;
            if (mc.nmip) {
                for (int i = 0; i <= mc.nmip; i++) {
                    const int w = i ? mc.mip[i - 1].w : t.w, h = i ? mc.mip[i - 1].h : t.h;
                    d.pc.mip[0] |= (uint32_t)__builtin_ctz((unsigned)w) << (i * 4);
                    d.pc.mip[1] |= (uint32_t)__builtin_ctz((unsigned)h) << (i * 4);
                }
                d.pc.mip[2] = (uint32_t)mc.nmip;
            }
        }
        if (S.cmd[C_ATESTENABLE] & 1) {
            d.pc.tex[0] |= 32u;
            d.pc.atest[0] = S.cmd[C_ALPHATEST] & 7;
            d.pc.atest[1] = (S.cmd[C_ALPHATEST] >> 8) & 0xFF;
            d.pc.atest[2] = (S.cmd[C_ALPHATEST] >> 16) & 0xFF;
        }
        d.key.ztest = (uint8_t)((S.cmd[C_ZTESTENABLE] & 1) && !g_no_ztest);
        if (d.key.ztest) {
            static const VkCompareOp ZF[8] = { VK_COMPARE_OP_NEVER, VK_COMPARE_OP_ALWAYS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_NOT_EQUAL,
                VK_COMPARE_OP_LESS, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_GREATER_OR_EQUAL };
            d.key.zfunc = (uint8_t)ZF[S.cmd[C_ZTEST] & 7];
            d.key.zwrite = !(S.cmd[C_ZWRITEDISABLE] & 1);
        }
        if (S.cmd[C_BLENDENABLE] & 1) {
            d.pc.tex[0] |= 128u;
            d.pc.blend[0] = S.cmd[C_BLENDMODE] & 0x7FF;
            d.pc.blend[1] = S.cmd[C_BLENDFIXA] & 0xFFFFFFu;
            d.pc.blend[2] = S.cmd[C_BLENDFIXB] & 0xFFFFFFu;
        }
        /* The GE keeps the destination's alpha (the stencil) in every draw but a clear. */
        d.reads = 1;
    }
    if (S.cmd[C_DITHERENABLE] & 1) {          /* clears too */
        d.pc.tex[0] |= 64u;
        for (int y = 0; y < 4; y++) d.pc.dither[y] = S.cmd[C_DITHER0 + y] & 0xFFFFu;
    }
    /* The write mask holds in clears as well. */
    d.pc.blend[3] = (S.cmd[C_MASKRGB] & 0xFFFFFFu) | ((S.cmd[C_MASKALPHA] & 0xFFu) << 24);
    if (d.pc.blend[3]) d.reads = 1;
    d.pc.tex[3] = (uint32_t)fbfmt;
    d.pc.atest[3] = (uint32_t)d.sx0;
    const int pad = (G.wide - 480) / 2;
    d.pc.screen[0] = (float)pad; d.pc.screen[1] = 1.0f / (float)G.scale;
    d.pc.screen[2] = tsx; d.pc.screen[3] = tsy;
    d.pc.extra[0] = (float)G.wide * 0.5f;

    /* Triangles as a list. Flat shading takes the last vertex's colour. */
    gl_target *tg = gl_find_target(fbp, 1);
    if (!tg) return;
    tg->drawn_at = G.tick + 1;
    if (!g_cmds && !(g_cmds = (gl_cmd *)malloc(sizeof(gl_cmd) * GL_MAX_CMDS))) return;

    static p2d_vert tri[65536 * 3];
    uint32_t nv = 0;
    const int flat = !(S.cmd[C_SHADEMODE] & 1);
    if (type == 6) {
        for (uint32_t i = 0; i + 1 < count; i += 2) { tri[nv++] = in[i]; tri[nv++] = in[i + 1]; }
    } else {
        const uint32_t step = type == 3 ? 3 : 1;
        for (uint32_t i = type == 5 ? 1 : 0; i + (type == 5 ? 1 : 2) < count; i += step) {
            const p2d_vert *a = &in[i], *b = &in[i + 1], *c = &in[i + 2];
            if (type == 4 && (i & 1)) { a = &in[i + 1]; b = &in[i]; }
            if (type == 5) { a = &in[0]; b = &in[i]; c = &in[i + 1]; }
            tri[nv++] = *a; tri[nv++] = *b; tri[nv++] = *c;
        }
    }
    /* The mods' larger replacement textures take the coordinates at their own scale. */
    for (uint32_t i = 0; i < nv; i++) { tri[i].u *= tsx; tri[i].v *= tsy; }

    /* Widescreen (docs/31): 2D across the whole screen is stretched to the whole wide frame, the
     * rest stays in the middle 480. */
    if (pad > 0) {
        const float k = (240.0f + (float)pad) / 240.0f;
        const uint32_t per = type == 6 ? 2 : 3;
        float lo = 1e9f, hi = -1e9f, narrow = 1e9f;
        for (int pass = 0; pass < 2; pass++) {
            for (uint32_t i = 0; i + per <= nv; i += per) {
                p2d_vert *q = &tri[i];
                float a = fminf(q[0].x, q[1].x), b = fmaxf(q[0].x, q[1].x);
                if (per == 3) { a = fminf(a, q[2].x); b = fmaxf(b, q[2].x); }
                if (!pass) { lo = fminf(lo, a); hi = fmaxf(hi, b); narrow = fminf(narrow, b - a); }
                else if ((lo <= 0.0f && hi >= 480.0f && narrow >= 32.0f) || (a <= 0.0f && b >= 480.0f))
                    for (uint32_t j = 0; j < per; j++) q[j].x = (q[j].x - 240.0f) * k + 240.0f;
            }
        }
    }

    const int fbo = (int)(tg - G.target) + 1;
    p2df_state_t fs;
    if (PF.on && !mc.nmip && p2df_state(&fs, clear, clear_bits, fbfmt, &d.key)) {
        static p2df_vert verts[65536 * 3];
        const uint32_t m = p2df_build(tri, nv, type, flat, verts);
        if (!m) return;
        d.fast = 1; d.fkey = fs.key; d.fpc = fs.pc; memcpy(d.blendc, fs.blendc, sizeof d.blendc);
        d.fpc.screen[0] = (float)pad; d.fpc.screen[1] = (float)G.wide * 0.5f;
        if (textured) {
            const int linear = G.smooth_tex || (S.cmd[C_TEXFILTER] & 0x101);
            d.fpc.tex[0] |= 1u | ((d.pc.tex[0] & 2u) ? 2u : 0u) | (linear ? 0u : 4u) | (!linear && type == 6 ? 8u : 0u) |
                            ((d.pc.tex[1] & 8u) ? 32u : 0u) | (d.pc.tex[1] & 7u) << 8;
            d.fpc.tex[1] = d.pc.tex[2];
            d.smp = (int)((d.pc.tex[0] >> 3) & 3u);
        }
        d.slot = G.fidx;
        d.first = (uint32_t)P2.fr[G.fidx].vused;
        d.count = m;
        memcpy((char *)P2.fr[G.fidx].vmap + d.first, verts, (size_t)m * sizeof *verts);
        P2.fr[G.fidx].vused += (VkDeviceSize)m * sizeof *verts;
        P2.prims++; P2.verts += count; PF.native++;
        p2d_append(&d, fbo);
        return;
    }

    /* Instances are addressed by index: start on a whole one. */
    P2.fr[G.fidx].vused = (P2.fr[G.fidx].vused + sizeof(p2d_inst) - 1) / sizeof(p2d_inst) * sizeof(p2d_inst);
    p2d_inst *out = (p2d_inst *)((char *)P2.fr[G.fidx].vmap + P2.fr[G.fidx].vused);
    static p2d_inst list[65536];
    uint32_t n = 0;
    if (type == 6) {                            /* sprites: two corners */
        for (uint32_t i = 0; i + 1 < nv; i += 2) {
            if (!p2d_sprite(&tri[i], &tri[i + 1], &list[n])) continue;
            n++;
        }
    } else {
        for (uint32_t i = 0; i + 2 < nv; i += 3) {
            if (!p2d_triangle(&tri[i], &tri[i + 1], &tri[i + 2], flat, &list[n])) continue;
            n++;
        }
    }
    if (!n) return;
    memcpy(out, list, (size_t)n * sizeof *list);

    /* A clear of everything with one colour and depth can be the render pass's own load. */
    if (clear && clear_bits == 7 && !d.pc.blend[3] && !(d.pc.tex[0] & 64u) && type == 6 && count == 2 && d.sx0 == 0 && d.sy0 == 0 && d.sx1 >= 479 && d.sy1 >= 271 &&
        fminf(in[0].x, in[1].x) <= 0 && fmaxf(in[0].x, in[1].x) >= 480 && fminf(in[0].y, in[1].y) <= 0 && fmaxf(in[0].y, in[1].y) >= 272) {
        d.full_clear = 1;
        const uint32_t cc = p2d_stored(fbfmt, in[1].col);
        for (int ch = 0; ch < 4; ch++) d.clear_rgba[ch] = (float)((cc >> (ch * 8)) & 0xFF) / 255.0f;
        d.clear_z = fminf(fmaxf(in[1].z / 65535.0f, 0.0f), 1.0f);
    }

    d.slot = G.fidx;
    d.first = (uint32_t)(P2.fr[G.fidx].vused / sizeof(p2d_inst));
    d.count = n;
    P2.fr[G.fidx].vused += (VkDeviceSize)n * sizeof(p2d_inst);
    P2.prims++; P2.verts += count; PF.exact++;
    p2d_append(&d, fbo);
}

/* Queue the draw, or extend the last one when nothing but the vertex count differs. */
static void p2d_append(const p2d_draw *nd, int fbo) {
    const p2d_draw d = *nd;
    gl_cmd *last = g_ncmds ? &g_cmds[g_ncmds - 1] : NULL;
    if (last && last->p2d && last->st.fbo == fbo && !d.full_clear && d.fast != 2) {
        p2d_draw *q = &P2.draws[last->p2d - 1];
        const uint32_t end = q->first + q->count * (q->fast ? (uint32_t)sizeof(p2df_vert) : 1u);
        if (!q->full_clear && q->fast == d.fast && q->slot == d.slot && end == d.first && !memcmp(&q->key, &d.key, sizeof d.key) &&
            q->tex == d.tex && q->sx0 == d.sx0 && q->sy0 == d.sy0 && q->sx1 == d.sx1 && q->sy1 == d.sy1 &&
            q->wide == d.wide && q->reads == d.reads && !memcmp(&q->pc, &d.pc, sizeof d.pc) && q->smp == d.smp &&
            !memcmp(&q->fkey, &d.fkey, sizeof d.fkey) && !memcmp(&q->fpc, &d.fpc, sizeof d.fpc) && !memcmp(q->blendc, d.blendc, sizeof d.blendc)) {
            q->count += d.count;
            return;
        }
    }
    P2.draws[P2.ndraws++] = d;
    gl_cmd *c = &g_cmds[g_ncmds++];
    memset(c, 0, sizeof *c);
    c->st.fbo = fbo;
    c->p2d = P2.ndraws;
}

/* ---- recording (from gl_flush) ----------------------------------------------------------------- */

/* What the last 3D draw left bound in the command buffer: the next one only sends what differs.
 * Invalid as soon as anything else records (another kind of draw, a new pass, a new buffer). */
static struct {
    int valid, slot, wide;
    uint32_t uoff;
    p2df_key key;
    VkPipeline pipe;
    VkRect2D sc;
    VkDescriptorSet tex[2];
    p2df_pc pc;
    float blendc[4];
} B3;

/* The textures of the queued draws, before the first render pass of the command buffer. */
static void p2d_record_uploads(VkCommandBuffer cb) {
    B3.valid = 0;
    if (!P2.on) return;
    if (!P2.white_ready) {
        P2.white_ready = 1;
        vk_barrier(cb, P2.white, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        const VkClearColorValue w = { { 1, 1, 1, 1 } };
        const VkImageSubresourceRange r = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(cb, P2.white, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &w, 1, &r);
        vk_barrier(cb, P2.white, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    for (int i = 0; i < P2.nup; i++) {
        p2d_tex *e = &P2.tex[P2.up[i].tex];
        vk_barrier(cb, e->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy bc = { 0 };
        bc.bufferOffset = P2.up[i].off;
        bc.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bc.imageSubresource.layerCount = 1;
        bc.imageExtent.width = (uint32_t)P2.up[i].w; bc.imageExtent.height = (uint32_t)P2.up[i].h; bc.imageExtent.depth = 1;
        for (int l = 0; l < P2.up[i].levels; l++) {
            const uint32_t w = (uint32_t)(P2.up[i].w >> l ? P2.up[i].w >> l : 1), h = (uint32_t)(P2.up[i].h >> l ? P2.up[i].h >> l : 1);
            bc.imageSubresource.mipLevel = (uint32_t)l; bc.imageExtent.width = w; bc.imageExtent.height = h;
            vkCmdCopyBufferToImage(cb, P2.fr[G.fidx].up, e->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc);
            bc.bufferOffset += (VkDeviceSize)w * h * 4;
        }
        vk_barrier(cb, e->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    P2.nup = 0;
}

static VkPipeline p2d_pipeline(const p2d_key *k) {
    for (int i = 0; i < P2.npipes; i++)
        if (!memcmp(&P2.pipes[i].key, k, sizeof *k)) return P2.pipes[i].pipe;
    if (P2.npipes == P2D_MAX_PIPES) return VK_NULL_HANDLE;
    VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = P2.vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = P2.fs; st[1].pName = "main";
    VkVertexInputBindingDescription bd = { 0, sizeof(p2d_inst), VK_VERTEX_INPUT_RATE_INSTANCE };
    VkVertexInputAttributeDescription ad[P2D_ATTRS];
    for (int i = 0; i < P2D_ATTRS; i++)
        ad[i] = (VkVertexInputAttributeDescription){ (uint32_t)i, 0, VK_FORMAT_R32G32B32A32_SINT, (uint32_t)i * 16u };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bd;
    vi.vertexAttributeDescriptionCount = P2D_ATTRS; vi.pVertexAttributeDescriptions = ad;
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.0f;
    rs.depthClampEnable = G.depth_clamp ? VK_TRUE : VK_FALSE;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable = k->ztest; ds.depthWriteEnable = k->ztest && k->zwrite;
    ds.depthCompareOp = (VkCompareOp)k->zfunc; ds.maxDepthBounds = 1.0f;
    VkPipelineColorBlendAttachmentState ba = { 0 };
    ba.colorWriteMask = 0xF;                    /* blending and masks are the shader's */
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1; cb.pAttachments = &ba;
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vi; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms; pi.pDepthStencilState = &ds; pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy; pi.layout = P2.pl; pi.renderPass = G.rp;
    VkPipeline p;
    if (vkCreateGraphicsPipelines(G.dev, G.pcache, 1, &pi, NULL, &p) != VK_SUCCESS) {
        fprintf(stderr, "p6vk2d: pipeline creation failed\n");
        return VK_NULL_HANDLE;
    }
    P2.pipes[P2.npipes].key = *k; P2.pipes[P2.npipes].pipe = p; P2.npipes++;
    return p;
}

/* Inside a render pass of the draw's target. The caller rebinds its own state afterwards. */
/* What was written so far can be read as the input attachment (the pass's self-dependency). */
static void p2d_barrier(VkCommandBuffer cb) {
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_DEPENDENCY_BY_REGION_BIT, 1, &mb, 0, NULL, 0, NULL);
}

static void p3d_record(VkCommandBuffer cb, const p2d_draw *d, const VkDescriptorSet *sets) {
    const int s = G.scale, pad = (d->wide - 480) / 2;
    const int all_new = !B3.valid;
    if (all_new || memcmp(&B3.key, &d->fkey, sizeof d->fkey)) {
        const VkPipeline p = p3d_pipeline(&d->fkey);
        if (!p) return;
        if (all_new || p != B3.pipe) vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        B3.pipe = p; B3.key = d->fkey;
    }
    if (all_new || d->wide != B3.wide) {
        const VkViewport vp = { 0, 0, (float)(d->wide * s), (float)(272 * s), 0.0f, 1.0f };
        vkCmdSetViewport(cb, 0, 1, &vp);
        B3.wide = d->wide;
    }
    VkRect2D sc;
    if (pad && d->sx0 <= 0 && d->sx1 >= 479) { sc.offset.x = 0; sc.extent.width = (uint32_t)(d->wide * s); }
    else { sc.offset.x = (d->sx0 + pad) * s; sc.extent.width = (uint32_t)((d->sx1 - d->sx0 + 1) * s); }
    sc.offset.y = d->sy0 * s; sc.extent.height = (uint32_t)((d->sy1 - d->sy0 + 1) * s);
    if (all_new || memcmp(&sc, &B3.sc, sizeof sc)) { vkCmdSetScissor(cb, 0, 1, &sc); B3.sc = sc; }
    if (all_new || sets[0] != B3.tex[0] || sets[1] != B3.tex[1]) {
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, P3.pl, 0, 2, sets, 0, NULL);
        B3.tex[0] = sets[0]; B3.tex[1] = sets[1];
    }
    if (all_new || d->slot != B3.slot || d->uoff != B3.uoff) {
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, P3.pl, 2, 1, &P3.fr[d->slot].set, 1, &d->uoff);
        B3.uoff = d->uoff;
    }
    if (all_new || memcmp(&B3.pc, &d->fpc, sizeof d->fpc)) {
        vkCmdPushConstants(cb, P3.pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof d->fpc, &d->fpc);
        B3.pc = d->fpc;
    }
    if (all_new || memcmp(B3.blendc, d->blendc, sizeof d->blendc)) {
        vkCmdSetBlendConstants(cb, d->blendc);
        memcpy(B3.blendc, d->blendc, sizeof d->blendc);
    }
    /* Both buffers are bound whole, once: each draw names its place in them. */
    if (all_new || d->slot != B3.slot) {
        const VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cb, 0, 1, &P3.fr[d->slot].vb, &zero);
        vkCmdBindIndexBuffer(cb, P3.fr[d->slot].ib, 0, VK_INDEX_TYPE_UINT16);
        B3.slot = d->slot;
    }
    B3.valid = 1;
    vkCmdDrawIndexed(cb, d->count, 1, d->ioff / 2, (int32_t)(d->first / sizeof(p3d_vert)), 0);
}

static void p2d_record(VkCommandBuffer cb, uint32_t index, int target) {
    const p2d_draw *d = &P2.draws[index];
    const VkDescriptorSet dst = d->fast ? PF.smp_set[d->smp & 3] : p2d_dst_set(target);
    if (!dst) return;
    const VkDescriptorSet sets[2] = { d->tex ? P2.tex[d->tex - 1].set : P2.white_set, d->smp >= 16 ? P3.mip_set[d->smp - 16] : dst };
    if (d->fast == 2) { p3d_record(cb, d, sets); return; }
    B3.valid = 0;
    const VkPipeline p = d->fast ? p2df_pipeline(&d->fkey) : p2d_pipeline(&d->key);
    if (!p) return;
    const int s = G.scale, pad = (d->wide - 480) / 2;
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    const VkViewport vp = { 0, 0, (float)(d->wide * s), (float)(272 * s), 0.0f, 1.0f };
    vkCmdSetViewport(cb, 0, 1, &vp);
    VkRect2D sc;
    if (pad && d->sx0 <= 0 && d->sx1 >= 479) { sc.offset.x = 0; sc.extent.width = (uint32_t)(d->wide * s); }
    else { sc.offset.x = (d->sx0 + pad) * s; sc.extent.width = (uint32_t)((d->sx1 - d->sx0 + 1) * s); }
    sc.offset.y = d->sy0 * s; sc.extent.height = (uint32_t)((d->sy1 - d->sy0 + 1) * s);
    vkCmdSetScissor(cb, 0, 1, &sc);
    if (d->fast) {
        const VkDeviceSize at = d->first;
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, PF.pl, 0, 2, sets, 0, NULL);
        vkCmdPushConstants(cb, PF.pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof d->fpc, &d->fpc);
        vkCmdSetBlendConstants(cb, d->blendc);
        vkCmdBindVertexBuffers(cb, 0, 1, &P2.fr[d->slot].vb, &at);
        vkCmdDraw(cb, d->count, 1, 0, 0);
        return;
    }
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, P2.pl, 0, 2, sets, 0, NULL);
    vkCmdPushConstants(cb, P2.pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof d->pc, &d->pc);
    const VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cb, 0, 1, &P2.fr[d->slot].vb, &off);
    /* A primitive that reads where an earlier one has written waits for it. */
    p2d_barrier(cb);
    const p2d_inst *in = (const p2d_inst *)P2.fr[d->slot].vmap + d->first;
    int32_t written[P2D_WRITTEN][4];
    int nw = 0;
    uint32_t start = 0;
    for (uint32_t i = 0; i < d->count; i++) {
        const p2d_inst *q = &in[i];
        int32_t r[4];
        p2d_bounds(q, r);
        int wait = 0;
        if (d->reads) {
            for (int j = 0; j < nw && !wait; j++)
                wait = r[0] < written[j][2] && r[2] > written[j][0] && r[1] < written[j][3] && r[3] > written[j][1];
            if (nw == P2D_WRITTEN) wait = 1;
        }
        if (wait) {
            vkCmdDraw(cb, 6, i - start, 0, d->first + start);
            p2d_barrier(cb);
            start = i; nw = 0;
        }
        if (d->reads) memcpy(written[nw++], r, sizeof r);
    }
    vkCmdDraw(cb, 6, d->count - start, 0, d->first + start);
}

/* The queued commands were submitted (or dropped). */
static void p2d_batch_done(void) { P2.ndraws = 0; }
