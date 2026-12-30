// The EGL calls sq.graphics' gles backend makes for a window, answered with
// no window: Mesa's surfaceless display and an off-screen buffer of the size
// asked for (test/picture.lua links with --wrap for these three).

#include <EGL/egl.h>
#include <EGL/eglext.h>

import std;

namespace picture {
int width = 2340;
int height = 1080;
}  // namespace picture

extern "C" {

EGLBoolean __real_eglChooseConfig(EGLDisplay display, const EGLint* wanted, EGLConfig* out,
                                  EGLint size, EGLint* count);

EGLDisplay __wrap_eglGetDisplay(EGLNativeDisplayType /*display*/) {
    const auto platform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    return platform == nullptr
               ? EGL_NO_DISPLAY
               : platform(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
}

EGLBoolean __wrap_eglChooseConfig(EGLDisplay display, const EGLint* wanted, EGLConfig* out,
                                  EGLint size, EGLint* count) {
    std::vector<EGLint> list;
    for (; *wanted != EGL_NONE; wanted += 2) {
        list.push_back(wanted[0]);
        list.push_back(wanted[0] == EGL_SURFACE_TYPE ? EGL_PBUFFER_BIT : wanted[1]);
    }
    list.push_back(EGL_NONE);
    return __real_eglChooseConfig(display, list.data(), out, size, count);
}

EGLSurface __wrap_eglCreateWindowSurface(EGLDisplay display, EGLConfig config,
                                         EGLNativeWindowType /*window*/, const EGLint* /*more*/) {
    const std::array<EGLint, 5> size{EGL_WIDTH, picture::width, EGL_HEIGHT, picture::height,
                                     EGL_NONE};
    return eglCreatePbufferSurface(display, config, size.data());
}

}  // extern "C"
