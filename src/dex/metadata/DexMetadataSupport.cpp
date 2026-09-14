#include "DexMetadataInternal.h"

#include <limits>

namespace mosaic::android::dex_metadata_detail {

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


}  // namespace mosaic::android::dex_metadata_detail
