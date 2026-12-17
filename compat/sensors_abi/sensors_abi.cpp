// Compatibility shim for android::AppOpsManager, used by the platform-built
// libsensor.so that is shipped into /vendor for libFactoryHALSensor.so.
//
// Android 10 hides AppOpsManager's symbols behind libbinder's version script,
// so the vendor copy of libsensor.so cannot resolve them. Both symbols it
// needs are independent of the appops binder service:
//   * the constructor default-constructs the Mutex and a null sp<> member;
//   * permissionToOpCode() maps runtime/appop permissions using the same
//     static table as Android 10's AppOpsManager.sPermToOp.
//
// Layout matches frameworks/native/libs/binder/include/binder/AppOpsManager.h:
//   class AppOpsManager { Mutex mLock; sp<IAppOpsService> mService; };
// Only the two symbols below are imported by libsensor.so.

#include <stdint.h>
#include <string.h>

#include <utils/Mutex.h>
#include <utils/String16.h>

#include <abi_export.h>

namespace android {

class AppOpsManager {
  public:
    ABI_EXPORT AppOpsManager();
    ABI_EXPORT int32_t permissionToOpCode(const String16& permission);

  private:
    Mutex mLock;
    // sp<IAppOpsService>: single pointer, null in this shim. Kept in the
    // class layout because libsensor.so's inline destructor expects it.
    [[maybe_unused]] void* mService;
};

}  // namespace android

namespace {

struct PermissionOp {
    const char* permission;
    int32_t op;
};

// Generated from Android 10 AppOpsManager.java:
// RUNTIME_AND_APPOP_PERMISSIONS_OPS intersected with sOpPerms (via
// Manifest.permission constants), matching AppOpsManager.sPermToOp.
constexpr PermissionOp kPermissionOps[] = {
        {"android.permission.ACCEPT_HANDOVER", 74},
        {"android.permission.ACCESS_COARSE_LOCATION", 0},
        {"android.permission.ACCESS_FINE_LOCATION", 1},
        {"android.permission.ACCESS_MEDIA_LOCATION", 90},
        {"android.permission.ACCESS_NOTIFICATIONS", 25},
        {"android.permission.ACTIVITY_RECOGNITION", 79},
        {"android.permission.ANSWER_PHONE_CALLS", 69},
        {"android.permission.BODY_SENSORS", 56},
        {"android.permission.CALL_PHONE", 13},
        {"android.permission.CAMERA", 26},
        {"android.permission.FOREGROUND_SERVICE", 76},
        {"android.permission.GET_ACCOUNTS", 62},
        {"android.permission.PROCESS_OUTGOING_CALLS", 54},
        {"android.permission.READ_CALENDAR", 8},
        {"android.permission.READ_CALL_LOG", 6},
        {"android.permission.READ_CELL_BROADCASTS", 57},
        {"android.permission.READ_CONTACTS", 4},
        {"android.permission.READ_EXTERNAL_STORAGE", 59},
        {"android.permission.READ_PHONE_NUMBERS", 65},
        {"android.permission.READ_PHONE_STATE", 51},
        {"android.permission.READ_SMS", 14},
        {"android.permission.RECEIVE_MMS", 18},
        {"android.permission.RECEIVE_SMS", 16},
        {"android.permission.RECEIVE_WAP_PUSH", 19},
        {"android.permission.RECORD_AUDIO", 27},
        {"android.permission.REQUEST_INSTALL_PACKAGES", 66},
        {"android.permission.SEND_SMS", 20},
        {"android.permission.SMS_FINANCIAL_TRANSACTIONS", 80},
        {"android.permission.SYSTEM_ALERT_WINDOW", 24},
        {"android.permission.USE_SIP", 53},
        {"android.permission.WRITE_CALENDAR", 9},
        {"android.permission.WRITE_CALL_LOG", 7},
        {"android.permission.WRITE_CONTACTS", 5},
        {"android.permission.WRITE_EXTERNAL_STORAGE", 60},
        {"android.permission.WRITE_SETTINGS", 23},
        {"com.android.voicemail.permission.ADD_VOICEMAIL", 52},
};

constexpr int32_t kOpNone = -1;

}  // namespace

namespace android {

AppOpsManager::AppOpsManager() : mLock(), mService(nullptr) {}

int32_t AppOpsManager::permissionToOpCode(const String16& permission) {
    const size_t length = permission.size();
    const char16_t* data = permission.string();
    if (length == 0 || data == nullptr) {
        return kOpNone;
    }

    for (const PermissionOp& entry : kPermissionOps) {
        const size_t entryLength = strlen(entry.permission);
        if (length != entryLength) {
            continue;
        }

        bool match = true;
        for (size_t i = 0; i < length; ++i) {
            if (data[i] != static_cast<char16_t>(
                                   static_cast<unsigned char>(entry.permission[i]))) {
                match = false;
                break;
            }
        }
        if (match) {
            return entry.op;
        }
    }

    return kOpNone;
}

}  // namespace android
