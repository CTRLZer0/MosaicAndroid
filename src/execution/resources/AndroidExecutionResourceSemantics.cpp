#include <mosaicandroid/resources/AndroidResourceTable.h>
#include "AndroidExecutionResourceValue.h"
#include "../core/AndroidExecutionInternal.h"

#include <bit>

namespace mosaic::android {
using namespace execution_detail;
using namespace resource_detail;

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

    if (reference.classDescriptor == "Landroid/content/res/Resources;" &&
        reference.name == "getSystem" &&
        reference.prototypeDescriptor == "()Landroid/content/res/Resources;" &&
        request.argumentWords.empty()) {
        handled = true;
        if (systemResourcesHandle_ == 0) {
            auto status = allocateObject("Landroid/content/res/Resources;", systemResourcesHandle_);
            if (!status) return status;
            auto* resources = mutableObject(systemResourcesHandle_);
            if (resources == nullptr) return invalid("Resources.getSystem allocation lost state");
            resources->instanceFields["android.content.res.Resources:system"] =
                {DexValueKind::Int32, 1u};
        }
        result = {DexValueKind::ObjectReference, systemResourcesHandle_};
        return core::Status::ok();
    }

    if (reference.classDescriptor != "Landroid/content/res/Resources;" &&
        reference.name == "getDrawable" &&
        reference.prototypeDescriptor == "(I)Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 2) {
        const auto* context = object(request.argumentWords[0]);
        if (context == nullptr) return invalid("Context.getDrawable receiver is invalid");
        bool isContext = false;
        auto status = isDescriptorAssignableFrom("Landroid/content/Context;",
                                                 context->classDescriptor, isContext);
        if (!status) return status;
        if (!isContext) return core::Status::ok();
        AndroidObjectHandle drawable = 0;
        status = materializeDrawable(request.argumentWords[1], drawable);
        if (!status) return status;
        handled = true;
        result = {DexValueKind::ObjectReference, drawable};
        return core::Status::ok();
    }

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

    if (reference.name == "getIdentifier" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I" &&
        request.argumentWords.size() == 4) {
        handled = true;
        if (resourceTable_ == nullptr) {
            result = {DexValueKind::Int32, 0};
            return core::Status::ok();
        }
        auto readString = [&](AndroidObjectHandle handle, std::string_view& value) -> bool {
            if (handle == 0) { value = {}; return true; }
            const auto* stringObject = object(handle);
            if (stringObject == nullptr || stringObject->kind != AndroidObjectKind::String) return false;
            value = stringObject->stringValue;
            return true;
        };
        std::string_view name;
        std::string_view type;
        std::string_view package;
        if (!readString(request.argumentWords[1], name) ||
            !readString(request.argumentWords[2], type) ||
            !readString(request.argumentWords[3], package))
            return invalid("Resources.getIdentifier requires String arguments");
        result = {DexValueKind::Int32, resourceTable_->identifier(name, type, package)};
        return core::Status::ok();
    }

    if (reference.name == "getValue" &&
        reference.prototypeDescriptor == "(ILandroid/util/TypedValue;Z)V" &&
        request.argumentWords.size() == 4) {
        handled = true;
        if (request.argumentWords[2] == 0)
            return invalid("Resources.getValue requires a non-null TypedValue");
        auto status = populateTypedValue(request.argumentWords[2], request.argumentWords[1],
                                         request.argumentWords[3] != 0);
        if (!status) return status;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if ((reference.name == "getDimensionPixelSize" ||
         reference.name == "getDimensionPixelOffset") &&
        reference.prototypeDescriptor == "(I)I" && request.argumentWords.size() == 2) {
        handled = true;
        if (resourceTable_ == nullptr)
            return core::Status::error(core::StatusCode::NotFound,
                                       "Resources dimension lookup has no resource table");
        AndroidResourceValue value;
        auto status = resourceTable_->resolveValue(request.argumentWords[1], value);
        if (!status) return status;
        if (value.dataType != kTypeDimension)
            return invalid("Resources dimension accessor requires TYPE_DIMENSION");
        const int32_t pixels = reference.name == "getDimensionPixelOffset"
            ? dimensionPixelOffset(value.data, config_.profile)
            : dimensionPixelSize(value.data, config_.profile);
        result = {DexValueKind::Int32, static_cast<uint32_t>(pixels)};
        return core::Status::ok();
    }
    if (reference.name == "getDimension" &&
        reference.prototypeDescriptor == "(I)F" && request.argumentWords.size() == 2) {
        handled = true;
        if (resourceTable_ == nullptr)
            return core::Status::error(core::StatusCode::NotFound,
                                       "Resources.getDimension has no resource table");
        AndroidResourceValue value;
        auto status = resourceTable_->resolveValue(request.argumentWords[1], value);
        if (!status) return status;
        if (value.dataType != kTypeDimension)
            return invalid("Resources.getDimension requires TYPE_DIMENSION");
        result = {DexValueKind::Int32,
                  std::bit_cast<uint32_t>(applyDimension(value.data, config_.profile))};
        return core::Status::ok();
    }

    if (reference.name == "getDisplayMetrics" &&
        reference.prototypeDescriptor == "()Landroid/util/DisplayMetrics;" &&
        request.argumentWords.size() == 1) {
        handled = true;
        if (displayMetricsHandle_ == 0) {
            auto status = allocateObject("Landroid/util/DisplayMetrics;", displayMetricsHandle_);
            if (!status) return status;
            auto* metrics = mutableObject(displayMetricsHandle_);
            if (metrics == nullptr) return invalid("Resources DisplayMetrics allocation lost state");
            auto field = [](std::string_view name, std::string_view type) {
                return std::string("Landroid/util/DisplayMetrics;->") + std::string(name) + ":" + std::string(type);
            };
            const float density = static_cast<float>(config_.profile.densityDpi) / 160.0f;
            const uint32_t widthPixels = static_cast<uint32_t>(
                (static_cast<uint64_t>(config_.profile.screenWidthDp) * config_.profile.densityDpi + 80u) / 160u);
            const uint32_t heightPixels = static_cast<uint32_t>(
                (static_cast<uint64_t>(config_.profile.screenHeightDp) * config_.profile.densityDpi + 80u) / 160u);
            metrics->instanceFields[field("densityDpi", "I")] = {DexValueKind::Int32, config_.profile.densityDpi};
            metrics->instanceFields[field("widthPixels", "I")] = {DexValueKind::Int32, widthPixels};
            metrics->instanceFields[field("heightPixels", "I")] = {DexValueKind::Int32, heightPixels};
            metrics->instanceFields[field("density", "F")] =
                {DexValueKind::Int32, std::bit_cast<uint32_t>(density)};
            metrics->instanceFields[field("scaledDensity", "F")] =
                {DexValueKind::Int32, std::bit_cast<uint32_t>(density * config_.profile.fontScale)};
        }
        result = {DexValueKind::ObjectReference, displayMetricsHandle_};
        return core::Status::ok();
    }

    if (reference.name == "updateConfiguration" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/res/Configuration;Landroid/util/DisplayMetrics;)V" &&
        request.argumentWords.size() == 3) {
        handled = true;
        const auto* updated = object(request.argumentWords[1]);
        if (updated == nullptr || updated->classDescriptor != kConfiguration)
            return invalid("Resources.updateConfiguration requires a Configuration");
        if (configurationHandle_ == 0) configurationHandle_ = request.argumentWords[1];
        else if (configurationHandle_ != request.argumentWords[1]) {
            auto* current = mutableObject(configurationHandle_);
            if (current == nullptr) return invalid("Resources Configuration singleton is invalid");
            current->instanceFields = updated->instanceFields;
        }
        const auto localeField = updated->instanceFields.find(
            configurationField("locale", "Ljava/util/Locale;"));
        if (localeField != updated->instanceFields.end() &&
            localeField->second.kind == DexValueKind::ObjectReference && localeField->second.bits != 0) {
            const AndroidObjectHandle localeHandle = static_cast<AndroidObjectHandle>(localeField->second.bits);
            const auto* locale = object(localeHandle);
            if (locale == nullptr || locale->classDescriptor != "Ljava/util/Locale;")
                return invalid("Configuration.locale is not a java.util.Locale");
            defaultLocaleHandle_ = localeHandle;
            config_.profile.localeLanguage = locale->stringValue;
            config_.profile.localeCountry = locale->textValue;
            if (localeListHandle_ != 0) {
                auto* locales = mutableObject(localeListHandle_);
                if (locales != nullptr) locales->objectList = {defaultLocaleHandle_};
            }
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.name == "getConfiguration" &&
        reference.prototypeDescriptor == "()Landroid/content/res/Configuration;") {
        handled = true;
        if (configurationHandle_ == 0) {
            auto status = allocateObject(kConfiguration, configurationHandle_);
            if (!status) return status;
            if (defaultLocaleHandle_ == 0) {
                status = allocateObject("Ljava/util/Locale;", defaultLocaleHandle_);
                if (!status) return status;
                auto* locale = mutableObject(defaultLocaleHandle_);
                if (locale == nullptr) return invalid("Resources default Locale allocation lost state");
                locale->stringValue = config_.profile.localeLanguage;
                locale->textValue = config_.profile.localeCountry;
            }
            auto* configuration = mutableObject(configurationHandle_);
            if (configuration == nullptr) return invalid("Resources Configuration allocation lost state");
            initializeProfileConfiguration(*configuration);
            configuration->instanceFields[configurationField("locale", "Ljava/util/Locale;")] =
                {DexValueKind::ObjectReference, defaultLocaleHandle_};
        }
        result = {DexValueKind::ObjectReference, configurationHandle_};
        return core::Status::ok();
    }

    if (reference.name == "getDrawable" &&
        reference.prototypeDescriptor == "(I)Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 2) {
        handled = true;
        AndroidObjectHandle drawable = 0;
        auto status = materializeDrawable(request.argumentWords[1], drawable);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, drawable};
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
