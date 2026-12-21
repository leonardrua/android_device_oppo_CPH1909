/*
 * Copyright (C) 2018 The LineageOS Project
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

#ifndef ANDROID_HARDWARE_LIGHT_V2_0_LIGHT_H
#define ANDROID_HARDWARE_LIGHT_V2_0_LIGHT_H

#include <array>
#include <cstdint>
#include <mutex>

#include <android/hardware/light/2.0/ILight.h>
#include <hidl/Status.h>

using ::android::hardware::Return;
using ::android::hardware::Void;
using ::android::hardware::light::V2_0::ILight;
using ::android::hardware::light::V2_0::LightState;
using ::android::hardware::light::V2_0::Status;
using ::android::hardware::light::V2_0::Type;

namespace android {
namespace hardware {
namespace light {
namespace V2_0 {
namespace implementation {

// Lights HAL for the OPPO CPH1909. The device has exactly one LED (the TDDI
// lcd-backlight), so this is a single-light service: no backend table or
// priority resolution is needed. See Light.cpp for the hardware facts and
// the brightness-curve design.
class Light : public ILight {
  public:
    Light();

    Return<Status> setLight(Type type, const LightState& state) override;
    Return<void> getSupportedTypes(getSupportedTypes_cb _hidl_cb) override;

  private:
    std::mutex lock_;
    const uint32_t maxBrightness_;
    // Perceptual curve: framework brightness byte (0..255) -> kernel value
    // (0..maxBrightness_), built once at construction. See Light.cpp.
    const std::array<uint32_t, 256> curve_;
    uint32_t lastBrightness_ = 0;
    bool hasLastBrightness_ = false;
};

}  // namespace implementation
}  // namespace V2_0
}  // namespace light
}  // namespace hardware
}  // namespace android

#endif  // ANDROID_HARDWARE_LIGHT_V2_0_LIGHT_H
