#include "game_support.h"

#include <stdarg.h>
#include <string.h>

#include "../../runtime/common/comm/log.h"
#include "../../runtime/common/comm/voice.h"

uint8_t *pes6_host_ram;
int g_failures;

void ram_reset(void) {
    if (!pes6_host_ram) pes6_host_ram = malloc(PES6_RAM_END - PES6_RAM_START);
    memset(pes6_host_ram, 0, PES6_RAM_END - PES6_RAM_START);
}

void plog(const char *fmt, ...) {
    if (!getenv("PES6_TEST_VERBOSE")) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

/* ---- voz falsa ---- */
said_t g_said_log[256];
int g_said_n, g_fades, g_pauses, g_voice_paused;
static int s_active = 1, s_speaking, s_left;     /* vblanks que le quedan al clip actual */
static unsigned s_tick;

void voice_fake_reset(int active) {
    s_active = active; s_speaking = s_left = 0; g_said_n = 0; g_fades = 0; g_pauses = g_voice_paused = 0; s_tick = 0;
}
void voice_fake_tick(void) {
    s_tick++;
    if (!g_voice_paused && s_left > 0 && --s_left == 0) s_speaking = 0;
}
void voice_start(int volume) { (void)volume; }
void voice_stop(void) {}
int voice_active(void) { return s_active; }
int voice_speaking(void) { return s_speaking; }
int voice_left_24k(void) { return s_speaking ? s_left * 400 : 0; }   /* 400 muestras a 24 kHz por vblank */
int voice_can_accept(void) { return 1; }
int voice_play(const bank_t *b, uint32_t clip, int prio) {
    if (bank_size(b, clip) < 0x40) return 0;
    if (g_said_n < 256) { g_said_log[g_said_n].clip = clip; g_said_log[g_said_n].prio = prio; g_said_log[g_said_n].at = s_tick; g_said_n++; }
    s_speaking = prio;
    s_left = (int)bank_vblanks(b, clip);
    return 1;
}
void voice_pause(int on) { if (on && !g_voice_paused) g_pauses++; g_voice_paused = on; }
void voice_fade(void) { g_fades++; s_speaking = 0; s_left = 0; }
