/*
 * Copyright (C) 2018-2019 The LineageOS Project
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

/*
 * Custom lights HAL for the OPPO CPH1909 (A5s, MT6765), adapted from the
 * LineageOS light@2.0 template used by xiaomi-lotus (lineage-17.1) and
 * oppo OP4BFB (lineage-20).
 *
 * Hardware (authoritative kernel DTS oppo6765_18511.dts + mtk_leds_drv.c):
 *   - The only registered LED is lcd-backlight (led@6, led_mode=4, TDDI panel
 *     brightness control). red/green/blue/jogball/keyboard/button are all
 *     led_mode=0 (MT65XX_LED_MODE_NONE) and are skipped at led_classdev_register,
 *     so there is NO notification LED and NO button backlight (the A5s uses
 *     on-screen navigation keys).
 *   - The MTK LED class does not set max_brightness, so led-class.c defaults it
 *     to LED_FULL. With VENDOR_EDIT (set in BoardConfig.mk, as in the stock
 *     kernel build.sh) LED_FULL is 2047 (include/linux/leds.h), so
 *     /sys/class/leds/lcd-backlight/brightness is 0..2047 and this HAL scales
 *     the AOSP 0..255 range to the sysfs max read at runtime. Hardcoding 255
 *     here capped the panel at ~1/8 of its range (dimmer than stock).
 *
 * Therefore this HAL advertises and handles BACKLIGHT only. Notification /
 * battery / attention lights are reported as LIGHT_NOT_SUPPORTED rather than
 * writing to a non-existent LED.
 */

#define LOG_TAG "android.hardware.light@2.0-service.CPH1909"

#include <log/log.h>

#include "Light.h"

#include <fstream>

#define LCD_LED         "/sys/class/leds/lcd-backlight/"
#define BRIGHTNESS      "brightness"

/* Fallback if the sysfs max_brightness node cannot be read. */
#define DEFAULT_MAX_LCD_BRIGHTNESS    255

namespace {
/*
 * Write value to path and close file.
 */
static void set(std::string path, std::string value) {
    std::ofstream file(path);

    if (!file.is_open()) {
        ALOGW("failed to write %s to %s", value.c_str(), path.c_str());
        return;
    }

    file << value;
}

static void set(std::string path, int value) {
    set(path, std::to_string(value));
}

static uint32_t getBrightness(const LightState& state) {
    uint32_t alpha, red, green, blue;

    /*
     * Extract brightness from AARRGGBB.
     */
    alpha = (state.color >> 24) & 0xFF;
    red = (state.color >> 16) & 0xFF;
    green = (state.color >> 8) & 0xFF;
    blue = state.color & 0xFF;

    /*
     * Scale RGB brightness using Alpha brightness.
     */
    red = red * alpha / 0xFF;
    green = green * alpha / 0xFF;
    blue = blue * alpha / 0xFF;

    return (77 * red + 150 * green + 29 * blue) >> 8;
}

static inline uint32_t scaleBrightness(uint32_t brightness, uint32_t maxBrightness) {
    if (brightness == 0) {
        return 0;
    }

    return (brightness - 1) * (maxBrightness - 1) / (0xFF - 1) + 1;
}

static inline uint32_t getScaledBrightness(const LightState& state, uint32_t maxBrightness) {
    return scaleBrightness(getBrightness(state), maxBrightness);
}

/*
 * Actual lcd-backlight range.  With VENDOR_EDIT the kernel's LED_FULL is
 * 2047 and led-class defaults max_brightness to it; without, it is 255.
 * Read it from sysfs once and scale the AOSP 0..255 range to it, so the
 * panel reaches full brightness on either kernel configuration.
 */
static uint32_t getMaxBrightness() {
    static uint32_t maxBrightness = 0;

    if (maxBrightness == 0) {
        std::ifstream file(LCD_LED "max_brightness");
        uint32_t value = DEFAULT_MAX_LCD_BRIGHTNESS;
        if (file.is_open()) {
            file >> value;
        }
        maxBrightness = value ? value : DEFAULT_MAX_LCD_BRIGHTNESS;
        ALOGI("lcd-backlight max_brightness = %u", maxBrightness);
    }
    return maxBrightness;
}

static void handleBacklight(const LightState& state) {
    uint32_t brightness = getScaledBrightness(state, getMaxBrightness());
    set(LCD_LED BRIGHTNESS, brightness);
}

static inline bool isStateLit(const LightState& state) {
    return state.color & 0x00ffffff;
}

static inline bool isStateEqual(const LightState& first, const LightState& second) {
    if (first.color == second.color && first.flashMode == second.flashMode &&
            first.flashOnMs == second.flashOnMs && first.flashOffMs == second.flashOffMs &&
            first.brightnessMode == second.brightnessMode) {
        return true;
    }

    return false;
}

/* CPH1909 has only the LCD backlight; keep sorted in order of importance. */
static std::vector<LightBackend> backends = {
    { Type::BACKLIGHT, handleBacklight },
};

static LightStateHandler findHandler(Type type) {
    for (const LightBackend& backend : backends) {
        if (backend.type == type) {
            return backend.handler;
        }
    }

    return nullptr;
}

static LightState findLitState(LightStateHandler handler) {
    LightState emptyState;

    for (const LightBackend& backend : backends) {
        if (backend.handler == handler) {
            if (isStateLit(backend.state)) {
                return backend.state;
            }

            emptyState = backend.state;
        }
    }

    return emptyState;
}

static void updateState(Type type, const LightState& state) {
    for (LightBackend& backend : backends) {
        if (backend.type == type) {
            backend.state = state;
        }
    }
}

}  // anonymous namespace

namespace android {
namespace hardware {
namespace light {
namespace V2_0 {
namespace implementation {

Return<Status> Light::setLight(Type type, const LightState& state) {
    /* Lock global mutex until light state is updated. */
    std::lock_guard<std::mutex> lock(globalLock);

    LightStateHandler handler = findHandler(type);
    if (!handler) {
        /* If no handler has been found, then the type is not supported. */
        return Status::LIGHT_NOT_SUPPORTED;
    }

    /* Find the old state of the current handler. */
    LightState oldState = findLitState(handler);

    /* Update the cached state value for the current type. */
    updateState(type, state);

    /* Find the new state of the current handler. */
    LightState newState = findLitState(handler);

    if (isStateEqual(oldState, newState)) {
        return Status::SUCCESS;
    }

    handler(newState);

    return Status::SUCCESS;
}

Return<void> Light::getSupportedTypes(getSupportedTypes_cb _hidl_cb) {
    std::vector<Type> types;

    for (const LightBackend& backend : backends) {
        types.push_back(backend.type);
    }

    _hidl_cb(types);

    return Void();
}

}  // namespace implementation
}  // namespace V2_0
}  // namespace light
}  // namespace hardware
}  // namespace android
