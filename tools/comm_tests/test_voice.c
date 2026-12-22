/* La voz sobre clips reales del banco del usuario (no van en el repo):  ./test_voice s_sound.afs [clip...]
 * Escribe la voz mezclada a 44,1 kHz (mono, PCM crudo) en voice_<clip>.raw para compararla con otro decodificador. */
#include <stdio.h>
#include <stdlib.h>

#include "../../runtime/common/comm/voice.h"
#include "host_support.h"

int main(int argc, char **argv) {
    if (argc < 2) { printf("test_voice: sin banco, omitida\n"); return 0; }
    bank_t b;
    CHECK_EQ(bank_open(&b, argv[1]), 0);
    CHECK_EQ(voice_play(&b, 100, 3), 0);                      /* apagada: no suena */
    voice_start(100);
    CHECK_EQ(voice_play(&b, b.count, 3), 0);                  /* fuera del banco */
    static int mix[1024 * 2];
    for (int a = 2; a < argc; a++) {
        const uint32_t clip = (uint32_t)atoi(argv[a]);
        CHECK_EQ(voice_play(&b, clip, 3), 1);
        const int left = voice_left_24k();
        CHECK(left > 0);
        voice_pause(1);
        for (int i = 0; i < 1024 * 2; i++) mix[i] = 0;
        voice_mix(mix, 1024);
        CHECK_EQ(voice_left_24k(), left);                     /* en pausa no avanza */
        CHECK_EQ(mix[0], 0);
        voice_pause(0);
        char name[64];
        snprintf(name, sizeof name, "voice_%u.raw", clip);
        FILE *f = fopen(name, "wb");
        uint32_t frames = 0;
        while (voice_speaking()) {
            for (int i = 0; i < 1024 * 2; i++) mix[i] = 0;
            voice_mix(mix, 1024);
            for (int i = 0; i < 1024; i++) { const short s = (short)mix[i * 2]; CHECK_EQ(mix[i * 2], mix[i * 2 + 1]); fwrite(&s, 2, 1, f); }
            frames += 1024;
            CHECK(frames < 44100u * 120u);
        }
        fclose(f);
        CHECK_EQ(voice_left_24k(), 0);
        printf("  clip %u: %u muestras a 24 kHz\n", clip, (unsigned)left);
    }
    /* corte del PS2: 5 escalones de 735 muestras a (6 - n) / 6 y silencio */
    static int ref[1024 * 5 * 2], cut[1024 * 5 * 2];
    CHECK_EQ(voice_play(&b, 7000, 3), 1);
    voice_mix(ref, 1024 * 5);
    CHECK_EQ(voice_play(&b, 7000, 3), 1);
    voice_fade();
    CHECK(voice_left_24k() <= 5 * 735 * 24000 / 44100);
    voice_mix(cut, 1024 * 5);
    int heard = 0;
    for (int i = 0; i < 1024 * 5; i++) {
        const int want = i < 5 * 735 ? ref[i * 2] * (5 - i / 735) / 6 : 0;
        CHECK_EQ(cut[i * 2], want);
        heard |= want;
    }
    CHECK(heard != 0);
    CHECK_EQ(voice_speaking(), 0);
    voice_stop();
    bank_close(&b);
    printf(g_failures ? "FALLÓ (%d)\n" : "OK\n", g_failures);
    return g_failures != 0;
}
