#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::readAndroidTextStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    constexpr std::string_view kTruncateAt = "Landroid/text/TextUtils$TruncateAt;";
    if (reference.classDescriptor != kTruncateAt || reference.typeDescriptor != kTruncateAt)
        return core::Status::ok();
    static constexpr std::string_view names[] = {"START", "MIDDLE", "END", "MARQUEE", "END_SMALL"};
    for (uint32_t ordinal = 0; ordinal < std::size(names); ++ordinal) {
        if (reference.name != names[ordinal]) continue;
        AndroidObjectHandle value = 0;
        auto status = allocateObject(std::string(kTruncateAt), value);
        if (!status) return status;
        auto* state = mutableObject(value);
        if (state == nullptr) return invalid("TextUtils.TruncateAt allocation lost state");
        state->stringValue = std::string(names[ordinal]);
        state->intValue = static_cast<int32_t>(ordinal);
        out = {DexValueKind::ObjectReference, value};
        handled = true;
        return core::Status::ok();
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidTextSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Landroid/text/TextUtils;")
        return core::Status::ok();

    if (reference.name == "isEmpty" &&
        reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)Z" &&
        request.argumentWords.size() == 1) {
        handled = true;
        if (request.argumentWords[0] == 0) {
            result = {DexValueKind::Int32, 1};
            return core::Status::ok();
        }
        const auto* text = object(request.argumentWords[0]);
        if (text == nullptr)
            return invalid("TextUtils.isEmpty received an invalid CharSequence handle");
        if (text->kind != AndroidObjectKind::String)
            return unsupported("TextUtils.isEmpty currently requires a String-backed CharSequence");
        result.kind = DexValueKind::Int32;
        result.bits = text->stringValue.empty() ? 1u : 0u;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
