/* pvr-gnome-shim: glue between GNOME/mutter and the PowerVR blob EGL.
 *
 * Two gaps keep gnome-shell from starting on the PowerVR stack:
 *
 *  1. PVR libEGL has no client-extension string and no eglGetPlatformDisplay*.
 *     mutter requires EGL_EXT_platform_base + EGL_KHR_platform_gbm and resolves
 *     the entry points with eglGetProcAddress. The GBM platform maps onto the
 *     legacy eglGetDisplay() path, which is exactly what Weston uses on this
 *     stack (the WAYLAND WSEGL recognises a Renesas gbm_device native display).
 *
 *  2. Renesas libgbm lacks gbm_bo_create_with_modifiers2, which libmutter-14
 *     references with BIND_NOW, so gnome-shell would fail to even start.
 *
 *  4. LD_PRELOAD/LD_LIBRARY_PATH set by the gnome-shell wrapper would be
 *     inherited by everything gnome-shell spawns (gnome-terminal passes its
 *     env on to the shells in its tabs!), so apps would silently run on the
 *     blob EGL + this shim instead of Mesa/zink and crash (Qt wayland-egl).
 *     ld.so only reads those variables at process start and glibc keeps the
 *     library search path it computed then, so a constructor scrubs them from
 *     the environment: children start clean, gnome-shell keeps working.
 *
 *  3. PVR libEGL has no EGL_EXT_device_query/base, so mutter cannot learn its
 *     DRM device and only offers linux-dmabuf v3 without a main device; then
 *     Xwayland's glamor and Mesa/zink Wayland clients stay on llvmpipe. A tiny
 *     EGLDevice emulation reports the GSX card/render node (see below).
 *
 * Build:  gcc -shared -fPIC -O2 -o libpvr-gnome-shim.so pvrshim.c -ldl
 * Use  :  LD_PRELOAD this into gnome-shell with LD_LIBRARY_PATH pointing at
 *         /usr/lib/aarch64-linux-gnu/pvr (see the gnome-shell wrapper).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>

static void *fwd(const char *name)
{
    return dlsym(RTLD_NEXT, name);
}

/* --- keep the blob stack out of child processes (see 4. above) ------- */
#define PVR_DIR "/usr/lib/aarch64-linux-gnu/pvr"
__attribute__((constructor)) static void scrub_env(void)
{
    unsetenv("LD_PRELOAD");
    const char *lp = getenv("LD_LIBRARY_PATH");
    if (!lp) return;
    char *copy = strdup(lp), *out = calloc(1, strlen(lp) + 1);
    if (!copy || !out) return;
    for (char *tok = strtok(copy, ":"); tok; tok = strtok(NULL, ":")) {
        if (!strcmp(tok, PVR_DIR)) continue;
        if (*out) strcat(out, ":");
        strcat(out, tok);
    }
    if (*out) setenv("LD_LIBRARY_PATH", out, 1);
    else unsetenv("LD_LIBRARY_PATH");
    free(copy); free(out);
}

/* Display extensions that must stay hidden from mutter/cogl: with them
 * cogl does partial redraws trusting the buffer age the blob reports, but
 * under load (dropped frames) the reported age goes wrong and stale
 * regions mix with fresh ones on screen - looks like heavy tearing when
 * several windows open at once. Without them cogl repaints the full frame
 * every swap, which the GPU handles fine at 1080p.
 * Set PVR_SHIM_KEEP_BUFFER_AGE=1 to skip the filtering (A/B testing). */
static const char *filter_display_ext(const char *ext)
{
    static char filtered[4096];
    static const char *drop[] = { "EGL_EXT_buffer_age",
                                  "EGL_KHR_swap_buffers_with_damage",
                                  "EGL_EXT_swap_buffers_with_damage",
                                  "EGL_KHR_partial_update", NULL };
    if (!ext || getenv("PVR_SHIM_KEEP_BUFFER_AGE")) return ext;
    if (!filtered[0]) {
        char *copy = strdup(ext);
        if (!copy) return ext;
        for (char *tok = strtok(copy, " "); tok; tok = strtok(NULL, " ")) {
            int skip = 0;
            for (int i = 0; drop[i]; i++)
                if (!strcmp(tok, drop[i])) { skip = 1; break; }
            if (skip) continue;
            if (strlen(filtered) + strlen(tok) + 2 >= sizeof filtered) break;
            if (filtered[0]) strcat(filtered, " ");
            strcat(filtered, tok);
        }
        free(copy);
        if (!filtered[0]) strcpy(filtered, " ");
    }
    return filtered;
}

const char *eglQueryString(EGLDisplay dpy, EGLint name)
{
    static const char *(*real)(EGLDisplay, EGLint);
    if (!real) real = fwd("eglQueryString");
    if (dpy == EGL_NO_DISPLAY && name == EGL_EXTENSIONS)
        return "EGL_EXT_platform_base EGL_KHR_platform_gbm EGL_MESA_platform_gbm "
               "EGL_KHR_platform_wayland EGL_EXT_platform_wayland "
               "EGL_EXT_device_base EGL_EXT_device_enumeration EGL_EXT_device_query";
    if (name == EGL_EXTENSIONS)
        return filter_display_ext(real(dpy, name));
    return real(dpy, name);
}

EGLDisplay eglGetPlatformDisplayEXT(EGLenum platform, void *native,
                                    const EGLint *attribs)
{
    static EGLDisplay (*real)(EGLNativeDisplayType);
    (void)platform; (void)attribs;
    if (!real) real = fwd("eglGetDisplay");
    return real((EGLNativeDisplayType)native);
}

EGLDisplay eglGetPlatformDisplay(EGLenum platform, void *native,
                                 const EGLAttrib *attribs)
{
    (void)attribs;
    return eglGetPlatformDisplayEXT(platform, native, NULL);
}

EGLSurface eglCreatePlatformWindowSurfaceEXT(EGLDisplay dpy, EGLConfig cfg,
                                             void *win, const EGLint *attribs)
{
    static EGLSurface (*real)(EGLDisplay, EGLConfig, EGLNativeWindowType,
                              const EGLint *);
    if (!real) real = fwd("eglCreateWindowSurface");
    return real(dpy, cfg, (EGLNativeWindowType)win, attribs);
}

EGLSurface eglCreatePlatformWindowSurface(EGLDisplay dpy, EGLConfig cfg,
                                          void *win, const EGLAttrib *attribs)
{
    EGLint conv[64];
    int n = 0;
    if (attribs)
        for (; attribs[n] != EGL_NONE && n < 62; n += 2) {
            conv[n] = (EGLint)attribs[n];
            conv[n + 1] = (EGLint)attribs[n + 1];
        }
    conv[n] = EGL_NONE;
    return eglCreatePlatformWindowSurfaceEXT(dpy, cfg, win,
                                             attribs ? conv : NULL);
}


/* --- EGLDevice emulation ------------------------------------------------
 * PVR libEGL has no EGL_EXT_device_query/base, so mutter cannot find out
 * which DRM device it renders on ("Failed to query EGL device from primary
 * EGL display") and falls back to linux-dmabuf v3 without a main device.
 * Without a main device Xwayland's glamor and Mesa (zink) Wayland clients
 * cannot pick a GPU and stay on llvmpipe. Report one device: the GSX
 * (pvr) card + render node, found via the "gsx" entries in /dev/dri/by-path.
 */
static char dev_card[300], dev_render[300];
static void find_gsx_nodes(void)
{
    static int done;
    if (done) return;
    done = 1;
    strcpy(dev_card, "/dev/dri/card1");
    strcpy(dev_render, "/dev/dri/renderD128");
    DIR *d = opendir("/dev/dri/by-path");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strstr(e->d_name, "gsx")) continue;
        char link[512], target[256];
        snprintf(link, sizeof link, "/dev/dri/by-path/%s", e->d_name);
        ssize_t n = readlink(link, target, sizeof target - 1);
        if (n <= 0) continue;
        target[n] = 0;
        const char *base = strrchr(target, '/');
        base = base ? base + 1 : target;
        if (strstr(e->d_name, "-render"))
            snprintf(dev_render, sizeof dev_render, "/dev/dri/%s", base);
        else if (strstr(e->d_name, "-card"))
            snprintf(dev_card, sizeof dev_card, "/dev/dri/%s", base);
    }
    closedir(d);
}
static int fake_device_storage;
#define FAKE_DEVICE ((EGLDeviceEXT)&fake_device_storage)

EGLBoolean eglQueryDevicesEXT(EGLint max, EGLDeviceEXT *devs, EGLint *num)
{
    if (!num) return EGL_FALSE;
    if (devs && max >= 1) { devs[0] = FAKE_DEVICE; *num = 1; }
    else *num = 1;
    return EGL_TRUE;
}
const char *eglQueryDeviceStringEXT(EGLDeviceEXT dev, EGLint name)
{
    if (dev != FAKE_DEVICE) return NULL;
    find_gsx_nodes();
    switch (name) {
    case EGL_EXTENSIONS: return "EGL_EXT_device_drm EGL_EXT_device_drm_render_node";
    case EGL_DRM_DEVICE_FILE_EXT: return dev_card;
    case EGL_DRM_RENDER_NODE_FILE_EXT: return dev_render;
    default: return NULL;
    }
}
EGLBoolean eglQueryDeviceAttribEXT(EGLDeviceEXT dev, EGLint attr, EGLAttrib *val)
{ (void)dev; (void)attr; (void)val; return EGL_FALSE; }
EGLBoolean eglQueryDisplayAttribEXT(EGLDisplay dpy, EGLint attr, EGLAttrib *val)
{
    (void)dpy;
    if (attr == EGL_DEVICE_EXT && val) { *val = (EGLAttrib)FAKE_DEVICE; return EGL_TRUE; }
    return EGL_FALSE;
}

typedef void (*Proc)(void);

Proc eglGetProcAddress(const char *name)
{
    static Proc (*real)(const char *);
    if (!real) real = fwd("eglGetProcAddress");
    if (!strcmp(name, "eglGetPlatformDisplay"))
        return (Proc)eglGetPlatformDisplay;
    if (!strcmp(name, "eglGetPlatformDisplayEXT"))
        return (Proc)eglGetPlatformDisplayEXT;
    if (!strcmp(name, "eglCreatePlatformWindowSurface"))
        return (Proc)eglCreatePlatformWindowSurface;
    if (!strcmp(name, "eglCreatePlatformWindowSurfaceEXT"))
        return (Proc)eglCreatePlatformWindowSurfaceEXT;
    if (!strcmp(name, "eglQueryString"))
        return (Proc)eglQueryString;
    if (!strcmp(name, "eglQueryDevicesEXT"))
        return (Proc)eglQueryDevicesEXT;
    if (!strcmp(name, "eglQueryDeviceStringEXT"))
        return (Proc)eglQueryDeviceStringEXT;
    if (!strcmp(name, "eglQueryDeviceAttribEXT"))
        return (Proc)eglQueryDeviceAttribEXT;
    if (!strcmp(name, "eglQueryDisplayAttribEXT"))
        return (Proc)eglQueryDisplayAttribEXT;
    return real(name);
}

struct gbm_device;
struct gbm_bo;

struct gbm_bo *gbm_bo_create_with_modifiers2(struct gbm_device *dev,
                                             uint32_t w, uint32_t h,
                                             uint32_t fmt,
                                             const uint64_t *mods,
                                             unsigned count, uint32_t flags)
{
    static struct gbm_bo *(*with_mods)(struct gbm_device *, uint32_t, uint32_t,
                                       uint32_t, const uint64_t *, unsigned);
    static struct gbm_bo *(*plain)(struct gbm_device *, uint32_t, uint32_t,
                                   uint32_t, uint32_t);
    if (!with_mods) with_mods = fwd("gbm_bo_create_with_modifiers");
    if (!plain) plain = fwd("gbm_bo_create");
    if (mods && count && with_mods) {
        struct gbm_bo *bo = with_mods(dev, w, h, fmt, mods, count);
        if (bo)
            return bo;
    }
    return plain ? plain(dev, w, h, fmt, flags) : NULL;
}
