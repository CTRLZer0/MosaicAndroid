#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchAndroidBlendSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor == "Landroid/graphics/PorterDuffXfermode;" &&
        reference.name == "<init>" &&
        reference.prototypeDescriptor == "(Landroid/graphics/PorterDuff$Mode;)V" &&
        request.argumentWords.size() == 2) {
        auto* xfermode = mutableObject(request.argumentWords[0]);
        const auto* mode = object(request.argumentWords[1]);
        if (xfermode == nullptr || mode == nullptr ||
            mode->classDescriptor != "Landroid/graphics/PorterDuff$Mode;") {
            return invalid("PorterDuffXfermode constructor arguments are invalid");
        }
        xfermode->relatedHandle = request.argumentWords[1];
        xfermode->intValue = static_cast<int32_t>(mode->longValue);
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
