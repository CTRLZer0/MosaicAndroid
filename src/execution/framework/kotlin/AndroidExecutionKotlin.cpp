#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchKotlinSemantics(
    const DexMethodReference& reference,
    const DexInvokeRequest& request,
    DexResult& result,
    bool& handled) {
    handled = false;
    const bool lazyFacade = reference.classDescriptor == "Lkotlin/LazyKt;" ||
                            reference.classDescriptor.starts_with("Lkotlin/LazyKt__");
    if (!lazyFacade || reference.name != "lazy") return core::Status::ok();

    AndroidObjectHandle initializer = 0;
    if (reference.prototypeDescriptor ==
            "(Lkotlin/jvm/functions/Function0;)Lkotlin/Lazy;" &&
        request.argumentWords.size() == 1) {
        initializer = request.argumentWords[0];
    } else if (reference.prototypeDescriptor ==
                   "(Lkotlin/LazyThreadSafetyMode;Lkotlin/jvm/functions/Function0;)Lkotlin/Lazy;" &&
               request.argumentWords.size() == 2) {
        initializer = request.argumentWords[1];
    } else {
        return core::Status::ok();
    }
    handled = true;
    if (initializer == 0 || object(initializer) == nullptr)
        return invalid("Kotlin lazy initializer is null or invalid");

    AndroidObjectHandle lazy = 0;
    auto status = allocateObject("Lkotlin/Lazy;", lazy);
    if (!status) return status;
    auto* state = mutableObject(lazy);
    if (state == nullptr) return invalid("Kotlin Lazy allocation lost state");
    state->kind = AndroidObjectKind::KotlinLazy;
    state->relatedHandle = initializer;
    state->intValue = 0;
    result.kind = DexValueKind::ObjectReference;
    result.bits = lazy;
    return core::Status::ok();
}

}  // namespace mosaic::android
