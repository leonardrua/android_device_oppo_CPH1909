// Shim for the Android 10 android::base string_view helpers.
//
// Several vendor blobs are rewritten to libbase-v28.so because they import
// the v28 LogMessage constructor. Their process also loads Android 10 VNDK-SP
// libraries (libhidlbase.so, libcutils.so) which import the current
// StartsWith/EndsWith(string_view) overloads that v28 libbase does not export.
// Providing those two symbols in a separate small library satisfies both
// sides without downgrading the whole process to the v28 libbase ABI.

#include <string_view>

#include <abi_export.h>

// The v28 libbase uses the old std::string/const char* overloads; these two
// std::string_view overloads only exist in current libbase. Use __asm__ labels
// with C++ linkage so the exact current mangled names are exported regardless
// of libc++ inline namespace settings.

namespace android {
namespace base {

ABI_EXPORT bool StartsWith(std::string_view str, std::string_view prefix)
        __asm__("_ZN7android4base10StartsWithENSt3__117basic_string_viewIcNS1_11char_traitsIcEEEES5_");

bool StartsWith(std::string_view str, std::string_view prefix) {
    // Matches system/core/base/strings.cpp in Android 10.
    return str.substr(0, prefix.size()) == prefix;
}

ABI_EXPORT bool EndsWith(std::string_view str, std::string_view suffix)
        __asm__("_ZN7android4base8EndsWithENSt3__117basic_string_viewIcNS1_11char_traitsIcEEEES5_");

bool EndsWith(std::string_view str, std::string_view suffix) {
    // Matches system/core/base/strings.cpp in Android 10.
    return str.size() >= suffix.size() &&
           str.substr(str.size() - suffix.size(), suffix.size()) == suffix;
}

}  // namespace base
}  // namespace android
