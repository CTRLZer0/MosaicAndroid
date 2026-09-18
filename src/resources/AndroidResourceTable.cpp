/*
 * Mosaic — AOSP-compatible Android resources.arsc reader.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Source of truth: frameworks/base/libs/androidfw/ResourceTypes.{h,cpp}
 * and AssetManager2.cpp. This first runtime tier selects the default
 * configuration and simple Res_value entries, failing closed for bags.
 */
#include <mosaicandroid/resources/AndroidResourceTable.h>

#include <mosaicandroid/package/ApkPackage.h>

#include "AndroidResourceWire.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace mosaic::android {
namespace {
using namespace resource_wire;

constexpr uint16_t kResStringPoolType = 0x0001;
constexpr uint16_t kResTableType = 0x0002;
constexpr uint16_t kResTablePackageType = 0x0200;
constexpr uint16_t kResTableTypeType = 0x0201;
constexpr uint16_t kResTableTypeSpecType = 0x0202;
constexpr uint16_t kEntryFlagComplex = 0x0001;
constexpr uint8_t kTypeReference = 0x01;
constexpr uint8_t kTypeString = 0x03;
constexpr uint8_t kTypeFlagSparse = 0x01;
constexpr uint8_t kTypeFlagOffset16 = 0x02;
constexpr uint32_t kNoEntry32 = 0xffffffffu;
constexpr uint16_t kNoEntry16 = 0xffffu;
constexpr size_t kMaximumResourceTableBytes = 256u * 1024u * 1024u;

core::Status notFound(std::string message) {
    return core::Status::error(core::StatusCode::NotFound, std::move(message));
}

// Diagnostics must name the missing resource: a raw table miss otherwise hides which
// framework/app resource a guest tries to resolve, and reverse-mapping the identifier
// keeps the failure attributable to a concrete resource name in execution traces.
std::string describeResourceID(uint32_t resourceID,
                               const std::unordered_map<std::string, uint32_t>& identifiers) {
    constexpr char kHexDigits[] = "0123456789abcdef";
    std::string description = "0x";
    for (int shift = 28; shift >= 0; shift -= 4)
        description.push_back(kHexDigits[(resourceID >> shift) & 0x0fu]);
    for (const auto& [name, identifier] : identifiers) {
        if (identifier != resourceID) continue;
        description += " (";
        description += name;
        description += ')';
        break;
    }
    return description;
}

std::string decodePackageName(const uint8_t* package, uint16_t headerSize) {
    if (headerSize < 268) return {};
    std::string out;
    for (size_t index = 0; index < 128; ++index) {
        uint32_t cp = read16(package + 12 + index * 2u);
        if (cp == 0) break;
        if (cp >= 0xd800u && cp <= 0xdbffu && index + 1 < 128) {
            const uint32_t low = read16(package + 12 + (index + 1u) * 2u);
            if (low >= 0xdc00u && low <= 0xdfffu) {
                cp = 0x10000u + ((cp - 0xd800u) << 10u) + (low - 0xdc00u);
                ++index;
            }
        }
        appendUtf8(out, cp);
    }
    return out;
}

bool defaultConfiguration(std::span<const uint8_t> table, size_t typeOffset,
                          uint16_t headerSize) {
    if (headerSize < 24 || !rangeWithin(typeOffset + 20, 4, table.size())) return false;
    const uint32_t configSize = read32(table.data() + typeOffset + 20);
    if (configSize < 4 || configSize > headerSize - 20u ||
        !rangeWithin(typeOffset + 20, configSize, table.size())) {
        return false;
    }
    const auto config = table.subspan(typeOffset + 24, configSize - 4u);
    return std::all_of(config.begin(), config.end(), [](uint8_t value) { return value == 0; });
}

core::Status collectStringPool(const StringPool& pool, std::vector<std::string>& out) {
    out.clear();
    out.reserve(pool.size());
    for (uint32_t index = 0; index < pool.size(); ++index) {
        auto value = pool.get(index);
        if (!value) return invalid("Android resource string pool contains an invalid string");
        out.push_back(std::move(*value));
    }
    return core::Status::ok();
}

}  // namespace

core::Status AndroidResourceTable::loadFromApk(
    const std::filesystem::path& apkPath,
    std::shared_ptr<AndroidResourceTable>& out) {
    out.reset();
    std::vector<uint8_t> bytes;
    auto status = readApkEntry(apkPath, "resources.arsc", kMaximumResourceTableBytes, bytes);
    if (!status) return status;
    return parse(std::move(bytes), out);
}

core::Status AndroidResourceTable::parse(
    std::vector<uint8_t> bytes,
    std::shared_ptr<AndroidResourceTable>& out) {
    out.reset();
    if (bytes.size() < 12 || read16(bytes.data()) != kResTableType) {
        return invalid("Android resource table header is missing or invalid");
    }
    const uint16_t tableHeaderSize = read16(bytes.data() + 2);
    const uint32_t tableSize = read32(bytes.data() + 4);
    const uint32_t packageCount = read32(bytes.data() + 8);
    if (tableHeaderSize < 12 || tableSize < tableHeaderSize || tableSize != bytes.size() ||
        packageCount == 0 || packageCount > 256) {
        return invalid("Android resource table bounds/package count are invalid");
    }

    auto table = std::make_shared<AndroidResourceTable>();
    table->bytes_ = std::move(bytes);
    const auto data = std::span<const uint8_t>(table->bytes_);

    size_t cursor = tableHeaderSize;
    StringPool valuePool;
    bool haveValuePool = false;
    uint32_t packagesSeen = 0;

    while (cursor < data.size()) {
        if (!rangeWithin(cursor, 8, data.size())) {
            return invalid("Android resource table chunk header is truncated");
        }
        const uint16_t type = read16(data.data() + cursor);
        const uint16_t headerSize = read16(data.data() + cursor + 2);
        const uint32_t chunkSize = read32(data.data() + cursor + 4);
        if (headerSize < 8 || chunkSize < headerSize ||
            !rangeWithin(cursor, chunkSize, data.size())) {
            return invalid("Android resource table chunk bounds are invalid");
        }

        if (type == kResStringPoolType && !haveValuePool) {
            auto status = valuePool.parse(data, cursor);
            if (!status) return status;
            status = collectStringPool(valuePool, table->valueStrings_);
            if (!status) return status;
            haveValuePool = true;
        } else if (type == kResTablePackageType) {
            ++packagesSeen;
            if (headerSize < 284) return invalid("Android ResTable_package header is too small");
            const uint8_t* package = data.data() + cursor;
            const uint32_t packageID32 = read32(package + 8);
            if (packageID32 == 0 || packageID32 > 0xffu) {
                return invalid("Android resource package ID is invalid");
            }
            const uint8_t packageID = static_cast<uint8_t>(packageID32);
            const std::string packageName = decodePackageName(package, headerSize);
            const uint32_t typeStringsOffset = read32(package + 268);
            const uint32_t keyStringsOffset = read32(package + 276);
            const uint32_t typeIDOffset = headerSize >= 288 ? read32(package + 284) : 0;
            if (typeStringsOffset >= chunkSize || keyStringsOffset >= chunkSize) {
                return invalid("Android resource package string-pool offset is invalid");
            }

            StringPool typeStrings;
            StringPool keyStrings;
            auto status = typeStrings.parse(data, cursor + typeStringsOffset);
            if (!status) return status;
            status = keyStrings.parse(data, cursor + keyStringsOffset);
            if (!status) return status;

            size_t child = cursor + headerSize;
            const size_t packageEnd = cursor + chunkSize;
            while (child < packageEnd) {
                if (!rangeWithin(child, 8, packageEnd)) {
                    return invalid("Android resource package child header is truncated");
                }
                const uint16_t childType = read16(data.data() + child);
                const uint16_t childHeader = read16(data.data() + child + 2);
                const uint32_t childSize = read32(data.data() + child + 4);
                if (childHeader < 8 || childSize < childHeader ||
                    !rangeWithin(child, childSize, packageEnd)) {
                    return invalid("Android resource package child bounds are invalid");
                }

                if (childType == kResTableTypeType) {
                    if (childHeader < 24) return invalid("Android ResTable_type header is too small");
                    const uint8_t rawTypeID = data[child + 8];
                    const uint8_t flags = data[child + 9];
                    const uint32_t entryCount = read32(data.data() + child + 12);
                    const uint32_t entriesStart = read32(data.data() + child + 16);
                    const uint64_t adjustedType = static_cast<uint64_t>(rawTypeID) + typeIDOffset;
                    if (rawTypeID == 0 || adjustedType == 0 || adjustedType > 0xffu ||
                        entriesStart < childHeader || entriesStart > childSize) {
                        return invalid("Android ResTable_type identity/entry start is invalid");
                    }
                    const auto typeName = typeStrings.get(rawTypeID - 1u);
                    if (!typeName) return invalid("Android resource type name index is invalid");
                    const bool isDefault = defaultConfiguration(data, child, childHeader);

                    auto addEntry = [&](uint32_t entryIndex, uint32_t relativeOffset) -> core::Status {
                        if (relativeOffset > childSize - entriesStart) {
                            return invalid("Android resource entry offset is outside type chunk");
                        }
                        const size_t entryOffset = child + entriesStart + relativeOffset;
                        if (!rangeWithin(entryOffset, 8, child + childSize)) {
                            return invalid("Android resource entry header is truncated");
                        }
                        const uint16_t entrySize = read16(data.data() + entryOffset);
                        const uint16_t entryFlags = read16(data.data() + entryOffset + 2);
                        const uint32_t keyIndex = read32(data.data() + entryOffset + 4);
                        if (entrySize < 8 || !rangeWithin(entryOffset, entrySize, child + childSize)) {
                            return invalid("Android resource entry size is invalid");
                        }
                        const auto entryName = keyStrings.get(keyIndex);
                        if (!entryName) return invalid("Android resource key index is invalid");
                        const uint32_t resourceID = (static_cast<uint32_t>(packageID) << 24u) |
                                                    (static_cast<uint32_t>(adjustedType) << 16u) |
                                                    (entryIndex & 0xffffu);
                        if ((entryFlags & kEntryFlagComplex) != 0) {
                            if (entrySize < 16u || !rangeWithin(entryOffset, entrySize, child + childSize))
                                return invalid("Android complex resource entry header is invalid");
                            const uint32_t parentResourceID = read32(data.data() + entryOffset + 8u);
                            const uint32_t mapCount = read32(data.data() + entryOffset + 12u);
                            const size_t mapsOffset = entryOffset + entrySize;
                            const uint64_t mapBytes64 = static_cast<uint64_t>(mapCount) * 12ull;
                            if (mapBytes64 > std::numeric_limits<size_t>::max() ||
                                !rangeWithin(mapsOffset, static_cast<size_t>(mapBytes64), child + childSize))
                                return invalid("Android complex resource map exceeds type chunk");
                            StoredBag bag;
                            bag.parentResourceID = parentResourceID;
                            bag.defaultConfiguration = isDefault;
                            bag.values.reserve(mapCount);
                            for (uint32_t mapIndex = 0; mapIndex < mapCount; ++mapIndex) {
                                const size_t mapOffset = mapsOffset + static_cast<size_t>(mapIndex) * 12u;
                                const uint32_t nameResourceID = read32(data.data() + mapOffset);
                                if (read16(data.data() + mapOffset + 4u) < 8u)
                                    return invalid("Android complex resource map value is truncated");
                                AndroidResourceValue mapValue;
                                mapValue.dataType = data[mapOffset + 7u];
                                mapValue.data = read32(data.data() + mapOffset + 8u);
                                bag.values.insert_or_assign(nameResourceID, mapValue);
                            }
                            auto foundBag = table->bags_.find(resourceID);
                            if (foundBag == table->bags_.end() ||
                                (!foundBag->second.defaultConfiguration && isDefault))
                                table->bags_[resourceID] = std::move(bag);
                            std::string key;
                            key.reserve(packageName.size() + typeName->size() + entryName->size() + 2u);
                            key.append(packageName); key.push_back(':'); key.append(*typeName);
                            key.push_back('/'); key.append(*entryName);
                            table->identifiers_.insert_or_assign(std::move(key), resourceID);
                            return core::Status::ok();
                        }
                        const size_t valueOffset = entryOffset + entrySize;
                        if (!rangeWithin(valueOffset, 8, child + childSize) ||
                            read16(data.data() + valueOffset) < 8) {
                            return invalid("Android resource Res_value is truncated");
                        }
                        AndroidResourceEntry entry;
                        entry.resourceID = resourceID;
                        entry.packageName = packageName;
                        entry.typeName = *typeName;
                        entry.entryName = *entryName;
                        entry.value.dataType = data[valueOffset + 3];
                        entry.value.data = read32(data.data() + valueOffset + 4);
                        auto found = table->entries_.find(entry.resourceID);
                        if (found == table->entries_.end() ||
                            (!found->second.defaultConfiguration && isDefault)) {
                            table->entries_[entry.resourceID] = StoredEntry{std::move(entry), isDefault};
                        }
                        return core::Status::ok();
                    };

                    const size_t indexBase = child + childHeader;
                    if ((flags & kTypeFlagSparse) != 0) {
                        const uint64_t bytesNeeded = static_cast<uint64_t>(entryCount) * 4ull;
                        if (bytesNeeded > std::numeric_limits<size_t>::max() ||
                            !rangeWithin(indexBase, static_cast<size_t>(bytesNeeded), child + entriesStart)) {
                            return invalid("Android sparse resource entry table is truncated");
                        }
                        for (uint32_t index = 0; index < entryCount; ++index) {
                            const uint16_t entryIndex = read16(data.data() + indexBase + index * 4u);
                            const uint16_t offset16 = read16(data.data() + indexBase + index * 4u + 2u);
                            status = addEntry(entryIndex, static_cast<uint32_t>(offset16) * 4u);
                            if (!status) return status;
                        }
                    } else if ((flags & kTypeFlagOffset16) != 0) {
                        const uint64_t bytesNeeded = static_cast<uint64_t>(entryCount) * 2ull;
                        if (bytesNeeded > std::numeric_limits<size_t>::max() ||
                            !rangeWithin(indexBase, static_cast<size_t>(bytesNeeded), child + entriesStart)) {
                            return invalid("Android 16-bit resource entry table is truncated");
                        }
                        for (uint32_t index = 0; index < entryCount; ++index) {
                            const uint16_t offset16 = read16(data.data() + indexBase + index * 2u);
                            if (offset16 == kNoEntry16) continue;
                            status = addEntry(index, static_cast<uint32_t>(offset16) * 4u);
                            if (!status) return status;
                        }
                    } else {
                        const uint64_t bytesNeeded = static_cast<uint64_t>(entryCount) * 4ull;
                        if (bytesNeeded > std::numeric_limits<size_t>::max() ||
                            !rangeWithin(indexBase, static_cast<size_t>(bytesNeeded), child + entriesStart)) {
                            return invalid("Android resource entry offset table is truncated");
                        }
                        for (uint32_t index = 0; index < entryCount; ++index) {
                            const uint32_t offset = read32(data.data() + indexBase + index * 4u);
                            if (offset == kNoEntry32) continue;
                            status = addEntry(index, offset);
                            if (!status) return status;
                        }
                    }
                } else if (childType != kResStringPoolType &&
                           childType != kResTableTypeSpecType) {
                    // Unknown future chunks are skipped by size, matching AOSP's
                    // chunked forward-compatible wire layout.
                }
                child += childSize;
            }
            if (child != packageEnd) return invalid("Android resource package child chunks do not tile package");
        }
        cursor += chunkSize;
    }

    if (cursor != data.size() || !haveValuePool || packagesSeen != packageCount) {
        return invalid("Android resource table chunk/package structure is inconsistent");
    }
    table->identifiers_.reserve(table->entries_.size());
    for (const auto& [resourceID, stored] : table->entries_) {
        const auto& entry = stored.entry;
        std::string key;
        key.reserve(entry.packageName.size() + entry.typeName.size() + entry.entryName.size() + 2u);
        key.append(entry.packageName);
        key.push_back(':');
        key.append(entry.typeName);
        key.push_back('/');
        key.append(entry.entryName);
        table->identifiers_.insert_or_assign(std::move(key), resourceID);
    }
    out = std::move(table);
    return core::Status::ok();
}


uint32_t AndroidResourceTable::identifier(std::string_view name,
                                          std::string_view defaultType,
                                          std::string_view defaultPackage) const noexcept {
    if (name.empty()) return 0;

    std::string_view package = defaultPackage;
    std::string_view type = defaultType;
    std::string_view entry = name;

    const size_t colon = name.find(':');
    const size_t slash = name.find('/');
    if (colon != std::string_view::npos && (slash == std::string_view::npos || colon < slash)) {
        package = name.substr(0, colon);
        entry = name.substr(colon + 1u);
    }
    const size_t entrySlash = entry.find('/');
    if (entrySlash != std::string_view::npos) {
        type = entry.substr(0, entrySlash);
        entry = entry.substr(entrySlash + 1u);
    }
    if (package.empty() || type.empty() || entry.empty()) return 0;

    std::string key;
    key.reserve(package.size() + type.size() + entry.size() + 2u);
    key.append(package);
    key.push_back(':');
    key.append(type);
    key.push_back('/');
    key.append(entry);
    const auto found = identifiers_.find(key);
    return found == identifiers_.end() ? 0u : found->second;
}
core::Status AndroidResourceTable::lookup(uint32_t resourceID, AndroidResourceEntry& out) const {
    out = {};
    const auto found = entries_.find(resourceID);
    if (found == entries_.end())
        return notFound("Android resource ID " + describeResourceID(resourceID, identifiers_) +
                        " is not present in table");
    out = found->second.entry;
    return core::Status::ok();
}

core::Status AndroidResourceTable::resolveValue(uint32_t resourceID,
                                                AndroidResourceValue& out,
                                                uint32_t maximumDepth) const {
    out = {};
    if (maximumDepth == 0) {
        return core::Status::error(core::StatusCode::ResourceExhausted,
                                   "Android resource reference depth exceeded limit");
    }
    AndroidResourceEntry entry;
    auto status = lookup(resourceID, entry);
    if (!status) return status;
    if (entry.value.dataType == kTypeReference && entry.value.data != 0) {
        if (entry.value.data == resourceID) return invalid("Android resource contains a self reference");
        return resolveValue(entry.value.data, out, maximumDepth - 1u);
    }
    out = entry.value;
    return core::Status::ok();
}

core::Status AndroidResourceTable::resolveBagValue(uint32_t resourceID,
                                                   uint32_t attributeResourceID,
                                                   AndroidResourceValue& out,
                                                   uint32_t maximumDepth) const {
    out = {};
    if (maximumDepth == 0)
        return core::Status::error(core::StatusCode::ResourceExhausted,
                                   "Android resource bag inheritance exceeded limit");
    const auto found = bags_.find(resourceID);
    if (found == bags_.end()) return notFound("Android resource ID is not a bag");
    if (const auto value = found->second.values.find(attributeResourceID);
        value != found->second.values.end()) {
        out = value->second;
        return core::Status::ok();
    }
    if (found->second.parentResourceID == 0)
        return notFound("Android resource bag does not define requested attribute");
    if (found->second.parentResourceID == resourceID)
        return invalid("Android resource bag directly inherits from itself");
    return resolveBagValue(found->second.parentResourceID, attributeResourceID, out, maximumDepth - 1u);
}

core::Status AndroidResourceTable::resolveStringValue(
    const AndroidResourceValue& value, std::string& out) const {
    out.clear();
    if (value.dataType != kTypeString || value.data >= valueStrings_.size()) {
        return core::Status::error(core::StatusCode::InvalidArgument,
                                   "Android resource is not a valid string-pool value");
    }
    out = valueStrings_[value.data];
    return core::Status::ok();
}

core::Status AndroidResourceTable::resolveString(uint32_t resourceID, std::string& out) const {
    AndroidResourceValue value;
    auto status = resolveValue(resourceID, value);
    if (!status) return status;
    return resolveStringValue(value, out);
}

core::Status AndroidResourceTable::resolveFilePath(uint32_t resourceID, std::string& out) const {
    auto status = resolveString(resourceID, out);
    if (!status) return status;
    if (!out.starts_with("res/") || out.find("..") != std::string::npos ||
        out.find('\\') != std::string::npos) {
        out.clear();
        return invalid("Android file resource path is not a safe APK resource member");
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
