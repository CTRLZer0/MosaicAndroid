#include <mosaicandroid/resources/AndroidResourceTable.h>
#include "../core/AndroidExecutionInternal.h"

#include <bit>

namespace mosaic::android {
using namespace execution_detail;

namespace {
constexpr uint8_t kTypeIntColorArgb8 = 0x1c;
constexpr uint8_t kTypeIntColorRgb4 = 0x1f;
constexpr std::string_view kConfiguration = "Landroid/content/res/Configuration;";

std::string configurationField(std::string_view name, std::string_view type) {
    return std::string(kConfiguration) + "->" + std::string(name) + ":" + std::string(type);
}
}

core::Status AndroidExecutionContext::dispatchAndroidResourceSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    {
        bool typedArrayHandled = false;
        auto status = dispatchAndroidTypedArraySemantics(reference, request, result, typedArrayHandled);
        if (!status || typedArrayHandled) { handled = typedArrayHandled; return status; }
    }

    auto initializeProfileConfiguration = [&](AndroidObjectInfo& configuration) {
        configuration.instanceFields[configurationField("fontScale", "F")] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(config_.profile.fontScale)};
        configuration.instanceFields[configurationField("mcc", "I")] = {DexValueKind::Int32, 0};
        configuration.instanceFields[configurationField("mnc", "I")] = {DexValueKind::Int32, 0};
        configuration.instanceFields[configurationField("touchscreen", "I")] = {DexValueKind::Int32, 3};
        configuration.instanceFields[configurationField("keyboard", "I")] = {DexValueKind::Int32, 1};
        configuration.instanceFields[configurationField("navigation", "I")] = {DexValueKind::Int32, 1};
        configuration.instanceFields[configurationField("orientation", "I")] =
            {DexValueKind::Int32, config_.profile.orientation};
        configuration.instanceFields[configurationField("uiMode", "I")] =
            {DexValueKind::Int32, config_.profile.uiMode};
        configuration.instanceFields[configurationField("screenWidthDp", "I")] =
            {DexValueKind::Int32, config_.profile.screenWidthDp};
        configuration.instanceFields[configurationField("screenHeightDp", "I")] =
            {DexValueKind::Int32, config_.profile.screenHeightDp};
        configuration.instanceFields[configurationField("smallestScreenWidthDp", "I")] =
            {DexValueKind::Int32, config_.profile.smallestScreenWidthDp};
        configuration.instanceFields[configurationField("densityDpi", "I")] =
            {DexValueKind::Int32, config_.profile.densityDpi};
    };

    if (reference.classDescriptor != "Landroid/content/res/Resources;" &&
        reference.name == "getColor" && reference.prototypeDescriptor == "(I)I" &&
        request.argumentWords.size() == 2) {
        const auto* context = object(request.argumentWords[0]);
        if (context == nullptr) return invalid("Context.getColor receiver is invalid");
        bool isContext = false;
        auto status = isDescriptorAssignableFrom("Landroid/content/Context;",
                                                 context->classDescriptor, isContext);
        if (!status) return status;
        if (!isContext) return core::Status::ok();
        if (resourceTable_ == nullptr)
            return core::Status::error(core::StatusCode::NotFound,
                                       "Context.getColor has no resources.arsc table");
        AndroidResourceValue value;
        status = resourceTable_->resolveValue(request.argumentWords[1], value);
        if (!status) return status;
        if (value.dataType < kTypeIntColorArgb8 || value.dataType > kTypeIntColorRgb4)
            return unsupported("Context.getColor requires a complex color resource not implemented yet");
        handled = true;
        result = {DexValueKind::Int32, value.data};
        return core::Status::ok();
    }

    if (reference.name == "getResources" &&
        reference.prototypeDescriptor == "()Landroid/content/res/Resources;" &&
        request.argumentWords.size() == 1) {
        if (request.argumentWords[0] == 0) return invalid("Context.getResources receiver is null");
        const auto* context = object(request.argumentWords[0]);
        if (context == nullptr) return invalid("Context.getResources receiver is invalid");
        bool isContext = false;
        auto typeStatus = isDescriptorAssignableFrom("Landroid/content/Context;",
                                                     context->classDescriptor, isContext);
        if (!typeStatus) return typeStatus;
        if (!isContext) return core::Status::ok();
        handled = true;
        if (resourcesHandle_ == 0) {
            auto status = allocateObject("Landroid/content/res/Resources;", resourcesHandle_);
            if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, resourcesHandle_};
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/content/res/Configuration;") {
        handled = true;
        if (request.argumentWords.empty()) return invalid("Configuration receiver is missing");
        auto* configuration = mutableObject(request.argumentWords[0]);
        if (configuration == nullptr || configuration->classDescriptor != kConfiguration)
            return invalid("Configuration receiver is invalid");
        if (reference.name == "getLocales" &&
            reference.prototypeDescriptor == "()Landroid/os/LocaleList;") {
            if (localeListHandle_ == 0) {
                auto status = allocateObject("Landroid/os/LocaleList;", localeListHandle_);
                if (!status) return status;
                auto* locales = mutableObject(localeListHandle_);
                if (locales == nullptr) return invalid("Configuration LocaleList allocation lost state");
                if (defaultLocaleHandle_ == 0) {
                    status = allocateObject("Ljava/util/Locale;", defaultLocaleHandle_);
                    if (!status) return status;
                    auto* locale = mutableObject(defaultLocaleHandle_);
                    if (locale == nullptr) return invalid("Configuration Locale allocation lost state");
                    locale->stringValue = config_.profile.localeLanguage;
                    locale->textValue = config_.profile.localeCountry;
                }
                locales->objectList = {defaultLocaleHandle_};
            }
            result = {DexValueKind::ObjectReference, localeListHandle_};
            return core::Status::ok();
        }
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
            configuration->instanceFields.clear();
            configuration->instanceFields[configurationField("fontScale", "F")] =
                {DexValueKind::Int32, std::bit_cast<uint32_t>(1.0f)};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.name == "<init>" || reference.name == "setTo") &&
            reference.prototypeDescriptor == "(Landroid/content/res/Configuration;)V" &&
            request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr || source->classDescriptor != kConfiguration)
                return invalid("Configuration copy source is invalid");
            configuration->instanceFields = source->instanceFields;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if (reference.classDescriptor != "Landroid/content/res/Resources;" ||
        request.argumentWords.empty()) return core::Status::ok();
    const auto* resources = object(request.argumentWords[0]);
    if (resources == nullptr || resources->classDescriptor != "Landroid/content/res/Resources;")
        return invalid("Resources receiver is invalid");

    if (reference.name == "getConfiguration" &&
        reference.prototypeDescriptor == "()Landroid/content/res/Configuration;") {
        handled = true;
        if (configurationHandle_ == 0) {
            auto status = allocateObject(kConfiguration, configurationHandle_);
            if (!status) return status;
            auto* configuration = mutableObject(configurationHandle_);
            if (configuration == nullptr) return invalid("Resources Configuration allocation lost state");
            initializeProfileConfiguration(*configuration);
        }
        result = {DexValueKind::ObjectReference, configurationHandle_};
        return core::Status::ok();
    }

    if (reference.name == "getColor" && reference.prototypeDescriptor == "(I)I" &&
        request.argumentWords.size() == 2) {
        handled = true;
        if (resourceTable_ == nullptr)
            return core::Status::error(core::StatusCode::NotFound,
                                       "Resources.getColor has no resources.arsc table");
        AndroidResourceValue value;
        auto status = resourceTable_->resolveValue(request.argumentWords[1], value);
        if (!status) return status;
        if (value.dataType < kTypeIntColorArgb8 || value.dataType > kTypeIntColorRgb4)
            return unsupported("Resources.getColor requires a complex color resource not implemented yet");
        result = {DexValueKind::Int32, value.data};
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
