/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Vendor -> AOSP callback translation for the OPPO face HAL shim.
 */

#define LOG_TAG "OppoFaceHal"

#include "OppoFaceCallback.h"

#include <inttypes.h>
#include <log/log.h>

#include <utility>

namespace android {
namespace hardware {
namespace biometrics {
namespace face {
namespace V1_0 {
namespace implementation {

using ::android::hardware::Return;
using ::android::hardware::Void;

namespace {

/* Vendor acquired-info -> AOSP acquired-info. Values 1..19 of the vendor enum
 * have standard AOSP counterparts where their meaning maps cleanly. Vendor
 * states with no distinct AOSP counterpart (PARTIAL, TOO_SLOW, TOO_FAST,
 * HACKER, LOW_SIMILARITY) map to AOSP INSUFFICIENT, the catch-all for
 * recoverable acquisition errors. Unknown values and vendor extensions map to
 * VENDOR with the raw value (or vendor-base-relative code for values >= 1000)
 * in vendorCode. */
FaceAcquiredInfo toAospAcquired(vface::FaceAcquiredInfo info, int32_t* vendorCode) {
    *vendorCode = 0;
    const int32_t raw = static_cast<int32_t>(info);
    const int32_t vendorBase =
            static_cast<int32_t>(vface::FaceAcquiredInfo::ACQUIRED_VENDOR_BASE);

    switch (info) {
        case vface::FaceAcquiredInfo::ACQUIRED_GOOD:
            return FaceAcquiredInfo::GOOD;
        case vface::FaceAcquiredInfo::ACQUIRED_PARTIAL:
            return FaceAcquiredInfo::INSUFFICIENT;
        case vface::FaceAcquiredInfo::ACQUIRED_INSUFFICIENT:
            return FaceAcquiredInfo::INSUFFICIENT;
        case vface::FaceAcquiredInfo::ACQUIRED_IMAGER_DIRTY:
            return FaceAcquiredInfo::SENSOR_DIRTY;
        case vface::FaceAcquiredInfo::ACQUIRED_TOO_SLOW:
            return FaceAcquiredInfo::INSUFFICIENT;
        case vface::FaceAcquiredInfo::ACQUIRED_TOO_FAST:
            return FaceAcquiredInfo::INSUFFICIENT;
        case vface::FaceAcquiredInfo::ACQUIRED_FAR_FACE:
            return FaceAcquiredInfo::TOO_FAR;
        case vface::FaceAcquiredInfo::ACQUIRED_NEAR_FACE:
            return FaceAcquiredInfo::TOO_CLOSE;
        case vface::FaceAcquiredInfo::ACQUIRED_NO_FACE:
            return FaceAcquiredInfo::NOT_DETECTED;
        case vface::FaceAcquiredInfo::ACQUIRED_SHIFTING:
            return FaceAcquiredInfo::TOO_MUCH_MOTION;
        case vface::FaceAcquiredInfo::ACQUIRED_DARK:
            return FaceAcquiredInfo::TOO_DARK;
        case vface::FaceAcquiredInfo::ACQUIRED_HACKER:
            return FaceAcquiredInfo::INSUFFICIENT;
        case vface::FaceAcquiredInfo::ACQUIRED_LOW_SIMILARITY:
            return FaceAcquiredInfo::INSUFFICIENT;
        case vface::FaceAcquiredInfo::ACQUIRED_BRIGHT:
            return FaceAcquiredInfo::TOO_BRIGHT;
        case vface::FaceAcquiredInfo::ACQUIRED_LEFT:
            return FaceAcquiredInfo::FACE_TOO_LEFT;
        case vface::FaceAcquiredInfo::ACQUIRED_RIGHT:
            return FaceAcquiredInfo::FACE_TOO_RIGHT;
        case vface::FaceAcquiredInfo::ACQUIRED_UP:
            return FaceAcquiredInfo::FACE_TOO_HIGH;
        case vface::FaceAcquiredInfo::ACQUIRED_DOWN:
            return FaceAcquiredInfo::FACE_TOO_LOW;
        case vface::FaceAcquiredInfo::ACQUIRED_VENDOR_BASE:
        default:
            *vendorCode = (raw >= vendorBase) ? (raw - vendorBase) : raw;
            return FaceAcquiredInfo::VENDOR;
    }
}

/* Vendor error -> AOSP error. Numeric values 1..6 match AOSP's 1..6;
 * 7 and 9 are mapped to the AOSP lockout errors if a vendor build reports
 * them. Values >= 1000 are vendor-specific and map to VENDOR with the
 * vendor-base-relative code in vendorCode. ERROR_NO_ERROR (0) is not an error
 * callback at all and returns false. */
bool toAospError(vface::FaceError error, FaceError* outError, int32_t* vendorCode) {
    *vendorCode = 0;
    const int32_t raw = static_cast<int32_t>(error);
    const int32_t vendorBase =
            static_cast<int32_t>(vface::FaceError::ERROR_FACE_VENDOR_BASE);

    switch (raw) {
        case 0:  // ERROR_NO_ERROR
            return false;
        case 1:
            *outError = FaceError::HW_UNAVAILABLE;
            return true;
        case 2:
            *outError = FaceError::UNABLE_TO_PROCESS;
            return true;
        case 3:
            *outError = FaceError::TIMEOUT;
            return true;
        case 4:
            *outError = FaceError::NO_SPACE;
            return true;
        case 5:
            *outError = FaceError::CANCELED;
            return true;
        case 6:
            *outError = FaceError::UNABLE_TO_REMOVE;
            return true;
        case 7:
            *outError = FaceError::LOCKOUT;
            return true;
        case 9:
            *outError = FaceError::LOCKOUT_PERMANENT;
            return true;
        default:
            *outError = FaceError::VENDOR;
            *vendorCode = (raw >= vendorBase) ? (raw - vendorBase) : raw;
            return true;
    }
}

void logCallbackFailure(const char* what, const Return<void>& ret) {
    if (!ret.isOk()) {
        ALOGW("forward %s failed: %s", what, ret.description().c_str());
    }
}

}  // namespace

OppoFaceCallback::OppoFaceCallback(std::shared_ptr<FaceSessionState> state)
    : mState(std::move(state)) {}

sp<FaceSessionState::AospFaceClientCallback> OppoFaceCallback::callbackSnapshot() {
    std::lock_guard<std::mutex> lock(mState->mutex);
    return mState->clientCallback;
}

Return<void> OppoFaceCallback::onEnrollResult(uint64_t deviceId, uint32_t faceId, uint32_t groupId,
                                              uint32_t remaining) {
    sp<FaceSessionState::AospFaceClientCallback> callback;
    int32_t userId = -1;
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        if (mState->operation != FaceOperation::ENROLL) {
            ALOGW("dropping stale onEnrollResult(faceId=%u groupId=%u remaining=%u): "
                  "no enroll operation active",
                  faceId, groupId, remaining);
            return Void();
        }
        userId = mState->userId;
        if (remaining == 0) {
            mState->operation = FaceOperation::NONE;
        }
        callback = mState->clientCallback;
    }

    ALOGI("onEnrollResult(deviceId=%" PRIu64 ", faceId=%u, groupId=%u, remaining=%u)",
          deviceId, faceId, groupId, remaining);
    if (callback != nullptr) {
        auto ret = callback->onEnrollResult(kOppoFaceDeviceId, kOppoFaceId, userId, remaining);
        logCallbackFailure("onEnrollResult", ret);
    }
    return Void();
}

Return<void> OppoFaceCallback::onAcquired(uint64_t deviceId,
                                          vface::FaceAcquiredInfo acquiredInfo) {
    int32_t vendorCode = 0;
    const FaceAcquiredInfo aospInfo = toAospAcquired(acquiredInfo, &vendorCode);

    sp<FaceSessionState::AospFaceClientCallback> callback;
    int32_t userId = -1;
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        const FaceOperation op = mState->operation;
        if (op != FaceOperation::ENROLL && op != FaceOperation::AUTHENTICATE) {
            ALOGW("dropping stale onAcquired(%d): no enroll/authenticate operation active",
                  static_cast<int32_t>(acquiredInfo));
            return Void();
        }
        userId = mState->userId;
        callback = mState->clientCallback;
    }

    ALOGI("onAcquired(deviceId=%" PRIu64 ", vendorInfo=%d -> aospInfo=%d, vendorCode=%d)",
          deviceId, static_cast<int32_t>(acquiredInfo), static_cast<int32_t>(aospInfo), vendorCode);
    if (callback != nullptr) {
        auto ret = callback->onAcquired(kOppoFaceDeviceId, userId, aospInfo, vendorCode);
        logCallbackFailure("onAcquired", ret);
    }
    return Void();
}

Return<void> OppoFaceCallback::onAuthenticated(uint64_t deviceId, uint32_t faceId,
                                               uint32_t groupId, uint32_t token,
                                               const hidl_vec<uint8_t>& hat) {
    sp<FaceSessionState::AospFaceClientCallback> callback;
    int32_t userId = -1;
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        if (mState->operation != FaceOperation::AUTHENTICATE) {
            ALOGW("dropping stale onAuthenticated(faceId=%u groupId=%u): "
                  "no authenticate operation active",
                  faceId, groupId);
            return Void();
        }
        /* FaceService removes the authentication client on either success or
         * failure, so every onAuthenticated callback is terminal. */
        mState->operation = FaceOperation::NONE;
        userId = mState->userId;
        callback = mState->clientCallback;
    }

    /* The vendor passes a non-zero match/result value on success and 0 on a
     * failed match; AOSP uses faceId != 0 as the success signal. Preserve the
     * success/failure distinction while normalizing to the shim's template id.
     * The vendor uint32_t token argument is retry/score metadata, not a HAT;
     * the AOSP token is the trailing hat vector. */
    const uint32_t aospFaceId = (faceId == 0) ? 0 : kOppoFaceId;
    ALOGI("onAuthenticated(deviceId=%" PRIu64 ", faceId=%u -> %u, groupId=%u, "
          "vendorToken=%u, hatSize=%zu)",
          deviceId, faceId, aospFaceId, groupId, token, hat.size());
    if (callback != nullptr) {
        auto ret = callback->onAuthenticated(kOppoFaceDeviceId, aospFaceId, userId, hat);
        logCallbackFailure("onAuthenticated", ret);
    }
    return Void();
}

Return<void> OppoFaceCallback::onError(uint64_t deviceId, vface::FaceError error) {
    FaceError aospError = FaceError::VENDOR;
    int32_t vendorCode = 0;
    if (!toAospError(error, &aospError, &vendorCode)) {
        ALOGW("ignoring vendor onError(ERROR_NO_ERROR)");
        return Void();
    }

    sp<FaceSessionState::AospFaceClientCallback> callback;
    int32_t userId = -1;
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        if (mState->operation == FaceOperation::NONE) {
            ALOGW("dropping stale onError(vendorError=%d -> aospError=%d): no operation active",
                  static_cast<int32_t>(error), static_cast<int32_t>(aospError));
            return Void();
        }
        /* All AOSP face errors terminate the current operation. */
        mState->operation = FaceOperation::NONE;
        userId = mState->userId;
        callback = mState->clientCallback;
    }

    ALOGI("onError(deviceId=%" PRIu64 ", vendorError=%d -> aospError=%d, vendorCode=%d, "
          "userId=%d)",
          deviceId, static_cast<int32_t>(error), static_cast<int32_t>(aospError), vendorCode,
          userId);
    if (callback != nullptr) {
        auto ret = callback->onError(kOppoFaceDeviceId, userId, aospError, vendorCode);
        logCallbackFailure("onError", ret);
    }
    return Void();
}

Return<void> OppoFaceCallback::onRemoved(uint64_t deviceId, uint32_t faceId, uint32_t groupId) {
    sp<FaceSessionState::AospFaceClientCallback> callback;
    int32_t userId = -1;
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        if (mState->operation != FaceOperation::REMOVE) {
            ALOGW("dropping stale onRemoved(faceId=%u groupId=%u): no remove operation active",
                  faceId, groupId);
            return Void();
        }
        mState->operation = FaceOperation::NONE;
        userId = mState->userId;
        callback = mState->clientCallback;
    }

    /* The stock vendor always reports faceId 0. AOSP RemovalClient only
     * removes framework metadata for a non-zero id, so report the stable
     * single-template id. */
    hidl_vec<uint32_t> removed;
    removed.resize(1);
    removed[0] = kOppoFaceId;
    ALOGI("onRemoved(deviceId=%" PRIu64 ", vendorFaceId=%u, groupId=%u -> aospFaceId=%u)",
          deviceId, faceId, groupId, kOppoFaceId);
    if (callback != nullptr) {
        auto ret = callback->onRemoved(kOppoFaceDeviceId, removed, userId);
        logCallbackFailure("onRemoved", ret);
    }
    return Void();
}

Return<void> OppoFaceCallback::onEnumerate(uint64_t deviceId, const hidl_vec<uint32_t>& faceIds,
                                           uint32_t groupId) {
    /* Stock face_hidl::get() never invokes onEnumerate, and the patched
     * vendor get() returns the enrolled count directly; OppoFaceHal
     * synthesizes the AOSP onEnumerate callback from that count. Drop this
     * callback so a stray vendor enumeration cannot duplicate or outlive the
     * synthesized one. */
    ALOGW("dropping vendor onEnumerate(deviceId=%" PRIu64 ", count=%zu, groupId=%u); "
          "enumeration is synthesized from patched vendor get()",
          deviceId, faceIds.size(), groupId);
    return Void();
}

Return<void> OppoFaceCallback::onCommandResult(uint64_t deviceId,
                                               const hidl_vec<uint32_t>& result,
                                               const hidl_vec<hidl_string>& data) {
    ALOGI("onCommandResult(deviceId=%" PRIu64 ", result=%zu, data=%zu) dropped",
          deviceId, result.size(), data.size());
    return Void();
}

Return<void> OppoFaceCallback::onFilterFailedAcquired(uint64_t deviceId, uint32_t info) {
    ALOGI("onFilterFailedAcquired(deviceId=%" PRIu64 ", info=%u) dropped", deviceId, info);
    return Void();
}

Return<void> OppoFaceCallback::onFailReasonAcquired(uint64_t deviceId, uint32_t info) {
    ALOGI("onFailReasonAcquired(deviceId=%" PRIu64 ", info=%u) dropped", deviceId, info);
    return Void();
}

Return<void> OppoFaceCallback::unlockRawImageDelivery(uint32_t value) {
    ALOGI("unlockRawImageDelivery(value=%u) dropped", value);
    return Void();
}

Return<void> OppoFaceCallback::onStaticsReport(uint32_t arg1, uint32_t arg2) {
    ALOGI("onStaticsReport(%u, %u) dropped", arg1, arg2);
    return Void();
}

void OppoFaceCallback::synthesizeError(FaceError error, int32_t vendorCode, int32_t userId) {
    sp<FaceSessionState::AospFaceClientCallback> callback = callbackSnapshot();
    if (callback == nullptr) {
        return;
    }
    ALOGI("synthesizing onError(aospError=%d, vendorCode=%d, userId=%d)",
          static_cast<int32_t>(error), vendorCode, userId);
    auto ret = callback->onError(kOppoFaceDeviceId, userId, error, vendorCode);
    logCallbackFailure("synthesized onError", ret);
}

void OppoFaceCallback::synthesizeEnumerate(const hidl_vec<uint32_t>& faceIds, int32_t userId) {
    sp<FaceSessionState::AospFaceClientCallback> callback = callbackSnapshot();
    if (callback == nullptr) {
        ALOGW("cannot synthesize onEnumerate: no AOSP client callback");
        return;
    }
    ALOGI("synthesizing onEnumerate(count=%zu, userId=%d)", faceIds.size(), userId);
    auto ret = callback->onEnumerate(kOppoFaceDeviceId, faceIds, userId);
    logCallbackFailure("synthesized onEnumerate", ret);
}

void OppoFaceCallback::notifyLockoutChanged(uint64_t duration) {
    sp<FaceSessionState::AospFaceClientCallback> callback = callbackSnapshot();
    if (callback == nullptr) {
        return;
    }
    ALOGI("onLockoutChanged(duration=%" PRIu64 ")", duration);
    auto ret = callback->onLockoutChanged(duration);
    logCallbackFailure("onLockoutChanged", ret);
}

}  // namespace implementation
}  // namespace V1_0
}  // namespace face
}  // namespace biometrics
}  // namespace hardware
}  // namespace android
