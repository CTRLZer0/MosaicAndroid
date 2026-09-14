#include "DexInterpreterInternal.h"

#include <bit>
#include <cmath>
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


uint64_t arithmeticShiftRight64(uint64_t value, uint32_t distance) noexcept {
    distance &= 63u;
    if (distance == 0) return value;
    const uint64_t shifted = value >> distance;
    if ((value & 0x8000000000000000ULL) == 0) return shifted;
    return shifted | (~uint64_t{0} << (64u - distance));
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


core::Status applyLongBinaryOperation(uint8_t opcode,
                                      uint64_t lhs,
                                      uint64_t rhs,
                                      uint32_t pc,
                                      uint64_t& value,
                                      DexInterpreterOutcome& out) {
    const uint8_t normalized = opcode >= 0xbbu && opcode <= 0xc5u
        ? static_cast<uint8_t>(opcode - 0x20u) : opcode;
    switch (normalized) {
        case 0x9b: value = lhs + rhs; return core::Status::ok();
        case 0x9c: value = lhs - rhs; return core::Status::ok();
        case 0x9d: value = lhs * rhs; return core::Status::ok();
        case 0x9e: {
            const int64_t divisor = static_cast<int64_t>(rhs);
            if (divisor == 0) {
                markRuntimeError(out, pc, opcode);
                return core::Status::error(core::StatusCode::InvalidArgument,
                                           "DEX long division would throw ArithmeticException");
            }
            const int64_t dividend = static_cast<int64_t>(lhs);
            value = dividend == std::numeric_limits<int64_t>::min() && divisor == -1
                ? static_cast<uint64_t>(std::numeric_limits<int64_t>::min())
                : static_cast<uint64_t>(dividend / divisor);
            return core::Status::ok();
        }
        case 0x9f: {
            const int64_t divisor = static_cast<int64_t>(rhs);
            if (divisor == 0) {
                markRuntimeError(out, pc, opcode);
                return core::Status::error(core::StatusCode::InvalidArgument,
                                           "DEX long remainder would throw ArithmeticException");
            }
            const int64_t dividend = static_cast<int64_t>(lhs);
            value = dividend == std::numeric_limits<int64_t>::min() && divisor == -1
                ? 0u : static_cast<uint64_t>(dividend % divisor);
            return core::Status::ok();
        }
        case 0xa0: value = lhs & rhs; return core::Status::ok();
        case 0xa1: value = lhs | rhs; return core::Status::ok();
        case 0xa2: value = lhs ^ rhs; return core::Status::ok();
        case 0xa3: value = lhs << (static_cast<uint32_t>(rhs) & 63u); return core::Status::ok();
        case 0xa4: value = arithmeticShiftRight64(lhs, static_cast<uint32_t>(rhs)); return core::Status::ok();
        case 0xa5: value = lhs >> (static_cast<uint32_t>(rhs) & 63u); return core::Status::ok();
        default:
            return core::Status::error(core::StatusCode::InternalError,
                                       "DEX long binary helper received an unrelated opcode");
    }
}


core::Status applyFloatBinaryOperation(uint8_t opcode,
                                       uint32_t lhsBits,
                                       uint32_t rhsBits,
                                       uint32_t& value) {
    const uint8_t normalized = opcode >= 0xc6u && opcode <= 0xcau
        ? static_cast<uint8_t>(opcode - 0x20u) : opcode;
    const float lhs = std::bit_cast<float>(lhsBits);
    const float rhs = std::bit_cast<float>(rhsBits);
    float result = 0.0f;
    switch (normalized) {
        case 0xa6: result = lhs + rhs; break;
        case 0xa7: result = lhs - rhs; break;
        case 0xa8: result = lhs * rhs; break;
        case 0xa9: result = lhs / rhs; break;
        case 0xaa: result = std::fmod(lhs, rhs); break;
        default: return core::Status::error(core::StatusCode::InternalError,
                                            "DEX float binary helper received unrelated opcode");
    }
    value = std::bit_cast<uint32_t>(result);
    return core::Status::ok();
}

core::Status applyDoubleBinaryOperation(uint8_t opcode,
                                        uint64_t lhsBits,
                                        uint64_t rhsBits,
                                        uint64_t& value) {
    const uint8_t normalized = opcode >= 0xcbu && opcode <= 0xcfu
        ? static_cast<uint8_t>(opcode - 0x20u) : opcode;
    const double lhs = std::bit_cast<double>(lhsBits);
    const double rhs = std::bit_cast<double>(rhsBits);
    double result = 0.0;
    switch (normalized) {
        case 0xab: result = lhs + rhs; break;
        case 0xac: result = lhs - rhs; break;
        case 0xad: result = lhs * rhs; break;
        case 0xae: result = lhs / rhs; break;
        case 0xaf: result = std::fmod(lhs, rhs); break;
        default: return core::Status::error(core::StatusCode::InternalError,
                                            "DEX double binary helper received unrelated opcode");
    }
    value = std::bit_cast<uint64_t>(result);
    return core::Status::ok();
}


}  // namespace mosaic::android
