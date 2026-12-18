/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Forwarding implementation of the OPPO face boundary.
 *
 * Every AOSP face@1.0 call is translated onto the stock
 * vendor.oppo.hardware.biometrics.face@1.0 interface reconstructed under
 * interfaces/vendor/hardware/biometrics/face/1.0/, and vendor callbacks are
 * adapted back to the AOSP callback by OppoFaceCallback.
 *
 * The stock vendor service binary is patched by
 * tools/patch-face-service.py:
 *   - face_hidl::on_error gets a null-check for its callback sp;
 *   - face_hidl::get() returns the enrolled template count from
 *     face_hidl::getEnrolledFaceCount() instead of being a logging stub.
 *
 * Where there is no faithful vendor equivalent the call intentionally reports
 * OPERATION_NOT_SUPPORTED instead of guessing.
 */

#define LOG_TAG "OppoFaceHal"

#include "OppoFaceHal.h"

#include <inttypes.h>
#include <log/log.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>

namespace android {
namespace hardware {
namespace biometrics {
namespace face {
namespace V1_0 {
namespace implementation {

using ::android::hardware::hidl_array;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::Return;

namespace {

/* The FQName of the stock vendor service this proxy forwards to. */
constexpr const char* kOppoFaceServiceName =
        "vendor.oppo.hardware.biometrics.face@1.0::IBiometricsFace";

/* The vendor enroll() takes a fixed-size HAT array (69 bytes); AOSP takes a
 * variable vec<uint8_t>. */
constexpr size_t kHatSize = 69;

OptionalUint64 optU64(Status status, uint64_t value) {
    OptionalUint64 result;
    result.status = status;
    result.value = value;
    return result;
}

OptionalBool optBool(Status status, bool value) {
    OptionalBool result;
    result.status = status;
    result.value = value;
    return result;
}

/* Vendor RequestStatus is a Linux-errno-like int32_t; AOSP Status is a small
 * uint32_t enum. Note that the patched vendor get() overloads its return with
 * a non-negative template count, which callers of enumerate() interpret
 * directly rather than through this function. */
Status toAospStatus(vface::RequestStatus status) {
    switch (status) {
        case vface::RequestStatus::SYS_OK:
            return Status::OK;
        case vface::RequestStatus::SYS_EINVAL:
            return Status::ILLEGAL_ARGUMENT;
        case vface::RequestStatus::SYS_ENOENT:
            return Status::NOT_ENROLLED;
        default:
            return Status::INTERNAL_ERROR;
    }
}

/* Consumes a HIDL Return<> and reports transport success. Every Return
 * must be checked: libhidlbase's return_status destructor aborts the
 * process on an unchecked transport failure (observed on device
 * 2026-12-12: unchecked cancel() to a dead backend -> SIGABRT), and a
 * (void) cast does not count as checking. */
template <typename T>
bool transportOk(const Return<T>& ret, const char* what) {
    if (ret.isOk()) {
        return true;
    }
    ALOGE("%s: vendor call failed (%s)", what, ret.description().c_str());
    return false;
}

bool sameString(const hidl_string& a, const hidl_string& b) {
    return strcmp(a.c_str(), b.c_str()) == 0;
}

}  // namespace

OppoFaceHal::OppoFaceHal()
    : mState(std::make_shared<FaceSessionState>()),
      mCallback(new OppoFaceCallback(mState)) {}

OppoFaceHal::~OppoFaceHal() = default;

void OppoFaceHal::dropBackendLocked(const sp<vface::IBiometricsFace>& backend) {
    if (mBackend != backend) {
        return;
    }
    mBackend = nullptr;
    mCallbackRegistered = false;
    mSyncedUserId = kUnsetUserId;
    mSyncedStorePath = "";
    ALOGW("dropped vendor face backend");
}

void OppoFaceHal::dropBackend(const sp<vface::IBiometricsFace>& backend) {
    std::lock_guard<std::mutex> lock(mBackendMutex);
    dropBackendLocked(backend);
}

OppoFaceHal::BackendConnection OppoFaceHal::ensureBackend() {
    BackendConnection result;
    std::lock_guard<std::mutex> backendLock(mBackendMutex);

    if (mBackend == nullptr) {
        /* tryGetService (not getService): a single non-blocking attempt.
         * The stock vendor face service is binderized per the VINTF
         * manifest (<transport>hwbinder</transport>) and has no -impl stub,
         * so getStub=false. The blocking getService() variant retries forever
         * and wedged this process in its constructor on 2026-12-12 after the
         * backend died, before it ever registered. */
        mBackend = vface::IBiometricsFace::tryGetService("default", false);
        mCallbackRegistered = false;
        mSyncedUserId = kUnsetUserId;
        mSyncedStorePath = "";
        if (mBackend == nullptr) {
            ALOGW("OPPO vendor face service (%s) is not available; will retry on the next "
                  "operation",
                  kOppoFaceServiceName);
            result.status = Status::OPERATION_NOT_SUPPORTED;
            return result;
        }
        ALOGI("connected to %s", kOppoFaceServiceName);
    }

    sp<FaceSessionState::AospFaceClientCallback> clientCallback;
    int32_t userId = -1;
    bool hasActiveGroup = false;
    hidl_string storePath;
    {
        std::lock_guard<std::mutex> stateLock(mState->mutex);
        clientCallback = mState->clientCallback;
        userId = mState->userId;
        hasActiveGroup = mState->hasActiveGroup;
        storePath = mState->storePath;
    }

    if (clientCallback != nullptr && !mCallbackRegistered) {
        /* modelInit=true: stock face_hidl::setNotify only performs its Hypnus
         * action and SenseTimeEngine::notifyRecognitionStateChanged(2) when
         * this bool is true. The vendor returned deviceId is its face_hidl
         * pointer; the shim intentionally exposes kOppoFaceDeviceId instead. */
        Return<uint64_t> ret = mBackend->setNotify(mCallback, true);
        if (!transportOk(ret, "setNotify")) {
            dropBackendLocked(mBackend);
            result.status = Status::INTERNAL_ERROR;
            return result;
        }
        mCallbackRegistered = true;
        ALOGI("registered vendor setNotify callback (modelInit=true, vendorDeviceId=%" PRIu64 ")",
              ret.withDefault(0));
    }

    if (hasActiveGroup &&
        (mSyncedUserId != userId || !sameString(mSyncedStorePath, storePath))) {
        Return<vface::RequestStatus> ret =
                mBackend->setActiveGroup(static_cast<uint32_t>(userId), storePath);
        if (!transportOk(ret, "setActiveGroup")) {
            dropBackendLocked(mBackend);
            result.status = Status::INTERNAL_ERROR;
            return result;
        }
        const vface::RequestStatus vendorStatus =
                ret.withDefault(vface::RequestStatus::SYS_UNKNOWN);
        result.groupStatus = toAospStatus(vendorStatus);
        if (result.groupStatus == Status::OK) {
            mSyncedUserId = userId;
            mSyncedStorePath = storePath;
            ALOGI("synced vendor active group: userId=%d", userId);
        } else {
            /* Keep the backend connected and retry the group sync on the next
             * operation; the vendor may still be loading its storage. */
            ALOGW("vendor setActiveGroup(userId=%d) failed: status=%d", userId,
                  static_cast<int32_t>(vendorStatus));
        }
    }

    result.backend = mBackend;
    result.status = Status::OK;
    return result;
}

bool OppoFaceHal::initialize() {
    /* One non-blocking attempt; ensureBackend() retries lazily per
     * operation. Registration of the AOSP interface must never wait on
     * the backend. */
    return ensureBackend().backend != nullptr;
}

OptionalUint64 OppoFaceHal::setNotify(const sp<IBiometricsFaceClientCallback>& callback) {
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        mState->clientCallback = callback;
    }

    if (callback == nullptr) {
        ALOGW("setNotify: null AOSP client callback");
        return optU64(Status::OK, kOppoFaceDeviceId);
    }

    BackendConnection conn = ensureBackend();
    if (conn.backend == nullptr) {
        ALOGW("setNotify: no vendor backend");
        return optU64(conn.status, 0);
    }

    /* The persistent adapter is registered with the vendor on first connect
     * and re-registered automatically after any backend reconnect. */
    return optU64(Status::OK, kOppoFaceDeviceId);
}

Status OppoFaceHal::setActiveUser(int32_t userId, const hidl_string& storePath) {
    if (userId < 0) {
        ALOGW("setActiveUser: illegal userId=%d", userId);
        return Status::ILLEGAL_ARGUMENT;
    }

    bool userChanged = false;
    bool canceledOperation = false;
    int32_t canceledUserId = -1;
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        userChanged = (mState->userId != userId);
        /* Per IBiometricsFace::setActiveUser(), calling it with the same
         * userId has no effect on the state machine. Only a real user change
         * cancels an in-progress operation. */
        if (userChanged && mState->operation != FaceOperation::NONE) {
            canceledOperation = true;
            canceledUserId = mState->userId;
            mState->operation = FaceOperation::NONE;
            mState->operationGeneration++;
        }
        if (mState->userId != userId || !mState->hasActiveGroup ||
            !sameString(mState->storePath, storePath)) {
            mState->groupGeneration++;
        }
        mState->userId = userId;
        mState->storePath = storePath;
        mState->hasActiveGroup = true;
    }

    /* The AOSP interface requires cancelling any in-progress operation on a
     * user change. Clear our operation above so vendor cancellation callbacks
     * are ignored, and synthesize CANCELED for the old operation. */
    if (canceledOperation) {
        mCallback->synthesizeError(FaceError::CANCELED, 0, canceledUserId);
    }

    BackendConnection conn = ensureBackend();

    /* IBiometricsFace::setActiveUser() must invoke onLockoutChanged() in
     * response to a user change; the vendor exposes no lockout state, so report
     * the not-locked-out timeout of 0. */
    if (userChanged) {
        mCallback->notifyLockoutChanged(0);
    }

    if (conn.backend == nullptr) {
        ALOGW("setActiveUser(%d): no vendor backend", userId);
        return conn.status;
    }
    return conn.groupStatus;
}

OptionalUint64 OppoFaceHal::preEnroll() {
    BackendConnection conn = ensureBackend();
    if (conn.backend == nullptr) {
        ALOGW("preEnroll: no vendor backend");
        return optU64(conn.status, 0);
    }
    Return<uint64_t> ret = conn.backend->preEnroll();
    if (!transportOk(ret, "preEnroll")) {
        dropBackend(conn.backend);
        return optU64(Status::INTERNAL_ERROR, 0);
    }
    return optU64(Status::OK, ret.withDefault(0));
}

Status OppoFaceHal::enroll(const hidl_vec<uint8_t>& hat, uint32_t timeoutSec,
                           const hidl_vec<Feature>& disabledFeatures) {
    /* The vendor enroll() has no disabledFeatures parameter; AOSP feature
     * flags are not forwarded here (see setFeature()). */
    if (disabledFeatures.size() > 0) {
        ALOGW("enroll: %zu disabledFeatures ignored (no vendor equivalent)",
              disabledFeatures.size());
    }

    BackendConnection conn = ensureBackend();
    if (conn.backend == nullptr) {
        ALOGW("enroll: no vendor backend");
        return conn.status;
    }
    if (conn.groupStatus != Status::OK) {
        ALOGW("enroll: active group sync failed");
        return conn.groupStatus;
    }

    int32_t userId = -1;
    uint64_t generation = 0;
    if (!beginOperation(FaceOperation::ENROLL, &userId, &generation)) {
        ALOGW("enroll: no active user");
        return Status::ILLEGAL_ARGUMENT;
    }

    hidl_array<uint8_t, kHatSize> vendorHat;
    std::memset(vendorHat.data(), 0, vendorHat.size());
    const size_t copy = std::min(hat.size(), vendorHat.size());
    if (copy > 0) {
        std::memcpy(vendorHat.data(), hat.data(), copy);
    }
    if (hat.size() > vendorHat.size()) {
        ALOGW("enroll: truncating HAT of %zu bytes to vendor size %zu", hat.size(),
              vendorHat.size());
    } else if (hat.size() < vendorHat.size()) {
        ALOGW("enroll: zero-padding HAT of %zu bytes to vendor size %zu", hat.size(),
              vendorHat.size());
    }

    Return<vface::RequestStatus> ret =
            conn.backend->enroll(vendorHat, static_cast<uint32_t>(userId), timeoutSec);
    if (!transportOk(ret, "enroll")) {
        clearOperationIfCurrent(FaceOperation::ENROLL, generation);
        dropBackend(conn.backend);
        return Status::INTERNAL_ERROR;
    }
    const Status status = toAospStatus(ret.withDefault(vface::RequestStatus::SYS_UNKNOWN));
    if (status != Status::OK) {
        clearOperationIfCurrent(FaceOperation::ENROLL, generation);
    }
    return status;
}

Status OppoFaceHal::postEnroll() {
    BackendConnection conn = ensureBackend();
    if (conn.backend == nullptr) {
        ALOGW("postEnroll: no vendor backend");
        return conn.status;
    }
    Return<vface::RequestStatus> ret = conn.backend->postEnroll();
    if (!transportOk(ret, "postEnroll")) {
        dropBackend(conn.backend);
        return Status::INTERNAL_ERROR;
    }
    return toAospStatus(ret.withDefault(vface::RequestStatus::SYS_UNKNOWN));
}

Status OppoFaceHal::setFeature(Feature feature, bool enabled, const hidl_vec<uint8_t>& hat,
                               uint32_t faceId) {
    /* The only vendor switch is SwitchType::TYPE_CLOSE_EYE_DETECT, which has no
     * AOSP face@1.0 Feature equivalent (REQUIRE_ATTENTION/REQUIRE_DIVERSITY).
     * Guessing would silently change security behaviour, so refuse. */
    (void)enabled;
    (void)hat;
    (void)faceId;
    ALOGW("setFeature(feature=%d): no faithful vendor mapping; reporting "
          "OPERATION_NOT_SUPPORTED",
          static_cast<int>(feature));
    return Status::OPERATION_NOT_SUPPORTED;
}

OptionalBool OppoFaceHal::getFeature(Feature feature, uint32_t faceId) {
    (void)faceId;
    ALOGW("getFeature(feature=%d): no faithful vendor mapping; reporting "
          "OPERATION_NOT_SUPPORTED",
          static_cast<int>(feature));
    return optBool(Status::OPERATION_NOT_SUPPORTED, false);
}

OptionalUint64 OppoFaceHal::getAuthenticatorId() {
    BackendConnection conn = ensureBackend();
    if (conn.backend == nullptr) {
        ALOGW("getAuthenticatorId: no vendor backend");
        return optU64(conn.status, 0);
    }
    Return<uint64_t> ret = conn.backend->getAuthenticatorId();
    if (!transportOk(ret, "getAuthenticatorId")) {
        dropBackend(conn.backend);
        return optU64(Status::INTERNAL_ERROR, 0);
    }
    return optU64(Status::OK, ret.withDefault(0));
}

Status OppoFaceHal::cancel() {
    bool canceledOperation = false;
    int32_t canceledUserId = -1;
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        if (mState->operation != FaceOperation::NONE) {
            canceledOperation = true;
            canceledUserId = mState->userId;
            mState->operation = FaceOperation::NONE;
            mState->operationGeneration++;
        }
    }

    /* Clear the operation before invoking the vendor so its (possibly
     * duplicate) CANCELED callback is dropped. Both stock cancel calls invoke
     * face_cancel() -> face_hal_goto_idle()/resume(); issue both best-effort,
     * checking every Return<> (an unchecked Return aborts on transport
     * failure). */
    BackendConnection conn = ensureBackend();
    bool transportFailed = false;
    if (conn.backend == nullptr) {
        ALOGW("cancel: no vendor backend");
    } else {
        Return<vface::RequestStatus> authRet = conn.backend->cancelAuthentication();
        if (!transportOk(authRet, "cancelAuthentication")) {
            transportFailed = true;
        }
        Return<vface::RequestStatus> enrollRet = conn.backend->cancelEnrollment();
        if (!transportOk(enrollRet, "cancelEnrollment")) {
            transportFailed = true;
        }
        if (transportFailed) {
            dropBackend(conn.backend);
        }
    }

    /* The vendor's worker cancellation paths skip onError(CANCELED), and the
     * AOSP framework's enroll/authenticate clients only finish when that error
     * arrives. Synthesize it for any operation that was active when cancel()
     * was called; return OK because the cancellation request was accepted. */
    if (canceledOperation) {
        mCallback->synthesizeError(FaceError::CANCELED, 0, canceledUserId);
    }
    return Status::OK;
}

Status OppoFaceHal::enumerate() {
    BackendConnection conn = ensureBackend();
    if (conn.backend == nullptr) {
        ALOGW("enumerate: no vendor backend");
        return conn.status;
    }
    if (conn.groupStatus != Status::OK) {
        ALOGW("enumerate: active group sync failed");
        return conn.groupStatus;
    }

    int32_t userId = -1;
    uint64_t groupGeneration = 0;
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        if (!mState->hasActiveGroup || mState->userId < 0) {
            ALOGW("enumerate: no active user");
            return Status::ILLEGAL_ARGUMENT;
        }
        userId = mState->userId;
        groupGeneration = mState->groupGeneration;
    }

    /* The patched stock face_hidl::get(gid) returns the enrolled template count
     * (>= 0) as its RequestStatus payload; negative values keep their vendor
     * RequestStatus error meaning. The stock implementation otherwise only
     * logs and returns SYS_OK, never invoking onEnumerate. */
    Return<vface::RequestStatus> ret =
            conn.backend->get(static_cast<uint32_t>(userId));
    if (!transportOk(ret, "enumerate(get)")) {
        dropBackend(conn.backend);
        return Status::INTERNAL_ERROR;
    }
    const vface::RequestStatus vendorStatus =
            ret.withDefault(vface::RequestStatus::SYS_UNKNOWN);
    const int32_t raw = static_cast<int32_t>(vendorStatus);
    if (raw < 0) {
        ALOGW("vendor get(userId=%d) failed: status=%d", userId, raw);
        return toAospStatus(vendorStatus);
    }

    /* Ensure the query result still belongs to the active user/group and that
     * the framework has not changed group while the vendor call was in flight. */
    bool active = false;
    int32_t activeUserId = -1;
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        active = mState->hasActiveGroup && mState->userId == userId &&
                 mState->groupGeneration == groupGeneration;
        activeUserId = mState->userId;
    }
    if (!active) {
        ALOGW("enumerate: active user changed while querying vendor (count=%d)", raw);
        return Status::INTERNAL_ERROR;
    }

    /* Single-template normalization: any positive count maps to the stable
     * template id used by enrollment/authentication/removal callbacks. */
    hidl_vec<uint32_t> faceIds;
    if (raw > 0) {
        faceIds.resize(1);
        faceIds[0] = kOppoFaceId;
    }
    ALOGI("enumerate(userId=%d): vendor count=%d -> %zu AOSP face id(s)", activeUserId, raw,
          faceIds.size());
    mCallback->synthesizeEnumerate(faceIds, activeUserId);
    return Status::OK;
}

Status OppoFaceHal::remove(uint32_t faceId) {
    BackendConnection conn = ensureBackend();
    if (conn.backend == nullptr) {
        ALOGW("remove: no vendor backend");
        return conn.status;
    }
    if (conn.groupStatus != Status::OK) {
        ALOGW("remove: active group sync failed");
        return conn.groupStatus;
    }

    int32_t userId = -1;
    uint64_t generation = 0;
    if (!beginOperation(FaceOperation::REMOVE, &userId, &generation)) {
        ALOGW("remove: no active user");
        return Status::ILLEGAL_ARGUMENT;
    }

    /* AOSP faceId 0 means "all faces"; the single-template vendor remove()
     * takes (gid, fid) and matches the active group, ignoring fid in the stock
     * implementation, so pass the requested id through. */
    Return<vface::RequestStatus> ret =
            conn.backend->remove(static_cast<uint32_t>(userId), faceId);
    if (!transportOk(ret, "remove")) {
        clearOperationIfCurrent(FaceOperation::REMOVE, generation);
        dropBackend(conn.backend);
        return Status::INTERNAL_ERROR;
    }
    const Status status = toAospStatus(ret.withDefault(vface::RequestStatus::SYS_UNKNOWN));
    if (status != Status::OK) {
        clearOperationIfCurrent(FaceOperation::REMOVE, generation);
    }
    return status;
}

Status OppoFaceHal::authenticate(uint64_t operationId) {
    BackendConnection conn = ensureBackend();
    if (conn.backend == nullptr) {
        ALOGW("authenticate: no vendor backend");
        return conn.status;
    }
    if (conn.groupStatus != Status::OK) {
        ALOGW("authenticate: active group sync failed");
        return conn.groupStatus;
    }

    int32_t userId = -1;
    uint64_t generation = 0;
    if (!beginOperation(FaceOperation::AUTHENTICATE, &userId, &generation)) {
        ALOGW("authenticate: no active user");
        return Status::ILLEGAL_ARGUMENT;
    }

    /* Vendor authenticate(operationId, gid, arg3) has an extra trailing
     * argument of unknown meaning; pass 0. */
    Return<vface::RequestStatus> ret =
            conn.backend->authenticate(operationId, static_cast<uint32_t>(userId), 0);
    if (!transportOk(ret, "authenticate")) {
        clearOperationIfCurrent(FaceOperation::AUTHENTICATE, generation);
        dropBackend(conn.backend);
        return Status::INTERNAL_ERROR;
    }
    const Status status = toAospStatus(ret.withDefault(vface::RequestStatus::SYS_UNKNOWN));
    if (status != Status::OK) {
        clearOperationIfCurrent(FaceOperation::AUTHENTICATE, generation);
    }
    return status;
}

Status OppoFaceHal::userActivity() {
    /* No vendor equivalent. AOSP itself allows OPERATION_NOT_SUPPORTED here. */
    ALOGW("userActivity: no vendor equivalent");
    return Status::OPERATION_NOT_SUPPORTED;
}

Status OppoFaceHal::resetLockout(const hidl_vec<uint8_t>& hat) {
    /* No vendor equivalent (the vendor interface has no lockout reset). */
    (void)hat;
    ALOGW("resetLockout: no vendor equivalent");
    return Status::OPERATION_NOT_SUPPORTED;
}

bool OppoFaceHal::beginOperation(FaceOperation operation, int32_t* userId,
                                 uint64_t* generation) {
    std::lock_guard<std::mutex> lock(mState->mutex);
    if (!mState->hasActiveGroup || mState->userId < 0) {
        return false;
    }
    if (mState->operation != FaceOperation::NONE) {
        ALOGW("starting operation %d while operation %d was still active",
              static_cast<int>(operation), static_cast<int>(mState->operation));
    }
    mState->operation = operation;
    mState->operationGeneration++;
    *userId = mState->userId;
    *generation = mState->operationGeneration;
    return true;
}

void OppoFaceHal::clearOperationIfCurrent(FaceOperation operation, uint64_t generation) {
    std::lock_guard<std::mutex> lock(mState->mutex);
    if (mState->operation == operation && mState->operationGeneration == generation) {
        mState->operation = FaceOperation::NONE;
    }
}

}  // namespace implementation
}  // namespace V1_0
}  // namespace face
}  // namespace biometrics
}  // namespace hardware
}  // namespace android
