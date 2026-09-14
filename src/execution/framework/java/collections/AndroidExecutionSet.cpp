#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaSetSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (!(isJavaSetDescriptor(reference.classDescriptor) && !request.argumentWords.empty())) return core::Status::ok();
    handled = true;

        auto* set = mutableObject(request.argumentWords[0]);
        if (set == nullptr) return invalid("java.util.Set receiver is invalid");
        auto viewStatus = refreshJavaMapView(*set);
        if (!viewStatus) return viewStatus;
        if (reference.name == "add" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            const auto found = std::find(set->objectList.begin(), set->objectList.end(), request.argumentWords[1]);
            const bool inserted = found == set->objectList.end();
            if (inserted) set->objectList.push_back(request.argumentWords[1]);
            result.kind = DexValueKind::Int32;
            result.bits = inserted ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "remove" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            const auto found = std::find(set->objectList.begin(), set->objectList.end(), request.argumentWords[1]);
            const bool removed = found != set->objectList.end();
            if (removed) set->objectList.erase(found);
            result.kind = DexValueKind::Int32;
            result.bits = removed ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "contains" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            result.kind = DexValueKind::Int32;
            result.bits = std::find(set->objectList.begin(), set->objectList.end(), request.argumentWords[1]) !=
                          set->objectList.end() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = static_cast<uint32_t>(set->objectList.size());
            return core::Status::ok();
        }
        if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32;
            result.bits = set->objectList.empty() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            set->objectList.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "iterator" && reference.prototypeDescriptor == "()Ljava/util/Iterator;") {
            AndroidObjectHandle iterator = 0;
            auto status = allocateObject("Ljava/util/Iterator;", iterator);
            if (!status) return status;
            auto* state = mutableObject(iterator);
            state->iteratorOwner = request.argumentWords[0];
            state->iteratorIndex = 0;
            state->iteratorLastIndex = -1;
            result.kind = DexValueKind::ObjectReference;
            result.bits = iterator;
            return core::Status::ok();
        }
        if (reference.name == "addAll" &&
            reference.prototypeDescriptor == "(Ljava/util/Collection;)Z" &&
            request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr) return invalid("java.util.Set.addAll source is invalid");
            bool changed = false;
            for (const auto value : source->objectList) {
                if (std::find(set->objectList.begin(), set->objectList.end(), value) == set->objectList.end()) {
                    set->objectList.push_back(value);
                    changed = true;
                }
            }
            result.kind = DexValueKind::Int32;
            result.bits = changed ? 1u : 0u;
            return core::Status::ok();
        }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
