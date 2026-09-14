/*
 * Mosaic — experimental DEX interpreter implementation.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * License: GNU Affero General Public License v3.0
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Module: Bounds-checked baseline interpreter for Dalvik/DEX register
 *         operations, constants, objects, branches, invokes and returns.
 * AOSP references:
 * - platform/art/runtime/interpreter/interpreter_switch_impl.*
 * - platform/art/libdexfile/dex/instruction.*
 * - source.android.com/docs/core/runtime/dalvik-bytecode
 * Changelog:
 * - 2026-08-31: delegate const-string/new-instance and implement move-object forms.
 * - 2026-08-31: decode invoke 35c/3rc, delegate calls and implement move-result semantics.
 * - 2026-08-31: initial baseline interpreter and code_item reader.
 */
#include <mosaicandroid/dex/DexInterpreter.h>

#include <array>
#include <cstring>
#include <limits>
#include <optional>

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

int32_t signExtend4(uint32_t value) {
    value &= 0x0fu;
    return (value & 0x08u) != 0 ? static_cast<int32_t>(value | 0xfffffff0u)
                                : static_cast<int32_t>(value);
}

uint64_t readWide(const DexFrame& frame, uint32_t reg) {
    return static_cast<uint64_t>(frame.registers[reg]) |
           (static_cast<uint64_t>(frame.registers[reg + 1]) << 32u);
}

void writeWide(DexFrame& frame, uint32_t reg, uint64_t value) {
    frame.registers[reg] = static_cast<uint32_t>(value);
    frame.registers[reg + 1] = static_cast<uint32_t>(value >> 32u);
}

bool validRegister(const DexFrame& frame, uint32_t reg) {
    return reg < frame.registers.size();
}

bool validWideRegister(const DexFrame& frame, uint32_t reg) {
    return reg < frame.registers.size() && reg + 1 < frame.registers.size();
}

bool validCodeRange(const DexCodeItemView& code, uint32_t pc, uint32_t units) {
    return pc <= code.instructions.size() && units <= code.instructions.size() - pc;
}

core::Status invalidInstruction(DexInterpreterOutcome& out,
                                uint32_t pc,
                                uint8_t opcode,
                                const char* message) {
    out.exit = DexInterpreterExit::InvalidInstruction;
    out.dexPc = pc;
    out.opcode = opcode;
    return core::Status::error(core::StatusCode::InvalidFormat, message);
}

core::Status missingDelegate(DexInterpreterOutcome& out,
                             uint32_t pc,
                             uint8_t opcode,
                             std::string_view message) {
    out.exit = DexInterpreterExit::UnhandledOpcode;
    out.dexPc = pc;
    out.opcode = opcode;
    return core::Status::error(core::StatusCode::Unsupported, message);
}

void markRuntimeError(DexInterpreterOutcome& out,
                      uint32_t pc,
                      uint8_t opcode) {
    out.exit = DexInterpreterExit::RuntimeError;
    out.dexPc = pc;
    out.opcode = opcode;
}

bool branchTarget(uint32_t pc, int64_t delta, size_t instructionCount, uint32_t& target) {
    const int64_t destination = static_cast<int64_t>(pc) + delta;
    if (destination < 0 || destination >= static_cast<int64_t>(instructionCount)) return false;
    target = static_cast<uint32_t>(destination);
    return true;
}

int32_t asSigned32(DexRegister value) {
    return static_cast<int32_t>(value);
}

uint32_t arithmeticShiftRight32(uint32_t value, uint32_t distance) noexcept {
    distance &= 31u;
    if (distance == 0) return value;
    const uint32_t shifted = value >> distance;
    if ((value & 0x80000000u) == 0) return shifted;
    return shifted | (~uint32_t{0} << (32u - distance));
}

core::Status applyIntBinaryOperation(uint8_t opcode,
                                     uint32_t lhs,
                                     uint32_t rhs,
                                     uint32_t pc,
                                     uint32_t& value,
                                     DexInterpreterOutcome& out) {
    const uint8_t normalized = opcode >= 0xb0u && opcode <= 0xbau
        ? static_cast<uint8_t>(opcode - 0x20u) : opcode;
    switch (normalized) {
        case 0x90: value = lhs + rhs; return core::Status::ok();
        case 0x91: value = lhs - rhs; return core::Status::ok();
        case 0x92: value = lhs * rhs; return core::Status::ok();
        case 0x93: {
            const int32_t divisor = asSigned32(rhs);
            if (divisor == 0) {
                markRuntimeError(out, pc, opcode);
                return core::Status::error(core::StatusCode::InvalidArgument,
                                           "DEX int division would throw ArithmeticException");
            }
            const int32_t dividend = asSigned32(lhs);
            value = dividend == std::numeric_limits<int32_t>::min() && divisor == -1
                ? static_cast<uint32_t>(std::numeric_limits<int32_t>::min())
                : static_cast<uint32_t>(dividend / divisor);
            return core::Status::ok();
        }
        case 0x94: {
            const int32_t divisor = asSigned32(rhs);
            if (divisor == 0) {
                markRuntimeError(out, pc, opcode);
                return core::Status::error(core::StatusCode::InvalidArgument,
                                           "DEX int remainder would throw ArithmeticException");
            }
            const int32_t dividend = asSigned32(lhs);
            value = dividend == std::numeric_limits<int32_t>::min() && divisor == -1
                ? 0u : static_cast<uint32_t>(dividend % divisor);
            return core::Status::ok();
        }
        case 0x95: value = lhs & rhs; return core::Status::ok();
        case 0x96: value = lhs | rhs; return core::Status::ok();
        case 0x97: value = lhs ^ rhs; return core::Status::ok();
        case 0x98: value = lhs << (rhs & 31u); return core::Status::ok();
        case 0x99: value = arithmeticShiftRight32(lhs, rhs); return core::Status::ok();
        case 0x9a: value = lhs >> (rhs & 31u); return core::Status::ok();
        default:
            return core::Status::error(core::StatusCode::InternalError,
                                       "DEX int binary helper received an unrelated opcode");
    }
}

core::Status applyIntLiteralOperation(uint8_t opcode,
                                      uint32_t source,
                                      int32_t literal,
                                      uint32_t pc,
                                      uint32_t& value,
                                      DexInterpreterOutcome& out) {
    const uint32_t literalBits = static_cast<uint32_t>(literal);
    switch (opcode) {
        case 0xd0: case 0xd8: value = source + literalBits; return core::Status::ok();
        case 0xd1: case 0xd9: value = literalBits - source; return core::Status::ok();
        case 0xd2: case 0xda: value = source * literalBits; return core::Status::ok();
        case 0xd3: case 0xdb: {
            if (literal == 0) {
                markRuntimeError(out, pc, opcode);
                return core::Status::error(core::StatusCode::InvalidArgument,
                                           "DEX int literal division would throw ArithmeticException");
            }
            const int32_t lhs = asSigned32(source);
            if (lhs == std::numeric_limits<int32_t>::min() && literal == -1)
                value = static_cast<uint32_t>(std::numeric_limits<int32_t>::min());
            else
                value = static_cast<uint32_t>(lhs / literal);
            return core::Status::ok();
        }
        case 0xd4: case 0xdc: {
            if (literal == 0) {
                markRuntimeError(out, pc, opcode);
                return core::Status::error(core::StatusCode::InvalidArgument,
                                           "DEX int literal remainder would throw ArithmeticException");
            }
            const int32_t lhs = asSigned32(source);
            value = lhs == std::numeric_limits<int32_t>::min() && literal == -1
                ? 0u : static_cast<uint32_t>(lhs % literal);
            return core::Status::ok();
        }
        case 0xd5: case 0xdd: value = source & literalBits; return core::Status::ok();
        case 0xd6: case 0xde: value = source | literalBits; return core::Status::ok();
        case 0xd7: case 0xdf: value = source ^ literalBits; return core::Status::ok();
        case 0xe0: value = source << (static_cast<uint32_t>(literal) & 31u); return core::Status::ok();
        case 0xe1: value = arithmeticShiftRight32(source, static_cast<uint32_t>(literal)); return core::Status::ok();
        case 0xe2: value = source >> (static_cast<uint32_t>(literal) & 31u); return core::Status::ok();
        default:
            return core::Status::error(core::StatusCode::InternalError,
                                       "DEX int literal helper received an unrelated opcode");
    }
}

DexInvokeKind invokeKind(uint8_t opcode) {
    switch (opcode) {
        case 0x6f: case 0x75: return DexInvokeKind::Super;
        case 0x70: case 0x76: return DexInvokeKind::Direct;
        case 0x71: case 0x77: return DexInvokeKind::Static;
        case 0x72: case 0x78: return DexInvokeKind::Interface;
        case 0x6e: case 0x74:
        default: return DexInvokeKind::Virtual;
    }
}

core::Status dispatchInvoke(DexInterpreterDelegate* delegate,
                            uint8_t opcode,
                            uint32_t pc,
                            uint32_t methodIndex,
                            std::span<const DexRegister> arguments,
                            DexResult& result,
                            DexInterpreterOutcome& out) {
    if (delegate == nullptr) {
        return missingDelegate(out, pc, opcode,
                               "DEX invoke requires a runtime delegate");
    }

    DexInvokeRequest request;
    request.kind = invokeKind(opcode);
    request.methodIndex = methodIndex;
    request.dexPc = pc;
    request.argumentWords = arguments;
    result = {};
    return delegate->invoke(request, result);
}

core::Status dispatchString(DexInterpreterDelegate* delegate,
                            uint8_t opcode,
                            uint32_t pc,
                            uint32_t stringIndex,
                            DexRegister& result,
                            DexInterpreterOutcome& out) {
    if (delegate == nullptr) {
        return missingDelegate(out, pc, opcode,
                               "DEX const-string requires a runtime delegate");
    }
    DexStringRequest request;
    request.stringIndex = stringIndex;
    request.dexPc = pc;
    result = 0;
    auto status = delegate->loadString(request, result);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
}

core::Status dispatchNewInstance(DexInterpreterDelegate* delegate,
                                 uint8_t opcode,
                                 uint32_t pc,
                                 uint32_t typeIndex,
                                 DexRegister& result,
                                 DexInterpreterOutcome& out) {
    if (delegate == nullptr) {
        return missingDelegate(out, pc, opcode,
                               "DEX new-instance requires a runtime delegate");
    }
    DexTypeRequest request;
    request.typeIndex = typeIndex;
    request.dexPc = pc;
    result = 0;
    auto status = delegate->newInstance(request, result);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
}

core::Status dispatchClass(DexInterpreterDelegate* delegate,
                           uint8_t opcode,
                           uint32_t pc,
                           uint32_t typeIndex,
                           DexRegister& result,
                           DexInterpreterOutcome& out) {
    if (delegate == nullptr) {
        return missingDelegate(out, pc, opcode,
                               "DEX const-class requires a runtime delegate");
    }
    DexTypeRequest request;
    request.typeIndex = typeIndex;
    request.dexPc = pc;
    result = 0;
    auto status = delegate->loadClass(request, result);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
}

core::Status dispatchTypeCheck(DexInterpreterDelegate* delegate,
                               uint8_t opcode,
                               uint32_t pc,
                               uint32_t typeIndex,
                               DexRegister object,
                               bool& result,
                               DexInterpreterOutcome& out) {
    if (delegate == nullptr) {
        return missingDelegate(out, pc, opcode,
                               "DEX runtime type check requires a runtime delegate");
    }
    DexTypeRequest request{typeIndex, pc};
    result = false;
    auto status = delegate->isInstanceOf(request, object, result);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
}

core::Status dispatchNewArray(DexInterpreterDelegate* delegate,
                              uint8_t opcode, uint32_t pc, uint32_t typeIndex,
                              uint32_t length, DexRegister& result,
                              DexInterpreterOutcome& out) {
    if (delegate == nullptr) return missingDelegate(out, pc, opcode, "DEX new-array requires a runtime delegate");
    DexTypeRequest request{typeIndex, pc};
    result = 0;
    auto status = delegate->newArray(request, length, result);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
}

core::Status dispatchFilledArray(DexInterpreterDelegate* delegate,
                                  uint8_t opcode, uint32_t pc, uint32_t typeIndex,
                                  std::span<const DexRegister> values, DexRegister& result,
                                  DexInterpreterOutcome& out) {
    auto status = dispatchNewArray(delegate, opcode, pc, typeIndex,
                                   static_cast<uint32_t>(values.size()), result, out);
    if (!status) return status;
    DexValueKind elementKind = DexValueKind::Void;
    status = delegate->arrayElementKind(result, elementKind);
    if (!status) { markRuntimeError(out, pc, opcode); return status; }
    if (elementKind == DexValueKind::Wide64 || elementKind == DexValueKind::Void) {
        return invalidInstruction(out, pc, opcode,
                                  "DEX filled-new-array requires single-register element type");
    }
    for (uint32_t index = 0; index < values.size(); ++index) {
        const DexResult value{elementKind, values[index]};
        status = delegate->writeArrayElement(result, index, value);
        if (!status) { markRuntimeError(out, pc, opcode); return status; }
    }
    return core::Status::ok();
}

core::Status dispatchArrayLength(DexInterpreterDelegate* delegate,
                                 uint8_t opcode, uint32_t pc, DexRegister array,
                                 uint32_t& result, DexInterpreterOutcome& out) {
    if (delegate == nullptr) return missingDelegate(out, pc, opcode, "DEX array-length requires a runtime delegate");
    result = 0;
    auto status = delegate->arrayLength(array, result);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
}

core::Status dispatchArrayRead(DexInterpreterDelegate* delegate,
                               uint8_t opcode, uint32_t pc, DexRegister array,
                               uint32_t index, DexResult& result,
                               DexInterpreterOutcome& out) {
    if (delegate == nullptr) return missingDelegate(out, pc, opcode, "DEX array read requires a runtime delegate");
    result = {};
    auto status = delegate->readArrayElement(array, index, result);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
}

core::Status dispatchArrayWrite(DexInterpreterDelegate* delegate,
                                uint8_t opcode, uint32_t pc, DexRegister array,
                                uint32_t index, const DexResult& value,
                                DexInterpreterOutcome& out) {
    if (delegate == nullptr) return missingDelegate(out, pc, opcode, "DEX array write requires a runtime delegate");
    auto status = delegate->writeArrayElement(array, index, value);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
}

core::Status dispatchFieldRead(DexInterpreterDelegate* delegate,
                               bool isStatic,
                               uint8_t opcode,
                               uint32_t pc,
                               uint32_t fieldIndex,
                               DexRegister object,
                               DexResult& result,
                               DexInterpreterOutcome& out) {
    if (delegate == nullptr) return missingDelegate(out, pc, opcode, "DEX field read requires a runtime delegate");
    DexFieldRequest request{fieldIndex, pc};
    result = {};
    auto status = isStatic ? delegate->readStaticField(request, result)
                           : delegate->readInstanceField(request, object, result);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
}

core::Status dispatchFieldWrite(DexInterpreterDelegate* delegate,
                                bool isStatic,
                                uint8_t opcode,
                                uint32_t pc,
                                uint32_t fieldIndex,
                                DexRegister object,
                                const DexResult& value,
                                DexInterpreterOutcome& out) {
    if (delegate == nullptr) return missingDelegate(out, pc, opcode, "DEX field write requires a runtime delegate");
    DexFieldRequest request{fieldIndex, pc};
    auto status = isStatic ? delegate->writeStaticField(request, value)
                           : delegate->writeInstanceField(request, object, value);
    if (!status) markRuntimeError(out, pc, opcode);
    return status;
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

core::Status interpretDexCode(const DexCodeItemView& code,
                              DexFrame& frame,
                              DexInterpreterDelegate* delegate,
                              uint64_t maxSteps,
                              DexInterpreterOutcome& out) {
    out = {};
    if (code.instructions.empty()) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX interpreter received an empty code item");
    }
    if (code.triesSize != code.tryBlocks.size()) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX code_item try metadata is inconsistent");
    }
    if (maxSteps == 0) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX interpreter step limit must be non-zero");
    }
    if (frame.registers.empty()) frame.registers.resize(code.registersSize);
    if (frame.registers.size() != code.registersSize) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX frame register count does not match code_item");
    }
    if (frame.dexPc >= code.instructions.size()) {
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "DEX frame PC starts outside method code");
    }

    std::optional<DexResult> pendingInvokeResult;
    uint32_t pendingResultPc = std::numeric_limits<uint32_t>::max();
    std::optional<DexRegister> pendingException;
    uint32_t pendingExceptionPc = std::numeric_limits<uint32_t>::max();

    auto routeException = [&](DexRegister exception, uint32_t throwingPc,
                              uint8_t throwingOpcode, bool& caught) -> core::Status {
        caught = false;
        for (const auto& block : code.tryBlocks) {
            const uint64_t end = static_cast<uint64_t>(block.startAddress) +
                                 block.instructionCount;
            if (throwingPc < block.startAddress || throwingPc >= end) continue;
            for (const auto& handler : block.handlers) {
                bool matches = handler.typeIndex == kDexCatchAllTypeIndex;
                if (!matches) {
                    if (delegate == nullptr)
                        return missingDelegate(out, throwingPc, throwingOpcode,
                                               "DEX typed catch requires a runtime delegate");
                    auto status = delegate->isInstanceOf(
                        DexTypeRequest{handler.typeIndex, throwingPc}, exception, matches);
                    if (!status) {
                        markRuntimeError(out, throwingPc, throwingOpcode);
                        return status;
                    }
                }
                if (!matches) continue;
                if (handler.address >= code.instructions.size())
                    return invalidInstruction(out, throwingPc, throwingOpcode,
                                              "DEX catch handler target exceeds method code");
                pendingException = exception;
                pendingExceptionPc = handler.address;
                pendingInvokeResult.reset();
                pendingResultPc = std::numeric_limits<uint32_t>::max();
                frame.dexPc = handler.address;
                caught = true;
                return core::Status::ok();
            }
        }
        out.exit = DexInterpreterExit::Threw;
        out.result = {DexValueKind::ObjectReference, exception};
        out.dexPc = throwingPc;
        out.opcode = throwingOpcode;
        return core::Status::ok();
    };

    for (uint64_t step = 0; step < maxSteps; ++step) {
        const uint32_t pc = frame.dexPc;
        if (pendingInvokeResult.has_value() && pc != pendingResultPc) {
            pendingInvokeResult.reset();
            pendingResultPc = std::numeric_limits<uint32_t>::max();
        }

        const uint16_t first = code.instructions[pc];
        const uint8_t opcode = static_cast<uint8_t>(first & 0xffu);
        out.dexPc = pc;
        out.opcode = opcode;
        if (pendingException.has_value() && pc == pendingExceptionPc && opcode != 0x0d) {
            return invalidInstruction(out, pc, opcode,
                                      "DEX catch handler must begin with move-exception");
        }

        switch (opcode) {
            case 0x00: {
                if ((first >> 8u) != 0) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX payload pseudo-instruction executed as nop");
                }
                frame.dexPc = pc + 1;
                break;
            }
            case 0x01:  // move
            case 0x07: {  // move-object (12x)
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const uint32_t src = (first >> 12u) & 0x0fu;
                if (!validRegister(frame, dst) || !validRegister(frame, src)) {
                    return invalidInstruction(out, pc, opcode, "DEX move register exceeds frame");
                }
                frame.registers[dst] = frame.registers[src];
                frame.dexPc = pc + 1;
                break;
            }
            case 0x02:  // move/from16
            case 0x08: {  // move-object/from16 (22x)
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX move/from16");
                }
                const uint32_t dst = first >> 8u;
                const uint32_t src = code.instructions[pc + 1];
                if (!validRegister(frame, dst) || !validRegister(frame, src)) {
                    return invalidInstruction(out, pc, opcode, "DEX move/from16 register exceeds frame");
                }
                frame.registers[dst] = frame.registers[src];
                frame.dexPc = pc + 2;
                break;
            }
            case 0x03:  // move/16
            case 0x09: {  // move-object/16 (32x)
                if (!validCodeRange(code, pc, 3) || (first >> 8u) != 0) {
                    return invalidInstruction(out, pc, opcode, "malformed DEX move/16");
                }
                const uint32_t dst = code.instructions[pc + 1];
                const uint32_t src = code.instructions[pc + 2];
                if (!validRegister(frame, dst) || !validRegister(frame, src)) {
                    return invalidInstruction(out, pc, opcode, "DEX move/16 register exceeds frame");
                }
                frame.registers[dst] = frame.registers[src];
                frame.dexPc = pc + 3;
                break;
            }
            case 0x04: {
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const uint32_t src = (first >> 12u) & 0x0fu;
                if (!validWideRegister(frame, dst) || !validWideRegister(frame, src)) {
                    return invalidInstruction(out, pc, opcode, "DEX move-wide register pair exceeds frame");
                }
                const uint64_t value = readWide(frame, src);
                writeWide(frame, dst, value);
                frame.dexPc = pc + 1;
                break;
            }
            case 0x0a:
            case 0x0b:
            case 0x0c: {
                const uint32_t dst = first >> 8u;
                if (!pendingInvokeResult.has_value() || pendingResultPc != pc) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX move-result does not immediately follow an invoke result");
                }
                const DexResult result = *pendingInvokeResult;
                if (opcode == 0x0a) {
                    if (result.kind != DexValueKind::Int32 || !validRegister(frame, dst)) {
                        return invalidInstruction(out, pc, opcode,
                                                  "DEX move-result type/register is invalid");
                    }
                    frame.registers[dst] = static_cast<uint32_t>(result.bits);
                } else if (opcode == 0x0b) {
                    if (result.kind != DexValueKind::Wide64 || !validWideRegister(frame, dst)) {
                        return invalidInstruction(out, pc, opcode,
                                                  "DEX move-result-wide type/register is invalid");
                    }
                    writeWide(frame, dst, result.bits);
                } else {
                    if (result.kind != DexValueKind::ObjectReference || !validRegister(frame, dst)) {
                        return invalidInstruction(out, pc, opcode,
                                                  "DEX move-result-object type/register is invalid");
                    }
                    frame.registers[dst] = static_cast<uint32_t>(result.bits);
                }
                pendingInvokeResult.reset();
                pendingResultPc = std::numeric_limits<uint32_t>::max();
                frame.dexPc = pc + 1;
                break;
            }
            case 0x0d: {  // move-exception vAA (11x)
                const uint32_t dst = first >> 8u;
                if (!validRegister(frame, dst))
                    return invalidInstruction(out, pc, opcode,
                                              "DEX move-exception register exceeds frame");
                if (!pendingException.has_value() || pendingExceptionPc != pc)
                    return invalidInstruction(out, pc, opcode,
                                              "DEX move-exception is not at an active catch handler");
                frame.registers[dst] = *pendingException;
                pendingException.reset();
                pendingExceptionPc = std::numeric_limits<uint32_t>::max();
                frame.dexPc = pc + 1;
                break;
            }
            case 0x0e:
                if ((first >> 8u) != 0) {
                    return invalidInstruction(out, pc, opcode, "malformed DEX return-void");
                }
                out.exit = DexInterpreterExit::Returned;
                out.result = {};
                return core::Status::ok();
            case 0x0f:
            case 0x11: {
                const uint32_t reg = first >> 8u;
                if (!validRegister(frame, reg)) {
                    return invalidInstruction(out, pc, opcode, "DEX return register exceeds frame");
                }
                out.exit = DexInterpreterExit::Returned;
                out.result.kind = opcode == 0x11 ? DexValueKind::ObjectReference : DexValueKind::Int32;
                out.result.bits = frame.registers[reg];
                return core::Status::ok();
            }
            case 0x10: {
                const uint32_t reg = first >> 8u;
                if (!validWideRegister(frame, reg)) {
                    return invalidInstruction(out, pc, opcode, "DEX return-wide register pair exceeds frame");
                }
                out.exit = DexInterpreterExit::Returned;
                out.result.kind = DexValueKind::Wide64;
                out.result.bits = readWide(frame, reg);
                return core::Status::ok();
            }
            case 0x12: {
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const int32_t literal = signExtend4(first >> 12u);
                if (!validRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const/4 register exceeds frame");
                }
                frame.registers[dst] = static_cast<uint32_t>(literal);
                frame.dexPc = pc + 1;
                break;
            }
            case 0x13: {
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const/16");
                }
                const uint32_t dst = first >> 8u;
                const int32_t literal = static_cast<int16_t>(code.instructions[pc + 1]);
                if (!validRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const/16 register exceeds frame");
                }
                frame.registers[dst] = static_cast<uint32_t>(literal);
                frame.dexPc = pc + 2;
                break;
            }
            case 0x14: {
                if (!validCodeRange(code, pc, 3)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const");
                }
                const uint32_t dst = first >> 8u;
                const uint32_t literal = static_cast<uint32_t>(code.instructions[pc + 1]) |
                                         (static_cast<uint32_t>(code.instructions[pc + 2]) << 16u);
                if (!validRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const register exceeds frame");
                }
                frame.registers[dst] = literal;
                frame.dexPc = pc + 3;
                break;
            }
            case 0x15: {
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const/high16");
                }
                const uint32_t dst = first >> 8u;
                if (!validRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const/high16 register exceeds frame");
                }
                frame.registers[dst] = static_cast<uint32_t>(code.instructions[pc + 1]) << 16u;
                frame.dexPc = pc + 2;
                break;
            }
            case 0x16: {
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const-wide/16");
                }
                const uint32_t dst = first >> 8u;
                if (!validWideRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const-wide/16 pair exceeds frame");
                }
                const int64_t literal = static_cast<int16_t>(code.instructions[pc + 1]);
                writeWide(frame, dst, static_cast<uint64_t>(literal));
                frame.dexPc = pc + 2;
                break;
            }
            case 0x17: {
                if (!validCodeRange(code, pc, 3)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const-wide/32");
                }
                const uint32_t dst = first >> 8u;
                if (!validWideRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const-wide/32 pair exceeds frame");
                }
                const uint32_t raw = static_cast<uint32_t>(code.instructions[pc + 1]) |
                                     (static_cast<uint32_t>(code.instructions[pc + 2]) << 16u);
                const int64_t literal = static_cast<int32_t>(raw);
                writeWide(frame, dst, static_cast<uint64_t>(literal));
                frame.dexPc = pc + 3;
                break;
            }
            case 0x18: {
                if (!validCodeRange(code, pc, 5)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const-wide");
                }
                const uint32_t dst = first >> 8u;
                if (!validWideRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const-wide pair exceeds frame");
                }
                uint64_t literal = 0;
                for (uint32_t index = 0; index < 4; ++index) {
                    literal |= static_cast<uint64_t>(code.instructions[pc + 1 + index]) << (index * 16u);
                }
                writeWide(frame, dst, literal);
                frame.dexPc = pc + 5;
                break;
            }
            case 0x19: {
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const-wide/high16");
                }
                const uint32_t dst = first >> 8u;
                if (!validWideRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const-wide/high16 pair exceeds frame");
                }
                const uint64_t literal = static_cast<uint64_t>(code.instructions[pc + 1]) << 48u;
                writeWide(frame, dst, literal);
                frame.dexPc = pc + 2;
                break;
            }
            case 0x1a: {  // const-string vAA, string@BBBB (21c)
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const-string");
                }
                const uint32_t dst = first >> 8u;
                if (!validRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const-string register exceeds frame");
                }
                DexRegister object = 0;
                auto status = dispatchString(delegate, opcode, pc,
                                             code.instructions[pc + 1], object, out);
                if (!status) return status;
                if (object == 0) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX const-string runtime returned null reference");
                }
                frame.registers[dst] = object;
                frame.dexPc = pc + 2;
                break;
            }
            case 0x1b: {  // const-string/jumbo vAA, string@BBBBBBBB (31c)
                if (!validCodeRange(code, pc, 3)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const-string/jumbo");
                }
                const uint32_t dst = first >> 8u;
                if (!validRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX const-string/jumbo register exceeds frame");
                }
                const uint32_t stringIndex = static_cast<uint32_t>(code.instructions[pc + 1]) |
                                             (static_cast<uint32_t>(code.instructions[pc + 2]) << 16u);
                DexRegister object = 0;
                auto status = dispatchString(delegate, opcode, pc, stringIndex, object, out);
                if (!status) return status;
                if (object == 0) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX const-string/jumbo runtime returned null reference");
                }
                frame.registers[dst] = object;
                frame.dexPc = pc + 3;
                break;
            }
            case 0x1c: {  // const-class vAA, type@BBBB (21c)
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX const-class");
                }
                const uint32_t dst = first >> 8u;
                if (!validRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX const-class register exceeds frame");
                }
                DexRegister klass = 0;
                auto status = dispatchClass(delegate, opcode, pc, code.instructions[pc + 1], klass, out);
                if (!status) return status;
                if (klass == 0) {
                    return invalidInstruction(out, pc, opcode, "DEX const-class runtime returned null Class");
                }
                frame.registers[dst] = klass;
                frame.dexPc = pc + 2;
                break;
            }
            case 0x1d:
            case 0x1e: {  // monitor-enter / monitor-exit vAA (11x)
                const uint32_t objectReg = first >> 8u;
                if (!validRegister(frame, objectReg)) {
                    return invalidInstruction(out, pc, opcode, "DEX monitor register exceeds frame");
                }
                if (delegate == nullptr) {
                    return missingDelegate(out, pc, opcode, "DEX monitor operation requires a runtime delegate");
                }
                const DexRegister object = frame.registers[objectReg];
                if (object == 0) {
                    markRuntimeError(out, pc, opcode);
                    return core::Status::error(core::StatusCode::InvalidArgument,
                                               "DEX monitor operation would throw NullPointerException");
                }
                auto status = opcode == 0x1d ? delegate->monitorEnter(object)
                                             : delegate->monitorExit(object);
                if (!status) {
                    markRuntimeError(out, pc, opcode);
                    return status;
                }
                frame.dexPc = pc + 1;
                break;
            }
            case 0x1f: {  // check-cast vAA, type@BBBB (21c)
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX check-cast");
                }
                const uint32_t objectReg = first >> 8u;
                if (!validRegister(frame, objectReg)) {
                    return invalidInstruction(out, pc, opcode, "DEX check-cast register exceeds frame");
                }
                bool assignable = false;
                auto status = dispatchTypeCheck(delegate, opcode, pc, code.instructions[pc + 1],
                                                frame.registers[objectReg], assignable, out);
                if (!status) return status;
                if (!assignable) {
                    markRuntimeError(out, pc, opcode);
                    return core::Status::error(
                        core::StatusCode::InvalidArgument,
                        "DEX check-cast at code-unit pc " + std::to_string(pc) +
                            " rejected object handle " + std::to_string(frame.registers[objectReg]) +
                            " for type_idx " + std::to_string(code.instructions[pc + 1]));
                }
                frame.dexPc = pc + 2;
                break;
            }
            case 0x20: {  // instance-of vA, vB, type@CCCC (22c)
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX instance-of");
                }
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const uint32_t objectReg = (first >> 12u) & 0x0fu;
                if (!validRegister(frame, dst) || !validRegister(frame, objectReg)) {
                    return invalidInstruction(out, pc, opcode, "DEX instance-of register exceeds frame");
                }
                bool assignable = false;
                auto status = dispatchTypeCheck(delegate, opcode, pc, code.instructions[pc + 1],
                                                frame.registers[objectReg], assignable, out);
                if (!status) return status;
                frame.registers[dst] = assignable ? 1u : 0u;
                frame.dexPc = pc + 2;
                break;
            }
            case 0x21: {  // array-length vA, vB (12x)
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const uint32_t arrayReg = (first >> 12u) & 0x0fu;
                if (!validRegister(frame, dst) || !validRegister(frame, arrayReg))
                    return invalidInstruction(out, pc, opcode, "DEX array-length register exceeds frame");
                uint32_t length = 0;
                auto status = dispatchArrayLength(delegate, opcode, pc, frame.registers[arrayReg], length, out);
                if (!status) return status;
                frame.registers[dst] = length;
                frame.dexPc = pc + 1;
                break;
            }
            case 0x23: {  // new-array vA, vB, type@CCCC (22c)
                if (!validCodeRange(code, pc, 2))
                    return invalidInstruction(out, pc, opcode, "truncated DEX new-array");
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const uint32_t lengthReg = (first >> 12u) & 0x0fu;
                if (!validRegister(frame, dst) || !validRegister(frame, lengthReg))
                    return invalidInstruction(out, pc, opcode, "DEX new-array register exceeds frame");
                const int32_t signedLength = asSigned32(frame.registers[lengthReg]);
                if (signedLength < 0) {
                    markRuntimeError(out, pc, opcode);
                    return core::Status::error(core::StatusCode::InvalidArgument, "DEX new-array would throw NegativeArraySizeException");
                }
                DexRegister array = 0;
                auto status = dispatchNewArray(delegate, opcode, pc, code.instructions[pc + 1],
                                               static_cast<uint32_t>(signedLength), array, out);
                if (!status) return status;
                frame.registers[dst] = array;
                frame.dexPc = pc + 2;
                break;
            }
            case 0x24: {  // filled-new-array {vC, vD, vE, vF, vG}, type@BBBB (35c)
                if (!validCodeRange(code, pc, 3))
                    return invalidInstruction(out, pc, opcode, "truncated DEX filled-new-array");
                const uint32_t count = first >> 12u;
                const uint32_t registerG = (first >> 8u) & 0x0fu;
                if (count > 5)
                    return invalidInstruction(out, pc, opcode, "DEX filled-new-array count exceeds encoding");
                const uint16_t packed = code.instructions[pc + 2];
                const std::array<uint32_t, 5> registerIndices = {
                    static_cast<uint32_t>(packed & 0x0fu),
                    static_cast<uint32_t>((packed >> 4u) & 0x0fu),
                    static_cast<uint32_t>((packed >> 8u) & 0x0fu),
                    static_cast<uint32_t>((packed >> 12u) & 0x0fu),
                    registerG,
                };
                std::array<DexRegister, 5> values{};
                for (uint32_t index = 0; index < count; ++index) {
                    if (!validRegister(frame, registerIndices[index]))
                        return invalidInstruction(out, pc, opcode,
                                                  "DEX filled-new-array register exceeds frame");
                    values[index] = frame.registers[registerIndices[index]];
                }
                DexRegister array = 0;
                auto status = dispatchFilledArray(
                    delegate, opcode, pc, code.instructions[pc + 1],
                    std::span<const DexRegister>(values.data(), count), array, out);
                if (!status) return status;
                frame.dexPc = pc + 3;
                pendingInvokeResult = DexResult{DexValueKind::ObjectReference, array};
                pendingResultPc = frame.dexPc;
                break;
            }
            case 0x25: {  // filled-new-array/range {vCCCC .. vNNNN}, type@BBBB (3rc)
                if (!validCodeRange(code, pc, 3))
                    return invalidInstruction(out, pc, opcode, "truncated DEX filled-new-array/range");
                const uint32_t count = first >> 8u;
                const uint32_t firstRegister = code.instructions[pc + 2];
                if (count != 0 &&
                    (firstRegister >= frame.registers.size() ||
                     count > frame.registers.size() - firstRegister)) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX filled-new-array/range registers exceed frame");
                }
                std::span<const DexRegister> values;
                if (count != 0)
                    values = std::span<const DexRegister>(frame.registers.data() + firstRegister, count);
                DexRegister array = 0;
                auto status = dispatchFilledArray(delegate, opcode, pc, code.instructions[pc + 1],
                                                  values, array, out);
                if (!status) return status;
                frame.dexPc = pc + 3;
                pendingInvokeResult = DexResult{DexValueKind::ObjectReference, array};
                pendingResultPc = frame.dexPc;
                break;
            }
            case 0x22: {  // new-instance vAA, type@BBBB (21c)
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX new-instance");
                }
                const uint32_t dst = first >> 8u;
                if (!validRegister(frame, dst)) {
                    return invalidInstruction(out, pc, opcode, "DEX new-instance register exceeds frame");
                }
                DexRegister object = 0;
                auto status = dispatchNewInstance(delegate, opcode, pc,
                                                  code.instructions[pc + 1], object, out);
                if (!status) return status;
                if (object == 0) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX new-instance runtime returned null reference");
                }
                frame.registers[dst] = object;
                frame.dexPc = pc + 2;
                break;
            }
            case 0x26: {  // fill-array-data vAA, +BBBBBBBB (31t)
                if (!validCodeRange(code, pc, 3))
                    return invalidInstruction(out, pc, opcode, "truncated DEX fill-array-data");
                const uint32_t arrayReg = first >> 8u;
                if (!validRegister(frame, arrayReg))
                    return invalidInstruction(out, pc, opcode, "DEX fill-array-data register exceeds frame");
                if (delegate == nullptr)
                    return missingDelegate(out, pc, opcode, "DEX fill-array-data requires a runtime delegate");
                const uint32_t rawOffset = static_cast<uint32_t>(code.instructions[pc + 1]) |
                                           (static_cast<uint32_t>(code.instructions[pc + 2]) << 16u);
                const int32_t delta = static_cast<int32_t>(rawOffset);
                const int64_t payload64 = static_cast<int64_t>(pc) + delta;
                if (payload64 < 0 || payload64 + 4 > static_cast<int64_t>(code.instructions.size()))
                    return invalidInstruction(out, pc, opcode, "DEX fill-array-data payload target is invalid");
                const uint32_t payload = static_cast<uint32_t>(payload64);
                if (code.instructions[payload] != 0x0300u)
                    return invalidInstruction(out, pc, opcode, "DEX fill-array-data payload signature is invalid");
                const uint32_t elementWidth = code.instructions[payload + 1];
                const uint32_t elementCount = static_cast<uint32_t>(code.instructions[payload + 2]) |
                                              (static_cast<uint32_t>(code.instructions[payload + 3]) << 16u);
                if (!(elementWidth == 1 || elementWidth == 2 || elementWidth == 4 || elementWidth == 8))
                    return invalidInstruction(out, pc, opcode, "DEX fill-array-data element width is invalid");
                const uint64_t dataBytes = static_cast<uint64_t>(elementWidth) * elementCount;
                const uint64_t dataUnits = (dataBytes + 1u) / 2u;
                if (dataUnits > std::numeric_limits<uint32_t>::max() ||
                    payload + 4u > code.instructions.size() ||
                    dataUnits > code.instructions.size() - (payload + 4u))
                    return invalidInstruction(out, pc, opcode, "DEX fill-array-data payload exceeds method code");

                const DexRegister array = frame.registers[arrayReg];
                uint32_t arrayLength = 0;
                auto status = delegate->arrayLength(array, arrayLength);
                if (!status) { markRuntimeError(out, pc, opcode); return status; }
                uint32_t runtimeWidth = 0;
                status = delegate->arrayElementWidth(array, runtimeWidth);
                if (!status) { markRuntimeError(out, pc, opcode); return status; }
                if (runtimeWidth != elementWidth)
                    return invalidInstruction(out, pc, opcode, "DEX fill-array-data width does not match array component");
                if (elementCount > arrayLength) {
                    markRuntimeError(out, pc, opcode);
                    return core::Status::error(core::StatusCode::InvalidArgument,
                                               "DEX fill-array-data would exceed destination array");
                }
                auto byteAt = [&](uint64_t byteIndex) -> uint8_t {
                    const uint16_t unit = code.instructions[payload + 4u + static_cast<uint32_t>(byteIndex / 2u)];
                    return static_cast<uint8_t>((byteIndex & 1u) == 0 ? unit & 0xffu : unit >> 8u);
                };
                for (uint32_t index = 0; index < elementCount; ++index) {
                    uint64_t bits = 0;
                    const uint64_t base = static_cast<uint64_t>(index) * elementWidth;
                    for (uint32_t byte = 0; byte < elementWidth; ++byte)
                        bits |= static_cast<uint64_t>(byteAt(base + byte)) << (byte * 8u);
                    DexResult value;
                    value.kind = elementWidth == 8 ? DexValueKind::Wide64 : DexValueKind::Int32;
                    value.bits = bits;
                    status = delegate->writeArrayElement(array, index, value);
                    if (!status) { markRuntimeError(out, pc, opcode); return status; }
                }
                frame.dexPc = pc + 3;
                break;
            }
            case 0x27: {  // throw vAA (11x)
                const uint32_t objectReg = first >> 8u;
                if (!validRegister(frame, objectReg))
                    return invalidInstruction(out, pc, opcode,
                                              "DEX throw register exceeds frame");
                const DexRegister exception = frame.registers[objectReg];
                if (exception == 0) {
                    markRuntimeError(out, pc, opcode);
                    return core::Status::error(core::StatusCode::InvalidArgument,
                                               "DEX throw null requires NullPointerException materialization");
                }
                bool caught = false;
                auto status = routeException(exception, pc, opcode, caught);
                if (!status) return status;
                if (!caught) return core::Status::ok();
                break;
            }
            case 0x28: {
                const int32_t delta = static_cast<int8_t>(first >> 8u);
                uint32_t target = 0;
                if (delta == 0 || !branchTarget(pc, delta, code.instructions.size(), target)) {
                    return invalidInstruction(out, pc, opcode, "DEX goto target is invalid");
                }
                frame.dexPc = target;
                break;
            }
            case 0x29: {
                if (!validCodeRange(code, pc, 2) || (first >> 8u) != 0) {
                    return invalidInstruction(out, pc, opcode, "malformed DEX goto/16");
                }
                const int32_t delta = static_cast<int16_t>(code.instructions[pc + 1]);
                uint32_t target = 0;
                if (delta == 0 || !branchTarget(pc, delta, code.instructions.size(), target)) {
                    return invalidInstruction(out, pc, opcode, "DEX goto/16 target is invalid");
                }
                frame.dexPc = target;
                break;
            }
            case 0x2a: {
                if (!validCodeRange(code, pc, 3) || (first >> 8u) != 0) {
                    return invalidInstruction(out, pc, opcode, "malformed DEX goto/32");
                }
                const uint32_t raw = static_cast<uint32_t>(code.instructions[pc + 1]) |
                                     (static_cast<uint32_t>(code.instructions[pc + 2]) << 16u);
                const int32_t delta = static_cast<int32_t>(raw);
                uint32_t target = 0;
                if (!branchTarget(pc, delta, code.instructions.size(), target)) {
                    return invalidInstruction(out, pc, opcode, "DEX goto/32 target is invalid");
                }
                frame.dexPc = target;
                break;
            }
            case 0x2b:  // packed-switch vAA, +BBBBBBBB (31t)
            case 0x2c: {  // sparse-switch vAA, +BBBBBBBB (31t)
                if (!validCodeRange(code, pc, 3))
                    return invalidInstruction(out, pc, opcode, "truncated DEX switch");
                const uint32_t testReg = first >> 8u;
                if (!validRegister(frame, testReg))
                    return invalidInstruction(out, pc, opcode, "DEX switch register exceeds frame");
                const uint32_t rawOffset = static_cast<uint32_t>(code.instructions[pc + 1]) |
                                           (static_cast<uint32_t>(code.instructions[pc + 2]) << 16u);
                const int32_t payloadDelta = static_cast<int32_t>(rawOffset);
                const int64_t payload64 = static_cast<int64_t>(pc) + payloadDelta;
                if (payload64 < 0 || payload64 + 2 > static_cast<int64_t>(code.instructions.size()))
                    return invalidInstruction(out, pc, opcode, "DEX switch payload target is invalid");
                const uint32_t payload = static_cast<uint32_t>(payload64);
                const uint16_t expectedSignature = opcode == 0x2b ? 0x0100u : 0x0200u;
                if (code.instructions[payload] != expectedSignature)
                    return invalidInstruction(out, pc, opcode, "DEX switch payload signature is invalid");
                const uint32_t count = code.instructions[payload + 1];
                auto readS32 = [&](uint32_t unit) -> int32_t {
                    const uint32_t raw = static_cast<uint32_t>(code.instructions[unit]) |
                                         (static_cast<uint32_t>(code.instructions[unit + 1]) << 16u);
                    return static_cast<int32_t>(raw);
                };
                const uint32_t key = frame.registers[testReg];
                bool matched = false;
                int32_t targetDelta = 0;
                if (opcode == 0x2b) {
                    const uint64_t required = 4ull + static_cast<uint64_t>(count) * 2ull;
                    if (payload + required > code.instructions.size())
                        return invalidInstruction(out, pc, opcode, "DEX packed-switch payload is truncated");
                    const int32_t firstKey = readS32(payload + 2u);
                    const int64_t index = static_cast<int64_t>(asSigned32(key)) - firstKey;
                    if (index >= 0 && index < static_cast<int64_t>(count)) {
                        matched = true;
                        targetDelta = readS32(payload + 4u + static_cast<uint32_t>(index) * 2u);
                    }
                } else {
                    const uint64_t required = 2ull + static_cast<uint64_t>(count) * 4ull;
                    if (payload + required > code.instructions.size())
                        return invalidInstruction(out, pc, opcode, "DEX sparse-switch payload is truncated");
                    const int32_t test = asSigned32(key);
                    for (uint32_t index = 0; index < count; ++index) {
                        if (readS32(payload + 2u + index * 2u) == test) {
                            matched = true;
                            targetDelta = readS32(payload + 2u + count * 2u + index * 2u);
                            break;
                        }
                    }
                }
                if (!matched) {
                    frame.dexPc = pc + 3;
                    break;
                }
                uint32_t target = 0;
                if (!branchTarget(pc, targetDelta, code.instructions.size(), target))
                    return invalidInstruction(out, pc, opcode, "DEX switch branch target is invalid");
                frame.dexPc = target;
                break;
            }
            case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: {
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX if-test");
                }
                const uint32_t lhsReg = (first >> 8u) & 0x0fu;
                const uint32_t rhsReg = (first >> 12u) & 0x0fu;
                if (!validRegister(frame, lhsReg) || !validRegister(frame, rhsReg)) {
                    return invalidInstruction(out, pc, opcode, "DEX if-test register exceeds frame");
                }
                const int32_t lhs = asSigned32(frame.registers[lhsReg]);
                const int32_t rhs = asSigned32(frame.registers[rhsReg]);
                bool take = false;
                switch (opcode) {
                    case 0x32: take = lhs == rhs; break;
                    case 0x33: take = lhs != rhs; break;
                    case 0x34: take = lhs < rhs; break;
                    case 0x35: take = lhs >= rhs; break;
                    case 0x36: take = lhs > rhs; break;
                    case 0x37: take = lhs <= rhs; break;
                    default: break;
                }
                if (!take) {
                    frame.dexPc = pc + 2;
                    break;
                }
                const int32_t delta = static_cast<int16_t>(code.instructions[pc + 1]);
                uint32_t target = 0;
                if (delta == 0 || !branchTarget(pc, delta, code.instructions.size(), target)) {
                    return invalidInstruction(out, pc, opcode, "DEX if-test target is invalid");
                }
                frame.dexPc = target;
                break;
            }
            case 0x38: case 0x39: case 0x3a: case 0x3b: case 0x3c: case 0x3d: {
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX if-testz");
                }
                const uint32_t reg = first >> 8u;
                if (!validRegister(frame, reg)) {
                    return invalidInstruction(out, pc, opcode, "DEX if-testz register exceeds frame");
                }
                const int32_t value = asSigned32(frame.registers[reg]);
                bool take = false;
                switch (opcode) {
                    case 0x38: take = value == 0; break;
                    case 0x39: take = value != 0; break;
                    case 0x3a: take = value < 0; break;
                    case 0x3b: take = value >= 0; break;
                    case 0x3c: take = value > 0; break;
                    case 0x3d: take = value <= 0; break;
                    default: break;
                }
                if (!take) {
                    frame.dexPc = pc + 2;
                    break;
                }
                const int32_t delta = static_cast<int16_t>(code.instructions[pc + 1]);
                uint32_t target = 0;
                if (delta == 0 || !branchTarget(pc, delta, code.instructions.size(), target)) {
                    return invalidInstruction(out, pc, opcode, "DEX if-testz target is invalid");
                }
                frame.dexPc = target;
                break;
            }
            case 0x44: case 0x45: case 0x46: case 0x47: case 0x48: case 0x49: case 0x4a:
            case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f: case 0x50: case 0x51: {
                if (!validCodeRange(code, pc, 2)) return invalidInstruction(out, pc, opcode, "truncated DEX array access");
                const uint32_t valueReg = first >> 8u;
                const uint16_t regs = code.instructions[pc + 1];
                const uint32_t arrayReg = regs & 0xffu;
                const uint32_t indexReg = regs >> 8u;
                if (!validRegister(frame, valueReg) || !validRegister(frame, arrayReg) || !validRegister(frame, indexReg))
                    return invalidInstruction(out, pc, opcode, "DEX array access register exceeds frame");
                const bool write = opcode >= 0x4b;
                const uint8_t family = write ? static_cast<uint8_t>(opcode - 0x4b) : static_cast<uint8_t>(opcode - 0x44);
                const bool wide = family == 1;
                const bool objectValue = family == 2;
                if (wide && !validWideRegister(frame, valueReg))
                    return invalidInstruction(out, pc, opcode, "DEX wide array register pair exceeds frame");
                const DexValueKind expected = wide ? DexValueKind::Wide64 :
                    (objectValue ? DexValueKind::ObjectReference : DexValueKind::Int32);
                if (write) {
                    DexResult value{expected, wide ? readWide(frame, valueReg) : frame.registers[valueReg]};
                    auto status = dispatchArrayWrite(delegate, opcode, pc, frame.registers[arrayReg],
                                                     frame.registers[indexReg], value, out);
                    if (!status) return status;
                } else {
                    DexResult value;
                    auto status = dispatchArrayRead(delegate, opcode, pc, frame.registers[arrayReg],
                                                    frame.registers[indexReg], value, out);
                    if (!status) return status;
                    if (value.kind != expected) return invalidInstruction(out, pc, opcode, "DEX array runtime returned wrong value kind");
                    if (wide) writeWide(frame, valueReg, value.bits);
                    else frame.registers[valueReg] = static_cast<uint32_t>(value.bits);
                }
                frame.dexPc = pc + 2;
                break;
            }
            case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: case 0x58:
            case 0x59: case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5e: case 0x5f: {
                if (!validCodeRange(code, pc, 2)) return invalidInstruction(out, pc, opcode, "truncated DEX instance field access");
                const uint32_t valueReg = (first >> 8u) & 0x0fu;
                const uint32_t objectReg = (first >> 12u) & 0x0fu;
                if (!validRegister(frame, valueReg) || !validRegister(frame, objectReg))
                    return invalidInstruction(out, pc, opcode, "DEX instance field register exceeds frame");
                const bool write = opcode >= 0x59;
                const uint8_t family = write ? static_cast<uint8_t>(opcode - 0x59) : static_cast<uint8_t>(opcode - 0x52);
                const bool wide = family == 1;
                const bool objectValue = family == 2;
                if (wide && !validWideRegister(frame, valueReg))
                    return invalidInstruction(out, pc, opcode, "DEX wide instance field register pair exceeds frame");
                DexResult value;
                if (write) {
                    value.kind = wide ? DexValueKind::Wide64 : (objectValue ? DexValueKind::ObjectReference : DexValueKind::Int32);
                    value.bits = wide ? readWide(frame, valueReg) : frame.registers[valueReg];
                    auto status = dispatchFieldWrite(delegate, false, opcode, pc, code.instructions[pc + 1],
                                                     frame.registers[objectReg], value, out);
                    if (!status) return status;
                } else {
                    auto status = dispatchFieldRead(delegate, false, opcode, pc, code.instructions[pc + 1],
                                                    frame.registers[objectReg], value, out);
                    if (!status) return status;
                    const DexValueKind expected = wide ? DexValueKind::Wide64 : (objectValue ? DexValueKind::ObjectReference : DexValueKind::Int32);
                    if (value.kind != expected) return invalidInstruction(out, pc, opcode, "DEX instance field runtime returned wrong value kind");
                    if (wide) writeWide(frame, valueReg, value.bits); else frame.registers[valueReg] = static_cast<uint32_t>(value.bits);
                }
                frame.dexPc = pc + 2;
                break;
            }
            case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66:
            case 0x67: case 0x68: case 0x69: case 0x6a: case 0x6b: case 0x6c: case 0x6d: {
                if (!validCodeRange(code, pc, 2)) return invalidInstruction(out, pc, opcode, "truncated DEX static field access");
                const uint32_t valueReg = first >> 8u;
                if (!validRegister(frame, valueReg)) return invalidInstruction(out, pc, opcode, "DEX static field register exceeds frame");
                const bool write = opcode >= 0x67;
                const uint8_t family = write ? static_cast<uint8_t>(opcode - 0x67) : static_cast<uint8_t>(opcode - 0x60);
                const bool wide = family == 1;
                const bool objectValue = family == 2;
                if (wide && !validWideRegister(frame, valueReg)) return invalidInstruction(out, pc, opcode, "DEX wide static field register pair exceeds frame");
                DexResult value;
                if (write) {
                    value.kind = wide ? DexValueKind::Wide64 : (objectValue ? DexValueKind::ObjectReference : DexValueKind::Int32);
                    value.bits = wide ? readWide(frame, valueReg) : frame.registers[valueReg];
                    auto status = dispatchFieldWrite(delegate, true, opcode, pc, code.instructions[pc + 1], 0, value, out);
                    if (!status) return status;
                } else {
                    auto status = dispatchFieldRead(delegate, true, opcode, pc, code.instructions[pc + 1], 0, value, out);
                    if (!status) return status;
                    const DexValueKind expected = wide ? DexValueKind::Wide64 : (objectValue ? DexValueKind::ObjectReference : DexValueKind::Int32);
                    if (value.kind != expected) return invalidInstruction(out, pc, opcode, "DEX static field runtime returned wrong value kind");
                    if (wide) writeWide(frame, valueReg, value.bits); else frame.registers[valueReg] = static_cast<uint32_t>(value.bits);
                }
                frame.dexPc = pc + 2;
                break;
            }
            case 0x6e: case 0x6f: case 0x70: case 0x71: case 0x72: {
                if (!validCodeRange(code, pc, 3)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX invoke-kind");
                }
                const uint32_t argumentCount = first >> 12u;
                const uint32_t registerG = (first >> 8u) & 0x0fu;
                if (argumentCount > 5 || argumentCount > code.outsSize) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX invoke-kind argument count exceeds call frame");
                }
                const uint16_t packed = code.instructions[pc + 2];
                const std::array<uint32_t, 5> registerIndices = {
                    static_cast<uint32_t>(packed & 0x0fu),
                    static_cast<uint32_t>((packed >> 4u) & 0x0fu),
                    static_cast<uint32_t>((packed >> 8u) & 0x0fu),
                    static_cast<uint32_t>((packed >> 12u) & 0x0fu),
                    registerG,
                };
                std::array<DexRegister, 5> arguments{};
                for (uint32_t index = 0; index < argumentCount; ++index) {
                    if (!validRegister(frame, registerIndices[index])) {
                        return invalidInstruction(out, pc, opcode,
                                                  "DEX invoke-kind argument register exceeds frame");
                    }
                    arguments[index] = frame.registers[registerIndices[index]];
                }

                DexResult result;
                auto status = dispatchInvoke(delegate, opcode, pc,
                                             code.instructions[pc + 1],
                                             std::span<const DexRegister>(arguments.data(), argumentCount),
                                             result, out);
                if (!status) {
                    if (delegate == nullptr) return status;
                    DexRegister exception = 0;
                    if (delegate->takePendingException(exception)) {
                        bool caught = false;
                        auto routeStatus = routeException(exception, pc, opcode, caught);
                        if (!routeStatus) return routeStatus;
                        if (!caught) return core::Status::ok();
                        break;
                    }
                    markRuntimeError(out, pc, opcode);
                    return status;
                }
                frame.dexPc = pc + 3;
                if (result.kind != DexValueKind::Void) {
                    pendingInvokeResult = result;
                    pendingResultPc = frame.dexPc;
                }
                break;
            }
            case 0x74: case 0x75: case 0x76: case 0x77: case 0x78: {
                if (!validCodeRange(code, pc, 3)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX invoke-kind/range");
                }
                const uint32_t argumentCount = first >> 8u;
                const uint32_t firstRegister = code.instructions[pc + 2];
                if (argumentCount > code.outsSize) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX invoke-kind/range argument count exceeds call frame");
                }
                if (argumentCount != 0 &&
                    (firstRegister >= frame.registers.size() ||
                     argumentCount > frame.registers.size() - firstRegister)) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX invoke-kind/range registers exceed frame");
                }
                std::span<const DexRegister> arguments;
                if (argumentCount != 0) {
                    arguments = std::span<const DexRegister>(
                        frame.registers.data() + firstRegister, argumentCount);
                }

                DexResult result;
                auto status = dispatchInvoke(delegate, opcode, pc,
                                             code.instructions[pc + 1], arguments,
                                             result, out);
                if (!status) {
                    if (delegate == nullptr) return status;
                    DexRegister exception = 0;
                    if (delegate->takePendingException(exception)) {
                        bool caught = false;
                        auto routeStatus = routeException(exception, pc, opcode, caught);
                        if (!routeStatus) return routeStatus;
                        if (!caught) return core::Status::ok();
                        break;
                    }
                    markRuntimeError(out, pc, opcode);
                    return status;
                }
                frame.dexPc = pc + 3;
                if (result.kind != DexValueKind::Void) {
                    pendingInvokeResult = result;
                    pendingResultPc = frame.dexPc;
                }
                break;
            }
            case 0x90: case 0x91: case 0x92: case 0x93: case 0x94:
            case 0x95: case 0x96: case 0x97: case 0x98: case 0x99: case 0x9a: {  // int (23x)
                if (!validCodeRange(code, pc, 2))
                    return invalidInstruction(out, pc, opcode, "truncated DEX int binary operation");
                const uint32_t dst = first >> 8u;
                const uint16_t regs = code.instructions[pc + 1];
                const uint32_t lhsReg = regs & 0xffu;
                const uint32_t rhsReg = regs >> 8u;
                if (!validRegister(frame, dst) || !validRegister(frame, lhsReg) || !validRegister(frame, rhsReg))
                    return invalidInstruction(out, pc, opcode, "DEX int binary register exceeds frame");
                uint32_t value = 0;
                auto status = applyIntBinaryOperation(opcode, frame.registers[lhsReg], frame.registers[rhsReg],
                                                      pc, value, out);
                if (!status) return status;
                frame.registers[dst] = value;
                frame.dexPc = pc + 2;
                break;
            }
            case 0xb0: case 0xb1: case 0xb2: case 0xb3: case 0xb4:
            case 0xb5: case 0xb6: case 0xb7: case 0xb8: case 0xb9: case 0xba: {  // int/2addr (12x)
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const uint32_t rhsReg = (first >> 12u) & 0x0fu;
                if (!validRegister(frame, dst) || !validRegister(frame, rhsReg))
                    return invalidInstruction(out, pc, opcode, "DEX int/2addr register exceeds frame");
                uint32_t value = 0;
                auto status = applyIntBinaryOperation(opcode, frame.registers[dst], frame.registers[rhsReg],
                                                      pc, value, out);
                if (!status) return status;
                frame.registers[dst] = value;
                frame.dexPc = pc + 1;
                break;
            }
            case 0xd0: case 0xd1: case 0xd2: case 0xd3:
            case 0xd4: case 0xd5: case 0xd6: case 0xd7: {  // int/lit16 (22s)
                if (!validCodeRange(code, pc, 2))
                    return invalidInstruction(out, pc, opcode, "truncated DEX int/lit16");
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const uint32_t src = (first >> 12u) & 0x0fu;
                if (!validRegister(frame, dst) || !validRegister(frame, src))
                    return invalidInstruction(out, pc, opcode, "DEX int/lit16 register exceeds frame");
                const int32_t literal = static_cast<int16_t>(code.instructions[pc + 1]);
                uint32_t value = 0;
                auto status = applyIntLiteralOperation(opcode, frame.registers[src], literal, pc, value, out);
                if (!status) return status;
                frame.registers[dst] = value;
                frame.dexPc = pc + 2;
                break;
            }
            case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd:
            case 0xde: case 0xdf: case 0xe0: case 0xe1: case 0xe2: {  // int/lit8 (22b)
                if (!validCodeRange(code, pc, 2))
                    return invalidInstruction(out, pc, opcode, "truncated DEX int/lit8");
                const uint32_t dst = first >> 8u;
                const uint16_t second = code.instructions[pc + 1];
                const uint32_t src = second & 0xffu;
                const int32_t literal = static_cast<int8_t>(second >> 8u);
                if (!validRegister(frame, dst) || !validRegister(frame, src))
                    return invalidInstruction(out, pc, opcode, "DEX int/lit8 register exceeds frame");
                uint32_t value = 0;
                auto status = applyIntLiteralOperation(opcode, frame.registers[src], literal, pc, value, out);
                if (!status) return status;
                frame.registers[dst] = value;
                frame.dexPc = pc + 2;
                break;
            }
            default:
                out.exit = DexInterpreterExit::UnhandledOpcode;
                out.dexPc = pc;
                out.opcode = opcode;
                return core::Status::error(
                    core::StatusCode::Unsupported,
                    "DEX opcode " + std::to_string(static_cast<unsigned>(opcode)) +
                        " at code-unit pc " + std::to_string(pc) +
                        " is not implemented by the baseline interpreter");
        }

        if (frame.dexPc >= code.instructions.size()) {
            return invalidInstruction(out, pc, opcode,
                                      "DEX execution fell off the end of the method");
        }
    }

    out.exit = DexInterpreterExit::StepLimitExceeded;
    out.dexPc = frame.dexPc;
    out.opcode = static_cast<uint8_t>(code.instructions[frame.dexPc] & 0xffu);
    return core::Status::error(core::StatusCode::Unsupported,
                               "DEX interpreter step limit exceeded");
}

core::Status interpretDexCode(const DexCodeItemView& code,
                              DexFrame& frame,
                              uint64_t maxSteps,
                              DexInterpreterOutcome& out) {
    return interpretDexCode(code, frame, nullptr, maxSteps, out);
}

}  // namespace mosaic::android
