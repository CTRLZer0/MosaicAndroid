/*
 * MosaicAndroid — Java character case mapping.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * java.lang.String.toLowerCase/toUpperCase and Character.toUpperCase/toLowerCase share one
 * mapping table. The ranges below cover ASCII, Latin-1, Latin Extended-A, Greek and
 * Cyrillic, which is where the simple one-to-one Unicode case pairs live; code points
 * outside them are returned unchanged. Full Unicode case folding belongs to a generated
 * table from MosaicToolchain rather than to hand-written runtime data.
 */
#pragma once

#include <cstdint>

namespace mosaic::android::java_case {

inline char16_t toUpperCase(char16_t value) noexcept {
    if (value >= u'a' && value <= u'z') return static_cast<char16_t>(value - 0x20u);
    if (value >= 0x00e0u && value <= 0x00f6u) return static_cast<char16_t>(value - 0x20u);
    if (value >= 0x00f8u && value <= 0x00feu) return static_cast<char16_t>(value - 0x20u);
    if (value == 0x00ffu) return 0x0178u;  // ÿ -> Ÿ
    // Latin Extended-A: pairs alternate even (upper) / odd (lower) in these sub-ranges.
    if (value >= 0x0101u && value <= 0x0137u) return static_cast<char16_t>(value - 1u);
    if (value >= 0x014bu && value <= 0x0177u) return static_cast<char16_t>(value - 1u);
    if (value == 0x03c2u) return 0x03a3u;  // final sigma has no simple offset pair
    if (value >= 0x03b1u && value <= 0x03c9u) return static_cast<char16_t>(value - 0x20u);
    if (value >= 0x0430u && value <= 0x044fu) return static_cast<char16_t>(value - 0x20u);
    if (value >= 0x0450u && value <= 0x045fu) return static_cast<char16_t>(value - 0x50u);
    return value;
}

inline char16_t toLowerCase(char16_t value) noexcept {
    if (value >= u'A' && value <= u'Z') return static_cast<char16_t>(value + 0x20u);
    if (value >= 0x00c0u && value <= 0x00d6u) return static_cast<char16_t>(value + 0x20u);
    if (value >= 0x00d8u && value <= 0x00deu) return static_cast<char16_t>(value + 0x20u);
    if (value == 0x0178u) return 0x00ffu;  // Ÿ -> ÿ
    if (value >= 0x0100u && value <= 0x0136u) return static_cast<char16_t>(value + 1u);
    if (value >= 0x014au && value <= 0x0176u) return static_cast<char16_t>(value + 1u);
    if (value >= 0x0391u && value <= 0x03a9u) return static_cast<char16_t>(value + 0x20u);
    if (value >= 0x0410u && value <= 0x042fu) return static_cast<char16_t>(value + 0x20u);
    if (value >= 0x0400u && value <= 0x040fu) return static_cast<char16_t>(value + 0x50u);
    return value;
}

}  // namespace mosaic::android::java_case
