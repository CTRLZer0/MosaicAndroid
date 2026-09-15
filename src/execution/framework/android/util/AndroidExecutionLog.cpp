#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchAndroidLogSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Landroid/util/Log;") return core::Status::ok();

    if (reference.name == "isLoggable" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;I)Z" &&
        request.argumentWords.size() == 2) {
        // Android's answer is driven by system log properties. Mosaic has no Android
        // property service, so logging is disabled unless a future backend opts in.
        result = {DexValueKind::Int32, 0};
        handled = true;
        return core::Status::ok();
    }

    if (reference.name == "getStackTraceString" &&
        reference.prototypeDescriptor == "(Ljava/lang/Throwable;)Ljava/lang/String;" &&
        request.argumentWords.size() == 1) {
        AndroidObjectHandle text = 0;
        auto status = internString("", text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        handled = true;
        return core::Status::ok();
    }

    const bool printLike = reference.name == "println" || reference.name == "v" ||
                           reference.name == "d" || reference.name == "i" ||
                           reference.name == "w" || reference.name == "e" ||
                           reference.name == "wtf";
    if (printLike && reference.prototypeDescriptor.ends_with(")I")) {
        result = {DexValueKind::Int32, 0};
        handled = true;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
