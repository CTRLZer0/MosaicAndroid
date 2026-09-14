#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kPaint = "Landroid/graphics/Paint;";
std::string key(std::string_view name) { return std::string("android.graphics.Paint:") + std::string(name); }
DexResult fieldValue(const AndroidObjectInfo& paint, std::string_view name, DexValueKind kind = DexValueKind::Int32) {
    const auto found = paint.instanceFields.find(key(name));
    return found == paint.instanceFields.end() ? DexResult{kind, 0} : found->second;
}
}

core::Status AndroidExecutionContext::dispatchAndroidPaintSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kPaint || request.argumentWords.empty())
        return core::Status::ok();
    auto* paint = mutableObject(request.argumentWords[0]);
    if (paint == nullptr || paint->classDescriptor != kPaint)
        return invalid("android.graphics.Paint receiver is invalid");
    handled = true;

    if (reference.name == "<init>" &&
        (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(I)V")) {
        paint->instanceFields.clear();
        const uint32_t flags = request.argumentWords.size() == 2 ? request.argumentWords[1] : 0u;
        paint->instanceFields[key("flags")] = {DexValueKind::Int32, flags};
        paint->instanceFields[key("color")] = {DexValueKind::Int32, 0xff000000u};
        paint->instanceFields[key("alpha")] = {DexValueKind::Int32, 255u};
        paint->instanceFields[key("strokeWidth")] = {DexValueKind::Int32, 0u};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "<init>" && reference.prototypeDescriptor == "(Landroid/graphics/Paint;)V" &&
        request.argumentWords.size() == 2) {
        const auto* source = object(request.argumentWords[1]);
        if (source == nullptr || source->classDescriptor != kPaint)
            return invalid("Paint(Paint) source is invalid");
        paint->instanceFields = source->instanceFields;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    struct Scalar { std::string_view setter; std::string_view getter; std::string_view name; };
    static constexpr Scalar scalars[] = {
        {"setColor", "getColor", "color"}, {"setAlpha", "getAlpha", "alpha"},
        {"setStrokeWidth", "getStrokeWidth", "strokeWidth"},
    };
    for (const auto& scalar : scalars) {
        if (reference.name == scalar.setter && request.argumentWords.size() == 2) {
            paint->instanceFields[key(scalar.name)] = {DexValueKind::Int32, request.argumentWords[1]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == scalar.getter && request.argumentWords.size() == 1) {
            result = fieldValue(*paint, scalar.name);
            return core::Status::ok();
        }
    }
    struct Boolean { std::string_view setter; std::string_view getter; std::string_view name; };
    static constexpr Boolean booleans[] = {
        {"setAntiAlias", "isAntiAlias", "antiAlias"}, {"setDither", "isDither", "dither"},
        {"setFilterBitmap", "isFilterBitmap", "filterBitmap"},
    };
    for (const auto& property : booleans) {
        if (reference.name == property.setter && reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
            paint->instanceFields[key(property.name)] = {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == property.getter && reference.prototypeDescriptor == "()Z") {
            result = fieldValue(*paint, property.name);
            return core::Status::ok();
        }
    }
    struct ObjectProperty { std::string_view setter; std::string_view getter; std::string_view name; };
    static constexpr ObjectProperty objects[] = {
        {"setStyle", "getStyle", "style"}, {"setShader", "getShader", "shader"},
        {"setXfermode", "getXfermode", "xfermode"}, {"setColorFilter", "getColorFilter", "colorFilter"},
    };
    for (const auto& property : objects) {
        if (reference.name == property.setter && request.argumentWords.size() == 2) {
            paint->instanceFields[key(property.name)] = {DexValueKind::ObjectReference, request.argumentWords[1]};
            result = {DexValueKind::ObjectReference, request.argumentWords[1]};
            if (reference.prototypeDescriptor.ends_with(")V")) result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == property.getter && request.argumentWords.size() == 1) {
            result = fieldValue(*paint, property.name, DexValueKind::ObjectReference);
            return core::Status::ok();
        }
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
