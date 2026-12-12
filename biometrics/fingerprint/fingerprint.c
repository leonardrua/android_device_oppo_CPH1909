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
 * The stock vendor image ships the real implementations per sensor vendor,
 * e.g. fingerprint.silead.default.so (HMI id "fingerprint.silead", API 2.1,
 * backed by libsl_fp_impl.so and /dev/silead_fp) and
 * fingerprint.egis.default.so (HMI id "fingerprint.egis", API 2.1, backed by
 * vendor.egistec.hardware.fingerprint@4.0.so + libRbsFlow.so).  hw_get_module
 * rejects a module whose HMI id does not match the requested class id, so a
 * plain symlink to a vendor module cannot satisfy the "fingerprint" class
 * probe.
 *
 * This module exports a "fingerprint"-id HMI that the AOSP service accepts,
 * then dlopens the vendor modules and forwards open() to the first one that
 * actually works.  The selection mirrors the stock OPPO service
 * (vendor.oppo.hardware.biometrics.fingerprint@2.1-service), which iterates a
 * table of {vendor, module id, model} in order -- "silead" then "egis" -- and
 * stops at the first module that reports API 2.1 and whose open() succeeds;
 * it then records the winner in persist.sys.fp.vendor.  Silead is first
 * because it is the CPH1909's primary sensor (Egis is the alternate build).
 * The vendor module's own version and methods are used unchanged, except
 * for the enumerate() and cancel() wrappers below.
 *
 * Enumerate workaround: Android 10's BiometricServiceBase starts an
 * internal template-cleanup enumerate client when the HAL connects, and
 * that client only finishes when the HAL sends a terminal
 * FINGERPRINT_TEMPLATE_ENUMERATING callback (fid=0, remaining=0 when the
 * gallery is empty).  The Egis vendor HAL enumerates fine in its TEE
 * (enrolled_count=0) but never delivers that terminal callback to the
 * AOSP service, so the cleanup client wedges forever and every real
 * client (enroll/authenticate) is queued behind it.  The wrapper below
 * trampolines notify() to observe the terminal callback and, if the
 * vendor HAL has not sent one shortly after enumerate() returns,
 * synthesizes it.  See install_vendor_workarounds().
 *
 * Cancel workaround: hardware/fingerprint.h requires cancel() to follow
 * up with a FINGERPRINT_ERROR_CANCELED notify ("Cancel pending enroll or
 * authenticate, sending FINGERPRINT_ERROR_CANCELED to all running
 * clients"), and the framework's EnrollClient/AuthenticationClient only
 * finish when that error notify arrives -- EnrollClient.stop() calls
 * HAL cancel() and does not synthesize the error itself.  The Egis HAL
 * never sends it: its cancel stops the enroll task and returns without
 * notifying (observed on device), so Settings'
 * FingerprintEnrollFindSensor, which cancels the enroll on first
 * progress and waits for FINGERPRINT_ERROR_CANCELED before starting
 * FingerprintEnrollEnrolling, hangs on the "touch sensor" page forever.
 * The cancel() wrapper below tracks whether an enroll/authenticate
 * operation is in progress, watches for a vendor error notify, and
 * synthesizes FINGERPRINT_ERROR_CANCELED shortly after a successful
 * cancel if the vendor sent none.
 *
 * The Silead HAL honors the cancel contract (silfp_common_cancel sends
 * ERROR_CANCELED itself), so synthesis never fires there; its bug is
 * the mirror image: silfp_enroll_command's enroll-end path sends a
 * terminal enroll notice (remaining=0) when silfp_impl_enroll_end()
 * succeeds even if the exit was caused by cancel -- i.e. after the
 * ERROR_CANCELED already finished the framework enroll client.  If
 * that stray notice lands after Settings has restarted enrollment
 * (FindSensor cancels on first progress by design), it can complete
 * the new enroll client prematurely.  The trampoline therefore also
 * suppresses enroll/authenticate/acquired notices that arrive after
 * a terminal error for the current operation, until the next
 * enroll/authenticate/enumerate entry.  Both vendors get the same
 * wrappers; a well-behaved vendor makes them no-ops.
 */

#define LOG_TAG "FingerprintShim"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <log/log.h>
#include <hardware/fingerprint.h>
#include <hardware/hardware.h>

/* Property the stock service uses to record the detected vendor. */
#define FP_VENDOR_PROP "persist.sys.fp.vendor"

struct fp_vendor {
    /* Value written to persist.sys.fp.vendor. */
    const char *name;
    /* hw module base name: <module>.<variant>.so in /vendor/lib[64]/hw. */
    const char *module;
    /* Model string, log-only (matches the stock service's table). */
    const char *model;
};

/*
 * Ordered probe list; add an entry for any other vendor whose legacy module
 * the vendor tree installs (there are only these two in the CPH1909 dump).
 */
static const struct fp_vendor kFpVendors[] = {
    { "silead", "fingerprint.silead", "silead_sil-5180" },
    { "egis",   "fingerprint.egis",   "egis-et520" },
};

#define FP_VENDOR_COUNT (sizeof(kFpVendors) / sizeof(kFpVendors[0]))

/*
 * Enumerate-callback workaround (see the file header).  There is exactly
 * one fingerprint device per process, so plain statics are sufficient.
 */
static fingerprint_device_t *g_vendor_dev;
static int (*g_vendor_enumerate)(fingerprint_device_t *dev);
static int (*g_vendor_set_notify)(fingerprint_device_t *dev,
                                  fingerprint_notify_t notify);
static int (*g_vendor_enroll)(fingerprint_device_t *dev,
                              const hw_auth_token_t *hat, uint32_t gid,
                              uint32_t timeout_sec);
static int (*g_vendor_authenticate)(fingerprint_device_t *dev,
                                    uint64_t operation_id, uint32_t gid);
static int (*g_vendor_cancel)(fingerprint_device_t *dev);
static fingerprint_notify_t g_service_notify;
static volatile int g_enum_terminal_seen;
static volatile int g_enum_generation;
static volatile int g_op_in_progress;
static volatile int g_op_error_seen;
static volatile int g_op_generation;
/* Set when the current operation ended with a terminal error: further
 * enroll/authenticate/acquired notices belong to a dead operation
 * (e.g. Silead's enroll-end notice after cancel) and are swallowed
 * until the next enroll/authenticate/enumerate entry. */
static volatile int g_op_suppress;

static void shim_notify(const fingerprint_msg_t *msg) {
    if (msg != NULL) {
        switch (msg->type) {
            case FINGERPRINT_ERROR:
                /* Terminal for enroll/authenticate; also tells the cancel
                 * watchdog that the vendor honored the FINGERPRINT_ERROR
                 * that must follow cancel(), so it must not synthesize a
                 * duplicate below.  Record this before forwarding. */
                g_op_error_seen = 1;
                g_op_in_progress = 0;
                g_op_suppress = 1;
                break;
            case FINGERPRINT_TEMPLATE_ENROLLING:
                /* Stray notice from a dead operation (see file header):
                 * swallow it so it cannot complete the next client. */
                if (g_op_suppress) {
                    return;
                }
                if (msg->data.enroll.samples_remaining == 0) {
                    g_op_in_progress = 0;
                }
                break;
            case FINGERPRINT_AUTHENTICATED:
                if (g_op_suppress) {
                    return;
                }
                /* fid == 0 is "not recognized", the operation continues. */
                if (msg->data.authenticated.finger.fid != 0) {
                    g_op_in_progress = 0;
                }
                break;
            case FINGERPRINT_ACQUIRED:
                if (g_op_suppress) {
                    return;
                }
                break;
            case FINGERPRINT_TEMPLATE_ENUMERATING:
                if (msg->data.enumerated.remaining_templates == 0) {
                    g_enum_terminal_seen = 1;
                }
                break;
            default:
                break;
        }
    }
    if (g_service_notify != NULL) {
        g_service_notify(msg);
    }
}

/*
 * If the service assigned dev->notify directly instead of calling
 * set_notify(), capture it and route it through the trampoline so
 * callbacks are observable by the workarounds below.
 */
static void capture_service_notify(void) {
    if (g_service_notify == NULL && g_vendor_dev->notify != NULL &&
        g_vendor_dev->notify != shim_notify) {
        g_service_notify = g_vendor_dev->notify;
        g_vendor_dev->notify = shim_notify;
    }
}

static void begin_operation(void) {
    capture_service_notify();
    /* Bumping the generation invalidates any cancel watchdog still
     * pending for a previous operation. */
    g_op_generation++;
    g_op_error_seen = 0;
    g_op_in_progress = 1;
    g_op_suppress = 0;
}

static int shim_set_notify(fingerprint_device_t *dev,
                           fingerprint_notify_t notify) {
    (void)dev;
    g_service_notify = notify;
    if (g_vendor_set_notify != NULL) {
        return g_vendor_set_notify(g_vendor_dev, shim_notify);
    }
    g_vendor_dev->notify = shim_notify;
    return 0;
}

static void synthesize_terminal_enumerated(void) {
    fingerprint_msg_t msg;

    memset(&msg, 0, sizeof(msg));
    msg.type = FINGERPRINT_TEMPLATE_ENUMERATING;
    msg.data.enumerated.finger.gid = 0;
    msg.data.enumerated.finger.fid = 0;
    msg.data.enumerated.remaining_templates = 0;
    ALOGW("Vendor HAL sent no terminal enumerated callback; synthesizing one");
    g_enum_terminal_seen = 1;
    g_service_notify(&msg);
}

static void *enum_watchdog(void *arg) {
    int generation = (int)(uintptr_t)arg;

    /* Grace period for vendors that deliver enumerate callbacks
     * asynchronously from their own thread after enumerate() returns. */
    usleep(500 * 1000);
    if (generation == g_enum_generation && !g_enum_terminal_seen &&
        g_service_notify != NULL) {
        synthesize_terminal_enumerated();
    }
    return NULL;
}

static int shim_enumerate(fingerprint_device_t *dev) {
    int ret;
    int generation;
    pthread_t thread;
    (void)dev;

    capture_service_notify();

    /* A new operation: stop suppressing notices left over from a
     * previously error-terminated enroll/authenticate operation. */
    g_op_suppress = 0;
    g_enum_terminal_seen = 0;
    generation = ++g_enum_generation;
    ret = g_vendor_enumerate(g_vendor_dev);
    if (ret == 0 && !g_enum_terminal_seen && g_service_notify != NULL) {
        if (pthread_create(&thread, NULL, enum_watchdog,
                           (void *)(uintptr_t)generation) == 0) {
            pthread_detach(thread);
        } else {
            synthesize_terminal_enumerated();
        }
    }
    return ret;
}

static void synthesize_canceled_error(int generation) {
    fingerprint_msg_t msg;

    if (generation != g_op_generation || !g_op_in_progress ||
        g_op_error_seen || g_service_notify == NULL) {
        return;
    }
    memset(&msg, 0, sizeof(msg));
    msg.type = FINGERPRINT_ERROR;
    msg.data.error = FINGERPRINT_ERROR_CANCELED;
    ALOGW("Vendor HAL sent no FINGERPRINT_ERROR_CANCELED after cancel(); "
          "synthesizing one");
    g_op_error_seen = 1;
    g_op_in_progress = 0;
    g_op_suppress = 1;
    g_service_notify(&msg);
}

static void *cancel_watchdog(void *arg) {
    int generation = (int)(uintptr_t)arg;

    /* Grace period for vendors that deliver the cancel error
     * asynchronously from their own thread after cancel() returns.  The
     * Egis cancel is synchronous (it waits for the enroll task to end),
     * so if no error has arrived by the time it returns, none is coming;
     * this only keeps the synthesis from racing a hypothetical
     * asynchronous vendor error. */
    usleep(250 * 1000);
    synthesize_canceled_error(generation);
    return NULL;
}

static int shim_enroll(fingerprint_device_t *dev, const hw_auth_token_t *hat,
                       uint32_t gid, uint32_t timeout_sec) {
    int ret;
    (void)dev;

    begin_operation();
    ret = g_vendor_enroll(g_vendor_dev, hat, gid, timeout_sec);
    if (ret != 0) {
        g_op_in_progress = 0;
    }
    return ret;
}

static int shim_authenticate(fingerprint_device_t *dev, uint64_t operation_id,
                             uint32_t gid) {
    int ret;
    (void)dev;

    begin_operation();
    ret = g_vendor_authenticate(g_vendor_dev, operation_id, gid);
    if (ret != 0) {
        g_op_in_progress = 0;
    }
    return ret;
}

static int shim_cancel(fingerprint_device_t *dev) {
    int ret;
    (void)dev;

    capture_service_notify();
    ret = g_vendor_cancel(g_vendor_dev);
    if (ret == 0 && g_op_in_progress && !g_op_error_seen &&
        g_service_notify != NULL) {
        pthread_t thread;

        if (pthread_create(&thread, NULL, cancel_watchdog,
                           (void *)(uintptr_t)g_op_generation) == 0) {
            pthread_detach(thread);
        } else {
            synthesize_canceled_error(g_op_generation);
        }
    }
    return ret;
}

static void install_vendor_workarounds(fingerprint_device_t *dev) {
    g_vendor_dev = dev;
    g_vendor_enumerate = dev->enumerate;
    g_vendor_set_notify = dev->set_notify;
    g_vendor_enroll = dev->enroll;
    g_vendor_authenticate = dev->authenticate;
    g_vendor_cancel = dev->cancel;
    if (g_vendor_enumerate != NULL) {
        dev->enumerate = shim_enumerate;
    }
    if (g_vendor_set_notify != NULL) {
        dev->set_notify = shim_set_notify;
    }
    if (g_vendor_enroll != NULL) {
        dev->enroll = shim_enroll;
    }
    if (g_vendor_authenticate != NULL) {
        dev->authenticate = shim_authenticate;
    }
    if (g_vendor_cancel != NULL) {
        dev->cancel = shim_cancel;
    }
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

static int vendor_module_path(char *path, size_t size, const char *module) {
    int written;

#if defined(__LP64__)
    written = snprintf(path, size, "/vendor/lib64/hw/%s.default.so", module);
#else
    written = snprintf(path, size, "/vendor/lib/hw/%s.default.so", module);
#endif

    if (written < 0 || (size_t)written >= size) {
        return -1;
    }

    return 0;
}

static int fingerprint_open(const hw_module_t *module, const char *id,
                            hw_device_t **device) {
    size_t i;

    /* AOSP 10's global base flags pass -Wunused-parameter with -Werror
     * (seen in the failing CI build's clang command line). We do not
     * need the module pointer: the vendor module is opened via dlopen. */
    (void)module;

    if (device == NULL) {
        return -EINVAL;
    }
    *device = NULL;

    for (i = 0; i < FP_VENDOR_COUNT; i++) {
        const struct fp_vendor *vendor = &kFpVendors[i];
        const hw_module_t *real_module;
        char path[256];
        void *handle;
        int err;

        if (vendor_module_path(path, sizeof(path), vendor->module) != 0) {
            ALOGE("Fingerprint module path for %s is too long", vendor->module);
            continue;
        }

        handle = dlopen(path, RTLD_NOW);
        if (handle == NULL) {
            ALOGD("%s not available: %s", path, dlerror());
            continue;
        }

        real_module = (const hw_module_t *)dlsym(handle, HAL_MODULE_INFO_SYM_AS_STR);
        if (real_module == NULL) {
            ALOGE("Failed to find %s in %s: %s", HAL_MODULE_INFO_SYM_AS_STR, path,
                  dlerror());
            dlclose(handle);
            continue;
        }

        /* The AOSP 2.1 service drives a fingerprint_device_t, so only accept
         * 2.1 vendor modules (the stock service makes the same check). */
        if (real_module->module_api_version != FINGERPRINT_MODULE_API_VERSION_2_1) {
            ALOGE("%s is fingerprint HAL API 0x%x, need 0x%x", path,
                  (unsigned)real_module->module_api_version,
                  (unsigned)FINGERPRINT_MODULE_API_VERSION_2_1);
            dlclose(handle);
            continue;
        }

        if (real_module->methods == NULL || real_module->methods->open == NULL) {
            ALOGE("%s (%s) has no open method", path, vendor->model);
            dlclose(handle);
            continue;
        }

        ALOGI("Trying %s (%s)", path, vendor->model);
        err = real_module->methods->open(real_module, id, device);
        if (err != 0) {
            ALOGE("%s open failed: %d", path, err);
            *device = NULL;
            dlclose(handle);
            continue;
        }

        if (property_set(FP_VENDOR_PROP, vendor->name) != 0) {
            ALOGW("Could not set %s=%s (non-fatal)", FP_VENDOR_PROP, vendor->name);
        }

        /* Install the callback workarounds on either backend.  Each is
         * a no-op for a well-behaved vendor: Silead sends its terminal
         * enumerated callback and its ERROR_CANCELED itself, so only
         * the post-error suppression ever engages there; Egis needs
         * the enumerated and cancel-error synthesis as well. */
        install_vendor_workarounds((fingerprint_device_t *)*device);

        ALOGI("Forwarding fingerprint to %s (%s)", path, vendor->model);

        /* Keep the vendor module loaded for the lifetime of the process; the
         * AOSP fingerprint service is long-lived and the dlopen handle is not
         * needed after the device is open. */
        return 0;
    }

    ALOGE("No usable fingerprint vendor module found");
    return -EINVAL;
}