/* Force rviz_rendering::RenderSystem::use_anti_aliasing_ = false.
 * MSAA (FSAA) GLX drawables present black on zink+PowerVR; rviz2 (Jazzy)
 * hard-codes FSAA 4 and has no CLI switch, but the static is exported. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdbool.h>
__attribute__((constructor)) static void init(void)
{
    bool *p = dlsym(RTLD_DEFAULT, "_ZN14rviz_rendering12RenderSystem18use_anti_aliasing_E");
    if (p) *p = false;
}
