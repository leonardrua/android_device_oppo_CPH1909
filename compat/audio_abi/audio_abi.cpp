// Compatibility shim for the Android 8.1 audio HIDL 2.0 interface.
//
// The 8.1 vendor audio HAL (and vendor.mediatek.hardware.audio@2.1_vendor.so)
// call android::hardware::audio::V2_0::toString(Result). That generated helper
// was dropped from Android 10's audio@2.0 VNDK library, so BIND_NOW fails with
// "cannot locate symbol _ZN7android8hardware5audio4V2_08toStringENS2_6ResultE"
// and audio-hal-2-0 restarts forever, leaving media.audio_policy unregistered.
//
// Use the real generated audio@2.0 types header for the frozen Result enum
// and string conversion, and export the old out-of-line symbol via an
// asm-labelled wrapper (the generated header defines toString inline).

#include <android/hardware/audio/2.0/types.h>

#include <string>

#include <abi_export.h>

ABI_EXPORT std::string audioResultToString(
        ::android::hardware::audio::V2_0::Result result)
        __asm__("_ZN7android8hardware5audio4V2_08toStringENS2_6ResultE");

std::string audioResultToString(::android::hardware::audio::V2_0::Result result) {
    return ::android::hardware::audio::V2_0::toString(result);
}
