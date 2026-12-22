#include "voice.h"

#include <pthread.h>
#include <stdlib.h>

#include "adx.h"

#define OUT_RATE 44100u
#define FADE_STEP 4            /* de 65536 por muestra de salida */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int16_t *pcm;              /* el clip descodificado, mono */
    uint32_t n, rate;
    uint64_t pos;              /* posición en muestras del clip, 16.16 */
    int gain;                  /* 65536 = entero */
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
    v.gain = 65536;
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
    if (v.prio) v.fading = 1;
    pthread_mutex_unlock(&s_lock);
}

int voice_left_24k(void) {
    pthread_mutex_lock(&s_lock);
    int left = 0;
    if (v.prio && v.rate) {
        if (v.fading) left = (int)((uint64_t)(v.gain / FADE_STEP) * 24000u / OUT_RATE);
        else left = (int)((uint64_t)(v.n - (uint32_t)(v.pos >> 16)) * 24000u / v.rate);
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
            if (at >= v.n || v.gain <= 0) { v.prio = 0; break; }
            const int a = v.pcm[at], c = at + 1 < v.n ? v.pcm[at + 1] : 0;
            int s = a + (int)(((int64_t)(c - a) * (int64_t)(v.pos & 0xFFFF)) >> 16);
            s = (int)(((int64_t)s * v.gain) >> 16) * v.volume / 100;
            mix[i * 2] += s;
            mix[i * 2 + 1] += s;
            v.pos += step;
            if (v.fading) v.gain -= FADE_STEP;
        }
        if ((uint32_t)(v.pos >> 16) >= v.n || v.gain <= 0) v.prio = 0;
    }
    pthread_mutex_unlock(&s_lock);
}
