#pragma once

#include <mosaicandroid/execution/AndroidExecution.h>

#include <cmath>
#include <cstdint>

namespace mosaic::android::resource_detail {
inline constexpr uint8_t kTypeReference = 0x01u;
inline constexpr uint8_t kTypeFloat = 0x04u;
inline constexpr uint8_t kTypeDimension = 0x05u;
inline constexpr uint8_t kTypeFirstInt = 0x10u;
inline constexpr uint8_t kTypeLastInt = 0x1fu;

inline float complexToFloat(uint32_t complex) {
    static constexpr float kRadixMults[4] = {
        1.0f / (1u << 8),
        1.0f / (1u << 15),
        1.0f / (1u << 23),
        1.0f / static_cast<float>(1ULL << 31),
    };
    const int32_t mantissa = static_cast<int32_t>(complex & 0xffffff00u);
    return static_cast<float>(mantissa) * kRadixMults[(complex >> 4u) & 0x3u];
}

inline float applyDimension(uint32_t complex, const AndroidRuntimeProfile& profile) {
    const float value = complexToFloat(complex);
    const float density = static_cast<float>(profile.densityDpi) / 160.0f;
    const float scaledDensity = density * profile.fontScale;
    const float xdpi = static_cast<float>(profile.densityDpi);
    switch (complex & 0x0fu) {
        case 0: return value;
        case 1: return value * density;
        case 2: return value * scaledDensity;
        case 3: return value * xdpi / 72.0f;
        case 4: return value * xdpi;
        case 5: return value * xdpi / 25.4f;
        default: return value;
    }
}

inline int32_t dimensionPixelOffset(uint32_t complex, const AndroidRuntimeProfile& profile) {
    return static_cast<int32_t>(applyDimension(complex, profile));
}

inline int32_t dimensionPixelSize(uint32_t complex, const AndroidRuntimeProfile& profile) {
    const float pixels = applyDimension(complex, profile);
    int32_t converted = static_cast<int32_t>(std::lround(pixels));
    if (converted == 0 && pixels != 0.0f) converted = pixels > 0.0f ? 1 : -1;
    return converted;
}
}
