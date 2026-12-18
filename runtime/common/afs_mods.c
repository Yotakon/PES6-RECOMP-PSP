/* PES6PORT — mods that replace members of the disc's .afs archives (docs/28).
 *
 * A game version may carry
 *
 *   mods/<id>/afs/<archive>/<slot>.bin
 *
 * e.g. mods/pech2026/afs/0_text.afs/2350.bin: the member of
 * PSP_GAME/USRDIR/<archive> that starts at 32 KB slot <slot> is read as that
 * file instead. The archive's directory (slot 0: pairs of start sector and
 * length in 2 KB sectors) must list a member starting there, and the
 * replacement must fit in the space it has; the bytes past its end keep the
 * disc's. The game reads members by raw sector extents, so the replacement is
 * laid over the disc image itself (psp_io_disc_patch). */
#include "afs_mods.h"

#include "psprecomp/hle.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AFS_SLOT 0x8000
#define AFS_SECTOR 0x800

/* Virtual extents (fake sectors past the image): one counter for every path, and below 2^20 sectors
 * so that sector * 2048 stays a positive 32-bit number (the game does that sum; docs/48). */
static uint32_t g_virt = 0x0FF000u;

static uint8_t *read_file(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = (uint8_t *)malloc(*len > 0 ? (size_t)*len : 1);
    if (d && fread(d, 1, (size_t)*len, f) != (size_t)*len) { free(d); d = NULL; }
    fclose(f);
    return d;
}

/* Bytes the archive's directory gives the member starting at `slot`, or -1. The directory runs
 * up to the first member, so it can take several slots (0_text.afs: 11 922 members). */
static int64_t member_room(FILE *iso, int64_t afs_off, uint32_t slot) {
    uint8_t dir[AFS_SLOT];
    const uint32_t start = slot * (AFS_SLOT / AFS_SECTOR);
    uint32_t first = UINT32_MAX;               /* sector of the first member: the directory's end */
    for (int64_t at = 0; at < (int64_t)first * AFS_SECTOR; at += AFS_SLOT) {
        if (fseek(iso, (long)(afs_off + at), SEEK_SET) != 0 || fread(dir, 1, sizeof dir, iso) != sizeof dir) return -1;
        for (size_t i = 0; i + 8 <= sizeof dir; i += 8) {
            uint32_t s = dir[i] | dir[i + 1] << 8 | dir[i + 2] << 16 | (uint32_t)dir[i + 3] << 24;
            uint32_t n = dir[i + 4] | dir[i + 5] << 8 | dir[i + 6] << 16 | (uint32_t)dir[i + 7] << 24;
            if (s == start && n) return (int64_t)n * AFS_SECTOR;
            if (n && s < first) first = s;
        }
    }
    return -1;
}

/* Ampliar un miembro: se sirve como extent virtual (sector fuera de la imagen) y se reescribe su
 * entrada de 8 bytes en la ITOC (sector, sectores) para que el juego lo abra ahi. Asi un .bin puede
 * crecer sin recortar el contenido (docs/48). */
static int relocate_entry(int64_t itoc_off, const char *path, long len) {
    /* Sector virtual DENTRO de 2^21 (sector*2048 tiene que caber en 32 bits: el juego hace esa
     * cuenta; con 0x70000000 se desbordaba y el juego se colgaba al abrir el miembro). La imagen
     * de PES6 son ~800 000 sectores, asi que 0x0FF000 queda fuera de ella. */
    const uint32_t lbn = g_virt++;
    const uint32_t sectors = (uint32_t)((len + AFS_SECTOR - 1) / AFS_SECTOR);
    uint8_t e[8];
    e[0] = (uint8_t)lbn; e[1] = (uint8_t)(lbn >> 8); e[2] = (uint8_t)(lbn >> 16); e[3] = (uint8_t)(lbn >> 24);
    e[4] = (uint8_t)sectors; e[5] = (uint8_t)(sectors >> 8); e[6] = (uint8_t)(sectors >> 16); e[7] = (uint8_t)(sectors >> 24);
    if (psp_io_disc_virtual_file(lbn, path, (uint32_t)len) != 0) return 0;
    return psp_io_disc_patch(itoc_off, e, 8) == 0;
}

/* El mismo caso desde la via por slot. */
static int relocate_member(FILE *iso, int64_t afs_off, uint32_t slot, const char *path, long len) {
    const uint32_t start = slot * (AFS_SLOT / AFS_SECTOR);
    uint8_t dir[AFS_SLOT];
    uint32_t first = UINT32_MAX;

    for (int64_t at = 0; at < (int64_t)first * AFS_SECTOR; at += AFS_SLOT) {
        if (fseek(iso, (long)(afs_off + at), SEEK_SET) != 0 ||
            fread(dir, 1, sizeof dir, iso) != sizeof dir) return 0;
        for (size_t i = 0; i + 8 <= sizeof dir; i += 8) {
            uint32_t s = dir[i] | dir[i + 1] << 8 | dir[i + 2] << 16 | (uint32_t)dir[i + 3] << 24;
            uint32_t n = dir[i + 4] | dir[i + 5] << 8 | dir[i + 6] << 16 | (uint32_t)dir[i + 7] << 24;
            if (s == start && n) {
                const uint32_t lbn = g_virt++;
                const uint32_t sectors = (uint32_t)((len + AFS_SECTOR - 1) / AFS_SECTOR);
                uint8_t e[8];
                e[0] = (uint8_t)lbn; e[1] = (uint8_t)(lbn >> 8); e[2] = (uint8_t)(lbn >> 16); e[3] = (uint8_t)(lbn >> 24);
                e[4] = (uint8_t)sectors; e[5] = (uint8_t)(sectors >> 8); e[6] = (uint8_t)(sectors >> 16); e[7] = (uint8_t)(sectors >> 24);
                if (psp_io_disc_virtual_file(lbn, path, (uint32_t)len) != 0) return 0;
                return psp_io_disc_patch(afs_off + at + (int64_t)i, e, 8) == 0;
            }
            if (n && s < first) first = s;
        }
    }
    return 0;
}

static int load_archive(const char *dir, const char *archive) {
    char path[1024];
    if (strstr(archive, ".afs")) snprintf(path, sizeof path, "PSP_GAME/USRDIR/%s", archive);
    else snprintf(path, sizeof path, "PSP_GAME/USRDIR/%s.afs", archive);
    int64_t afs_off, afs_size;
    if (psp_io_disc_extent(path, &afs_off, &afs_size) != 0) {
        fprintf(stderr, "[afs] %s: not on the disc\n", archive);
        return 0;
    }
    const char *img = getenv("PES6_DISC_ISO");
    FILE *iso = fopen(img && *img ? img : "data/pes6.iso", "rb");
    if (!iso) return 0;
    DIR *d = opendir(dir);
    int n = 0;
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char *end;
        unsigned long slot = strtoul(e->d_name, &end, 10);
        if (end == e->d_name || strcmp(end, ".bin")) continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        long len;
        uint8_t *data = read_file(path, &len);
        const int64_t room = member_room(iso, afs_off, (uint32_t)slot);
        if (!data || room < 0 || (int64_t)slot * AFS_SLOT + len > afs_size) {
            fprintf(stderr, "[afs] %s: skipped (%s)\n", path,
                    !data ? "unreadable" : room < 0 ? "no member starts at that slot" : "outside the archive");
        } else if (len > room) {
            if (relocate_member(iso, afs_off, (uint32_t)slot, path, len)) {
                fprintf(stderr, "[afs] %s: %ld B (hueco %lld), ampliado con extent virtual\n",
                        path, len, (long long)room);
                n++;
            } else {
                fprintf(stderr, "[afs] %s: skipped (larger than the member and no room to move it)\n", path);
            }
        } else if (psp_io_disc_patch(afs_off + (int64_t)slot * AFS_SLOT, data, (uint32_t)len) == 0) {
            n++;
        }
        free(data);
    }
    if (d) closedir(d);
    fclose(iso);
    return n;
}

int pes6_afs_mods_load(const char *mods_dir, const char *id) {
    char root[1024];
    snprintf(root, sizeof root, "%s/%s/afs", mods_dir, id);
    DIR *d = opendir(root);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char sub[1200];
        snprintf(sub, sizeof sub, "%s/%s", root, e->d_name);
        n += load_archive(sub, e->d_name);
    }
    closedir(d);
    if (n) fprintf(stderr, "[afs] %s: %d archive member(s) replaced\n", id, n);
    return n;
}

/* ---- Kitserver-style entries: <root>/afs/<archive>/<entry number>.bin ---- */

/* ---- one member by number (balls, docs/45) ---- */

/* The archive's file on the disc and its image. Return 0 when it is not there. */
static int archive_open(const char *archive, FILE **iso, int64_t *afs_off, int64_t *afs_size) {
    char path[1024];
    if (strstr(archive, ".afs")) snprintf(path, sizeof path, "PSP_GAME/USRDIR/%s", archive);
    else snprintf(path, sizeof path, "PSP_GAME/USRDIR/%s.afs", archive);
    *iso = NULL;
    if (psp_io_disc_extent(path, afs_off, afs_size) != 0) return 0;
    const char *img = getenv("PES6_DISC_ISO");
    *iso = fopen(img && *img ? img : "data/pes6.iso", "rb");
    return *iso != NULL;
}

/* The member's (start sector, sectors) from the archive's own directory, or 0. */
static int itoc_get(FILE *iso, int64_t afs_off, int entry, uint32_t *start, uint32_t *sectors) {
    uint8_t t[8];
    if (fseek(iso, (long)(afs_off + 8 * (int64_t)entry), SEEK_SET) != 0 || fread(t, 1, 8, iso) != 8) return 0;
    *start = t[0] | t[1] << 8 | t[2] << 16 | (uint32_t)t[3] << 24;
    *sectors = t[4] | t[5] << 8 | t[6] << 16 | (uint32_t)t[7] << 24;
    return *sectors != 0;
}

static int itoc_put(int64_t itoc_off, uint32_t start, uint32_t sectors) {
    uint8_t e[8];
    e[0] = (uint8_t)start; e[1] = (uint8_t)(start >> 8); e[2] = (uint8_t)(start >> 16); e[3] = (uint8_t)(start >> 24);
    e[4] = (uint8_t)sectors; e[5] = (uint8_t)(sectors >> 8); e[6] = (uint8_t)(sectors >> 16); e[7] = (uint8_t)(sectors >> 24);
    return psp_io_disc_patch(itoc_off, e, 8) == 0;
}


static int relocate_block(int64_t itoc_off, const uint8_t *data, long len) {
    const uint32_t lbn = g_virt;
    const uint32_t sectors = (uint32_t)((len + AFS_SECTOR - 1) / AFS_SECTOR);
    g_virt += sectors ? sectors : 1;
    if (psp_io_disc_virtual(lbn, data, (uint32_t)len) != 0) return 0;
    return itoc_put(itoc_off, lbn, sectors);
}

int pes6_afs_entry_extent(const char *archive, int entry, int64_t *off, uint32_t *len) {
    FILE *iso;
    int64_t afs_off, afs_size;
    uint32_t start = 0, sectors = 0;
    if (!archive_open(archive, &iso, &afs_off, &afs_size)) return 0;
    const int ok = itoc_get(iso, afs_off, entry, &start, &sectors) &&
                   (int64_t)start * AFS_SECTOR + (int64_t)sectors * AFS_SECTOR <= afs_size;
    fclose(iso);
    if (!ok) return 0;
    *off = (int64_t)start * AFS_SECTOR;
    *len = sectors * AFS_SECTOR;
    return 1;
}

int pes6_afs_entry_point(const char *archive, int entry, int from) {
    FILE *iso;
    int64_t afs_off, afs_size;
    uint32_t start = 0, sectors = 0;
    if (!archive_open(archive, &iso, &afs_off, &afs_size)) return 0;
    const int ok = itoc_get(iso, afs_off, from, &start, &sectors) &&
                   (int64_t)start * AFS_SECTOR + (int64_t)sectors * AFS_SECTOR <= afs_size;
    fclose(iso);
    return ok && itoc_put(afs_off + 8 * (int64_t)entry, start, sectors);
}

int pes6_afs_entries_data(const char *archive, const int *entries, int n, const void *data, uint32_t len) {
    FILE *iso;
    int64_t afs_off, afs_size;
    if (n <= 0 || !archive_open(archive, &iso, &afs_off, &afs_size)) return 0;
    int fits = 1, ok = 0;
    for (int i = 0; i < n; i++) {
        uint32_t start = 0, sectors = 0;
        if (!itoc_get(iso, afs_off, entries[i], &start, &sectors) ||
            (int64_t)start * AFS_SECTOR + (int64_t)sectors * AFS_SECTOR > afs_size) { fits = -1; break; }
        if (len > (uint32_t)sectors * AFS_SECTOR) fits = 0;
    }
    if (fits > 0) {                                     /* the same bytes fit in every member */
        for (int i = 0; i < n; i++) {
            uint32_t start = 0, sectors = 0;
            if (itoc_get(iso, afs_off, entries[i], &start, &sectors) &&
                psp_io_disc_patch(afs_off + (int64_t)start * AFS_SECTOR, data, len) == 0) ok++;
        }
    } else if (fits == 0) {                             /* one virtual extent for all of them */
        const uint32_t lbn = g_virt;
        const uint32_t sectors = (len + AFS_SECTOR - 1) / AFS_SECTOR;
        g_virt += sectors ? sectors : 1;
        if (psp_io_disc_virtual(lbn, data, len) == 0)
            for (int i = 0; i < n; i++)
                if (itoc_put(afs_off + 8 * (int64_t)entries[i], lbn, sectors)) ok++;
    }
    fclose(iso);
    return ok;
}

int pes6_afs_slot_data(const char *archive, uint32_t slot, const void *data, uint32_t len) {
    FILE *iso;
    int64_t afs_off, afs_size;
    if (!len || !archive_open(archive, &iso, &afs_off, &afs_size)) return 0;
    const uint32_t start = slot * (AFS_SLOT / AFS_SECTOR);
    uint8_t dir[AFS_SLOT];
    uint32_t first = UINT32_MAX;
    int ok = 0;
    for (int64_t at = 0; at < (int64_t)first * AFS_SECTOR; at += AFS_SLOT) {
        if (fseek(iso, (long)(afs_off + at), SEEK_SET) != 0 || fread(dir, 1, sizeof dir, iso) != sizeof dir) break;
        for (size_t i = 0; i + 8 <= sizeof dir; i += 8) {
            const uint32_t s = dir[i] | dir[i + 1] << 8 | dir[i + 2] << 16 | (uint32_t)dir[i + 3] << 24;
            const uint32_t n = dir[i + 4] | dir[i + 5] << 8 | dir[i + 6] << 16 | (uint32_t)dir[i + 7] << 24;
            if (s == start && n) {
                const int64_t room = (int64_t)n * AFS_SECTOR;
                if ((int64_t)slot * AFS_SLOT + room <= afs_size && (int64_t)len <= room)
                    ok = psp_io_disc_patch(afs_off + (int64_t)slot * AFS_SLOT, data, len) == 0;
                else
                    ok = relocate_block(afs_off + at + (int64_t)i, data, (long)len);
                fclose(iso);
                return ok;
            }
            if (n && s < first) first = s;
        }
    }
    fclose(iso);
    return 0;
}

int pes6_afs_entry_file(const char *archive, int entry, const char *path) {
    FILE *iso;
    int64_t afs_off, afs_size;
    uint32_t start = 0, sectors = 0;
    if (!archive_open(archive, &iso, &afs_off, &afs_size)) return 0;
    int ok = 0;
    if (itoc_get(iso, afs_off, entry, &start, &sectors) &&
        (int64_t)start * AFS_SECTOR + (int64_t)sectors * AFS_SECTOR <= afs_size) {
        long len = 0;
        uint8_t *data = read_file(path, &len);
        if (data && len > 0) {
            const int64_t room = (int64_t)sectors * AFS_SECTOR;
            const int64_t itoc_off = afs_off + 8 * (int64_t)entry;
            if (len <= room) {
                ok = psp_io_disc_patch(afs_off + (int64_t)start * AFS_SECTOR, data, (uint32_t)len) == 0;
            } else if (len % AFS_SECTOR == 0) {
                ok = relocate_entry(itoc_off, path, len);
            } else {
                ok = relocate_block(itoc_off, data, len);
            }
        }
        free(data);
    }
    fclose(iso);
    return ok;
}

static int load_entries(const char *dir, const char *archive) {
    DIR *d = opendir(dir);
    int n = 0;
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char *end;
        const unsigned long entry = strtoul(e->d_name, &end, 10);
        if (end == e->d_name || strcmp(end, ".bin") || entry > 0xFFFFu) continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (pes6_afs_entry_file(archive, (int)entry, path)) n++;
        else fprintf(stderr, "[afs] %s: skipped (no such member, or larger with no room to move it)\n", path);
    }
    if (d) closedir(d);
    return n;
}

int pes6_afs_entries_load(const char *root) {
    char base[1024];
    snprintf(base, sizeof base, "%s/afs", root);
    DIR *d = opendir(base);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char sub[1200];
        snprintf(sub, sizeof sub, "%s/%s", base, e->d_name);
        n += load_entries(sub, e->d_name);
    }
    closedir(d);
    if (n) fprintf(stderr, "[afs] %s/afs: %d member(s) replaced\n", root, n);
    return n;
}

/* ---- the PSP's goal shout, silenced at run time (tools/goal_voice_off.py did it into a mod) ---- */

int pes6_afs_goal_voice_off(void) {
    static const uint32_t banks[] = { 8941, 8943, 8945, 8947, 8949 };   /* en, fr, de, it, es */
    int64_t afs_off, afs_size;
    if (psp_io_disc_extent("PSP_GAME/USRDIR/0_text.afs", &afs_off, &afs_size) != 0) return -1;
    const char *img = getenv("PES6_DISC_ISO");
    FILE *iso = fopen(img && *img ? img : "data/pes6.iso", "rb");
    if (!iso) return -1;
    int n = 0;
    for (size_t b = 0; b < sizeof banks / sizeof banks[0]; b++) {
        uint8_t e[8];
        if (fseek(iso, (long)(afs_off + 8 * (int64_t)banks[b]), SEEK_SET) != 0 || fread(e, 1, 8, iso) != 8) continue;
        const uint32_t start = e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24;
        const uint32_t sectors = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24;
        const int64_t len = (int64_t)sectors * AFS_SECTOR;
        if (!sectors || len > (8 << 20) || (int64_t)start * AFS_SECTOR + len > afs_size) continue;
        uint8_t *vag = malloc((size_t)len);
        int ok = vag && fseek(iso, (long)(afs_off + (int64_t)start * AFS_SECTOR), SEEK_SET) == 0 &&
                 fread(vag, 1, (size_t)len, iso) == (size_t)len;
        for (int i = 0; ok && i < 16; i++) ok = vag[i] == 0;   /* a VAG bank starts with a zero block */
        if (ok) {
            for (int64_t i = 0; i + 16 <= len; i += 16) {      /* predictor/shift and nibbles; flags (+1) stay */
                vag[i] = 0;
                memset(vag + i + 2, 0, 14);
            }
            ok = psp_io_disc_patch(afs_off + (int64_t)start * AFS_SECTOR, vag, (uint32_t)len) == 0;
        }
        if (ok) n++;
        else fprintf(stderr, "[afs] goal shout bank %u: not a VAG bank, left as it is\n", banks[b]);
        free(vag);
    }
    fclose(iso);
    fprintf(stderr, "[afs] the PSP's goal shout silenced (%d of 5 banks)\n", n);
    return n;
}
