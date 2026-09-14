/*
 * Mosaic — Android framework resource catalog.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * SPDX-License-Identifier: AGPL-3.0-only
 */
#include <mosaicandroid/resources/AndroidResources.h>

#include <array>
#include <string_view>

namespace mosaic::android {
namespace {

struct FrameworkString {
    uint32_t id;
    std::string_view value;
};

// Stable public android.R.string identities. Keep this table deliberately tied
// to public SDK IDs; private framework resource numbers are not ABI contracts.
constexpr std::array<FrameworkString, 17> kFrameworkStrings{{
    {0x01040000u, "Cancel"},
    {0x01040001u, "Copy"},
    {0x01040002u, "Copy URL"},
    {0x01040003u, "Cut"},
    {0x01040007u, "Bad URL"},
    {0x01040008u, "Unsupported scheme"},
    {0x01040009u, "Cancel"},  // deprecated android.R.string.no alias
    {0x0104000au, "OK"},
    {0x0104000bu, "Paste"},
    {0x0104000cu, "Go"},
    {0x0104000du, "Select all"},
    {0x0104000eu, "Unknown"},
    {0x0104000fu, "Untitled"},
    {0x01040010u, "OK"},
    {0x01040013u, "OK"},      // deprecated android.R.string.yes alias
    {0x01040016u, "Select text"},
    {0x01040019u, "Paste as plain text"},
}};

}  // namespace

AndroidResourceID decodeAndroidResourceID(uint32_t value) noexcept {
    return {
        static_cast<uint8_t>((value >> 24u) & 0xffu),
        static_cast<uint8_t>((value >> 16u) & 0xffu),
        static_cast<uint16_t>(value & 0xffffu),
    };
}

core::Status resolveAndroidFrameworkString(uint32_t resourceID, std::string& out) {
    out.clear();
    const auto decoded = decodeAndroidResourceID(resourceID);
    if (decoded.package != 0x01u || decoded.type != 0x04u) {
        return core::Status::error(core::StatusCode::NotFound,
                                   "resource is not a public Android framework string");
    }
    for (const auto& entry : kFrameworkStrings) {
        if (entry.id != resourceID) continue;
        out.assign(entry.value);
        return core::Status::ok();
    }
    return core::Status::error(core::StatusCode::NotFound,
                               "Android framework string resource is not in the public catalog");
}

}  // namespace mosaic::android
