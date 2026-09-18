/*
 * MosaicAndroid — per-DEX lookup index.
 * SPDX-License-Identifier: AGPL-3.0-only
 */
#pragma once

#include <mosaicandroid/dex/DexMetadata.h>

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mosaic::android {

/// Parsed view of one DEX image: every class definition plus the methods each class declares.
class DexIndex {
public:
    static core::Status build(std::span<const uint8_t> dex, std::shared_ptr<DexIndex>& out);

    const DexClassDefinition* findClass(std::string_view descriptor) const noexcept;
    const DexMethodDefinition* findMethod(std::string_view classDescriptor, std::string_view name,
                                          std::string_view prototype) const noexcept;
    size_t classCount() const noexcept { return classes_.size(); }

private:
    std::unordered_map<std::string, DexClassDefinition> classes_;
    std::unordered_map<std::string, std::unordered_map<std::string, DexMethodDefinition>> methods_;
};

}  // namespace mosaic::android
