#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kSparseArray = "Landroid/util/SparseArray;";
void sortKeys(AndroidObjectInfo& array) {
    std::sort(array.objectList.begin(), array.objectList.end());
    array.objectList.erase(std::unique(array.objectList.begin(), array.objectList.end()),
                           array.objectList.end());
}
}

core::Status AndroidExecutionContext::dispatchAndroidSparseArraySemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kSparseArray || request.argumentWords.empty())
        return core::Status::ok();
    auto* array = mutableObject(request.argumentWords[0]);
    if (array == nullptr) return invalid("SparseArray receiver is invalid");
    handled = true;

    if (reference.name == "<init>" &&
        (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(I)V")) {
        array->indexedValues.clear();
        array->objectList.clear();
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(array->objectList.size())};
        return core::Status::ok();
    }
    if (reference.name == "get" &&
        (reference.prototypeDescriptor == "(I)Ljava/lang/Object;" ||
         reference.prototypeDescriptor == "(ILjava/lang/Object;)Ljava/lang/Object;")) {
        const uint32_t key = request.argumentWords[1];
        const auto found = array->indexedValues.find(key);
        const uint64_t fallback = request.argumentWords.size() == 3 ? request.argumentWords[2] : 0u;
        result = {DexValueKind::ObjectReference,
                  found == array->indexedValues.end() ? fallback : found->second.bits};
        return core::Status::ok();
    }
    if ((reference.name == "put" || reference.name == "append") &&
        reference.prototypeDescriptor == "(ILjava/lang/Object;)V" && request.argumentWords.size() == 3) {
        const uint32_t key = request.argumentWords[1];
        if (!array->indexedValues.contains(key)) array->objectList.push_back(key);
        array->indexedValues[key] = {DexValueKind::ObjectReference, request.argumentWords[2]};
        sortKeys(*array);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "delete" || reference.name == "remove") &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t key = request.argumentWords[1];
        array->indexedValues.erase(key);
        std::erase(array->objectList, key);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
        array->indexedValues.clear(); array->objectList.clear();
        result.kind = DexValueKind::Void; return core::Status::ok();
    }
    if ((reference.name == "keyAt" || reference.name == "valueAt") &&
        request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        if (index >= array->objectList.size()) return invalid("SparseArray index exceeds size");
        const uint32_t key = array->objectList[index];
        if (reference.name == "keyAt" && reference.prototypeDescriptor == "(I)I") {
            result = {DexValueKind::Int32, key}; return core::Status::ok();
        }
        if (reference.name == "valueAt" && reference.prototypeDescriptor == "(I)Ljava/lang/Object;") {
            const auto found = array->indexedValues.find(key);
            result = {DexValueKind::ObjectReference,
                      found == array->indexedValues.end() ? 0u : found->second.bits};
            return core::Status::ok();
        }
    }
    if (reference.name == "setValueAt" &&
        reference.prototypeDescriptor == "(ILjava/lang/Object;)V" && request.argumentWords.size() == 3) {
        const uint32_t index = request.argumentWords[1];
        if (index >= array->objectList.size()) return invalid("SparseArray.setValueAt index exceeds size");
        array->indexedValues[array->objectList[index]] =
            {DexValueKind::ObjectReference, request.argumentWords[2]};
        result.kind = DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name == "removeAt" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        if (index >= array->objectList.size()) return invalid("SparseArray.removeAt index exceeds size");
        const uint32_t key = array->objectList[index];
        array->indexedValues.erase(key);
        array->objectList.erase(array->objectList.begin() + index);
        result.kind = DexValueKind::Void; return core::Status::ok();
    }
    if ((reference.name == "indexOfKey" && reference.prototypeDescriptor == "(I)I") ||
        (reference.name == "indexOfValue" && reference.prototypeDescriptor == "(Ljava/lang/Object;)I")) {
        int32_t index = -1;
        if (reference.name == "indexOfKey") {
            const auto it = std::lower_bound(array->objectList.begin(), array->objectList.end(),
                                             request.argumentWords[1]);
            if (it != array->objectList.end() && *it == request.argumentWords[1])
                index = static_cast<int32_t>(it - array->objectList.begin());
        } else {
            for (size_t i = 0; i < array->objectList.size(); ++i) {
                const auto found = array->indexedValues.find(array->objectList[i]);
                if (found != array->indexedValues.end() && found->second.bits == request.argumentWords[1]) {
                    index = static_cast<int32_t>(i); break;
                }
            }
        }
        result = {DexValueKind::Int32, static_cast<uint32_t>(index)};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
