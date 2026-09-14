#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kRect = "Landroid/graphics/Rect;";
std::string field(std::string_view name) {
    return std::string(kRect) + "->" + std::string(name) + ":I";
}
int32_t getField(const AndroidObjectInfo& object, std::string_view name) {
    const auto it = object.instanceFields.find(field(name));
    return it == object.instanceFields.end() ? 0 : static_cast<int32_t>(it->second.bits);
}
void setField(AndroidObjectInfo& object, std::string_view name, int32_t value) {
    object.instanceFields[field(name)] = {DexValueKind::Int32, static_cast<uint32_t>(value)};
}
}

core::Status AndroidExecutionContext::dispatchAndroidGraphicsSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kRect || request.argumentWords.empty())
        return core::Status::ok();
    handled = true;
    auto* rect = mutableObject(request.argumentWords[0]);
    if (rect == nullptr) return invalid("android.graphics.Rect receiver is invalid");

    if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
        for (auto name : {"left", "top", "right", "bottom"}) setField(*rect, name, 0);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "<init>" || reference.name == "set") &&
        reference.prototypeDescriptor == "(IIII)V" && request.argumentWords.size() == 5) {
        setField(*rect, "left", static_cast<int32_t>(request.argumentWords[1]));
        setField(*rect, "top", static_cast<int32_t>(request.argumentWords[2]));
        setField(*rect, "right", static_cast<int32_t>(request.argumentWords[3]));
        setField(*rect, "bottom", static_cast<int32_t>(request.argumentWords[4]));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "<init>" || reference.name == "set") &&
        reference.prototypeDescriptor == "(Landroid/graphics/Rect;)V" && request.argumentWords.size() == 2) {
        const auto* other = object(request.argumentWords[1]);
        if (other == nullptr || other->classDescriptor != kRect)
            return invalid("Rect copy source is invalid");
        for (auto name : {"left", "top", "right", "bottom"}) setField(*rect, name, getField(*other, name));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "width" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(getField(*rect, "right") - getField(*rect, "left"))};
        return core::Status::ok();
    }
    if (reference.name == "height" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(getField(*rect, "bottom") - getField(*rect, "top"))};
        return core::Status::ok();
    }
    if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
        const bool empty = getField(*rect, "left") >= getField(*rect, "right") ||
                           getField(*rect, "top") >= getField(*rect, "bottom");
        result = {DexValueKind::Int32, empty ? 1u : 0u};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
