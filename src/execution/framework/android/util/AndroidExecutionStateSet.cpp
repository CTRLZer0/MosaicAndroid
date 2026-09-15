#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kStateSet = "Landroid/util/StateSet;";
}

core::Status AndroidExecutionContext::dispatchAndroidStateSetSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kStateSet || reference.name != "trimStateSet" ||
        reference.prototypeDescriptor != "([II)[I" || request.argumentWords.size() != 2)
        return core::Status::ok();

    const auto sourceHandle = request.argumentWords[0];
    const uint32_t newSize = request.argumentWords[1];
    const auto* source = object(sourceHandle);
    if (source == nullptr || source->arrayDescriptor != "[I")
        return invalid("StateSet.trimStateSet requires an int[]");
    if (newSize > source->arrayElements.size())
        return invalid("StateSet.trimStateSet size exceeds source length");

    handled = true;
    if (newSize == source->arrayElements.size()) {
        result = {DexValueKind::ObjectReference, sourceHandle};
        return core::Status::ok();
    }
    const std::vector<DexResult> sourceElements(
        source->arrayElements.begin(), source->arrayElements.begin() + newSize);
    AndroidObjectHandle trimmedHandle = 0;
    auto status = allocateObject("[I", trimmedHandle);
    if (!status) return status;
    auto* trimmed = mutableObject(trimmedHandle);
    if (trimmed == nullptr)
        return invalid("StateSet.trimStateSet allocation lost state");
    trimmed->kind = AndroidObjectKind::ObjectArray;
    trimmed->arrayDescriptor = "[I";
    trimmed->arrayElements.reserve(newSize);
    for (const auto& value : sourceElements) {
        if (value.kind != DexValueKind::Int32)
            return invalid("StateSet.trimStateSet source contains a non-int value");
        trimmed->arrayElements.push_back(value);
    }
    result = {DexValueKind::ObjectReference, trimmedHandle};
    return core::Status::ok();
}

}  // namespace mosaic::android
