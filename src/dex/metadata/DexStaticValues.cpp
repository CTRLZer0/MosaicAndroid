#include "DexMetadataInternal.h"
#include <mosaicandroid/dex/DexFile.h>
#include <limits>
namespace mosaic::android {
using namespace dex_metadata_detail;
namespace {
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


}  // namespace

core::Status resolveDexStaticFieldValue(std::span<const uint8_t> dex,
                                        uint32_t fieldIndex,
                                        DexStaticFieldValue& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    return staticFieldValueValidated(dex, fieldIndex, out);
}


}  // namespace mosaic::android
