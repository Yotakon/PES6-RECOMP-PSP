/* PES6PORT — decrypt PSP_GAME/SYSDIR/EBOOT.BIN of any PSP ISO to a plain ELF.
 *
 * The port already decrypts the EBOOT of the disc it plays (runtime/common/iso_eboot.c,
 * third_party/pspdecrypt). This is the same path as a host tool, for the analysis of other
 * builds: PES 2010 and PES 2011 PSP share most of their engine with PES 6, and their EBOOT
 * is the reference for the functions an overlay calls (docs/50).
 *
 * Build and use (aarch64 Termux or a PC; needs clang and libstdc++):
 *   bash tools/decrypt_eboot.sh "PES 2010.iso" build/EBOOT_2010.elf
 *
 * or by hand:
 *   clang -O2 -o decrypt_eboot tools/decrypt_eboot.c runtime/common/iso_eboot.c \
 *       third_party/pspdecrypt/pspdecrypt_shim.cpp third_party/pspdecrypt/PrxDecrypter.cpp \
 *       third_party/pspdecrypt/libkirk/*.c -I third_party/pspdecrypt \
 *       -I third_party/pspdecrypt/libkirk -I runtime/common -lstdc++ -lm
 *
 * Exit: 0 decrypted, 1 the ISO's EBOOT could not be decrypted, 2 usage or I/O.
 */
#include <stdio.h>
#include <string.h>

int pes6_iso_eboot(int fd, const char *out_path);
const char *pes6_iso_eboot_message(int code);

/* iso_eboot.c's messages ask lang.c for the language; this tool has no menu. */
int pes6_lang;

static void usage(const char *me) {
    fprintf(stderr, "usage: %s <game.iso> <out.elf>\n", me);
    fprintf(stderr, "  Decrypts PSP_GAME/SYSDIR/EBOOT.BIN to a plain ELF (pspdecrypt).\n");
    fprintf(stderr, "  An ISO whose EBOOT is already an ELF is copied as is.\n");
}

int main(int argc, char **argv) {
    if (argc == 2 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) { usage(argv[0]); return 0; }
    if (argc != 3) { usage(argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    const int rc = pes6_iso_eboot(fileno(f), argv[2]);
    fclose(f);
    if (rc != 0) {
        fprintf(stderr, "%s: %s (%d)\n", argv[1], pes6_iso_eboot_message(rc), rc);
        return 1;
    }
    fprintf(stderr, "%s -> %s\n", argv[1], argv[2]);
    return 0;
}
