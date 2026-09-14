#include "DexInterpreterInternal.h"

#include <limits>

namespace mosaic::android {
namespace {
uint32_t arithmeticShiftRight32(uint32_t value, uint32_t distance) noexcept {
    distance &= 31u;
    if (distance == 0) return value;
    const uint32_t shifted = value >> distance;
    if ((value & 0x80000000u) == 0) return shifted;
    return shifted | (~uint32_t{0} << (32u - distance));
}


}  // namespace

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


}  // namespace mosaic::android
