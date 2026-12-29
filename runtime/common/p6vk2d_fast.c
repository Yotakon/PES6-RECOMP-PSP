/* P6VK 2D, native path (included by p6vk2d.c): the through-mode primitives drawn with the GPU's own
 * triangles, samplers, blending, write masks and depth test. A state the GPU cannot express returns 0
 * from p2df_state and is drawn by the exact shader (p2d.frag). PES6_P6VK=exact draws all with it. */

typedef struct { float x, y, z, u, v, rect[4]; uint32_t col; } p2df_vert;
typedef struct { p2df_key key; p2df_pc pc; float blendc[4]; int smp; } p2df_state_t;

static struct {
    int on;
    VkDescriptorSetLayout dsl_smp;
    VkPipelineLayout pl;
    VkShaderModule vs, fs;
    VkSampler smp[4];
    VkDescriptorSet smp_set[4];
    struct { p2df_key key; VkPipeline pipe; } pipes[P2D_MAX_PIPES];
    int npipes;
    uint64_t native, exact;
} PF;

static void p2df_report(void) {
    if (PF.native + PF.exact)
        fprintf(stderr, "p6vk2d: %llu primitives native, %llu exact\n", (unsigned long long)PF.native, (unsigned long long)PF.exact);
}

static int p2df_init(void) {
    const char *e = getenv("PES6_P6VK");
    if (e && !strcmp(e, "exact")) return 0;
    VkDescriptorSetLayoutBinding b = { 0, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = 1; li.pBindings = &b;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &li, NULL, &PF.dsl_smp));
    const VkDescriptorSetLayout sets[2] = { P2.dsl, PF.dsl_smp };
    VkPushConstantRange pr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p2df_pc) };
    VkPipelineLayoutCreateInfo pl = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pl.setLayoutCount = 2; pl.pSetLayouts = sets; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pr;
    VKOK(vkCreatePipelineLayout(G.dev, &pl, NULL, &PF.pl));
    VkShaderModuleCreateInfo mi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    mi.codeSize = sizeof p2df_vert_spv; mi.pCode = p2df_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &PF.vs));
    mi.codeSize = sizeof p2df_frag_spv; mi.pCode = p2df_frag_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &PF.fs));
    for (int i = 0; i < 4; i++) {               /* bit 0: clamp u, bit 1: clamp v */
        VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = (i & 1) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeV = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VKOK(vkCreateSampler(G.dev, &si, NULL, &PF.smp[i]));
        VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = P2.pool; ai.descriptorSetCount = 1; ai.pSetLayouts = &PF.dsl_smp;
        VKOK(vkAllocateDescriptorSets(G.dev, &ai, &PF.smp_set[i]));
        VkDescriptorImageInfo di = { PF.smp[i], VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
        VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        w.dstSet = PF.smp_set[i]; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; w.pImageInfo = &di;
        vkUpdateDescriptorSets(G.dev, 1, &w, 0, NULL);
    }
    atexit(p2df_report);
    PF.on = 1;
    return 0;
}

/* The registers' blend, mask, depth and alpha test as fixed-function state. 0: not expressible. */
static int p2df_state(p2df_state_t *o, int clear, int clear_bits, int fbfmt, const p2d_key *z) {
    memset(o, 0, sizeof *o);
    o->key.ztest = z->ztest; o->key.zfunc = z->zfunc; o->key.zwrite = z->zwrite;
    const uint32_t mr = S.cmd[C_MASKRGB] & 0xFFFFFFu, ma = S.cmd[C_MASKALPHA] & 0xFFu;
    for (int ch = 0; ch < 3; ch++) {            /* the GPU masks whole channels only */
        const uint32_t m = (mr >> (ch * 8)) & 0xFF;
        if (m != 0 && m != 0xFF) return 0;
        if (!m && (!clear || (clear_bits & 1))) o->key.mask |= (uint8_t)(1 << ch);
    }
    if (clear) {
        if (ma != 0 && ma != 0xFF) return 0;
        if ((clear_bits & 2) && !ma) o->key.mask |= VK_COLOR_COMPONENT_A_BIT;
        return 1;                               /* the destination's alpha is kept in all other draws */
    }
    if (S.cmd[C_ATESTENABLE] & 1) {
        o->pc.tex[0] |= 16u;
        o->pc.atest[0] = S.cmd[C_ALPHATEST] & 7;
        o->pc.atest[1] = (S.cmd[C_ALPHATEST] >> 8) & 0xFF;
        o->pc.atest[2] = (S.cmd[C_ALPHATEST] >> 16) & 0xFF;
    }
    if (!(S.cmd[C_BLENDENABLE] & 1)) return 1;
    const uint32_t mode = S.cmd[C_BLENDMODE], sa = mode & 15, sb = (mode >> 4) & 15, eq = (mode >> 8) & 7;
    static const VkBlendOp OP[5] = { VK_BLEND_OP_ADD, VK_BLEND_OP_SUBTRACT, VK_BLEND_OP_REVERSE_SUBTRACT, VK_BLEND_OP_MIN, VK_BLEND_OP_MAX };
    if (eq > 4) return 0;                       /* absolute difference */
    o->key.blend = 1; o->key.op = (uint8_t)OP[eq];
    o->key.src = o->key.dst = VK_BLEND_FACTOR_ONE;
    if (eq >= 3) return 1;                      /* min and max take no factors */
    const uint32_t fa = S.cmd[C_BLENDFIXA] & 0xFFFFFFu, fb = S.cmd[C_BLENDFIXB] & 0xFFFFFFu;
    const int noa = fbfmt == 0;                 /* a 565 buffer's alpha reads as 0 */
    int f;
    switch (sa) {
    case 0: f = VK_BLEND_FACTOR_DST_COLOR; break;
    case 1: f = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR; break;
    case 2: case 3: case 6: f = VK_BLEND_FACTOR_ONE; o->pc.tex[2] = sa; break;
    case 4: f = noa ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_DST_ALPHA; break;
    case 5: f = noa ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA; break;
    case 7: return 0;
    case 8: if (!noa) return 0; f = VK_BLEND_FACTOR_ZERO; break;
    case 9: if (!noa) return 0; f = VK_BLEND_FACTOR_ONE; break;
    default:
        f = fa ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ZERO;
        if (fa && fa != 0xFFFFFFu) { o->pc.tex[2] = 10; o->pc.tex[3] = fa; }
    }
    o->key.src = (uint8_t)f;
    switch (sb) {
    case 0: case 1:                             /* the source's colour, before its own factor */
        if (o->pc.tex[2]) return 0;
        f = sb ? VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR : VK_BLEND_FACTOR_SRC_COLOR; break;
    case 2: f = VK_BLEND_FACTOR_SRC_ALPHA; break;
    case 3: f = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; break;
    case 4: f = noa ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_DST_ALPHA; break;
    case 5: f = noa ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA; break;
    case 6: case 7: return 0;                   /* doubled source alpha leaves 0..1 */
    case 8: if (!noa) return 0; f = VK_BLEND_FACTOR_ZERO; break;
    case 9: if (!noa) return 0; f = VK_BLEND_FACTOR_ONE; break;
    default:
        if (!fb) f = VK_BLEND_FACTOR_ZERO;
        else if (fb == 0xFFFFFFu) f = VK_BLEND_FACTOR_ONE;
        else {
            f = VK_BLEND_FACTOR_CONSTANT_COLOR;
            for (int ch = 0; ch < 3; ch++) o->blendc[ch] = (float)((fb >> (ch * 8)) & 0xFF) / 255.0f;
        }
    }
    o->key.dst = (uint8_t)f;
    return 1;
}

static void p2df_put(p2df_vert *o, const p2d_vert *s, float x, float y, float u, float v, const float rect[4], uint32_t col, float z) {
    o->x = x; o->y = y; o->u = u; o->v = v; o->col = col;
    o->z = !(z > 0) ? 0.0f : z > 65535.0f ? 1.0f : z / 65535.0f;
    memcpy(o->rect, rect, sizeof o->rect);
    (void)s;
}

/* The primitives' triangle list (p2d_prim's `tri`) as native vertices. Returns how many. */
static uint32_t p2df_build(const p2d_vert *tri, uint32_t nv, uint32_t type, int flat, p2df_vert *out) {
    static const float ALL[4] = { -1e9f, -1e9f, 1e9f, 1e9f };
    uint32_t n = 0;
    if (type != 6) {
        for (uint32_t i = 0; i + 2 < nv; i += 3)
            for (int k = 0; k < 3; k++) {
                const p2d_vert *a = &tri[i + k];
                p2df_put(&out[n++], a, a->x, a->y, a->u, a->v, ALL, flat ? tri[i + 2].col : a->col, a->z);
            }
        return n;
    }
    for (uint32_t i = 0; i + 1 < nv; i += 2) {  /* a sprite: two corners, the second's colour and depth */
        const p2d_vert *a = &tri[i], *b = &tri[i + 1];
        if (a->x == b->x || a->y == b->y) continue;
        const float u0 = a->u < b->u ? a->u : b->u, u1 = a->u < b->u ? b->u : a->u;
        const float v0 = a->v < b->v ? a->v : b->v, v1 = a->v < b->v ? b->v : a->v;
        const float rect[4] = { u0 + 0.5f, v0 + 0.5f, u1 - 0.5f > u0 + 0.5f ? u1 - 0.5f : u0 + 0.5f,
                                v1 - 0.5f > v0 + 0.5f ? v1 - 0.5f : v0 + 0.5f };
        /* Corners given from the other diagonal turn the texture a quarter turn, as the GE does. */
        const int swap = (a->x < b->x) != (a->y < b->y);
        static const int Q[6][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
        for (int k = 0; k < 6; k++) {
            const int xs = Q[k][0], ys = Q[k][1];
            p2df_put(&out[n++], a, xs ? b->x : a->x, ys ? b->y : a->y, (swap ? ys : xs) ? b->u : a->u,
                     (swap ? xs : ys) ? b->v : a->v, rect, b->col, b->z);
        }
    }
    return n;
}

static VkPipeline p2df_make(const p2df_key *k, VkShaderModule vs, VkPipelineLayout layout, const VkVertexInputBindingDescription *bd,
                            const VkVertexInputAttributeDescription *ad, uint32_t nad) {
    VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = PF.fs; st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = bd;
    vi.vertexAttributeDescriptionCount = nad; vi.pVertexAttributeDescriptions = ad;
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
    ba.colorWriteMask = k->mask;
    ba.blendEnable = k->blend;
    ba.srcColorBlendFactor = (VkBlendFactor)k->src; ba.dstColorBlendFactor = (VkBlendFactor)k->dst; ba.colorBlendOp = (VkBlendOp)k->op;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; ba.alphaBlendOp = VK_BLEND_OP_ADD;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1; cb.pAttachments = &ba;
    VkDynamicState dyn[3] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 3; dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vi; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms; pi.pDepthStencilState = &ds; pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy; pi.layout = layout; pi.renderPass = G.rp;
    VkPipeline p;
    if (vkCreateGraphicsPipelines(G.dev, G.pcache, 1, &pi, NULL, &p) != VK_SUCCESS) {
        fprintf(stderr, "p6vk2d: pipeline creation failed\n");
        return VK_NULL_HANDLE;
    }
    return p;
}

static VkPipeline p2df_pipeline(const p2df_key *k) {
    for (int i = 0; i < PF.npipes; i++)
        if (!memcmp(&PF.pipes[i].key, k, sizeof *k)) return PF.pipes[i].pipe;
    if (PF.npipes == P2D_MAX_PIPES) return VK_NULL_HANDLE;
    VkVertexInputBindingDescription bd = { 0, sizeof(p2df_vert), VK_VERTEX_INPUT_RATE_VERTEX };
    const VkVertexInputAttributeDescription ad[4] = {
        { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(p2df_vert, x) }, { 1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(p2df_vert, u) },
        { 2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(p2df_vert, rect) }, { 3, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(p2df_vert, col) } };
    const VkPipeline p = p2df_make(k, PF.vs, PF.pl, &bd, ad, 4);
    if (p) { PF.pipes[PF.npipes].key = *k; PF.pipes[PF.npipes].pipe = p; PF.npipes++; }
    return p;
}
