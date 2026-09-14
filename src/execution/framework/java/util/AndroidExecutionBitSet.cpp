#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <limits>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kBitSet = "Ljava/util/BitSet;";
bool bit(const AndroidObjectInfo& set, uint32_t index) {
    const auto found = set.indexedValues.find(index);
    return found != set.indexedValues.end() && found->second.bits != 0;
}
void assignBit(AndroidObjectInfo& set, uint32_t index, bool value) {
    if (value) set.indexedValues[index] = {DexValueKind::Int32, 1u};
    else set.indexedValues.erase(index);
}
}

core::Status AndroidExecutionContext::dispatchJavaBitSetSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kBitSet || request.argumentWords.empty())
        return core::Status::ok();
    auto* set = mutableObject(request.argumentWords[0]);
    if (set == nullptr || set->classDescriptor != kBitSet)
        return invalid("java.util.BitSet receiver is invalid");
    handled = true;

    if (reference.name == "<init>" &&
        (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(I)V")) {
        set->indexedValues.clear();
        set->intValue = request.argumentWords.size() == 2
            ? static_cast<int32_t>(request.argumentWords[1]) : 64;
        if (set->intValue < 0) return invalid("BitSet initial size is negative");
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "get" && reference.prototypeDescriptor == "(I)Z" &&
        request.argumentWords.size() == 2) {
        result = {DexValueKind::Int32, bit(*set, request.argumentWords[1]) ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "set" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        assignBit(*set, request.argumentWords[1], true);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "set" && reference.prototypeDescriptor == "(IZ)V" &&
        request.argumentWords.size() == 3) {
        assignBit(*set, request.argumentWords[1], request.argumentWords[2] != 0);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "set" || reference.name == "clear") &&
        reference.prototypeDescriptor == "(II)V" && request.argumentWords.size() == 3) {
        const uint32_t from = request.argumentWords[1], to = request.argumentWords[2];
        if (from > to) return invalid("BitSet range start exceeds end");
        if (to - from > 1'048'576u) return unsupported("BitSet range exceeds runtime safety limit");
        for (uint32_t i = from; i < to; ++i) assignBit(*set, i, reference.name == "set");
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
        set->indexedValues.clear();
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "clear" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        assignBit(*set, request.argumentWords[1], false);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "cardinality" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(set->indexedValues.size())};
        return core::Status::ok();
    }
    if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
        result = {DexValueKind::Int32, set->indexedValues.empty() ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "length" && reference.prototypeDescriptor == "()I") {
        uint32_t length = 0;
        for (const auto& [index, value] : set->indexedValues)
            if (value.bits != 0 && index != std::numeric_limits<uint32_t>::max()) length = std::max(length, index + 1u);
        result = {DexValueKind::Int32, length};
        return core::Status::ok();
    }
    if ((reference.name == "nextSetBit" || reference.name == "nextClearBit") &&
        reference.prototypeDescriptor == "(I)I" && request.argumentWords.size() == 2) {
        uint32_t index = request.argumentWords[1];
        const bool seekSet = reference.name == "nextSetBit";
        constexpr uint32_t kSearchLimit = 1'048'576u;
        for (uint32_t steps = 0; steps < kSearchLimit; ++steps, ++index) {
            if (bit(*set, index) == seekSet) {
                result = {DexValueKind::Int32, index};
                return core::Status::ok();
            }
        }
        result = {DexValueKind::Int32, seekSet ? 0xffffffffu : index};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
