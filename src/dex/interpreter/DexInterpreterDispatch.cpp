#include "DexInterpreterInternal.h"

namespace mosaic::android {
namespace {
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


}  // namespace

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
    if (!status) {
        markRuntimeError(out, pc, opcode);
        status.message += " (dexPc=" + std::to_string(pc) +
                          ", opcode=0x" + [] (uint8_t value) {
                              constexpr char hex[] = "0123456789abcdef";
                              std::string text(2, '0');
                              text[0] = hex[(value >> 4u) & 0x0fu];
                              text[1] = hex[value & 0x0fu];
                              return text;
                          }(opcode) + ")";
    }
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


}  // namespace mosaic::android
