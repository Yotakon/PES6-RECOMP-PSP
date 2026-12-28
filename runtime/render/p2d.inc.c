/* PES6PORT — capa 2D de P6VK en el motor (incluido por render.c). Segundo subpase con el color
 * tambien como input attachment: el fragment shader hace la etapa de pixel del GE (shaders/p2d.frag). */
#define P2D_SLOTS 4
#define P2D_MAXV  (1u << 19)

static void p2d_destroy(render_engine *e) {
    for (int i = 0; i < 128; i++) if (e->p2d_pipe[i]) p_vkDestroyPipeline(e->dev, e->p2d_pipe[i], NULL);
    if (e->p2d_pl) p_vkDestroyPipelineLayout(e->dev, e->p2d_pl, NULL);
    if (e->xf_vs) p_vkDestroyShaderModule(e->dev, e->xf_vs, NULL);
    if (e->xf_dpool) p_vkDestroyDescriptorPool(e->dev, e->xf_dpool, NULL);
    if (e->xf_dsl) p_vkDestroyDescriptorSetLayout(e->dev, e->xf_dsl, NULL);
    free_buffer(e, &e->xf_vbuf, &e->xf_vmem);
    free_buffer(e, &e->xf_ibuf, &e->xf_imem);
    free_buffer(e, &e->xf_ubuf, &e->xf_umem);
    if (e->p2d_vs) p_vkDestroyShaderModule(e->dev, e->p2d_vs, NULL);
    if (e->p2d_fs) p_vkDestroyShaderModule(e->dev, e->p2d_fs, NULL);
    if (e->p2d_dpool) p_vkDestroyDescriptorPool(e->dev, e->p2d_dpool, NULL);
    if (e->p2d_dsl) p_vkDestroyDescriptorSetLayout(e->dev, e->p2d_dsl, NULL);
    if (e->rp_keep) p_vkDestroyRenderPass(e->dev, e->rp_keep, NULL);
    free_buffer(e, &e->p2d_vbuf, &e->p2d_vmem);
    for (int i = 0; i < P2D_SLOTS; i++) {
        if (e->p2d_slot_view[i]) free_image(e, &e->p2d_slot_img[i], &e->p2d_slot_mem[i], &e->p2d_slot_view[i]);
    }
}

static int p2d_init(render_engine *e, char *err, size_t errlen) {
    VkResult r;
    VkDescriptorSetLayoutBinding bind = { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT,
                                          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayoutCreateInfo dli = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                            .bindingCount = 1, .pBindings = &bind };
    r = p_vkCreateDescriptorSetLayout(e->dev, &dli, NULL, &e->p2d_dsl);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: descriptor layout (%d)", (int)r);
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1 };
    VkDescriptorPoolCreateInfo dpi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                       .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps };
    r = p_vkCreateDescriptorPool(e->dev, &dpi, NULL, &e->p2d_dpool);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: descriptor pool (%d)", (int)r);
    VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                       .descriptorPool = e->p2d_dpool, .descriptorSetCount = 1,
                                       .pSetLayouts = &e->p2d_dsl };
    r = p_vkAllocateDescriptorSets(e->dev, &ai, &e->p2d_set);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: descriptor set (%d)", (int)r);
    VkDescriptorImageInfo di = { .imageView = e->color_view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL };
    VkWriteDescriptorSet wr = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = e->p2d_set,
                                .descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT,
                                .descriptorCount = 1, .pImageInfo = &di };
    p_vkUpdateDescriptorSets(e->dev, 1, &wr, 0, NULL);
    /* geometria en la GPU: el bloque de cada dibujo, en un buffer uniforme con desplazamiento */
    VkDescriptorSetLayoutBinding ub = { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                                        .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_VERTEX_BIT };
    dli.pBindings = &ub;
    r = p_vkCreateDescriptorSetLayout(e->dev, &dli, NULL, &e->xf_dsl);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: descriptor layout xf (%d)", (int)r);
    VkDescriptorPoolSize us = { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1 };
    dpi.pPoolSizes = &us;
    r = p_vkCreateDescriptorPool(e->dev, &dpi, NULL, &e->xf_dpool);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: descriptor pool xf (%d)", (int)r);
    ai.descriptorPool = e->xf_dpool; ai.pSetLayouts = &e->xf_dsl;
    r = p_vkAllocateDescriptorSets(e->dev, &ai, &e->xf_set);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: descriptor set xf (%d)", (int)r);
    const VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    if (make_buffer(e, (VkDeviceSize)P2D_MAXXV * sizeof(render_p2d_xvert), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    host, &e->xf_vbuf, &e->xf_vmem, &e->xf_vmap, err, errlen) != 0) return -1;
    if (make_buffer(e, (VkDeviceSize)P2D_MAXXI * 4u, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                    host, &e->xf_ibuf, &e->xf_imem, &e->xf_imap, err, errlen) != 0) return -1;
    if (make_buffer(e, (VkDeviceSize)P2D_MAXBLK * P2D_XF_STRIDE, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                    host, &e->xf_ubuf, &e->xf_umem, &e->xf_umap, err, errlen) != 0) return -1;
    VkDescriptorBufferInfo ubi = { e->xf_ubuf, 0, P2D_XF_FLOATS * sizeof(float) };
    VkWriteDescriptorSet uw = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = e->xf_set,
                                .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                                .descriptorCount = 1, .pBufferInfo = &ubi };
    p_vkUpdateDescriptorSets(e->dev, 1, &uw, 0, NULL);
    VkDescriptorSetLayout sets[3] = { e->dsl2d, e->p2d_dsl, e->xf_dsl };
    VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT, .offset = 0,
                                .size = sizeof(render_p2d_state) + 16 };
    VkPipelineLayoutCreateInfo pli = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                       .setLayoutCount = 3, .pSetLayouts = sets,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    r = p_vkCreatePipelineLayout(e->dev, &pli, NULL, &e->p2d_pl);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: pipeline layout (%d)", (int)r);
    VkShaderModuleCreateInfo vmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                     .codeSize = sizeof render_p2d_vert_spv, .pCode = render_p2d_vert_spv };
    r = p_vkCreateShaderModule(e->dev, &vmi, NULL, &e->p2d_vs);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: shader vert (%d)", (int)r);
    vmi.codeSize = sizeof render_p2d_xf_vert_spv; vmi.pCode = render_p2d_xf_vert_spv;
    r = p_vkCreateShaderModule(e->dev, &vmi, NULL, &e->xf_vs);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: shader xf (%d)", (int)r);
    vmi.codeSize = sizeof render_p2d_frag_spv; vmi.pCode = render_p2d_frag_spv;
    r = p_vkCreateShaderModule(e->dev, &vmi, NULL, &e->p2d_fs);
    if (r != VK_SUCCESS) return fail(err, errlen, "p2d: shader frag (%d)", (int)r);
    if (make_buffer(e, (VkDeviceSize)P2D_MAXV * sizeof(render_p2d_vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &e->p2d_vbuf, &e->p2d_vmem, &e->p2d_vmap, err, errlen) != 0) return -1;
    return 0;
}

/* Una tuberia por prueba de profundidad (8), escritura (2), conservar el alfa (2), mezcla (2) y
 * geometria en la GPU (2). */
static VkPipeline p2d_pipeline(render_engine *e, int zfunc, int zwrite, int keep_alpha, int hw, int xf) {
    VkPipeline *slot = &e->p2d_pipe[(zfunc & 7) * 2 + (zwrite ? 1 : 0) + (keep_alpha ? 16 : 0) + (hw ? 32 : 0) +
                                    (xf ? 64 : 0)];
    if (*slot) return *slot;
    /* la z de recorte esta invertida (1 - z/65535): las comparaciones de orden se dan la vuelta */
    static const VkCompareOp OP[8] = { VK_COMPARE_OP_NEVER, VK_COMPARE_OP_ALWAYS, VK_COMPARE_OP_EQUAL,
        VK_COMPARE_OP_NOT_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_GREATER_OR_EQUAL,
        VK_COMPARE_OP_LESS, VK_COMPARE_OP_LESS_OR_EQUAL };
    VkPipelineShaderStageCreateInfo st[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
          .module = xf ? e->xf_vs : e->p2d_vs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
          .module = e->p2d_fs, .pName = "main" } };
    VkVertexInputBindingDescription vb = { 0, sizeof(render_p2d_vertex), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription va[4] = {
        { 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(render_p2d_vertex, x) },
        { 1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(render_p2d_vertex, u) },
        { 2, 0, VK_FORMAT_R32_SFLOAT, offsetof(render_p2d_vertex, fog) },
        { 3, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(render_p2d_vertex, col) } };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &vb,
        .vertexAttributeDescriptionCount = 4, .pVertexAttributeDescriptions = va };
    VkVertexInputBindingDescription xb = { 0, sizeof(render_p2d_xvert), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription xa[6] = {
        { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(render_p2d_xvert, pos) },
        { 1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(render_p2d_xvert, uv) },
        { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(render_p2d_xvert, col) },
        { 3, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(render_p2d_xvert, wt) },
        { 4, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(render_p2d_xvert, wt) + 4 },
        { 5, 0, VK_FORMAT_R16G16B16A16_SNORM, offsetof(render_p2d_xvert, nrm) } };
    if (xf) {
        vi.pVertexBindingDescriptions = &xb;
        vi.vertexAttributeDescriptionCount = 6; vi.pVertexAttributeDescriptions = xa;
    }
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineDepthStencilStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_TRUE, .depthWriteEnable = zwrite ? VK_TRUE : VK_FALSE, .depthCompareOp = OP[zfunc & 7] };
    VkPipelineColorBlendAttachmentState ba = { .colorWriteMask = keep_alpha ? 7 : 15 };
    if (hw) {                                    /* el alfa del destino (stencil) no cambia */
        ba.blendEnable = VK_TRUE;
        ba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    }
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &ba };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
        .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms,
        .pDepthStencilState = &ds, .pColorBlendState = &cb, .pDynamicState = &dy,
        .layout = e->p2d_pl, .renderPass = e->rp, .subpass = 1 };
    if (p_vkCreateGraphicsPipelines(e->dev, VK_NULL_HANDLE, 1, &pci, NULL, slot) != VK_SUCCESS) *slot = VK_NULL_HANDLE;
    return *slot;
}

void render_engine_set_p2d(render_engine *e, const render_p2d_batch *b, uint32_t n, int slot, float wide_pad) {
    if (!e) return;
    e->p2d = n ? b : NULL;
    e->np2d = b ? n : 0;
    e->p2d_target = slot >= 0 && slot < P2D_SLOTS ? slot : -1;
    e->p2d_pad = wide_pad;
}

int render_engine_p2d_ready(const render_engine *e, int slot) {
    return e && slot >= 0 && slot < P2D_SLOTS && e->p2d_valid[slot];
}

/* Copia entre el color del motor (en TRANSFER_SRC) y el guardado de un framebuffer PSP. */
static void p2d_copy(render_engine *e, VkImage from, VkImage to, int to_was_valid) {
    img_barrier(e->cmd, to, VK_IMAGE_ASPECT_COLOR_BIT,
                to_was_valid ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageCopy c = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                      .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                      .extent = { (uint32_t)e->width, (uint32_t)e->height, 1 } };
    p_vkCmdCopyImage(e->cmd, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    img_barrier(e->cmd, to, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
}

/* Segundo subpase (ya iniciado). */
static void p2d_draw(render_engine *e) {
    if (!e->np2d) return;
    render_p2d_vertex *dst = (render_p2d_vertex *)e->p2d_vmap;
    VkDeviceSize off0 = 0;
    p_vkCmdBindVertexBuffers(e->cmd, 0, 1, &e->p2d_vbuf, &off0);
    p_vkCmdBindDescriptorSets(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->p2d_pl, 1, 1, &e->p2d_set, 0, NULL);
    float geo[4] = { (float)e->width / (480.0f + 2.0f * e->p2d_pad), (float)e->height / 272.0f,
                     e->p2d_pad, (float)e->height };
    p_vkCmdPushConstants(e->cmd, e->p2d_pl, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(render_p2d_state), 16, geo);
    VkPipeline cur = VK_NULL_HANDLE;
    uint32_t at = 0, xv = 0, xi = 0, nblk = 0;
    const float *last_block = NULL;
    int barrier = 0, bound_xf = 0;
    for (uint32_t i = 0; i < e->np2d; i++) {
        const render_p2d_batch *b = &e->p2d[i];
        barrier |= b->barrier;
        const int xf = b->xv != NULL;
        if (b->count < 3 || b->sc_w <= 0 || b->sc_h <= 0) continue;
        if (xf ? b->nxv > P2D_MAXXV - xv || b->count > P2D_MAXXI - xi || (b->block != last_block && nblk >= P2D_MAXBLK)
               : b->count > P2D_MAXV - at) continue;
        const VkPipeline want = p2d_pipeline(e, b->zfunc, b->zwrite, (b->st.tp[1] & P2D_KEEP_ALPHA) != 0,
                                             (b->st.tp[1] & P2D_HW_BLEND) != 0, xf);
        if (!want) continue;
        if (xf) {
            memcpy((render_p2d_xvert *)e->xf_vmap + xv, b->xv, (size_t)b->nxv * sizeof *b->xv);
            memcpy((uint32_t *)e->xf_imap + xi, b->idx, (size_t)b->count * 4u);
            if (b->block != last_block) {
                memcpy((uint8_t *)e->xf_umap + (size_t)nblk * P2D_XF_STRIDE, b->block,
                       P2D_XF_FLOATS * sizeof(float));
                last_block = b->block; nblk++;
            }
        } else {
            memcpy(dst + at, b->verts, (size_t)b->count * sizeof *dst);
        }
        /* p6vk2d.c marca donde una lectura del destino pisa algo aun sin barrera */
        if (barrier) {
            barrier = 0;
            VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                                   .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                   .dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT };
            p_vkCmdPipelineBarrier(e->cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_DEPENDENCY_BY_REGION_BIT,
                                   1, &mb, 0, NULL, 0, NULL);
        }
        if (want != cur) { p_vkCmdBindPipeline(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, want); cur = want; }
        const VkDescriptorSet set = b->tex ? b->tex->set2d : e->white.set2d;
        p_vkCmdBindDescriptorSets(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->p2d_pl, 0, 1, &set, 0, NULL);
        p_vkCmdPushConstants(e->cmd, e->p2d_pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof b->st, &b->st);
        VkRect2D sc = { { b->sc_x, b->sc_y }, { (uint32_t)b->sc_w, (uint32_t)b->sc_h } };
        p_vkCmdSetScissor(e->cmd, 0, 1, &sc);
        if (xf != bound_xf) {
            p_vkCmdBindVertexBuffers(e->cmd, 0, 1, xf ? &e->xf_vbuf : &e->p2d_vbuf, &off0);
            if (xf) p_vkCmdBindIndexBuffer(e->cmd, e->xf_ibuf, 0, VK_INDEX_TYPE_UINT32);
            bound_xf = xf;
        }
        if (xf) {
            const uint32_t dyn = (nblk - 1) * P2D_XF_STRIDE;
            p_vkCmdBindDescriptorSets(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->p2d_pl, 2, 1, &e->xf_set, 1, &dyn);
            p_vkCmdDrawIndexed(e->cmd, b->count, 1, xi, (int32_t)xv, 0);
            xi += b->count; xv += b->nxv;
        } else {
            p_vkCmdDraw(e->cmd, b->count, 1, at, 0);
            at += b->count;
        }
        e->draws++;
    }
}
