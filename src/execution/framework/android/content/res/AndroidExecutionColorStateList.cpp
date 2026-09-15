#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/resources/AndroidBinaryXml.h>
#include <mosaicandroid/resources/AndroidResourceTable.h>
#include "../../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <bit>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kColorStateList = "Landroid/content/res/ColorStateList;";
constexpr uint8_t kTypeReference = 0x01;
constexpr uint8_t kTypeFloat = 0x04;
constexpr uint8_t kTypeIntBoolean = 0x12;

bool isColorType(uint8_t type) noexcept { return type >= 0x1cu && type <= 0x1fu; }
uint32_t applyAlpha(uint32_t color, uint32_t alpha) noexcept {
    return (color & 0x00ffffffu) | ((alpha & 0xffu) << 24u);
}
}

core::Status AndroidExecutionContext::materializeColorStateList(
    uint32_t dataType, uint32_t data, AndroidObjectHandle& out) {
    out = 0;
    auto allocateSimple = [&](uint32_t color) -> core::Status {
        auto status = allocateObject(std::string(kColorStateList), out);
        if (!status) return status;
        auto* state = mutableObject(out);
        if (state == nullptr) return invalid("ColorStateList allocation lost state");
        state->longValue = color;
        state->indexedValues[0] = {DexValueKind::Int32, color};
        return core::Status::ok();
    };

    if (isColorType(static_cast<uint8_t>(dataType))) return allocateSimple(data);
    if (dataType != kTypeReference || data == 0 || resourceTable_ == nullptr)
        return core::Status::error(core::StatusCode::NotFound,
                                   "ColorStateList value is neither color nor reference");

    AndroidResourceValue resolved;
    auto status = resourceTable_->resolveValue(data, resolved);
    if (status && isColorType(resolved.dataType)) return allocateSimple(resolved.data);
    if (!status && status.code != core::StatusCode::NotFound) return status;

    std::string filePath;
    status = resourceTable_->resolveFilePath(data, filePath);
    if (!status) return status;
    std::shared_ptr<AndroidBinaryXmlDocument> xml;
    status = AndroidBinaryXmlDocument::loadFromApk(config_.apkPath, filePath, xml);
    if (!status) return status;
    const auto* root = xml->root();
    if (root == nullptr || root->name != "selector")
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "ColorStateList XML root is not selector");

    status = allocateObject(std::string(kColorStateList), out);
    if (!status) return status;
    auto* list = mutableObject(out);
    if (list == nullptr) return invalid("ColorStateList selector allocation lost state");
    uint32_t defaultColor = 0;
    bool haveDefault = false;
    uint32_t itemIndex = 0;
    for (const auto& item : root->children) {
        if (item.name != "item") continue;
        uint32_t color = 0;
        bool haveColor = false;
        float alpha = 1.0f;
        std::vector<int32_t> states;
        for (const auto& attr : item.attributes) {
            if (attr.name == "color") {
                if (isColorType(attr.dataType)) { color = attr.data; haveColor = true; }
                else if (attr.dataType == kTypeReference && resourceTable_ != nullptr) {
                    AndroidResourceValue value;
                    auto valueStatus = resourceTable_->resolveValue(attr.data, value);
                    if (!valueStatus) return valueStatus;
                    if (!isColorType(value.dataType))
                        return core::Status::error(core::StatusCode::Unsupported,
                                                   "ColorStateList item reference is not a color");
                    color = value.data; haveColor = true;
                }
            } else if (attr.name == "alpha") {
                if (attr.dataType == kTypeFloat) alpha = std::bit_cast<float>(attr.data);
            } else if (attr.name.starts_with("state_") && attr.resourceID != 0) {
                const bool enabled = attr.dataType == kTypeIntBoolean ? attr.data != 0 : attr.data != 0;
                states.push_back(enabled ? static_cast<int32_t>(attr.resourceID)
                                         : -static_cast<int32_t>(attr.resourceID));
            }
        }
        if (!haveColor) continue;
        if (alpha < 1.0f) {
            const uint32_t sourceAlpha = color >> 24u;
            const uint32_t scaled = static_cast<uint32_t>(std::clamp(alpha, 0.0f, 1.0f) * sourceAlpha + 0.5f);
            color = applyAlpha(color, scaled);
        }
        AndroidObjectHandle stateArray = 0;
        status = allocateObject("[I", stateArray);
        if (!status) return status;
        auto* stateObject = mutableObject(stateArray);
        if (stateObject == nullptr) return invalid("ColorStateList state array lost state");
        stateObject->kind = AndroidObjectKind::ObjectArray;
        stateObject->arrayDescriptor = "[I";
        stateObject->arrayElements.resize(states.size());
        for (size_t i = 0; i < states.size(); ++i)
            stateObject->arrayElements[i] = {DexValueKind::Int32, static_cast<uint32_t>(states[i])};
        list = mutableObject(out);
        if (list == nullptr) return invalid("ColorStateList became invalid while populating selector");
        list->objectList.push_back(stateArray);
        list->indexedValues[itemIndex++] = {DexValueKind::Int32, color};
        if (states.empty() || !haveDefault) {
            defaultColor = color;
            if (states.empty()) haveDefault = true;
        }
    }
    if (list->indexedValues.empty())
        return core::Status::error(core::StatusCode::InvalidFormat,
                                   "ColorStateList selector has no usable items");
    list->longValue = defaultColor;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidColorStateListSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kColorStateList) return core::Status::ok();

    if (reference.name == "valueOf" && reference.prototypeDescriptor == "(I)Landroid/content/res/ColorStateList;" &&
        request.argumentWords.size() == 1) {
        AndroidObjectHandle handle = 0;
        auto status = materializeColorStateList(0x1c, request.argumentWords[0], handle);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, handle}; handled = true; return core::Status::ok();
    }
    if (reference.name == "<init>" && reference.prototypeDescriptor == "([[I[I)V" &&
        request.argumentWords.size() == 3) {
        auto* list = mutableObject(request.argumentWords[0]);
        const auto* states = object(request.argumentWords[1]);
        const auto* colors = object(request.argumentWords[2]);
        if (list == nullptr || states == nullptr || colors == nullptr ||
            states->arrayDescriptor != "[[I" || colors->arrayDescriptor != "[I")
            return invalid("ColorStateList constructor requires int[][] states and int[] colors");
        if (states->arrayElements.size() != colors->arrayElements.size())
            return invalid("ColorStateList state/color arrays have different lengths");

        std::vector<AndroidObjectHandle> stateSpecs;
        stateSpecs.reserve(states->arrayElements.size());
        uint32_t defaultColor = colors->arrayElements.empty()
            ? 0xffff0000u : static_cast<uint32_t>(colors->arrayElements.front().bits);
        bool haveExplicitDefault = false;
        for (size_t index = 0; index < states->arrayElements.size(); ++index) {
            const auto stateValue = states->arrayElements[index];
            const auto colorValue = colors->arrayElements[index];
            if (stateValue.kind != DexValueKind::ObjectReference ||
                colorValue.kind != DexValueKind::Int32)
                return invalid("ColorStateList constructor array element types are invalid");
            const auto stateHandle = static_cast<AndroidObjectHandle>(stateValue.bits);
            const auto* stateSpec = object(stateHandle);
            if (stateSpec == nullptr || stateSpec->arrayDescriptor != "[I")
                return invalid("ColorStateList constructor contains an invalid state spec");
            stateSpecs.push_back(stateHandle);
            if (!haveExplicitDefault && stateSpec->arrayElements.empty()) {
                defaultColor = static_cast<uint32_t>(colorValue.bits);
                haveExplicitDefault = true;
            }
        }
        list = mutableObject(request.argumentWords[0]);
        list->objectList = std::move(stateSpecs);
        list->indexedValues.clear();
        for (size_t index = 0; index < colors->arrayElements.size(); ++index)
            list->indexedValues[static_cast<uint32_t>(index)] = colors->arrayElements[index];
        list->longValue = defaultColor;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (request.argumentWords.empty()) return core::Status::ok();
    auto* list = mutableObject(request.argumentWords[0]);
    if (list == nullptr) return invalid("ColorStateList receiver is invalid");

    if (reference.name == "getDefaultColor" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(list->longValue)};
        handled = true; return core::Status::ok();
    }
    if (reference.name == "isStateful" && reference.prototypeDescriptor == "()Z") {
        bool stateful = false;
        for (auto handle : list->objectList) {
            const auto* states = object(handle);
            if (states != nullptr && !states->arrayElements.empty()) { stateful = true; break; }
        }
        result = {DexValueKind::Int32, stateful ? 1u : 0u}; handled = true; return core::Status::ok();
    }
    if (reference.name == "getColorForState" && reference.prototypeDescriptor == "([II)I" &&
        request.argumentWords.size() == 3) {
        const auto* query = object(request.argumentWords[1]);
        if (request.argumentWords[1] != 0 && (query == nullptr || query->arrayDescriptor != "[I"))
            return invalid("ColorStateList.getColorForState requires int[] stateSet");
        auto hasState = [&](int32_t state) {
            if (query == nullptr) return false;
            return std::any_of(query->arrayElements.begin(), query->arrayElements.end(),
                [&](const DexResult& value) { return static_cast<int32_t>(value.bits) == state; });
        };
        for (size_t index = 0; index < list->objectList.size(); ++index) {
            const auto* spec = object(list->objectList[index]);
            if (spec == nullptr) continue;
            bool matches = true;
            for (const auto& value : spec->arrayElements) {
                const int32_t state = static_cast<int32_t>(value.bits);
                if ((state > 0 && !hasState(state)) || (state < 0 && hasState(-state))) {
                    matches = false; break;
                }
            }
            if (!matches) continue;
            const auto found = list->indexedValues.find(static_cast<uint32_t>(index));
            if (found != list->indexedValues.end()) {
                result = {DexValueKind::Int32, found->second.bits}; handled = true; return core::Status::ok();
            }
        }
        result = {DexValueKind::Int32, request.argumentWords[2]}; handled = true; return core::Status::ok();
    }
    if (reference.name == "withAlpha" && reference.prototypeDescriptor == "(I)Landroid/content/res/ColorStateList;" &&
        request.argumentWords.size() == 2) {
        AndroidObjectHandle copy = 0;
        auto status = allocateObject(std::string(kColorStateList), copy);
        if (!status) return status;
        auto* target = mutableObject(copy);
        if (target == nullptr) return invalid("ColorStateList.withAlpha allocation lost state");
        target->objectList = list->objectList;
        for (const auto& [index, value] : list->indexedValues)
            target->indexedValues[index] = {DexValueKind::Int32,
                applyAlpha(static_cast<uint32_t>(value.bits), request.argumentWords[1])};
        target->longValue = applyAlpha(static_cast<uint32_t>(list->longValue), request.argumentWords[1]);
        result = {DexValueKind::ObjectReference, copy}; handled = true; return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
