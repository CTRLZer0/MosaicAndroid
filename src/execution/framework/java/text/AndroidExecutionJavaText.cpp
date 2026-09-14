#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaTextSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Ljava/text/SimpleDateFormat;")
        return core::Status::ok();

    if (reference.name == "<init>" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/util/Locale;)V" &&
        request.argumentWords.size() == 3) {
        auto* formatter = mutableObject(request.argumentWords[0]);
        const auto* pattern = object(request.argumentWords[1]);
        const auto* locale = object(request.argumentWords[2]);
        if (formatter == nullptr || pattern == nullptr || pattern->kind != AndroidObjectKind::String ||
            locale == nullptr || locale->classDescriptor != "Ljava/util/Locale;")
            return invalid("SimpleDateFormat(String,Locale) arguments are invalid");
        formatter->stringValue = pattern->stringValue;
        formatter->relatedHandle = request.argumentWords[2];
        handled = true;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "<init>" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)V" && request.argumentWords.size() == 2) {
        auto* formatter = mutableObject(request.argumentWords[0]);
        const auto* pattern = object(request.argumentWords[1]);
        if (formatter == nullptr || pattern == nullptr || pattern->kind != AndroidObjectKind::String)
            return invalid("SimpleDateFormat(String) arguments are invalid");
        formatter->stringValue = pattern->stringValue;
        formatter->relatedHandle = defaultLocaleHandle_;
        handled = true;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
