// Compatibility shims for Android 8.1 camera HAL libraries.
//
// 1) hidl::base::V1_0::toString(const DebugInfo&) was removed from Android 10's
//    libhidlbase; the 8.1 camera provider HAL still imports it.
// 2) android.hardware.camera.device@3.2's free toString() helpers were
//    dropped in Android 10; libmtkcam_device3_app.so still imports them.
// 3) GraphicBufferMapper::lock(const native_handle*, uint32_t, const Rect&,
//    void**) became a 6-argument function in Android 10; the 8.1 MTK camera
//    callbackclient HAL and the stock MediaTek OMX video libraries still
//    import the old 4-argument form. Forward that call to the current libui
//    implementation.
// 4) Fence::~Fence() is no longer exported from Android 10's libui, but the
//    8.1 MTK OMX video libraries import the thunk. Close the legacy fd.
// 5) GraphicBuffer::lock(uint32_t, void**) became a 4-argument function in
//    Android 10. The 8.1 MTK camera client imports the old 2-argument form;
//    forward it with dummy stride/generation outputs.

#include <cstdint>
#include <string>
#include <unistd.h>

struct native_handle;

namespace android {

class Rect;

class GraphicBufferMapper {
 public:
    int lock(const native_handle* handle, uint32_t usage, const Rect& region,
             void** vptr, int* stride, int* generation);
};

class GraphicBuffer {
 public:
    int lock(uint32_t usage, void** vptr, int* stride, int* generation);
};

namespace hidl {
namespace base {
namespace V1_0 {

struct DebugInfo {};

std::string toString(const DebugInfo& info) {
    (void)info;
    return std::string("DebugInfo");
}

}  // namespace V1_0
}  // namespace base
}  // namespace hidl

namespace hardware {
namespace camera {
namespace device {
namespace V3_2 {

// Android 10's generated android.hardware.camera.device@3.2.so no longer
// exports the free toString() helpers that the 8.1 MTK camera HAL imports.
// These are only used for logging/error strings, so opaque types are enough.
enum ErrorCode : int32_t {};
struct StreamConfiguration {};
struct HalStreamConfiguration {};
struct Stream {};

std::string toString(ErrorCode code) {
    (void)code;
    return std::string("ErrorCode");
}

std::string toString(const StreamConfiguration& config) {
    (void)config;
    return std::string("StreamConfiguration");
}

std::string toString(const HalStreamConfiguration& config) {
    (void)config;
    return std::string("HalStreamConfiguration");
}

std::string toString(const Stream& stream) {
    (void)stream;
    return std::string("Stream");
}

}  // namespace V3_2
}  // namespace device
}  // namespace camera
}  // namespace hardware

}  // namespace android

// Old ABI: this is a member function, so the object is passed as the first
// argument. extern "C" keeps the exact legacy mangled symbol name.
extern "C" int
_ZN7android19GraphicBufferMapper4lockEPK13native_handlejRKNS_4RectEPPv(
        void* thiz, const native_handle* handle, uint32_t usage,
        const android::Rect& region, void** vptr) {
    int stride = 0;
    int generation = 0;
    return static_cast<android::GraphicBufferMapper*>(thiz)->lock(
            handle, usage, region, vptr, &stride, &generation);
}

// Android 8.1's Fence held a plain int fd and exported ~Fence() from libui;
// Android 10 keeps the fd in base::unique_fd and inlines the destructor, so
// libui no longer exports it. The stock MTK OMX video libraries still import
// the destructor thunk and fail to load without it. Close the fd.
//
// Layout in both versions is { int32 mCount (LightRefBase) @0, int fd @4 }:
// the fd is at +4. Reading +0 instead returns the strong count, which
// MtkOmxVdec::WaitFence has already decremented to 0, so close(0) ran and the
// real fence fd leaked.
//
// The wrappers must also return `thiz` in r0. The 8.1 caller's inlined
// LightRefBase::decStrong() emits
//   ptr->~Fence(); operator delete(ptr);
// without reloading ptr, relying on the ARM C++ ABI rule that a destructor
// returns `this`. A plain void shim leaves close()'s return value in r0
// (0, then -1 once fd 0 is closed), so operator delete() called je_free(-1)
// and media.codec segfaulted on every hardware decode. Returning thiz
// explicitly restores the ABI contract.
static void fence_destroy(void* thiz) {
    int fd = static_cast<int*>(thiz)[1];
    if (fd >= 0) {
        close(fd);
    }
}

extern "C" void* _ZN7android5FenceD1Ev(void* thiz) {
    fence_destroy(thiz);
    return thiz;
}

extern "C" void* _ZN7android5FenceD2Ev(void* thiz) {
    fence_destroy(thiz);
    return thiz;
}

// Old ABI: GraphicBuffer::lock(usage, vptr). Android 10's libui only exports
// the 4-argument overload, so forward with dummy stride/generation outputs.
// The 8.1 blob imports this from libcam.client.so; without it dlopen() of
// libmtkcam_device1.so fails and the HAL exposes zero cameras.
extern "C" int _ZN7android13GraphicBuffer4lockEjPPv(
        void* thiz, uint32_t usage, void** vptr) {
    int stride = 0;
    int generation = 0;
    return static_cast<android::GraphicBuffer*>(thiz)->lock(
            usage, vptr, &stride, &generation);
}
