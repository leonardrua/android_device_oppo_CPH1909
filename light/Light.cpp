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
 * oppo OP4BFB (lineage-20), then reworked for this device's single LED.
 *
 * Hardware (authoritative kernel DTS oppo6765_18511.dts + mtk_leds_drv.c):
 *   - The only registered LED is lcd-backlight (led@6, led_mode=4, TDDI panel
 *     brightness control). red/green/blue/jogball/keyboard/button are all
 *     led_mode=0 (MT65XX_LED_MODE_NONE) and are skipped at led_classdev_register,
 *     so there is NO notification LED and NO button backlight (the A5s uses
 *     on-screen navigation keys). This HAL therefore advertises BACKLIGHT
 *     only and returns LIGHT_NOT_SUPPORTED for everything else.
 *   - The MTK LED class does not set max_brightness, so led-class.c defaults
 *     it to LED_FULL. With VENDOR_EDIT (set in BoardConfig.mk, as in the
 *     stock kernel build.sh) LED_FULL is 2047, and the kernel PWM path applies
 *     the value verbatim (disp_pwm_level_remap() is the identity on this
 *     tree), so /sys/class/leds/lcd-backlight/brightness is a linear
 *     0..2047 luminance control. The maximum is read from sysfs at startup
 *     rather than hardcoded, so the full range is used on either kernel
 *     configuration.
 *
 * Brightness curve
 * ----------------
 * The framework speaks in bytes (0..255) and maps both the manual slider
 * and the auto-brightness lux table linearly onto that byte. Panel
 * luminance is linear in the kernel value, but perceived brightness is
 * not: equal absolute steps near black look like jumps, while equal steps
 * near white are invisible. The old linear mapping therefore felt coarse
 * at the low end.
 *
 * This HAL applies a gamma curve when scaling byte -> kernel:
 *
 *     kernel = 1 + round((max - 1) * ((byte - 1) / 254) ^ 1.5)   (byte >= 1)
 *     kernel = 0                                                  (byte == 0)
 *
 * Precomputed into a 256-entry table at construction. Endpoints are
 * preserved (byte 1 -> 1, byte 255 -> max) and the table is monotonic.
 * With max=2047 the low end spreads out (bytes 1..32 -> kernel 1..88
 * instead of 1..251), which is where the slider needed the resolution.
 * A stronger 2.2 exponent was tried first and overshot: it crushed
 * everything below ~70% slider to a few percent of full luminance, so
 * mid-range slider travel felt flat/dim and only the top of the slider
 * visibly changed. 1.5 keeps some low-end spread while leaving the
 * mid-range usable (50% slider -> ~35% luminance, 70% -> ~58%).
 *
 * Because the framework's byte-domain constants (auto-brightness table,
 * default/dim/dark brightness) were tuned for a linear HAL, the overlay
 * inverse-transforms them through this curve. Default/dim/dark keep
 * their stock luminances; the auto-brightness table deliberately does
 * not (see overlay config.xml): its lux anchors are denser in the
 * indoor range and reach full brightness by 8000 lux, so indoor light
 * no longer parks at a few percent of luminance and direct sunlight
 * boosts to maximum.
 */

#define LOG_TAG "android.hardware.light@2.0-service.CPH1909"

#include "Light.h"

#include <fcntl.h>
#include <log/log.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

constexpr const char* kLcdBrightnessPath = "/sys/class/leds/lcd-backlight/brightness";
constexpr const char* kLcdMaxBrightnessPath = "/sys/class/leds/lcd-backlight/max_brightness";

// Only used if max_brightness cannot be read. On this device's kernel build
// (VENDOR_EDIT=1) LED_FULL is 2047; led-class defaults max_brightness to it,
// so 2047 is the correct fallback rather than the AOSP 255.
constexpr uint32_t kFallbackMaxBrightness = 2047;

// Perceptual exponent for the byte -> kernel curve. See the file header.
constexpr double kGamma = 1.5;

uint32_t readMaxBrightness() {
    std::ifstream file(kLcdMaxBrightnessPath);
    uint32_t value = 0;
    if (file.is_open() && (file >> value) && value > 0) {
        return value;
    }
    ALOGW("Could not read %s, falling back to %u", kLcdMaxBrightnessPath,
          kFallbackMaxBrightness);
    return kFallbackMaxBrightness;
}

std::array<uint32_t, 256> buildCurve(uint32_t maxBrightness) {
    std::array<uint32_t, 256> curve{};
    curve[0] = 0;
    if (maxBrightness <= 1) {
        for (size_t i = 1; i < curve.size(); ++i) {
            curve[i] = maxBrightness;
        }
        return curve;
    }
    for (size_t i = 1; i < curve.size(); ++i) {
        const double t = static_cast<double>(i - 1) / 254.0;
        const long scaled = std::lround(
                static_cast<double>(maxBrightness - 1) * std::pow(t, kGamma));
        const uint32_t kernel = 1 + static_cast<uint32_t>(scaled);
        curve[i] = kernel > maxBrightness ? maxBrightness : kernel;
    }
    return curve;
}

// Framework luminance byte (0..255) from an AARRGGBB light color: scale RGB
// by alpha, then apply the standard Rec.601 luma weights. The framework
// packs the requested brightness into all three channels, so for BACKLIGHT
// this returns that byte unchanged.
uint32_t luminanceByte(const LightState& state) {
    const uint32_t alpha = (state.color >> 24) & 0xFF;
    const uint32_t red = ((state.color >> 16) & 0xFF) * alpha / 0xFF;
    const uint32_t green = ((state.color >> 8) & 0xFF) * alpha / 0xFF;
    const uint32_t blue = (state.color & 0xFF) * alpha / 0xFF;
    return (77 * red + 150 * green + 29 * blue) >> 8;
}

bool writeBrightness(uint32_t value) {
    const std::string text = std::to_string(value);
    const int fd = ::open(kLcdBrightnessPath, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGW("Failed to open %s: %s", kLcdBrightnessPath, std::strerror(errno));
        return false;
    }
    const ssize_t written = ::write(fd, text.data(), text.size());
    const int savedErrno = errno;
    ::close(fd);
    if (written != static_cast<ssize_t>(text.size())) {
        ALOGW("Failed to write %u to %s: %s", value, kLcdBrightnessPath,
              std::strerror(savedErrno));
        return false;
    }
    return true;
}

}  // namespace

namespace android {
namespace hardware {
namespace light {
namespace V2_0 {
namespace implementation {

Light::Light()
      : maxBrightness_(readMaxBrightness()), curve_(buildCurve(maxBrightness_)) {
    ALOGI("lcd-backlight max_brightness = %u", maxBrightness_);
}

Return<Status> Light::setLight(Type type, const LightState& state) {
    if (type != Type::BACKLIGHT) {
        return Status::LIGHT_NOT_SUPPORTED;
    }

    std::lock_guard<std::mutex> lock(lock_);
    const uint32_t kernelBrightness = curve_[luminanceByte(state)];

    // The framework re-sends the state on unrelated changes; avoid redundant
    // sysfs writes (and the PWM register traffic behind them).
    if (hasLastBrightness_ && kernelBrightness == lastBrightness_) {
        return Status::SUCCESS;
    }
    if (!writeBrightness(kernelBrightness)) {
        return Status::UNKNOWN;
    }
    lastBrightness_ = kernelBrightness;
    hasLastBrightness_ = true;
    return Status::SUCCESS;
}

Return<void> Light::getSupportedTypes(getSupportedTypes_cb _hidl_cb) {
    _hidl_cb(std::vector<Type>{Type::BACKLIGHT});
    return Void();
}

}  // namespace implementation
}  // namespace V2_0
}  // namespace light
}  // namespace hardware
}  // namespace android
