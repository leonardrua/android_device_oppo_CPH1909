// Compatibility shim for the Android 8.1 radio HIDL struct helpers.
//
// android.hardware.radio@1.0 on Android 10 no longer exports the generated
// operator==/operator!= helpers nor the toString() debug helpers that the
// stock 8.1 vendor RIL (vendor.mediatek.hardware.radio@2.0_vendor.so) imports.
// The library is BIND_NOW, so the whole radio stack fails to load without
// them.
//
// Use the real generated radio@1.0 types header for layouts and conversions.
// Each wrapper carries an __asm__ label with the exact legacy mangled
// identifier from the blob's dynamic symbol table.

#include <android/hardware/radio/1.0/types.h>

#include <string>

#include <abi_export.h>

namespace android {
namespace hardware {
namespace radio {
namespace V1_0 {

ABI_EXPORT bool shimEqOperatorInfo(const OperatorInfo& lhs, const OperatorInfo& rhs)
        __asm__("_ZN7android8hardware5radio4V1_0eqERKNS2_12OperatorInfoES5_");
bool shimEqOperatorInfo(const OperatorInfo& lhs, const OperatorInfo& rhs) {
    return lhs == rhs;
}

ABI_EXPORT bool shimNeOperatorInfo(const OperatorInfo& lhs, const OperatorInfo& rhs)
        __asm__("_ZN7android8hardware5radio4V1_0neERKNS2_12OperatorInfoES5_");
bool shimNeOperatorInfo(const OperatorInfo& lhs, const OperatorInfo& rhs) {
    return lhs != rhs;
}

ABI_EXPORT bool shimEqDataProfileInfo(const DataProfileInfo& lhs,
                                      const DataProfileInfo& rhs)
        __asm__("_ZN7android8hardware5radio4V1_0eqERKNS2_15DataProfileInfoES5_");
bool shimEqDataProfileInfo(const DataProfileInfo& lhs, const DataProfileInfo& rhs) {
    return lhs == rhs;
}

ABI_EXPORT bool shimNeDataProfileInfo(const DataProfileInfo& lhs,
                                      const DataProfileInfo& rhs)
        __asm__("_ZN7android8hardware5radio4V1_0neERKNS2_15DataProfileInfoES5_");
bool shimNeDataProfileInfo(const DataProfileInfo& lhs, const DataProfileInfo& rhs) {
    return lhs != rhs;
}

ABI_EXPORT bool shimEqSetupDataCallResult(const SetupDataCallResult& lhs,
                                          const SetupDataCallResult& rhs)
        __asm__("_ZN7android8hardware5radio4V1_0eqERKNS2_19SetupDataCallResultES5_");
bool shimEqSetupDataCallResult(const SetupDataCallResult& lhs,
                               const SetupDataCallResult& rhs) {
    return lhs == rhs;
}

ABI_EXPORT bool shimNeSetupDataCallResult(const SetupDataCallResult& lhs,
                                          const SetupDataCallResult& rhs)
        __asm__("_ZN7android8hardware5radio4V1_0neERKNS2_19SetupDataCallResultES5_");
bool shimNeSetupDataCallResult(const SetupDataCallResult& lhs,
                               const SetupDataCallResult& rhs) {
    return lhs != rhs;
}

ABI_EXPORT std::string shimToStringClir(Clir value)
        __asm__("_ZN7android8hardware5radio4V1_08toStringENS2_4ClirE");
std::string shimToStringClir(Clir value) {
    return toString(value);
}

ABI_EXPORT std::string shimToStringCallForwardInfoStatus(CallForwardInfoStatus value)
        __asm__("_ZN7android8hardware5radio4V1_08toStringENS2_21CallForwardInfoStatusE");
std::string shimToStringCallForwardInfoStatus(CallForwardInfoStatus value) {
    return toString(value);
}

ABI_EXPORT std::string shimToStringOperatorInfo(const OperatorInfo& info)
        __asm__("_ZN7android8hardware5radio4V1_08toStringERKNS2_12OperatorInfoE");
std::string shimToStringOperatorInfo(const OperatorInfo& info) {
    return toString(info);
}

ABI_EXPORT std::string shimToStringDataProfileInfo(const DataProfileInfo& info)
        __asm__("_ZN7android8hardware5radio4V1_08toStringERKNS2_15DataProfileInfoE");
std::string shimToStringDataProfileInfo(const DataProfileInfo& info) {
    return toString(info);
}

ABI_EXPORT std::string shimToStringSetupDataCallResult(const SetupDataCallResult& result)
        __asm__("_ZN7android8hardware5radio4V1_08toStringERKNS2_19SetupDataCallResultE");
std::string shimToStringSetupDataCallResult(const SetupDataCallResult& result) {
    return toString(result);
}

}  // namespace V1_0
}  // namespace radio
}  // namespace hardware
}  // namespace android
