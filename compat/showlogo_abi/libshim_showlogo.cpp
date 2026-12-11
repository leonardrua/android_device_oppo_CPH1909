// Compatibility shim for the stock OPPO libshowlogo.so used by kpoc_charger.
//
// The 8.1 blob imports SurfaceFlinger APIs that Android 10 removed or changed.
// Offline charging itself runs in framebuffer mode, so the deprecated display
// operations are only needed to satisfy BIND_NOW; where a safe modern
// equivalent exists we forward to it.

#include <gui/SurfaceComposerClient.h>
#include <gui/SurfaceControl.h>
#include <ui/Rect.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>
#include <utils/StrongPointer.h>

#include <stdlib.h>
#include <unistd.h>

using namespace android;

// Old createSurface(name, w, h, format, flags, SurfaceControl* parent,
//                   uint32_t, uint32_t) -> current overload taking a token.
sp<SurfaceControl> shim_createSurface(SurfaceComposerClient* self, const String8& name,
                                      uint32_t w, uint32_t h, PixelFormat format,
                                      uint32_t flags, SurfaceControl* parent,
                                      uint32_t, uint32_t)
    __asm__("_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjijPNS_14SurfaceControlEjj");

sp<SurfaceControl> shim_createSurface(SurfaceComposerClient* self, const String8& name,
                                      uint32_t w, uint32_t h, PixelFormat format,
                                      uint32_t flags, SurfaceControl* parent,
                                      uint32_t, uint32_t) {
    // Android 10's overload takes a SurfaceControl*, not the 8.1 sp<IBinder>
    // handle. The charging logo is a root surface; ignoring the parent avoids
    // interpreting an 8.1 SurfaceControl with the Android 10 layout.
    (void)parent;
    return self->createSurface(name, w, h, format, flags,
                               nullptr, LayerMetadata{});
}

// getBuiltInDisplay(index) -> current internal display token.
sp<IBinder> shim_getBuiltInDisplay(SurfaceComposerClient* self, int32_t)
    __asm__("_ZN7android21SurfaceComposerClient17getBuiltInDisplayEi");

sp<IBinder> shim_getBuiltInDisplay(SurfaceComposerClient*, int32_t) {
    return SurfaceComposerClient::getInternalDisplayToken();
}

// Deprecated global transaction / display projection calls: no-ops. The
// charger's framebuffer path does not use them.
void shim_openGlobalTransaction(SurfaceComposerClient*)
    __asm__("_ZN7android21SurfaceComposerClient21openGlobalTransactionEv");
void shim_openGlobalTransaction(SurfaceComposerClient*) {}

void shim_closeGlobalTransaction(SurfaceComposerClient*, bool)
    __asm__("_ZN7android21SurfaceComposerClient22closeGlobalTransactionEb");
void shim_closeGlobalTransaction(SurfaceComposerClient*, bool) {}

void shim_setDisplayProjection(SurfaceComposerClient*, const sp<IBinder>&,
                               uint32_t, const Rect&, const Rect&)
    __asm__("_ZN7android21SurfaceComposerClient20setDisplayProjectionERKNS_2spINS_7IBinderEEEjRKNS_4RectES8_");
void shim_setDisplayProjection(SurfaceComposerClient*, const sp<IBinder>&,
                               uint32_t, const Rect&, const Rect&) {}

// Deprecated SurfaceControl mutations: no-ops in framebuffer mode.
void shim_scClear(SurfaceControl*)
    __asm__("_ZN7android14SurfaceControl5clearEv");
void shim_scClear(SurfaceControl*) {}

void shim_scSetLayer(SurfaceControl*, int32_t)
    __asm__("_ZN7android14SurfaceControl8setLayerEi");
void shim_scSetLayer(SurfaceControl*, int32_t) {}

// libsysenv_system.so (a KPOC charger blob) was built with GCC's 32-bit
// C++ ABI and imports operator new(unsigned int), i.e. _Znwj.  On a 32-bit
// target size_t is unsigned int, so _Znwj is the normal libc++ symbol; the
// 64-bit _Znwm does not exist in a 32-bit libc++.  Allocate directly instead
// of forwarding: libc++'s operator delete calls free(), so the malloc/free
// pairing is ABI-compatible.
extern "C" void* _Znwj(unsigned int size) {
    void* p = malloc(size ? size : 1);
    if (p == nullptr) abort();
    return p;
}

// Fence's destructor became inline; the blob still imports the out-of-line one.
// Like compat/camera_abi, return `this` (the ARM C++ ABI has destructors
// return the object pointer in r0, and the 8.1 caller's delete sequence
// relies on it) and close the fd at +4 instead of leaking it.
void* shim_fenceDtor(Fence* self)
    __asm__("_ZN7android5FenceD1Ev");
void* shim_fenceDtor(Fence* self) {
    if (self != nullptr && self->get() >= 0) {
        close(self->get());
    }
    return self;
}
