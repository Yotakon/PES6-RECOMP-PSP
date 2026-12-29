/* PES6-RECOMP — libpes6.so: the tiny library NativeActivity loads. It hands the activity to the game,
 * libpes6_vk.so (docs/43-vulkan.md). Vulkan is the only graphics API of the app. */
#include <android/log.h>
#include <android/native_activity.h>
#include <dlfcn.h>

#define TAG "pes6port"

__attribute__((visibility("default")))
void ANativeActivity_onCreate(ANativeActivity *activity, void *state, size_t size) {
    void *h = dlopen("libpes6_vk.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) __android_log_print(ANDROID_LOG_ERROR, TAG, "libpes6_vk.so: %s", dlerror());
    void (*entry)(ANativeActivity *, void *, size_t) =
        h ? (void (*)(ANativeActivity *, void *, size_t))dlsym(h, "ANativeActivity_onCreate") : NULL;
    if (!entry) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "the game library could not be loaded");
        ANativeActivity_finish(activity);
        return;
    }
    entry(activity, state, size);
}
