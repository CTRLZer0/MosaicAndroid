#include "../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::readJavaStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Ljava/util/Locale;" ||
        reference.typeDescriptor != "Ljava/util/Locale;")
        return core::Status::ok();

    std::string language;
    std::string country;
    if (reference.name == "ROOT") {
    } else if (reference.name == "ENGLISH") {
        language = "en";
    } else if (reference.name == "US") {
        language = "en";
        country = "US";
    } else {
        return core::Status::ok();
    }
    AndroidObjectHandle localeHandle = 0;
    auto status = allocateObject("Ljava/util/Locale;", localeHandle);
    if (!status) return status;
    auto* locale = mutableObject(localeHandle);
    if (locale == nullptr)
        return invalid("Locale static field allocation lost object handle");
    locale->stringValue = std::move(language);
    locale->textValue = std::move(country);

    handled = true;
    out = {DexValueKind::ObjectReference, localeHandle};
    return core::Status::ok();
}

}  // namespace mosaic::android
