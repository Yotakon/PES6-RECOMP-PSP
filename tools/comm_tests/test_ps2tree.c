/* Prueba del intérprete de guiones del PS2 con un árbol sintético: modos, condiciones, probabilidad, nivel y
 * "ocupado" tal como los define el ejecutable (ver src/ps2tree.h). */
#include <stdio.h>
#include <string.h>

#include "../../runtime/common/comm/ps2tree.h"
#include "host_support.h"

#define MAXN 64
static uint32_t g_n[MAXN][5], g_it[256];
static int g_nn, g_ni;

/* top: byte alto (nivel y tipo); leaf: 1 hoja, 0 rama; cond: bit de condición; bit9: interrumpible; mode: modo */
static uint32_t W0(int top, int leaf, int cond, int bit9, int mode) {
    return ((uint32_t)top << 24) | ((leaf ? 1u : 0u) << 23) | ((uint32_t)cond << 10) | ((uint32_t)bit9 << 9) |
           ((uint32_t)mode << 5) | 0x1Fu;
}
static int node(uint32_t w0, int prob, int cnt, uint32_t x0, const uint32_t *items) {
    const int i = g_nn++;
    g_n[i][0] = x0; g_n[i][1] = 0; g_n[i][2] = w0;
    g_n[i][3] = ((uint32_t)cnt << 24) | ((uint32_t)prob << 16) | 0xFFu;
    g_n[i][4] = (uint32_t)g_ni;
    for (int k = 0; k < cnt; k++) g_it[g_ni++] = items[k];
    return i;
}
static int leaf1(int clip, int cond, int prob, int bit9) {            /* una hoja con un clip, modo 5 */
    const uint32_t it[1] = { 0x20000u | (uint32_t)clip };
    return node(W0(0x1C, 1, cond, bit9, 5), prob, 1, 0, it);
}
static int special(uint32_t id) { return id == 0x01000000u ? 777 : -1; }
static int g_slot_args[4];
static int slot_stub(int cls, int side, int kind, int which) {       /* el hueco de un nombre: 555 */
    g_slot_args[0] = cls; g_slot_args[1] = side; g_slot_args[2] = kind; g_slot_args[3] = which;
    return cls == 2 ? 555 : -1;
}

int main(void) {
    printf("test_ps2tree\n");
    /* 0: raíz modo 4: A (bit 5) o B (bit 7) o C (siempre) */
    const int a = leaf1(100, 5, 100, 1), b = leaf1(200, 7, 100, 1), c = leaf1(300, P2_ALWAYS, 100, 1);
    const uint32_t r0i[3] = { (uint32_t)a, (uint32_t)b, (uint32_t)c };
    const int r0 = node(W0(0x1D, 0, P2_ALWAYS, 1, 4), 100, 3, 0, r0i);
    /* 1: secuencia de 3 clips con espera 1500 */
    const uint32_t seq3[3] = { 0x20000u | 10, 0x20000u | 11, 0x20000u | 12 };
    const int r1 = node(W0(0x1C, 1, P2_ALWAYS, 1, 2), 100, 3, 1500, seq3);
    /* 2: probabilidad 0 */
    const int r2 = leaf1(400, P2_ALWAYS, 0, 1);
    /* 3: sin bit 9 (solo habla si nadie habla) */
    const int r3 = leaf1(500, P2_ALWAYS, 100, 0);
    /* 4: solo nivel 3 (byte alto 0x10) */
    const uint32_t one[1] = { 0x20000u | 600 };
    const int r4 = node(W0(0x10, 1, P2_ALWAYS, 1, 5), 100, 1, 0, one);
    /* 5: modo 6 (uno de los que cumplan) entre X (bit 1), Y (bit 2), Z (bit 3) */
    const int x = leaf1(701, 1, 100, 1), y = leaf1(702, 2, 100, 1), z = leaf1(703, 3, 100, 1);
    const uint32_t r5i[3] = { (uint32_t)x, (uint32_t)y, (uint32_t)z };
    const int r5 = node(W0(0x1D, 0, P2_ALWAYS, 1, 6), 100, 3, 0, r5i);
    /* 6: hoja modo 8 (en orden, una vuelta) de 3 clips */
    const uint32_t cyc[3] = { 0x20000u | 21, 0x20000u | 22, 0x20000u | 23 };
    const int r6 = node(W0(0x1C, 1, P2_ALWAYS, 1, 8), 100, 3, 0, cyc);
    /* 7: un marcador especial (nombre) */
    const uint32_t sp[1] = { 0x01000000u };
    const int r7 = node(W0(0x1C, 1, P2_ALWAYS, 1, 5), 100, 1, 0, sp);
    const uint32_t roots[8] = { (uint32_t)r0, (uint32_t)r1, (uint32_t)r2, (uint32_t)r3, (uint32_t)r4, (uint32_t)r5, (uint32_t)r6, (uint32_t)r7 };
    FILE *f = fopen("/tmp/pes6port_comm.ps2", "wb");
    uint32_t hdr[3] = { 8, (uint32_t)g_nn, (uint32_t)g_ni };
    fwrite("P2C1", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 8, f);
    fwrite(g_n, 20, (size_t)g_nn, f); fwrite(g_it, 4, (size_t)g_ni, f);
    fclose(f);

    CHECK_EQ(p2_load("/tmp/pes6port_comm.ps2"), 0);
    CHECK_EQ(p2_roots(), 8);
    p2_seed(42);
    p2_set_special(special);
    p2_line out[8];
    p2_ctx cx;

    {   /* los bits de condición de una raíz: la 0 usa el 5 y el 7; la 5, el 1, 2 y 3; las demás, ninguno */
        int bits[16];
        CHECK_EQ(p2_root_bits(0, bits, 16), 2); CHECK_EQ(bits[0], 5); CHECK_EQ(bits[1], 7);
        CHECK_EQ(p2_root_bits(5, bits, 16), 3);
        CHECK_EQ(p2_root_bits(1, bits, 16), 0);
        CHECK_EQ(p2_root_bits(99, bits, 16), 0);
    }
    p2_ctx_clear(&cx, 3, 0);
    CHECK_EQ(p2_play(0, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 300);          /* sin bits: la de siempre */
    p2_ctx_set(&cx, 7, 1);
    CHECK_EQ(p2_play(0, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 200);          /* bit 7 */
    p2_ctx_set(&cx, 5, 1);
    CHECK_EQ(p2_play(0, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 100);          /* el primero que cumple */
    /* FUN_003324B0 (0.29): un clip igual al último que entró en la cola no entra; la rama de modo 4 sigue con el siguiente hijo que cumple */
    CHECK_EQ(p2_play(0, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 200);
    CHECK_EQ(p2_play(0, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 100);          /* ya no es el último */
    p2_queue_forget();
    CHECK_EQ(p2_play(0, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 100);          /* con la cola vacía (FUN_00332F70), otra vez */

    p2_ctx_clear(&cx, 3, 0);
    CHECK_EQ(p2_play(1, &cx, out, 8), 3);                                       /* secuencia: los tres, en orden */
    CHECK(out[0].clip == 10 && out[1].clip == 11 && out[2].clip == 12);
    CHECK_EQ(out[0].delay_ms, 1500);

    for (int i = 0; i < 50; i++) CHECK_EQ(p2_play(2, &cx, out, 8), 0);          /* 0 %: nunca */
    p2_force_prob(1);
    for (int i = 0; i < 10; i++) { p2_queue_forget(); CHECK_EQ(p2_play(2, &cx, out, 8), 1); }          /* con las probabilidades forzadas (saques de banda), habla siempre */
    p2_force_prob(0);
    for (int i = 0; i < 50; i++) CHECK_EQ(p2_play(2, &cx, out, 8), 0);

    CHECK_EQ(p2_play(3, &cx, out, 8), 1);                                       /* nadie habla: sí */
    p2_ctx_clear(&cx, 3, 1);
    CHECK_EQ(p2_play(3, &cx, out, 8), 0);                                       /* ocupado y no interrumpible: no */
    CHECK_EQ(p2_play(0, &cx, out, 8), 1);                                       /* ocupado pero interrumpible: sí */

    p2_ctx_clear(&cx, 2, 0);
    CHECK_EQ(p2_play(4, &cx, out, 8), 0);                                       /* nivel 2: la línea de nivel 3 no */
    p2_ctx_clear(&cx, 3, 0);
    CHECK_EQ(p2_play(4, &cx, out, 8), 1);
    p2_ctx_clear(&cx, 0, 0);
    CHECK_EQ(p2_play(0, &cx, out, 8), 0);                                       /* nivel 0: mudo */

    p2_ctx_clear(&cx, 3, 0);
    p2_ctx_set(&cx, 1, 1); p2_ctx_set(&cx, 3, 1);
    int seen[4] = { 0 };
    for (int i = 0; i < 60; i++) {
        p2_queue_forget();                                                      /* la regla del clip repetido se prueba aparte */
        CHECK_EQ(p2_play(5, &cx, out, 8), 1);
        seen[out[0].clip - 700]++;
    }
    CHECK(seen[1] > 0 && seen[3] > 0 && seen[2] == 0);                          /* modo 6: solo entre los que cumplen */

    CHECK_EQ(p2_play(6, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 21);           /* modo 8: en orden y se agota */
    CHECK_EQ(p2_play(6, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 22);
    CHECK_EQ(p2_play(6, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 23);
    CHECK_EQ(p2_play(6, &cx, out, 8), 0);

    CHECK_EQ(p2_play(7, &cx, out, 8), 1); CHECK_EQ(out[0].clip, 777);          /* id especial resuelto por el gancho */
    p2_set_special(NULL);
    CHECK_EQ(p2_play(7, &cx, out, 8), 0);

    CHECK_EQ(p2_find_leaf(703), z);
    CHECK_EQ(p2_find_leaf(999), -1);

    /* P2C3 (0.31): la tabla de formas del nombre del PS2 detrás de los descriptores */
    {
        FILE *g = fopen("/tmp/pes6port_comm_v3.ps2", "wb");
        const uint32_t hdr[3] = { 1, 1, 1 }, root = 0;
        const uint32_t node[5] = { 0, 0, (0x1Cu << 24) | (1u << 23) | (0x1FFFu << 10) | (5u << 5) | 0x1Fu, (1u << 24) | (100u << 16) | 0xFFu, 0 };
        const uint32_t item = 0x20000u | 100, nd = 0, nn = 2;
        const uint16_t names[8] = { 8163, 11954, 12345, 12736,  8204, 11963, 0xFFFF, 12745 };
        fwrite("P2C3", 1, 4, g); fwrite(hdr, 4, 3, g); fwrite(&root, 4, 1, g); fwrite(node, 4, 5, g); fwrite(&item, 4, 1, g);
        fwrite(&nd, 4, 1, g); fwrite(&nn, 4, 1, g); fwrite(names, 2, 8, g);
        fclose(g);
        CHECK_EQ(p2_load("/tmp/pes6port_comm_v3.ps2"), 0);
        CHECK(p2_has_names());
        CHECK_EQ(p2_name_form(8163, 0), 11954); CHECK_EQ(p2_name_form(8163, 1), 12345); CHECK_EQ(p2_name_form(8163, 2), 12736);
        CHECK_EQ(p2_name_form(8204, 1), -1);                                         /* sin "ahí está" */
        CHECK_EQ(p2_name_form(8204, 2), 12745);
        CHECK_EQ(p2_name_form(9999, 0), -1);                                         /* nombre sin formas */
        p2_ctx cv; p2_line ov[2];
        p2_ctx_clear(&cv, 3, 0);
        CHECK_EQ(p2_play(0, &cv, ov, 2), 1); CHECK_EQ(ov[0].clip, 100);
        g = fopen("/tmp/pes6port_comm_v3.ps2", "r+b"); fseek(g, -16, SEEK_END); { const uint16_t bad[4] = { 9000, 1, 2, 3 }; fwrite(bad, 2, 4, g); } fclose(g);
        CHECK_EQ(p2_load("/tmp/pes6port_comm_v3.ps2"), -1);                              /* desordenada: se rechaza */
        p2_free();
        CHECK(!p2_has_names());
    }
    /* archivo roto */
    f = fopen("/tmp/pes6port_comm_bad.ps2", "wb"); fwrite("P2C1xxxxxxxx", 1, 12, f); fclose(f);
    CHECK_EQ(p2_load("/tmp/pes6port_comm_bad.ps2"), -1);
    CHECK_EQ(p2_load("/tmp/no_existe.ps2"), -1);
    p2_free();

    /* ---- auditoría A1: correcciones frente a la decompilación (docs/auditoria/A1.md) ---- */
    {
        g_nn = g_ni = 0;
        memset(g_n, 0, sizeof g_n); memset(g_it, 0, sizeof g_it);
        /* estado inicial: el archivo trae cur = 0xFF y last = 0 (w1 = ...FF00 en los bytes bajos: +0xC cur, +0xD last) */
        const uint32_t two[2] = { 0x20000u | 1, 0x20000u | 2 };
        const int t0 = node(W0(0x1C, 1, P2_ALWAYS, 1, 5), 100, 2, 0, two);              /* 0: modo 5, dos clips: el primero no puede ser el 0 */
        const uint32_t once[2] = { 0x20000u | 11, 0x20000u | 12 };
        const int t1 = node(W0(0x1C, 1, P2_ALWAYS, 1, 9), 100, 2, 0, once);             /* 1: modo 9, "una vez" */
        const uint32_t pr[1] = { 0x20000u | 21 };
        const int t2 = node(W0(0x1C, 1, P2_ALWAYS, 1, 5), 100, 1, 0, pr);               /* 2: raíz prioritaria */
        const uint32_t nm[1] = { 0x20000u | 22 };
        const int t3 = node(W0(0x1C, 1, P2_ALWAYS, 1, 5), 100, 1, 0, nm);               /* 3: raíz normal */
        const uint32_t sq[3] = { 0x20000u | 31, 0x20000u | 32, 0x20000u | 33 };
        const int t4 = node(W0(0x1C, 1, P2_ALWAYS, 1, 2), 100, 3, 1500, sq);            /* 4: secuencia con espera 1500 */
        const uint32_t tm[1] = { 0x20000u | 41 };
        const int t5 = node(W0(0x3C, 1, P2_ALWAYS, 1, 5), 100, 1, 0, tm);               /* 5: solo el equipo del humano (byte alto 0x3C) */
        const uint32_t pf[1] = { 0x20000u | 51 };
        const int t6 = node(W0(0x1C, 1, P2_ALWAYS, 1, 5), 100, 1, 200, pf);             /* 6: un nombre antes del clip (descriptor 0x849F) */
        const uint32_t cu[2] = { 0x02000000u, 0x03000000u };
        const int t7 = node(W0(0x1C, 1, P2_ALWAYS, 1, 10), 100, 2, 0, cu);              /* 7: las dos órdenes de corte, en secuencia */
        for (int i = 0; i < g_nn; i++) g_n[i][3] = (g_n[i][3] & ~0xFFFFu) | 0x00FFu;      /* cur 0xFF, last 0 */
        const uint32_t roots2[8] = { (uint32_t)t0, (uint32_t)t1, (uint32_t)t2, (uint32_t)t3, (uint32_t)t4, (uint32_t)t5, (uint32_t)t6, (uint32_t)t7 };
        f = fopen("/tmp/pes6port_comm2.ps2", "wb");
        uint32_t hdr2[3] = { 8, (uint32_t)g_nn, (uint32_t)g_ni };
        fwrite("P2C2", 1, 4, f); fwrite(hdr2, 4, 3, f); fwrite(roots2, 4, 8, f);
        fwrite(g_n, 20, (size_t)g_nn, f); fwrite(g_it, 4, (size_t)g_ni, f);
        const uint32_t first6 = g_n[t6][4];
        const uint32_t ext[1 + 4] = { 1, first6, 0x849Fu, 0x64C80u, 0x64u };             /* un descriptor no corriente: el del elemento de la raíz 6 */
        fwrite(ext, 4, 5, f);
        fclose(f);

        CHECK_EQ(p2_load("/tmp/pes6port_comm2.ps2"), 0);
        p2_set_special(NULL);
        p2_ctx c2;
        p2_line o2[8];
        p2_ctx_clear(&c2, 3, 0);
        /* el estado sale del archivo: last = 0, así que con dos clips al azar sin repetir el primero siempre es el 1 */
        for (int seed = 1; seed <= 20; seed++) {
            p2_reset(); p2_seed((uint64_t)seed * 7919);
            CHECK_EQ(p2_play(0, &c2, o2, 8), 1); CHECK_EQ(o2[0].clip, 2);
        }
        /* modo 9: una vez por partido, y p2_reset (partido nuevo) la deja volver a hablar */
        p2_reset();
        CHECK_EQ(p2_play(1, &c2, o2, 8), 1);
        CHECK_EQ(p2_play(1, &c2, o2, 8), 0);
        CHECK_EQ(p2_play(1, &c2, o2, 8), 0);
        p2_reset();
        CHECK_EQ(p2_play(1, &c2, o2, 8), 1);
        /* raíces prioritarias (lista 0x3E1820): la hoja que acaba de hablar no repite hasta que habla un evento normal */
        { const int prio[1] = { 2 }; p2_set_priority_roots(prio, 1); }
        p2_reset();
        CHECK_EQ(p2_play(2, &c2, o2, 8), 1);
        CHECK_EQ(p2_play(2, &c2, o2, 8), 0);
        CHECK_EQ(p2_play(2, &c2, o2, 8), 0);
        CHECK_EQ(p2_play(3, &c2, o2, 8), 1);                                            /* un evento normal que habla... */
        CHECK_EQ(p2_play(2, &c2, o2, 8), 1);                                            /* ...libera la hoja */
        p2_set_priority_roots(NULL, 0);
        p2_queue_forget(); CHECK_EQ(p2_play(2, &c2, o2, 8), 1);                         /* sin la lista no hay restricción */
        p2_queue_forget(); CHECK_EQ(p2_play(2, &c2, o2, 8), 1);
        /* en una secuencia la espera cuenta solo antes del primer clip */
        p2_reset();
        CHECK_EQ(p2_play(4, &c2, o2, 8), 3);
        CHECK(o2[0].delay_ms == 1500 && o2[1].delay_ms == 0 && o2[2].delay_ms == 0);
        /* nodo de "solo el equipo del humano": habla si el evento es suyo o si no hay uno solo */
        p2_ctx_team(&c2, 0, 2);                                                         /* el humano lleva al equipo 1; el evento es del 0 */
        CHECK_EQ(c2.side, 0); CHECK_EQ(c2.view, 1);
        CHECK_EQ(p2_play(5, &c2, o2, 8), 0);
        p2_ctx_team(&c2, 1, 2);
        p2_queue_forget();
        CHECK_EQ(p2_play(5, &c2, o2, 8), 1);
        p2_ctx_team(&c2, 0, 1);                                                         /* lleva al 0 */
        p2_queue_forget();
        CHECK_EQ(c2.view, 0); CHECK_EQ(p2_play(5, &c2, o2, 8), 1);
        p2_ctx_team(&c2, 0, 3);                                                         /* los dos humanos */
        p2_queue_forget();
        CHECK_EQ(c2.view, -1); CHECK_EQ(p2_play(5, &c2, o2, 8), 1);
        p2_ctx_clear(&c2, 3, 0);                                                        /* sin equipo del evento */
        p2_queue_forget();
        CHECK_EQ(c2.side, -1); CHECK_EQ(c2.view, -1); CHECK_EQ(p2_play(5, &c2, o2, 8), 1);
        /* un descriptor con el nombre del jugador antes del clip (los clips 7350-7363 del español): el nombre, y el clip 100 ms después */
        p2_set_slot(NULL);
        CHECK_EQ(p2_play(6, &c2, o2, 8), 1);                                            /* sin gancho el hueco no suena */
        CHECK_EQ(o2[0].clip, 51); CHECK_EQ(o2[0].delay_ms, 200 + 0x64);
        p2_set_slot(slot_stub);
        CHECK_EQ(p2_play(6, &c2, o2, 8), 2);
        CHECK_EQ(o2[0].clip, 555); CHECK_EQ(o2[0].delay_ms, 200);                       /* el nombre lleva la espera de la hoja */
        CHECK_EQ(o2[1].clip, 51); CHECK_EQ(o2[1].delay_ms, 0x64);                       /* el clip, solo los 100 ms de su descriptor */
        CHECK_EQ(g_slot_args[0], 2); CHECK_EQ(g_slot_args[1], 3); CHECK_EQ(g_slot_args[2], 1); CHECK_EQ(g_slot_args[3], 1);   /* clase 2, lado 3, forma 1, jugador 1 */
        /* los ids especiales 0x02000000 y 0x03000000 son órdenes de cortar la voz, no nombres ni clips */
        p2_set_special(special);                                                        /* aunque haya gancho, no se le consultan */
        CHECK_EQ(p2_play(7, &c2, o2, 8), 2);
        CHECK_EQ(o2[0].clip, P2_CUT_HARD); CHECK_EQ(o2[1].clip, P2_CUT_SOFT);
        /* lo que se guardó se lee igual */
        { uint32_t id, d[3], raw[5];
          CHECK_EQ(p2_item_raw((int)first6, &id, d), 2); CHECK(id == (0x20000u | 51) && d[0] == 0x849Fu && d[1] == 0x64C80u && d[2] == 0x64u);
          CHECK_EQ(p2_item_raw(0, &id, d), 2); CHECK(d[0] == 0x1Du && d[1] == 0x64C80u && d[2] == 0);
          CHECK_EQ(p2_node_raw(t4, raw), 1); CHECK(raw[0] == 1500 && raw[3] >> 24 == 3 && raw[4] == g_n[t4][4]);
          CHECK_EQ(p2_nodes(), g_nn); CHECK_EQ(p2_items(), g_ni); CHECK_EQ(p2_root_node(4), t4); CHECK_EQ(p2_root_node(99), -1); }
        p2_free();
        /* un P2C2 con los registros de descriptor mal ordenados se rechaza */
        f = fopen("/tmp/pes6port_comm_bad2.ps2", "wb");
        fwrite("P2C2", 1, 4, f); fwrite(hdr2, 4, 3, f); fwrite(roots2, 4, 8, f);
        fwrite(g_n, 20, (size_t)g_nn, f); fwrite(g_it, 4, (size_t)g_ni, f);
        { const uint32_t bad[1 + 8] = { 2, 5, 0x1Du, 0x64C80u, 0, 3, 0x1Du, 0x64C80u, 0 }; fwrite(bad, 4, 9, f); }
        fclose(f);
        CHECK_EQ(p2_load("/tmp/pes6port_comm_bad2.ps2"), -1);
    }
    printf(g_failures ? "FALLÓ (%d)\n" : "OK\n", g_failures);
    return g_failures != 0;
}
