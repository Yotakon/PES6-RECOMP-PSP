/* PES6PORT — sceAudio output channels. See audio.c. */
#ifndef PES6_AUDIO_H
#define PES6_AUDIO_H

#include <stdint.h>
#include <stdio.h>

/* Take over the sceAudio calls. Call once, after psp_hle_init(). */
void pes6_audio_init(void);
void pes6_audio_report(FILE *out);

/* A host with an audio device: enable the sink, then call pes6_audio_pull
 * from the device's callback for `frames` stereo 16-bit frames at 44.1 kHz. */
void pes6_audio_set_sink(int active);
void pes6_audio_flush(void);
unsigned pes6_audio_underruns(void);
int pes6_audio_sink_active(void);
void pes6_audio_pull(int16_t *out, int frames);
/* Keep a deeper cushion of mixed audio for a few seconds: the guest stalls while it loads (lineup,
 * match start) and the ring would run dry mid-block. Latency goes up only during that window. */
void pes6_audio_boost(int seconds);
/* Each channel's busy_until (guest usec, 8 values): save (set 0) or put back (set 1) with a rollback
 * snapshot, or the sound threads sleep on the other timeline (docs/27 §12). */
void pes6_audio_timeline(uint64_t *busy, int set);

#endif
