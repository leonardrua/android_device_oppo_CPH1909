/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared session state between the AOSP-facing OppoFaceHal proxy and the
 * vendor-facing OppoFaceCallback adapter. Keeping it in one locked structure
 * lets the proxy and the callback adapter coordinate operation lifetimes,
 * user changes and synthetic callbacks without data races.
 */

#ifndef ANDROID_HARDWARE_BIOMETRICS_FACE_V1_0_FACESESSIONSTATE_H
#define ANDROID_HARDWARE_BIOMETRICS_FACE_V1_0_FACESESSIONSTATE_H

#include <android/hardware/biometrics/face/1.0/IBiometricsFaceClientCallback.h>
#include <android/hardware/biometrics/face/1.0/types.h>
#include <hidl/HidlSupport.h>

#include <cstdint>
#include <memory>
#include <mutex>

namespace android {
namespace hardware {
namespace biometrics {
namespace face {
namespace V1_0 {
namespace implementation {

/* Stable device id exposed to the AOSP framework. The stock vendor service
 * returns its own face_hidl object pointer as the device id; that pointer is
 * unstable across vendor restarts and must not leak into framework state. */
constexpr uint64_t kOppoFaceDeviceId = 1;

/* The stock vendor service models a single face template and reports id 0 in
 * its enrollment/removal callbacks. AOSP reserves id 0 to mean "no template"
 * (BiometricServiceBase::handleAuthenticated, RemovalClient and the template
 * cleanup code all special-case it), so the shim presents that single
 * template as id 1 consistently across enroll, authenticate, remove and
 * enumerate callbacks. */
constexpr uint32_t kOppoFaceId = 1;

enum class FaceOperation : uint8_t {
    NONE,
    ENROLL,
    AUTHENTICATE,
    REMOVE,
};

struct FaceSessionState {
    using AospFaceClientCallback =
            ::android::hardware::biometrics::face::V1_0::IBiometricsFaceClientCallback;

    std::mutex mutex;

    /* AOSP client callback registered through IBiometricsFace::setCallback(). */
    sp<AospFaceClientCallback> clientCallback;

    /* Active user set through setActiveUser(); -1 until the first call. */
    int32_t userId = -1;
    bool hasActiveGroup = false;
    hidl_string storePath;

    /* Incremented whenever the active user or storage path changes. Used by
     * enumerate() to discard a count obtained for a group that is no longer
     * active. */
    uint64_t groupGeneration = 0;

    /* In-flight asynchronous operation (enroll / authenticate / remove).
     * Terminal vendor callbacks and cancel() clear it, after which late vendor
     * callbacks are ignored. operationGeneration invalidates error-path clears
     * from calls that have been superseded by a newer operation. */
    FaceOperation operation = FaceOperation::NONE;
    uint64_t operationGeneration = 0;
};

}  // namespace implementation
}  // namespace V1_0
}  // namespace face
}  // namespace biometrics
}  // namespace hardware
}  // namespace android

#endif  // ANDROID_HARDWARE_BIOMETRICS_FACE_V1_0_FACESESSIONSTATE_H
