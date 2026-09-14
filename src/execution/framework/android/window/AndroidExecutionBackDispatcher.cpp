#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchAndroidWindowSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Landroid/window/OnBackInvokedDispatcher;" ||
        request.argumentWords.empty()) return core::Status::ok();

    auto* dispatcher = mutableObject(request.argumentWords[0]);
    if (dispatcher == nullptr)
        return invalid("OnBackInvokedDispatcher receiver is invalid");
    handled = true;
    if (reference.name == "registerOnBackInvokedCallback" &&
        reference.prototypeDescriptor ==
            "(ILandroid/window/OnBackInvokedCallback;)V" &&
        request.argumentWords.size() == 3) {
        const AndroidObjectHandle callback = request.argumentWords[2];
        if (callback == 0 || object(callback) == nullptr)
            return invalid("registerOnBackInvokedCallback callback is invalid");
        std::erase(dispatcher->objectList, callback);
        dispatcher->objectList.push_back(callback);
        dispatcher->bundleValues[std::to_string(callback)] =
            {DexValueKind::Int32, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "unregisterOnBackInvokedCallback" &&
        reference.prototypeDescriptor ==
            "(Landroid/window/OnBackInvokedCallback;)V" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle callback = request.argumentWords[1];
        std::erase(dispatcher->objectList, callback);
        dispatcher->bundleValues.erase(std::to_string(callback));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
