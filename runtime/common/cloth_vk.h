/* The cloth on the GPU (shaders/cloth.comp), part of ge_vk.c.
 *
 * One storage buffer (the arena) holds what never changes of each cloth, the state of each player and,
 * per frame in flight, the poses of this frame's steps. The steps queued while drawing are recorded
 * ahead of the draws of the next flush; ge.vert (mode 2) adds the offsets they leave. */

#define GL_CLOTH_SLOTS   64
#define GL_CLOTH_SHAPES  256
#define GL_CLOTH_KEEP    (3u << 20)                 /* words: shapes and player states */
#define GL_CLOTH_FRAME   (1u << 19)                 /* words: the inputs of one frame */

typedef struct {
    uint32_t rest, skin, tri, tadj, edge, eadj, state, in_, nn, nt, ne, nbones, pass;
    float f, h, unit, speed, winding, damp, air[3], ph_buzz, ph_flap;
} cloth_pc;
typedef struct { cloth_pc pc; pes6_ge_cloth_plan plan; double time; uint32_t slot; } cloth_job;
typedef struct { uint64_t uid; uint32_t rest, skin, tri, tadj, edge, eadj, nn, nt, ne; } cloth_shape;

static VkBuffer g_cl_buf;
static VkDeviceMemory g_cl_mem;
static void *g_cl_map;
static VkDescriptorSetLayout g_cl_dsl;
static VkDescriptorSet g_cl_set;
static VkPipelineLayout g_cl_pl;
static VkPipeline g_cl_pipe;
static cloth_shape g_cl_shape[GL_CLOTH_SHAPES];
static struct { uint64_t uid; uint32_t state, shape; } g_cl_slot[GL_CLOTH_SLOTS];
static cloth_job g_cl_job[GL_CLOTH_SLOTS];
static uint32_t g_cl_nshapes, g_cl_njobs, g_cl_used, g_cl_in, g_cl_resets;

static int cloth_vk_init(void) {
    if (vk_make_buffer((VkDeviceSize)(GL_CLOTH_KEEP + VK_NFRAMES * GL_CLOTH_FRAME) * 4,
                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &g_cl_buf, &g_cl_mem, &g_cl_map) != 0) return -1;
    VkDescriptorSetLayoutBinding b = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = 1; li.pBindings = &b;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &li, NULL, &g_cl_dsl));
    VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(cloth_pc) };
    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount = 1; pli.pSetLayouts = &g_cl_dsl; pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pcr;
    VKOK(vkCreatePipelineLayout(G.dev, &pli, NULL, &g_cl_pl));
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool = G.dpool; ai.descriptorSetCount = 1; ai.pSetLayouts = &g_cl_dsl;
    VKOK(vkAllocateDescriptorSets(G.dev, &ai, &g_cl_set));
    VkDescriptorBufferInfo bi = { g_cl_buf, 0, VK_WHOLE_SIZE };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstSet = g_cl_set; w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo = &bi;
    vkUpdateDescriptorSets(G.dev, 1, &w, 0, NULL);
    VkShaderModuleCreateInfo mi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    mi.codeSize = sizeof cloth_comp_spv; mi.pCode = cloth_comp_spv;
    VkShaderModule cs;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &cs));
    VkComputePipelineCreateInfo ci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module = cs; ci.stage.pName = "main";
    ci.layout = g_cl_pl;
    if (!G.compute || vkCreateComputePipelines(G.dev, VK_NULL_HANDLE, 1, &ci, NULL, &g_cl_pipe) != VK_SUCCESS) {
        g_cl_pipe = VK_NULL_HANDLE;                  /* the CPU keeps doing the cloth */
        fprintf(stderr, "ge_vk: no compute pipeline: the cloth stays on the CPU\n");
    }
    vkDestroyShaderModule(G.dev, cs, NULL);
    g_cl_nshapes = g_cl_njobs = g_cl_used = g_cl_in = 0;
    memset(g_cl_slot, 0, sizeof g_cl_slot);
    return 0;
}

static float *cloth_words(uint32_t at) { return (float *)g_cl_map + at; }

/* starts[nn + 1], then the entries of each node in the order the CPU adds them */
static uint32_t cloth_adjacency(float *out, uint32_t nn, const uint32_t *item, uint32_t n, int per, int sign) {
    uint32_t *start = (uint32_t *)calloc(nn + 1, sizeof *start);
    uint32_t *at = (uint32_t *)calloc(nn + 1, sizeof *at);
    if (!start || !at) { free(start); free(at); return 0; }
    for (uint32_t i = 0; i < n * (uint32_t)per; i++) start[item[i] + 1]++;
    for (uint32_t i = 0; i < nn; i++) start[i + 1] += start[i];
    memcpy(at, start, (nn + 1) * sizeof *at);
    for (uint32_t i = 0; i <= nn; i++) out[i] = (float)start[i];
    for (uint32_t j = 0; j < n; j++)
        for (int k = 0; k < per; k++)
            out[nn + 1 + at[item[j * per + k]]++] =
                sign ? (k ? -(float)(j + 1) : (float)(j + 1)) : (float)j;
    free(start); free(at);
    return nn + 1 + n * (uint32_t)per;
}

/* 0 = no room or no pipeline; 1 = ready; 2 = ready but the player's state is new (start it over). */
static int cloth_vk_slot(uint32_t slot, const pes6_ge_cloth_shape *d) {
    if (!g_cl_pipe || slot >= GL_CLOTH_SLOTS) return 0;
    if (g_cl_slot[slot].uid == d->uid) return 1;
    const uint32_t stat = d->nn * 12 + d->nt * 3 + (d->nn + 1 + d->nt * 3) + d->ne * 2 + (d->nn + 1 + d->ne * 2);
    const uint32_t state = d->nn * 15 + d->nt * 3 + d->ne * 4;
    uint32_t s = 0;
    while (s < g_cl_nshapes && g_cl_shape[s].uid != d->uid) s++;
    const uint32_t need = state + (s == g_cl_nshapes ? stat : 0);
    if (g_cl_used + need > GL_CLOTH_KEEP || (s == g_cl_nshapes && s == GL_CLOTH_SHAPES)) {
        gl_flush();
        vkQueueWaitIdle(G.queue);
        memset(g_cl_slot, 0, sizeof g_cl_slot);
        g_cl_nshapes = g_cl_used = s = 0;
        fprintf(stderr, "ge_vk: cloth buffer full, started over (%u)\n", ++g_cl_resets);
        if (stat + state > GL_CLOTH_KEEP) return 0;
    }
    if (s == g_cl_nshapes) {
        cloth_shape *p = &g_cl_shape[s];
        uint32_t at = g_cl_used;
        p->uid = d->uid; p->nn = d->nn; p->nt = d->nt; p->ne = d->ne;
        p->rest = at; at += d->nn * 4;
        p->skin = at; at += d->nn * 8;
        p->tri = at; at += d->nt * 3;
        p->tadj = at; at += d->nn + 1 + d->nt * 3;
        p->edge = at; at += d->ne * 2;
        p->eadj = at; at += d->nn + 1 + d->ne * 2;
        for (uint32_t i = 0; i < d->nn; i++) {
            const uint32_t v = d->vert[i];
            float *o = cloth_words(p->rest + i * 4);
            memcpy(o, d->pos + 3 * (size_t)v, 3 * sizeof(float));
            o[3] = d->wt[i];
            float *k = cloth_words(p->skin + i * 8);
            for (int j = 0; j < 4; j++) {
                k[j] = (float)d->joints[4 * (size_t)v + j];
                k[4 + j] = (float)d->weights[4 * (size_t)v + j];
            }
        }
        for (uint32_t i = 0; i < d->nt * 3; i++) cloth_words(p->tri)[i] = (float)d->tri[i];
        for (uint32_t i = 0; i < d->ne * 2; i++) cloth_words(p->edge)[i] = (float)d->edge[i];
        if (!cloth_adjacency(cloth_words(p->tadj), d->nn, d->tri, d->nt, 3, 0) ||
            !cloth_adjacency(cloth_words(p->eadj), d->nn, d->edge, d->ne, 2, 1)) return 0;
        g_cl_used = at;
        g_cl_nshapes++;
        if (g_cl_nshapes == 1 && !g_cl_resets) fprintf(stderr, "ge_vk: cloth on the GPU (%u nodes)\n", d->nn);
    }
    g_cl_slot[slot].uid = d->uid;
    g_cl_slot[slot].shape = s;
    g_cl_slot[slot].state = g_cl_used;
    memset(cloth_words(g_cl_used), 0, (size_t)state * 4);        /* offsets start at rest */
    g_cl_used += state;
    return 2;
}

/* Queue one step of a slot made ready by cloth_vk_slot. */
static void cloth_vk_step(uint32_t slot, const pes6_ge_cloth_plan *plan, const float *from, const float *to,
                          const float *acc, const float *pose, uint32_t nbones) {
    if (slot >= GL_CLOTH_SLOTS || !g_cl_slot[slot].uid) return;
    for (uint32_t i = 0; i < g_cl_njobs; i++)                     /* a slot steps once per submission */
        if (g_cl_job[i].slot == slot) { gl_flush(); break; }
    const cloth_shape *s = &g_cl_shape[g_cl_slot[slot].shape];
    vk_frame_ready();                                             /* this frame's region is free */
    const uint32_t words = s->nn * 9 + nbones * 16;
    if (words > GL_CLOTH_FRAME) return;
    if (g_cl_in + words > GL_CLOTH_FRAME) {
        gl_flush();
        vkQueueWaitIdle(G.queue);
        g_cl_in = 0;
    }
    const uint32_t in = GL_CLOTH_KEEP + (uint32_t)G.fidx * GL_CLOTH_FRAME + g_cl_in;
    g_cl_in += words;
    memcpy(cloth_words(in), from, (size_t)s->nn * 12);
    memcpy(cloth_words(in + s->nn * 3), to, (size_t)s->nn * 12);
    memcpy(cloth_words(in + s->nn * 6), acc, (size_t)s->nn * 12);
    memcpy(cloth_words(in + s->nn * 9), pose, (size_t)nbones * 64);
    cloth_job *j = &g_cl_job[g_cl_njobs++];
    memset(j, 0, sizeof *j);
    j->slot = slot;
    j->plan = *plan;
    j->time = plan->time0;
    j->pc = (cloth_pc){ .rest = s->rest, .skin = s->skin, .tri = s->tri, .tadj = s->tadj, .edge = s->edge,
                        .eadj = s->eadj, .state = g_cl_slot[slot].state, .in_ = in, .nn = s->nn, .nt = s->nt,
                        .ne = s->ne, .nbones = nbones };
}

/* Where a slot's offsets are in the arena (words), 0 if it has none. */
static uint32_t cloth_vk_offsets(uint32_t slot) {
    if (slot >= GL_CLOTH_SLOTS || !g_cl_slot[slot].uid) return 0;
    const cloth_shape *s = &g_cl_shape[g_cl_slot[slot].shape];
    return g_cl_slot[slot].state + s->nn * 12 + s->nt * 3 + s->ne * 4;
}

static void cloth_barrier(VkCommandBuffer cb, VkPipelineStageFlags from, VkPipelineStageFlags to) {
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cb, from, to, 0, 1, &mb, 0, NULL, 0, NULL);
}

static void cloth_dispatch(VkCommandBuffer cb, cloth_job *j, uint32_t pass, uint32_t n) {
    j->pc.pass = pass;
    vkCmdPushConstants(cb, g_cl_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof j->pc, &j->pc);
    vkCmdDispatch(cb, (n + 63) / 64, 1, 1);
}

/* The queued steps, all players side by side: one barrier per pass, not per player. */
static void cloth_vk_record(VkCommandBuffer cb) {
    if (!g_cl_njobs) return;
    const VkPipelineStageFlags cs = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    cloth_barrier(cb, cs | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, cs);     /* the last frame is done with it */
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_cl_pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_cl_pl, 0, 1, &g_cl_set, 0, NULL);
    int steps = 0;
    for (uint32_t i = 0; i < g_cl_njobs; i++) {
        cloth_job *j = &g_cl_job[i];
        if (j->plan.steps > steps) steps = j->plan.steps;
        j->pc.unit = j->plan.unit;
        if (j->plan.reset) cloth_dispatch(cb, j, 5, j->pc.nn);
    }
    cloth_barrier(cb, cs, cs);
    for (int k = 1; k <= steps; k++) {
        for (uint32_t i = 0; i < g_cl_njobs; i++) {
            cloth_job *j = &g_cl_job[i];
            const pes6_ge_cloth_plan *p = &j->plan;
            if (k > p->steps) continue;
            j->pc.h = p->h;
            j->pc.winding = p->winding;
            j->pc.damp = p->reset ? 0.85f : 1.0f;
            j->pc.f = p->reset ? 1.0f : (float)k / (float)p->steps;
            j->pc.speed = p->reset ? 0.0f : p->speed;
            for (int a = 0; a < 3; a++) j->pc.air[a] = p->reset ? 0.0f : p->air[a];
            if (!p->reset) j->time += p->h;
            const double t = p->reset ? 0.0 : (double)(float)fmod(j->time, 3600.0), turn = 6.283185307179586;
            j->pc.ph_buzz = (float)fmod(17.0 * t, turn);
            j->pc.ph_flap = (float)fmod(turn * 3.2 * t, turn);
        }
        for (int pass = 0; pass <= 10; pass++) {         /* 0, 1, (2, 3) x 4, 4 */
            const uint32_t what = pass < 2 ? (uint32_t)pass : pass == 10 ? 4u : 2u + (uint32_t)(pass & 1);
            for (uint32_t i = 0; i < g_cl_njobs; i++) {
                cloth_job *j = &g_cl_job[i];
                if (k > j->plan.steps) continue;
                const uint32_t n = what == 0 ? (j->pc.nt > j->pc.ne ? j->pc.nt : j->pc.ne)
                                 : what == 2 ? j->pc.ne : j->pc.nn;
                cloth_dispatch(cb, j, what, n);
            }
            cloth_barrier(cb, cs, cs);
        }
    }
    for (uint32_t i = 0; i < g_cl_njobs; i++) cloth_dispatch(cb, &g_cl_job[i], 6, g_cl_job[i].pc.nn);
    cloth_barrier(cb, cs, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT);
    g_cl_njobs = 0;
}
