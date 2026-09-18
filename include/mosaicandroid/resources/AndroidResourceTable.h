/*
 * Mosaic — AOSP-compatible Android resources.arsc reader.
 * SPDX-License-Identifier: AGPL-3.0-only
 */
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <mosaic/core/Status.h>

namespace mosaic::android {

struct AndroidResourceValue {
    uint8_t dataType = 0;
    uint32_t data = 0;
};

struct AndroidResourceEntry {
    uint32_t resourceID = 0;
    std::string packageName;
    std::string typeName;
    std::string entryName;
    AndroidResourceValue value;
};

class AndroidResourceTable {
public:
    static core::Status loadFromApk(const std::filesystem::path& apkPath,
                                    std::shared_ptr<AndroidResourceTable>& out);
    static core::Status parse(std::vector<uint8_t> bytes,
                              std::shared_ptr<AndroidResourceTable>& out);

    core::Status lookup(uint32_t resourceID, AndroidResourceEntry& out) const;
    uint32_t identifier(std::string_view name,
                        std::string_view defaultType = {},
                        std::string_view defaultPackage = {}) const noexcept;
    core::Status resolveValue(uint32_t resourceID, AndroidResourceValue& out,
                              uint32_t maximumDepth = 32) const;
    core::Status resolveBagValue(uint32_t resourceID, uint32_t attributeResourceID,
                                 AndroidResourceValue& out,
                                 uint32_t maximumDepth = 32) const;
    core::Status resolveString(uint32_t resourceID, std::string& out) const;
    /// Resolves an already-decoded TYPE_STRING value from resources.arsc.
    /// This avoids forcing TypedArray/style consumers to treat string-pool
    /// indices as resource identifiers.
    core::Status resolveStringValue(const AndroidResourceValue& value, std::string& out) const;
    core::Status resolveFilePath(uint32_t resourceID, std::string& out) const;

    size_t entryCount() const noexcept { return entries_.size(); }

private:
    struct StoredEntry {
        AndroidResourceEntry entry;
        bool defaultConfiguration = false;
    };
    struct StoredBag {
        uint32_t parentResourceID = 0;
        std::unordered_map<uint32_t, AndroidResourceValue> values;
        bool defaultConfiguration = false;
    };

    std::vector<uint8_t> bytes_;
    std::vector<std::string> valueStrings_;
    std::unordered_map<uint32_t, StoredEntry> entries_;
    std::unordered_map<uint32_t, StoredBag> bags_;
    std::unordered_map<std::string, uint32_t> identifiers_;
};

}  // namespace mosaic::android
