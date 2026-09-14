#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaIteratorSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (!(isJavaIteratorDescriptor(reference.classDescriptor) && !request.argumentWords.empty())) return core::Status::ok();
    handled = true;

        auto* iterator = mutableObject(request.argumentWords[0]);
        if (iterator == nullptr || iterator->iteratorOwner == 0)
            return invalid("java.util.Iterator receiver is invalid");
        auto* list = mutableObject(iterator->iteratorOwner);
        if (list == nullptr) return invalid("java.util.Iterator owner is invalid");

        if (reference.name == "hasNext" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32;
            result.bits = iterator->iteratorReverse
                ? (iterator->iteratorIndex > 0 ? 1u : 0u)
                : (iterator->iteratorIndex < list->objectList.size() ? 1u : 0u);
            return core::Status::ok();
        }
        if (reference.name == "next" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            uint32_t index = 0;
            if (iterator->iteratorReverse) {
                if (iterator->iteratorIndex == 0) return invalid("java.util.Iterator.next reached end of collection");
                index = --iterator->iteratorIndex;
            } else {
                if (iterator->iteratorIndex >= list->objectList.size())
                    return invalid("java.util.Iterator.next reached end of collection");
                index = iterator->iteratorIndex++;
            }
            iterator->iteratorLastIndex = static_cast<int32_t>(index);
            result.kind = DexValueKind::ObjectReference;
            result.bits = list->objectList[index];
            return core::Status::ok();
        }
        if (reference.name == "remove" && reference.prototypeDescriptor == "()V") {
            if (iterator->iteratorLastIndex < 0 ||
                static_cast<size_t>(iterator->iteratorLastIndex) >= list->objectList.size())
                return invalid("java.util.Iterator.remove has no current element");
            const uint32_t index = static_cast<uint32_t>(iterator->iteratorLastIndex);
            list->objectList.erase(list->objectList.begin() + static_cast<std::ptrdiff_t>(index));
            iterator->iteratorIndex = index;
            iterator->iteratorLastIndex = -1;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "hasPrevious" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32;
            result.bits = iterator->iteratorIndex != 0 ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "previous" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            if (iterator->iteratorIndex == 0) return invalid("java.util.ListIterator.previous reached start of collection");
            const uint32_t index = --iterator->iteratorIndex;
            iterator->iteratorLastIndex = static_cast<int32_t>(index);
            result.kind = DexValueKind::ObjectReference;
            result.bits = list->objectList[index];
            return core::Status::ok();
        }
        if (reference.name == "nextIndex" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = iterator->iteratorIndex;
            return core::Status::ok();
        }
        if (reference.name == "previousIndex" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = static_cast<uint32_t>(static_cast<int32_t>(iterator->iteratorIndex) - 1);
            return core::Status::ok();
        }
        if (reference.name == "add" && reference.prototypeDescriptor == "(Ljava/lang/Object;)V" &&
            request.argumentWords.size() == 2) {
            list->objectList.insert(list->objectList.begin() + static_cast<std::ptrdiff_t>(iterator->iteratorIndex),
                                    request.argumentWords[1]);
            ++iterator->iteratorIndex;
            iterator->iteratorLastIndex = -1;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "set" && reference.prototypeDescriptor == "(Ljava/lang/Object;)V" &&
            request.argumentWords.size() == 2) {
            if (iterator->iteratorLastIndex < 0 ||
                static_cast<size_t>(iterator->iteratorLastIndex) >= list->objectList.size())
                return invalid("java.util.ListIterator.set has no current element");
            list->objectList[static_cast<size_t>(iterator->iteratorLastIndex)] = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
