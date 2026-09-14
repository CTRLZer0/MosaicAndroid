#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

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
