/*
 * Mosaic — AOSP-compatible Android compiled binary XML reader.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Source of truth: frameworks/base/libs/androidfw/ResourceTypes.{h,cpp}.
 */
#include <mosaicandroid/resources/AndroidBinaryXml.h>
#include <mosaicandroid/package/ApkPackage.h>
#include "AndroidResourceWire.h"

#include <limits>
#include <optional>
#include <utility>

namespace mosaic::android {
namespace {
using namespace resource_wire;
constexpr uint16_t kResXmlType = 0x0003;
constexpr uint16_t kResStringPoolType = 0x0001;
constexpr uint16_t kResXmlResourceMapType = 0x0180;
constexpr uint16_t kXmlStartNamespaceType = 0x0100;
constexpr uint16_t kXmlEndNamespaceType = 0x0101;
constexpr uint16_t kXmlStartElementType = 0x0102;
constexpr uint16_t kXmlEndElementType = 0x0103;
constexpr uint32_t kNoIndex = 0xffffffffu;
constexpr size_t kMaximumBinaryXmlBytes = 32u * 1024u * 1024u;
constexpr size_t kMaximumNodes = 1'000'000u;
constexpr size_t kMaximumDepth = 4096u;
constexpr size_t kMaximumAttributesPerNode = 65'535u;

std::optional<std::string> stringAt(const StringPool& pool, uint32_t index) {
    if (index == kNoIndex) return std::string{};
    return pool.get(index);
}
}

core::Status AndroidBinaryXmlDocument::loadFromApk(
    const std::filesystem::path& apkPath, std::string_view entryName,
    std::shared_ptr<AndroidBinaryXmlDocument>& out) {
    out.reset();
    if (entryName.empty() || !entryName.starts_with("res/") ||
        entryName.find("..") != std::string_view::npos || entryName.find('\\') != std::string_view::npos) {
        return invalid("Android binary XML APK member path is invalid");
    }
    std::vector<uint8_t> bytes;
    auto status = readApkEntry(apkPath, entryName, kMaximumBinaryXmlBytes, bytes);
    if (!status) return status;
    return parse(std::move(bytes), out);
}

core::Status AndroidBinaryXmlDocument::parse(
    std::vector<uint8_t> bytes, std::shared_ptr<AndroidBinaryXmlDocument>& out) {
    out.reset();
    if (bytes.size() < 8 || read16(bytes.data()) != kResXmlType) {
        return invalid("Android binary XML header is missing or invalid");
    }
    const uint16_t xmlHeaderSize = read16(bytes.data() + 2);
    const uint32_t xmlSize = read32(bytes.data() + 4);
    if (xmlHeaderSize < 8 || xmlSize != bytes.size() || xmlSize < xmlHeaderSize) {
        return invalid("Android binary XML bounds are invalid");
    }

    auto document = std::make_shared<AndroidBinaryXmlDocument>();
    document->bytes_ = std::move(bytes);
    const auto data = std::span<const uint8_t>(document->bytes_);
    StringPool strings;
    bool haveStrings = false;
    std::vector<uint32_t> resourceMap;
    std::vector<AndroidBinaryXmlNode*> stack;

    size_t cursor = xmlHeaderSize;
    while (cursor < data.size()) {
        if (!rangeWithin(cursor, 8, data.size())) return invalid("Android binary XML chunk header is truncated");
        const uint16_t type = read16(data.data() + cursor);
        const uint16_t headerSize = read16(data.data() + cursor + 2);
        const uint32_t chunkSize = read32(data.data() + cursor + 4);
        if (headerSize < 8 || chunkSize < headerSize || !rangeWithin(cursor, chunkSize, data.size())) {
            return invalid("Android binary XML chunk bounds are invalid");
        }

        if (type == kResStringPoolType) {
            if (haveStrings) return invalid("Android binary XML contains multiple primary string pools");
            auto status = strings.parse(data, cursor);
            if (!status) return status;
            haveStrings = true;
        } else if (type == kResXmlResourceMapType) {
            if (!haveStrings || headerSize < 8 || ((chunkSize - headerSize) & 3u) != 0) {
                return invalid("Android binary XML resource map is malformed");
            }
            const size_t count = (chunkSize - headerSize) / 4u;
            if (count > strings.size()) return invalid("Android binary XML resource map exceeds string pool");
            resourceMap.resize(count);
            for (size_t index = 0; index < count; ++index) {
                resourceMap[index] = read32(data.data() + cursor + headerSize + index * 4u);
            }
        } else if (type == kXmlStartElementType) {
            if (!haveStrings || headerSize < 16 || chunkSize < 36) return invalid("Android binary XML start element is malformed");
            const size_t ext = cursor + headerSize;
            if (!rangeWithin(ext, 20, cursor + chunkSize)) return invalid("Android binary XML attribute extension is truncated");
            const uint32_t nameIndex = read32(data.data() + ext + 4);
            const auto name = strings.get(nameIndex);
            if (!name || name->empty()) return invalid("Android binary XML element name is invalid");
            const uint16_t attributeStart = read16(data.data() + ext + 8);
            const uint16_t attributeSize = read16(data.data() + ext + 10);
            const uint16_t attributeCount = read16(data.data() + ext + 12);
            if (attributeSize < 20 || attributeCount > kMaximumAttributesPerNode) {
                return invalid("Android binary XML attribute layout is invalid");
            }
            const uint64_t attributesBytes = static_cast<uint64_t>(attributeSize) * attributeCount;
            const size_t firstAttribute = ext + attributeStart;
            if (attributesBytes > std::numeric_limits<size_t>::max() ||
                !rangeWithin(firstAttribute, static_cast<size_t>(attributesBytes), cursor + chunkSize)) {
                return invalid("Android binary XML attributes exceed start-element chunk");
            }
            if (++document->nodeCount_ > kMaximumNodes || stack.size() >= kMaximumDepth) {
                return core::Status::error(core::StatusCode::ResourceExhausted,
                                           "Android binary XML tree exceeds safety limits");
            }

            AndroidBinaryXmlNode node;
            node.name = *name;
            node.attributes.reserve(attributeCount);
            for (uint16_t index = 0; index < attributeCount; ++index) {
                const size_t offset = firstAttribute + static_cast<size_t>(index) * attributeSize;
                const uint32_t attrNameIndex = read32(data.data() + offset + 4);
                const uint32_t rawIndex = read32(data.data() + offset + 8);
                const uint16_t valueSize = read16(data.data() + offset + 12);
                if (valueSize < 8) return invalid("Android binary XML typed attribute value is malformed");
                const auto attrName = strings.get(attrNameIndex);
                const auto raw = stringAt(strings, rawIndex);
                if (!attrName || !raw) return invalid("Android binary XML attribute string index is invalid");
                AndroidBinaryXmlAttribute attribute;
                attribute.name = *attrName;
                attribute.rawValue = *raw;
                attribute.dataType = data[offset + 15];
                attribute.data = read32(data.data() + offset + 16);
                if (attribute.rawValue.empty() && attribute.dataType == 0x03u) {
                    const auto typed = strings.get(attribute.data);
                    if (!typed) return invalid("Android binary XML typed string index is invalid");
                    attribute.rawValue = *typed;
                }
                if (attrNameIndex < resourceMap.size()) attribute.resourceID = resourceMap[attrNameIndex];
                node.attributes.push_back(std::move(attribute));
            }

            AndroidBinaryXmlNode* inserted = nullptr;
            if (stack.empty()) {
                if (document->hasRoot_) return invalid("Android binary XML contains multiple root elements");
                document->root_ = std::move(node); document->hasRoot_ = true; inserted = &document->root_;
            } else {
                stack.back()->children.push_back(std::move(node));
                inserted = &stack.back()->children.back();
            }
            stack.push_back(inserted);
        } else if (type == kXmlEndElementType) {
            if (!haveStrings || headerSize < 16 || chunkSize < headerSize + 8u || stack.empty()) {
                return invalid("Android binary XML end element is malformed or unbalanced");
            }
            const size_t ext = cursor + headerSize;
            const auto name = strings.get(read32(data.data() + ext + 4));
            if (!name || *name != stack.back()->name) return invalid("Android binary XML end element does not match start element");
            stack.pop_back();
        } else if (type == kXmlStartNamespaceType || type == kXmlEndNamespaceType) {
            if (headerSize < 16 || chunkSize < headerSize + 8u) return invalid("Android binary XML namespace chunk is malformed");
        }
        cursor += chunkSize;
    }

    if (cursor != data.size() || !haveStrings || !document->hasRoot_ || !stack.empty()) {
        return invalid("Android binary XML document structure is incomplete or unbalanced");
    }
    out = std::move(document);
    return core::Status::ok();
}

}  // namespace mosaic::android
