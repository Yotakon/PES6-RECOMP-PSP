#include "voice.h"

#include <pthread.h>
#include <stdlib.h>

#include "adx.h"

#define OUT_RATE 44100u
/* El corte del PS2 (orden 0xD): FUN_002509b8 cuenta 6 actualizaciones de sonido, una por vblank (60 por segundo en
 * NTSC, DAT_003c54c0[0]), y FUN_002503e0 deja el volumen en (6 - n) / 6; en la sexta para la voz. */
#define FADE_STEPS 6u
#define FADE_STEP_FRAMES (OUT_RATE / 60u)              /* 735 muestras de salida por actualización */
#define FADE_FRAMES ((FADE_STEPS - 1u) * FADE_STEP_FRAMES) /* lo que aún suena tras la orden */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int16_t *pcm;              /* el clip descodificado, mono */
    uint32_t n, rate;
    uint64_t pos;              /* posición en muestras del clip, 16.16 */
    uint32_t fade_at;          /* muestras de salida desde que se ordenó el corte */
    int prio;                  /* 0 = calla */
    int fading, paused, on, volume;
} v;

void voice_start(int volume) {
    pthread_mutex_lock(&s_lock);
    v.volume = volume < 0 ? 0 : volume > 100 ? 100 : volume;
    v.on = 1;
    v.paused = 0;
    pthread_mutex_unlock(&s_lock);
}

void voice_stop(void) {
    pthread_mutex_lock(&s_lock);
    int16_t *old = v.pcm;
    v.pcm = NULL;
    v.n = 0;
    v.prio = 0;
    v.on = 0;
    pthread_mutex_unlock(&s_lock);
    free(old);
}

int voice_active(void) {
    pthread_mutex_lock(&s_lock);
    const int on = v.on;
    pthread_mutex_unlock(&s_lock);
    return on;
}

int voice_speaking(void) {
    pthread_mutex_lock(&s_lock);
    const int prio = v.prio;
    pthread_mutex_unlock(&s_lock);
    return prio;
}

int voice_can_accept(void) { return voice_active(); }

int voice_play(const bank_t *b, uint32_t clip, int prio) {
    if (!voice_active() || !b || clip >= b->count || bank_size(b, clip) < 0x40) return 0;
    adx_stream s;
    if (adx_open(&s, b->f, bank_offset(b, clip), bank_size(b, clip))) return 0;
    /* la cabecera no puede pedir más muestras de las que caben en la entrada (32 por bloque de 18 bytes) */
    const uint32_t cap = bank_size(b, clip) / 18u * 32u;
    const uint32_t want = s.total < cap ? s.total : cap;
    int16_t *pcm = malloc((size_t)want * sizeof *pcm);
    if (!pcm) return 0;
    const int n = adx_read(&s, pcm, (int)want);
    if (n <= 0) { free(pcm); return 0; }
    pthread_mutex_lock(&s_lock);
    int16_t *old = v.pcm;
    v.pcm = pcm;
    v.n = (uint32_t)n;
    v.rate = s.rate;
    v.pos = 0;
    v.fade_at = 0;
    v.fading = 0;
    v.prio = prio;
    pthread_mutex_unlock(&s_lock);
    free(old);
    return 1;
}

void voice_pause(int on) {
    pthread_mutex_lock(&s_lock);
    v.paused = on;
    pthread_mutex_unlock(&s_lock);
}

void voice_fade(void) {
    pthread_mutex_lock(&s_lock);
    if (v.prio && !v.fading) {
        v.fading = 1;
        v.fade_at = 0;
    }
    pthread_mutex_unlock(&s_lock);
}

int voice_left_24k(void) {
    pthread_mutex_lock(&s_lock);
    int left = 0;
    if (v.prio && v.rate) {
        left = (int)((uint64_t)(v.n - (uint32_t)(v.pos >> 16)) * 24000u / v.rate);
        if (v.fading) {
            const int cut = (int)((uint64_t)(FADE_FRAMES - v.fade_at) * 24000u / OUT_RATE);
            if (cut < left) left = cut;
        }
    }
    pthread_mutex_unlock(&s_lock);
    return left;
}

void voice_mix(int *mix, int frames) {
    pthread_mutex_lock(&s_lock);
    if (v.on && v.prio && !v.paused) {
        const uint64_t step = ((uint64_t)v.rate << 16) / OUT_RATE;
        for (int i = 0; i < frames; i++) {
            const uint32_t at = (uint32_t)(v.pos >> 16);
            if (at >= v.n || (v.fading && v.fade_at >= FADE_FRAMES)) { v.prio = 0; break; }
            const int a = v.pcm[at], c = at + 1 < v.n ? v.pcm[at + 1] : 0;
            int s = a + (int)(((int64_t)(c - a) * (int64_t)(v.pos & 0xFFFF)) >> 16);
            /* como el PS2: escalones enteros, volumen * (6 - n) / 6 */
            const int left = v.fading ? (int)(FADE_STEPS - 1u - v.fade_at / FADE_STEP_FRAMES) : (int)FADE_STEPS;
            s = s * v.volume / 100 * left / (int)FADE_STEPS;
            mix[i * 2] += s;
            mix[i * 2 + 1] += s;
            v.pos += step;
            if (v.fading) v.fade_at++;
        }
        if ((uint32_t)(v.pos >> 16) >= v.n || (v.fading && v.fade_at >= FADE_FRAMES)) v.prio = 0;
    }
    pthread_mutex_unlock(&s_lock);
}
