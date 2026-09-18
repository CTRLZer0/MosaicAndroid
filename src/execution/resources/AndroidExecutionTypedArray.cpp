#include "../core/AndroidExecutionInternal.h"
#include <mosaicandroid/resources/AndroidResourceTable.h>
#include "AndroidExecutionResourceValue.h"

#include <bit>
#include <cmath>

namespace mosaic::android {
using namespace execution_detail;
using namespace resource_detail;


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
    const bool obtainStyle = reference.name == "obtainStyledAttributes" &&
        reference.prototypeDescriptor == "(I[I)Landroid/content/res/TypedArray;" &&
        request.argumentWords.size() == 3;
    const bool obtainResources = reference.name == "obtainAttributes" &&
        reference.prototypeDescriptor ==
            "(Landroid/util/AttributeSet;[I)Landroid/content/res/TypedArray;" &&
        request.argumentWords.size() == 3;
    if (obtain1 || obtain2 || obtain4 || obtainStyle || obtainResources) {
        if (request.argumentWords[0] == 0)
            return invalid("obtainStyledAttributes receiver is null");
        const auto* receiver = object(request.argumentWords[0]);
        if (receiver == nullptr) return invalid("obtainStyledAttributes receiver is invalid");

        bool isContext = false;
        auto status = isDescriptorAssignableFrom("Landroid/content/Context;",
                                                 receiver->classDescriptor, isContext);
        if (!status) return status;
        const bool isTheme = receiver->classDescriptor == "Landroid/content/res/Resources$Theme;";
        const bool isResources = receiver->classDescriptor == "Landroid/content/res/Resources;";
        if (!isContext && !isTheme && !isResources) return core::Status::ok();
        if (obtainResources && !isResources) return core::Status::ok();

        const AndroidObjectHandle styleableHandle = request.argumentWords[
            (obtain1 ? 1 : 2)];
        const auto* styleable = object(styleableHandle);
        if (styleable == nullptr || styleable->kind != AndroidObjectKind::ObjectArray ||
            styleable->arrayDescriptor != "[I")
            return invalid("obtainStyledAttributes requires an int[] styleable");

        AndroidObjectHandle attributeSetHandle = 0;
        if (obtain2 || obtain4 || obtainResources) attributeSetHandle = request.argumentWords[1];
        const AndroidObjectInfo* attributeSet = attributeSetHandle == 0 ? nullptr : object(attributeSetHandle);
        if (attributeSetHandle != 0 && attributeSet == nullptr)
            return invalid("obtainStyledAttributes AttributeSet is invalid");

        uint32_t styleResource = config_.themeResource;
        if (obtainStyle) styleResource = request.argumentWords[1];
        else if (isTheme) styleResource = static_cast<uint32_t>(receiver->intValue);
        else if (isResources) styleResource = 0;
        if (obtain4 && request.argumentWords[4] != 0) styleResource = request.argumentWords[4];

        AndroidObjectHandle typedArray = 0;
        status = allocateObject("Landroid/content/res/TypedArray;", typedArray);
        if (!status) return status;
        auto* state = mutableObject(typedArray);
        if (state == nullptr) return invalid("TypedArray allocation lost state");
        state->relatedHandle = styleableHandle;

        const AndroidObjectInfo* xmlNode = nullptr;
        if (attributeSet != nullptr &&
            attributeSet->classDescriptor == "Landroid/content/res/XmlResourceParser;" &&
            attributeSet->iteratorIndex < attributeSet->objectList.size()) {
            const auto* event = object(attributeSet->objectList[attributeSet->iteratorIndex]);
            if (event != nullptr && event->intValue == 2 && event->relatedHandle != 0)
                xmlNode = object(event->relatedHandle);
        }

        for (uint32_t index = 0; index < styleable->arrayElements.size(); ++index) {
            const DexResult attr = styleable->arrayElements[index];
            if (attr.kind != DexValueKind::Int32 || attr.bits == 0) continue;
            const uint32_t attributeID = static_cast<uint32_t>(attr.bits);
            bool populated = false;
            if (xmlNode != nullptr) {
                for (const auto attributeHandle : xmlNode->objectList) {
                    const auto* xmlAttribute = object(attributeHandle);
                    if (xmlAttribute == nullptr || xmlAttribute->viewID != attributeID) continue;
                    const uint32_t rawData = static_cast<uint32_t>(xmlAttribute->longValue);
                    const uint8_t rawType = static_cast<uint8_t>(xmlAttribute->intValue);
                    const std::string rawText = xmlAttribute->textValue;
                    AndroidObjectHandle directText = 0;
                    if (rawType == 0x03u && !rawText.empty()) {
                        auto textStatus = internString(rawText, directText);
                        if (!textStatus) return textStatus;
                    }
                    state = mutableObject(typedArray);
                    if (state == nullptr) return invalid("TypedArray became invalid while reading XML attrs");
                    state->indexedValues[index] = {DexValueKind::Int32, rawData};
                    state->indexedValueTypes[index] = rawType;
                    if (directText != 0) {
                        state->bundleValues["text:" + std::to_string(index)] =
                            {DexValueKind::ObjectReference, directText};
                    }
                    populated = true;
                    break;
                }
            }
            if (populated || resourceTable_ == nullptr || styleResource == 0) continue;
            AndroidResourceValue value;
            auto valueStatus = resourceTable_->resolveBagValue(styleResource, attributeID, value);
            if (!valueStatus) {
                if (valueStatus.code == core::StatusCode::NotFound) continue;
                return valueStatus;
            }
            state = mutableObject(typedArray);
            if (state == nullptr) return invalid("TypedArray became invalid while reading style bag");
            state->indexedValues[index] = {DexValueKind::Int32, value.data};
            state->indexedValueTypes[index] = value.dataType;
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

    auto writeTypedValue = [&](uint32_t index, AndroidObjectHandle targetHandle,
                               bool& present) -> core::Status {
        present = false;
        auto* target = mutableObject(targetHandle);
        if (target == nullptr || target->classDescriptor != "Landroid/util/TypedValue;")
            return invalid("TypedArray TypedValue target is invalid");
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) return core::Status::ok();
        present = true;
        const uint8_t dataType = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        const uint32_t data = static_cast<uint32_t>(found->second.bits);
        if (dataType == kTypeReference && data != 0)
            return populateTypedValue(targetHandle, data, true);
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
        return core::Status::ok();
    };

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
    // A styled attribute read from XML can carry "?attr/..." (TYPE_ATTRIBUTE) and the theme is
    // the only place that turns it into a concrete value. Material widgets read most of their
    // dimensions and colors this way, so resolving here keeps their measurement intact.
    auto resolveStyledValue = [&](uint32_t& data, uint8_t& type) -> core::Status {
        if (resourceTable_ == nullptr) return core::Status::ok();
        if (type == 0x02u) {
            if (config_.themeResource == 0u) return core::Status::ok();
            AndroidResourceValue themed;
            auto status = resourceTable_->resolveBagValue(config_.themeResource, data, themed);
            if (!status) {
                if (status.code == core::StatusCode::NotFound) return core::Status::ok();
                return status;
            }
            data = themed.data;
            type = themed.dataType;
        }
        if (type == kTypeReference) {
            AndroidResourceValue resolved;
            auto status = resourceTable_->resolveValue(data, resolved);
            if (!status) return status;
            data = resolved.data;
            type = resolved.dataType;
        }
        return core::Status::ok();
    };

    const bool dimensionInt =
        (reference.name == "getDimensionPixelOffset" ||
         reference.name == "getDimensionPixelSize") &&
        reference.prototypeDescriptor == "(II)I" && request.argumentWords.size() == 3;
    if (dimensionInt) {
        const uint32_t index = request.argumentWords[1];
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) {
            result = {DexValueKind::Int32, request.argumentWords[2]};
            return core::Status::ok();
        }
        uint32_t data = static_cast<uint32_t>(found->second.bits);
        uint8_t type = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        auto resolveStatus = resolveStyledValue(data, type);
        if (!resolveStatus) return resolveStatus;
        if (type != kTypeDimension)
            return invalid("TypedArray dimension accessor requires TYPE_DIMENSION");
        const int32_t converted = reference.name == "getDimensionPixelOffset"
            ? dimensionPixelOffset(data, config_.profile)
            : dimensionPixelSize(data, config_.profile);
        result = {DexValueKind::Int32, static_cast<uint32_t>(converted)};
        return core::Status::ok();
    }
    if (reference.name == "getDimension" &&
        reference.prototypeDescriptor == "(IF)F" && request.argumentWords.size() == 3) {
        const uint32_t index = request.argumentWords[1];
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) {
            result = {DexValueKind::Int32, request.argumentWords[2]};
            return core::Status::ok();
        }
        uint32_t data = static_cast<uint32_t>(found->second.bits);
        uint8_t type = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        auto resolveStatus = resolveStyledValue(data, type);
        if (!resolveStatus) return resolveStatus;
        if (type != kTypeDimension)
            return invalid("TypedArray.getDimension requires TYPE_DIMENSION");
        result = {DexValueKind::Int32, std::bit_cast<uint32_t>(applyDimension(data, config_.profile))};
        return core::Status::ok();
    }

    if (reference.name == "getFloat" &&
        reference.prototypeDescriptor == "(IF)F" && request.argumentWords.size() == 3) {
        const uint32_t index = request.argumentWords[1];
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) {
            result = {DexValueKind::Int32, request.argumentWords[2]};
            return core::Status::ok();
        }
        uint32_t data = static_cast<uint32_t>(found->second.bits);
        uint8_t type = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        auto resolveStatus = resolveStyledValue(data, type);
        if (!resolveStatus) return resolveStatus;
        float value = 0.0f;
        if (type == kTypeFloat) {
            value = std::bit_cast<float>(data);
        } else if (type >= kTypeFirstInt && type <= kTypeLastInt) {
            value = static_cast<float>(static_cast<int32_t>(data));
        } else {
            return invalid("TypedArray.getFloat requires TYPE_FLOAT or integer-compatible data");
        }
        result = {DexValueKind::Int32, std::bit_cast<uint32_t>(value)};
        return core::Status::ok();
    }

    const bool intDefault =
        (reference.name == "getResourceId" || reference.name == "getInt" ||
         reference.name == "getInteger" || reference.name == "getColor" ||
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
        if (reference.name == "getResourceId") {
            result = {DexValueKind::Int32,
                      dataType == kTypeReference ? value : request.argumentWords[2]};
            return core::Status::ok();
        }
        if (reference.name == "getColor" && dataType == kTypeReference && resourceTable_ != nullptr) {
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
        bool present = false;
        auto status = writeTypedValue(request.argumentWords[1], request.argumentWords[2], present);
        if (!status) return status;
        result = {DexValueKind::Int32, present ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "peekValue" &&
        reference.prototypeDescriptor == "(I)Landroid/util/TypedValue;" &&
        request.argumentWords.size() == 2) {
        if (!typedArray->indexedValues.contains(request.argumentWords[1])) {
            result = {DexValueKind::ObjectReference, 0};
            return core::Status::ok();
        }
        AndroidObjectHandle valueHandle = 0;
        auto status = allocateObject("Landroid/util/TypedValue;", valueHandle);
        if (!status) return status;
        bool present = false;
        status = writeTypedValue(request.argumentWords[1], valueHandle, present);
        if (!status) return status;
        if (!present) return invalid("TypedArray.peekValue lost indexed value during materialization");
        result = {DexValueKind::ObjectReference, valueHandle};
        return core::Status::ok();
    }

    if ((reference.name == "getString" || reference.name == "getText") &&
        request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        const auto direct = typedArray->bundleValues.find("text:" + std::to_string(index));
        if (direct != typedArray->bundleValues.end()) {
            result = direct->second;
            return core::Status::ok();
        }
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) {
            result = {DexValueKind::ObjectReference, 0};
            return core::Status::ok();
        }
        const uint8_t dataType = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        const uint32_t data = static_cast<uint32_t>(found->second.bits);
        std::string text;
        core::Status textStatus = core::Status::error(core::StatusCode::NotFound,
                                                      "TypedArray text is unavailable");
        if (resourceTable_ != nullptr && dataType == kTypeReference && data != 0) {
            textStatus = resourceTable_->resolveString(data, text);
        } else if (resourceTable_ != nullptr && dataType == 0x03u) {
            textStatus = resourceTable_->resolveStringValue({dataType, data}, text);
        }
        if (!textStatus) {
            if (textStatus.code == core::StatusCode::NotFound ||
                textStatus.code == core::StatusCode::InvalidArgument) {
                result = {DexValueKind::ObjectReference, 0};
                return core::Status::ok();
            }
            return textStatus;
        }
        AndroidObjectHandle string = 0;
        auto status = internString(std::move(text), string);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, string};
        return core::Status::ok();
    }
    if (reference.name == "getColorStateList" &&
        reference.prototypeDescriptor == "(I)Landroid/content/res/ColorStateList;" &&
        request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        const auto found = typedArray->indexedValues.find(index);
        if (found == typedArray->indexedValues.end()) {
            result = {DexValueKind::ObjectReference, 0};
            return core::Status::ok();
        }
        const uint8_t dataType = typedArray->indexedValueTypes.contains(index)
            ? typedArray->indexedValueTypes.at(index) : 0u;
        AndroidObjectHandle colors = 0;
        auto status = materializeColorStateList(dataType,
            static_cast<uint32_t>(found->second.bits), colors);
        if (!status) {
            if (status.code == core::StatusCode::NotFound) {
                result = {DexValueKind::ObjectReference, 0};
                return core::Status::ok();
            }
            return status;
        }
        result = {DexValueKind::ObjectReference, colors};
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
