/*
 * Mosaic — AOSP-compatible Android compiled binary XML reader.
 * SPDX-License-Identifier: AGPL-3.0-only
 */
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <mosaic/core/Status.h>

namespace mosaic::android {

struct AndroidBinaryXmlAttribute {
    uint32_t resourceID = 0;
    std::string name;
    std::string rawValue;
    uint8_t dataType = 0;
    uint32_t data = 0;
};

struct AndroidBinaryXmlNode {
    std::string name;
    std::vector<AndroidBinaryXmlAttribute> attributes;
    std::vector<AndroidBinaryXmlNode> children;
};

class AndroidBinaryXmlDocument {
public:
    static core::Status loadFromApk(const std::filesystem::path& apkPath,
                                    std::string_view entryName,
                                    std::shared_ptr<AndroidBinaryXmlDocument>& out);
    static core::Status parse(std::vector<uint8_t> bytes,
                              std::shared_ptr<AndroidBinaryXmlDocument>& out);

    const AndroidBinaryXmlNode* root() const noexcept { return hasRoot_ ? &root_ : nullptr; }
    size_t nodeCount() const noexcept { return nodeCount_; }

private:
    std::vector<uint8_t> bytes_;
    AndroidBinaryXmlNode root_;
    size_t nodeCount_ = 0;
    bool hasRoot_ = false;
};

}  // namespace mosaic::android
