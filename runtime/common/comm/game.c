#include "../afs_mods.h"
#include "game.h"

#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include "bank.h"
#include "director.h"
#include "log.h"
#include "roots_r1.h"
#include "voice.h"

static bank_t s_bank;
static uint32_t s_prev_buttons;

void plog(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

/* Llamada a una consulta del juego desde la tarea de vblank, en la pila del invitado (como call_guest de net.c). a1 apunta a un byte de salida
 * que aquí no se usa (FUN_08DAF978 lo escribe). */
static int guest_query(uint32_t fn, uint32_t a0) {
    psp_cpu_state saved = psp_cpu;
    const uint32_t sp = (saved.r[PSP_REG_SP] - 0x200) & ~15u;
    psp_cpu.r[PSP_REG_A0] = a0; psp_cpu.r[PSP_REG_A1] = sp + 0x20;
    psp_cpu.r[PSP_REG_SP] = sp;
    psp_cpu.r[PSP_REG_RA] = 0;
    psp_dispatch(fn);
    const int v = (int)(psp_cpu.r[PSP_REG_V0] & 0xFF);
    psp_cpu = saved;
    return v;
}
static int tackle_ok(uint32_t rec) { return guest_query(0x08DAFC60u, rec) != 0; }
static int tackle_result(uint32_t rec) { return guest_query(0x08DAF978u, rec); }

static void comm_task(void) {
    const uint32_t b = psp_ctrl_buttons();
    director_set_buttons(b & ~s_prev_buttons);          /* saltar la repetición o la presentación */
    s_prev_buttons = b;
    director_frame();
}

static int s_off;
void pes6_comm_set_enabled(int on) { s_off = !on; }

void pes6_comm_init(const char *io_root) {
    char bank[1024], script[1024];
    struct stat st;
    static int done;
    if (done || s_off) return;                          /* apagado en Audio: tampoco se toca el grito de la PSP */
    const char *root = io_root && *io_root ? io_root : ".";
    snprintf(bank, sizeof bank, "%s/assets/comm/s_sound.afs", root);
    snprintf(script, sizeof script, "%s/assets/comm/commentary.ps2", root);
    if (stat(bank, &st) != 0 || stat(script, &st) != 0) return;
    if (bank_open(&s_bank, bank) != 0) { plog("[comm] no se pudo abrir %s", bank); return; }
    const uint64_t seed = psp_time_usec() ^ 0x5DEECE66Dull ^ (uint64_t)st.st_mtime;
    director_set_options(100, 2000);                   /* los valores por defecto del plugin */
    director_init(&s_bank, seed, 1);
    const int roots = director_load_script(script, 3, seed ^ 0xA5F152C3ull);
    if (roots <= 0) { plog("[comm] no se pudo leer %s", script); bank_close(&s_bank); return; }
    r1_set_tackle_queries(tackle_ok, tackle_result);
    done = 1;
    /* El grito de gol propio del juego PSP (un banco por idioma en 0_text.afs, docs/29 §5d) calla: suena el del PS2. */
    int muted = 0;
    for (int k = 8941; k <= 8949; k += 2) muted += pes6_afs_entry_silence_vag("0_text", k);
    plog("[comm] grito de gol del juego PSP silenciado en %d de 5 idiomas", muted);
    voice_start(100);                                   /* el volumen general de la app se aplica después */
    psp_add_vblank_task(comm_task);
    plog("[comm] banco de %u clips y guion de %d raíces", (unsigned)s_bank.count, roots);
}
