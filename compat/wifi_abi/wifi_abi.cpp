// Compatibility shim for the Android 8.1 wifi HIDL toString helper.
//
// Android 10 dropped wifi::V1_0::toString(const sp<IWifiChipEventCallback>&)
// from the exported symbols, but the 8.1 vendor wifi@1.0-service still imports
// it. Use the real generated interface header and reproduce the generated
// "[class or subclass of <descriptor>]@remote|@local" format, with a null
// guard for defensive logging.

#include <android/hardware/wifi/1.0/IWifiChipEventCallback.h>

#include <string>

#include <abi_export.h>

namespace android {
namespace hardware {
namespace wifi {
namespace V1_0 {

ABI_EXPORT std::string shimToStringWifiChipEventCallback(
        const sp<IWifiChipEventCallback>& callback)
        __asm__("_ZN7android8hardware4wifi4V1_08toStringERKNS_2spINS2_22IWifiChipEventCallbackEEE");

std::string shimToStringWifiChipEventCallback(const sp<IWifiChipEventCallback>& callback) {
    std::string os = "[class or subclass of ";
    os += IWifiChipEventCallback::descriptor;
    os += "]";
    if (callback == nullptr) {
        os += "@null";
    } else {
        os += callback->isRemote() ? "@remote" : "@local";
    }
    return os;
}

}  // namespace V1_0
}  // namespace wifi
}  // namespace hardware
}  // namespace android
