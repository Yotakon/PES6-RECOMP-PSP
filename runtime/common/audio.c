/* PES6PORT — sceAudio: the hardware output channels.
 *
 * A game thread hands a channel one block of 16-bit PCM at a time and is held
 * until the channel can take it -- that blocking is what paces the game's
 * sound threads, so it has to last exactly the block's play time at 44.1 kHz.
 * Each channel therefore keeps the guest time at which its queued audio runs
 * out; an output call sleeps until then, and appends its block.
 *
 * The samples go, volume applied, into a per-channel ring that the host's
 * audio device drains through pes6_audio_pull() (see window.c). With no host
 * sink (headless) they are dropped, or written to WAV files:
 *
 *   PES6_AUDIO_DUMP=prefix   ->  prefix_ch<N>.wav, one per channel used
 */
#include "audio.h"
#include "comm/voice.h"
#include "pes6_addrs.h"
#include "settings.h"

#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHANNELS      8
#define RATE          44100u
#define RING_FRAMES   32768u           /* power of two; ~0.74 s */
#define MAX_BLOCK     0x10000u
#define FORMAT_MONO   0x10u
#define CATCHUP_USEC  250000u         /* lateness a channel may make up */
#define PREBUFFER     6144u           /* frames queued before a channel plays (~139 ms) */
#define RELEASE_FADE  512             /* ~12 ms fade when the game releases a channel */
#define REUSE_FADE    256             /* ~6 ms fade of the old tail when a channel is reserved again */

#define ERROR_AUDIO_CHANNEL_BUSY  0x80260002u
#define ERROR_AUDIO_INVALID_CH    0x80260003u
#define ERROR_AUDIO_NO_CHANNELS   0x80260005u

typedef struct {
    int      reserved;
    uint32_t len;                    /* frames per output call */
    uint32_t format;
    uint64_t busy_until;             /* guest usec when the queued audio ends */
    int16_t  ring[RING_FRAMES * 2];
    atomic_uint wr, rd;              /* frame counters; guest writes, host reads */
    int      primed;                 /* host side: playing, not (re)buffering */
    int      played;                 /* it has played at least once: re-priming needs less */
    int      fade_in;                /* host side: frames of fade-in left after (re)starting */
    int      fade_out;               /* host side: frames of fade-out left on an old released tail */
    int      fade_out_total;         /* denominator of that fade */
    atomic_int cut_on;               /* host side: playing/discarding the tail before cut_end */
    uint32_t cut_end;                /* write index where a released/reused stream stops */
    atomic_int reset_req;            /* guest reserved the channel: reset playback state on next pull */
    int      starved;                /* the current dry episode was already counted */
    uint32_t idle_wr;                /* host side: wr at the previous pull */
    int      idle_pulls;
    FILE    *dump;
    uint32_t dump_bytes;
    uint64_t blocks, frames;
    uint32_t probe_wr;               /* wr at the last PES6_AUDIO_LOG line */
    float    ratio, frac;            /* resampling (PES6_AUDIO_RESAMPLE): rate and phase */
} channel;

static channel g_ch[CHANNELS];
static atomic_int g_sink;
static uint64_t g_dropped;
static atomic_uint g_underruns;
static atomic_llong g_boost_until_us;   /* host time until the deeper cushion is kept */
static int g_probe_on = -1;               /* PES6_AUDIO_LOG=1 */
static int g_resample = -1;               /* PES6_AUDIO_RESAMPLE=1: absorb a clock drift by resampling */
static int64_t g_clock0_us;

/* ---- final-output recorder (PES6_AUDIO_OUT_DUMP): the exact stereo mix the user hears ----------
 * A lock-free ring drained by a writer thread, so the audio callback never waits on the disk. The
 * WAV header is refreshed while recording; the analyzer also reads an unfinished file. */
#define REC_FRAMES (1u << 19)          /* ~11.9 s of stereo PCM */
static int16_t g_rec_ring[REC_FRAMES * 2];
static atomic_uint g_rec_wr, g_rec_rd, g_rec_dropped;
static atomic_int g_rec_run, g_rec_started, g_rec_done;
static FILE *g_rec_file;
static pthread_t g_rec_thread;
static char g_rec_path[700];
static int g_rec_env = -1;
static uint64_t g_rec_bytes;

static int64_t host_usec_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

void pes6_audio_boost(int seconds) {
    if (seconds > 0) atomic_store(&g_boost_until_us, host_usec_now() + (int64_t)seconds * 1000000);
}

static void cut_tail(channel *c, int fade_frames);
static int probe_enabled(void);

void pes6_audio_cut(int ch, int fade_frames) {
    if (ch < 0 || ch >= CHANNELS) return;
    channel *c = &g_ch[ch];
    const uint32_t q = atomic_load(&c->wr) - atomic_load(&c->rd);
    if (probe_enabled() && (q || atomic_load(&c->cut_on)))
        fprintf(stderr, "[audio] t=%.3f cut ch%d: %u frames queued, fade %d, scene %u\n",
                pes6_audio_clock(), ch, q, fade_frames, psp_read32(PES6_SCENE_STACK));
    atomic_store_explicit(&c->reset_req, 1, memory_order_release);
    if (fade_frames > 0) {
        cut_tail(c, fade_frames);
    } else {
        const uint32_t wr = atomic_load(&c->wr), rd = atomic_load(&c->rd);
        if (wr != rd) {
            c->cut_end = wr; c->fade_out = 0; c->fade_out_total = 0;
            atomic_store_explicit(&c->cut_on, 1, memory_order_release);
        }
    }
}

double pes6_audio_clock(void) {
    if (!g_clock0_us) g_clock0_us = host_usec_now();
    return (double)(host_usec_now() - g_clock0_us) / 1e6;
}

static int probe_enabled(void) {
    if (g_probe_on < 0) {
        const char *e = getenv("PES6_AUDIO_LOG");
        g_probe_on = e && *e == '1';
    }
    return g_probe_on;
}

static void rec_header(FILE *f, uint32_t bytes) {
    const uint8_t h[44] = {
        'R','I','F','F', (uint8_t)(bytes + 36), (uint8_t)((bytes + 36) >> 8), (uint8_t)((bytes + 36) >> 16),
        (uint8_t)((bytes + 36) >> 24), 'W','A','V','E','f','m','t',' ', 16,0,0,0, 1,0, 2,0,
        0x44,0xAC,0,0, 0x10,0xB1,2,0, 4,0, 16,0, 'd','a','t','a',
        (uint8_t)bytes, (uint8_t)(bytes >> 8), (uint8_t)(bytes >> 16), (uint8_t)(bytes >> 24) };
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, f);
}

static void *rec_writer(void *arg) {
    (void)arg;
    uint64_t last_hdr = 0;
    while (!atomic_load(&g_rec_done)) {
        const uint32_t rd = atomic_load_explicit(&g_rec_rd, memory_order_relaxed);
        const uint32_t wr = atomic_load_explicit(&g_rec_wr, memory_order_acquire);
        uint32_t n = wr - rd;
        if (!n) { struct timespec ts = { 0, 40000000L }; nanosleep(&ts, NULL); continue; }
        if (n > REC_FRAMES) n = REC_FRAMES;
        uint32_t done = 0;
        while (done < n) {
            const uint32_t at = (rd + done) & (REC_FRAMES - 1);
            uint32_t run = REC_FRAMES - at;
            if (run > n - done) run = n - done;
            const size_t got = fwrite(&g_rec_ring[at * 2], 4, run, g_rec_file);
            done += (uint32_t)got;
            if (got < run) break;
        }
        g_rec_bytes += (uint64_t)done * 4;
        atomic_store_explicit(&g_rec_rd, rd + done, memory_order_release);
        const int64_t now = host_usec_now();
        if (now - (int64_t)last_hdr >= 500000) {
            last_hdr = now;
            rec_header(g_rec_file, (uint32_t)g_rec_bytes);
            fseek(g_rec_file, 0, SEEK_END);
            fflush(g_rec_file);
        }
    }
    rec_header(g_rec_file, (uint32_t)g_rec_bytes);
    fflush(g_rec_file);
    return NULL;
}

static void rec_push(const int16_t *out, int frames) {
    if (g_rec_env < 0) {
        const char *p = getenv("PES6_AUDIO_OUT_DUMP");
        g_rec_env = p && *p;
        if (g_rec_env) snprintf(g_rec_path, sizeof g_rec_path, "%s", p);
    }
    if (!g_rec_env) return;
    if (!atomic_load(&g_rec_started)) {
        if (atomic_exchange(&g_rec_started, 1)) return;
        g_rec_file = fopen(g_rec_path, "wb");
        if (!g_rec_file) { fprintf(stderr, "[audio] t=%.3f out dump %s: no se puede abrir\n", pes6_audio_clock(), g_rec_path); g_rec_env = 0; return; }
        rec_header(g_rec_file, 0);
        atomic_store(&g_rec_run, 1);
        if (pthread_create(&g_rec_thread, NULL, rec_writer, NULL) != 0) {
            atomic_store(&g_rec_run, 0);
            fprintf(stderr, "[audio] t=%.3f out dump: sin hilo escritor\n", pes6_audio_clock());
            fclose(g_rec_file); g_rec_file = NULL; g_rec_env = 0; return;
        }
        fprintf(stderr, "[audio] t=%.3f out dump -> %s (WAV 44.1kHz stereo, 16 bits)\n", pes6_audio_clock(), g_rec_path);
    }
    uint32_t wr = atomic_load(&g_rec_wr), rd = atomic_load(&g_rec_rd);
    if (wr - rd + (uint32_t)frames > REC_FRAMES) {
        atomic_fetch_add(&g_rec_dropped, (uint32_t)frames);
        return;
    }
    for (int i = 0; i < frames; i++) {
        const uint32_t at = ((wr + (uint32_t)i) & (REC_FRAMES - 1)) * 2;
        g_rec_ring[at] = out[i * 2];
        g_rec_ring[at + 1] = out[i * 2 + 1];
    }
    atomic_store_explicit(&g_rec_wr, wr + (uint32_t)frames, memory_order_release);
}

static void rec_finish(void) {
    if (!g_rec_env || !atomic_load(&g_rec_started)) return;
    if (atomic_load(&g_rec_run)) {
        atomic_store(&g_rec_done, 1);
        pthread_join(g_rec_thread, NULL);
        atomic_store(&g_rec_run, 0);
        atomic_store(&g_rec_done, 0);
    }
    if (g_rec_file) { fclose(g_rec_file); g_rec_file = NULL; }
    if (atomic_load(&g_rec_dropped))
        fprintf(stderr, "[audio] out dump: %u frames perdidos (anillo lleno)\n", atomic_load(&g_rec_dropped));
}

void pes6_audio_timeline(uint64_t *busy, int set) {
    for (int i = 0; i < CHANNELS; i++) { if (set) g_ch[i].busy_until = busy[i]; else busy[i] = g_ch[i].busy_until; }
}

static channel *ch_arg(void) {
    uint32_t i = psp_arg(0);
    return i < CHANNELS && g_ch[i].reserved ? &g_ch[i] : NULL;
}

static void wav_header(FILE *f, uint32_t bytes) {
    const uint8_t h[44] = {
        'R','I','F','F', (uint8_t)(bytes + 36), (uint8_t)((bytes + 36) >> 8), (uint8_t)((bytes + 36) >> 16),
        (uint8_t)((bytes + 36) >> 24), 'W','A','V','E','f','m','t',' ', 16,0,0,0, 1,0, 2,0,
        0x44,0xAC,0,0, 0x10,0xB1,2,0, 4,0, 16,0, 'd','a','t','a',
        (uint8_t)bytes, (uint8_t)(bytes >> 8), (uint8_t)(bytes >> 16), (uint8_t)(bytes >> 24) };
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, f);
}

/* Append `n` stereo frames to a channel's outputs. */
static void emit(channel *c, const int16_t *pcm, uint32_t n) {
    c->frames += n;
    if (!c->dump) {
        const char *prefix = getenv("PES6_AUDIO_DUMP");
        if (prefix && *prefix) {
            char path[512];
            snprintf(path, sizeof path, "%s_ch%d.wav", prefix, (int)(c - g_ch));
            if ((c->dump = fopen(path, "wb")) != NULL) wav_header(c->dump, 0);
        }
    }
    if (c->dump) {
        fwrite(pcm, 4, n, c->dump);
        c->dump_bytes += n * 4;
    }
    if (!atomic_load(&g_sink)) return;

    uint32_t wr = atomic_load(&c->wr), rd = atomic_load(&c->rd);
    if (wr - rd + n > RING_FRAMES) { g_dropped += n; return; }     /* host is not keeping up */
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t at = ((wr + i) & (RING_FRAMES - 1)) * 2;
        c->ring[at] = pcm[i * 2];
        c->ring[at + 1] = pcm[i * 2 + 1];
    }
    atomic_store(&c->wr, wr + n);
}

/* Common body of the output calls. Returns the guest result. */
static uint32_t output(channel *c, uint32_t lvol, uint32_t rvol, uint32_t buf, int blocking) {
    if (!c) return ERROR_AUDIO_INVALID_CH;
    const uint32_t n = c->len && c->len <= MAX_BLOCK ? c->len : 256;
    const uint64_t dur = (uint64_t)n * 1000000ull / RATE;
    uint64_t now = psp_time_usec();
    if (c->busy_until > now && !blocking) return ERROR_AUDIO_CHANNEL_BUSY;

    /* Take the samples now: the caller is free to reuse its buffer as soon
     * as we return, and on hardware they are copied at this point too. */
    static int16_t pcm[MAX_BLOCK * 2];
    const int mono = (c->format & FORMAT_MONO) != 0;
    const int16_t *src = buf ? (const int16_t *)psp_mem_ptr(buf, n * (mono ? 2u : 4u)) : NULL;
    if (lvol > 0x8000) lvol = 0x8000;
    if (rvol > 0x8000) rvol = 0x8000;
    for (uint32_t i = 0; i < n; i++) {
        const int l = src ? src[mono ? i : i * 2] : 0, r = src ? src[mono ? i : i * 2 + 1] : 0;
        pcm[i * 2] = (int16_t)((l * (int)lvol) >> 15);
        pcm[i * 2 + 1] = (int16_t)((r * (int)rvol) >> 15);
    }
    emit(c, pcm, n);
    c->blocks++;

    /* The block starts when the previous one ends. If that moment has already
     * passed, the thread was kept off the CPU (guest threads are cooperative:
     * a 25 ms match frame on the main thread holds the sound threads back),
     * and it must be allowed to catch up -- several blocks back to back with
     * no wait -- or every frame would lose a slice of sound for good. Only
     * after a real pause (loading, a stopped stream) does the timeline
     * restart from now. */
    now = psp_time_usec();
    const uint64_t start = c->busy_until > now || now - c->busy_until < CATCHUP_USEC ? c->busy_until : now;
    c->busy_until = start + dur;
    if (start > now) psp_thread_sleep_usec(start - now);   /* until the previous block ends */
    return n;
}

/* Mark the queued tail as an old stream to fade out and discard: the new stream starts at cut_end. */
static void cut_tail(channel *c, int fade_frames) {
    const uint32_t wr = atomic_load(&c->wr), rd = atomic_load(&c->rd);
    const uint32_t q = wr - rd;
    if (!q) {
        atomic_store_explicit(&c->cut_on, 0, memory_order_release);
        c->fade_out = 0; c->fade_out_total = 0;
        return;
    }
    uint32_t f = q < (uint32_t)fade_frames ? q : (uint32_t)fade_frames;
    c->cut_end = wr;
    c->fade_out = (int)f;
    c->fade_out_total = (int)f;
    atomic_store_explicit(&c->cut_on, 1, memory_order_release);
}

/* int sceAudioChReserve(int channel, int samplecount, int format) */
static void hle_ChReserve(void) {
    int32_t ch = (int32_t)psp_arg(0);
    if (ch < 0)
        for (int i = CHANNELS - 1; i >= 0; i--)
            if (!g_ch[i].reserved) { ch = i; break; }
    if (ch < 0 || ch >= CHANNELS || g_ch[ch].reserved) { psp_ret(ERROR_AUDIO_NO_CHANNELS); return; }
    channel *c = &g_ch[ch];
    /* Reusing a channel whose previous sound is still queued: fade/discard that old tail through
     * cut_end and let the new stream start clean (full cushion) after it. */
    if (!atomic_load_explicit(&c->cut_on, memory_order_acquire)) cut_tail(c, REUSE_FADE);
    if (probe_enabled()) {
        const uint32_t q = atomic_load(&c->wr) - atomic_load(&c->rd);
        fprintf(stderr, "[audio] t=%.3f ch%d reserve len=%u fmt=0x%x (queued %u, cut %d) scene %u\n",
                pes6_audio_clock(), ch, psp_arg(1), psp_arg(2), q, atomic_load(&c->cut_on),
                psp_read32(PES6_SCENE_STACK));
    }
    c->reserved = 1;
    c->len = psp_arg(1);
    c->format = psp_arg(2);
    c->busy_until = 0;
    atomic_store_explicit(&c->reset_req, 1, memory_order_release);
    psp_ret((uint32_t)ch);
}

static void hle_ChRelease(void) {
    channel *c = ch_arg();
    if (!c) { psp_ret(ERROR_AUDIO_INVALID_CH); return; }
    const uint32_t q = atomic_load(&c->wr) - atomic_load(&c->rd);
    if (probe_enabled() && q)
        fprintf(stderr, "[audio] t=%.3f ch%d release with %u frames still queued (%.1f ms): fading out scene %u\n",
                pes6_audio_clock(), (int)(c - g_ch), q, (double)q * 1000.0 / RATE, psp_read32(PES6_SCENE_STACK));
    /* The game stops the menu music when the crowd starts: the queue is still playing, so instead of
     * dropping it (a step in the waveform, heard as a crack) it fades out over ~12 ms and stops. */
    cut_tail(c, RELEASE_FADE);
    c->reserved = 0;
    psp_ret(0);
}

/* (channel, vol, buf)  and  (channel, leftvol, rightvol, buf) */
static void hle_OutputBlocking(void)       { psp_ret(output(ch_arg(), psp_arg(1), psp_arg(1), psp_arg(2), 1)); }
static void hle_Output(void)               { psp_ret(output(ch_arg(), psp_arg(1), psp_arg(1), psp_arg(2), 0)); }
static void hle_OutputPannedBlocking(void) { psp_ret(output(ch_arg(), psp_arg(1), psp_arg(2), psp_arg(3), 1)); }
static void hle_OutputPanned(void)         { psp_ret(output(ch_arg(), psp_arg(1), psp_arg(2), psp_arg(3), 0)); }

/* Frames of the queued block still to be played. */
static void hle_GetChannelRestLength(void) {
    channel *c = ch_arg();
    if (!c) { psp_ret(ERROR_AUDIO_INVALID_CH); return; }
    const uint64_t now = psp_time_usec();
    psp_ret(c->busy_until > now ? (uint32_t)((c->busy_until - now) * RATE / 1000000ull) : 0);
}

static void hle_SetChannelDataLen(void) {
    channel *c = ch_arg();
    if (!c) { psp_ret(ERROR_AUDIO_INVALID_CH); return; }
    c->len = psp_arg(1);
    psp_ret(0);
}

static void hle_ChangeChannelConfig(void) {
    channel *c = ch_arg();
    if (!c) { psp_ret(ERROR_AUDIO_INVALID_CH); return; }
    c->format = psp_arg(1);
    psp_ret(0);
}

static void hle_ChangeChannelVolume(void) { psp_ret(ch_arg() ? 0 : ERROR_AUDIO_INVALID_CH); }

void pes6_audio_init(void) {
    psp_hle_register(0x5EC81C55, "sceAudio", "sceAudioChReserve",            hle_ChReserve);
    psp_hle_register(0x6FC46853, "sceAudio", "sceAudioChRelease",            hle_ChRelease);
    psp_hle_register(0x8C1009B2, "sceAudio", "sceAudioOutput",               hle_Output);
    psp_hle_register(0x136CAF51, "sceAudio", "sceAudioOutputBlocking",       hle_OutputBlocking);
    psp_hle_register(0xE2D56B2D, "sceAudio", "sceAudioOutputPanned",         hle_OutputPanned);
    psp_hle_register(0x13F592BC, "sceAudio", "sceAudioOutputPannedBlocking", hle_OutputPannedBlocking);
    psp_hle_register(0xB011922F, "sceAudio", "sceAudioGetChannelRestLength", hle_GetChannelRestLength);
    psp_hle_register(0xE9D97901, "sceAudio", "sceAudioGetChannelRestLen",    hle_GetChannelRestLength);
    psp_hle_register(0xCB2E439E, "sceAudio", "sceAudioSetChannelDataLen",    hle_SetChannelDataLen);
    psp_hle_register(0x95FD0C2D, "sceAudio", "sceAudioChangeChannelConfig",  hle_ChangeChannelConfig);
    psp_hle_register(0xB7E1D8E7, "sceAudio", "sceAudioChangeChannelVolume",  hle_ChangeChannelVolume);
}

/* Only with no host stream running: what was queued for the old one would come out late. */
void pes6_audio_flush(void) {
    for (int k = 0; k < CHANNELS; k++) {
        channel *c = &g_ch[k];
        atomic_store(&c->rd, atomic_load(&c->wr));
        c->primed = 0;
        c->played = 0;
        c->fade_in = 0;
        c->fade_out = 0;
        c->fade_out_total = 0;
        atomic_store_explicit(&c->cut_on, 0, memory_order_release);
        c->starved = 0;
        atomic_store_explicit(&c->reset_req, 0, memory_order_release);
    }
}

/* PES6_AUDIO_LOG=1: once a second, the mixed peak (how close to clipping) and the least audio queued
 * (how close the ring came to running dry). A crackle without a frame drop is one of the two. */
static uint64_t g_probe_frames, g_probe_peak, g_probe_minq = 0xFFFFFFFFu;

unsigned pes6_audio_underruns(void) { return atomic_load(&g_underruns); }

void pes6_audio_set_sink(int active) { atomic_store(&g_sink, active); }
int pes6_audio_sink_active(void) { return atomic_load(&g_sink); }

/* Bring a mixed sample into 16 bits. Below the knee it is untouched; above,
 * it is bent smoothly towards full scale instead of being cut flat, so a loud
 * effect over the music is compressed rather than turned into crackle. */
/* The final stage: a limiter with headroom, not the flat clipping the GE does. A feed-forward peak
 * limiter (instant attack, ~80 ms release) keeps 0,5 dB of margin, so a loud goal or the crowd over
 * the music is turned down for a moment instead of cut flat; the hard guard at full scale should
 * never be reached. PES6_AUDIO_SOFT=1 keeps the old smooth knee, PES6_AUDIO_LIMIT=0 the PSP's flat
 * clipping, for comparing by ear. */
static int g_soft = -1, g_nolimit = -1;
static float g_lim = 1.0f;                  /* the limiter's current gain */
static uint64_t g_lim_samples, g_lim_hard;  /* samples it turned down, and the ones over full scale */
static inline int16_t out_limit(int v) {
    if (g_soft < 0) {
        const char *e = getenv("PES6_AUDIO_SOFT");
        g_soft = !!(e && *e == '1');
        const char *n = getenv("PES6_AUDIO_LIMIT");
        g_nolimit = n && *n == '0';
    }
    if (g_soft) {
        enum { KNEE = 22000, ROOM = 32767 - KNEE };
        const int a = v < 0 ? -v : v;
        if (a <= KNEE) return (int16_t)v;
        const int over = a - KNEE;
        const int lim = KNEE + (int)((int64_t)over * ROOM / (over + ROOM));
        return (int16_t)(v < 0 ? -lim : lim);
    }
    if (g_nolimit) return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
    const float x = (float)v / 32768.0f;
    const float a = x < 0 ? -x : x;
    const float target = a > 0.94f ? 0.94f / a : 1.0f;
    /* Instant attack (no sample can pass above 0.94) and ~80 ms release at 44.1 kHz: a fast
     * transient is turned down at once instead of clipping on the hard guard (the 1-8 samples
     * "over full scale" seen in the device log). */
    if (target < g_lim) g_lim = target;
    else g_lim += (target - g_lim) * 0.0003f;
    if (g_lim > 1.0f) g_lim = 1.0f;
    if (g_lim < 0.94f) g_lim_samples++;
    float y = x * g_lim;
    if (y > 0.999f || y < -0.999f) { g_lim_hard++; y = y > 0 ? 0.999f : -0.999f; }
    return (int16_t)(y * 32767.0f);
}

/* A released/reused channel first plays its old tail with a short fade and drops the remainder
 * before cut_end; then the new stream can start from scratch with the full cushion. */
static void reset_stream_state(channel *c) {
    c->primed = 0;
    c->played = 0;
    c->fade_in = 0;
    c->starved = 0;
    c->idle_pulls = 0;
    c->idle_wr = atomic_load(&c->wr);
    c->frac = 0;
    c->ratio = 1.0f;
}
static void clear_host_state(channel *c) {
    reset_stream_state(c);
    c->fade_out = 0;
    c->fade_out_total = 0;
    atomic_store_explicit(&c->cut_on, 0, memory_order_release);
}

/* Host audio thread: mix what the channels have queued into `out`. */
void pes6_audio_pull(int16_t *out, int frames) {
    if (g_resample < 0) {
        const char *r = getenv("PES6_AUDIO_RESAMPLE");
        g_resample = r && *r == '1';
        for (int k = 0; k < CHANNELS; k++) g_ch[k].ratio = 1.0f;
    }
    (void)probe_enabled();
    static int mix[4096 * 2];
    while (frames > 0) {
        const int chunk = frames > 4096 ? 4096 : frames;
        memset(mix, 0, (size_t)chunk * 2 * sizeof mix[0]);
        for (int k = 0; k < CHANNELS; k++) {
            channel *c = &g_ch[k];
            if (atomic_exchange_explicit(&c->reset_req, 0, memory_order_acquire)) reset_stream_state(c);
            uint32_t rd = atomic_load(&c->rd);
            uint32_t wr = atomic_load(&c->wr);
            if (atomic_load_explicit(&c->cut_on, memory_order_acquire)) {
                const uint32_t end = c->cut_end;
                const int32_t left = (int32_t)(end - rd);
                if (left > 0) {
                    if (c->fade_out > 0) {
                        const uint32_t avail = (uint32_t)left;
                        uint32_t take = avail < (uint32_t)chunk ? avail : (uint32_t)chunk;
                        if ((uint32_t)c->fade_out < take) take = (uint32_t)c->fade_out;
                        const int total = c->fade_out_total > 0 ? c->fade_out_total : 1;
                        for (uint32_t i = 0; i < take; i++) {
                            const uint32_t at = ((rd + i) & (RING_FRAMES - 1)) * 2;
                            const int g = c->fade_out * 256 / total;
                            mix[i * 2] += c->ring[at] * g / 256;
                            mix[i * 2 + 1] += c->ring[at + 1] * g / 256;
                            c->fade_out--;
                        }
                        rd += take;
                        atomic_store(&c->rd, rd);
                        if (c->fade_out <= 0) {
                            atomic_store(&c->rd, end);      /* discard what is left of the old stream */
                            clear_host_state(c);
                        }
                    } else {
                        atomic_store(&c->rd, end);
                        clear_host_state(c);
                    }
                    continue;                               /* the new stream starts on the next pull */
                }
                clear_host_state(c);
                rd = atomic_load(&c->rd);
                wr = atomic_load(&c->wr);
            }
            uint32_t n = wr - rd;
            /* Keep a cushion: the guest delivers in bursts (see output()), so a channel only starts
             * once it has PREBUFFER queued. After running dry (a load, a stall) a small cushion is
             * enough to resume: the guest catches up in one burst, and waiting for the full cushion
             * again was a short silence heard as a stop. A channel that has stopped being fed plays
             * out what is left. */
            c->idle_pulls = wr == c->idle_wr ? c->idle_pulls + 1 : 0;
            c->idle_wr = wr;
            uint32_t base_cushion = PREBUFFER;
            if (pes6_settings_current.latency == LATENCY_LOW) base_cushion /= 2;
            else if (pes6_settings_current.latency == LATENCY_HIGH) base_cushion *= 2;
            uint32_t cushion = base_cushion;
            if (atomic_load(&g_boost_until_us) > host_usec_now()) cushion *= 2;  /* a load is stalling the guest */
            if (!c->primed) {
                if (n == 0) continue;
                /* First start (or a new stream after pes6_audio_cut): the full cushion, boosted
                 * during loads. After running dry while playing, restore the normal cushion instead
                 * of resuming with a tiny one: a recovery at 17-27 ms left the channel permanently
                 * one hitch away from another crackle (seen in the Retroid log after a 970 ms stall). */
                const uint32_t need = c->played ? base_cushion : cushion;
                if (n < need && c->idle_pulls < 8) continue;
                c->primed = 1;
                c->played = 1;
                c->fade_in = 512;               /* start from silence: no click */
                c->starved = 0;
            }
            uint32_t take = n < (uint32_t)chunk ? n : (uint32_t)chunk;
            int dry = 0;
            if (take < (uint32_t)chunk) {
                if (!c->starved) {
                    c->starved = 1;
                    atomic_fetch_add(&g_underruns, 1);
                    if (probe_enabled())
                        fprintf(stderr, "[audio] t=%.3f underrun ch%d: %u of %d frames queued "
                                "(cushion %u, played %d, idle %d, scene %u)\n",
                                pes6_audio_clock(), k, take, chunk, base_cushion, c->played, c->idle_pulls,
                                psp_read32(PES6_SCENE_STACK));
                }
                if (take > 0 && c->idle_pulls < 8) dry = 1;
                pes6_audio_boost(2);
                c->primed = 0;
            } else {
                c->starved = 0;
            }
            if (take == 0) continue;
            if (g_resample > 0) {
                /* PPSSPP's AudioSyncMode RESAMPLE: if the emulated clock and the device drift apart, read
                 * the ring slightly faster or slower instead of letting it run dry or build up. At the
                 * nominal rate (ratio 1) the samples go through untouched, which is the normal case. */
                const float fill = (float)take;
                float want = 1.0f;
                if (fill < (float)cushion * 0.8f) want = 0.998f;
                else if (fill > (float)cushion * 1.4f) want = 1.002f;
                c->ratio += (want - c->ratio) * 0.05f;
                if (fabsf(c->ratio - 1.0f) < 0.0002f) c->ratio = 1.0f;
            }
            const uint32_t fade_tail = dry && take < 512 ? take : 512;
            if (g_resample > 0 && c->ratio != 1.0f) {
                float pos = c->frac;
                uint32_t i = 0;
                for (; i < take; i++) {
                    const uint32_t base = (uint32_t)pos;
                    if (rd + base + 1 >= wr) break;          /* the two frames this sample needs are not there */
                    const float fr = pos - (float)base;
                    const uint32_t a = ((rd + base) & (RING_FRAMES - 1)) * 2, b = ((rd + base + 1) & (RING_FRAMES - 1)) * 2;
                    int l = (int)((float)c->ring[a] + ((float)c->ring[b] - (float)c->ring[a]) * fr);
                    int r = (int)((float)c->ring[a + 1] + ((float)c->ring[b + 1] - (float)c->ring[a + 1]) * fr);
                    if (dry && take - i <= fade_tail) { const int g = (int)(take - i) * 256 / (int)fade_tail; l = l * g / 256; r = r * g / 256; }
                    if (c->fade_in > 0) { const int g = 512 - c->fade_in--; l = l * g / 512; r = r * g / 512; }
                    mix[i * 2] += l;
                    mix[i * 2 + 1] += r;
                    pos += c->ratio;
                }
                const uint32_t used = (uint32_t)pos;
                c->frac = pos - (float)used;
                if (used == 0 && take > 0) { c->ratio = 1.0f; }  /* never stall on interpolation */
                atomic_store(&c->rd, rd + used);
            } else {
                c->frac = 0;
                for (uint32_t i = 0; i < take; i++) {
                    const uint32_t at = ((rd + i) & (RING_FRAMES - 1)) * 2;
                    int l = c->ring[at], r = c->ring[at + 1];
                    if (dry && take - i <= fade_tail) { const int g = (int)(take - i) * 256 / (int)fade_tail; l = l * g / 256; r = r * g / 256; }
                    if (c->fade_in > 0) { const int g = 512 - c->fade_in--; l = l * g / 512; r = r * g / 512; }
                    mix[i * 2] += l;
                    mix[i * 2 + 1] += r;
                }
                atomic_store(&c->rd, rd + take);
            }
        }
        const int vol = pes6_settings_current.vol;
        if (pes6_settings_current.mono)
            for (int i = 0; i < chunk; i++) mix[i * 2] = mix[i * 2 + 1] = (mix[i * 2] + mix[i * 2 + 1]) / 2;
        /* Only the channels that are being fed: a silent one is always empty and would say nothing. */
        uint32_t queued_min = 0xFFFFFFFFu;
        for (int k = 0; k < CHANNELS; k++) {
            channel *c = &g_ch[k];
            const uint32_t wr = atomic_load(&c->wr);
            if (!c->played || wr == c->probe_wr) continue;
            c->probe_wr = wr;
            const uint32_t q = wr - atomic_load(&c->rd);
            if (q < queued_min) queued_min = q;
        }
        voice_mix(mix, chunk);               /* el comentarista, bajo el volumen general y el limitador */
        for (int i = 0; i < chunk * 2; i++) {
            const int v = mix[i] * vol / 100;
            const unsigned a = (unsigned)(v < 0 ? -v : v);
            if (a > g_probe_peak) g_probe_peak = a;
            out[i] = out_limit(v);
        }
        rec_push(out, chunk);
        if (g_probe_on && queued_min < g_probe_minq) g_probe_minq = queued_min;
        if (g_probe_on) {
            g_probe_frames += (uint64_t)chunk;
            if (g_probe_frames >= RATE) {
                fprintf(stderr, "[audio] t=%.3f peak %llu%% of full scale, least queued %llu frames (%.0f ms), "
                        "limited %.1f%%, over full scale %llu, underruns %u\n",
                        pes6_audio_clock(),
                        (unsigned long long)(g_probe_peak * 100 / 32768), (unsigned long long)g_probe_minq,
                        (double)g_probe_minq * 1000.0 / RATE,
                        100.0 * (double)g_lim_samples / (double)g_probe_frames,
                        (unsigned long long)g_lim_hard, atomic_load(&g_underruns));
                g_probe_frames = 0; g_probe_peak = 0; g_probe_minq = 0xFFFFFFFFu;
                g_lim_samples = 0; g_lim_hard = 0;
            }
        }
        out += chunk * 2;
        frames -= chunk;
    }
}

void pes6_audio_report(FILE *out) {
    rec_finish();
    for (int k = 0; k < CHANNELS; k++) {
        channel *c = &g_ch[k];
        if (c->dump) { wav_header(c->dump, c->dump_bytes); fclose(c->dump); c->dump = NULL; }
        if (!c->blocks) continue;
        fprintf(out, "audio ch%d: %llu blocks, %.1f s of sound\n", k, (unsigned long long)c->blocks,
                (double)c->frames / RATE);
    }
    if (atomic_load(&g_underruns)) fprintf(out, "audio: %u underruns (a channel ran dry while being fed)\n", atomic_load(&g_underruns));
    if (g_dropped) fprintf(out, "audio: %.1f s dropped (host sink full)\n", (double)g_dropped / RATE);
}
