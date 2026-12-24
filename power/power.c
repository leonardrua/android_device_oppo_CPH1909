/*
 * Copyright (C) 2012 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#define LOG_TAG "MTKPowerHAL"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <log/log.h>

#include <hardware/hardware.h>
#include <hardware/power.h>

#ifndef TAP_TO_WAKE_NODE
#define TAP_TO_WAKE_NODE "/proc/touchpanel/double_tap_enable"
#endif

#ifndef PPM_USERLIMIT_NODE
#define PPM_USERLIMIT_NODE "/proc/ppm/policy/userlimit_cpu_freq"
#endif

/* MT6765 has two CPU clusters; -1 leaves min unconstrained. */
#define PPM_LOW_POWER_LIMIT "-1 1300000 -1 1300000"
#define PPM_LOW_POWER_CLEAR "-1 -1 -1 -1"

/*
 * Write a string to a procfs/sysfs node, retrying short writes and EINTR.
 * Returns 0 on success or a negative errno value on failure.
 */
static int sysfs_write(const char *path, const char *value)
{
    const char *p = value;
    size_t remaining = strlen(value);
    int fd;
    int ret = 0;

    fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        int err = errno;
        ALOGE("Failed to open %s: %s", path, strerror(err));
        return -err;
    }

    while (remaining > 0) {
        ssize_t written = write(fd, p, remaining);

        if (written < 0) {
            if (errno == EINTR)
                continue;
            int err = errno;
            ALOGE("Failed to write '%s' to %s: %s", value, path,
                  strerror(err));
            ret = -err;
            break;
        }
        if (written == 0) {
            ALOGE("Failed to write '%s' to %s: short write", value, path);
            ret = -EIO;
            break;
        }

        p += written;
        remaining -= (size_t)written;
    }

    if (close(fd) < 0 && ret == 0) {
        int err = errno;
        ALOGE("Failed to close %s: %s", path, strerror(err));
        ret = -err;
    }

    return ret;
}

/* Boolean power_hint payloads point to an int; read only when one is expected. */
static int32_t hint_value(const void *data)
{
    int32_t value = 0;

    if (data != NULL)
        memcpy(&value, data, sizeof(value));

    return value;
}

static void power_init(struct power_module *module)
{
    (void)module;

    ALOGI("Initialized (double-tap-to-wake node: %s)", TAP_TO_WAKE_NODE);
}

static void power_set_interactive(struct power_module *module, int on)
{
    (void)module;
    (void)on;

    ALOGV("setInteractive: %s", on ? "on" : "off");
}

static void power_set_feature(struct power_module *module, feature_t feature,
                              int state)
{
    (void)module;

    switch (feature) {
    case POWER_FEATURE_DOUBLE_TAP_TO_WAKE: {
        const char *value = state ? "1" : "0";
        int ret = sysfs_write(TAP_TO_WAKE_NODE, value);

        if (ret == 0)
            ALOGI("Double tap to wake %s", state ? "enabled" : "disabled");
        else
            ALOGW("Failed to %s double tap to wake",
                  state ? "enable" : "disable");
        break;
    }
    default:
        ALOGV("Ignoring unsupported feature %d (state %d)", feature, state);
        break;
    }
}

static void power_hint(struct power_module *module, power_hint_t hint,
                       void *data)
{
    (void)module;
    (void)data;

    switch (hint) {
    case POWER_HINT_LOW_POWER: {
        int32_t value = hint_value(data);
        int ret = sysfs_write(PPM_USERLIMIT_NODE,
                              value ? PPM_LOW_POWER_LIMIT
                                    : PPM_LOW_POWER_CLEAR);

        if (ret == 0)
            ALOGI("Low power mode %s", value ? "enabled" : "disabled");
        else
            ALOGW("Failed to %s low power mode: %d",
                  value ? "enable" : "disable", ret);
        break;
    }
    case POWER_HINT_SUSTAINED_PERFORMANCE: {
        int32_t value = hint_value(data);
        (void)value;
        ALOGV("Sustained performance: %s", value ? "on" : "off");
        break;
    }
    case POWER_HINT_VR_MODE: {
        int32_t value = hint_value(data);
        (void)value;
        ALOGV("VR mode: %s", value ? "on" : "off");
        break;
    }
    default:
        break;
    }
}

static int power_open(const hw_module_t *module, const char *name,
                      hw_device_t **device)
{
    power_module_t *dev;

    (void)module;

    if (device == NULL || name == NULL)
        return -EINVAL;

    *device = NULL;

    if (strcmp(name, POWER_HARDWARE_MODULE_ID) != 0) {
        ALOGW("Unsupported module id '%s'", name);
        return -EINVAL;
    }

    /*
     * power_module_t has no close callback (its common member is hw_module_t),
     * so the HIDL passthrough service owns and deletes this allocation.
     */
    dev = (power_module_t *)calloc(1, sizeof(*dev));
    if (dev == NULL)
        return -ENOMEM;

    /* Common fields, matching the legacy open()-based power HAL contract. */
    dev->common.tag = HARDWARE_DEVICE_TAG;
    dev->common.module_api_version = POWER_MODULE_API_VERSION_0_3;
    dev->common.hal_api_version = HARDWARE_HAL_API_VERSION;

    dev->init = power_init;
    dev->setInteractive = power_set_interactive;
    dev->setFeature = power_set_feature;
    dev->powerHint = power_hint;

    /* Platform sleep-state reporting is not implemented. */
    dev->get_number_of_platform_modes = NULL;
    dev->get_platform_low_power_stats = NULL;
    dev->get_voter_list = NULL;

    *device = (hw_device_t *)dev;
    return 0;
}

static struct hw_module_methods_t power_module_methods = {
    .open = power_open,
};

struct power_module HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = POWER_MODULE_API_VERSION_0_3,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = POWER_HARDWARE_MODULE_ID,
        .name = "Mediatek Power HAL",
        .author = "The Android Open Source Project",
        .methods = &power_module_methods,
    },

    .init = power_init,
    .setInteractive = power_set_interactive,
    .setFeature = power_set_feature,
    .powerHint = power_hint,
};
