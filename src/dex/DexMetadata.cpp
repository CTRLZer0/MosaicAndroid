/*
 * Mosaic — DEX class/method metadata resolver implementation.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Module: parses fixed DEX metadata tables and encoded class_data with strict
 *         bounds/ULEB128 checks, exposing only the definitions needed by the
 *         Android semantic runtime.
 * AOSP references: platform/art/libdexfile/dex/dex_file.* and dex_file_types.h.
 * Changelog:
 * - 2026-08-31: resolve arbitrary method_idx identities through the shared metadata parser.
 * - 2026-08-31: constrain variable metadata to the DEX data section and validate cumulative indexes.
 * - 2026-08-31: initial class/prototype/method and multidex resolution.
 */
#include <mosaicandroid/dex/DexMetadata.h>

#include <mosaicandroid/package/ApkPackage.h>
#include <mosaicandroid/dex/DexFile.h>

#include <limits>
#include <string>
#include <utility>

namespace mosaic::android {
namespace {

constexpr uint32_t kNoIndex = 0xffffffffu;
constexpr size_t kMaximumDexBytes = 256u * 1024u * 1024u;
constexpr size_t kMaximumMetadataStringBytes = 1024u * 1024u;

constexpr size_t kStringIdsSizeOffset = 56;
constexpr size_t kStringIdsOffsetOffset = 60;
constexpr size_t kTypeIdsSizeOffset = 64;
constexpr size_t kTypeIdsOffsetOffset = 68;
constexpr size_t kProtoIdsSizeOffset = 72;
constexpr size_t kProtoIdsOffsetOffset = 76;
constexpr size_t kFieldIdsSizeOffset = 80;
constexpr size_t kFieldIdsOffsetOffset = 84;
constexpr size_t kMethodIdsSizeOffset = 88;
constexpr size_t kMethodIdsOffsetOffset = 92;
constexpr size_t kClassDefsSizeOffset = 96;
constexpr size_t kClassDefsOffsetOffset = 100;
constexpr size_t kDataSizeOffset = 104;
constexpr size_t kDataOffsetOffset = 108;

uint16_t read16(const uint8_t* bytes) noexcept {
    return static_cast<uint16_t>(bytes[0]) |
           (static_cast<uint16_t>(bytes[1]) << 8u);
}

uint32_t read32(const uint8_t* bytes) noexcept {
    return static_cast<uint32_t>(bytes[0]) |
           (static_cast<uint32_t>(bytes[1]) << 8u) |
           (static_cast<uint32_t>(bytes[2]) << 16u) |
           (static_cast<uint32_t>(bytes[3]) << 24u);
}

bool rangeWithin(size_t offset, size_t length, size_t total) noexcept {
    return offset <= total && length <= total - offset;
}

bool dataRange(std::span<const uint8_t> dex,
               uint32_t offset,
               size_t length,
               size_t& dataEnd) noexcept {
    const uint32_t dataOffset = read32(dex.data() + kDataOffsetOffset);
    const uint32_t dataSize = read32(dex.data() + kDataSizeOffset);
    if (dataOffset == 0 || dataSize == 0) return false;
    const uint64_t end64 = static_cast<uint64_t>(dataOffset) + dataSize;
    if (end64 > dex.size() || end64 > std::numeric_limits<size_t>::max()) return false;
    dataEnd = static_cast<size_t>(end64);
    return offset >= dataOffset && rangeWithin(offset, length, dataEnd);
}

core::Status invalid(std::string_view message) {
    return core::Status::error(core::StatusCode::InvalidFormat, message);
}

core::Status notFound(std::string_view message) {
    return core::Status::error(core::StatusCode::NotFound, message);
}

bool readUleb128(std::span<const uint8_t> bytes,
                 size_t& cursor,
                 size_t limit,
                 uint32_t& value) noexcept {
    if (limit > bytes.size()) return false;
    uint32_t result = 0;
    for (uint32_t index = 0; index < 5; ++index) {
        if (cursor >= limit) return false;
        const uint8_t byte = bytes[cursor++];
        if (index == 4 && (byte & 0xf0u) != 0) return false;
        result |= static_cast<uint32_t>(byte & 0x7fu) << (index * 7u);
        if ((byte & 0x80u) == 0) {
            value = result;
            return true;
        }
    }
    return false;
}

core::Status readDexString(std::span<const uint8_t> dex,
                           uint32_t stringIndex,
                           std::string& out) {
    out.clear();
    const uint32_t stringCount = read32(dex.data() + kStringIdsSizeOffset);
    const uint32_t stringOffset = read32(dex.data() + kStringIdsOffsetOffset);
    if (stringIndex >= stringCount) return invalid("DEX string index exceeds string_ids");

    const uint64_t itemOffset64 = static_cast<uint64_t>(stringOffset) +
                                  static_cast<uint64_t>(stringIndex) * 4u;
    if (itemOffset64 > std::numeric_limits<size_t>::max() ||
        !rangeWithin(static_cast<size_t>(itemOffset64), 4, dex.size())) {
        return invalid("DEX string_id item exceeds file bounds");
    }
    const uint32_t stringDataOffset = read32(dex.data() + static_cast<size_t>(itemOffset64));
    size_t dataEnd = 0;
    if (!dataRange(dex, stringDataOffset, 1, dataEnd)) {
        return invalid("DEX string_data offset is outside the data section");
    }

    size_t cursor = stringDataOffset;
    uint32_t utf16Length = 0;
    if (!readUleb128(dex, cursor, dataEnd, utf16Length)) {
        return invalid("DEX string_data has malformed UTF-16 length");
    }
    (void)utf16Length;

    const size_t begin = cursor;
    while (cursor < dataEnd && dex[cursor] != 0) {
        if (cursor - begin >= kMaximumMetadataStringBytes) {
            return core::Status::error(core::StatusCode::Unsupported,
                                       "DEX metadata string exceeds runtime limit");
        }
        ++cursor;
    }
    if (cursor >= dataEnd) return invalid("DEX string_data is not NUL terminated in data section");
    out.assign(reinterpret_cast<const char*>(dex.data() + begin), cursor - begin);
    return core::Status::ok();
}

core::Status readTypeDescriptor(std::span<const uint8_t> dex,
                                uint32_t typeIndex,
                                std::string& out) {
    const uint32_t typeCount = read32(dex.data() + kTypeIdsSizeOffset);
    const uint32_t typeOffset = read32(dex.data() + kTypeIdsOffsetOffset);
    if (typeIndex >= typeCount) return invalid("DEX type index exceeds type_ids");

    const uint64_t itemOffset64 = static_cast<uint64_t>(typeOffset) +
                                  static_cast<uint64_t>(typeIndex) * 4u;
    if (itemOffset64 > std::numeric_limits<size_t>::max() ||
        !rangeWithin(static_cast<size_t>(itemOffset64), 4, dex.size())) {
        return invalid("DEX type_id item exceeds file bounds");
    }
    const uint32_t descriptorIndex = read32(dex.data() + static_cast<size_t>(itemOffset64));
    return readDexString(dex, descriptorIndex, out);
}

core::Status readPrototypeDescriptor(std::span<const uint8_t> dex,
                                     uint32_t protoIndex,
                                     std::string& out) {
    out.clear();
    const uint32_t protoCount = read32(dex.data() + kProtoIdsSizeOffset);
    const uint32_t protoOffset = read32(dex.data() + kProtoIdsOffsetOffset);
    if (protoIndex >= protoCount) return invalid("DEX proto index exceeds proto_ids");

    const uint64_t itemOffset64 = static_cast<uint64_t>(protoOffset) +
                                  static_cast<uint64_t>(protoIndex) * 12u;
    if (itemOffset64 > std::numeric_limits<size_t>::max() ||
        !rangeWithin(static_cast<size_t>(itemOffset64), 12, dex.size())) {
        return invalid("DEX proto_id item exceeds file bounds");
    }
    const size_t itemOffset = static_cast<size_t>(itemOffset64);
    const uint32_t returnTypeIndex = read32(dex.data() + itemOffset + 4);
    const uint32_t parametersOffset = read32(dex.data() + itemOffset + 8);

    out.push_back('(');
    if (parametersOffset != 0) {
        size_t dataEnd = 0;
        if ((parametersOffset & 3u) != 0 || !dataRange(dex, parametersOffset, 4, dataEnd)) {
            return invalid("DEX prototype type_list has invalid data-section offset");
        }
        const uint32_t parameterCount = read32(dex.data() + parametersOffset);
        const uint64_t byteCount = static_cast<uint64_t>(parameterCount) * 2u;
        if (byteCount > std::numeric_limits<size_t>::max() ||
            !rangeWithin(static_cast<size_t>(parametersOffset) + 4,
                         static_cast<size_t>(byteCount), dataEnd)) {
            return invalid("DEX prototype parameter list exceeds data section");
        }
        for (uint32_t index = 0; index < parameterCount; ++index) {
            const uint16_t typeIndex = read16(
                dex.data() + parametersOffset + 4 + static_cast<size_t>(index) * 2u);
            std::string descriptor;
            auto status = readTypeDescriptor(dex, typeIndex, descriptor);
            if (!status) return status;
            if (out.size() + descriptor.size() > kMaximumMetadataStringBytes) {
                return core::Status::error(core::StatusCode::Unsupported,
                                           "DEX prototype descriptor exceeds runtime limit");
            }
            out.append(descriptor);
        }
    }
    out.push_back(')');

    std::string returnDescriptor;
    auto status = readTypeDescriptor(dex, returnTypeIndex, returnDescriptor);
    if (!status) return status;
    if (out.size() + returnDescriptor.size() > kMaximumMetadataStringBytes) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX prototype descriptor exceeds runtime limit");
    }
    out.append(returnDescriptor);
    return core::Status::ok();
}

core::Status classDefinitionValidated(std::span<const uint8_t> dex,
                                      std::string_view descriptor,
                                      DexClassDefinition& out) {
    const uint32_t classCount = read32(dex.data() + kClassDefsSizeOffset);
    const uint32_t classOffset = read32(dex.data() + kClassDefsOffsetOffset);
    for (uint32_t index = 0; index < classCount; ++index) {
        const size_t itemOffset = static_cast<size_t>(classOffset) +
                                  static_cast<size_t>(index) * 32u;
        if (!rangeWithin(itemOffset, 32, dex.size())) {
            return invalid("DEX class_def item exceeds file bounds");
        }

        const uint32_t classIndex = read32(dex.data() + itemOffset);
        std::string candidateDescriptor;
        auto status = readTypeDescriptor(dex, classIndex, candidateDescriptor);
        if (!status) return status;
        if (candidateDescriptor != descriptor) continue;

        DexClassDefinition found;
        found.classIndex = classIndex;
        found.accessFlags = read32(dex.data() + itemOffset + 4);
        found.annotationsOffset = read32(dex.data() + itemOffset + 20);
        found.classDataOffset = read32(dex.data() + itemOffset + 24);
        found.descriptor = std::move(candidateDescriptor);

        const uint32_t superclassIndex = read32(dex.data() + itemOffset + 8);
        if (superclassIndex != kNoIndex) {
            status = readTypeDescriptor(dex, superclassIndex, found.superclassDescriptor);
            if (!status) return status;
        }

        // AOSP ClassDef::interfaces_off_ points to a TypeList: u32 size followed
        // by size u16 type_idx entries. Resolve descriptors once so reflection
        // and assignability share the same validated class metadata.
        const uint32_t interfacesOffset = read32(dex.data() + itemOffset + 12);
        if (interfacesOffset != 0) {
            size_t interfacesEnd = 0;
            if (!dataRange(dex, interfacesOffset, 4, interfacesEnd))
                return invalid("DEX interfaces type_list is outside the data section");
            const uint32_t interfaceCount = read32(dex.data() + interfacesOffset);
            if (interfaceCount > 65535u)
                return core::Status::error(core::StatusCode::Unsupported,
                                           "DEX interface list exceeds runtime safety limit");
            const size_t bytes = static_cast<size_t>(interfaceCount) * 2u;
            if (!rangeWithin(static_cast<size_t>(interfacesOffset) + 4u, bytes, interfacesEnd))
                return invalid("DEX interfaces type_list exceeds data section");
            found.interfaceDescriptors.reserve(interfaceCount);
            for (uint32_t interfaceIndex = 0; interfaceIndex < interfaceCount; ++interfaceIndex) {
                const uint16_t typeIndex = read16(dex.data() + interfacesOffset + 4u +
                                                  static_cast<size_t>(interfaceIndex) * 2u);
                std::string interfaceDescriptor;
                status = readTypeDescriptor(dex, typeIndex, interfaceDescriptor);
                if (!status) return status;
                found.interfaceDescriptors.push_back(std::move(interfaceDescriptor));
            }
        }
        if (found.classDataOffset != 0) {
            size_t dataEnd = 0;
            if (!dataRange(dex, found.classDataOffset, 1, dataEnd)) {
                return invalid("DEX class_data offset is outside the data section");
            }
        }
        out = std::move(found);
        return core::Status::ok();
    }
    return notFound("DEX class definition was not found");
}

core::Status methodReferenceValidated(std::span<const uint8_t> dex,
                                      uint32_t methodIndex,
                                      DexMethodReference& out) {
    const uint32_t methodCount = read32(dex.data() + kMethodIdsSizeOffset);
    const uint32_t methodOffset = read32(dex.data() + kMethodIdsOffsetOffset);
    if (methodIndex >= methodCount) return invalid("DEX method index exceeds method_ids");

    const size_t itemOffset = static_cast<size_t>(methodOffset) +
                              static_cast<size_t>(methodIndex) * 8u;
    if (!rangeWithin(itemOffset, 8, dex.size())) {
        return invalid("DEX method_id item exceeds file bounds");
    }

    const uint16_t classIndex = read16(dex.data() + itemOffset);
    const uint16_t protoIndex = read16(dex.data() + itemOffset + 2);
    const uint32_t nameIndex = read32(dex.data() + itemOffset + 4);

    DexMethodReference reference;
    reference.methodIndex = methodIndex;
    auto status = readTypeDescriptor(dex, classIndex, reference.classDescriptor);
    if (!status) return status;
    status = readDexString(dex, nameIndex, reference.name);
    if (!status) return status;
    status = readPrototypeDescriptor(dex, protoIndex, reference.prototypeDescriptor);
    if (!status) return status;
    out = std::move(reference);
    return core::Status::ok();
}

core::Status fieldReferenceValidated(std::span<const uint8_t> dex,
                                         uint32_t fieldIndex,
                                         DexFieldReference& out) {
    const uint32_t fieldCount = read32(dex.data() + kFieldIdsSizeOffset);
    const uint32_t fieldOffset = read32(dex.data() + kFieldIdsOffsetOffset);
    if (fieldIndex >= fieldCount) return invalid("DEX field index exceeds field_ids");
    const uint64_t item64 = static_cast<uint64_t>(fieldOffset) + static_cast<uint64_t>(fieldIndex) * 8u;
    if (item64 > std::numeric_limits<size_t>::max() ||
        !rangeWithin(static_cast<size_t>(item64), 8, dex.size())) {
        return invalid("DEX field_id item exceeds file bounds");
    }
    const size_t item = static_cast<size_t>(item64);
    DexFieldReference reference;
    reference.fieldIndex = fieldIndex;
    auto status = readTypeDescriptor(dex, read16(dex.data() + item), reference.classDescriptor);
    if (!status) return status;
    status = readTypeDescriptor(dex, read16(dex.data() + item + 2), reference.typeDescriptor);
    if (!status) return status;
    status = readDexString(dex, read32(dex.data() + item + 4), reference.name);
    if (!status) return status;
    out = std::move(reference);
    return core::Status::ok();
}

core::Status staticFieldValueValidated(std::span<const uint8_t> dex,
                                       uint32_t fieldIndex,
                                       DexStaticFieldValue& out) {
    out = {};
    DexFieldReference reference;
    auto status = fieldReferenceValidated(dex, fieldIndex, reference);
    if (!status) return status;

    const uint32_t classCount = read32(dex.data() + kClassDefsSizeOffset);
    const uint32_t classOffset = read32(dex.data() + kClassDefsOffsetOffset);
    uint32_t classDataOffset = 0;
    uint32_t staticValuesOffset = 0;
    bool classFound = false;
    for (uint32_t index = 0; index < classCount; ++index) {
        const size_t item = static_cast<size_t>(classOffset) + static_cast<size_t>(index) * 32u;
        if (!rangeWithin(item, 32, dex.size())) return invalid("DEX class_def item exceeds file bounds");
        std::string descriptor;
        status = readTypeDescriptor(dex, read32(dex.data() + item), descriptor);
        if (!status) return status;
        if (descriptor != reference.classDescriptor) continue;
        classDataOffset = read32(dex.data() + item + 24);
        staticValuesOffset = read32(dex.data() + item + 28);
        classFound = true;
        break;
    }
    if (!classFound || classDataOffset == 0) return notFound("DEX static field owner has no class_data");

    size_t dataEnd = 0;
    if (!dataRange(dex, classDataOffset, 1, dataEnd)) return invalid("DEX class_data offset is outside data section");
    size_t cursor = classDataOffset;
    uint32_t staticCount = 0, instanceCount = 0, directCount = 0, virtualCount = 0;
    if (!readUleb128(dex, cursor, dataEnd, staticCount) ||
        !readUleb128(dex, cursor, dataEnd, instanceCount) ||
        !readUleb128(dex, cursor, dataEnd, directCount) ||
        !readUleb128(dex, cursor, dataEnd, virtualCount)) {
        return invalid("DEX class_data header is malformed");
    }
    (void)instanceCount; (void)directCount; (void)virtualCount;
    uint64_t current = 0;
    uint32_t ordinal = UINT32_MAX;
    for (uint32_t index = 0; index < staticCount; ++index) {
        uint32_t diff = 0, flags = 0;
        if (!readUleb128(dex, cursor, dataEnd, diff) || !readUleb128(dex, cursor, dataEnd, flags))
            return invalid("DEX static encoded_field list is malformed");
        (void)flags;
        current += diff;
        if (current == fieldIndex) ordinal = index;
    }
    if (ordinal == UINT32_MAX) return notFound("DEX field is not an encoded static field");
    if (staticValuesOffset == 0) return core::Status::ok();
    if (!dataRange(dex, staticValuesOffset, 1, dataEnd)) return invalid("DEX static_values offset is outside data section");
    cursor = staticValuesOffset;
    uint32_t valueCount = 0;
    if (!readUleb128(dex, cursor, dataEnd, valueCount)) return invalid("DEX static_values array is malformed");
    if (ordinal >= valueCount) return core::Status::ok();
    for (uint32_t index = 0; index <= ordinal; ++index) {
        if (cursor >= dataEnd) return invalid("DEX encoded_value is truncated");
        const uint8_t header = dex[cursor++];
        const uint8_t type = header & 0x1fu;
        const uint8_t arg = header >> 5u;
        if (type == 0x1eu) { // VALUE_NULL
            if (arg != 0) return invalid("DEX null encoded_value has non-zero value_arg");
            if (index == ordinal) { out.kind = DexStaticValueKind::NullReference; out.explicitValue = true; }
            continue;
        }
        if (type == 0x1fu) { // VALUE_BOOLEAN
            if (arg > 1) return invalid("DEX boolean encoded_value is invalid");
            if (index == ordinal) { out.kind = DexStaticValueKind::Int32; out.bits = arg; out.explicitValue = true; }
            continue;
        }
        const size_t width = static_cast<size_t>(arg) + 1u;
        if (!rangeWithin(cursor, width, dataEnd)) return invalid("DEX scalar encoded_value is truncated");
        uint64_t raw = 0;
        for (size_t byte = 0; byte < width; ++byte) raw |= static_cast<uint64_t>(dex[cursor + byte]) << (byte * 8u);
        cursor += width;
        if (index != ordinal) continue;
        out.explicitValue = true;
        switch (type) {
            case 0x00: case 0x02: case 0x04: { // byte, short, int
                const uint32_t bits = static_cast<uint32_t>(width * 8u);
                if (bits < 32 && (raw & (uint64_t{1} << (bits - 1u)))) raw |= (~uint64_t{0}) << bits;
                out.kind = DexStaticValueKind::Int32; out.bits = static_cast<uint32_t>(raw); break;
            }
            case 0x03: out.kind = DexStaticValueKind::Int32; out.bits = static_cast<uint32_t>(raw); break; // char
            case 0x06: { // long, signed extension
                const uint32_t bits = static_cast<uint32_t>(width * 8u);
                if (bits < 64 && (raw & (uint64_t{1} << (bits - 1u)))) raw |= (~uint64_t{0}) << bits;
                out.kind = DexStaticValueKind::Wide64; out.bits = raw; break;
            }
            case 0x10: { // float, right-zero-extended to 32 bits
                out.kind = DexStaticValueKind::Int32; out.bits = static_cast<uint32_t>(raw << ((4u - width) * 8u)); break;
            }
            case 0x11: { // double, right-zero-extended to 64 bits
                out.kind = DexStaticValueKind::Wide64; out.bits = raw << ((8u - width) * 8u); break;
            }
            case 0x17: out.kind = DexStaticValueKind::StringIndex; out.bits = raw; break;
            default: return core::Status::error(core::StatusCode::Unsupported,
                                                "DEX static encoded_value type is not supported yet");
        }
    }
    return core::Status::ok();
}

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

uint64_t readEncodedUnsigned(std::span<const uint8_t> dex, size_t& cursor,
                             size_t limit, uint32_t byteCount, bool& ok) {
    ok = false;
    if (byteCount == 0 || byteCount > 8 || cursor > limit || byteCount > limit - cursor) return 0;
    uint64_t value = 0;
    for (uint32_t index = 0; index < byteCount; ++index)
        value |= static_cast<uint64_t>(dex[cursor++]) << (index * 8u);
    ok = true;
    return value;
}

core::Status skipEncodedValue(std::span<const uint8_t> dex, size_t& cursor,
                              size_t limit, uint32_t depth);

core::Status skipEncodedAnnotation(std::span<const uint8_t> dex, size_t& cursor,
                                   size_t limit, uint32_t depth) {
    if (depth > 64u) return core::Status::error(core::StatusCode::Unsupported,
                                                "DEX annotation nesting exceeds safety limit");
    uint32_t typeIndex = 0, elementCount = 0;
    if (!readUleb128(dex, cursor, limit, typeIndex) || !readUleb128(dex, cursor, limit, elementCount))
        return invalid("DEX encoded_annotation header is malformed");
    (void)typeIndex;
    if (elementCount > 65535u) return core::Status::error(core::StatusCode::Unsupported,
                                                          "DEX annotation element count exceeds safety limit");
    for (uint32_t index = 0; index < elementCount; ++index) {
        uint32_t nameIndex = 0;
        if (!readUleb128(dex, cursor, limit, nameIndex))
            return invalid("DEX annotation element name index is malformed");
        (void)nameIndex;
        auto status = skipEncodedValue(dex, cursor, limit, depth + 1u);
        if (!status) return status;
    }
    return core::Status::ok();
}

core::Status skipEncodedValue(std::span<const uint8_t> dex, size_t& cursor,
                              size_t limit, uint32_t depth) {
    if (cursor >= limit) return invalid("DEX encoded_value is truncated");
    const uint8_t header = dex[cursor++];
    const uint8_t type = header & 0x1fu;
    const uint8_t arg = header >> 5u;
    if (type == 0x1cu) {  // VALUE_ARRAY
        if (arg != 0) return invalid("DEX annotation array encoded_value has non-zero value_arg");
        uint32_t count = 0;
        if (!readUleb128(dex, cursor, limit, count)) return invalid("DEX annotation array size is malformed");
        if (count > 65535u) return core::Status::error(core::StatusCode::Unsupported,
                                                       "DEX annotation array exceeds safety limit");
        for (uint32_t i = 0; i < count; ++i) {
            auto status = skipEncodedValue(dex, cursor, limit, depth + 1u);
            if (!status) return status;
        }
        return core::Status::ok();
    }
    if (type == 0x1du) {  // VALUE_ANNOTATION
        if (arg != 0) return invalid("DEX nested annotation encoded_value has non-zero value_arg");
        return skipEncodedAnnotation(dex, cursor, limit, depth + 1u);
    }
    if (type == 0x1eu) return arg == 0 ? core::Status::ok() : invalid("DEX VALUE_NULL has non-zero value_arg");
    if (type == 0x1fu) return arg <= 1 ? core::Status::ok() : invalid("DEX VALUE_BOOLEAN has invalid value_arg");
    const uint32_t byteCount = static_cast<uint32_t>(arg) + 1u;
    if (byteCount > 8u || cursor > limit || byteCount > limit - cursor)
        return invalid("DEX scalar encoded_value exceeds annotation bounds");
    cursor += byteCount;
    return core::Status::ok();
}

core::Status parseAnnotationItem(std::span<const uint8_t> dex, uint32_t offset,
                                 DexAnnotation& out) {
    out = {};
    size_t dataEnd = 0;
    if (!dataRange(dex, offset, 1, dataEnd)) return invalid("DEX annotation_item is outside data section");
    size_t cursor = offset;
    out.visibility = dex[cursor++];
    uint32_t typeIndex = 0, elementCount = 0;
    if (!readUleb128(dex, cursor, dataEnd, typeIndex) || !readUleb128(dex, cursor, dataEnd, elementCount))
        return invalid("DEX annotation_item encoded_annotation header is malformed");
    auto status = readTypeDescriptor(dex, typeIndex, out.typeDescriptor);
    if (!status) return status;
    if (elementCount > 65535u) return core::Status::error(core::StatusCode::Unsupported,
                                                          "DEX annotation element count exceeds safety limit");
    out.elements.reserve(elementCount);
    for (uint32_t index = 0; index < elementCount; ++index) {
        uint32_t nameIndex = 0;
        if (!readUleb128(dex, cursor, dataEnd, nameIndex))
            return invalid("DEX annotation element name index is malformed");
        DexAnnotationElement element;
        status = readDexString(dex, nameIndex, element.name);
        if (!status) return status;
        if (cursor >= dataEnd) return invalid("DEX annotation element value is truncated");
        const uint8_t header = dex[cursor++];
        const uint8_t type = header & 0x1fu;
        const uint8_t arg = header >> 5u;
        if (type == 0x1eu) {
            if (arg != 0) return invalid("DEX VALUE_NULL has non-zero value_arg");
            element.value = {DexAnnotationValueKind::NullReference, 0};
        } else if (type == 0x1fu) {
            if (arg > 1) return invalid("DEX VALUE_BOOLEAN has invalid value_arg");
            element.value = {DexAnnotationValueKind::Boolean, arg};
        } else if (type == 0x1cu || type == 0x1du) {
            return core::Status::error(core::StatusCode::Unsupported,
                                       "nested/array annotation elements are not materialized yet");
        } else {
            bool ok = false;
            const uint64_t bits = readEncodedUnsigned(dex, cursor, dataEnd, static_cast<uint32_t>(arg) + 1u, ok);
            if (!ok) return invalid("DEX annotation scalar value exceeds bounds");
            DexAnnotationValueKind kind;
            switch (type) {
                case 0x00: kind = DexAnnotationValueKind::Byte; break;
                case 0x02: kind = DexAnnotationValueKind::Short; break;
                case 0x03: kind = DexAnnotationValueKind::Char; break;
                case 0x04: kind = DexAnnotationValueKind::Int; break;
                case 0x06: kind = DexAnnotationValueKind::Long; break;
                case 0x10: kind = DexAnnotationValueKind::Float; break;
                case 0x11: kind = DexAnnotationValueKind::Double; break;
                case 0x17: kind = DexAnnotationValueKind::StringIndex; break;
                case 0x18: kind = DexAnnotationValueKind::TypeIndex; break;
                case 0x19: kind = DexAnnotationValueKind::FieldIndex; break;
                case 0x1a: kind = DexAnnotationValueKind::MethodIndex; break;
                case 0x1b: kind = DexAnnotationValueKind::EnumFieldIndex; break;
                default: return core::Status::error(core::StatusCode::Unsupported,
                                                     "DEX annotation encoded_value type is not supported yet");
            }
            element.value = {kind, bits};
        }
        out.elements.push_back(std::move(element));
    }
    return core::Status::ok();
}

}  // namespace

core::Status makeDexTypeDescriptor(std::string_view javaName,
                                   std::string& out) {
    out.clear();
    if (javaName.empty()) return invalid("Android class name is empty");
    if (javaName.find('\0') != std::string_view::npos) {
        return invalid("Android class name contains NUL");
    }

    const auto primitive = [](char value) noexcept {
        constexpr std::string_view primitives = "VZBSCIJFD";
        return primitives.find(value) != std::string_view::npos;
    };
    if (javaName.size() == 1 && primitive(javaName.front())) {
        out.assign(javaName);
        return core::Status::ok();
    }
    if (javaName.front() == '[') {
        if (javaName.size() < 2) return invalid("DEX array descriptor is incomplete");
        out.assign(javaName);
        return core::Status::ok();
    }
    if (javaName.front() == 'L') {
        if (javaName.size() < 3 || javaName.back() != ';') {
            return invalid("DEX object descriptor is malformed");
        }
        out.assign(javaName);
        return core::Status::ok();
    }
    if (javaName.front() == '.' || javaName.front() == '/' ||
        javaName.back() == '.' || javaName.back() == '/' ||
        javaName.find(';') != std::string_view::npos ||
        javaName.find('[') != std::string_view::npos) {
        return invalid("Android binary class name is malformed");
    }

    out.reserve(javaName.size() + 2);
    out.push_back('L');
    char previous = 0;
    for (char character : javaName) {
        if ((character == '.' || character == '/') &&
            (previous == '.' || previous == '/')) {
            out.clear();
            return invalid("Android binary class name contains an empty segment");
        }
        out.push_back(character == '.' ? '/' : character);
        previous = character;
    }
    out.push_back(';');
    return core::Status::ok();
}

core::Status resolveDexMethodReference(std::span<const uint8_t> dex,
                                       uint32_t methodIndex,
                                       DexMethodReference& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    return methodReferenceValidated(dex, methodIndex, out);
}

core::Status resolveDexFieldReference(std::span<const uint8_t> dex,
                                      uint32_t fieldIndex,
                                      DexFieldReference& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    return fieldReferenceValidated(dex, fieldIndex, out);
}

core::Status resolveDexStaticFieldValue(std::span<const uint8_t> dex,
                                        uint32_t fieldIndex,
                                        DexStaticFieldValue& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    return staticFieldValueValidated(dex, fieldIndex, out);
}

core::Status findDexClassDefinition(std::span<const uint8_t> dex,
                                    std::string_view classDescriptor,
                                    DexClassDefinition& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    if (classDescriptor.empty()) return invalid("DEX class descriptor lookup is empty");
    return classDefinitionValidated(dex, classDescriptor, out);
}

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

core::Status findDexMethodAnnotation(std::span<const uint8_t> dex,
                                     uint32_t methodIndex,
                                     std::string_view annotationTypeDescriptor,
                                     DexAnnotation& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    DexMethodReference method;
    status = methodReferenceValidated(dex, methodIndex, method);
    if (!status) return status;
    DexClassDefinition klass;
    status = classDefinitionValidated(dex, method.classDescriptor, klass);
    if (!status) return status;
    if (klass.annotationsOffset == 0) return notFound("DEX method has no annotations directory");

    size_t dataEnd = 0;
    if (!dataRange(dex, klass.annotationsOffset, 16, dataEnd))
        return invalid("DEX annotations_directory_item is outside data section");
    const uint8_t* directory = dex.data() + klass.annotationsOffset;
    const uint32_t fieldsSize = read32(directory + 4);
    const uint32_t methodsSize = read32(directory + 8);
    const uint32_t parametersSize = read32(directory + 12);
    const uint64_t entries = static_cast<uint64_t>(fieldsSize) + methodsSize + parametersSize;
    if (entries > (std::numeric_limits<size_t>::max() - 16u) / 8u)
        return invalid("DEX annotation directory size overflows host size");
    const size_t totalBytes = 16u + static_cast<size_t>(entries) * 8u;
    if (!rangeWithin(klass.annotationsOffset, totalBytes, dataEnd))
        return invalid("DEX annotation directory entries exceed data section");

    size_t cursor = static_cast<size_t>(klass.annotationsOffset) + 16u +
                    static_cast<size_t>(fieldsSize) * 8u;
    uint32_t annotationSetOffset = 0;
    for (uint32_t index = 0; index < methodsSize; ++index, cursor += 8u) {
        const uint32_t candidateMethod = read32(dex.data() + cursor);
        if (candidateMethod == methodIndex) {
            annotationSetOffset = read32(dex.data() + cursor + 4u);
            break;
        }
        if (candidateMethod > methodIndex) break;
    }
    if (annotationSetOffset == 0) return notFound("DEX method has no annotation set");
    if (!dataRange(dex, annotationSetOffset, 4, dataEnd))
        return invalid("DEX annotation_set_item is outside data section");
    const uint32_t count = read32(dex.data() + annotationSetOffset);
    if (count > 65535u) return core::Status::error(core::StatusCode::Unsupported,
                                                   "DEX method annotation set exceeds safety limit");
    const size_t bytes = static_cast<size_t>(count) * 4u;
    if (!rangeWithin(static_cast<size_t>(annotationSetOffset) + 4u, bytes, dataEnd))
        return invalid("DEX annotation_set_item entries exceed data section");

    for (uint32_t index = 0; index < count; ++index) {
        const uint32_t annotationOffset = read32(
            dex.data() + annotationSetOffset + 4u + static_cast<size_t>(index) * 4u);
        DexAnnotation candidate;
        status = parseAnnotationItem(dex, annotationOffset, candidate);
        if (!status) return status;
        if (candidate.typeDescriptor == annotationTypeDescriptor) {
            out = std::move(candidate);
            return core::Status::ok();
        }
    }
    return notFound("requested DEX method annotation was not found");
}

core::Status findDexDefinedMethodFromApk(const std::filesystem::path& apkPath,
                                         const std::vector<std::string>& dexEntries,
                                         std::string_view classDescriptor,
                                         std::string_view methodName,
                                         std::string_view prototypeDescriptor,
                                         DexApkMethodDefinition& out) {
    out = {};
    if (dexEntries.empty()) return invalid("multidex lookup received no DEX entries");

    for (const auto& entry : dexEntries) {
        std::vector<uint8_t> dex;
        auto status = readApkEntry(apkPath, entry, kMaximumDexBytes, dex);
        if (!status) return status;

        DexMethodDefinition method;
        status = findDexDefinedMethod(dex, classDescriptor, methodName,
                                      prototypeDescriptor, method);
        if (status) {
            out.dexEntryName = entry;
            out.method = std::move(method);
            return core::Status::ok();
        }
        if (status.code != core::StatusCode::NotFound) return status;
    }
    return notFound("method was not found in any APK DEX member");
}

}  // namespace mosaic::android
