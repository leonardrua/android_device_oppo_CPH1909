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
 * for the enumerate() wrapper below.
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
 * synthesizes it.  See install_enumerate_wrapper().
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
static fingerprint_notify_t g_service_notify;
static volatile int g_enum_terminal_seen;
static volatile int g_enum_generation;

static void shim_notify(const fingerprint_msg_t *msg) {
    if (msg != NULL && msg->type == FINGERPRINT_TEMPLATE_ENUMERATING &&
        msg->data.enumerated.remaining_templates == 0) {
        g_enum_terminal_seen = 1;
    }
    if (g_service_notify != NULL) {
        g_service_notify(msg);
    }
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

    /* If the service assigned dev->notify directly instead of calling
     * set_notify(), capture it and route it through the trampoline so
     * terminal callbacks are observable. */
    if (g_service_notify == NULL && g_vendor_dev->notify != NULL &&
        g_vendor_dev->notify != shim_notify) {
        g_service_notify = g_vendor_dev->notify;
        g_vendor_dev->notify = shim_notify;
    }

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

static void install_enumerate_wrapper(fingerprint_device_t *dev) {
    g_vendor_dev = dev;
    g_vendor_enumerate = dev->enumerate;
    g_vendor_set_notify = dev->set_notify;
    if (g_vendor_enumerate != NULL) {
        dev->enumerate = shim_enumerate;
    }
    if (g_vendor_set_notify != NULL) {
        dev->set_notify = shim_set_notify;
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

        /* The lost-terminal-callback bug is Egis-specific; leave the
         * Silead backend completely untouched on units that have it. */
        if (strcmp(vendor->name, "egis") == 0) {
            install_enumerate_wrapper((fingerprint_device_t *)*device);
        }

        ALOGI("Forwarding fingerprint to %s (%s)", path, vendor->model);

        /* Keep the vendor module loaded for the lifetime of the process; the
         * AOSP fingerprint service is long-lived and the dlopen handle is not
         * needed after the device is open. */
        return 0;
    }

    ALOGE("No usable fingerprint vendor module found");
    return -EINVAL;
}