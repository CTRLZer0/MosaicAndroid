#include <mosaicandroid/resources/AndroidResourceTable.h>
#include "../../../core/AndroidExecutionInternal.h"
#include "../../../resources/AndroidFrameworkResourceDefaults.generated.h"

#include <array>
#include <bit>

namespace mosaic::android {
using namespace execution_detail;
namespace {

constexpr std::string_view kTypedValue = "Landroid/util/TypedValue;";

std::string field(std::string_view name, std::string_view type) {
    return std::string(kTypedValue) + "->" + std::string(name) + ":" + std::string(type);
}

}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidTypedValueSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kTypedValue || request.argumentWords.empty())
        return core::Status::ok();
    handled = true;

    auto* value = mutableObject(request.argumentWords[0]);
    if (value == nullptr || value->classDescriptor != kTypedValue)
        return invalid("android.util.TypedValue receiver is invalid");

    if (reference.name == "getFraction" && reference.prototypeDescriptor == "(FF)F" &&
        request.argumentWords.size() == 3) {
        const auto typeIt = value->instanceFields.find(field("type", "I"));
        const auto dataIt = value->instanceFields.find(field("data", "I"));
        if (typeIt == value->instanceFields.end() || dataIt == value->instanceFields.end() ||
            typeIt->second.bits != 0x06u)
            return invalid("TypedValue.getFraction requires TYPE_FRACTION");
        const uint32_t data = static_cast<uint32_t>(dataIt->second.bits);
        static constexpr std::array<float, 4> kRadixMultipliers{
            1.0f / 256.0f,
            1.0f / 32768.0f,
            1.0f / 8388608.0f,
            1.0f / 2147483648.0f,
        };
        const int32_t mantissa = static_cast<int32_t>(data & 0xffffff00u);
        const uint32_t radix = (data >> 4u) & 0x3u;
        const uint32_t unit = data & 0xfu;
        const float fraction = static_cast<float>(mantissa) * kRadixMultipliers[radix];
        const float base = std::bit_cast<float>(request.argumentWords[1]);
        const float parentBase = std::bit_cast<float>(request.argumentWords[2]);
        float resolved = 0.0f;
        if (unit == 0u) resolved = fraction * base;
        else if (unit == 1u) resolved = fraction * parentBase;
        else return invalid("TypedValue.getFraction received unsupported fraction unit");
        result = {DexValueKind::Int32, std::bit_cast<uint32_t>(resolved)};
        return core::Status::ok();
    }

    if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
        value->instanceFields.clear();
        value->instanceFields[field("type", "I")] = {DexValueKind::Int32, 0};
        value->instanceFields[field("data", "I")] = {DexValueKind::Int32, 0};
        value->instanceFields[field("assetCookie", "I")] = {DexValueKind::Int32, 0};
        value->instanceFields[field("resourceId", "I")] = {DexValueKind::Int32, 0};
        value->instanceFields[field("changingConfigurations", "I")] = {DexValueKind::Int32, 0};
        value->instanceFields[field("density", "I")] = {DexValueKind::Int32, 0};
        value->instanceFields[field("string", "Ljava/lang/CharSequence;")] =
            {DexValueKind::ObjectReference, 0};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::populateTypedValue(AndroidObjectHandle typedValueHandle,
                                                         uint32_t resourceID,
                                                         bool resolveReferences) {
    auto* target = mutableObject(typedValueHandle);
    if (target == nullptr || target->classDescriptor != kTypedValue)
        return invalid("Resources.getValue target is not android.util.TypedValue");
    AndroidResourceValue resourceValue;
    const bool frameworkDefault = generated_framework_resources::resolve(resourceID, resourceValue);
    if (!frameworkDefault) {
        if (resourceTable_ == nullptr)
            return core::Status::error(core::StatusCode::NotFound,
                                       "Resources.getValue has no matching framework default or app table");
        if (resolveReferences) {
            auto status = resourceTable_->resolveValue(resourceID, resourceValue);
            if (!status) return status;
        } else {
            AndroidResourceEntry entry;
            auto status = resourceTable_->lookup(resourceID, entry);
            if (!status) return status;
            resourceValue = entry.value;
        }
    }

    target->instanceFields[field("type", "I")] = {DexValueKind::Int32, resourceValue.dataType};
    target->instanceFields[field("data", "I")] = {DexValueKind::Int32, resourceValue.data};
    target->instanceFields[field("assetCookie", "I")] = {DexValueKind::Int32, 1};
    target->instanceFields[field("resourceId", "I")] = {DexValueKind::Int32, resourceID};
    target->instanceFields[field("changingConfigurations", "I")] = {DexValueKind::Int32, 0};
    target->instanceFields[field("density", "I")] = {DexValueKind::Int32, config_.profile.densityDpi};

    AndroidObjectHandle text = 0;
    if (resourceValue.dataType == 0x03u && resourceTable_ != nullptr && !frameworkDefault) {
        std::string stringValue;
        auto status = resourceTable_->resolveString(resourceID, stringValue);
        if (status) {
            status = internString(std::move(stringValue), text);
            if (!status) return status;
        }
    }
    target->instanceFields[field("string", "Ljava/lang/CharSequence;")] =
        {DexValueKind::ObjectReference, text};
    return core::Status::ok();
}

}  // namespace mosaic::android
