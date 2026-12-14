/* PES6PORT — the port's own save list: what the PSP's savedata dialog would have shown. The game
 * asks for a list (load, save or delete) and the host holds it until the player chooses here.
 * State, files and drawing only; the host gives it buttons, taps and the overlay's primitives. */
#ifndef PES6_SAVEMENU_H
#define PES6_SAVEMENU_H

#include <stdint.h>

#include "../android/ml_dev_screen.h"   /* ml_dev_ui: rectangles and lettering */

enum { SM_LOAD, SM_SAVE, SM_DELETE };
enum { SM_OPEN, SM_CHOSEN, SM_CANCEL };
#define SM_HOST_SLOTS 8          /* when the game names a single save */
#define SM_MAX 32

typedef struct {
    char name[21];               /* directory: <game><name> */
    int used;
    long long when;              /* seconds, the data file's time */
    char title[48];              /* PARAM.BIN's savedata title */
} sm_slot;

typedef struct {
    int kind, n, sel, confirm, yes, deleted;
    char prefix[700], file[16];  /* <base>/<game>, data file */
    char chosen[21];
    sm_slot slot[SM_MAX];
    int row[SM_MAX], rows;       /* the slots listed */
} pes6_savemenu;

void pes6_savemenu_open(pes6_savemenu *m, int kind, const char *prefix, const char *file,
                        const char (*names)[21], int n);
/* `pressed`: PSP button bits that went down now. */
int  pes6_savemenu_input(pes6_savemenu *m, uint32_t pressed);
int  pes6_savemenu_tap(pes6_savemenu *m, float x, float y, int w, int h);
void pes6_savemenu_draw(const pes6_savemenu *m, const ml_dev_ui *ui);

#endif
