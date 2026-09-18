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
#include "DexInterpreterInternal.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>

namespace mosaic::android {
namespace {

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

bool branchTarget(uint32_t pc, int64_t delta, size_t instructionCount, uint32_t& target) {
    const int64_t destination = static_cast<int64_t>(pc) + delta;
    if (destination < 0 || destination >= static_cast<int64_t>(instructionCount)) return false;
    target = static_cast<uint32_t>(destination);
    return true;
}

}  // namespace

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
            // DEX handlers may ignore the thrown object entirely. move-exception is
            // required only when bytecode consumes it; otherwise the handler begins
            // directly with its first real instruction and the exception is discarded.
            pendingException.reset();
            pendingExceptionPc = std::numeric_limits<uint32_t>::max();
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
            case 0x04: {  // move-wide (12x)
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
            case 0x05: {  // move-wide/from16 (22x)
                if (!validCodeRange(code, pc, 2)) {
                    return invalidInstruction(out, pc, opcode, "truncated DEX move-wide/from16");
                }
                const uint32_t dst = first >> 8u;
                const uint32_t src = code.instructions[pc + 1];
                if (!validWideRegister(frame, dst) || !validWideRegister(frame, src)) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX move-wide/from16 register pair exceeds frame");
                }
                const uint64_t value = readWide(frame, src);
                writeWide(frame, dst, value);
                frame.dexPc = pc + 2;
                break;
            }
            case 0x06: {  // move-wide/16 (32x)
                if (!validCodeRange(code, pc, 3) || (first >> 8u) != 0) {
                    return invalidInstruction(out, pc, opcode, "malformed DEX move-wide/16");
                }
                const uint32_t dst = code.instructions[pc + 1];
                const uint32_t src = code.instructions[pc + 2];
                if (!validWideRegister(frame, dst) || !validWideRegister(frame, src)) {
                    return invalidInstruction(out, pc, opcode,
                                              "DEX move-wide/16 register pair exceeds frame");
                }
                const uint64_t value = readWide(frame, src);
                writeWide(frame, dst, value);
                frame.dexPc = pc + 3;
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
                    std::string detail;
                    if (delegate != nullptr &&
                        delegate->describeTypeCheck(code.instructions[pc + 1],
                                                    frame.registers[objectReg], detail))
                        detail.insert(0, ": ");
                    markRuntimeError(out, pc, opcode);
                    return core::Status::error(
                        core::StatusCode::InvalidArgument,
                        "DEX check-cast at code-unit pc " + std::to_string(pc) +
                            " rejected object handle " + std::to_string(frame.registers[objectReg]) +
                            " for type_idx " + std::to_string(code.instructions[pc + 1]) + detail);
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
                if (frame.registers[objectReg] == 0) {
                    // DEX/Java: null is accepted by check-cast but never satisfies instanceof.
                    frame.registers[dst] = 0;
                    frame.dexPc = pc + 2;
                    break;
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
            case 0x2d: case 0x2e: case 0x2f: case 0x30: case 0x31: {
                if (!validCodeRange(code, pc, 2))
                    return invalidInstruction(out, pc, opcode, "truncated DEX compare operation");
                const uint32_t dst = first >> 8u;
                const uint16_t regs = code.instructions[pc + 1];
                const uint32_t lhsReg = regs & 0xffu;
                const uint32_t rhsReg = regs >> 8u;
                if (!validRegister(frame, dst))
                    return invalidInstruction(out, pc, opcode, "DEX compare destination exceeds frame");
                int32_t comparison = 0;
                if (opcode == 0x31) {
                    if (!validWideRegister(frame, lhsReg) || !validWideRegister(frame, rhsReg))
                        return invalidInstruction(out, pc, opcode, "DEX cmp-long register pair exceeds frame");
                    const int64_t lhs = static_cast<int64_t>(readWide(frame, lhsReg));
                    const int64_t rhs = static_cast<int64_t>(readWide(frame, rhsReg));
                    comparison = lhs < rhs ? -1 : (lhs > rhs ? 1 : 0);
                } else if (opcode == 0x2d || opcode == 0x2e) {
                    if (!validRegister(frame, lhsReg) || !validRegister(frame, rhsReg))
                        return invalidInstruction(out, pc, opcode, "DEX cmp-float register exceeds frame");
                    const float lhs = std::bit_cast<float>(frame.registers[lhsReg]);
                    const float rhs = std::bit_cast<float>(frame.registers[rhsReg]);
                    if (std::isnan(lhs) || std::isnan(rhs)) comparison = opcode == 0x2d ? -1 : 1;
                    else comparison = lhs < rhs ? -1 : (lhs > rhs ? 1 : 0);
                } else {
                    if (!validWideRegister(frame, lhsReg) || !validWideRegister(frame, rhsReg))
                        return invalidInstruction(out, pc, opcode, "DEX cmp-double register pair exceeds frame");
                    const double lhs = std::bit_cast<double>(readWide(frame, lhsReg));
                    const double rhs = std::bit_cast<double>(readWide(frame, rhsReg));
                    if (std::isnan(lhs) || std::isnan(rhs)) comparison = opcode == 0x2f ? -1 : 1;
                    else comparison = lhs < rhs ? -1 : (lhs > rhs ? 1 : 0);
                }
                frame.registers[dst] = static_cast<uint32_t>(comparison);
                frame.dexPc = pc + 2;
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
            case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f: case 0x80:
            case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86:
            case 0x87: case 0x88: case 0x89: case 0x8a: case 0x8b: case 0x8c:
            case 0x8d: case 0x8e: case 0x8f: {
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const uint32_t src = (first >> 12u) & 0x0fu;
                if (!validRegister(frame, dst) || !validRegister(frame, src))
                    return invalidInstruction(out, pc, opcode, "DEX unary/conversion register exceeds frame");
                switch (opcode) {
                    case 0x7b:
                        frame.registers[dst] = 0u - frame.registers[src];
                        break;
                    case 0x7c:
                        frame.registers[dst] = ~frame.registers[src];
                        break;
                    case 0x7d:
                    case 0x7e: {
                        if (!validWideRegister(frame, dst) || !validWideRegister(frame, src))
                            return invalidInstruction(out, pc, opcode, "DEX long unary register pair exceeds frame");
                        const uint64_t input = readWide(frame, src);
                        writeWide(frame, dst, opcode == 0x7d ? (0ULL - input) : ~input);
                        break;
                    }
                    case 0x7f:
                        frame.registers[dst] = std::bit_cast<uint32_t>(-std::bit_cast<float>(frame.registers[src]));
                        break;
                    case 0x80: {
                        if (!validWideRegister(frame, dst) || !validWideRegister(frame, src))
                            return invalidInstruction(out, pc, opcode, "DEX neg-double register pair exceeds frame");
                        writeWide(frame, dst, std::bit_cast<uint64_t>(-std::bit_cast<double>(readWide(frame, src))));
                        break;
                    }
                    case 0x81: {
                        if (!validWideRegister(frame, dst))
                            return invalidInstruction(out, pc, opcode, "DEX int-to-long destination pair exceeds frame");
                        const int64_t value = static_cast<int64_t>(asSigned32(frame.registers[src]));
                        writeWide(frame, dst, static_cast<uint64_t>(value));
                        break;
                    }
                    case 0x82: {
                        const float value = static_cast<float>(asSigned32(frame.registers[src]));
                        frame.registers[dst] = std::bit_cast<uint32_t>(value);
                        break;
                    }
                    case 0x83: {
                        if (!validWideRegister(frame, dst))
                            return invalidInstruction(out, pc, opcode, "DEX int-to-double destination pair exceeds frame");
                        const double value = static_cast<double>(asSigned32(frame.registers[src]));
                        writeWide(frame, dst, std::bit_cast<uint64_t>(value));
                        break;
                    }
                    case 0x84:
                        if (!validWideRegister(frame, src))
                            return invalidInstruction(out, pc, opcode, "DEX long-to-int source pair exceeds frame");
                        frame.registers[dst] = static_cast<uint32_t>(readWide(frame, src));
                        break;
                    case 0x85: {
                        if (!validWideRegister(frame, src)) return invalidInstruction(out, pc, opcode, "DEX long-to-float source pair exceeds frame");
                        frame.registers[dst] = std::bit_cast<uint32_t>(static_cast<float>(static_cast<int64_t>(readWide(frame, src))));
                        break;
                    }
                    case 0x86: {
                        if (!validWideRegister(frame, dst) || !validWideRegister(frame, src)) return invalidInstruction(out, pc, opcode, "DEX long-to-double register pair exceeds frame");
                        writeWide(frame, dst, std::bit_cast<uint64_t>(static_cast<double>(static_cast<int64_t>(readWide(frame, src)))));
                        break;
                    }
                    case 0x87: {
                        const float input = std::bit_cast<float>(frame.registers[src]);
                        int32_t value = 0;
                        if (std::isnan(input)) value = 0;
                        else if (input >= static_cast<float>(std::numeric_limits<int32_t>::max())) value = std::numeric_limits<int32_t>::max();
                        else if (input <= static_cast<float>(std::numeric_limits<int32_t>::min())) value = std::numeric_limits<int32_t>::min();
                        else value = static_cast<int32_t>(input);
                        frame.registers[dst] = static_cast<uint32_t>(value);
                        break;
                    }
                    case 0x88: {
                        if (!validWideRegister(frame, dst)) return invalidInstruction(out, pc, opcode, "DEX float-to-long destination pair exceeds frame");
                        const float input = std::bit_cast<float>(frame.registers[src]);
                        int64_t value = 0;
                        if (std::isnan(input)) value = 0;
                        else if (input >= static_cast<float>(std::numeric_limits<int64_t>::max())) value = std::numeric_limits<int64_t>::max();
                        else if (input <= static_cast<float>(std::numeric_limits<int64_t>::min())) value = std::numeric_limits<int64_t>::min();
                        else value = static_cast<int64_t>(input);
                        writeWide(frame, dst, static_cast<uint64_t>(value));
                        break;
                    }
                    case 0x89: {
                        if (!validWideRegister(frame, dst)) return invalidInstruction(out, pc, opcode, "DEX float-to-double destination pair exceeds frame");
                        writeWide(frame, dst, std::bit_cast<uint64_t>(static_cast<double>(std::bit_cast<float>(frame.registers[src]))));
                        break;
                    }
                    case 0x8a: case 0x8b: case 0x8c: {
                        if (!validWideRegister(frame, src)) return invalidInstruction(out, pc, opcode, "DEX double conversion source pair exceeds frame");
                        const double input = std::bit_cast<double>(readWide(frame, src));
                        if (opcode == 0x8a) {
                            int32_t value = 0;
                            if (std::isnan(input)) value = 0;
                            else if (input >= static_cast<double>(std::numeric_limits<int32_t>::max())) value = std::numeric_limits<int32_t>::max();
                            else if (input <= static_cast<double>(std::numeric_limits<int32_t>::min())) value = std::numeric_limits<int32_t>::min();
                            else value = static_cast<int32_t>(input);
                            frame.registers[dst] = static_cast<uint32_t>(value);
                        } else if (opcode == 0x8b) {
                            if (!validWideRegister(frame, dst)) return invalidInstruction(out, pc, opcode, "DEX double-to-long destination pair exceeds frame");
                            int64_t value = 0;
                            if (std::isnan(input)) value = 0;
                            else if (input >= static_cast<double>(std::numeric_limits<int64_t>::max())) value = std::numeric_limits<int64_t>::max();
                            else if (input <= static_cast<double>(std::numeric_limits<int64_t>::min())) value = std::numeric_limits<int64_t>::min();
                            else value = static_cast<int64_t>(input);
                            writeWide(frame, dst, static_cast<uint64_t>(value));
                        } else {
                            frame.registers[dst] = std::bit_cast<uint32_t>(static_cast<float>(input));
                        }
                        break;
                    }
                    case 0x8d:
                        frame.registers[dst] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(frame.registers[src])));
                        break;
                    case 0x8e:
                        frame.registers[dst] = frame.registers[src] & 0xffffu;
                        break;
                    case 0x8f:
                        frame.registers[dst] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(frame.registers[src])));
                        break;
                    default: break;
                }
                frame.dexPc = pc + 1;
                break;
            }
            case 0x9b: case 0x9c: case 0x9d: case 0x9e: case 0x9f:
            case 0xa0: case 0xa1: case 0xa2: case 0xa3: case 0xa4: case 0xa5: {
                if (!validCodeRange(code, pc, 2))
                    return invalidInstruction(out, pc, opcode, "truncated DEX long binary operation");
                const uint32_t dst = first >> 8u;
                const uint16_t regs = code.instructions[pc + 1];
                const uint32_t lhsReg = regs & 0xffu;
                const uint32_t rhsReg = regs >> 8u;
                if (!validWideRegister(frame, dst) || !validWideRegister(frame, lhsReg) || !validRegister(frame, rhsReg))
                    return invalidInstruction(out, pc, opcode, "DEX long binary register exceeds frame");
                const bool shift = opcode >= 0xa3;
                if (!shift && !validWideRegister(frame, rhsReg))
                    return invalidInstruction(out, pc, opcode, "DEX long binary rhs pair exceeds frame");
                const uint64_t rhs = shift ? static_cast<uint64_t>(frame.registers[rhsReg]) : readWide(frame, rhsReg);
                uint64_t value = 0;
                auto status = applyLongBinaryOperation(opcode, readWide(frame, lhsReg), rhs, pc, value, out);
                if (!status) return status;
                writeWide(frame, dst, value);
                frame.dexPc = pc + 2;
                break;
            }
            case 0xa6: case 0xa7: case 0xa8: case 0xa9: case 0xaa: {
                if (!validCodeRange(code, pc, 2)) return invalidInstruction(out, pc, opcode, "truncated DEX float binary operation");
                const uint32_t dst = first >> 8u; const uint16_t regs=code.instructions[pc+1];
                const uint32_t lhsReg=regs&0xffu, rhsReg=regs>>8u;
                if(!validRegister(frame,dst)||!validRegister(frame,lhsReg)||!validRegister(frame,rhsReg)) return invalidInstruction(out,pc,opcode,"DEX float binary register exceeds frame");
                uint32_t value=0; auto status=applyFloatBinaryOperation(opcode,frame.registers[lhsReg],frame.registers[rhsReg],value); if(!status)return status;
                frame.registers[dst]=value; frame.dexPc=pc+2; break;
            }
            case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf: {
                if (!validCodeRange(code, pc, 2)) return invalidInstruction(out, pc, opcode, "truncated DEX double binary operation");
                const uint32_t dst=first>>8u; const uint16_t regs=code.instructions[pc+1]; const uint32_t lhsReg=regs&0xffu,rhsReg=regs>>8u;
                if(!validWideRegister(frame,dst)||!validWideRegister(frame,lhsReg)||!validWideRegister(frame,rhsReg)) return invalidInstruction(out,pc,opcode,"DEX double binary register pair exceeds frame");
                uint64_t value=0; auto status=applyDoubleBinaryOperation(opcode,readWide(frame,lhsReg),readWide(frame,rhsReg),value); if(!status)return status;
                writeWide(frame,dst,value); frame.dexPc=pc+2; break;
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
            case 0xbb: case 0xbc: case 0xbd: case 0xbe: case 0xbf:
            case 0xc0: case 0xc1: case 0xc2: case 0xc3: case 0xc4: case 0xc5: {
                const uint32_t dst = (first >> 8u) & 0x0fu;
                const uint32_t rhsReg = (first >> 12u) & 0x0fu;
                if (!validWideRegister(frame, dst) || !validRegister(frame, rhsReg))
                    return invalidInstruction(out, pc, opcode, "DEX long/2addr register exceeds frame");
                const bool shift = opcode >= 0xc3;
                if (!shift && !validWideRegister(frame, rhsReg))
                    return invalidInstruction(out, pc, opcode, "DEX long/2addr rhs pair exceeds frame");
                const uint64_t rhs = shift ? static_cast<uint64_t>(frame.registers[rhsReg]) : readWide(frame, rhsReg);
                uint64_t value = 0;
                auto status = applyLongBinaryOperation(opcode, readWide(frame, dst), rhs, pc, value, out);
                if (!status) return status;
                writeWide(frame, dst, value);
                frame.dexPc = pc + 1;
                break;
            }
            case 0xc6: case 0xc7: case 0xc8: case 0xc9: case 0xca: {
                const uint32_t dst=(first>>8u)&0x0fu, rhs=(first>>12u)&0x0fu;
                if(!validRegister(frame,dst)||!validRegister(frame,rhs)) return invalidInstruction(out,pc,opcode,"DEX float/2addr register exceeds frame");
                uint32_t value=0; auto status=applyFloatBinaryOperation(opcode,frame.registers[dst],frame.registers[rhs],value); if(!status)return status;
                frame.registers[dst]=value; frame.dexPc=pc+1; break;
            }
            case 0xcb: case 0xcc: case 0xcd: case 0xce: case 0xcf: {
                const uint32_t dst=(first>>8u)&0x0fu, rhs=(first>>12u)&0x0fu;
                if(!validWideRegister(frame,dst)||!validWideRegister(frame,rhs)) return invalidInstruction(out,pc,opcode,"DEX double/2addr register pair exceeds frame");
                uint64_t value=0; auto status=applyDoubleBinaryOperation(opcode,readWide(frame,dst),readWide(frame,rhs),value); if(!status)return status;
                writeWide(frame,dst,value); frame.dexPc=pc+1; break;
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
