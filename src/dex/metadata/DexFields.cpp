#include "DexMetadataInternal.h"
#include <mosaicandroid/dex/DexFile.h>

#include <limits>

namespace mosaic::android {
using namespace dex_metadata_detail;
namespace {

core::Status collectFields(std::span<const uint8_t> dex,
                           size_t& cursor,
                           size_t dataEnd,
                           uint32_t count,
                           std::string_view expectedClass,
                           bool staticField,
                           std::vector<DexFieldDefinition>& out) {
    const uint32_t fieldCount = read32(dex.data() + kFieldIdsSizeOffset);
    uint64_t currentIndex = 0;
    for (uint32_t index = 0; index < count; ++index) {
        uint32_t difference = 0;
        uint32_t accessFlags = 0;
        if (!readUleb128(dex, cursor, dataEnd, difference) ||
            !readUleb128(dex, cursor, dataEnd, accessFlags))
            return invalid("DEX encoded_field list is truncated or malformed");
        if (currentIndex > std::numeric_limits<uint64_t>::max() - difference)
            return invalid("DEX encoded_field cumulative index overflows");
        currentIndex += difference;
        if (currentIndex >= fieldCount)
            return invalid("DEX encoded_field index exceeds field_ids");

        DexFieldReference reference;
        auto status = fieldReferenceValidated(dex, static_cast<uint32_t>(currentIndex), reference);
        if (!status) return status;
        if (reference.classDescriptor != expectedClass)
            return invalid("DEX class_data references a field owned by another class");

        DexFieldDefinition field;
        field.fieldIndex = static_cast<uint32_t>(currentIndex);
        field.accessFlags = accessFlags;
        field.staticField = staticField;
        field.classDescriptor = std::move(reference.classDescriptor);
        field.name = std::move(reference.name);
        field.typeDescriptor = std::move(reference.typeDescriptor);
        out.push_back(std::move(field));
    }
    return core::Status::ok();
}

}  // namespace

core::Status enumerateDexDefinedFields(std::span<const uint8_t> dex,
                                       std::string_view classDescriptor,
                                       std::vector<DexFieldDefinition>& out) {
    out.clear();
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    if (classDescriptor.empty()) return invalid("DEX field enumeration requires a class descriptor");

    DexClassDefinition klass;
    status = classDefinitionValidated(dex, classDescriptor, klass);
    if (!status) return status;
    if (klass.classDataOffset == 0) return core::Status::ok();

    size_t dataEnd = 0;
    if (!dataRange(dex, klass.classDataOffset, 1, dataEnd))
        return invalid("DEX class_data offset is outside the data section");
    size_t cursor = klass.classDataOffset;
    uint32_t staticFieldCount = 0, instanceFieldCount = 0;
    uint32_t directMethodCount = 0, virtualMethodCount = 0;
    if (!readUleb128(dex, cursor, dataEnd, staticFieldCount) ||
        !readUleb128(dex, cursor, dataEnd, instanceFieldCount) ||
        !readUleb128(dex, cursor, dataEnd, directMethodCount) ||
        !readUleb128(dex, cursor, dataEnd, virtualMethodCount))
        return invalid("DEX class_data header is truncated or malformed");
    (void)directMethodCount;
    (void)virtualMethodCount;

    out.reserve(static_cast<size_t>(staticFieldCount) + instanceFieldCount);
    status = collectFields(dex, cursor, dataEnd, staticFieldCount, classDescriptor, true, out);
    if (!status) return status;
    return collectFields(dex, cursor, dataEnd, instanceFieldCount, classDescriptor, false, out);
}

core::Status findDexDefinedField(std::span<const uint8_t> dex,
                                 std::string_view classDescriptor,
                                 std::string_view fieldName,
                                 DexFieldDefinition& out) {
    out = {};
    if (fieldName.empty()) return invalid("DEX field lookup requires a field name");
    std::vector<DexFieldDefinition> fields;
    auto status = enumerateDexDefinedFields(dex, classDescriptor, fields);
    if (!status) return status;
    for (auto& field : fields) {
        if (field.name != fieldName) continue;
        out = std::move(field);
        return core::Status::ok();
    }
    return notFound("DEX defined field was not found");
}

}  // namespace mosaic::android
