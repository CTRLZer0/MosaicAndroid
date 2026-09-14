#include "DexMetadataInternal.h"
#include <mosaicandroid/dex/DexFile.h>
#include <limits>
namespace mosaic::android {
using namespace dex_metadata_detail;
namespace {
core::Status skipEncodedValue(std::span<const uint8_t> dex, size_t& cursor, size_t limit, uint32_t depth);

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


}  // namespace mosaic::android
