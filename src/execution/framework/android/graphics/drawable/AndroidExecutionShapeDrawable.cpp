#include "../../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kShape = "Landroid/graphics/drawable/shapes/Shape;";
constexpr std::string_view kRectShape = "Landroid/graphics/drawable/shapes/RectShape;";
constexpr std::string_view kOvalShape = "Landroid/graphics/drawable/shapes/OvalShape;";
constexpr std::string_view kRoundRectShape = "Landroid/graphics/drawable/shapes/RoundRectShape;";
constexpr std::string_view kPathShape = "Landroid/graphics/drawable/shapes/PathShape;";
constexpr std::string_view kShapeDrawable = "Landroid/graphics/drawable/ShapeDrawable;";
constexpr std::string_view kPaint = "Landroid/graphics/Paint;";
constexpr std::string_view kPath = "Landroid/graphics/Path;";
constexpr std::string_view kRect = "Landroid/graphics/Rect;";
constexpr std::string_view kRectF = "Landroid/graphics/RectF;";

std::string shapeKey(std::string_view name) {
    return std::string("android.graphics.drawable.shapes.Shape:") + std::string(name);
}
std::string drawableKey(std::string_view name) {
    return std::string("android.graphics.drawable.ShapeDrawable:") + std::string(name);
}
std::string paintKey(std::string_view name) {
    return std::string("android.graphics.Paint:") + std::string(name);
}
std::string drawableCoreKey(std::string_view name) {
    return std::string("android.graphics.drawable.Drawable:") + std::string(name);
}
std::string rectKey(std::string_view name) {
    return std::string(kRect) + "->" + std::string(name) + ":I";
}

float wordFloat(uint32_t word) { return std::bit_cast<float>(word); }
uint32_t floatWord(float value) { return std::bit_cast<uint32_t>(value); }

DexResult valueOr(const AndroidObjectInfo& object, std::string_view key,
                  DexResult fallback = {DexValueKind::Int32, 0u}) {
    const auto found = object.instanceFields.find(std::string(key));
    return found == object.instanceFields.end() ? fallback : found->second;
}

int32_t rectField(const AndroidObjectInfo& rect, std::string_view name) {
    const auto found = rect.instanceFields.find(rectKey(name));
    return found == rect.instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
}
void setRectField(AndroidObjectInfo& rect, std::string_view name, int32_t value) {
    rect.instanceFields[rectKey(name)] = {DexValueKind::Int32, static_cast<uint32_t>(value)};
}

bool isShapeDescriptor(std::string_view descriptor) {
    return descriptor == kShape || descriptor == kRectShape || descriptor == kOvalShape ||
           descriptor == kRoundRectShape || descriptor == kPathShape;
}

void initializeShape(AndroidObjectInfo& shape) {
    shape.instanceFields[shapeKey("width")] = {DexValueKind::Int32, floatWord(0.0f)};
    shape.instanceFields[shapeKey("height")] = {DexValueKind::Int32, floatWord(0.0f)};
}

void resizeShape(AndroidObjectInfo& shape, float width, float height) {
    width = std::max(width, 0.0f);
    height = std::max(height, 0.0f);
    shape.instanceFields[shapeKey("width")] = {DexValueKind::Int32, floatWord(width)};
    shape.instanceFields[shapeKey("height")] = {DexValueKind::Int32, floatWord(height)};
    shape.instanceFields[shapeKey("left")] = {DexValueKind::Int32, floatWord(0.0f)};
    shape.instanceFields[shapeKey("top")] = {DexValueKind::Int32, floatWord(0.0f)};
    shape.instanceFields[shapeKey("right")] = {DexValueKind::Int32, floatWord(width)};
    shape.instanceFields[shapeKey("bottom")] = {DexValueKind::Int32, floatWord(height)};
    if (shape.classDescriptor == kPathShape) {
        const float standardWidth = wordFloat(static_cast<uint32_t>(
            valueOr(shape, shapeKey("standardWidth")).bits));
        const float standardHeight = wordFloat(static_cast<uint32_t>(
            valueOr(shape, shapeKey("standardHeight")).bits));
        const float scaleX = standardWidth == 0.0f ? 0.0f : width / standardWidth;
        const float scaleY = standardHeight == 0.0f ? 0.0f : height / standardHeight;
        shape.instanceFields[shapeKey("scaleX")] = {DexValueKind::Int32, floatWord(scaleX)};
        shape.instanceFields[shapeKey("scaleY")] = {DexValueKind::Int32, floatWord(scaleY)};
    }
}

void initializePaint(AndroidObjectInfo& paint) {
    paint.instanceFields.clear();
    paint.instanceFields[paintKey("flags")] = {DexValueKind::Int32, 0x1u};
    paint.instanceFields[paintKey("color")] = {DexValueKind::Int32, 0xff000000u};
    paint.instanceFields[paintKey("alpha")] = {DexValueKind::Int32, 255u};
    paint.instanceFields[paintKey("strokeWidth")] = {DexValueKind::Int32, 0u};
    paint.instanceFields[paintKey("antiAlias")] = {DexValueKind::Int32, 1u};
}
}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidShapeDrawableSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;

    const bool shapeReference = isShapeDescriptor(reference.classDescriptor);
    if (shapeReference) {
        if (request.argumentWords.empty()) return core::Status::ok();
        auto* shape = mutableObject(request.argumentWords[0]);
        if (shape == nullptr || !isShapeDescriptor(shape->classDescriptor))
            return invalid("android.graphics.drawable.shapes.Shape receiver is invalid");
        handled = true;

        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
            initializeShape(*shape);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == kRoundRectShape && reference.name == "<init>" &&
            reference.prototypeDescriptor == "([FLandroid/graphics/RectF;[F)V" &&
            request.argumentWords.size() == 4) {
            const auto validateRadii = [&](AndroidObjectHandle handle) -> bool {
                if (handle == 0) return true;
                const auto* radii = object(handle);
                return radii != nullptr && radii->arrayDescriptor == "[F" &&
                       radii->arrayElements.size() >= 8;
            };
            if (!validateRadii(request.argumentWords[1]) || !validateRadii(request.argumentWords[3]))
                return invalid("RoundRectShape radii must be null or float[8+]");
            if (request.argumentWords[2] != 0) {
                const auto* inset = object(request.argumentWords[2]);
                if (inset == nullptr || inset->classDescriptor != kRectF)
                    return invalid("RoundRectShape inset must be RectF or null");
            }
            initializeShape(*shape);
            shape->instanceFields[shapeKey("outerRadii")] =
                {DexValueKind::ObjectReference, request.argumentWords[1]};
            shape->instanceFields[shapeKey("inset")] =
                {DexValueKind::ObjectReference, request.argumentWords[2]};
            shape->instanceFields[shapeKey("innerRadii")] =
                {DexValueKind::ObjectReference, request.argumentWords[3]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == kPathShape && reference.name == "<init>" &&
            reference.prototypeDescriptor == "(Landroid/graphics/Path;FF)V" &&
            request.argumentWords.size() == 4) {
            const auto* path = object(request.argumentWords[1]);
            if (path == nullptr || path->classDescriptor != kPath)
                return invalid("PathShape requires android.graphics.Path");
            initializeShape(*shape);
            shape->relatedHandle = request.argumentWords[1];
            shape->instanceFields[shapeKey("standardWidth")] =
                {DexValueKind::Int32, request.argumentWords[2]};
            shape->instanceFields[shapeKey("standardHeight")] =
                {DexValueKind::Int32, request.argumentWords[3]};
            shape->instanceFields[shapeKey("scaleX")] = {DexValueKind::Int32, floatWord(0.0f)};
            shape->instanceFields[shapeKey("scaleY")] = {DexValueKind::Int32, floatWord(0.0f)};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "resize" && reference.prototypeDescriptor == "(FF)V" &&
            request.argumentWords.size() == 3) {
            resizeShape(*shape, wordFloat(request.argumentWords[1]), wordFloat(request.argumentWords[2]));
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "getWidth" && reference.prototypeDescriptor == "()F") {
            result = valueOr(*shape, shapeKey("width"));
            return core::Status::ok();
        }
        if (reference.name == "getHeight" && reference.prototypeDescriptor == "()F") {
            result = valueOr(*shape, shapeKey("height"));
            return core::Status::ok();
        }
        if (reference.name == "hasAlpha" && reference.prototypeDescriptor == "()Z") {
            result = {DexValueKind::Int32, 1u};
            return core::Status::ok();
        }
        if (reference.name == "onResize" && reference.prototypeDescriptor == "(FF)V" &&
            request.argumentWords.size() == 3) {
            resizeShape(*shape, wordFloat(request.argumentWords[1]), wordFloat(request.argumentWords[2]));
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "draw" &&
            reference.prototypeDescriptor == "(Landroid/graphics/Canvas;Landroid/graphics/Paint;)V" &&
            request.argumentWords.size() == 3) {
            if (request.argumentWords[1] == 0 || request.argumentWords[2] == 0 ||
                object(request.argumentWords[1]) == nullptr || object(request.argumentWords[2]) == nullptr)
                return invalid("Shape.draw requires Canvas and Paint");
            auto* canvas = mutableObject(request.argumentWords[1]);
            canvas->instanceFields["android.graphics.Canvas:lastShape"] =
                {DexValueKind::ObjectReference, request.argumentWords[0]};
            canvas->instanceFields["android.graphics.Canvas:lastPaint"] =
                {DexValueKind::ObjectReference, request.argumentWords[2]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "getOutline" &&
            reference.prototypeDescriptor == "(Landroid/graphics/Outline;)V" &&
            request.argumentWords.size() == 2) {
            if (request.argumentWords[1] == 0 || object(request.argumentWords[1]) == nullptr)
                return invalid("Shape.getOutline requires Outline");
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "clone" &&
            (reference.prototypeDescriptor == "()Landroid/graphics/drawable/shapes/Shape;" ||
             reference.prototypeDescriptor.ends_with("Shape;"))) {
            AndroidObjectHandle cloneHandle = 0;
            auto status = allocateObject(shape->classDescriptor, cloneHandle);
            if (!status) return status;
            auto* clone = mutableObject(cloneHandle);
            if (clone == nullptr) return invalid("Shape.clone allocation lost state");
            const auto handle = clone->handle;
            const auto descriptor = clone->classDescriptor;
            *clone = *shape;
            clone->handle = handle;
            clone->classDescriptor = descriptor;
            result = {DexValueKind::ObjectReference, cloneHandle};
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if (reference.classDescriptor != kShapeDrawable || request.argumentWords.empty())
        return core::Status::ok();
    auto* drawable = mutableObject(request.argumentWords[0]);
    if (drawable == nullptr || drawable->classDescriptor != kShapeDrawable)
        return invalid("ShapeDrawable receiver is invalid");
    handled = true;

    auto ensurePaint = [&]() -> core::Status {
        auto found = drawable->instanceFields.find(drawableKey("paint"));
        if (found != drawable->instanceFields.end() && found->second.bits != 0)
            return core::Status::ok();
        AndroidObjectHandle paintHandle = 0;
        auto status = allocateObject(kPaint, paintHandle);
        if (!status) return status;
        auto* paint = mutableObject(paintHandle);
        if (paint == nullptr) return invalid("ShapeDrawable Paint allocation lost state");
        initializePaint(*paint);
        drawable = mutableObject(request.argumentWords[0]);
        if (drawable == nullptr) return invalid("ShapeDrawable became invalid while creating Paint");
        drawable->instanceFields[drawableKey("paint")] =
            {DexValueKind::ObjectReference, paintHandle};
        return core::Status::ok();
    };
    auto resizeContainedShape = [&]() -> core::Status {
        const auto shapeValue = valueOr(*drawable, drawableKey("shape"),
                                        {DexValueKind::ObjectReference, 0u});
        const auto shapeHandle = static_cast<AndroidObjectHandle>(shapeValue.bits);
        if (shapeHandle == 0) return core::Status::ok();
        auto* contained = mutableObject(shapeHandle);
        if (contained == nullptr || !isShapeDescriptor(contained->classDescriptor))
            return invalid("ShapeDrawable contains invalid Shape");
        const int32_t left = static_cast<int32_t>(valueOr(*drawable, drawableCoreKey("left")).bits);
        const int32_t top = static_cast<int32_t>(valueOr(*drawable, drawableCoreKey("top")).bits);
        const int32_t right = static_cast<int32_t>(valueOr(*drawable, drawableCoreKey("right")).bits);
        const int32_t bottom = static_cast<int32_t>(valueOr(*drawable, drawableCoreKey("bottom")).bits);
        resizeShape(*contained, static_cast<float>(std::max(0, right - left)),
                    static_cast<float>(std::max(0, bottom - top)));
        return core::Status::ok();
    };

    if (reference.name == "<init>" &&
        (reference.prototypeDescriptor == "()V" ||
         reference.prototypeDescriptor == "(Landroid/graphics/drawable/shapes/Shape;)V")) {
        if (reference.prototypeDescriptor != "()V") {
            const auto shapeHandle = request.argumentWords.size() == 2 ? request.argumentWords[1] : 0u;
            if (shapeHandle != 0) {
                const auto* shape = object(shapeHandle);
                if (shape == nullptr || !isShapeDescriptor(shape->classDescriptor))
                    return invalid("ShapeDrawable constructor requires Shape or null");
            }
            drawable->instanceFields[drawableKey("shape")] =
                {DexValueKind::ObjectReference, shapeHandle};
        } else {
            drawable->instanceFields[drawableKey("shape")] = {DexValueKind::ObjectReference, 0u};
        }
        drawable->instanceFields[drawableKey("alpha")] = {DexValueKind::Int32, 255u};
        drawable->instanceFields[drawableKey("intrinsicWidth")] =
            {DexValueKind::Int32, static_cast<uint32_t>(-1)};
        drawable->instanceFields[drawableKey("intrinsicHeight")] =
            {DexValueKind::Int32, static_cast<uint32_t>(-1)};
        auto status = ensurePaint();
        if (!status) return status;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    auto paintStatus = ensurePaint();
    if (!paintStatus) return paintStatus;

    if (reference.name == "getShape" &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/shapes/Shape;") {
        result = valueOr(*drawable, drawableKey("shape"), {DexValueKind::ObjectReference, 0u});
        return core::Status::ok();
    }
    if (reference.name == "setShape" &&
        reference.prototypeDescriptor == "(Landroid/graphics/drawable/shapes/Shape;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0) {
            const auto* shape = object(request.argumentWords[1]);
            if (shape == nullptr || !isShapeDescriptor(shape->classDescriptor))
                return invalid("ShapeDrawable.setShape requires Shape or null");
        }
        drawable->instanceFields[drawableKey("shape")] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        auto status = resizeContainedShape();
        if (!status) return status;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "getPaint" && reference.prototypeDescriptor == "()Landroid/graphics/Paint;") {
        result = valueOr(*drawable, drawableKey("paint"), {DexValueKind::ObjectReference, 0u});
        return core::Status::ok();
    }
    if (reference.name == "setShaderFactory" &&
        reference.prototypeDescriptor == "(Landroid/graphics/drawable/ShapeDrawable$ShaderFactory;)V" &&
        request.argumentWords.size() == 2) {
        drawable->instanceFields[drawableKey("shaderFactory")] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "getShaderFactory" &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/ShapeDrawable$ShaderFactory;") {
        result = valueOr(*drawable, drawableKey("shaderFactory"),
                         {DexValueKind::ObjectReference, 0u});
        return core::Status::ok();
    }
    if ((reference.name == "setIntrinsicWidth" || reference.name == "setIntrinsicHeight") &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        drawable->instanceFields[drawableKey(reference.name == "setIntrinsicWidth" ?
                                              "intrinsicWidth" : "intrinsicHeight")] =
            {DexValueKind::Int32, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "getIntrinsicWidth" || reference.name == "getIntrinsicHeight") &&
        reference.prototypeDescriptor == "()I") {
        result = valueOr(*drawable, drawableKey(reference.name == "getIntrinsicWidth" ?
                                                 "intrinsicWidth" : "intrinsicHeight"),
                         {DexValueKind::Int32, static_cast<uint32_t>(-1)});
        return core::Status::ok();
    }
    if (reference.name == "setAlpha" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        drawable->instanceFields[drawableKey("alpha")] =
            {DexValueKind::Int32, std::min(request.argumentWords[1], 255u)};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "getAlpha" && reference.prototypeDescriptor == "()I") {
        result = valueOr(*drawable, drawableKey("alpha"), {DexValueKind::Int32, 255u});
        return core::Status::ok();
    }
    if (reference.name == "setDither" && reference.prototypeDescriptor == "(Z)V" &&
        request.argumentWords.size() == 2) {
        const auto paintHandle = static_cast<AndroidObjectHandle>(
            valueOr(*drawable, drawableKey("paint"), {DexValueKind::ObjectReference, 0u}).bits);
        auto* paint = mutableObject(paintHandle);
        if (paint == nullptr) return invalid("ShapeDrawable lost Paint");
        paint->instanceFields[paintKey("dither")] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "setColorFilter" &&
        reference.prototypeDescriptor == "(Landroid/graphics/ColorFilter;)V" &&
        request.argumentWords.size() == 2) {
        const auto paintHandle = static_cast<AndroidObjectHandle>(
            valueOr(*drawable, drawableKey("paint"), {DexValueKind::ObjectReference, 0u}).bits);
        auto* paint = mutableObject(paintHandle);
        if (paint == nullptr) return invalid("ShapeDrawable lost Paint");
        paint->instanceFields[paintKey("colorFilter")] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "setPadding" && reference.prototypeDescriptor == "(IIII)V" &&
        request.argumentWords.size() == 5) {
        static constexpr std::string_view edges[] = {"paddingLeft", "paddingTop", "paddingRight", "paddingBottom"};
        for (size_t index = 0; index < 4; ++index)
            drawable->instanceFields[drawableKey(edges[index])] =
                {DexValueKind::Int32, request.argumentWords[index + 1]};
        drawable->instanceFields[drawableKey("hasPadding")] =
            {DexValueKind::Int32, (request.argumentWords[1] | request.argumentWords[2] |
                                   request.argumentWords[3] | request.argumentWords[4]) != 0 ? 1u : 0u};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "setPadding" &&
        reference.prototypeDescriptor == "(Landroid/graphics/Rect;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] == 0) {
            drawable->instanceFields[drawableKey("hasPadding")] = {DexValueKind::Int32, 0u};
        } else {
            const auto* rect = object(request.argumentWords[1]);
            if (rect == nullptr || rect->classDescriptor != kRect)
                return invalid("ShapeDrawable.setPadding requires Rect or null");
            for (auto edge : {"left", "top", "right", "bottom"})
                drawable->instanceFields[drawableKey(std::string("padding") +
                    static_cast<char>(std::toupper(static_cast<unsigned char>(edge[0]))) + std::string(edge).substr(1))] =
                    {DexValueKind::Int32, static_cast<uint32_t>(rectField(*rect, edge))};
            drawable->instanceFields[drawableKey("hasPadding")] = {DexValueKind::Int32, 1u};
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "getPadding" && reference.prototypeDescriptor == "(Landroid/graphics/Rect;)Z" &&
        request.argumentWords.size() == 2) {
        auto* rect = mutableObject(request.argumentWords[1]);
        if (rect == nullptr || rect->classDescriptor != kRect)
            return invalid("ShapeDrawable.getPadding requires Rect");
        const bool hasPadding = valueOr(*drawable, drawableKey("hasPadding")).bits != 0;
        const char* edges[] = {"Left", "Top", "Right", "Bottom"};
        const char* names[] = {"left", "top", "right", "bottom"};
        for (size_t index = 0; index < 4; ++index) {
            const auto value = hasPadding ? valueOr(*drawable, drawableKey(std::string("padding") + edges[index])).bits : 0u;
            setRectField(*rect, names[index], static_cast<int32_t>(value));
        }
        result = {DexValueKind::Int32, hasPadding ? 1u : 0u};
        return core::Status::ok();
    }
    if ((reference.name == "onBoundsChange" && reference.prototypeDescriptor == "(Landroid/graphics/Rect;)V") ||
        (reference.name == "updateShape" && reference.prototypeDescriptor == "()V")) {
        auto status = resizeContainedShape();
        if (!status) return status;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "draw" && reference.prototypeDescriptor == "(Landroid/graphics/Canvas;)V" &&
        request.argumentWords.size() == 2) {
        auto status = resizeContainedShape();
        if (!status) return status;
        auto* canvas = mutableObject(request.argumentWords[1]);
        if (canvas == nullptr) return invalid("ShapeDrawable.draw requires Canvas");
        canvas->instanceFields["android.graphics.Canvas:lastDrawable"] =
            {DexValueKind::ObjectReference, request.argumentWords[0]};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "getOpacity" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(-3)};
        return core::Status::ok();
    }
    if (reference.name == "mutate" &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/Drawable;") {
        drawable->instanceFields[drawableKey("mutated")] = {DexValueKind::Int32, 1u};
        result = {DexValueKind::ObjectReference, request.argumentWords[0]};
        return core::Status::ok();
    }
    if (reference.name == "clearMutated" && reference.prototypeDescriptor == "()V") {
        drawable->instanceFields[drawableKey("mutated")] = {DexValueKind::Int32, 0u};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
