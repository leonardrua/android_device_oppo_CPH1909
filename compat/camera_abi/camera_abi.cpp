// Compatibility shims for Android 8.1 camera HAL and OMX libraries.
//
// 1) hidl::base::V1_0::toString(const DebugInfo&) was removed from Android 10's
//    libhidlbase; the 8.1 camera provider HAL still imports it.
// 2) android.hardware.camera.device@3.2's free toString() helpers were
//    dropped from Android 10's camera device library; libmtkcam_device3_app.so
//    still imports them. Use the real generated types and conversions.
// 3) GraphicBufferMapper::lock(const native_handle*, uint32_t, const Rect&,
//    void**) became a 6-argument function in Android 10; the 8.1 MTK camera
//    callbackclient HAL and the stock MediaTek OMX video libraries still
//    import the old 4-argument form. Forward that call to the current libui
//    implementation.
// 4) Fence::~Fence() is no longer exported from Android 10's libui, but the
//    8.1 MTK OMX video libraries import the thunk. Close the legacy fd.
// 5) GraphicBuffer::lock(uint32_t, void**) became a 4-argument function in
//    Android 10. The 8.1 MTK camera client imports the old 2-argument form;
//    forward it to the current libui implementation.

#include <android/hardware/camera/device/3.2/types.h>
#include <android/hidl/base/1.0/types.h>

#include <ui/GraphicBuffer.h>
#include <ui/GraphicBufferMapper.h>
#include <ui/Rect.h>
#include <utils/Errors.h>

#include <string>

#include <abi_export.h>
#include <compat_fence.h>

namespace android {
namespace hidl {
namespace base {
namespace V1_0 {

ABI_EXPORT std::string shimToStringDebugInfo(const DebugInfo& info)
        __asm__("_ZN7android4hidl4base4V1_08toStringERKNS2_9DebugInfoE");

std::string shimToStringDebugInfo(const DebugInfo& info) {
    return toString(info);
}

}  // namespace V1_0
}  // namespace base
}  // namespace hidl

namespace hardware {
namespace camera {
namespace device {
namespace V3_2 {

ABI_EXPORT std::string shimToStringErrorCode(ErrorCode code)
        __asm__("_ZN7android8hardware6camera6device4V3_28toStringENS3_9ErrorCodeE");

std::string shimToStringErrorCode(ErrorCode code) {
    return toString(code);
}

ABI_EXPORT std::string shimToStringStreamConfiguration(const StreamConfiguration& config)
        __asm__("_ZN7android8hardware6camera6device4V3_28toStringERKNS3_19StreamConfigurationE");

std::string shimToStringStreamConfiguration(const StreamConfiguration& config) {
    return toString(config);
}

ABI_EXPORT std::string shimToStringHalStreamConfiguration(const HalStreamConfiguration& config)
        __asm__("_ZN7android8hardware6camera6device4V3_28toStringERKNS3_22HalStreamConfigurationE");

std::string shimToStringHalStreamConfiguration(const HalStreamConfiguration& config) {
    return toString(config);
}

ABI_EXPORT std::string shimToStringStream(const Stream& stream)
        __asm__("_ZN7android8hardware6camera6device4V3_28toStringERKNS3_6StreamE");

std::string shimToStringStream(const Stream& stream) {
    return toString(stream);
}

}  // namespace V3_2
}  // namespace device
}  // namespace camera
}  // namespace hardware

// Old ABI: this is a member function, so the object is passed as the first
// argument. The asm label keeps the exact legacy mangled symbol name.
ABI_EXPORT status_t shimGraphicBufferMapperLock(
        void* self, const native_handle* handle, uint32_t usage,
        const Rect& region, void** vptr)
        __asm__("_ZN7android19GraphicBufferMapper4lockEPK13native_handlejRKNS_4RectEPPv");

status_t shimGraphicBufferMapperLock(
        void* self, const native_handle* handle, uint32_t usage,
        const Rect& region, void** vptr) {
    auto* mapper = static_cast<GraphicBufferMapper*>(self);
    int32_t bytesPerPixel = -1;
    int32_t bytesPerStride = -1;
    return mapper->lock(handle, usage, region, vptr, &bytesPerPixel, &bytesPerStride);
}

ABI_EXPORT status_t shimGraphicBufferLock(void* self, uint32_t usage, void** vptr)
        __asm__("_ZN7android13GraphicBuffer4lockEjPPv");

status_t shimGraphicBufferLock(void* self, uint32_t usage, void** vptr) {
    auto* buffer = static_cast<GraphicBuffer*>(self);
    return buffer->lock(usage, vptr, nullptr, nullptr);
}

}  // namespace android

// Android 8.1's Fence held a plain int fd and exported ~Fence() from libui.
// Android 10 keeps the fd in base::unique_fd and inlines the destructor, so
// libui no longer exports it. Close the fd at +4 and return `this` (the ARM
// C++ ABI destructor contract relied on by the 8.1 caller's delete sequence).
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
