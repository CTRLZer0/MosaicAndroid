#include "DexInterpreterInternal.h"

namespace mosaic::android {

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

int32_t asSigned32(DexRegister value) {
    return static_cast<int32_t>(value);
}


}  // namespace mosaic::android
