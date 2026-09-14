#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchAndroidWebkitSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Landroid/webkit/WebView;")
        return core::Status::ok();

    if (reference.name == "<init>" &&
        reference.prototypeDescriptor == "(Landroid/content/Context;)V" &&
        request.argumentWords.size() == 2) {
        auto* webView = mutableObject(request.argumentWords[0]);
        const auto* context = object(request.argumentWords[1]);
        if (webView == nullptr || context == nullptr)
            return invalid("WebView(Context) arguments are invalid");
        bool assignable = false;
        auto status = isDescriptorAssignableFrom("Landroid/content/Context;",
                                                 context->classDescriptor, assignable);
        if (!status) return status;
        if (!assignable) return invalid("WebView(Context) requires a Context receiver");
        webView->kind = AndroidObjectKind::WebView;
        webView->contextHandle = request.argumentWords[1];
        handled = true;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
