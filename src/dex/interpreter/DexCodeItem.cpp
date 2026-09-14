#include <mosaicandroid/dex/DexInterpreter.h>

#include <algorithm>
#include <limits>

namespace mosaic::android {
namespace {
uint16_t read16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) |
           (static_cast<uint16_t>(p[1]) << 8u);
}

uint32_t read32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

bool readUnsignedLeb128(std::span<const uint8_t> bytes, size_t& cursor, uint32_t& out) {
    uint64_t value = 0;
    for (uint32_t index = 0; index < 5; ++index) {
        if (cursor >= bytes.size()) return false;
        const uint8_t byte = bytes[cursor++];
        value |= static_cast<uint64_t>(byte & 0x7fu) << (index * 7u);
        if ((byte & 0x80u) == 0) {
            if (value > std::numeric_limits<uint32_t>::max()) return false;
            out = static_cast<uint32_t>(value);
            return true;
        }
    }
    return false;
}

bool readSignedLeb128(std::span<const uint8_t> bytes, size_t& cursor, int32_t& out) {
    int64_t value = 0;
    uint32_t shift = 0;
    uint8_t byte = 0;
    for (uint32_t index = 0; index < 5; ++index) {
        if (cursor >= bytes.size()) return false;
        byte = bytes[cursor++];
        value |= static_cast<int64_t>(byte & 0x7fu) << shift;
        shift += 7u;
        if ((byte & 0x80u) == 0) {
            if (shift < 64u && (byte & 0x40u) != 0) value |= -(int64_t{1} << shift);
            if (value < std::numeric_limits<int32_t>::min() ||
                value > std::numeric_limits<int32_t>::max()) return false;
            out = static_cast<int32_t>(value);
            return true;
        }
    }
    return false;
}

bool rangeWithin(size_t offset, size_t length, size_t total) {
    return offset <= total && length <= total - offset;
}


}  // namespace

core::Status parseDexCodeItem(std::span<const uint8_t> dex,
                              uint32_t codeItemOffset,
                              DexCodeItemView& out) {
    out = {};
    constexpr size_t kCodeItemHeaderSize = 16;
    if ((codeItemOffset & 3u) != 0) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX code_item is not four-byte aligned");
    }
    if (!rangeWithin(codeItemOffset, kCodeItemHeaderSize, dex.size())) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX code_item header exceeds file bounds");
    }

    const uint8_t* header = dex.data() + codeItemOffset;
    out.registersSize = read16(header);
    out.insSize = read16(header + 2);
    out.outsSize = read16(header + 4);
    out.triesSize = read16(header + 6);
    out.debugInfoOffset = read32(header + 8);
    const uint32_t instructionUnits = read32(header + 12);

    if (out.insSize > out.registersSize) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX code_item has more incoming words than registers");
    }
    if (out.debugInfoOffset != 0 && out.debugInfoOffset >= dex.size()) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX code_item debug_info_off exceeds file bounds");
    }
    if (instructionUnits == 0) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX code_item contains no instructions");
    }

    const uint64_t instructionBytes = static_cast<uint64_t>(instructionUnits) * 2ull;
    if (instructionBytes > std::numeric_limits<size_t>::max() ||
        !rangeWithin(static_cast<size_t>(codeItemOffset) + kCodeItemHeaderSize,
                     static_cast<size_t>(instructionBytes), dex.size())) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX code_item instructions exceed file bounds");
    }

    const auto* instructions = reinterpret_cast<const uint16_t*>(
        dex.data() + codeItemOffset + kCodeItemHeaderSize);
    out.instructions = std::span<const uint16_t>(instructions, instructionUnits);

    if (out.triesSize == 0) return core::Status::ok();

    size_t triesOffset = static_cast<size_t>(codeItemOffset) + kCodeItemHeaderSize +
                         static_cast<size_t>(instructionBytes);
    if ((instructionUnits & 1u) != 0) {
        if (!rangeWithin(triesOffset, 2, dex.size()) || read16(dex.data() + triesOffset) != 0) {
            return core::Status::error(core::StatusCode::InvalidFormat,
                                       "DEX code_item try padding is missing or non-zero");
        }
        triesOffset += 2u;
    }

    const uint64_t tryBytes64 = static_cast<uint64_t>(out.triesSize) * 8ull;
    if (tryBytes64 > std::numeric_limits<size_t>::max() ||
        !rangeWithin(triesOffset, static_cast<size_t>(tryBytes64), dex.size())) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX code_item try_item table exceeds file bounds");
    }
    const size_t handlerListOffset = triesOffset + static_cast<size_t>(tryBytes64);
    if (handlerListOffset >= dex.size()) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX code_item catch handler list is missing");
    }

    struct EncodedHandlerSet {
        uint32_t relativeOffset = 0;
        std::vector<DexCatchHandler> handlers;
    };
    std::vector<EncodedHandlerSet> handlerSets;
    size_t handlerCursor = handlerListOffset;
    uint32_t handlerSetCount = 0;
    if (!readUnsignedLeb128(dex, handlerCursor, handlerSetCount) || handlerSetCount == 0 ||
        handlerSetCount > 65535u) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX encoded_catch_handler_list size is invalid");
    }
    handlerSets.reserve(handlerSetCount);
    for (uint32_t index = 0; index < handlerSetCount; ++index) {
        const size_t relative = handlerCursor - handlerListOffset;
        if (relative > std::numeric_limits<uint16_t>::max()) {
            return core::Status::error(core::StatusCode::InvalidFormat,
                                       "DEX encoded catch handler offset exceeds try_item range");
        }
        int32_t signedCount = 0;
        if (!readSignedLeb128(dex, handlerCursor, signedCount) ||
            signedCount == std::numeric_limits<int32_t>::min()) {
            return core::Status::error(core::StatusCode::InvalidFormat,
                                       "DEX encoded catch handler size is invalid");
        }
        const uint32_t typedCount = static_cast<uint32_t>(signedCount < 0 ? -signedCount : signedCount);
        if (typedCount > 65535u) {
            return core::Status::error(core::StatusCode::InvalidFormat,
                                       "DEX encoded catch handler count exceeds safety limit");
        }
        EncodedHandlerSet set;
        set.relativeOffset = static_cast<uint32_t>(relative);
        set.handlers.reserve(static_cast<size_t>(typedCount) + (signedCount <= 0 ? 1u : 0u));
        for (uint32_t handler = 0; handler < typedCount; ++handler) {
            uint32_t typeIndex = 0;
            uint32_t address = 0;
            if (!readUnsignedLeb128(dex, handlerCursor, typeIndex) ||
                !readUnsignedLeb128(dex, handlerCursor, address) || address >= instructionUnits) {
                return core::Status::error(core::StatusCode::InvalidFormat,
                                           "DEX typed catch handler is malformed");
            }
            set.handlers.push_back(DexCatchHandler{typeIndex, address});
        }
        if (signedCount <= 0) {
            uint32_t address = 0;
            if (!readUnsignedLeb128(dex, handlerCursor, address) || address >= instructionUnits) {
                return core::Status::error(core::StatusCode::InvalidFormat,
                                           "DEX catch-all handler is malformed");
            }
            set.handlers.push_back(DexCatchHandler{kDexCatchAllTypeIndex, address});
        }
        handlerSets.push_back(std::move(set));
    }

    out.tryBlocks.clear();
    out.tryBlocks.reserve(out.triesSize);
    uint64_t previousEnd = 0;
    for (uint32_t index = 0; index < out.triesSize; ++index) {
        const uint8_t* item = dex.data() + triesOffset + static_cast<size_t>(index) * 8u;
        const uint32_t start = read32(item);
        const uint16_t count = read16(item + 4);
        const uint16_t handlerOffset = read16(item + 6);
        const uint64_t end = static_cast<uint64_t>(start) + count;
        if (count == 0 || start >= instructionUnits || end > instructionUnits ||
            (index != 0 && start < previousEnd)) {
            return core::Status::error(core::StatusCode::InvalidFormat,
                                       "DEX try_item range is invalid or overlaps a previous range");
        }
        const auto found = std::find_if(handlerSets.begin(), handlerSets.end(),
            [&](const EncodedHandlerSet& candidate) {
                return candidate.relativeOffset == handlerOffset;
            });
        if (found == handlerSets.end() || found->handlers.empty()) {
            return core::Status::error(core::StatusCode::InvalidFormat,
                                       "DEX try_item references an unknown catch handler");
        }
        DexTryBlock block;
        block.startAddress = start;
        block.instructionCount = count;
        block.handlers = found->handlers;
        out.tryBlocks.push_back(std::move(block));
        previousEnd = end;
    }
    return core::Status::ok();
}


}  // namespace mosaic::android
