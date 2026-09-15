#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaDequeSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (!(isJavaDequeDescriptor(reference.classDescriptor) && !request.argumentWords.empty())) return core::Status::ok();
    handled = true;

        auto* deque = mutableObject(request.argumentWords[0]);
        if (deque == nullptr) return invalid("java.util.Deque receiver is invalid");
        if ((reference.name == "add" || reference.name == "addLast" || reference.name == "offer" ||
             reference.name == "offerLast" || reference.name == "put" || reference.name == "putLast") &&
            request.argumentWords.size() == 2 &&
            (reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" ||
             reference.prototypeDescriptor == "(Ljava/lang/Object;)V")) {
            deque->objectList.push_back(request.argumentWords[1]);
            result.kind = reference.prototypeDescriptor.ends_with("Z") ? DexValueKind::Int32 : DexValueKind::Void;
            result.bits = result.kind == DexValueKind::Int32 ? 1u : 0u;
            return core::Status::ok();
        }
        if ((reference.name == "addFirst" || reference.name == "offerFirst" || reference.name == "push" ||
             reference.name == "putFirst") &&
            request.argumentWords.size() == 2 &&
            (reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" ||
             reference.prototypeDescriptor == "(Ljava/lang/Object;)V")) {
            deque->objectList.insert(deque->objectList.begin(), request.argumentWords[1]);
            result.kind = reference.prototypeDescriptor.ends_with("Z") ? DexValueKind::Int32 : DexValueKind::Void;
            result.bits = result.kind == DexValueKind::Int32 ? 1u : 0u;
            return core::Status::ok();
        }
        if ((reference.name == "removeFirst" || reference.name == "pop" || reference.name == "poll" ||
             reference.name == "pollFirst" || reference.name == "take" || reference.name == "takeFirst" ||
             reference.name == "getFirst" || reference.name == "peek" || reference.name == "peekFirst" ||
             reference.name == "element") &&
            reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            const bool removing = reference.name == "removeFirst" || reference.name == "pop" ||
                                  reference.name == "poll" || reference.name == "pollFirst" ||
                                  reference.name == "take" || reference.name == "takeFirst";
            if (deque->objectList.empty()) {
                if (reference.name == "poll" || reference.name == "pollFirst" ||
                    reference.name == "peek" || reference.name == "peekFirst") {
                    result.kind = DexValueKind::ObjectReference; result.bits = 0; return core::Status::ok();
                }
                return invalid("java.util.Deque front access on empty deque");
            }
            const auto value = deque->objectList.front();
            if (removing) deque->objectList.erase(deque->objectList.begin());
            result.kind = DexValueKind::ObjectReference; result.bits = value;
            return core::Status::ok();
        }
        if ((reference.name == "removeLast" || reference.name == "pollLast" || reference.name == "takeLast" ||
             reference.name == "getLast" || reference.name == "peekLast") &&
            reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            const bool removing = reference.name == "removeLast" || reference.name == "pollLast" ||
                                  reference.name == "takeLast";
            if (deque->objectList.empty()) {
                if (reference.name == "pollLast" || reference.name == "peekLast") {
                    result.kind = DexValueKind::ObjectReference; result.bits = 0; return core::Status::ok();
                }
                return invalid("java.util.Deque back access on empty deque");
            }
            const auto value = deque->objectList.back();
            if (removing) deque->objectList.pop_back();
            result.kind = DexValueKind::ObjectReference; result.bits = value;
            return core::Status::ok();
        }
        if ((reference.name == "remove" || reference.name == "removeFirstOccurrence" ||
             reference.name == "removeLastOccurrence") &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" && request.argumentWords.size() == 2) {
            bool removed = false;
            if (reference.name == "removeLastOccurrence") {
                auto found = std::find(deque->objectList.rbegin(), deque->objectList.rend(), request.argumentWords[1]);
                if (found != deque->objectList.rend()) {
                    deque->objectList.erase(std::next(found).base());
                    removed = true;
                }
            } else {
                auto found = std::find(deque->objectList.begin(), deque->objectList.end(), request.argumentWords[1]);
                if (found != deque->objectList.end()) { deque->objectList.erase(found); removed = true; }
            }
            result.kind = DexValueKind::Int32; result.bits = removed ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "contains" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            result.kind = DexValueKind::Int32;
            result.bits = std::find(deque->objectList.begin(), deque->objectList.end(), request.argumentWords[1]) !=
                          deque->objectList.end() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32; result.bits = static_cast<uint32_t>(deque->objectList.size());
            return core::Status::ok();
        }
        if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32; result.bits = deque->objectList.empty() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            deque->objectList.clear(); result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "iterator" || reference.name == "descendingIterator") &&
            reference.prototypeDescriptor == "()Ljava/util/Iterator;") {
            AndroidObjectHandle iterator = 0;
            auto status = allocateObject("Ljava/util/Iterator;", iterator);
            if (!status) return status;
            auto* state = mutableObject(iterator);
            state->iteratorOwner = request.argumentWords[0];
            state->iteratorReverse = reference.name == "descendingIterator";
            state->iteratorIndex = state->iteratorReverse ? static_cast<uint32_t>(deque->objectList.size()) : 0u;
            state->iteratorLastIndex = -1;
            result.kind = DexValueKind::ObjectReference; result.bits = iterator;
            return core::Status::ok();
        }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
