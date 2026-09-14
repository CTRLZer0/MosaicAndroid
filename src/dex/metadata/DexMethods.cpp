#include "DexMetadataInternal.h"
#include <mosaicandroid/dex/DexFile.h>
#include <limits>
namespace mosaic::android {
using namespace dex_metadata_detail;
namespace {
core::Status methodIdentity(std::span<const uint8_t> dex,
                            uint32_t methodIndex,
                            uint32_t expectedClassIndex,
                            std::string& classDescriptor,
                            std::string& name,
                            std::string& prototype) {
    const uint32_t methodOffset = read32(dex.data() + kMethodIdsOffsetOffset);
    const size_t itemOffset = static_cast<size_t>(methodOffset) +
                              static_cast<size_t>(methodIndex) * 8u;
    const uint16_t classIndex = rangeWithin(itemOffset, 2, dex.size())
        ? read16(dex.data() + itemOffset) : 0xffffu;
    if (classIndex != expectedClassIndex) {
        return invalid("DEX class_data references a method owned by another class");
    }

    DexMethodReference reference;
    auto status = methodReferenceValidated(dex, methodIndex, reference);
    if (!status) return status;
    classDescriptor = std::move(reference.classDescriptor);
    name = std::move(reference.name);
    prototype = std::move(reference.prototypeDescriptor);
    return core::Status::ok();
}

core::Status skipEncodedFields(std::span<const uint8_t> dex,
                               size_t& cursor,
                               size_t dataEnd,
                               uint32_t count) {
    const uint32_t fieldCount = read32(dex.data() + kFieldIdsSizeOffset);
    uint64_t currentIndex = 0;
    for (uint32_t index = 0; index < count; ++index) {
        uint32_t difference = 0;
        uint32_t accessFlags = 0;
        if (!readUleb128(dex, cursor, dataEnd, difference) ||
            !readUleb128(dex, cursor, dataEnd, accessFlags)) {
            return invalid("DEX encoded_field list is truncated or malformed");
        }
        (void)accessFlags;
        if (currentIndex > std::numeric_limits<uint64_t>::max() - difference) {
            return invalid("DEX encoded_field cumulative index overflows");
        }
        currentIndex += difference;
        if (currentIndex >= fieldCount) {
            return invalid("DEX encoded_field index exceeds field_ids");
        }
    }
    return core::Status::ok();
}

core::Status scanEncodedMethods(std::span<const uint8_t> dex,
                                size_t& cursor,
                                size_t dataEnd,
                                uint32_t count,
                                uint32_t expectedClassIndex,
                                bool direct,
                                std::string_view wantedName,
                                std::string_view wantedPrototype,
                                DexMethodDefinition& out,
                                bool& found) {
    uint64_t currentIndex = 0;
    const uint32_t methodCount = read32(dex.data() + kMethodIdsSizeOffset);
    for (uint32_t index = 0; index < count; ++index) {
        uint32_t difference = 0;
        uint32_t accessFlags = 0;
        uint32_t codeOffset = 0;
        if (!readUleb128(dex, cursor, dataEnd, difference) ||
            !readUleb128(dex, cursor, dataEnd, accessFlags) ||
            !readUleb128(dex, cursor, dataEnd, codeOffset)) {
            return invalid("DEX encoded_method list is truncated or malformed");
        }
        if (currentIndex > std::numeric_limits<uint64_t>::max() - difference) {
            return invalid("DEX encoded_method cumulative index overflows");
        }
        currentIndex += difference;
        if (currentIndex >= methodCount) {
            return invalid("DEX encoded_method index exceeds method_ids");
        }
        if (codeOffset != 0) {
            size_t ignoredEnd = 0;
            if ((codeOffset & 3u) != 0 || !dataRange(dex, codeOffset, 16, ignoredEnd)) {
                return invalid("DEX encoded_method code_off is outside the data section");
            }
        }

        std::string classDescriptor;
        std::string name;
        std::string prototype;
        auto status = methodIdentity(dex, static_cast<uint32_t>(currentIndex),
                                     expectedClassIndex,
                                     classDescriptor, name, prototype);
        if (!status) return status;
        if (!found && name == wantedName && prototype == wantedPrototype) {
            DexMethodDefinition method;
            method.methodIndex = static_cast<uint32_t>(currentIndex);
            method.accessFlags = accessFlags;
            method.codeOffset = codeOffset;
            method.direct = direct;
            method.classDescriptor = std::move(classDescriptor);
            method.name = std::move(name);
            method.prototypeDescriptor = std::move(prototype);
            out = std::move(method);
            found = true;
        }
    }
    return core::Status::ok();
}

core::Status collectEncodedMethods(std::span<const uint8_t> dex,
                                   size_t& cursor,
                                   size_t dataEnd,
                                   uint32_t count,
                                   uint32_t expectedClassIndex,
                                   bool direct,
                                   std::vector<DexMethodDefinition>& out) {
    uint64_t currentIndex = 0;
    const uint32_t methodCount = read32(dex.data() + kMethodIdsSizeOffset);
    for (uint32_t index = 0; index < count; ++index) {
        uint32_t difference = 0;
        uint32_t accessFlags = 0;
        uint32_t codeOffset = 0;
        if (!readUleb128(dex, cursor, dataEnd, difference) ||
            !readUleb128(dex, cursor, dataEnd, accessFlags) ||
            !readUleb128(dex, cursor, dataEnd, codeOffset)) {
            return invalid("DEX encoded_method list is truncated or malformed");
        }
        if (currentIndex > std::numeric_limits<uint64_t>::max() - difference)
            return invalid("DEX encoded_method cumulative index overflows");
        currentIndex += difference;
        if (currentIndex >= methodCount)
            return invalid("DEX encoded_method index exceeds method_ids");
        if (codeOffset != 0) {
            size_t ignoredEnd = 0;
            if ((codeOffset & 3u) != 0 || !dataRange(dex, codeOffset, 16, ignoredEnd))
                return invalid("DEX encoded_method code_off is outside the data section");
        }

        std::string classDescriptor;
        std::string name;
        std::string prototype;
        auto status = methodIdentity(dex, static_cast<uint32_t>(currentIndex),
                                     expectedClassIndex, classDescriptor, name, prototype);
        if (!status) return status;

        DexMethodDefinition method;
        method.methodIndex = static_cast<uint32_t>(currentIndex);
        method.accessFlags = accessFlags;
        method.codeOffset = codeOffset;
        method.direct = direct;
        method.classDescriptor = std::move(classDescriptor);
        method.name = std::move(name);
        method.prototypeDescriptor = std::move(prototype);
        out.push_back(std::move(method));
    }
    for (const auto& method : out) {
        if (method.classDescriptor.empty()) return invalid("DEX declared method has no owner");
    }
    return core::Status::ok();
}


}  // namespace

core::Status findDexDefinedMethod(std::span<const uint8_t> dex,
                                  std::string_view classDescriptor,
                                  std::string_view methodName,
                                  std::string_view prototypeDescriptor,
                                  DexMethodDefinition& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    if (classDescriptor.empty() || methodName.empty() || prototypeDescriptor.empty()) {
        return invalid("DEX method lookup requires class, name and prototype");
    }

    DexClassDefinition klass;
    status = classDefinitionValidated(dex, classDescriptor, klass);
    if (!status) return status;
    if (klass.classDataOffset == 0) return notFound("DEX class contains no encoded methods");

    size_t dataEnd = 0;
    if (!dataRange(dex, klass.classDataOffset, 1, dataEnd)) {
        return invalid("DEX class_data offset is outside the data section");
    }
    size_t cursor = klass.classDataOffset;
    uint32_t staticFieldCount = 0;
    uint32_t instanceFieldCount = 0;
    uint32_t directMethodCount = 0;
    uint32_t virtualMethodCount = 0;
    if (!readUleb128(dex, cursor, dataEnd, staticFieldCount) ||
        !readUleb128(dex, cursor, dataEnd, instanceFieldCount) ||
        !readUleb128(dex, cursor, dataEnd, directMethodCount) ||
        !readUleb128(dex, cursor, dataEnd, virtualMethodCount)) {
        return invalid("DEX class_data header is truncated or malformed");
    }

    status = skipEncodedFields(dex, cursor, dataEnd, staticFieldCount);
    if (!status) return status;
    status = skipEncodedFields(dex, cursor, dataEnd, instanceFieldCount);
    if (!status) return status;

    bool found = false;
    status = scanEncodedMethods(dex, cursor, dataEnd, directMethodCount, klass.classIndex, true,
                                methodName, prototypeDescriptor, out, found);
    if (!status) return status;
    status = scanEncodedMethods(dex, cursor, dataEnd, virtualMethodCount, klass.classIndex, false,
                                methodName, prototypeDescriptor, out, found);
    if (!status) return status;
    if (!found) return notFound("DEX defined method was not found");
    return core::Status::ok();
}

core::Status enumerateDexDefinedMethods(std::span<const uint8_t> dex,
                                        std::string_view classDescriptor,
                                        std::vector<DexMethodDefinition>& out) {
    out.clear();
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    if (classDescriptor.empty()) return invalid("DEX method enumeration requires a class descriptor");

    DexClassDefinition klass;
    status = classDefinitionValidated(dex, classDescriptor, klass);
    if (!status) return status;
    if (klass.classDataOffset == 0) return core::Status::ok();

    size_t dataEnd = 0;
    if (!dataRange(dex, klass.classDataOffset, 1, dataEnd))
        return invalid("DEX class_data offset is outside the data section");

    size_t cursor = klass.classDataOffset;
    uint32_t staticFieldCount = 0;
    uint32_t instanceFieldCount = 0;
    uint32_t directMethodCount = 0;
    uint32_t virtualMethodCount = 0;
    if (!readUleb128(dex, cursor, dataEnd, staticFieldCount) ||
        !readUleb128(dex, cursor, dataEnd, instanceFieldCount) ||
        !readUleb128(dex, cursor, dataEnd, directMethodCount) ||
        !readUleb128(dex, cursor, dataEnd, virtualMethodCount))
        return invalid("DEX class_data header is truncated or malformed");

    status = skipEncodedFields(dex, cursor, dataEnd, staticFieldCount);
    if (!status) return status;
    status = skipEncodedFields(dex, cursor, dataEnd, instanceFieldCount);
    if (!status) return status;

    out.reserve(static_cast<size_t>(directMethodCount) + virtualMethodCount);
    status = collectEncodedMethods(dex, cursor, dataEnd, directMethodCount,
                                   klass.classIndex, true, out);
    if (!status) return status;
    return collectEncodedMethods(dex, cursor, dataEnd, virtualMethodCount,
                                 klass.classIndex, false, out);
}


}  // namespace mosaic::android
