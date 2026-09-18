/*
 * MosaicAndroid — per-DEX lookup index.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Class and method resolution used to re-parse the DEX tables on every call: profiling a
 * Markor session showed descriptor decoding (readTypeDescriptor/readDexString) and
 * classDefinitionValidated dominating the profile, because each virtual dispatch walked the
 * class_data of every candidate class again. The index parses each loaded DEX once and turns
 * those walks into hash lookups, while the same validation rules still apply at build time.
 */
#include "DexIndex.h"

#include "DexMetadataInternal.h"

#include <limits>
#include <utility>

namespace mosaic::android {
using namespace dex_metadata_detail;

core::Status DexIndex::build(std::span<const uint8_t> dex,
                             std::shared_ptr<DexIndex>& out) {
    // Magic is "dex\n" read little-endian, matching the on-disk byte order.
    if (dex.size() < 112 || dex[0] != 'd' || dex[1] != 'e' || dex[2] != 'x' || dex[3] != '\n')
        return invalid("DEX index requires a validated classic DEX image");
    auto index = std::make_shared<DexIndex>();
    const uint32_t classCount = read32(dex.data() + kClassDefsSizeOffset);
    const uint32_t classOffset = read32(dex.data() + kClassDefsOffsetOffset);
    if (static_cast<uint64_t>(classOffset) + static_cast<uint64_t>(classCount) * 32u >
        dex.size())
        return invalid("DEX class_defs table lies outside the image");

    index->classes_.reserve(classCount);
    for (uint32_t classIndex = 0; classIndex < classCount; ++classIndex) {
        const size_t itemOffset = static_cast<size_t>(classOffset) +
                                  static_cast<size_t>(classIndex) * 32u;
        const uint32_t typeIndex = read32(dex.data() + itemOffset);
        std::string descriptor;
        auto status = readTypeDescriptor(dex, typeIndex, descriptor);
        if (!status) return status;
        DexClassDefinition definition;
        status = classDefinitionValidated(dex, descriptor, definition);
        if (!status) return status;
        std::vector<DexMethodDefinition> methods;
        status = enumerateDexDefinedMethods(dex, descriptor, methods);
        if (!status) return status;
        std::unordered_map<std::string, DexMethodDefinition> byName;
        byName.reserve(methods.size());
        for (auto& method : methods) {
            std::string key;
            key.reserve(method.name.size() + method.prototypeDescriptor.size() + 1);
            key.append(method.name);
            key.push_back('\0');
            key.append(method.prototypeDescriptor);
            byName.emplace(std::move(key), std::move(method));
        }
        // The stored key is reused for the method table: the local descriptor is moved into
        // the class map above and must not be read afterwards.
        auto inserted = index->classes_.emplace(descriptor, std::move(definition));
        index->methods_.emplace(inserted.first->first, std::move(byName));
    }
    out = std::move(index);
    return core::Status::ok();
}

const DexClassDefinition* DexIndex::findClass(std::string_view descriptor) const noexcept {
    const auto found = classes_.find(std::string(descriptor));
    return found == classes_.end() ? nullptr : &found->second;
}

const DexMethodDefinition* DexIndex::findMethod(std::string_view classDescriptor,
                                                std::string_view name,
                                                std::string_view prototype) const noexcept {
    const auto declared = methods_.find(std::string(classDescriptor));
    if (declared == methods_.end()) return nullptr;
    std::string key;
    key.reserve(name.size() + prototype.size() + 1);
    key.append(name);
    key.push_back('\0');
    key.append(prototype);
    const auto found = declared->second.find(key);
    return found == declared->second.end() ? nullptr : &found->second;
}

}  // namespace mosaic::android
