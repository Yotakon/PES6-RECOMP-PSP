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
#include "commentary.h"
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
#define PREBUFFER     4096u           /* frames queued before a channel plays (~93 ms) */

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
    int      fade_out;               /* host side: the game stopped it; fade the queue out and stop */
    int      dying;                  /* host side: fading out after the game released it */
    uint32_t idle_wr;                /* host side: wr at the previous pull */
    int      idle_pulls;
    FILE    *dump;
    uint32_t dump_bytes;
    uint64_t blocks, frames;
    uint32_t probe_wr;               /* wr at the last PES6_AUDIO_LOG line */
    float    ratio, frac;            /* resampling (PES6_AUDIO_RESAMPLE): rate and phase */
    uint64_t yk_cursor;              /* Yakumo sink: where this channel mixes next */
} channel;

static channel g_ch[CHANNELS];
static atomic_int g_sink;
static uint64_t g_dropped;
static atomic_uint g_underruns;
static int64_t g_boost_until_us;          /* host time until the deeper cushion is kept */
static int g_probe_on = -1;               /* PES6_AUDIO_LOG=1 */
static int g_resample = -1;               /* PES6_AUDIO_RESAMPLE=1: absorb a clock drift by resampling */

static int64_t host_usec_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

void pes6_audio_boost(int seconds) {
    if (seconds > 0) g_boost_until_us = host_usec_now() + (int64_t)seconds * 1000000;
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

/* Output buffer of Yakumo's AudioSink (TeamGDB/Yakumo, MIT, see NOTICE), ported to C: one mix ring,
 * each channel adds at its own cursor, the device takes from the front and frames nobody wrote are
 * silence -- no re-buffering and no fades. Test branch: PES6_AUDIO_YAKUMO=0 goes back to ours. */
#define YK_RING 8192u
#define YK_PREBUFFER 2048u
static pthread_mutex_t g_yk_lock = PTHREAD_MUTEX_INITIALIZER;
static int32_t g_yk_ring[YK_RING * 2];
static uint64_t g_yk_read, g_yk_end, g_yk_silent, g_yk_dropped;

static int yakumo(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("PES6_AUDIO_YAKUMO");
        on = !(e && *e == '0');
        fprintf(stderr, "[audio] sink: %s\n", on ? "Yakumo" : "PES6");
    }
    return on;
}

/* Take `n` frames off the front (into `out`, or dropped when NULL). Lock held. */
static void yk_retire(uint64_t n, int *out) {
    const uint64_t have = g_yk_end > g_yk_read ? g_yk_end - g_yk_read : 0;
    if (n > have) g_yk_silent += n - have;
    for (uint64_t i = 0; i < n; i++) {
        const uint32_t at = (uint32_t)((g_yk_read + i) % YK_RING) * 2;
        if (out) { out[i * 2] = g_yk_ring[at]; out[i * 2 + 1] = g_yk_ring[at + 1]; }
        g_yk_ring[at] = g_yk_ring[at + 1] = 0;
    }
    g_yk_read += n;
}

static void yk_mix(channel *c, const int16_t *pcm, uint32_t n) {
    pthread_mutex_lock(&g_yk_lock);
    if (n > YK_RING) { pcm += (n - YK_RING) * 2; c->yk_cursor += n - YK_RING; n = YK_RING; }
    if (c->yk_cursor < g_yk_read + YK_PREBUFFER / 4) c->yk_cursor = g_yk_read + YK_PREBUFFER;
    const uint64_t end = c->yk_cursor + n;
    if (end > g_yk_read + YK_RING) {
        const uint64_t excess = end - (g_yk_read + YK_RING);
        g_yk_dropped += excess;
        yk_retire(excess, NULL);
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t at = (uint32_t)((c->yk_cursor + i) % YK_RING) * 2;
        /* saturate on every add, as the original does */
        for (int s = 0; s < 2; s++) {
            const int v = g_yk_ring[at + s] + pcm[i * 2 + s];
            g_yk_ring[at + s] = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        }
    }
    c->yk_cursor += n;
    if (c->yk_cursor > g_yk_end) g_yk_end = c->yk_cursor;
    pthread_mutex_unlock(&g_yk_lock);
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
    if (yakumo()) { yk_mix(c, pcm, n); return; }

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

/* int sceAudioChReserve(int channel, int samplecount, int format) */
static void hle_ChReserve(void) {
    int32_t ch = (int32_t)psp_arg(0);
    if (ch < 0)
        for (int i = CHANNELS - 1; i >= 0; i--)
            if (!g_ch[i].reserved) { ch = i; break; }
    if (ch < 0 || ch >= CHANNELS || g_ch[ch].reserved) { psp_ret(ERROR_AUDIO_NO_CHANNELS); return; }
    g_ch[ch].reserved = 1;
    g_ch[ch].dying = 0;                       /* a new sound on it is not the old one fading */
    g_ch[ch].fade_out = 0;
    g_ch[ch].len = psp_arg(1);
    g_ch[ch].format = psp_arg(2);
    g_ch[ch].busy_until = 0;
    psp_ret((uint32_t)ch);
}

static void hle_ChRelease(void) {
    channel *c = ch_arg();
    if (!c) { psp_ret(ERROR_AUDIO_INVALID_CH); return; }
    if (g_probe_on > 0) {
        const uint32_t q = atomic_load(&c->wr) - atomic_load(&c->rd);
        if (q) fprintf(stderr, "[audio] release with %u frames still queued (%.1f ms): fading out\n", q, (double)q * 1000.0 / RATE);
    }
    /* The game stops the menu music when the crowd starts: the queue is still playing, so instead of
     * dropping it (a step in the waveform, heard as a crack) it fades out over ~12 ms and stops. */
    if (atomic_load(&c->wr) != atomic_load(&c->rd)) { c->fade_out = 512; c->dying = 1; }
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
    pthread_mutex_lock(&g_yk_lock);
    memset(g_yk_ring, 0, sizeof g_yk_ring);
    g_yk_end = g_yk_read;
    for (int k = 0; k < CHANNELS; k++) g_ch[k].yk_cursor = 0;
    pthread_mutex_unlock(&g_yk_lock);
    for (int k = 0; k < CHANNELS; k++) {
        atomic_store(&g_ch[k].rd, atomic_load(&g_ch[k].wr));
        g_ch[k].primed = 0;
        g_ch[k].played = 0;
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
    /* attack ~0,1 ms, release ~80 ms at 44,1 kHz: fast enough for a transient, slow enough to
     * not pump on the crowd. */
    g_lim += (target - g_lim) * (target < g_lim ? 0.20f : 0.0003f);
    if (g_lim > 1.0f) g_lim = 1.0f;
    if (g_lim < 0.94f) g_lim_samples++;
    float y = x * g_lim;
    if (y > 0.999f || y < -0.999f) { g_lim_hard++; y = y > 0 ? 0.999f : -0.999f; }
    return (int16_t)(y * 32767.0f);
}

/* Host audio thread: mix what the channels have queued into `out`. */
void pes6_audio_pull(int16_t *out, int frames) {
    if (g_probe_on < 0) {
        const char *e = getenv("PES6_AUDIO_LOG");
        g_probe_on = e && *e == '1';
        const char *r = getenv("PES6_AUDIO_RESAMPLE");
        g_resample = r && *r == '1';
        for (int k = 0; k < CHANNELS; k++) g_ch[k].ratio = 1.0f;
    }
    static int mix[4096 * 2];
    while (frames > 0) {
        const int chunk = frames > 4096 ? 4096 : frames;
        memset(mix, 0, (size_t)chunk * 2 * sizeof mix[0]);
        if (yakumo()) {
            pthread_mutex_lock(&g_yk_lock);
            yk_retire((uint64_t)chunk, mix);
            pthread_mutex_unlock(&g_yk_lock);
        } else for (int k = 0; k < CHANNELS; k++) {
            channel *c = &g_ch[k];
            uint32_t rd = atomic_load(&c->rd);
            const uint32_t wr = atomic_load(&c->wr);
            uint32_t n = wr - rd;
            /* Keep a cushion: the guest delivers in bursts (see output()), so
             * a channel only starts once it has PREBUFFER queued, and goes
             * back to buffering if it runs dry. A channel that has stopped
             * being fed plays out what is left. */
            c->idle_pulls = wr == c->idle_wr ? c->idle_pulls + 1 : 0;
            c->idle_wr = wr;
            uint32_t cushion = PREBUFFER;
            if (pes6_settings_current.latency == LATENCY_LOW) cushion /= 2;
            else if (pes6_settings_current.latency == LATENCY_HIGH) cushion *= 2;
            if (g_boost_until_us > host_usec_now()) cushion *= 3;    /* a load is stalling the guest */
            if (!c->primed) {
                /* The first time, the full cushion; after running dry (a load, a stall) a quarter of
                 * it: waiting the whole ~70 ms again was a short silence heard as a stop. */
                const uint32_t need = c->played ? cushion / 4 : cushion;
                if (n < need && c->idle_pulls < 8) continue;
                c->primed = 1;
                c->played = 1;
                c->fade_in = 512;               /* start from silence: no click */
            }
            if (n < (uint32_t)chunk) {
                c->primed = 0;
                if (n && c->idle_pulls < 8) { atomic_fetch_add(&g_underruns, 1); pes6_audio_boost(2); }
            }
            if (c->fade_out == 0 && c->dying) {          /* the fade finished: discard the rest */
                c->dying = 0;
                atomic_store(&c->rd, atomic_load(&c->wr));
                c->played = 0;
                n = 0;
            }
            if (n > (uint32_t)chunk) n = (uint32_t)chunk;
            /* Running dry (a load or a stall holds the guest): fade the last frames out instead of
             * cutting the waveform, which crackled; and fade in when it restarts. */
            const int dry = !c->primed && n && c->idle_pulls < 8;
            if (g_resample > 0) {
                /* PPSSPP's AudioSyncMode RESAMPLE: if the emulated clock and the device drift apart, read
                 * the ring slightly faster or slower instead of letting it run dry or build up. At the
                 * nominal rate (ratio 1) the samples go through untouched, which is the normal case. */
                const float fill = (float)n;
                float want = 1.0f;
                if (fill < (float)cushion * 0.8f) want = 0.998f;
                else if (fill > (float)cushion * 1.4f) want = 1.002f;
                c->ratio += (want - c->ratio) * 0.05f;
                if (fabsf(c->ratio - 1.0f) < 0.0002f) c->ratio = 1.0f;
            }
            if (g_resample > 0 && c->ratio != 1.0f) {
                float pos = c->frac;
                uint32_t i = 0;
                for (; i < (uint32_t)chunk; i++) {
                    const uint32_t base = (uint32_t)pos;
                    if (rd + base + 1 >= wr) break;          /* the two frames this sample needs are not there */
                    const float fr = pos - (float)base;
                    const uint32_t a = ((rd + base) & (RING_FRAMES - 1)) * 2, b = ((rd + base + 1) & (RING_FRAMES - 1)) * 2;
                    int l = (int)((float)c->ring[a] + ((float)c->ring[b] - (float)c->ring[a]) * fr);
                    int r = (int)((float)c->ring[a + 1] + ((float)c->ring[b + 1] - (float)c->ring[a + 1]) * fr);
                    if (dry && n - i <= 512) { const int g = (int)(n - i); l = l * g / 512; r = r * g / 512; }
                    if (c->fade_in > 0) { const int g = 512 - c->fade_in--; l = l * g / 512; r = r * g / 512; }
                    if (c->fade_out > 0) { const int g = c->fade_out--; l = l * g / 512; r = r * g / 512; }
                    mix[i * 2] += l;
                    mix[i * 2 + 1] += r;
                    pos += c->ratio;
                }
                const uint32_t used = (uint32_t)pos;
                c->frac = pos - (float)used;
                atomic_store(&c->rd, rd + used);
            } else {
                c->frac = 0;
                for (uint32_t i = 0; i < n; i++) {
                    const uint32_t at = ((rd + i) & (RING_FRAMES - 1)) * 2;
                    int l = c->ring[at], r = c->ring[at + 1];
                    if (dry && n - i <= 512) { const int g = (int)(n - i); l = l * g / 512; r = r * g / 512; }
                    if (c->fade_in > 0) { const int g = 512 - c->fade_in--; l = l * g / 512; r = r * g / 512; }
                    if (c->fade_out > 0) { const int g = c->fade_out--; l = l * g / 512; r = r * g / 512; }
                    mix[i * 2] += l;
                    mix[i * 2 + 1] += r;
                }
                atomic_store(&c->rd, rd + n);
            }
        }
        pes6_commentary_mix(mix, chunk);            /* the commentator, over a ducked game */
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
        for (int i = 0; i < chunk * 2; i++) {
            const int v = mix[i] * vol / 100;
            const unsigned a = (unsigned)(v < 0 ? -v : v);
            if (a > g_probe_peak) g_probe_peak = a;
            out[i] = yakumo() ? (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v) : out_limit(v);
        }
        if (g_probe_on && queued_min < g_probe_minq) g_probe_minq = queued_min;
        if (g_probe_on) {
            g_probe_frames += (uint64_t)chunk;
            if (g_probe_frames >= RATE) {
                fprintf(stderr, "[audio] peak %llu%% of full scale, least queued %llu frames (%.0f ms), "
                        "limited %.1f%%, over full scale %llu, underruns %u\n",
                        (unsigned long long)(g_probe_peak * 100 / 32768), (unsigned long long)g_probe_minq,
                        (double)g_probe_minq * 1000.0 / RATE,
                        100.0 * (double)g_lim_samples / (double)g_probe_frames,
                        (unsigned long long)g_lim_hard, atomic_load(&g_underruns));
                if (yakumo())
                    fprintf(stderr, "[audio] Yakumo sink: silent %llu, dropped %llu frames so far\n",
                            (unsigned long long)g_yk_silent, (unsigned long long)g_yk_dropped);
                g_probe_frames = 0; g_probe_peak = 0; g_probe_minq = 0xFFFFFFFFu;
                g_lim_samples = 0; g_lim_hard = 0;
            }
        }
        out += chunk * 2;
        frames -= chunk;
    }
}

void pes6_audio_report(FILE *out) {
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
