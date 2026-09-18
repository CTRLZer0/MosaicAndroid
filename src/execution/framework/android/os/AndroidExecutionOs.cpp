#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <array>
#include <filesystem>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::readAndroidOsStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Landroid/os/Environment;" ||
        reference.typeDescriptor != "Ljava/lang/String;") {
        return core::Status::ok();
    }

    struct EnvironmentStringField {
        std::string_view name;
        std::string_view value;
    };
    static constexpr std::array<EnvironmentStringField, 17> kFields{{
        {"MEDIA_UNKNOWN", "unknown"}, {"MEDIA_REMOVED", "removed"},
        {"MEDIA_UNMOUNTED", "unmounted"}, {"MEDIA_CHECKING", "checking"},
        {"MEDIA_NOFS", "nofs"}, {"MEDIA_MOUNTED", "mounted"},
        {"MEDIA_MOUNTED_READ_ONLY", "mounted_ro"}, {"MEDIA_SHARED", "shared"},
        {"MEDIA_BAD_REMOVAL", "bad_removal"}, {"MEDIA_UNMOUNTABLE", "unmountable"},
        {"DIRECTORY_MUSIC", "Music"}, {"DIRECTORY_PODCASTS", "Podcasts"},
        {"DIRECTORY_RINGTONES", "Ringtones"}, {"DIRECTORY_ALARMS", "Alarms"},
        {"DIRECTORY_NOTIFICATIONS", "Notifications"}, {"DIRECTORY_PICTURES", "Pictures"},
        {"DIRECTORY_MOVIES", "Movies"},
    }};
    std::string_view value;
    for (const auto& field : kFields) {
        if (field.name == reference.name) { value = field.value; break; }
    }
    if (value.empty()) {
        if (reference.name == "DIRECTORY_DOWNLOADS") value = "Download";
        else if (reference.name == "DIRECTORY_DCIM") value = "DCIM";
        else if (reference.name == "DIRECTORY_DOCUMENTS") value = "Documents";
        else if (reference.name == "DIRECTORY_SCREENSHOTS") value = "Screenshots";
        else if (reference.name == "DIRECTORY_AUDIOBOOKS") value = "Audiobooks";
        else if (reference.name == "DIRECTORY_RECORDINGS") value = "Recordings";
        else return core::Status::ok();
    }
    AndroidObjectHandle string = 0;
    auto status = internString(std::string(value), string);
    if (!status) return status;
    handled = true;
    out = {DexValueKind::ObjectReference, string};
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidOsSemantics(
    const DexMethodReference& reference,
    const DexInvokeRequest& request,
    DexResult& result,
    bool& handled) {
    handled = false;

    if (reference.classDescriptor == "Landroid/os/Trace;") {
        // AndroidX uses Trace only as instrumentation around framework work. Preserve
        // the API contract without coupling guest execution to a host tracing backend.
        if (reference.name == "beginSection" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;)V" &&
            request.argumentWords.size() == 1) {
            if (request.argumentWords[0] != 0 && object(request.argumentWords[0]) == nullptr)
                return invalid("Trace.beginSection received an invalid String");
            result.kind = DexValueKind::Void;
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "endSection" &&
            reference.prototypeDescriptor == "()V" && request.argumentWords.empty()) {
            result.kind = DexValueKind::Void;
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "isEnabled" &&
            reference.prototypeDescriptor == "()Z" && request.argumentWords.empty()) {
            result = {DexValueKind::Int32, 0u};
            handled = true;
            return core::Status::ok();
        }
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/os/Environment;") {
        if (reference.name == "getExternalStorageDirectory" &&
            reference.prototypeDescriptor == "()Ljava/io/File;" &&
            request.argumentWords.empty()) {
            AndroidObjectHandle file = 0;
            auto status = allocateObject("Ljava/io/File;", file);
            if (!status) return status;
            auto* state = mutableObject(file);
            if (state == nullptr) return invalid("Environment external storage File allocation lost state");
            state->stringValue = "/storage/emulated/0";
            result = {DexValueKind::ObjectReference, file};
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "getExternalStoragePublicDirectory" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/io/File;" &&
            request.argumentWords.size() == 1) {
            const auto* type = object(request.argumentWords[0]);
            if (type == nullptr || type->kind != AndroidObjectKind::String)
                return invalid("Environment.getExternalStoragePublicDirectory requires a String");
            std::filesystem::path path("/storage/emulated/0");
            path /= type->stringValue;
            AndroidObjectHandle file = 0;
            auto status = allocateObject("Ljava/io/File;", file);
            if (!status) return status;
            auto* state = mutableObject(file);
            if (state == nullptr) return invalid("Environment public storage File allocation lost state");
            state->stringValue = path.lexically_normal().generic_string();
            result = {DexValueKind::ObjectReference, file};
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "getExternalStorageState" &&
            reference.prototypeDescriptor == "()Ljava/lang/String;" &&
            request.argumentWords.empty()) {
            AndroidObjectHandle text = 0;
            auto status = internString("mounted", text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            handled = true;
            return core::Status::ok();
        }
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/os/LocaleList;") {
        handled = true;
        if (reference.name == "<init>" &&
            reference.prototypeDescriptor == "([Ljava/util/Locale;)V" &&
            request.argumentWords.size() == 2) {
            auto* list = mutableObject(request.argumentWords[0]);
            const auto* array = object(request.argumentWords[1]);
            if (list == nullptr || array == nullptr || array->kind != AndroidObjectKind::ObjectArray)
                return invalid("LocaleList(Locale[]) arguments are invalid");
            list->objectList.clear();
            list->objectList.reserve(array->arrayElements.size());
            for (const auto& element : array->arrayElements) {
                if (element.kind != DexValueKind::ObjectReference)
                    return invalid("LocaleList(Locale[]) contains a non-reference element");
                if (element.bits == 0 || object(static_cast<AndroidObjectHandle>(element.bits)) == nullptr)
                    return invalid("LocaleList(Locale[]) contains a null/invalid Locale");
                list->objectList.push_back(static_cast<AndroidObjectHandle>(element.bits));
            }
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "getDefault" &&
            reference.prototypeDescriptor == "()Landroid/os/LocaleList;" &&
            request.argumentWords.empty()) {
            if (localeListHandle_ == 0) {
                auto status = allocateObject("Landroid/os/LocaleList;", localeListHandle_);
                if (!status) return status;
                if (defaultLocaleHandle_ == 0) {
                    status = allocateObject("Ljava/util/Locale;", defaultLocaleHandle_);
                    if (!status) return status;
                    auto* locale = mutableObject(defaultLocaleHandle_);
                    locale->stringValue = config_.profile.localeLanguage;
                    locale->textValue = config_.profile.localeCountry;
                }
                mutableObject(localeListHandle_)->objectList = {defaultLocaleHandle_};
            }
            result = {DexValueKind::ObjectReference, localeListHandle_};
            return core::Status::ok();
        }
        if (request.argumentWords.empty()) return invalid("LocaleList receiver is missing");
        const auto* list = object(request.argumentWords[0]);
        if (list == nullptr) return invalid("LocaleList receiver is invalid");
        if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(list->objectList.size())};
            return core::Status::ok();
        }
        if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
            result = {DexValueKind::Int32, list->objectList.empty() ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "get" && reference.prototypeDescriptor == "(I)Ljava/util/Locale;" &&
            request.argumentWords.size() == 2) {
            const auto index = request.argumentWords[1];
            if (index >= list->objectList.size()) return invalid("LocaleList.get index is out of bounds");
            result = {DexValueKind::ObjectReference, list->objectList[index]};
            return core::Status::ok();
        }
        if (reference.name == "toLanguageTags" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            std::string tags = config_.profile.localeLanguage;
            if (!config_.profile.localeCountry.empty()) tags += "-" + config_.profile.localeCountry;
            AndroidObjectHandle text = 0; auto status = internString(tags, text); if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/os/Looper;") {
        handled = true;
        if ((reference.name == "getMainLooper" || reference.name == "myLooper") &&
            reference.prototypeDescriptor == "()Landroid/os/Looper;") {
            auto status = ensureMainRuntimeThread();
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference;
            result.bits = mainLooperHandle_;
            return core::Status::ok();
        }
        if (reference.name == "getThread" &&
            reference.prototypeDescriptor == "()Ljava/lang/Thread;" &&
            request.argumentWords.size() == 1) {
            const auto* looper = object(request.argumentWords[0]);
            if (looper == nullptr || looper->classDescriptor != "Landroid/os/Looper;")
                return invalid("Looper.getThread receiver is invalid");
            auto status = ensureMainRuntimeThread();
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference;
            result.bits = looper->relatedHandle != 0 ? looper->relatedHandle : mainThreadHandle_;
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if (reference.classDescriptor != "Landroid/os/Handler;") return core::Status::ok();
    handled = true;
    if (reference.name == "<init>" && !request.argumentWords.empty()) {
        auto* handler = mutableObject(request.argumentWords[0]);
        if (handler == nullptr) return invalid("Handler constructor receiver is invalid");
        auto status = ensureMainRuntimeThread();
        if (!status) return status;
        AndroidObjectHandle looper = mainLooperHandle_;
        if ((reference.prototypeDescriptor == "(Landroid/os/Looper;)V" ||
             reference.prototypeDescriptor == "(Landroid/os/Looper;Landroid/os/Handler$Callback;)V") &&
            request.argumentWords.size() >= 2) {
            looper = request.argumentWords[1];
            if (looper == 0 || object(looper) == nullptr) return invalid("Handler requires a valid Looper");
        }
        handler->relatedHandle = looper;
        handler->objectList.clear();
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "getLooper" && reference.prototypeDescriptor == "()Landroid/os/Looper;" &&
        request.argumentWords.size() == 1) {
        const auto* handler = object(request.argumentWords[0]);
        if (handler == nullptr) return invalid("Handler.getLooper receiver is invalid");
        result.kind = DexValueKind::ObjectReference;
        result.bits = handler->relatedHandle;
        return core::Status::ok();
    }
    if ((reference.name == "post" || reference.name == "postAtFrontOfQueue") &&
        reference.prototypeDescriptor == "(Ljava/lang/Runnable;)Z" && request.argumentWords.size() == 2) {
        auto* handler = mutableObject(request.argumentWords[0]);
        if (handler == nullptr || request.argumentWords[1] == 0 || object(request.argumentWords[1]) == nullptr)
            return invalid("Handler.post arguments are invalid");
        if (reference.name == "postAtFrontOfQueue") handler->objectList.insert(handler->objectList.begin(), request.argumentWords[1]);
        else handler->objectList.push_back(request.argumentWords[1]);
        result.kind = DexValueKind::Int32; result.bits = 1;
        return core::Status::ok();
    }
    if (reference.name == "postDelayed" && reference.prototypeDescriptor == "(Ljava/lang/Runnable;J)Z" &&
        request.argumentWords.size() == 4) {
        auto* handler = mutableObject(request.argumentWords[0]);
        if (handler == nullptr || request.argumentWords[1] == 0 || object(request.argumentWords[1]) == nullptr)
            return invalid("Handler.postDelayed arguments are invalid");
        handler->objectList.push_back(request.argumentWords[1]);
        result.kind = DexValueKind::Int32; result.bits = 1;
        return core::Status::ok();
    }
    if (reference.name == "removeCallbacks" && reference.prototypeDescriptor == "(Ljava/lang/Runnable;)V" &&
        request.argumentWords.size() == 2) {
        auto* handler = mutableObject(request.argumentWords[0]);
        if (handler == nullptr) return invalid("Handler.removeCallbacks receiver is invalid");
        std::erase(handler->objectList, request.argumentWords[1]);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
