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
    // Logical operations, flip and the range views complete the java.util.BitSet surface
    // that editors and tokenizers use for character-class masks.
    const bool binaryLogic = (reference.name == "or" || reference.name == "and" ||
                              reference.name == "xor" || reference.name == "andNot") &&
                             reference.prototypeDescriptor == "(Ljava/util/BitSet;)V" &&
                             request.argumentWords.size() == 2;
    if (binaryLogic) {
        const auto* other = object(request.argumentWords[1]);
        if (other == nullptr || other->classDescriptor != kBitSet)
            return invalid("BitSet logical operation requires a BitSet operand");
        if (reference.name == "or") {
            for (const auto& [index, value] : other->indexedValues)
                if (value.bits != 0) assignBit(*set, index, true);
        } else if (reference.name == "and") {
            std::vector<uint32_t> cleared;
            for (const auto& [index, value] : set->indexedValues)
                if (value.bits != 0 && !bit(*other, index)) cleared.push_back(index);
            for (const uint32_t index : cleared) assignBit(*set, index, false);
        } else if (reference.name == "xor") {
            // Symmetric difference: an index ends up set when exactly one operand has it.
            // Both sides are collected first because the receiver mutates during the merge.
            std::vector<uint32_t> indices;
            for (const auto& [index, value] : set->indexedValues)
                if (value.bits != 0) indices.push_back(index);
            for (const auto& [index, value] : other->indexedValues)
                if (value.bits != 0) indices.push_back(index);
            std::sort(indices.begin(), indices.end());
            for (size_t i = 0; i < indices.size();) {
                size_t j = i;
                while (j < indices.size() && indices[j] == indices[i]) ++j;
                assignBit(*set, indices[i], (j - i) % 2u == 1u);
                i = j;
            }
        } else {
            std::vector<uint32_t> cleared;
            for (const auto& [index, value] : set->indexedValues)
                if (value.bits != 0 && bit(*other, index)) cleared.push_back(index);
            for (const uint32_t index : cleared) assignBit(*set, index, false);
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "flip" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        assignBit(*set, request.argumentWords[1], !bit(*set, request.argumentWords[1]));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "flip" && reference.prototypeDescriptor == "(II)V" &&
        request.argumentWords.size() == 3) {
        const uint32_t from = request.argumentWords[1];
        const uint32_t to = request.argumentWords[2];
        if (from > to) return invalid("BitSet.flip range start exceeds end");
        if (to - from > 1'048'576u) return unsupported("BitSet.flip range exceeds runtime safety limit");
        for (uint32_t index = from; index < to; ++index)
            assignBit(*set, index, !bit(*set, index));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "get" && reference.prototypeDescriptor == "(II)Ljava/util/BitSet;" &&
        request.argumentWords.size() == 3) {
        const uint32_t from = request.argumentWords[1];
        const uint32_t to = request.argumentWords[2];
        if (from > to) return invalid("BitSet.get range start exceeds end");
        if (to - from > 1'048'576u) return unsupported("BitSet.get range exceeds runtime safety limit");
        AndroidObjectHandle range = 0;
        auto status = allocateObject(std::string(kBitSet), range);
        if (!status) return status;
        auto* target = mutableObject(range);
        if (target == nullptr) return invalid("BitSet.get range allocation lost state");
        target->intValue = set->intValue;
        for (uint32_t index = from; index < to; ++index)
            if (bit(*set, index)) assignBit(*target, index - from, true);
        result = {DexValueKind::ObjectReference, range};
        return core::Status::ok();
    }
    if (reference.name == "set" && reference.prototypeDescriptor == "(IIZ)V" &&
        request.argumentWords.size() == 4) {
        const uint32_t from = request.argumentWords[1];
        const uint32_t to = request.argumentWords[2];
        if (from > to) return invalid("BitSet.set range start exceeds end");
        if (to - from > 1'048'576u) return unsupported("BitSet.set range exceeds runtime safety limit");
        for (uint32_t index = from; index < to; ++index)
            assignBit(*set, index, request.argumentWords[3] != 0);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "previousSetBit" || reference.name == "previousClearBit") &&
        reference.prototypeDescriptor == "(I)I" && request.argumentWords.size() == 2) {
        const bool seekSet = reference.name == "previousSetBit";
        int64_t index = static_cast<int32_t>(request.argumentWords[1]);
        constexpr int64_t kSearchLimit = 1'048'576;
        for (int64_t steps = 0; steps < kSearchLimit && index >= 0; ++steps, --index)
            if (bit(*set, static_cast<uint32_t>(index)) == seekSet)
                return (result = {DexValueKind::Int32, static_cast<uint32_t>(index)},
                        core::Status::ok());
        result = {DexValueKind::Int32, 0xffffffffu};
        return core::Status::ok();
    }
    if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
        uint32_t length = 0;
        for (const auto& [index, value] : set->indexedValues)
            if (value.bits != 0 && index != std::numeric_limits<uint32_t>::max())
                length = std::max(length, index + 1u);
        const uint32_t capacity = static_cast<uint32_t>(
            std::max<int64_t>(set->intValue, ((static_cast<int64_t>(length) + 63) / 64) * 64));
        result = {DexValueKind::Int32, capacity};
        return core::Status::ok();
    }
    if (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
        bool equal = false;
        if (request.argumentWords[1] != 0) {
            const auto* other = object(request.argumentWords[1]);
            if (other == nullptr || other->classDescriptor != kBitSet) {
                result = {DexValueKind::Int32, 0u};
                return core::Status::ok();
            }
            auto highest = [](const AndroidObjectInfo& candidate) {
                uint32_t highestBit = 0;
                for (const auto& [index, value] : candidate.indexedValues)
                    if (value.bits != 0 && index != std::numeric_limits<uint32_t>::max())
                        highestBit = std::max(highestBit, index + 1u);
                return highestBit;
            };
            const uint32_t lhsLength = highest(*set);
            const uint32_t rhsLength = highest(*other);
            equal = lhsLength == rhsLength;
            if (equal) {
                for (uint32_t index = 0; index < lhsLength; ++index) {
                    if (bit(*set, index) == bit(*other, index)) continue;
                    equal = false;
                    break;
                }
            }
        }
        result = {DexValueKind::Int32, equal ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
        // java.util.BitSet hashes its long[] words: h = 1234; for i in words: h ^= words[i]*(i+1).
        uint32_t highest = 0;
        for (const auto& [index, value] : set->indexedValues)
            if (value.bits != 0 && index != std::numeric_limits<uint32_t>::max())
                highest = std::max(highest, index + 1u);
        const size_t words = (static_cast<size_t>(highest) + 63u) / 64u;
        uint64_t hash = 1234;
        for (size_t word = words; word-- > 0;) {
            uint64_t value = 0;
            for (uint32_t offset = 0; offset < 64u; ++offset)
                if (bit(*set, static_cast<uint32_t>(word * 64u + offset)))
                    value |= 1ull << offset;
            hash ^= value * (word + 1u);
        }
        result = {DexValueKind::Int32,
                  static_cast<uint32_t>(static_cast<int32_t>((hash >> 32u) ^ hash))};
        return core::Status::ok();
    }
    if (reference.name == "clone" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
        AndroidObjectHandle copy = 0;
        auto status = allocateObject(std::string(kBitSet), copy);
        if (!status) return status;
        auto* target = mutableObject(copy);
        if (target == nullptr) return invalid("BitSet.clone allocation lost state");
        target->intValue = set->intValue;
        target->indexedValues = set->indexedValues;
        result = {DexValueKind::ObjectReference, copy};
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
