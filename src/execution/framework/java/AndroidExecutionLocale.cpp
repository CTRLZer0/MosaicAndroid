#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaLocaleSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Ljava/util/Locale;") return core::Status::ok();

    if (reference.name == "<init>" && !request.argumentWords.empty()) {
        handled = true;
        auto* locale = mutableObject(request.argumentWords[0]);
        if (locale == nullptr) return invalid("Locale constructor receiver is invalid");
        auto stringArg = [&](size_t index, std::string& out) -> core::Status {
            if (index >= request.argumentWords.size()) return invalid("Locale constructor argument is missing");
            const auto* value = object(request.argumentWords[index]);
            if (value == nullptr || value->kind != AndroidObjectKind::String)
                return invalid("Locale constructor requires String arguments");
            out = value->stringValue;
            return core::Status::ok();
        };
        if (reference.prototypeDescriptor == "(Ljava/lang/String;)V" && request.argumentWords.size() == 2) {
            auto status = stringArg(1, locale->stringValue); if (!status) return status;
            locale->textValue.clear();
            locale->instanceFields.erase("variant");
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;)V" && request.argumentWords.size() == 3) {
            auto status = stringArg(1, locale->stringValue); if (!status) return status;
            status = stringArg(2, locale->textValue); if (!status) return status;
            locale->instanceFields.erase("variant");
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V" && request.argumentWords.size() == 4) {
            auto status = stringArg(1, locale->stringValue); if (!status) return status;
            status = stringArg(2, locale->textValue); if (!status) return status;
            std::string variant; status = stringArg(3, variant); if (!status) return status;
            AndroidObjectHandle variantHandle = 0; status = internString(variant, variantHandle); if (!status) return status;
            locale->instanceFields["variant"] = {DexValueKind::ObjectReference, variantHandle};
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        handled = false; return core::Status::ok();
    }

    if (reference.name == "forLanguageTag" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/util/Locale;" &&
        request.argumentWords.size() == 1) {
        handled = true;
        const auto* tag = object(request.argumentWords[0]);
        if (tag == nullptr || tag->kind != AndroidObjectKind::String)
            return invalid("Locale.forLanguageTag requires a String");
        std::string language, country, variant;
        size_t first = tag->stringValue.find('-');
        language = tag->stringValue.substr(0, first);
        if (first != std::string::npos) {
            size_t second = tag->stringValue.find('-', first + 1);
            country = tag->stringValue.substr(first + 1, second == std::string::npos ? std::string::npos : second - first - 1);
            if (second != std::string::npos) variant = tag->stringValue.substr(second + 1);
        }
        AndroidObjectHandle handle = 0; auto status = allocateObject("Ljava/util/Locale;", handle); if (!status) return status;
        auto* locale = mutableObject(handle); locale->stringValue = language; locale->textValue = country;
        if (!variant.empty()) { AndroidObjectHandle v = 0; status = internString(variant, v); if (!status) return status; locale->instanceFields["variant"] = {DexValueKind::ObjectReference, v}; }
        result = {DexValueKind::ObjectReference, handle}; return core::Status::ok();
    }

    if (reference.name == "getDefault" &&
        reference.prototypeDescriptor == "()Ljava/util/Locale;" && request.argumentWords.empty()) {
        handled = true;
        if (defaultLocaleHandle_ == 0) {
            auto status = allocateObject("Ljava/util/Locale;", defaultLocaleHandle_);
            if (!status) return status;
            auto* locale = mutableObject(defaultLocaleHandle_);
            if (locale == nullptr) return invalid("Locale.getDefault allocation lost state");
            locale->stringValue = config_.profile.localeLanguage;
            locale->textValue = config_.profile.localeCountry;
        }
        result = {DexValueKind::ObjectReference, defaultLocaleHandle_};
        return core::Status::ok();
    }

    if (reference.name == "setDefault" &&
        reference.prototypeDescriptor == "(Ljava/util/Locale;)V" &&
        request.argumentWords.size() == 1) {
        const AndroidObjectHandle handle = request.argumentWords[0];
        const auto* locale = object(handle);
        if (locale == nullptr)
            return invalid("Locale.setDefault received invalid handle " + std::to_string(handle));
        if (locale->classDescriptor != "Ljava/util/Locale;")
            return invalid("Locale.setDefault received " + locale->classDescriptor +
                           " at handle " + std::to_string(handle));
        defaultLocaleHandle_ = handle;
        config_.profile.localeLanguage = locale->stringValue;
        config_.profile.localeCountry = locale->textValue;
        if (localeListHandle_ != 0) {
            auto* locales = mutableObject(localeListHandle_);
            if (locales != nullptr) locales->objectList = {defaultLocaleHandle_};
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (request.argumentWords.empty()) return core::Status::ok();
    const auto* locale = object(request.argumentWords[0]);
    if (locale == nullptr) return invalid("java.util.Locale receiver is invalid");
    handled = true;
    if (reference.name == "getLanguage" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        AndroidObjectHandle text = 0; auto status = internString(locale->stringValue, text); if (!status) return status;
        result = {DexValueKind::ObjectReference, text}; return core::Status::ok();
    }
    if (reference.name == "getCountry" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        AndroidObjectHandle text = 0; auto status = internString(locale->textValue, text); if (!status) return status;
        result = {DexValueKind::ObjectReference, text}; return core::Status::ok();
    }
    if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        std::string value = locale->stringValue;
        if (!locale->textValue.empty()) { if (!value.empty()) value.push_back('_'); value += locale->textValue; }
        AndroidObjectHandle text = 0; auto status = internString(std::move(value), text); if (!status) return status;
        result = {DexValueKind::ObjectReference, text}; return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
