#include "../core/AndroidExecutionInternal.h"
#include <mosaicandroid/resources/AndroidResourceTable.h>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchAndroidTypedArraySemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;

    const bool obtain2 = reference.name == "obtainStyledAttributes" &&
        reference.prototypeDescriptor ==
            "(Landroid/util/AttributeSet;[I)Landroid/content/res/TypedArray;" &&
        request.argumentWords.size() == 3;
    const bool obtain4 = reference.name == "obtainStyledAttributes" &&
        reference.prototypeDescriptor ==
            "(Landroid/util/AttributeSet;[III)Landroid/content/res/TypedArray;" &&
        request.argumentWords.size() == 5;
    const bool obtain1 = reference.name == "obtainStyledAttributes" &&
        reference.prototypeDescriptor == "([I)Landroid/content/res/TypedArray;" &&
        request.argumentWords.size() == 2;
    if (obtain1 || obtain2 || obtain4) {
        if (request.argumentWords[0] == 0)
            return invalid("Context.obtainStyledAttributes receiver is null");
        const auto* context = object(request.argumentWords[0]);
        if (context == nullptr) return invalid("Context.obtainStyledAttributes receiver is invalid");
        bool isContext = false;
        auto status = isDescriptorAssignableFrom("Landroid/content/Context;",
                                                 context->classDescriptor, isContext);
        if (!status) return status;
        if (!isContext) return core::Status::ok();
        const AndroidObjectHandle attrs = request.argumentWords[obtain1 ? 1 : 2];
        const auto* attrArray = object(attrs);
        if (attrArray == nullptr || attrArray->kind != AndroidObjectKind::ObjectArray ||
            attrArray->arrayDescriptor != "[I")
            return invalid("Context.obtainStyledAttributes requires an int[] styleable");
        AndroidObjectHandle typedArray = 0;
        status = allocateObject("Landroid/content/res/TypedArray;", typedArray);
        if (!status) return status;
        auto* state = mutableObject(typedArray);
        state->relatedHandle = attrs;
        if (resourceTable_ != nullptr && config_.themeResource != 0) {
            for (uint32_t index = 0; index < attrArray->arrayElements.size(); ++index) {
                const DexResult attr = attrArray->arrayElements[index];
                if (attr.kind != DexValueKind::Int32 || attr.bits == 0) continue;
                AndroidResourceValue value;
                auto valueStatus = resourceTable_->resolveBagValue(
                    config_.themeResource, static_cast<uint32_t>(attr.bits), value);
                if (!valueStatus) {
                    if (valueStatus.code == core::StatusCode::NotFound) continue;
                    return valueStatus;
                }
                state->indexedValues[index] = {DexValueKind::Int32, value.data};
                state->indexedValueTypes[index] = value.dataType;
            }
        }
        result = {DexValueKind::ObjectReference, typedArray};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor != "Landroid/content/res/TypedArray;" ||
        request.argumentWords.empty()) return core::Status::ok();
    handled = true;
    const auto* typedArray = object(request.argumentWords[0]);
    if (typedArray == nullptr)
        return invalid("TypedArray receiver is invalid");

    if (reference.name == "recycle" && reference.prototypeDescriptor == "()V") {
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "hasValue" && reference.prototypeDescriptor == "(I)Z" &&
        request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        result = {DexValueKind::Int32, typedArray->indexedValues.contains(index) ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "getIndexCount" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(typedArray->indexedValues.size())};
        return core::Status::ok();
    }
    if (reference.name == "getIndex" && reference.prototypeDescriptor == "(I)I" &&
        request.argumentWords.size() == 2) {
        const uint32_t ordinal = request.argumentWords[1];
        if (ordinal >= typedArray->indexedValues.size())
            return invalid("TypedArray.getIndex ordinal exceeds populated values");
        auto it = typedArray->indexedValues.begin();
        std::advance(it, ordinal);
        result = {DexValueKind::Int32, it->first};
        return core::Status::ok();
    }
    if (reference.name == "length" && reference.prototypeDescriptor == "()I") {
        uint32_t length = 0;
        auto status = arrayLength(typedArray->relatedHandle, length);
        if (!status) return status;
        result = {DexValueKind::Int32, length};
        return core::Status::ok();
    }
    const bool intDefault =
        (reference.name == "getResourceId" || reference.name == "getInt" ||
         reference.name == "getInteger" || reference.name == "getColor" ||
         reference.name == "getDimensionPixelSize" ||
         reference.name == "getLayoutDimension") &&
        reference.prototypeDescriptor == "(II)I" && request.argumentWords.size() == 3;
    if (intDefault) {
        const uint32_t index = request.argumentWords[1];
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) {
            result = {DexValueKind::Int32, request.argumentWords[2]};
            return core::Status::ok();
        }
        uint32_t value = static_cast<uint32_t>(found->second.bits);
        const uint8_t dataType = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        if (reference.name == "getColor" && dataType == 0x01u && resourceTable_ != nullptr) {
            AndroidResourceValue resolved;
            auto status = resourceTable_->resolveValue(value, resolved);
            if (!status) return status;
            value = resolved.data;
        }
        result = {DexValueKind::Int32, value};
        return core::Status::ok();
    }
    if (reference.name == "getBoolean" &&
        reference.prototypeDescriptor == "(IZ)Z" && request.argumentWords.size() == 3) {
        const uint32_t index = request.argumentWords[1];
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) {
            result = {DexValueKind::Int32, request.argumentWords[2] ? 1u : 0u};
            return core::Status::ok();
        }
        uint32_t value = static_cast<uint32_t>(found->second.bits);
        const uint8_t dataType = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        if (dataType == 0x01u && resourceTable_ != nullptr) {
            AndroidResourceValue resolved;
            auto status = resourceTable_->resolveValue(value, resolved);
            if (!status) return status;
            value = resolved.data;
        }
        result = {DexValueKind::Int32, value != 0 ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "getValue" &&
        reference.prototypeDescriptor == "(ILandroid/util/TypedValue;)Z" &&
        request.argumentWords.size() == 3) {
        const uint32_t index = request.argumentWords[1];
        const AndroidObjectHandle targetHandle = request.argumentWords[2];
        auto* target = mutableObject(targetHandle);
        if (target == nullptr || target->classDescriptor != "Landroid/util/TypedValue;")
            return invalid("TypedArray.getValue target is not android.util.TypedValue");
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) {
            result = {DexValueKind::Int32, 0};
            return core::Status::ok();
        }
        const uint8_t dataType = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        const uint32_t data = static_cast<uint32_t>(found->second.bits);
        if (dataType == 0x01u && data != 0) {
            auto status = populateTypedValue(targetHandle, data, true);
            if (!status) return status;
        } else {
            auto key = [](std::string_view name, std::string_view type) {
                return std::string("Landroid/util/TypedValue;->") + std::string(name) + ":" + std::string(type);
            };
            target->instanceFields[key("type", "I")] = {DexValueKind::Int32, dataType};
            target->instanceFields[key("data", "I")] = {DexValueKind::Int32, data};
            target->instanceFields[key("assetCookie", "I")] = {DexValueKind::Int32, 1};
            target->instanceFields[key("resourceId", "I")] = {DexValueKind::Int32, 0};
            target->instanceFields[key("changingConfigurations", "I")] = {DexValueKind::Int32, 0};
            target->instanceFields[key("density", "I")] = {DexValueKind::Int32, config_.profile.densityDpi};
            target->instanceFields[key("string", "Ljava/lang/CharSequence;")] =
                {DexValueKind::ObjectReference, 0};
        }
        result = {DexValueKind::Int32, 1};
        return core::Status::ok();
    }

    if ((reference.name == "getString" || reference.name == "getText") &&
        request.argumentWords.size() == 2) {
        result = {DexValueKind::ObjectReference, 0};
        return core::Status::ok();
    }
    if (reference.name == "getDrawable" &&
        reference.prototypeDescriptor == "(I)Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) {
            result = {DexValueKind::ObjectReference, 0};
            return core::Status::ok();
        }
        const uint8_t dataType = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        if (dataType != 0x01u) {
            result = {DexValueKind::ObjectReference, 0};
            return core::Status::ok();
        }
        AndroidObjectHandle drawable = 0;
        auto status = materializeDrawable(static_cast<uint32_t>(found->second.bits), drawable);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, drawable};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
