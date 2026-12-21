/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Legacy HAL shim for the OPPO CPH1909 (A5s, MT6765) fingerprint sensors.
 *
 * Android 10's android.hardware.biometrics.fingerprint@2.1-service opens the
 * legacy fingerprint HAL with hw_get_module(FINGERPRINT_HARDWARE_MODULE_ID),
 * which probes fingerprint.<ro.hardware>.so -- fingerprint.mt6765.so here.
 *
 * The stock vendor image ships per-sensor vendor HALs whose hw_module_t ids
 * are "fingerprint.silead" / "fingerprint.egis", not "fingerprint". Since
 * libhardware rejects an HMI whose id differs from the requested class id, a
 * plain symlink cannot work. This shim exports the "fingerprint" HMI, loads
 * the vendor modules directly via dlopen(), and forwards open() to the first
 * usable API 2.1 module. The stock order is preserved: Silead first, then Egis.
 * The winning vendor is recorded in persist.sys.fp.vendor.
 *
 * Vendor callback workarounds
 * ---------------------------
 * Android's legacy fingerprint HAL contract requires:
 *   - enumerate() to eventually send FINGERPRINT_TEMPLATE_ENUMERATING with
 *     remaining_templates == 0 (fid 0 for an empty gallery);
 *   - cancel() to produce FINGERPRINT_ERROR_CANCELED for any running
 *     enrollment/authentication;
 *   - no further enroll/authenticate/acquired notices for an operation after
 *     a terminal error.
 *
 * The Egis userspace HAL omits both terminal callbacks (it returns no
 * enumerate message for an empty gallery and stops cancel() without an error
 * notify). Silead honors both, but can emit a late terminal enroll notice
 * from enroll_end after its own ERROR_CANCELED when cancel lands at the
 * completion boundary. The wrappers below intercept callbacks for either
 * backend:
 *
 *   - FINGERPRINT_TEMPLATE_ENUMERATING: if enumerate() returned success and
 *     no terminal callback arrives within 500 ms, synthesize fid=0,
 *     remaining=0. Any further enumerated notices for that operation are
 *     then swallowed: BiometricServiceBase removes the current client on
 *     remaining==0, so a late real terminator would kill an active
 *     enroll/authenticate. (The synthesized empty result is also why
 *     framework template cleanup is disabled for this device via
 *     config_cleanupUnusedFingerprints=false: Egis enumerate delivery can
 *     exceed the grace period after a cold boot, and cleanup would delete
 *     the whole framework template list on the synthesized fid=0.)
 *   - FINGERPRINT_ERROR/CANCELED: if cancel() returned success while an
 *     operation is active and no error notify arrives within 250 ms,
 *     synthesize FINGERPRINT_ERROR_CANCELED.
 *   - After a terminal error, suppress stray enroll/authenticate/acquired
 *     notices until the next enroll/authenticate/enumerate begins. A late
 *     duplicate ERROR_CANCELED after a synthesized one is also dropped.
 *
 * All shared state is protected by a single mutex. Watchdog threads only
 * claim the right to synthesize while holding that mutex, then invoke the
 * service callback outside it. A well-behaved vendor simply wins the race
 * and the watchdog becomes a no-op.
 */

#define LOG_TAG "FingerprintShim"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <hardware/fingerprint.h>
#include <hardware/hardware.h>
#include <log/log.h>

/* Property the stock OPPO service uses to record the detected vendor. */
#define FP_VENDOR_PROP "persist.sys.fp.vendor"

/* Grace periods before synthesizing missing vendor callbacks. */
#define ENUMERATE_SYNTH_DELAY_US (500 * 1000)
#define CANCEL_SYNTH_DELAY_US    (250 * 1000)

struct fp_vendor {
    /* Value written to persist.sys.fp.vendor. */
    const char *name;
    /* hw module base name: <module>.<variant>.so in /vendor/lib[64]/hw. */
    const char *module;
    /* Model string, log-only (matches the stock service's table). */
    const char *model;
};

static const struct fp_vendor kFpVendors[] = {
    { "silead", "fingerprint.silead", "silead_sil-5180" },
    { "egis",   "fingerprint.egis",   "egis-et520" },
};

#define FP_VENDOR_COUNT (sizeof(kFpVendors) / sizeof(kFpVendors[0]))

/*
 * The legacy HAL exposes one fingerprint device per process (the notify
 * callback carries no device context), so the wrappers share one
 * mutex-protected state object initialized when a vendor device is opened.
 */
struct fp_shim_state {
    bool active;
    fingerprint_device_t *vendor_dev;
    void *vendor_handle;

    int (*vendor_close)(hw_device_t *);
    int (*vendor_set_notify)(fingerprint_device_t *, fingerprint_notify_t);
    int (*vendor_enroll)(fingerprint_device_t *, const hw_auth_token_t *,
                         uint32_t, uint32_t);
    int (*vendor_authenticate)(fingerprint_device_t *, uint64_t, uint32_t);
    int (*vendor_cancel)(fingerprint_device_t *);
    int (*vendor_enumerate)(fingerprint_device_t *);

    fingerprint_notify_t service_notify;

    uint32_t op_generation;
    bool op_in_progress;
    bool op_error_seen;
    bool op_suppress;
    bool cancel_watch_armed;
    bool cancel_synth_fired;

    uint32_t enum_generation;
    bool enum_terminal_seen;
    bool enum_watch_armed;
    bool enum_synth_fired;
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct fp_shim_state g_state;

static void shim_notify(const fingerprint_msg_t *msg);
static int shim_set_notify(fingerprint_device_t *dev,
                           fingerprint_notify_t notify);
static int shim_enroll(fingerprint_device_t *dev,
                       const hw_auth_token_t *hat, uint32_t gid,
                       uint32_t timeout_sec);
static int shim_authenticate(fingerprint_device_t *dev,
                             uint64_t operation_id, uint32_t gid);
static int shim_cancel(fingerprint_device_t *dev);
static int shim_enumerate(fingerprint_device_t *dev);
static int shim_close(hw_device_t *hwdev);

/* Capture a notify callback assigned directly to dev->notify, if any. */
static void capture_service_notify_locked(void) {
    if (g_state.vendor_dev == NULL) {
        return;
    }

    fingerprint_notify_t direct = g_state.vendor_dev->notify;
    if (g_state.service_notify == NULL && direct != NULL &&
        direct != shim_notify) {
        g_state.service_notify = direct;
        g_state.vendor_dev->notify = shim_notify;
    }
}

static void shim_notify(const fingerprint_msg_t *msg) {
    if (msg == NULL) {
        ALOGW("Vendor HAL delivered a null fingerprint message");
        return;
    }

    fingerprint_notify_t notify = NULL;
    bool forward = true;

    pthread_mutex_lock(&g_lock);

    switch (msg->type) {
        case FINGERPRINT_ERROR:
            /* Drop a late vendor duplicate of an error we synthesized. */
            if (g_state.cancel_synth_fired &&
                msg->data.error == FINGERPRINT_ERROR_CANCELED) {
                forward = false;
                break;
            }
            if (msg->data.error != FINGERPRINT_ERROR_CANCELED) {
                g_state.cancel_synth_fired = false;
            }
            g_state.op_error_seen = true;
            g_state.op_in_progress = false;
            g_state.op_suppress = true;
            g_state.cancel_watch_armed = false;
            ++g_state.op_generation;
            break;

        case FINGERPRINT_TEMPLATE_ENROLLING:
            /* Stray notice from an operation that already ended in error. */
            if (g_state.op_suppress) {
                forward = false;
                break;
            }
            if (msg->data.enroll.samples_remaining == 0) {
                g_state.op_in_progress = false;
                g_state.cancel_watch_armed = false;
                ++g_state.op_generation;
            }
            break;

        case FINGERPRINT_AUTHENTICATED:
            if (g_state.op_suppress) {
                forward = false;
                break;
            }
            /* fid == 0 is "not recognized"; the operation continues. */
            if (msg->data.authenticated.finger.fid != 0) {
                g_state.op_in_progress = false;
                g_state.cancel_watch_armed = false;
                ++g_state.op_generation;
            }
            break;

        case FINGERPRINT_ACQUIRED:
            if (g_state.op_suppress) {
                forward = false;
            }
            break;

        case FINGERPRINT_TEMPLATE_ENUMERATING:
            if (g_state.enum_synth_fired) {
                /* Late callback for an enumerate we already terminated with
                 * a synthesized fid=0/remaining=0 (the Egis HAL delivers its
                 * real callbacks from its own thread, potentially long after
                 * enumerate() returned). Forwarding it is destructive:
                 * BiometricServiceBase.handleEnumerate() removes the CURRENT
                 * client on remaining==0, so a stray late terminator kills an
                 * active enroll/authenticate and the sensor appears dead.
                 * Swallow every further enumerated notice until the next
                 * enumerate() begins a new generation. */
                forward = false;
            } else if (msg->data.enumerated.remaining_templates == 0) {
                g_state.enum_terminal_seen = true;
                g_state.enum_watch_armed = false;
            }
            break;

        default:
            break;
    }

    notify = g_state.service_notify;
    pthread_mutex_unlock(&g_lock);

    if (forward && notify != NULL) {
        notify(msg);
    }
}

static void begin_operation_locked(void) {
    capture_service_notify_locked();
    ++g_state.op_generation;
    g_state.op_in_progress = true;
    g_state.op_error_seen = false;
    g_state.op_suppress = false;
    g_state.cancel_watch_armed = false;
    g_state.cancel_synth_fired = false;
}

static void abort_operation_locked(uint32_t generation) {
    if (g_state.op_generation == generation) {
        g_state.op_in_progress = false;
        g_state.cancel_watch_armed = false;
    }
}

static int shim_set_notify(fingerprint_device_t *dev,
                           fingerprint_notify_t notify) {
    (void)dev;

    fingerprint_device_t *vendor_dev;
    int (*vendor_set_notify)(fingerprint_device_t *, fingerprint_notify_t);
    fingerprint_notify_t previous;
    bool fallback;

    pthread_mutex_lock(&g_lock);
    capture_service_notify_locked();
    previous = g_state.service_notify;
    g_state.service_notify = notify;
    vendor_dev = g_state.vendor_dev;
    vendor_set_notify = g_state.vendor_set_notify;
    fallback = (vendor_set_notify == NULL);
    if (fallback && vendor_dev != NULL) {
        vendor_dev->notify = shim_notify;
    }
    pthread_mutex_unlock(&g_lock);

    if (fallback) {
        return vendor_dev != NULL ? 0 : -ENODEV;
    }
    if (vendor_dev == NULL) {
        return -ENODEV;
    }

    int ret = vendor_set_notify(vendor_dev, shim_notify);
    if (ret != 0) {
        pthread_mutex_lock(&g_lock);
        if (g_state.service_notify == notify) {
            g_state.service_notify = previous;
        }
        pthread_mutex_unlock(&g_lock);
    }
    return ret;
}

static void maybe_synthesize_enumerated(uint32_t generation) {
    fingerprint_msg_t msg;
    fingerprint_notify_t notify = NULL;
    bool synthesize = false;

    memset(&msg, 0, sizeof(msg));
    msg.type = FINGERPRINT_TEMPLATE_ENUMERATING;
    msg.data.enumerated.finger.gid = 0;
    msg.data.enumerated.finger.fid = 0;
    msg.data.enumerated.remaining_templates = 0;

    pthread_mutex_lock(&g_lock);
    if (generation == g_state.enum_generation &&
        !g_state.enum_terminal_seen && g_state.service_notify != NULL) {
        g_state.enum_terminal_seen = true;
        g_state.enum_synth_fired = true;
        g_state.enum_watch_armed = false;
        notify = g_state.service_notify;
        synthesize = true;
    }
    pthread_mutex_unlock(&g_lock);

    if (synthesize) {
        ALOGW("Vendor HAL sent no terminal enumerated callback; "
              "synthesizing one");
        notify(&msg);
    }
}

static void *enum_watchdog(void *arg) {
    uint32_t generation = (uint32_t)(uintptr_t)arg;

    /* Grace period for vendors that deliver enumerate callbacks from their
     * own thread after enumerate() returns. */
    usleep(ENUMERATE_SYNTH_DELAY_US);
    maybe_synthesize_enumerated(generation);
    return NULL;
}

static int shim_enumerate(fingerprint_device_t *dev) {
    (void)dev;

    fingerprint_device_t *vendor_dev;
    int (*vendor_enumerate)(fingerprint_device_t *);
    uint32_t generation;

    pthread_mutex_lock(&g_lock);
    capture_service_notify_locked();
    /* A new operation: stop suppressing notices from an error-terminated
     * enroll/authenticate operation. */
    g_state.op_suppress = false;
    g_state.enum_terminal_seen = false;
    g_state.enum_synth_fired = false;
    g_state.enum_watch_armed = false;
    generation = ++g_state.enum_generation;
    vendor_dev = g_state.vendor_dev;
    vendor_enumerate = g_state.vendor_enumerate;
    pthread_mutex_unlock(&g_lock);

    if (vendor_dev == NULL || vendor_enumerate == NULL) {
        return -ENOSYS;
    }

    int ret = vendor_enumerate(vendor_dev);
    if (ret != 0) {
        return ret;
    }

    bool arm = false;
    pthread_mutex_lock(&g_lock);
    if (generation == g_state.enum_generation &&
        !g_state.enum_terminal_seen && g_state.service_notify != NULL &&
        !g_state.enum_watch_armed) {
        g_state.enum_watch_armed = true;
        arm = true;
    }
    pthread_mutex_unlock(&g_lock);

    if (arm) {
        pthread_t thread;
        if (pthread_create(&thread, NULL, enum_watchdog,
                           (void *)(uintptr_t)generation) == 0) {
            pthread_detach(thread);
        } else {
            maybe_synthesize_enumerated(generation);
        }
    }
    return 0;
}

static void maybe_synthesize_canceled_error(uint32_t generation) {
    fingerprint_msg_t msg;
    fingerprint_notify_t notify = NULL;
    bool synthesize = false;

    memset(&msg, 0, sizeof(msg));
    msg.type = FINGERPRINT_ERROR;
    msg.data.error = FINGERPRINT_ERROR_CANCELED;

    pthread_mutex_lock(&g_lock);
    if (generation == g_state.op_generation &&
        g_state.op_in_progress && !g_state.op_error_seen &&
        !g_state.cancel_synth_fired && g_state.service_notify != NULL) {
        g_state.op_error_seen = true;
        g_state.op_in_progress = false;
        g_state.op_suppress = true;
        g_state.cancel_watch_armed = false;
        g_state.cancel_synth_fired = true;
        ++g_state.op_generation;
        notify = g_state.service_notify;
        synthesize = true;
    }
    pthread_mutex_unlock(&g_lock);

    if (synthesize) {
        ALOGW("Vendor HAL sent no FINGERPRINT_ERROR_CANCELED after cancel(); "
              "synthesizing one");
        notify(&msg);
    }
}

static void *cancel_watchdog(void *arg) {
    uint32_t generation = (uint32_t)(uintptr_t)arg;

    /* Grace period for a vendor that reports cancellation from its own
     * thread after cancel() returns. */
    usleep(CANCEL_SYNTH_DELAY_US);
    maybe_synthesize_canceled_error(generation);
    return NULL;
}

static int shim_enroll(fingerprint_device_t *dev,
                       const hw_auth_token_t *hat, uint32_t gid,
                       uint32_t timeout_sec) {
    (void)dev;

    fingerprint_device_t *vendor_dev;
    int (*vendor_enroll)(fingerprint_device_t *, const hw_auth_token_t *,
                        uint32_t, uint32_t);
    uint32_t generation;

    pthread_mutex_lock(&g_lock);
    vendor_dev = g_state.vendor_dev;
    vendor_enroll = g_state.vendor_enroll;
    if (vendor_dev == NULL || vendor_enroll == NULL) {
        pthread_mutex_unlock(&g_lock);
        return -ENOSYS;
    }
    begin_operation_locked();
    generation = g_state.op_generation;
    pthread_mutex_unlock(&g_lock);

    int ret = vendor_enroll(vendor_dev, hat, gid, timeout_sec);
    if (ret != 0) {
        pthread_mutex_lock(&g_lock);
        abort_operation_locked(generation);
        pthread_mutex_unlock(&g_lock);
    }
    return ret;
}

static int shim_authenticate(fingerprint_device_t *dev,
                             uint64_t operation_id, uint32_t gid) {
    (void)dev;

    fingerprint_device_t *vendor_dev;
    int (*vendor_authenticate)(fingerprint_device_t *, uint64_t, uint32_t);
    uint32_t generation;

    pthread_mutex_lock(&g_lock);
    vendor_dev = g_state.vendor_dev;
    vendor_authenticate = g_state.vendor_authenticate;
    if (vendor_dev == NULL || vendor_authenticate == NULL) {
        pthread_mutex_unlock(&g_lock);
        return -ENOSYS;
    }
    begin_operation_locked();
    generation = g_state.op_generation;
    pthread_mutex_unlock(&g_lock);

    int ret = vendor_authenticate(vendor_dev, operation_id, gid);
    if (ret != 0) {
        pthread_mutex_lock(&g_lock);
        abort_operation_locked(generation);
        pthread_mutex_unlock(&g_lock);
    }
    return ret;
}

static int shim_cancel(fingerprint_device_t *dev) {
    (void)dev;

    fingerprint_device_t *vendor_dev;
    int (*vendor_cancel)(fingerprint_device_t *);
    uint32_t generation;

    pthread_mutex_lock(&g_lock);
    capture_service_notify_locked();
    vendor_dev = g_state.vendor_dev;
    vendor_cancel = g_state.vendor_cancel;
    generation = g_state.op_generation;
    pthread_mutex_unlock(&g_lock);

    if (vendor_dev == NULL || vendor_cancel == NULL) {
        return -ENOSYS;
    }

    int ret = vendor_cancel(vendor_dev);
    if (ret != 0) {
        return ret;
    }

    bool arm = false;
    pthread_mutex_lock(&g_lock);
    if (generation == g_state.op_generation && g_state.op_in_progress &&
        !g_state.op_error_seen && !g_state.cancel_synth_fired &&
        g_state.service_notify != NULL && !g_state.cancel_watch_armed) {
        g_state.cancel_watch_armed = true;
        arm = true;
    }
    pthread_mutex_unlock(&g_lock);

    if (arm) {
        pthread_t thread;
        if (pthread_create(&thread, NULL, cancel_watchdog,
                           (void *)(uintptr_t)generation) == 0) {
            pthread_detach(thread);
        } else {
            maybe_synthesize_canceled_error(generation);
        }
    }
    return 0;
}

static int shim_close(hw_device_t *hwdev) {
    if (hwdev == NULL) {
        return -EINVAL;
    }

    fingerprint_device_t *dev = (fingerprint_device_t *)hwdev;
    int (*vendor_close)(hw_device_t *) = NULL;
    void *vendor_handle = NULL;
    bool matched = false;

    pthread_mutex_lock(&g_lock);
    if (g_state.vendor_dev == dev) {
        matched = true;
        vendor_close = g_state.vendor_close;
        vendor_handle = g_state.vendor_handle;

        /* Invalidate pending watchdog threads and stop forwarding callbacks
         * before the vendor device goes away. */
        ++g_state.op_generation;
        ++g_state.enum_generation;
        g_state.active = false;
        g_state.vendor_dev = NULL;
        g_state.vendor_handle = NULL;
        g_state.vendor_close = NULL;
        g_state.vendor_set_notify = NULL;
        g_state.vendor_enroll = NULL;
        g_state.vendor_authenticate = NULL;
        g_state.vendor_cancel = NULL;
        g_state.vendor_enumerate = NULL;
        g_state.service_notify = NULL;
        g_state.op_in_progress = false;
        g_state.op_error_seen = false;
        g_state.op_suppress = false;
        g_state.cancel_watch_armed = false;
        g_state.cancel_synth_fired = false;
        g_state.enum_terminal_seen = false;
        g_state.enum_watch_armed = false;
        g_state.enum_synth_fired = false;
    }
    pthread_mutex_unlock(&g_lock);

    if (!matched) {
        ALOGE("close called for an unknown fingerprint device");
        return -EINVAL;
    }

    int ret = 0;
    if (vendor_close != NULL) {
        ret = vendor_close(hwdev);
    }
    if (ret == 0 && vendor_handle != NULL) {
        dlclose(vendor_handle);
    }
    return ret;
}

static void install_vendor_workarounds_locked(fingerprint_device_t *dev,
                                               void *vendor_handle) {
    g_state.active = true;
    g_state.vendor_dev = dev;
    g_state.vendor_handle = vendor_handle;
    g_state.vendor_close = dev->common.close;
    g_state.vendor_set_notify = dev->set_notify;
    g_state.vendor_enroll = dev->enroll;
    g_state.vendor_authenticate = dev->authenticate;
    g_state.vendor_cancel = dev->cancel;
    g_state.vendor_enumerate = dev->enumerate;

    dev->common.close = shim_close;
    dev->set_notify = shim_set_notify;
    dev->enroll = shim_enroll;
    dev->authenticate = shim_authenticate;
    dev->cancel = shim_cancel;
    dev->enumerate = shim_enumerate;

    g_state.service_notify = NULL;
    ++g_state.op_generation;
    g_state.op_in_progress = false;
    g_state.op_error_seen = false;
    g_state.op_suppress = false;
    g_state.cancel_watch_armed = false;
    g_state.cancel_synth_fired = false;
    ++g_state.enum_generation;
    g_state.enum_terminal_seen = false;
    g_state.enum_watch_armed = false;
    g_state.enum_synth_fired = false;
}

static int fingerprint_open(const hw_module_t *module, const char *id,
                            hw_device_t **device);

static struct hw_module_methods_t fingerprint_module_methods = {
    .open = fingerprint_open,
};

fingerprint_module_t HAL_MODULE_INFO_SYM = {
    .common = {
        .tag                = HARDWARE_MODULE_TAG,
        .module_api_version = FINGERPRINT_MODULE_API_VERSION_2_1,
        .hal_api_version    = HARDWARE_HAL_API_VERSION,
        .id                 = FINGERPRINT_HARDWARE_MODULE_ID,
        .name               = "CPH1909 Fingerprint HAL shim",
        .author             = "The LineageOS Project",
        .methods            = &fingerprint_module_methods,
    },
};

#ifndef FP_VENDOR_LIB_DIR
#if defined(__LP64__)
#define FP_VENDOR_LIB_DIR "/vendor/lib64/hw"
#else
#define FP_VENDOR_LIB_DIR "/vendor/lib/hw"
#endif
#endif

static int vendor_module_path(char *path, size_t size, const char *module) {
    int written =
            snprintf(path, size, "%s/%s.default.so", FP_VENDOR_LIB_DIR, module);

    if (written < 0 || (size_t)written >= size) {
        return -1;
    }
    return 0;
}

static void close_rejected_vendor_device(hw_device_t *device) {
    if (device != NULL && device->close != NULL) {
        device->close(device);
    }
}

static int fingerprint_open(const hw_module_t *module, const char *id,
                            hw_device_t **device) {
    (void)module;

    if (device == NULL) {
        return -EINVAL;
    }
    *device = NULL;

    pthread_mutex_lock(&g_lock);
    bool already_active = g_state.active;
    pthread_mutex_unlock(&g_lock);
    if (already_active) {
        ALOGE("Fingerprint shim is already open");
        return -EBUSY;
    }

    for (size_t i = 0; i < FP_VENDOR_COUNT; ++i) {
        const struct fp_vendor *vendor = &kFpVendors[i];
        const hw_module_t *real_module;
        char path[256];
        void *handle;
        hw_device_t *opened = NULL;
        int err;

        if (vendor_module_path(path, sizeof(path), vendor->module) != 0) {
            ALOGE("Fingerprint module path for %s is too long",
                  vendor->module);
            continue;
        }

        handle = dlopen(path, RTLD_NOW);
        if (handle == NULL) {
            ALOGD("%s not available: %s", path, dlerror());
            continue;
        }

        real_module =
                (const hw_module_t *)dlsym(handle, HAL_MODULE_INFO_SYM_AS_STR);
        if (real_module == NULL) {
            ALOGE("Failed to find %s in %s: %s", HAL_MODULE_INFO_SYM_AS_STR,
                  path, dlerror());
            dlclose(handle);
            continue;
        }

        /* The AOSP 2.1 service drives a fingerprint_device_t. */
        if (real_module->module_api_version !=
            FINGERPRINT_MODULE_API_VERSION_2_1) {
            ALOGE("%s is fingerprint HAL API 0x%x, need 0x%x", path,
                  (unsigned)real_module->module_api_version,
                  (unsigned)FINGERPRINT_MODULE_API_VERSION_2_1);
            dlclose(handle);
            continue;
        }

        if (real_module->methods == NULL ||
            real_module->methods->open == NULL) {
            ALOGE("%s (%s) has no open method", path, vendor->model);
            dlclose(handle);
            continue;
        }

        ALOGI("Trying %s (%s)", path, vendor->model);
        err = real_module->methods->open(real_module, id, &opened);
        if (err != 0 || opened == NULL) {
            ALOGE("%s open failed: %d", path, err);
            close_rejected_vendor_device(opened);
            dlclose(handle);
            continue;
        }

        if (opened->version != FINGERPRINT_MODULE_API_VERSION_2_1) {
            ALOGE("%s returned device version 0x%x, need 0x%x", path,
                  (unsigned)opened->version,
                  (unsigned)FINGERPRINT_MODULE_API_VERSION_2_1);
            close_rejected_vendor_device(opened);
            dlclose(handle);
            continue;
        }

        fingerprint_device_t *fp_dev = (fingerprint_device_t *)opened;

        pthread_mutex_lock(&g_lock);
        if (g_state.active) {
            pthread_mutex_unlock(&g_lock);
            ALOGE("Fingerprint shim opened concurrently");
            close_rejected_vendor_device(opened);
            dlclose(handle);
            return -EBUSY;
        }
        install_vendor_workarounds_locked(fp_dev, handle);
        pthread_mutex_unlock(&g_lock);

        if (property_set(FP_VENDOR_PROP, vendor->name) != 0) {
            ALOGW("Could not set %s=%s (non-fatal)", FP_VENDOR_PROP,
                  vendor->name);
        }

        ALOGI("Forwarding fingerprint to %s (%s)", path, vendor->model);
        *device = opened;
        return 0;
    }

    ALOGE("No usable fingerprint vendor module found");
    return -EINVAL;
}
