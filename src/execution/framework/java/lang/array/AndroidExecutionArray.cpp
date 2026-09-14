#include "../../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaArraySemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor.empty() || reference.classDescriptor.front() != '[')
        return core::Status::ok();
    if (reference.name != "clone" ||
        reference.prototypeDescriptor != "()Ljava/lang/Object;" ||
        request.argumentWords.size() != 1)
        return core::Status::ok();

    const auto* source = object(request.argumentWords[0]);
    if (source == nullptr || source->kind != AndroidObjectKind::ObjectArray ||
        source->arrayDescriptor != reference.classDescriptor)
        return invalid("Array.clone receiver is invalid");
    AndroidObjectHandle clone = 0;
    auto status = allocateObject(source->arrayDescriptor, clone);
    if (!status) return status;
    auto* destination = mutableObject(clone);
    if (destination == nullptr) return invalid("Array.clone allocation lost state");
    destination->kind = AndroidObjectKind::ObjectArray;
    destination->arrayDescriptor = source->arrayDescriptor;
    destination->arrayElements = source->arrayElements;

    handled = true;
    result = {DexValueKind::ObjectReference, clone};
    return core::Status::ok();
}

}  // namespace mosaic::android
