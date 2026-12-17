// Compatibility shim for the stock OPPO libshowlogo.so used by kpoc_charger.
//
// The 8.1 blob imports SurfaceFlinger APIs that Android 10 removed or changed.
// Offline charging runs in framebuffer mode, so most deprecated display
// operations are not exercised, but they must resolve at load time (BIND_NOW)
// and, when called, forward to real Android 10 APIs:
//
//  * createSurface(name, w, h, format, flags, parent, windowType, ownerUid)
//    was replaced by LayerMetadata-based createSurface.
//  * openGlobalTransaction/closeGlobalTransaction and setDisplayProjection
//    were static in 8.1; batch legacy mutations in an Android 10 Transaction
//    (process-wide, like the old Composer singleton) and apply on the outer
//    close.
//  * SurfaceControl::setLayer returns status_t and queues in the pending
//    transaction (or applies immediately); SurfaceControl::clear() is the old
//    name for SurfaceControl::destroy().
//  * getDisplayInfo passes a 48-byte 8.1 DisplayInfo buffer, while Android 10's
//    libgui writes a 56-byte DisplayInfo (two extra viewport fields). Wrap the
//    libgui call through a real 56-byte temporary and copy only the 8.1 fields.
//  * getBuiltInDisplay(0) maps to the current internal display token.
//  * Fence::~Fence() is no longer exported by libui; close the fd at +4.
//
// libshowlogo.so and libsysenv_system.so list libshim_showlogo.so as their
// first DT_NEEDED, so the getDisplayInfo wrapper interposes libgui's version.
// There is intentionally no _Znwj shim: libstdc++.so (already DT_NEEDED)
// provides the versioned operator new and libc++ provides the unversioned one.

#define LOG_TAG "shim_showlogo"

#include <dlfcn.h>
#include <stdint.h>
#include <string.h>

#include <memory>
#include <utility>

#include <gui/LayerMetadata.h>
#include <gui/SurfaceComposerClient.h>
#include <gui/SurfaceControl.h>
#include <ui/DisplayInfo.h>
#include <ui/Rect.h>
#include <utils/Errors.h>
#include <utils/Mutex.h>
#include <utils/StrongPointer.h>

#include <log/log.h>

#include <abi_export.h>
#include <compat_fence.h>

namespace android {

// Android 8.1's DisplayInfo. Android 10 appended viewportW/viewportH.
struct LegacyDisplayInfo {
    uint32_t w{0};
    uint32_t h{0};
    float xdpi{0};
    float ydpi{0};
    float fps{0};
    float density{0};
    uint8_t orientation{0};
    bool secure{false};
    nsecs_t appVsyncOffset{0};
    nsecs_t presentationDeadline{0};
};

static_assert(sizeof(LegacyDisplayInfo) == 48,
              "legacy 8.1 DisplayInfo must remain 48 bytes on 32-bit");

namespace {

constexpr int32_t kDisplayIdMain = 0;

using GetDisplayInfoFn = status_t (*)(const sp<IBinder>&, DisplayInfo*);

GetDisplayInfoFn getRealGetDisplayInfo() {
    static GetDisplayInfoFn fn = []() -> GetDisplayInfoFn {
        constexpr const char* kSymbol =
                "_ZN7android21SurfaceComposerClient14getDisplayInfoERKNS_2spINS_7IBinderEEEPNS_11DisplayInfoE";
        void* symbol = dlsym(RTLD_NEXT, kSymbol);
        if (symbol == nullptr) {
            void* handle = dlopen("libgui.so", RTLD_NOW | RTLD_NOLOAD);
            if (handle == nullptr) {
                handle = dlopen("libgui.so", RTLD_NOW);
            }
            if (handle != nullptr) {
                symbol = dlsym(handle, kSymbol);
            }
        }
        return reinterpret_cast<GetDisplayInfoFn>(symbol);
    }();
    return fn;
}

Mutex gLegacyTransactionLock;
std::unique_ptr<SurfaceComposerClient::Transaction> gLegacyTransaction;
uint32_t gLegacyTransactionNestCount = 0;

}  // namespace

ABI_EXPORT sp<SurfaceControl> shimCreateSurface(
        SurfaceComposerClient* self, const String8& name,
        uint32_t w, uint32_t h, PixelFormat format, uint32_t flags,
        SurfaceControl* parent, uint32_t windowType, uint32_t ownerUid)
        __asm__("_ZN7android21SurfaceComposerClient13createSurfaceERKNS_7String8EjjijPNS_14SurfaceControlEjj");

sp<SurfaceControl> shimCreateSurface(
        SurfaceComposerClient* self, const String8& name,
        uint32_t w, uint32_t h, PixelFormat format, uint32_t flags,
        SurfaceControl* parent, uint32_t windowType, uint32_t ownerUid) {
    if (self == nullptr) {
        ALOGE("SurfaceComposerClient::createSurface called with null client");
        return nullptr;
    }

    LayerMetadata metadata;
    metadata.setInt32(METADATA_WINDOW_TYPE, static_cast<int32_t>(windowType));
    metadata.setInt32(METADATA_OWNER_UID, static_cast<int32_t>(ownerUid));
    return self->createSurface(name, w, h, format, flags, parent, std::move(metadata));
}

ABI_EXPORT sp<IBinder> shimGetBuiltInDisplay(int32_t displayId)
        __asm__("_ZN7android21SurfaceComposerClient17getBuiltInDisplayEi");

sp<IBinder> shimGetBuiltInDisplay(int32_t displayId) {
    if (displayId == kDisplayIdMain) {
        return SurfaceComposerClient::getInternalDisplayToken();
    }
    // The device has no built-in HDMI display; other legacy display ids do
    // not exist in the Android 10 composer API.
    return nullptr;
}

ABI_EXPORT void shimOpenGlobalTransaction()
        __asm__("_ZN7android21SurfaceComposerClient21openGlobalTransactionEv");

void shimOpenGlobalTransaction() {
    Mutex::Autolock _l(gLegacyTransactionLock);
    if (gLegacyTransactionNestCount == 0) {
        gLegacyTransaction = std::make_unique<SurfaceComposerClient::Transaction>();
    }
    ++gLegacyTransactionNestCount;
}

ABI_EXPORT void shimCloseGlobalTransaction(bool synchronous)
        __asm__("_ZN7android21SurfaceComposerClient22closeGlobalTransactionEb");

void shimCloseGlobalTransaction(bool synchronous) {
    std::unique_ptr<SurfaceComposerClient::Transaction> transaction;
    {
        Mutex::Autolock _l(gLegacyTransactionLock);
        if (gLegacyTransactionNestCount == 0) {
            ALOGW("closeGlobalTransaction() without a matching openGlobalTransaction()");
            return;
        }
        --gLegacyTransactionNestCount;
        if (gLegacyTransactionNestCount != 0) {
            return;
        }
        transaction = std::move(gLegacyTransaction);
    }

    if (transaction == nullptr) {
        return;
    }

    const status_t err = transaction->apply(synchronous);
    if (err != NO_ERROR) {
        ALOGE("Failed to apply legacy global transaction: %s", strerror(-err));
    }
}

ABI_EXPORT void shimSetDisplayProjection(
        const sp<IBinder>& token, uint32_t orientation,
        const Rect& layerStackRect, const Rect& displayRect)
        __asm__("_ZN7android21SurfaceComposerClient20setDisplayProjectionERKNS_2spINS_7IBinderEEEjRKNS_4RectES8_");

void shimSetDisplayProjection(
        const sp<IBinder>& token, uint32_t orientation,
        const Rect& layerStackRect, const Rect& displayRect) {
    {
        Mutex::Autolock _l(gLegacyTransactionLock);
        if (gLegacyTransactionNestCount > 0 && gLegacyTransaction != nullptr) {
            gLegacyTransaction->setDisplayProjection(
                    token, orientation, layerStackRect, displayRect);
            return;
        }
    }

    SurfaceComposerClient::Transaction transaction;
    transaction.setDisplayProjection(token, orientation, layerStackRect, displayRect);
    const status_t err = transaction.apply();
    if (err != NO_ERROR) {
        ALOGE("Failed to apply display projection: %s", strerror(-err));
    }
}

ABI_EXPORT status_t shimSurfaceControlSetLayer(SurfaceControl* self, int32_t layer)
        __asm__("_ZN7android14SurfaceControl8setLayerEi");

status_t shimSurfaceControlSetLayer(SurfaceControl* self, int32_t layer) {
    if (self == nullptr) {
        return BAD_VALUE;
    }
    if (!self->isValid()) {
        return NO_INIT;
    }

    sp<SurfaceControl> surfaceControl(self);
    {
        Mutex::Autolock _l(gLegacyTransactionLock);
        if (gLegacyTransactionNestCount > 0 && gLegacyTransaction != nullptr) {
            gLegacyTransaction->setLayer(surfaceControl, layer);
            return NO_ERROR;
        }
    }

    SurfaceComposerClient::Transaction transaction;
    transaction.setLayer(surfaceControl, layer);
    return transaction.apply();
}

ABI_EXPORT void shimSurfaceControlClear(SurfaceControl* self)
        __asm__("_ZN7android14SurfaceControl5clearEv");

void shimSurfaceControlClear(SurfaceControl* self) {
    if (self != nullptr) {
        self->destroy();
    }
}

ABI_EXPORT status_t shimGetDisplayInfo(
        const sp<IBinder>& display, LegacyDisplayInfo* info)
        __asm__("_ZN7android21SurfaceComposerClient14getDisplayInfoERKNS_2spINS_7IBinderEEEPNS_11DisplayInfoE");

status_t shimGetDisplayInfo(
        const sp<IBinder>& display, LegacyDisplayInfo* info) {
    if (info == nullptr) {
        return BAD_VALUE;
    }

    GetDisplayInfoFn realGetDisplayInfo = getRealGetDisplayInfo();
    if (realGetDisplayInfo == nullptr) {
        ALOGE("Unable to resolve libgui SurfaceComposerClient::getDisplayInfo");
        return NO_INIT;
    }

    DisplayInfo modernInfo{};
    const status_t err = realGetDisplayInfo(display, &modernInfo);
    if (err != NO_ERROR) {
        return err;
    }

    info->w = modernInfo.w;
    info->h = modernInfo.h;
    info->xdpi = modernInfo.xdpi;
    info->ydpi = modernInfo.ydpi;
    info->fps = modernInfo.fps;
    info->density = modernInfo.density;
    info->orientation = modernInfo.orientation;
    info->secure = modernInfo.secure;
    info->appVsyncOffset = modernInfo.appVsyncOffset;
    info->presentationDeadline = modernInfo.presentationDeadline;
    return NO_ERROR;
}

}  // namespace android

// Fence's destructor became inline; the blob still imports the out-of-line D1.
// Return `this` so the 8.1 caller's delete sequence receives the object pointer
// in r0, and close the fd at +4 instead of leaking it.
extern "C" ABI_EXPORT void* shimFenceDtorD1(void* self) __asm__("_ZN7android5FenceD1Ev");
extern "C" void* shimFenceDtorD1(void* self) {
    compat::destroyLegacyFence(self);
    return self;
}

extern "C" ABI_EXPORT void* shimFenceDtorD2(void* self) __asm__("_ZN7android5FenceD2Ev");
extern "C" void* shimFenceDtorD2(void* self) {
    compat::destroyLegacyFence(self);
    return self;
}
