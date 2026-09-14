#pragma once

#include <mosaicandroid/dex/DexInterpreter.h>

namespace mosaic::android {

core::Status invalidInstruction(DexInterpreterOutcome& out, uint32_t pc, uint8_t opcode, const char* message);
core::Status missingDelegate(DexInterpreterOutcome& out, uint32_t pc, uint8_t opcode, std::string_view message);
void markRuntimeError(DexInterpreterOutcome& out, uint32_t pc, uint8_t opcode);
int32_t asSigned32(DexRegister value);

core::Status applyIntBinaryOperation(uint8_t opcode, uint32_t lhs, uint32_t rhs, uint32_t pc, uint32_t& value, DexInterpreterOutcome& out);
core::Status applyIntLiteralOperation(uint8_t opcode, uint32_t source, int32_t literal, uint32_t pc, uint32_t& value, DexInterpreterOutcome& out);
core::Status applyLongBinaryOperation(uint8_t opcode, uint64_t lhs, uint64_t rhs, uint32_t pc, uint64_t& value, DexInterpreterOutcome& out);
core::Status applyFloatBinaryOperation(uint8_t opcode, uint32_t lhs, uint32_t rhs, uint32_t& value);
core::Status applyDoubleBinaryOperation(uint8_t opcode, uint64_t lhs, uint64_t rhs, uint64_t& value);

core::Status dispatchInvoke(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, uint32_t methodIndex, std::span<const DexRegister> arguments, DexResult& result, DexInterpreterOutcome& out);
core::Status dispatchString(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, uint32_t stringIndex, DexRegister& result, DexInterpreterOutcome& out);
core::Status dispatchNewInstance(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, uint32_t typeIndex, DexRegister& result, DexInterpreterOutcome& out);
core::Status dispatchClass(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, uint32_t typeIndex, DexRegister& result, DexInterpreterOutcome& out);
core::Status dispatchTypeCheck(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, uint32_t typeIndex, DexRegister object, bool& result, DexInterpreterOutcome& out);
core::Status dispatchNewArray(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, uint32_t typeIndex, uint32_t length, DexRegister& result, DexInterpreterOutcome& out);
core::Status dispatchFilledArray(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, uint32_t typeIndex, std::span<const DexRegister> values, DexRegister& result, DexInterpreterOutcome& out);
core::Status dispatchArrayLength(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, DexRegister array, uint32_t& result, DexInterpreterOutcome& out);
core::Status dispatchArrayRead(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, DexRegister array, uint32_t index, DexResult& result, DexInterpreterOutcome& out);
core::Status dispatchArrayWrite(DexInterpreterDelegate* delegate, uint8_t opcode, uint32_t pc, DexRegister array, uint32_t index, const DexResult& value, DexInterpreterOutcome& out);
core::Status dispatchFieldRead(DexInterpreterDelegate* delegate, bool isStatic, uint8_t opcode, uint32_t pc, uint32_t fieldIndex, DexRegister object, DexResult& result, DexInterpreterOutcome& out);
core::Status dispatchFieldWrite(DexInterpreterDelegate* delegate, bool isStatic, uint8_t opcode, uint32_t pc, uint32_t fieldIndex, DexRegister object, const DexResult& value, DexInterpreterOutcome& out);

}  // namespace mosaic::android
