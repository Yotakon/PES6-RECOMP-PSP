/* PES6-RECOMP — libpes6.so: the tiny library NativeActivity loads. It picks the graphics engine
 * (docs/44-turnip.md): libpes6_vk.so (Vulkan) or libpes6_gl.so (OpenGL ES), both complete builds
 * of the game, and hands the activity to it. The choice is `gfx=vk|gl` in settings.txt (the
 * pre-game menu writes it; changing it restarts the activity). Without a Vulkan build, or if it
 * will not load, it is OpenGL ES. PES6_GFX=gl|vk in env.txt overrides (development). */
#include <android/log.h>
#include <android/native_activity.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "pes6port"

/* "gfx=vk" in <dir>/config/settings.txt or "PES6_GFX=vk" in <dir>/config/env.txt
 * (old files in <dir>/settings.txt / env.txt are read as fallback); 0 = gl, 1 = vk, -1 = not said */
#define PES6_ROOT_DIR "/storage/emulated/0/PES6Recomp"
static int read_choice(const char *dir, const char *file, const char *key) {
    char path[600], line[256];
    /* the shared root folder (main.c pick_root) wins when it is readable, else the app's own */
    FILE *f = NULL;
    snprintf(path, sizeof path, "%s/config/%s", PES6_ROOT_DIR, file);
    f = fopen(path, "r");
    if (!f) {
        snprintf(path, sizeof path, "%s/%s", PES6_ROOT_DIR, file);
        f = fopen(path, "r");
    }
    if (!f) {
        snprintf(path, sizeof path, "%s/config/%s", dir, file);
        f = fopen(path, "r");
    }
    if (!f) {
        snprintf(path, sizeof path, "%s/%s", dir, file);
        f = fopen(path, "r");
    }
    if (!f) return -1;
    int r = -1;
    const size_t n = strlen(key);
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, key, n) && line[n] == '=') r = line[n + 1] == 'v' || line[n + 1] == '1';
    fclose(f);
    return r;
}

static void *open_engine(const char *name) {
    void *h = dlopen(name, RTLD_NOW | RTLD_LOCAL);
    if (!h) __android_log_print(ANDROID_LOG_WARN, TAG, "%s: %s", name, dlerror());
    return h;
}

__attribute__((visibility("default")))
void ANativeActivity_onCreate(ANativeActivity *activity, void *state, size_t size) {
    const char *dir = activity->externalDataPath ? activity->externalDataPath : activity->internalDataPath;
    int vk = read_choice(dir, "settings.txt", "gfx");
    const int env = read_choice(dir, "env.txt", "PES6_GFX");
    if (env >= 0) vk = env;
    void *h = vk > 0 ? open_engine("libpes6_vk.so") : NULL;
    __android_log_print(ANDROID_LOG_INFO, TAG, "graphics engine: %s", h ? "Vulkan" : "OpenGL ES");
    if (!h) {
        if (vk > 0) setenv("PES6_GFX_FALLBACK", "1", 1);      /* Vulkan asked for, not available: main.c must not relaunch */
        h = open_engine("libpes6_gl.so");
    }
    void (*entry)(ANativeActivity *, void *, size_t) =
        h ? (void (*)(ANativeActivity *, void *, size_t))dlsym(h, "ANativeActivity_onCreate") : NULL;
    if (!entry) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "no engine library could be loaded");
        ANativeActivity_finish(activity);
        return;
    }
    entry(activity, state, size);
}
