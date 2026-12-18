/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Forwarding boundary between the AOSP android.hardware.biometrics.face@1.0
 * service and the stock OPPO face backend on the CPH1909 (A5s, MT6765).
 *
 * WHY THIS FILE EXISTS
 * --------------------
 * The fingerprint bring-up works by wrapping a *legacy* HAL module
 * (fingerprint.silead.default.so) that the AOSP fingerprint@2.1 service loads
 * through hw_get_module(). Face has no equivalent:
 *
 *   * Android 10 ships no android.hardware.biometrics.face@1.0 default service.
 *   * The vendor ships no legacy face HAL module (no face.*.so, no
 *     hw_get_module(FACE_HARDWARE_MODULE_ID) anywhere in the dump).
 *   * The stock face service implements a *custom*, vendor-namespaced HIDL
 *     interface: vendor.oppo.hardware.biometrics.face@1.0::IBiometricsFace,
 *     which the AOSP framework never binds to.
 *
 * So the design is a source-built AOSP face@1.0 service (this module) whose
 * implementation forwards the AOSP calls onto the OPPO vendor service. This
 * class is that proxy. It is deliberately the ONLY place that knows about the
 * vendor interface, mirroring how biometrics/fingerprint/ is the only place
 * that knows about the Silead/Egis modules.
 *
 * VENDOR SERVICE NOTES (verified against the stock 32-bit service binary)
 * -----------------------------------------------------------------------
 * The vendor interface under interfaces/vendor/hardware/biometrics/face/1.0/
 * is a source reconstruction. Its wire ABI (method order, argument/return
 * types, callback oneway-ness) matches the stock library; only the frozen
 * source hash differs, which getService() does not check.
 *
 * The stock vendor service is enabled (late_start, not oneshot) and the
 * ColorOS-only android.frameworks.faceservice@1.0.so it needs is shipped as
 * a prebuilt. It is acquired lazily with non-blocking tryGetService(): the
 * blocking getService() variant wedged the restarted shim in its constructor
 * before it registered, and a non-blocking retry is cheap.
 *
 * Stock behaviour that this shim adapts:
 *   * setNotify(callback, modelInit) stores the callback in face_hidl+8 and
 *     returns its own face_hidl pointer as deviceId. modelInit=true makes the
 *     vendor run its Hypnus action and SenseTimeEngine recognition-state
 *     notification, so the shim passes true. deviceId is replaced with the
 *     stable kOppoFaceDeviceId.
 *   * The vendor service loses its callback registration and active user on
 *     restart, so ensureBackend() re-registers the persistent callback adapter
 *     and re-applies the active user/path whenever a backend is acquired or
 *     replaced.
 *   * The vendor cancel methods both call face_cancel() -> goto_idle/resume,
 *     and the worker cancellation paths skip onError(CANCELED). The shim
 *     tracks active enroll/authenticate/remove operations and synthesizes
 *     CANCELED itself after cancel() (and on a user switch) after clearing the
 *     operation so late vendor callbacks are discarded.
 *   * Stock face_hidl::get(gid) is a logging stub. The vendor service binary
 *     is patched by tools/patch-face-service.py to instead return the
 *     enrolled template count from face_hidl::getEnrolledFaceCount(); the
 *     shim turns that count into the AOSP onEnumerate callback.
 *   * setActiveUser() validates/loads storePath/user.db and stores the group;
 *     user changes also require onLockoutChanged(0) per the AOSP interface.
 *     face_hidl::on_error dereferences its HIDL callback sp unchecked; the
 *     same patch script adds a Thumb null-check there.
 *
 * Operations with no faithful vendor equivalent (setFeature, getFeature,
 * userActivity, resetLockout) intentionally return OPERATION_NOT_SUPPORTED
 * rather than guessing. End-to-end face unlock is still gated by the vendor's
 * SenseTime OpenCL engine failing to initialize on this ROM's GPU/OCL stack.
 */

#ifndef ANDROID_HARDWARE_BIOMETRICS_FACE_V1_0_OPPOFACEHAL_H
#define ANDROID_HARDWARE_BIOMETRICS_FACE_V1_0_OPPOFACEHAL_H

#include <android/hardware/biometrics/face/1.0/IBiometricsFace.h>
#include <android/hardware/biometrics/face/1.0/IBiometricsFaceClientCallback.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>

/* Reconstructed OPPO vendor interface; see
 * interfaces/vendor/hardware/biometrics/face/1.0/. */
#include <vendor/oppo/hardware/biometrics/face/1.0/IBiometricsFace.h>
#include <vendor/oppo/hardware/biometrics/face/1.0/IBiometricsFaceClientCallback.h>

#include "FaceSessionState.h"
#include "OppoFaceCallback.h"

namespace android {
namespace hardware {
namespace biometrics {
namespace face {
namespace V1_0 {
namespace implementation {

/*
 * Proxy to the stock OPPO face service.
 *
 * The method names here are the *AOSP* face@1.0 operations (what Face calls);
 * the doc comment on each records the vendor call it forwards to.
 */
class OppoFaceHal {
  public:
    OppoFaceHal();
    ~OppoFaceHal();

    /* Makes one non-blocking attempt to connect to the vendor service and
     * sync the current callback/active group to it. Returns false if the
     * backend is unavailable; operations retry lazily via ensureBackend(), so
     * registration of the AOSP interface never waits on the backend. */
    bool initialize();

    /* AOSP setCallback() -> vendor setNotify(callback, modelInit=true) */
    OptionalUint64 setNotify(const sp<IBiometricsFaceClientCallback>& callback);

    /* AOSP setActiveUser() -> vendor setActiveGroup() */
    Status setActiveUser(int32_t userId, const hidl_string& storePath);

    /* AOSP generateChallenge() -> vendor preEnroll() */
    OptionalUint64 preEnroll();

    /* AOSP enroll() -> vendor enroll() */
    Status enroll(const hidl_vec<uint8_t>& hat, uint32_t timeoutSec,
                  const hidl_vec<Feature>& disabledFeatures);

    /* AOSP revokeChallenge() -> vendor postEnroll() */
    Status postEnroll();

    /* AOSP setFeature() -> no faithful vendor equivalent */
    Status setFeature(Feature feature, bool enabled, const hidl_vec<uint8_t>& hat, uint32_t faceId);

    /* AOSP getFeature() -> no faithful vendor equivalent */
    OptionalBool getFeature(Feature feature, uint32_t faceId);

    /* AOSP getAuthenticatorId() -> vendor getAuthenticatorId() */
    OptionalUint64 getAuthenticatorId();

    /* AOSP cancel() -> vendor cancelAuthentication()/cancelEnrollment() */
    Status cancel();

    /* AOSP enumerate() -> patched vendor get(gid) returning enrolled count */
    Status enumerate();

    /* AOSP remove() -> vendor remove() */
    Status remove(uint32_t faceId);

    /* AOSP authenticate() -> vendor authenticate() */
    Status authenticate(uint64_t operationId);

    /* AOSP userActivity() -> no vendor equivalent */
    Status userActivity();

    /* AOSP resetLockout() -> no vendor equivalent */
    Status resetLockout(const hidl_vec<uint8_t>& hat);

  private:
    struct BackendConnection {
        sp<vface::IBiometricsFace> backend;
        /* OK, OPERATION_NOT_SUPPORTED (no service) or INTERNAL_ERROR
         * (transport failure while acquiring/syncing). */
        Status status = Status::OPERATION_NOT_SUPPORTED;
        /* Result of applying setActiveGroup during this call, if it was
         * needed; OK when already synced or no active group is set. */
        Status groupStatus = Status::OK;
    };

    /* Returns the cached backend proxy, acquiring it with one non-blocking
     * tryGetService attempt if needed, and ensures the persistent callback
     * adapter is registered and the active group is applied on it. */
    BackendConnection ensureBackend();

    /* Drops the cached backend if it is still `backend` (called after a
     * transport failure so the next operation re-acquires a live proxy). */
    void dropBackend(const sp<vface::IBiometricsFace>& backend);

    /* Same as dropBackend(), for callers already holding mBackendMutex. */
    void dropBackendLocked(const sp<vface::IBiometricsFace>& backend);

    /* Starts tracking an asynchronous operation on the active user. Returns
     * false if no active user has been set. */
    bool beginOperation(FaceOperation operation, int32_t* userId, uint64_t* generation);

    /* Clears the operation only if it is still the one identified by
     * (operation, generation). */
    void clearOperationIfCurrent(FaceOperation operation, uint64_t generation);

    /* Guards mBackend and the per-backend sync bookkeeping. Lock order is
     * mBackendMutex -> mState->mutex; no code holds mState->mutex while
     * calling ensureBackend() or dropBackend(). */
    std::mutex mBackendMutex;

    /* Connection to the stock vendor face service. Null until initialize()
     * or the first operation acquires it; cleared on transport failure. */
    sp<vface::IBiometricsFace> mBackend;

    /* Whether the persistent adapter has been passed to setNotify() on the
     * current backend. */
    bool mCallbackRegistered = false;

    /* Active group currently applied on the current backend. */
    static constexpr int32_t kUnsetUserId = std::numeric_limits<int32_t>::min();
    int32_t mSyncedUserId = kUnsetUserId;
    hidl_string mSyncedStorePath;

    /* Shared session state and persistent vendor callback adapter. */
    std::shared_ptr<FaceSessionState> mState;
    sp<OppoFaceCallback> mCallback;
};

}  // namespace implementation
}  // namespace V1_0
}  // namespace face
}  // namespace biometrics
}  // namespace hardware
}  // namespace android

#endif  // ANDROID_HARDWARE_BIOMETRICS_FACE_V1_0_OPPOFACEHAL_H
