#include "../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::readJavaStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    if (reference.name == "TYPE" && reference.typeDescriptor == "Ljava/lang/Class;") {
        std::string_view primitive;
        if (reference.classDescriptor == "Ljava/lang/Boolean;") primitive = "Z";
        else if (reference.classDescriptor == "Ljava/lang/Byte;") primitive = "B";
        else if (reference.classDescriptor == "Ljava/lang/Character;") primitive = "C";
        else if (reference.classDescriptor == "Ljava/lang/Short;") primitive = "S";
        else if (reference.classDescriptor == "Ljava/lang/Integer;") primitive = "I";
        else if (reference.classDescriptor == "Ljava/lang/Long;") primitive = "J";
        else if (reference.classDescriptor == "Ljava/lang/Float;") primitive = "F";
        else if (reference.classDescriptor == "Ljava/lang/Double;") primitive = "D";
        else if (reference.classDescriptor == "Ljava/lang/Void;") primitive = "V";
        if (!primitive.empty()) {
            AndroidObjectHandle klass = 0;
            auto status = classObjectForDescriptor(primitive, klass);
            if (!status) return status;
            out = {DexValueKind::ObjectReference, klass};
            handled = true;
            return core::Status::ok();
        }
    }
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
