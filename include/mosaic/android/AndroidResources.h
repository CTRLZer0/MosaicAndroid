/*
 * Mosaic — Android resource identity and framework text resolution.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * SPDX-License-Identifier: AGPL-3.0-only
 */
#pragma once

#include <cstdint>
#include <string>

#include <mosaic/core/Status.h>

namespace mosaic::android {

struct AndroidResourceID {
    uint8_t package = 0;
    uint8_t type = 0;
    uint16_t entry = 0;
};

AndroidResourceID decodeAndroidResourceID(uint32_t value) noexcept;

/// Resolves stable public android.R.string resources without depending on a
/// device framework-res.apk. App-owned (0x7f) resources intentionally remain a
/// separate provider so their resources.arsc can be loaded from the APK.
core::Status resolveAndroidFrameworkString(uint32_t resourceID, std::string& out);

}  // namespace mosaic::android
