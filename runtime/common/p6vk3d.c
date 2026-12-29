/* P6VK 3D (included by p6vk2d.c): perspective triangles and strips, with the vertex work (bones,
 * matrices, lights, fog) in p3d.vert and the 2D native path's fragment stage, blending and textures.
 * A primitive it does not cover returns 0 from p3d_can and stays on the GE's path: untextured
 * (in widescreen it hid the rain), flat shading, morphs and states the GPU cannot blend. PES6_P6VK3D=0 turns it off. */

#define P3D_VB_BYTES ((VkDeviceSize)8 << 20)    /* per frame slot */
#define P3D_IB_BYTES ((VkDeviceSize)2 << 20)
#define P3D_UB_BYTES ((VkDeviceSize)8 << 20)

typedef struct { float x, y, z, u, v; uint32_t col; float n[3], w[8]; } p3d_vert;
typedef struct { float pos[4], att[4], amb[4], dif[4]; } p3d_light;
typedef struct {
    float pvw[16], bone[32][4], world[4][4], screen[4], zs[4], uvs[4], ts[4], fogz[4], fogp[4];
    float emissive[4], ambient[4], matamb[4], matdif[4], matx[4];
    p3d_light light[4];
} p3d_block;
#define P3D_UB_STRIDE ((sizeof(p3d_block) + 255) & ~(size_t)255)

static struct {
    int on;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkShaderModule vs;
    struct { VkBuffer vb, ib, ub; VkDeviceMemory vm, im, um; void *vmap, *imap, *umap; VkDeviceSize vused, iused, uused; VkDescriptorSet set; int ub_ok; uint32_t ub_last; } fr[VK_NFRAMES];
    VkSampler mip_smp[16]; VkDescriptorSet mip_set[16];     /* wrap u, wrap v, mag linear, min linear */
    struct { p2df_key key; VkPipeline pipe; } pipes[P2D_MAX_PIPES];
    int npipes;
    uint64_t prims, fallback;
} P3;

static void p3d_report(void) {
    if (P3.prims + P3.fallback)
        fprintf(stderr, "p6vk3d: %llu primitives in P6VK, %llu left to the GE path\n", (unsigned long long)P3.prims, (unsigned long long)P3.fallback);
}

static void p3d_reset(int slot) { P3.fr[slot].vused = P3.fr[slot].iused = P3.fr[slot].uused = 0; P3.fr[slot].ub_ok = 0; }

static int p3d_init(void) {
    const char *e = getenv("PES6_P6VK3D");
    if (!PF.on || (e && *e == '0')) return 0;
    VkDescriptorSetLayoutBinding b = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = 1; li.pBindings = &b;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &li, NULL, &P3.dsl));
    const VkDescriptorSetLayout sets[3] = { P2.dsl, PF.dsl_smp, P3.dsl };
    VkPushConstantRange pr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p2df_pc) };
    VkPipelineLayoutCreateInfo pl = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pl.setLayoutCount = 3; pl.pSetLayouts = sets; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pr;
    VKOK(vkCreatePipelineLayout(G.dev, &pl, NULL, &P3.pl));
    VkShaderModuleCreateInfo mi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    mi.codeSize = sizeof p3d_vert_spv; mi.pCode = p3d_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &P3.vs));
    for (int i = 0; i < VK_NFRAMES; i++) {
        if (vk_make_buffer(P3D_VB_BYTES, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &P3.fr[i].vb, &P3.fr[i].vm, &P3.fr[i].vmap) != 0) return -1;
        if (vk_make_buffer(P3D_IB_BYTES, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &P3.fr[i].ib, &P3.fr[i].im, &P3.fr[i].imap) != 0) return -1;
        if (vk_make_buffer(P3D_UB_BYTES, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &P3.fr[i].ub, &P3.fr[i].um, &P3.fr[i].umap) != 0) return -1;
        VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = P2.pool; ai.descriptorSetCount = 1; ai.pSetLayouts = &P3.dsl;
        VKOK(vkAllocateDescriptorSets(G.dev, &ai, &P3.fr[i].set));
        VkDescriptorBufferInfo bi = { P3.fr[i].ub, 0, sizeof(p3d_block) };
        VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        w.dstSet = P3.fr[i].set; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; w.pBufferInfo = &bi;
        vkUpdateDescriptorSets(G.dev, 1, &w, 0, NULL);
    }
    for (int i = 0; i < 16; i++) {
        VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = (i & 4) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        si.minFilter = (i & 8) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si.addressModeU = (i & 1) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeV = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod = 8.0f;
        VKOK(vkCreateSampler(G.dev, &si, NULL, &P3.mip_smp[i]));
        VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = P2.pool; ai.descriptorSetCount = 1; ai.pSetLayouts = &PF.dsl_smp;
        VKOK(vkAllocateDescriptorSets(G.dev, &ai, &P3.mip_set[i]));
        VkDescriptorImageInfo di = { P3.mip_smp[i], VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
        VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        w.dstSet = P3.mip_set[i]; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; w.pImageInfo = &di;
        vkUpdateDescriptorSets(G.dev, 1, &w, 0, NULL);
    }
    atexit(p3d_report);
    P3.on = 1;
    fprintf(stderr, "p6vk3d: on (perspective triangles and strips)\n");
    return 0;
}

static p2df_state_t p3d_fs;           /* the state p3d_can built, for p3d_prim */

/* Whether P6VK draws this primitive. */
static int p3d_can(const vformat *f, const draw_ctx *c, uint32_t type, uint32_t count) {
    if (!P3.on || !G.on || g_med_old || f->through || c->clear || (type != 3 && type != 4) || !f->pos || f->morph != 1 ||
        !c->gouraud || !c->textured || count < 3 || count > 65535)
        return 0;
    const p2d_key z = { 0, 0, 0, 0 };
    return p2df_state(&p3d_fs, 0, 0, c->fb_fmt, &z);
}

/* The primitive's vertices, one pass per attribute: the format is looked at once, not per vertex. */
static void p3d_read(const vformat *f, const uint8_t *vp, uint32_t stride, uint32_t nv, const vshared *sh, p3d_vert *o) {
#define P3D_EACH(off, ...) do { const uint8_t *p = vp + (off); for (uint32_t i = 0; i < nv; i++, p += stride) { p3d_vert *v = &o[i]; __VA_ARGS__; } } while (0)
    memset(o, 0, (size_t)nv * sizeof *o);
    if (f->pos == 1) P3D_EACH(f->pos_off, v->x = (int8_t)p[0] / 128.0f; v->y = (int8_t)p[1] / 128.0f; v->z = (int8_t)p[2] / 128.0f);
    else if (f->pos == 2) P3D_EACH(f->pos_off, v->x = rds16(p) / 32768.0f; v->y = rds16(p + 2) / 32768.0f; v->z = rds16(p + 4) / 32768.0f);
    else P3D_EACH(f->pos_off, v->x = rdf(p); v->y = rdf(p + 4); v->z = rdf(p + 8));
    if (f->tc == 1) P3D_EACH(f->tc_off, v->u = p[0] / 128.0f; v->v = p[1] / 128.0f);
    else if (f->tc == 2) P3D_EACH(f->tc_off, v->u = rdu16(p) / 32768.0f; v->v = rdu16(p + 2) / 32768.0f);
    else if (f->tc == 3) P3D_EACH(f->tc_off, v->u = rdf(p); v->v = rdf(p + 4));
    switch (f->col) {
    case 4: P3D_EACH(f->col_off, v->col = from565((uint32_t)rdu16(p))); break;
    case 5: P3D_EACH(f->col_off, v->col = from5551((uint32_t)rdu16(p))); break;
    case 6: P3D_EACH(f->col_off, v->col = from4444((uint32_t)rdu16(p))); break;
    case 7: P3D_EACH(f->col_off, memcpy(&v->col, p, 4)); break;
    default: P3D_EACH(0, (void)p; v->col = sh->ambient); break;
    }
    if (sh->lit && f->nrm == 1) P3D_EACH(f->nrm_off, for (int k = 0; k < 3; k++) v->n[k] = (int8_t)p[k] / 127.0f);
    else if (sh->lit && f->nrm == 2) P3D_EACH(f->nrm_off, for (int k = 0; k < 3; k++) v->n[k] = rds16(p + 2 * k) / 32767.0f);
    else if (sh->lit && f->nrm == 3) P3D_EACH(f->nrm_off, for (int k = 0; k < 3; k++) v->n[k] = rdf(p + 4 * k));
    else P3D_EACH(0, (void)p; v->n[2] = 1.0f);
    const int nw = f->nweights;
    if (f->wt == 1) P3D_EACH(f->wt_off, for (int k = 0; k < nw; k++) v->w[k] = (float)p[k] / 128.0f);
    else if (f->wt == 2) P3D_EACH(f->wt_off, for (int k = 0; k < nw; k++) v->w[k] = (float)rdu16(p + k * 2) / 32768.0f);
    else if (f->wt) P3D_EACH(f->wt_off, for (int k = 0; k < nw; k++) v->w[k] = rdf(p + k * 4));
#undef P3D_EACH
}

static void p3d_fill(p3d_block *b, const vformat *f, const vshared *sh, int pad, float tsx, float tsy) {
    memset(b, 0, sizeof *b);
    pvw_matrix(b->pvw);
    if (f->wt)
        for (int i = 0; i < 8; i++)
            for (int c = 0; c < 4; c++) memcpy(b->bone[i * 4 + c], S.bone + i * 12 + c * 3, 3 * sizeof(float));
    for (int c = 0; c < 4; c++) memcpy(b->world[c], S.world + c * 3, 3 * sizeof(float));
    b->screen[0] = vp_xscale();
    b->screen[1] = f24(S.cmd[C_VPXCENTER]) - (float)(S.cmd[C_OFFSETX] & 0xFFFF) / 16.0f;
    b->screen[2] = f24(S.cmd[C_VPYSCALE]);
    b->screen[3] = f24(S.cmd[C_VPYCENTER]) - (float)(S.cmd[C_OFFSETY] & 0xFFFF) / 16.0f;
    b->zs[0] = f24(S.cmd[C_VPZSCALE]); b->zs[1] = f24(S.cmd[C_VPZCENTER]);
    b->zs[2] = (float)pad; b->zs[3] = (float)G.wide * 0.5f;
    b->uvs[0] = sh->su; b->uvs[1] = sh->sv; b->uvs[2] = sh->ou; b->uvs[3] = sh->ov;
    b->ts[0] = sh->tw * tsx; b->ts[1] = sh->th * tsy;
    if (sh->fog) { memcpy(b->fogz, sh->fog_z, sizeof b->fogz); b->fogp[0] = sh->fog_end; b->fogp[1] = sh->fog_scale; }
    b->fogp[2] = f->wt ? (float)f->nweights : 0.0f;
    if (!sh->lit) return;
    b->fogp[3] = 1.0f;
    memcpy(b->emissive, sh->emissive, 12); b->emissive[3] = sh->alpha;
    memcpy(b->ambient, sh->ambient_g, 12); b->ambient[3] = (float)sh->mat_update;
    memcpy(b->matamb, sh->mat_amb, 12); b->matamb[3] = sh->nsign;
    memcpy(b->matdif, sh->mat_dif, 12); b->matdif[3] = (float)sh->nlights;
    b->matx[0] = f->col >= 4; b->matx[1] = (float)((S.cmd[C_MATALPHA] & 0xFF) | 1);
    for (int i = 0; i < sh->nlights; i++) {
        memcpy(b->light[i].pos, sh->light[i].v, 12); b->light[i].pos[3] = (float)sh->light[i].point;
        memcpy(b->light[i].att, sh->light[i].att, 12);
        memcpy(b->light[i].amb, sh->light[i].amb, 12);
        memcpy(b->light[i].dif, sh->light[i].dif, 12);
    }
}

/* Everything p3d_fill reads. Most draws (the strips of one model) repeat the block of the one
 * before: they point at it instead of building and writing it again. */
typedef struct {
    uint32_t r[80];
    float proj[16], view[12], world[12], bone[96], tsx, tsy;
    int wide, view_wide, wt, nweights, col, lit, fog, tw, th;
} p3d_inputs;

static int p3d_same_inputs(const vformat *f, const vshared *sh, float tsx, float tsy) {
    static p3d_inputs last;
    static const uint8_t R[] = { C_VPXSCALE, C_VPYSCALE, C_VPXCENTER, C_VPYCENTER, C_VPZSCALE, C_VPZCENTER, C_OFFSETX, C_OFFSETY,
        C_MATALPHA, C_TEXSCALEU, C_TEXSCALEV, C_TEXOFFSETU, C_TEXOFFSETV, C_FOGEND, C_FOGSCALE };
    static const uint8_t L[] = { C_MATEMISSIVE, C_AMBIENT, C_MATAMBIENT, C_MATDIFFUSE, C_AMBIENTALPHA, C_MATUPDATE, C_REVNORMAL };
    /* Compared where they are; copied only when something changed. */
    uint32_t diff = 0;
    int n = 0;
#define P3D_REG(c) do { const uint32_t v = S.cmd[c]; diff |= v ^ last.r[n]; last.r[n++] = v; } while (0)
    for (size_t i = 0; i < sizeof R; i++) P3D_REG(R[i]);
    if (sh->lit) {
        for (size_t i = 0; i < sizeof L; i++) P3D_REG(L[i]);
        for (int i = 0; i < 4; i++) { P3D_REG(C_LIGHTENABLE0 + i); P3D_REG(C_LIGHTTYPE0 + i); }
        for (int i = 0; i < 12; i++) { P3D_REG(C_LIGHTPOS0 + i); P3D_REG(C_LIGHTATT0 + i); P3D_REG(C_LIGHTAMB0 + i); }
    }
#undef P3D_REG
#define P3D_MEM(field, src) do { if (memcmp(last.field, src, sizeof last.field)) { memcpy(last.field, src, sizeof last.field); diff = 1; } } while (0)
    P3D_MEM(proj, S.proj); P3D_MEM(view, S.view); P3D_MEM(world, S.world);
    if (f->wt) P3D_MEM(bone, S.bone);
#undef P3D_MEM
#define P3D_VAL(field, value) do { if (memcmp(&last.field, &(__typeof__(last.field)){ value }, sizeof last.field)) { last.field = (value); diff = 1; } } while (0)
    P3D_VAL(tsx, tsx); P3D_VAL(tsy, tsy); P3D_VAL(wide, G.wide); P3D_VAL(view_wide, g_view_wide); P3D_VAL(wt, f->wt);
    P3D_VAL(nweights, f->wt ? f->nweights : 0); P3D_VAL(col, f->col >= 4); P3D_VAL(lit, sh->lit); P3D_VAL(fog, sh->fog);
    P3D_VAL(tw, (int)sh->tw); P3D_VAL(th, (int)sh->th);
#undef P3D_VAL
    return !diff;
}

/* The last queued draw, if this one can be part of it. */
static p2d_draw *p3d_joinable(const p2d_draw *d, int fbo, uint32_t nv) {
    gl_cmd *last = g_ncmds ? &g_cmds[g_ncmds - 1] : NULL;
    if (!last || !last->p2d || last->st.fbo != fbo) return NULL;
    p2d_draw *q = &P2.draws[last->p2d - 1];
    if (q->fast != 2 || q->slot != d->slot || q->uoff != d->uoff || q->tex != d->tex || q->smp != d->smp || q->wide != d->wide ||
        q->sx0 != d->sx0 || q->sy0 != d->sy0 || q->sx1 != d->sx1 || q->sy1 != d->sy1 ||
        q->ioff + q->count * 2 != (uint32_t)P3.fr[d->slot].iused ||
        (d->first - q->first) / (uint32_t)sizeof(p3d_vert) + nv > 65535u ||
        memcmp(&q->fkey, &d->fkey, sizeof d->fkey) || memcmp(&q->fpc, &d->fpc, sizeof d->fpc) || memcmp(q->blendc, d->blendc, sizeof d->blendc))
        return NULL;
    return q;
}

/* Draw a primitive p3d_can accepted. 0: it could not, the GE's path draws it. */
static int p3d_prim(uint32_t type, uint32_t count, const vformat *f, const draw_ctx *c, const vshared *sh) {
    static const uint32_t ISZ[4] = { 0, 1, 2, 4 };
    const uint32_t stride = (uint32_t)f->size;
    const uint8_t *ip = f->idx ? (const uint8_t *)psp_mem_ptr(S.iaddr, count * ISZ[f->idx]) : NULL;
    if (f->idx && !ip) return 0;
    vk_frame_ready();
    /* The vertices the primitive names, each once. */
    static uint32_t index[65536];
    const uint64_t mi = med_now();
    uint32_t lo = 0xFFFFFFFFu, hi = 0;
#define P3D_INDICES(expr) for (uint32_t i = 0; i < count; i++) { const uint32_t n = (expr); index[i] = n; if (n < lo) lo = n; if (n > hi) hi = n; }
    if (f->idx == 1) { P3D_INDICES(ip[i]) }
    else if (f->idx == 2) { P3D_INDICES((uint32_t)rdu16(ip + i * 2)) }
    else if (f->idx == 3) { for (uint32_t i = 0; i < count; i++) { uint32_t n; memcpy(&n, ip + i * 4, 4); index[i] = n; if (n < lo) lo = n; if (n > hi) hi = n; } }
    else { P3D_INDICES(i) }
#undef P3D_INDICES
    g_med[MED_INDEX] += med_now() - mi;
    const uint32_t nv = hi - lo + 1;
    if (nv > 65535) return 0;
    const uint8_t *vp = (const uint8_t *)psp_mem_ptr(S.vaddr + lo * stride, nv * stride);
    if (!vp) return 0;
    if (P3.fr[G.fidx].vused + (VkDeviceSize)nv * sizeof(p3d_vert) > P3D_VB_BYTES ||
        P3.fr[G.fidx].iused + (VkDeviceSize)count * 6 > P3D_IB_BYTES ||
        P3.fr[G.fidx].uused + P3D_UB_STRIDE > P3D_UB_BYTES || P2.ndraws == P2D_MAX_DRAWS || g_ncmds == GL_MAX_CMDS)
        p2d_drain();

    p2d_draw d;
    memset(&d, 0, sizeof d);
    d.sx0 = c->sx0; d.sy0 = c->sy0; d.sx1 = c->sx1; d.sy1 = c->sy1;
    if (d.sx0 > d.sx1 || d.sy0 > d.sy1) return 1;
    d.wide = G.wide;
    p2d_key z = { 0, 0, 0, 0 };
    z.ztest = (uint8_t)c->ztest;
    if (z.ztest) {
        static const VkCompareOp ZF[8] = { VK_COMPARE_OP_NEVER, VK_COMPARE_OP_ALWAYS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_NOT_EQUAL,
            VK_COMPARE_OP_LESS, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_GREATER_OR_EQUAL };
        z.zfunc = (uint8_t)ZF[c->ztest_func & 7];
        z.zwrite = (uint8_t)c->zwrite;
    }
    p2df_state_t fs = p3d_fs;
    fs.key.ztest = z.ztest; fs.key.zfunc = z.zfunc; fs.key.zwrite = z.zwrite;
    float tsx = 1, tsy = 1;
    int textured = 0;
    if (c->textured) {
        const uint64_t mt = med_now();
        d.tex = p2d_texture(&c->tex, c, 1);
        g_med[MED_TEX] += med_now() - mt;
        textured = d.tex != 0;
        if (textured && c->tex.hd) { tsx = (float)c->tex.hd_w / (float)c->tex.w; tsy = (float)c->tex.hd_h / (float)c->tex.h; }
    }
    const uint32_t fbp = ((S.cmd[C_FBW] & 0xFF0000u) << 8) | S.cmd[C_FBP];
    gl_target *tg = gl_find_target(fbp, 1);
    if (!tg) return 1;
    tg->drawn_at = G.tick + 1;
    if (!g_cmds && !(g_cmds = (gl_cmd *)malloc(sizeof(gl_cmd) * GL_MAX_CMDS))) return 0;

    d.fast = 2; d.fkey = fs.key; d.fpc = fs.pc; memcpy(d.blendc, fs.blendc, sizeof d.blendc);
    if (textured) {
        const uint32_t tf = S.cmd[C_TEXFUNC];
        const int linear = G.smooth_tex || (S.cmd[C_TEXFILTER] & 0x101);
        d.fpc.tex[0] |= 1u | (((tf >> 8) & 1) ? 2u : 0u) | (c->nmip ? 2048u : linear ? 0u : 128u) | (((tf >> 16) & 1) ? 32u : 0u) |
                        ((tf & 7) > 4 ? 4u : (tf & 7)) << 8;
        d.fpc.tex[1] = S.cmd[C_TEXENVCOLOR] & 0xFFFFFFu;
        d.smp = (int)((S.cmd[C_TEXWRAP] & 1) | (((S.cmd[C_TEXWRAP] >> 8) & 1) << 1));
        if (c->nmip) d.smp = 16 + (d.smp | ((G.smooth_tex || c->linear) ? 4 : 0) | ((G.smooth_tex || c->min_linear) ? 8 : 0));
    }
    if (c->fog) { d.fpc.tex[0] |= 64u; d.fpc.atest[3] = c->fog_col; }

    const int over = c->blend && c->blend_a == 2 && c->blend_b == 3 && c->blend_eq == 0;
    if (c->dither && c->fb_fmt == 1 && (!c->blend || over))      /* as the GE's path (ge_vk.c) */
        for (int y = 0; y < 4; y++)
            d.fpc.dither[y] = (uint16_t)S.cmd[C_DITHER0 + y] | 0x10000u | (over ? 0x20000u : 0) | ((uint32_t)G.scale << 24);
    d.slot = G.fidx;
    p3d_vert *out = (p3d_vert *)((char *)P3.fr[G.fidx].vmap + P3.fr[G.fidx].vused);
    const uint64_t mr = med_now();
    static p3d_vert decoded[65536];             /* built here: the mapped memory is written once, in order */
    p3d_read(f, vp, stride, nv, sh, decoded);
    memcpy(out, decoded, (size_t)nv * sizeof *out);
    g_med[MED_VERTS] += med_now() - mr;
    d.first = (uint32_t)P3.fr[G.fidx].vused;
    const uint64_t mb = med_now();
    if (!p3d_same_inputs(f, sh, tsx, tsy) || !P3.fr[G.fidx].ub_ok) {
        p3d_fill((p3d_block *)((char *)P3.fr[G.fidx].umap + P3.fr[G.fidx].uused), f, sh, (G.wide - 480) / 2, tsx, tsy);
        P3.fr[G.fidx].ub_last = (uint32_t)P3.fr[G.fidx].uused;
        P3.fr[G.fidx].ub_ok = 1;
        P3.fr[G.fidx].uused += P3D_UB_STRIDE;
    }

    g_med[MED_BLOCK] += med_now() - mb;
    d.uoff = P3.fr[G.fidx].ub_last;
    const int fbo = (int)(tg - G.target) + 1;
    /* The strips of one model share every setting: they go to the GPU as one draw. Their indices
     * follow the previous ones and count from its first vertex. */
    p2d_draw *q = p3d_joinable(&d, fbo, nv);
    const uint32_t bias = (q ? (d.first - q->first) / (uint32_t)sizeof(p3d_vert) : 0u) - lo;
    uint16_t *ix = (uint16_t *)((char *)P3.fr[G.fidx].imap + P3.fr[G.fidx].iused);
    uint32_t m = 0;
    const uint32_t step = type == 3 ? 3 : 1;
    for (uint32_t i = 0; i + 2 < count; i += step) {
        const int odd = type == 4 && (i & 1);
        ix[m++] = (uint16_t)(index[i + (odd ? 1 : 0)] + bias);
        ix[m++] = (uint16_t)(index[i + (odd ? 0 : 1)] + bias);
        ix[m++] = (uint16_t)(index[i + 2] + bias);
    }
    d.count = m;
    d.ioff = (uint32_t)P3.fr[G.fidx].iused;
    P3.fr[G.fidx].vused += (VkDeviceSize)nv * sizeof(p3d_vert);
    P3.fr[G.fidx].iused += (VkDeviceSize)m * 2;
    P3.prims++;
    if (q) q->count += m;
    else p2d_append(&d, fbo);
    return 1;
}

static VkPipeline p3d_pipeline(const p2df_key *k) {
    for (int i = 0; i < P3.npipes; i++)
        if (!memcmp(&P3.pipes[i].key, k, sizeof *k)) return P3.pipes[i].pipe;
    if (P3.npipes == P2D_MAX_PIPES) return VK_NULL_HANDLE;
    VkVertexInputBindingDescription bd = { 0, sizeof(p3d_vert), VK_VERTEX_INPUT_RATE_VERTEX };
    const VkVertexInputAttributeDescription ad[6] = {
        { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(p3d_vert, x) }, { 1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(p3d_vert, u) },
        { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(p3d_vert, col) }, { 3, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(p3d_vert, n) },
        { 4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(p3d_vert, w) }, { 5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(p3d_vert, w) + 16 } };
    const VkPipeline p = p2df_make(k, P3.vs, P3.pl, &bd, ad, 6);
    if (p) { P3.pipes[P3.npipes].key = *k; P3.pipes[P3.npipes].pipe = p; P3.npipes++; }
    return p;
}
