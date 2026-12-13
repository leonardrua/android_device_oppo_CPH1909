/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Forwarding implementation of the OPPO face boundary.
 *
 * See OppoFaceHal.h for the rationale, the vendor-interface provenance and the
 * per-operation mapping. Every AOSP face@1.0 call is translated onto the stock
 * vendor.oppo.hardware.biometrics.face@1.0 interface reconstructed under
 * interfaces/vendor/hardware/biometrics/face/1.0/, and the vendor callback
 * is relayed back to the AOSP
 * callback through OppoFaceCallback below.
 *
 * The vendor mapping is reverse-engineered and UNVERIFIED. Where there is no
 * faithful vendor equivalent the call intentionally reports
 * OPERATION_NOT_SUPPORTED instead of guessing.
 */

#define LOG_TAG "OppoFaceHal"

#include "OppoFaceHal.h"

#include <inttypes.h>
#include <log/log.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>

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
using ::android::hardware::Void;

namespace {

/* The FQName of the stock vendor service this proxy forwards to. */
constexpr const char* kOppoFaceServiceName =
        "vendor.oppo.hardware.biometrics.face@1.0::IBiometricsFace";

/* The vendor enroll() takes a fixed-size HAT array; AOSP takes a variable
 * vec<uint8_t>. The AOSP face HAL sizes its HAT to fit a gatekeeper HMAC. */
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
 * uint32_t enum. Only the meanings that clearly overlap are mapped. */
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

/* Vendor acquired-info -> AOSP acquired-info. The two enums do not share a
 * numbering; this is an approximate correspondence. Anything not clearly
 * equivalent is reported as VENDOR with the raw vendor value as vendorCode. */
FaceAcquiredInfo toAospAcquired(vface::FaceAcquiredInfo info, int32_t* vendorCode) {
    *vendorCode = 0;
    switch (info) {
        case vface::FaceAcquiredInfo::ACQUIRED_GOOD:
            return FaceAcquiredInfo::GOOD;
        case vface::FaceAcquiredInfo::ACQUIRED_INSUFFICIENT:
            return FaceAcquiredInfo::INSUFFICIENT;
        case vface::FaceAcquiredInfo::ACQUIRED_IMAGER_DIRTY:
            return FaceAcquiredInfo::SENSOR_DIRTY;
        case vface::FaceAcquiredInfo::ACQUIRED_FAR_FACE:
            return FaceAcquiredInfo::TOO_FAR;
        case vface::FaceAcquiredInfo::ACQUIRED_NEAR_FACE:
            return FaceAcquiredInfo::TOO_CLOSE;
        case vface::FaceAcquiredInfo::ACQUIRED_NO_FACE:
            return FaceAcquiredInfo::NOT_DETECTED;
        case vface::FaceAcquiredInfo::ACQUIRED_DARK:
            return FaceAcquiredInfo::TOO_DARK;
        case vface::FaceAcquiredInfo::ACQUIRED_BRIGHT:
            return FaceAcquiredInfo::TOO_BRIGHT;
        case vface::FaceAcquiredInfo::ACQUIRED_SHIFTING:
            return FaceAcquiredInfo::TOO_MUCH_MOTION;
        case vface::FaceAcquiredInfo::ACQUIRED_LEFT:
            return FaceAcquiredInfo::FACE_TOO_LEFT;
        case vface::FaceAcquiredInfo::ACQUIRED_RIGHT:
            return FaceAcquiredInfo::FACE_TOO_RIGHT;
        case vface::FaceAcquiredInfo::ACQUIRED_UP:
            return FaceAcquiredInfo::FACE_TOO_HIGH;
        case vface::FaceAcquiredInfo::ACQUIRED_DOWN:
            return FaceAcquiredInfo::FACE_TOO_LOW;
        default:
            *vendorCode = static_cast<int32_t>(info);
            return FaceAcquiredInfo::VENDOR;
    }
}

/* Vendor error -> AOSP error. Values 1..6 line up by meaning; anything else is
 * reported as VENDOR with the raw vendor value as vendorCode. */
FaceError toAospError(vface::FaceError error, int32_t* vendorCode) {
    *vendorCode = 0;
    switch (error) {
        case vface::FaceError::ERROR_HW_UNAVAILABLE:
            return FaceError::HW_UNAVAILABLE;
        case vface::FaceError::ERROR_UNABLE_TO_PROCESS:
            return FaceError::UNABLE_TO_PROCESS;
        case vface::FaceError::ERROR_TIMEOUT:
            return FaceError::TIMEOUT;
        case vface::FaceError::ERROR_NO_SPACE:
            return FaceError::NO_SPACE;
        case vface::FaceError::ERROR_CANCELED:
            return FaceError::CANCELED;
        case vface::FaceError::ERROR_UNABLE_TO_REMOVE:
            return FaceError::UNABLE_TO_REMOVE;
        default:
            *vendorCode = static_cast<int32_t>(error);
            return FaceError::VENDOR;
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

}  // namespace

/*
 * The AOSP client callback type. It must be spelled out in full because inside
 * OppoFaceCallback the unqualified name IBiometricsFaceClientCallback resolves
 * to the inherited *vendor* interface (a base class's injected-class-name),
 * which would silently wire the adapter to the wrong (vendor) interface. The
 * Realme RMX1801 fingerprint proxy fully qualifies for the same reason.
 */
using AospFaceClientCallback =
        ::android::hardware::biometrics::face::V1_0::IBiometricsFaceClientCallback;

/*
 * Relay for the stock vendor IBiometricsFaceClientCallback. The vendor service
 * calls these on its own binder thread; each is translated to the matching
 * AOSP callback registered by setNotify().
 *
 * UNVERIFIED: the vendor callback interface is a reconstruction, so both the
 * argument semantics (e.g. whether the vendor "groupId" is the AOSP userId,
 * and whether the vendor "hat" is the AOSP token) and the oneway-ness are
 * best-effort. Methods with no AOSP counterpart are logged and dropped.
 */
class OppoFaceCallback : public vface::IBiometricsFaceClientCallback {
  public:
    OppoFaceCallback(const sp<AospFaceClientCallback>& clientCallback, int32_t userId)
        : mClientCallback(clientCallback), mUserId(userId) {}

    void setUserId(int32_t userId) { mUserId = userId; }

    Return<void> onEnrollResult(uint64_t deviceId, uint32_t faceId, uint32_t groupId,
                                uint32_t remaining) override {
        ALOGI("onEnrollResult deviceId=%" PRIu64 " faceId=%u groupId=%u remaining=%u", deviceId,
              faceId, groupId, remaining);
        if (mClientCallback != nullptr) {
            auto ret = mClientCallback->onEnrollResult(deviceId, faceId,
                                                       static_cast<int32_t>(groupId), remaining);
            if (!ret.isOk()) {
                ALOGW("forward onEnrollResult failed: %s", ret.description().c_str());
            }
        }
        return Void();
    }

    Return<void> onAcquired(uint64_t deviceId, vface::FaceAcquiredInfo acquiredInfo) override {
        int32_t vendorCode = 0;
        FaceAcquiredInfo aospInfo = toAospAcquired(acquiredInfo, &vendorCode);
        ALOGI("onAcquired deviceId=%" PRIu64 " acquiredInfo=%d", deviceId,
              static_cast<int32_t>(acquiredInfo));
        if (mClientCallback != nullptr) {
            auto ret = mClientCallback->onAcquired(deviceId, mUserId, aospInfo, vendorCode);
            if (!ret.isOk()) {
                ALOGW("forward onAcquired failed: %s", ret.description().c_str());
            }
        }
        return Void();
    }

    Return<void> onAuthenticated(uint64_t deviceId, uint32_t faceId, uint32_t groupId,
                                 uint32_t token, const hidl_vec<uint8_t>& hat) override {
        (void)token;
        ALOGI("onAuthenticated deviceId=%" PRIu64 " faceId=%u groupId=%u", deviceId, faceId,
              groupId);
        if (mClientCallback != nullptr) {
            /* The AOSP callback carries the HAT as the token; the vendor passes
             * it in the trailing vec<uint8_t>. */
            auto ret = mClientCallback->onAuthenticated(deviceId, faceId,
                                                        static_cast<int32_t>(groupId), hat);
            if (!ret.isOk()) {
                ALOGW("forward onAuthenticated failed: %s", ret.description().c_str());
            }
        }
        return Void();
    }

    Return<void> onError(uint64_t deviceId, vface::FaceError error) override {
        int32_t vendorCode = 0;
        FaceError aospError = toAospError(error, &vendorCode);
        ALOGI("onError deviceId=%" PRIu64 " error=%d", deviceId, static_cast<int32_t>(error));
        if (mClientCallback != nullptr) {
            auto ret = mClientCallback->onError(deviceId, mUserId, aospError, vendorCode);
            if (!ret.isOk()) {
                ALOGW("forward onError failed: %s", ret.description().c_str());
            }
        }
        return Void();
    }

    Return<void> onRemoved(uint64_t deviceId, uint32_t faceId, uint32_t groupId) override {
        ALOGI("onRemoved deviceId=%" PRIu64 " faceId=%u groupId=%u", deviceId, faceId, groupId);
        if (mClientCallback != nullptr) {
            auto ret = mClientCallback->onRemoved(deviceId, hidl_vec<uint32_t>{faceId},
                                                  static_cast<int32_t>(groupId));
            if (!ret.isOk()) {
                ALOGW("forward onRemoved failed: %s", ret.description().c_str());
            }
        }
        return Void();
    }

    Return<void> onEnumerate(uint64_t deviceId, const hidl_vec<uint32_t>& faceIds,
                             uint32_t groupId) override {
        ALOGI("onEnumerate deviceId=%" PRIu64 " count=%zu groupId=%u", deviceId, faceIds.size(),
              groupId);
        mEnumerateSeen.store(true);
        if (mClientCallback != nullptr) {
            auto ret = mClientCallback->onEnumerate(deviceId, faceIds,
                                                    static_cast<int32_t>(groupId));
            if (!ret.isOk()) {
                ALOGW("forward onEnumerate failed: %s", ret.description().c_str());
            }
        }
        return Void();
    }

    /* --- Synthesis/tracking helpers for callbacks the vendor may never
     * send (dead backend on cancel; enumerate mapping unverified). --- */

    /* Delivers an AOSP onError the vendor failed to send. */
    void synthesizeError(uint64_t deviceId, FaceError error) {
        if (mClientCallback == nullptr) {
            return;
        }
        ALOGW("synthesizing onError(%d) for the dead vendor backend",
              static_cast<int32_t>(error));
        auto ret = mClientCallback->onError(deviceId, mUserId, error, 0 /* vendorCode */);
        if (!ret.isOk()) {
            ALOGW("synthesized onError failed: %s", ret.description().c_str());
        }
    }

    /* Starts a new enumerate generation; returns its id. */
    int32_t noteEnumerateCall() {
        mEnumerateSeen.store(false);
        return mEnumerateGeneration.fetch_add(1) + 1;
    }

    /* True if generation `generation` is still current and the vendor has
     * not yet delivered its onEnumerate for it. */
    bool enumeratePending(int32_t generation) const {
        return generation == mEnumerateGeneration.load() && !mEnumerateSeen.load();
    }

    /* Delivers an empty-gallery onEnumerate the vendor failed to send. */
    void synthesizeEmptyEnumerate(uint64_t deviceId, uint32_t groupId) {
        if (mClientCallback == nullptr) {
            return;
        }
        ALOGW("synthesizing empty onEnumerate (vendor sent none)");
        auto ret = mClientCallback->onEnumerate(deviceId, hidl_vec<uint32_t>{},
                                                static_cast<int32_t>(groupId));
        if (!ret.isOk()) {
            ALOGW("synthesized onEnumerate failed: %s", ret.description().c_str());
        }
    }

    /* Vendor-only callbacks with no AOSP face@1.0 counterpart: log and drop. */
    Return<void> onCommandResult(uint64_t deviceId, const hidl_vec<uint32_t>& result,
                                 const hidl_vec<hidl_string>& data) override {
        ALOGI("onCommandResult deviceId=%" PRIu64 " result=%zu data=%zu (dropped)", deviceId,
              result.size(), data.size());
        return Void();
    }

    Return<void> onFilterFailedAcquired(uint64_t deviceId, uint32_t info) override {
        ALOGI("onFilterFailedAcquired deviceId=%" PRIu64 " info=%u (dropped)", deviceId, info);
        return Void();
    }

    Return<void> onFailReasonAcquired(uint64_t deviceId, uint32_t info) override {
        ALOGI("onFailReasonAcquired deviceId=%" PRIu64 " info=%u (dropped)", deviceId, info);
        return Void();
    }

    Return<void> unlockRawImageDelivery(uint32_t value) override {
        ALOGI("unlockRawImageDelivery value=%u (dropped)", value);
        return Void();
    }

    Return<void> onStaticsReport(uint32_t arg1, uint32_t arg2) override {
        ALOGI("onStaticsReport %u %u (dropped)", arg1, arg2);
        return Void();
    }

  private:
    sp<AospFaceClientCallback> mClientCallback;
    int32_t mUserId;
    std::atomic<int32_t> mEnumerateGeneration{0};
    std::atomic<bool> mEnumerateSeen{false};
};

OppoFaceHal::OppoFaceHal() : mUserId(-1) {}

OppoFaceHal::~OppoFaceHal() = default;

sp<vface::IBiometricsFace> OppoFaceHal::ensureBackend() {
    std::lock_guard<std::mutex> lock(mBackendMutex);
    if (mBackend == nullptr) {
        /* tryGetService (not getService): a single non-blocking attempt.
         * The stock vendor face service is binderized per the VINTF
         * manifest (<transport>hwbinder</transport>) and has no -impl
         * stub, so getStub=false; the blocking getService() variant
         * retries forever here, which wedged this process in the Face
         * constructor (before registerAsService) on 2026-12-12 after
         * the backend died -- it then never registered at all. */
        mBackend = vface::IBiometricsFace::tryGetService("default", false);
        if (mBackend == nullptr) {
            ALOGW("OPPO vendor face service (%s) is not available; will "
                  "retry on the next operation",
                  kOppoFaceServiceName);
        } else {
            ALOGI("connected to %s", kOppoFaceServiceName);
        }
    }
    return mBackend;
}

void OppoFaceHal::dropBackend(const sp<vface::IBiometricsFace>& backend) {
    std::lock_guard<std::mutex> lock(mBackendMutex);
    if (mBackend == backend) {
        mBackend = nullptr;
    }
}

bool OppoFaceHal::initialize() {
    /* One non-blocking attempt; ensureBackend() retries lazily per
     * operation. Registration of the AOSP interface must never wait on
     * the backend. */
    return ensureBackend() != nullptr;
}

OptionalUint64 OppoFaceHal::setNotify(const sp<IBiometricsFaceClientCallback>& callback) {
    auto backend = ensureBackend();
    if (backend == nullptr) {
        ALOGW("setNotify: no vendor backend");
        return optU64(Status::OPERATION_NOT_SUPPORTED, 0);
    }
    mCallback = new OppoFaceCallback(callback, mUserId);
    Return<uint64_t> ret = backend->setNotify(mCallback, false);
    if (!transportOk(ret, "setNotify")) {
        dropBackend(backend);
        mCallback = nullptr;
        return optU64(Status::INTERNAL_ERROR, 0);
    }
    uint64_t deviceId = ret.withDefault(0);
    mDeviceId = deviceId;
    ALOGI("setNotify: vendor deviceId=%" PRIu64, deviceId);
    return optU64(Status::OK, deviceId);
}

Status OppoFaceHal::setActiveUser(int32_t userId, const hidl_string& storePath) {
    mUserId = userId;
    if (mCallback != nullptr) {
        mCallback->setUserId(userId);
    }
    auto backend = ensureBackend();
    if (backend == nullptr) {
        ALOGW("setActiveUser: no vendor backend");
        return Status::OPERATION_NOT_SUPPORTED;
    }
    Return<vface::RequestStatus> ret =
            backend->setActiveGroup(static_cast<uint32_t>(userId), storePath);
    if (!transportOk(ret, "setActiveUser")) {
        dropBackend(backend);
        return Status::INTERNAL_ERROR;
    }
    return toAospStatus(ret.withDefault(vface::RequestStatus::SYS_UNKNOWN));
}

OptionalUint64 OppoFaceHal::preEnroll() {
    auto backend = ensureBackend();
    if (backend == nullptr) {
        ALOGW("preEnroll: no vendor backend");
        return optU64(Status::OPERATION_NOT_SUPPORTED, 0);
    }
    Return<uint64_t> ret = backend->preEnroll();
    if (!transportOk(ret, "preEnroll")) {
        dropBackend(backend);
        return optU64(Status::INTERNAL_ERROR, 0);
    }
    return optU64(Status::OK, ret.withDefault(0));
}

Status OppoFaceHal::enroll(const hidl_vec<uint8_t>& hat, uint32_t timeoutSec,
                           const hidl_vec<Feature>& disabledFeatures) {
    /* The vendor enroll() has no disabledFeatures parameter; AOSP features are
     * not forwarded here (see setFeature()). */
    (void)disabledFeatures;
    auto backend = ensureBackend();
    if (backend == nullptr) {
        ALOGW("enroll: no vendor backend");
        return Status::OPERATION_NOT_SUPPORTED;
    }
    hidl_array<uint8_t, kHatSize> vendorHat;
    std::memset(vendorHat.data(), 0, vendorHat.size());
    size_t copy = std::min(hat.size(), vendorHat.size());
    if (copy > 0) {
        std::memcpy(vendorHat.data(), hat.data(), copy);
    }
    if (hat.size() != vendorHat.size()) {
        ALOGW("enroll: HAT size %zu does not match vendor HAT size %zu", hat.size(),
              vendorHat.size());
    }
    Return<vface::RequestStatus> ret =
            backend->enroll(vendorHat, static_cast<uint32_t>(mUserId), timeoutSec);
    if (!transportOk(ret, "enroll")) {
        dropBackend(backend);
        return Status::INTERNAL_ERROR;
    }
    return toAospStatus(ret.withDefault(vface::RequestStatus::SYS_UNKNOWN));
}

Status OppoFaceHal::postEnroll() {
    auto backend = ensureBackend();
    if (backend == nullptr) {
        ALOGW("postEnroll: no vendor backend");
        return Status::OPERATION_NOT_SUPPORTED;
    }
    Return<vface::RequestStatus> ret = backend->postEnroll();
    if (!transportOk(ret, "postEnroll")) {
        dropBackend(backend);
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
    auto backend = ensureBackend();
    if (backend == nullptr) {
        ALOGW("getAuthenticatorId: no vendor backend");
        return optU64(Status::OPERATION_NOT_SUPPORTED, 0);
    }
    Return<uint64_t> ret = backend->getAuthenticatorId();
    if (!transportOk(ret, "getAuthenticatorId")) {
        dropBackend(backend);
        return optU64(Status::INTERNAL_ERROR, 0);
    }
    return optU64(Status::OK, ret.withDefault(0));
}

Status OppoFaceHal::cancel() {
    /* AOSP cancel() covers enroll/authenticate/remove/enumerate; the vendor
     * splits this into cancelEnrollment()/cancelAuthentication(). Issue both
     * (best-effort, unverified).
     *
     * Every Return<> MUST be checked: discarding it with (void) aborts
     * this process in return_status's destructor when the backend is
     * dead (observed on device 2026-12-12: DEAD_OBJECT here -> SIGABRT,
     * HAL death, and the framework client finished with error 1). */
    auto backend = ensureBackend();
    bool transportFailed = false;
    if (backend == nullptr) {
        ALOGW("cancel: no vendor backend");
        transportFailed = true;
    } else {
        Return<vface::RequestStatus> authRet = backend->cancelAuthentication();
        if (!transportOk(authRet, "cancelAuthentication")) {
            transportFailed = true;
        }
        Return<vface::RequestStatus> enrollRet = backend->cancelEnrollment();
        if (!transportOk(enrollRet, "cancelEnrollment")) {
            transportFailed = true;
        }
        if (transportFailed) {
            dropBackend(backend);
        }
    }
    if (transportFailed) {
        /* The framework client finishes only when the HAL delivers
         * onError(CANCELED) after cancel(); a dead backend never will,
         * which would wedge the client (e.g. template cleanup) forever.
         * Synthesize it, then report the cancel as accepted. */
        if (mCallback != nullptr) {
            mCallback->synthesizeError(mDeviceId, FaceError::CANCELED);
        }
        return Status::OK;
    }
    return Status::OK;
}

namespace {

struct EnumerateWatchdogContext {
    sp<OppoFaceCallback> callback;
    int32_t generation;
    uint64_t deviceId;
    uint32_t groupId;
};

/* If the vendor never delivers onEnumerate for this generation (the
 * get() -> onEnumerate mapping is unverified, and a missing terminal
 * callback wedges the framework's cleanup enumerate client -- the face
 * analogue of the Egis fingerprint enumerate bug), synthesize an
 * empty-gallery callback so the client can finish. */
void* enumerateWatchdog(void* arg) {
    auto* ctx = static_cast<EnumerateWatchdogContext*>(arg);
    usleep(500 * 1000);
    if (ctx->callback->enumeratePending(ctx->generation)) {
        ALOGW("vendor sent no onEnumerate within 500 ms; synthesizing empty enumerate");
        ctx->callback->synthesizeEmptyEnumerate(ctx->deviceId, ctx->groupId);
    }
    delete ctx;
    return nullptr;
}

}  // namespace

Status OppoFaceHal::enumerate() {
    auto backend = ensureBackend();
    if (backend == nullptr) {
        ALOGW("enumerate: no vendor backend");
        return Status::OPERATION_NOT_SUPPORTED;
    }
    /* The vendor has no explicit enumerate(); get(gid) is presumed to trigger
     * the onEnumerate() callback. On device the callback either never
     * arrives or arrives synchronously from inside get() (twoway callback
     * into this process), which wedges the framework's cleanup enumerate
     * client ("Internal cleanup in progress" at every enroll attempt).
     * Arm the watchdog BEFORE calling get(): arming it afterwards meant a
     * get() that blocks on the callback (single-threaded pool deadlock)
     * never even started the watchdog. */
    int32_t generation = 0;
    bool watchdogArmed = false;
    if (mCallback != nullptr) {
        generation = mCallback->noteEnumerateCall();
        auto* ctx = new EnumerateWatchdogContext{mCallback, generation, mDeviceId,
                                                 static_cast<uint32_t>(mUserId)};
        pthread_t thread;
        if (pthread_create(&thread, nullptr, enumerateWatchdog, ctx) == 0) {
            pthread_detach(thread);
            watchdogArmed = true;
        } else {
            ALOGW("enumerate: could not start watchdog thread (%s)", strerror(errno));
            delete ctx;
        }
    }
    Return<vface::RequestStatus> ret = backend->get(static_cast<uint32_t>(mUserId));
    if (!transportOk(ret, "enumerate")) {
        dropBackend(backend);
        return Status::INTERNAL_ERROR;
    }
    Status status = toAospStatus(ret.withDefault(vface::RequestStatus::SYS_UNKNOWN));
    if (status == Status::OK && mCallback != nullptr && !watchdogArmed &&
        mCallback->enumeratePending(generation)) {
        mCallback->synthesizeEmptyEnumerate(mDeviceId, static_cast<uint32_t>(mUserId));
    }
    return status;
}

Status OppoFaceHal::remove(uint32_t faceId) {
    auto backend = ensureBackend();
    if (backend == nullptr) {
        ALOGW("remove: no vendor backend");
        return Status::OPERATION_NOT_SUPPORTED;
    }
    /* AOSP remove(faceId) uses 0 to mean "all faces"; the vendor remove() takes
     * (gid, fid) with the same convention, so it passes through. */
    Return<vface::RequestStatus> ret =
            backend->remove(static_cast<uint32_t>(mUserId), faceId);
    if (!transportOk(ret, "remove")) {
        dropBackend(backend);
        return Status::INTERNAL_ERROR;
    }
    return toAospStatus(ret.withDefault(vface::RequestStatus::SYS_UNKNOWN));
}

Status OppoFaceHal::authenticate(uint64_t operationId) {
    auto backend = ensureBackend();
    if (backend == nullptr) {
        ALOGW("authenticate: no vendor backend");
        return Status::OPERATION_NOT_SUPPORTED;
    }
    /* Vendor authenticate(operationId, gid, arg3) has an extra trailing
     * argument of unknown meaning; pass 0. Unverified. */
    Return<vface::RequestStatus> ret =
            backend->authenticate(operationId, static_cast<uint32_t>(mUserId), 0);
    if (!transportOk(ret, "authenticate")) {
        dropBackend(backend);
        return Status::INTERNAL_ERROR;
    }
    return toAospStatus(ret.withDefault(vface::RequestStatus::SYS_UNKNOWN));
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

}  // namespace implementation
}  // namespace V1_0
}  // namespace face
}  // namespace biometrics
}  // namespace hardware
}  // namespace android
