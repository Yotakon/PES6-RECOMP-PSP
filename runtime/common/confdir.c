/* PES6PORT -- archivos de configuracion del jugador en <raiz>/config. */
#include "confdir.h"

#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *root_or_dot(const char *root) { return root && *root ? root : "."; }

void pes6_config_path(char *out, size_t n, const char *root, const char *name) {
    const char *r = root_or_dot(root);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/config", r);
    mkdir(dir, 0755);
    if (out && n) snprintf(out, n, "%s/config/%s", r, name);
}

int pes6_config_move_old(const char *root, const char *name, const char *old_rel) {
    const char *r = root_or_dot(root);
    char newp[1024], oldp[1024];
    pes6_config_path(newp, sizeof newp, r, name);
    if (access(newp, F_OK) == 0) return 0;
    snprintf(oldp, sizeof oldp, "%s/%s", r, old_rel);
    if (access(oldp, F_OK) != 0) return 0;
    return rename(oldp, newp) == 0;
}
