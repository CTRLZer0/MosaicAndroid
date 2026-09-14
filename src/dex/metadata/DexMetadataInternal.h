#pragma once

#include <mosaicandroid/dex/DexMetadata.h>

namespace mosaic::android::dex_metadata_detail {
inline constexpr uint32_t kNoIndex = 0xffffffffu;
inline constexpr size_t kMaximumDexBytes = 256u * 1024u * 1024u;
inline constexpr size_t kMaximumMetadataStringBytes = 1024u * 1024u;
inline constexpr size_t kStringIdsSizeOffset = 56;
inline constexpr size_t kStringIdsOffsetOffset = 60;
inline constexpr size_t kTypeIdsSizeOffset = 64;
inline constexpr size_t kTypeIdsOffsetOffset = 68;
inline constexpr size_t kProtoIdsSizeOffset = 72;
inline constexpr size_t kProtoIdsOffsetOffset = 76;
inline constexpr size_t kFieldIdsSizeOffset = 80;
inline constexpr size_t kFieldIdsOffsetOffset = 84;
inline constexpr size_t kMethodIdsSizeOffset = 88;
inline constexpr size_t kMethodIdsOffsetOffset = 92;
inline constexpr size_t kClassDefsSizeOffset = 96;
inline constexpr size_t kClassDefsOffsetOffset = 100;
inline constexpr size_t kDataSizeOffset = 104;
inline constexpr size_t kDataOffsetOffset = 108;

uint16_t read16(const uint8_t*) noexcept;
uint32_t read32(const uint8_t*) noexcept;
bool rangeWithin(size_t,size_t,size_t) noexcept;
bool dataRange(std::span<const uint8_t>,uint32_t,size_t,size_t&) noexcept;
core::Status invalid(std::string_view);
core::Status notFound(std::string_view);
bool readUleb128(std::span<const uint8_t>,size_t&,size_t,uint32_t&) noexcept;
core::Status readDexString(std::span<const uint8_t>,uint32_t,std::string&);
core::Status readTypeDescriptor(std::span<const uint8_t>,uint32_t,std::string&);
core::Status readPrototypeDescriptor(std::span<const uint8_t>,uint32_t,std::string&);
core::Status classDefinitionValidated(std::span<const uint8_t>,std::string_view,DexClassDefinition&);
core::Status methodReferenceValidated(std::span<const uint8_t>,uint32_t,DexMethodReference&);
core::Status fieldReferenceValidated(std::span<const uint8_t>,uint32_t,DexFieldReference&);
}  // namespace mosaic::android::dex_metadata_detail
