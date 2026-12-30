/* PES6_VK_PERF=1 (o =N: ventana de N cuadros; 300 por defecto): GPU con timestamps fuera de cada render pass,
 * CPU de grabacion y contadores por cuadro, una linea [vkperf] por ventana. Incluido por ge_vk.c.
 * Los timestamps separan CPU de GPU; no separan ancho de banda de ALU/overdraw: para eso se compara la misma
 * escena a otra resolucion interna o se usa Snapdragon Profiler. */
#define PERF_PAIRS 64                        /* render passes (y el envio de presentacion) por cuadro */
#define PERF_MAXWIN 1800
static struct {
    int on, win, n;                          /* n: cuadros en la ventana */
    VkQueryPool pool[VK_NFRAMES];
    int used[VK_NFRAMES], open;              /* pares escritos por ranura; par abierto o -1 */
    uint64_t mask;
    double period;                           /* ns por tick */
    float gpu[PERF_MAXWIN], rec[PERF_MAXWIN];
    double rec_ns;                           /* CPU del cuadro en curso: copia + grabacion + envio */
    unsigned passes, load_col, load_z, store_z, pipes, sets, lost;
    uint64_t draws0, gpu_wait0, screen_wait0;
    unsigned idle0;
} VKP = { .open = -1 };

static void perf_init(uint32_t valid_bits, float period) {
    const char *e = getenv("PES6_VK_PERF");
    if (!e || !*e || *e == '0') return;
    if (!valid_bits || period <= 0.0f) { fprintf(stderr, "[vkperf] la GPU no da timestamps en esta cola\n"); return; }
    VKP.win = atoi(e) > 1 ? atoi(e) : 300;
    if (VKP.win > PERF_MAXWIN) VKP.win = PERF_MAXWIN;
    VKP.mask = valid_bits >= 64 ? ~0ull : (1ull << valid_bits) - 1;
    VKP.period = period;
    for (int i = 0; i < VK_NFRAMES; i++) {
        VkQueryPoolCreateInfo qi = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = PERF_PAIRS * 2;
        if (vkCreateQueryPool(G.dev, &qi, NULL, &VKP.pool[i]) != VK_SUCCESS) return;
    }
    VKP.on = 1;
}

/* Fuera de un render pass. */
static void perf_begin(VkCommandBuffer cb) {
    if (!VKP.on) return;
    const int s = G.fidx;
    if (VKP.used[s] >= PERF_PAIRS) { VKP.lost++; return; }
    VKP.open = VKP.used[s]++;
    vkCmdResetQueryPool(cb, VKP.pool[s], (uint32_t)VKP.open * 2, 2);
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VKP.pool[s], (uint32_t)VKP.open * 2);
}

static void perf_end(VkCommandBuffer cb) {
    if (!VKP.on || VKP.open < 0) return;
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VKP.pool[G.fidx], (uint32_t)VKP.open * 2 + 1);
    VKP.open = -1;
}

/* v: indice de G.rpv (1 limpia color, 2 limpia profundidad, 4 no guarda profundidad). */
static void perf_pass(VkCommandBuffer cb, int v) {
    if (!VKP.on) return;
    VKP.passes++;
    VKP.load_col += !(v & 1); VKP.load_z += !(v & 2); VKP.store_z += !(v & 4);
    perf_begin(cb);
}

static int perf_cmp(const void *a, const void *b) {
    const float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* La valla de la ranura ya paso: sus consultas estan escritas. */
static void perf_collect(int slot, uint64_t gpu_wait, uint64_t screen_wait, uint64_t draws, unsigned idle) {
    if (!VKP.on || !VKP.used[slot]) return;
    double ns = 0;
    for (int i = 0; i < VKP.used[slot]; i++) {
        uint64_t q[4] = { 0 };               /* {inicio, disponible, fin, disponible} */
        vkGetQueryPoolResults(G.dev, VKP.pool[slot], (uint32_t)i * 2, 2, sizeof q, q, 2 * sizeof q[0],
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if (!q[1] || !q[3]) { VKP.lost++; continue; }
        ns += (double)((q[2] - q[0]) & VKP.mask) * VKP.period;
    }
    VKP.used[slot] = 0;
    VKP.gpu[VKP.n] = (float)(ns / 1e6);
    VKP.rec[VKP.n] = (float)(VKP.rec_ns / 1e6);
    VKP.rec_ns = 0;
    if (++VKP.n < VKP.win) return;
    const int n = VKP.n, p50 = n / 2, p95 = n * 95 / 100;
    qsort(VKP.gpu, (size_t)n, sizeof VKP.gpu[0], perf_cmp);
    qsort(VKP.rec, (size_t)n, sizeof VKP.rec[0], perf_cmp);
    const double d = n;
    fprintf(stderr, "[vkperf] %d cuadros | ms p50/p95/max: gpu %.2f/%.2f/%.2f, cpu-grabar %.2f/%.2f/%.2f | "
            "espera ms/cuadro: gpu %.2f, pantalla %.2f | por cuadro: passes %.1f (load color %.1f, load z %.1f, store z %.1f), "
            "draws %.0f, pipeline %.0f, descriptor %.0f, QueueWaitIdle %.2f | sin medir %u\n",
            n, VKP.gpu[p50], VKP.gpu[p95], VKP.gpu[n - 1], VKP.rec[p50], VKP.rec[p95], VKP.rec[n - 1],
            (double)(gpu_wait - VKP.gpu_wait0) / 1e6 / d, (double)(screen_wait - VKP.screen_wait0) / 1e6 / d,
            VKP.passes / d, VKP.load_col / d, VKP.load_z / d, VKP.store_z / d,
            (double)(draws - VKP.draws0) / d, VKP.pipes / d, VKP.sets / d, (double)(idle - VKP.idle0) / d, VKP.lost);
    VKP.n = 0;
    VKP.passes = VKP.load_col = VKP.load_z = VKP.store_z = VKP.pipes = VKP.sets = VKP.lost = 0;
    VKP.gpu_wait0 = gpu_wait; VKP.screen_wait0 = screen_wait; VKP.draws0 = draws; VKP.idle0 = idle;
}
