/*
 * Mosaic — experimental DEX interpreter contract.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * License: GNU Affero General Public License v3.0
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Module: Baseline register-based Dalvik/DEX interpreter state and execution
 *         contract. Semantics are modelled from AOSP ART's interpreter design
 *         without importing ART's VM/JIT/GC runtime.
 * AOSP reference: platform/art/runtime/interpreter, platform/art/libdexfile/dex.
 * Changelog:
 * - 2026-08-31: delegate const-string and new-instance object creation semantics.
 * - 2026-08-31: delegate invoke-* dispatch through a runtime-neutral semantic boundary.
 * - 2026-08-31: initial register frame, decoder and baseline interpreter API.
 */
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <mosaic/core/Status.h>

namespace mosaic::android {

/// DEX registers are 32-bit slots; wide values occupy two adjacent registers.
using DexRegister = uint32_t;

inline constexpr uint32_t kDexCatchAllTypeIndex = 0xffffffffu;

struct DexCatchHandler {
    uint32_t typeIndex = kDexCatchAllTypeIndex;
    uint32_t address = 0;
};

struct DexTryBlock {
    uint32_t startAddress = 0;
    uint16_t instructionCount = 0;
    std::vector<DexCatchHandler> handlers;
};

struct DexCodeItemView {
    uint16_t registersSize = 0;
    uint16_t insSize = 0;
    uint16_t outsSize = 0;
    uint16_t triesSize = 0;
    uint32_t debugInfoOffset = 0;
    std::span<const uint16_t> instructions;
    std::vector<DexTryBlock> tryBlocks;
};

struct DexFrame {
    std::vector<DexRegister> registers;
    uint32_t dexPc = 0;  // measured in 16-bit code units, matching DEX/AOSP semantics.
};

enum class DexValueKind : uint8_t {
    Void,
    Int32,
    Wide64,
    ObjectReference,
};

struct DexResult {
    DexValueKind kind = DexValueKind::Void;
    uint64_t bits = 0;
};

enum class DexInvokeKind : uint8_t {
    Virtual,
    Super,
    Direct,
    Static,
    Interface,
};

/// Fully decoded invoke-* request. `argumentWords` are the raw 32-bit Dalvik
/// register words in call order; wide arguments therefore occupy two entries.
/// The span is valid only for the duration of `DexInterpreterDelegate::invoke`.
struct DexInvokeRequest {
    DexInvokeKind kind = DexInvokeKind::Virtual;
    uint32_t methodIndex = 0;
    uint32_t dexPc = 0;
    std::span<const DexRegister> argumentWords;
};

struct DexStringRequest {
    uint32_t stringIndex = 0;
    uint32_t dexPc = 0;
};

struct DexTypeRequest {
    uint32_t typeIndex = 0;
    uint32_t dexPc = 0;
};

struct DexFieldRequest {
    uint32_t fieldIndex = 0;
    uint32_t dexPc = 0;
};

/// Runtime-neutral semantic boundary for operations that require class/string
/// metadata or leave the current method. Android object storage, framework
/// dispatch and JNI remain above the opcode engine.
class DexInterpreterDelegate {
public:
    virtual ~DexInterpreterDelegate() = default;

    virtual core::Status invoke(const DexInvokeRequest& request,
                                DexResult& result) = 0;

    /// Returns and clears a Java exception raised by the immediately preceding
    /// delegated operation. Internal/runtime failures must return false here.
    virtual bool takePendingException(DexRegister& result) {
        result = 0;
        return false;
    }

    virtual core::Status loadString(const DexStringRequest&,
                                    DexRegister&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX string resolution is not implemented by runtime delegate");
    }

    virtual core::Status newInstance(const DexTypeRequest&,
                                     DexRegister&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX object allocation is not implemented by runtime delegate");
    }

    virtual core::Status loadClass(const DexTypeRequest&,
                                   DexRegister&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX class resolution is not implemented by runtime delegate");
    }

    virtual core::Status monitorEnter(DexRegister) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX monitor-enter is not implemented by runtime delegate");
    }
    virtual core::Status monitorExit(DexRegister) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX monitor-exit is not implemented by runtime delegate");
    }

    /// Implements ART check-cast / instance-of assignability against the
    /// runtime object model. Null is assignable to every reference type.
    virtual core::Status isInstanceOf(const DexTypeRequest&, DexRegister, bool&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX runtime type checks are not implemented by runtime delegate");
    }

    /// Optional diagnostics hook used when a type check rejects an object. It lets the
    /// runtime name both the expected type and the object's actual class, which is what
    /// turns a rejected check-cast into an actionable compatibility report.
    virtual bool describeTypeCheck(uint32_t /*typeIndex*/, DexRegister /*object*/,
                                   std::string& out) const {
        out.clear();
        return false;
    }

    virtual core::Status newArray(const DexTypeRequest&, uint32_t, DexRegister&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX array allocation is not implemented by runtime delegate");
    }
    virtual core::Status arrayLength(DexRegister, uint32_t&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX array length is not implemented by runtime delegate");
    }
    virtual core::Status arrayElementKind(DexRegister, DexValueKind&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX array element kind is not implemented by runtime delegate");
    }
    virtual core::Status arrayElementWidth(DexRegister, uint32_t&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX array element width is not implemented by runtime delegate");
    }
    virtual core::Status readArrayElement(DexRegister, uint32_t, DexResult&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX array reads are not implemented by runtime delegate");
    }
    virtual core::Status writeArrayElement(DexRegister, uint32_t, const DexResult&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX array writes are not implemented by runtime delegate");
    }

    virtual core::Status readStaticField(const DexFieldRequest&, DexResult&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX static field read is not implemented by runtime delegate");
    }
    virtual core::Status writeStaticField(const DexFieldRequest&, const DexResult&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX static field write is not implemented by runtime delegate");
    }
    virtual core::Status readInstanceField(const DexFieldRequest&, DexRegister, DexResult&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX instance field read is not implemented by runtime delegate");
    }
    virtual core::Status writeInstanceField(const DexFieldRequest&, DexRegister, const DexResult&) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "DEX instance field write is not implemented by runtime delegate");
    }
};

enum class DexInterpreterExit : uint8_t {
    Returned,
    Threw,
    UnhandledOpcode,
    InvalidInstruction,
    RuntimeError,
    StepLimitExceeded,
};

struct DexInterpreterOutcome {
    DexInterpreterExit exit = DexInterpreterExit::InvalidInstruction;
    DexResult result;
    uint32_t dexPc = 0;
    uint8_t opcode = 0;
};

/// Parses a standard DEX code_item from a validated DEX image. CompactDex and
/// DEX v041 containers are intentionally outside this first interpreter path.
core::Status parseDexCodeItem(std::span<const uint8_t> dex,
                              uint32_t codeItemOffset,
                              DexCodeItemView& out);

/// Executes the baseline opcode subset and delegates semantic operations when
/// a delegate is supplied. A missing delegate keeps those opcodes unsupported,
/// preserving fail-closed behavior for self-contained interpreter use.
core::Status interpretDexCode(const DexCodeItemView& code,
                              DexFrame& frame,
                              DexInterpreterDelegate* delegate,
                              uint64_t maxSteps,
                              DexInterpreterOutcome& out);

/// Compatibility overload for self-contained methods with no external calls.
core::Status interpretDexCode(const DexCodeItemView& code,
                              DexFrame& frame,
                              uint64_t maxSteps,
                              DexInterpreterOutcome& out);

}  // namespace mosaic::android
