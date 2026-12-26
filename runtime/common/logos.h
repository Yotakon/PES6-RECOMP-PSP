/* PES6PORT — logos/escudos/banderas desde assets/logos.p6pak (docs/80).
 *
 * Solo se lee el contenedor P6PAK v1 <root>/assets/logos.p6pak (dos entradas type=5
 * CREST: id 2350 = banco .flg completo de 64x64 e id 2347 = banco de 32x32) y se
 * ponen sus bancos sobre el disco tal cual (CRC comprobado). No se leen PNG sueltos
 * de mods: para editar se usa tools/logos_pack.py y se repone el p6pak.
 * PES6_LOGOS=0 lo apaga; PES6_LOGOS=<archivo.p6pak> sustituye el contenedor. */
#ifndef PES6_LOGOS_H
#define PES6_LOGOS_H

#define PES6_LOGOS_MAX_ID 285

/* Lee <root>/assets/logos.p6pak y pone sus bancos de 32x32 y 64x64 sobre el disco.
 * Devuelve el numero de bancos (0..2) aplicados. `mods` e `id` se mantienen por la firma. */
int pes6_logos_init(const char *mods, const char *id, const char *root);

#endif
