#include "../../../core/AndroidExecutionInternal.h"

#include <bit>
#include <cmath>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kPaint = "Landroid/graphics/Paint;";
constexpr std::string_view kTextPaint = "Landroid/text/TextPaint;";
constexpr std::string_view kTypeface = "Landroid/graphics/Typeface;";
// android.text.TextPaint is the Paint subclass a TextView owns, so the same semantics apply
// to both the base class and that subclass.
bool isPaintDescriptor(std::string_view descriptor) noexcept {
    return descriptor == kPaint || descriptor == kTextPaint;
}
std::string key(std::string_view name) { return std::string("android.graphics.Paint:") + std::string(name); }
DexResult fieldValue(const AndroidObjectInfo& paint, std::string_view name, DexValueKind kind = DexValueKind::Int32) {
    const auto found = paint.instanceFields.find(key(name));
    return found == paint.instanceFields.end() ? DexResult{kind, 0} : found->second;
}
DexResult fieldValueWithDefault(const AndroidObjectInfo& paint, std::string_view name,
                                uint32_t fallbackBits) {
    const auto found = paint.instanceFields.find(key(name));
    return found == paint.instanceFields.end() ? DexResult{DexValueKind::Int32, fallbackBits}
                                               : found->second;
}
}

core::Status AndroidExecutionContext::dispatchAndroidPaintSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    // android.graphics.Typeface is the font descriptor attached to a Paint or a TextView.
    // Mosaic keeps family and style as data; the presenter picks its own font until a font
    // engine maps families to real font files.
    if (reference.classDescriptor == kTypeface) {
        if (request.kind == DexInvokeKind::Static && reference.name == "create" &&
            (reference.prototypeDescriptor == "(Ljava/lang/String;I)Landroid/graphics/Typeface;" ||
             reference.prototypeDescriptor ==
                 "(Landroid/graphics/Typeface;I)Landroid/graphics/Typeface;") &&
            request.argumentWords.size() == 2) {
            AndroidObjectHandle typeface = 0;
            auto status = allocateObject(std::string(kTypeface), typeface);
            if (!status) return status;
            auto* created = mutableObject(typeface);
            if (created == nullptr) return invalid("Typeface.create lost state");
            created->intValue = static_cast<int32_t>(request.argumentWords[1]);
            if (request.argumentWords[0] != 0) {
                const auto* family = object(request.argumentWords[0]);
                if (family == nullptr) return invalid("Typeface family handle is invalid");
                created->stringValue = family->stringValue;
                created->intValue |= family->intValue;
            }
            result = {DexValueKind::ObjectReference, typeface};
            handled = true;
            return core::Status::ok();
        }
        if (request.kind == DexInvokeKind::Static && reference.name == "defaultFromStyle" &&
            reference.prototypeDescriptor == "(I)Landroid/graphics/Typeface;" &&
            request.argumentWords.size() == 1) {
            AndroidObjectHandle typeface = 0;
            auto status = allocateObject(std::string(kTypeface), typeface);
            if (!status) return status;
            auto* created = mutableObject(typeface);
            if (created == nullptr) return invalid("Typeface.defaultFromStyle lost state");
            created->stringValue = "sans-serif";
            created->intValue = static_cast<int32_t>(request.argumentWords[0]);
            result = {DexValueKind::ObjectReference, typeface};
            handled = true;
            return core::Status::ok();
        }
        if (!request.argumentWords.empty()) {
            const auto* typeface = object(request.argumentWords[0]);
            if (typeface == nullptr || typeface->classDescriptor != kTypeface)
                return invalid("android.graphics.Typeface receiver is invalid");
            if (reference.name == "getStyle" && reference.prototypeDescriptor == "()I") {
                result = {DexValueKind::Int32, static_cast<uint32_t>(typeface->intValue)};
                handled = true;
                return core::Status::ok();
            }
            if ((reference.name == "isBold" || reference.name == "isItalic") &&
                reference.prototypeDescriptor == "()Z") {
                const int32_t style = typeface->intValue;
                result = {DexValueKind::Int32,
                          (reference.name == "isBold" ? (style & 1) != 0 : (style & 2) != 0) ? 1u
                                                                                            : 0u};
                handled = true;
                return core::Status::ok();
            }
            if (reference.name == "equals" &&
                reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
                request.argumentWords.size() == 2) {
                bool equal = false;
                if (request.argumentWords[1] != 0) {
                    const auto* other = object(request.argumentWords[1]);
                    equal = other != nullptr && other->classDescriptor == kTypeface &&
                            other->stringValue == typeface->stringValue &&
                            other->intValue == typeface->intValue;
                }
                result = {DexValueKind::Int32, equal ? 1u : 0u};
                handled = true;
                return core::Status::ok();
            }
            if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
                uint32_t hash = static_cast<uint32_t>(typeface->intValue);
                for (const char ch : typeface->stringValue)
                    hash = hash * 31u + static_cast<uint8_t>(ch);
                result = {DexValueKind::Int32, hash};
                handled = true;
                return core::Status::ok();
            }
        }
        return core::Status::ok();
    }
    if (!isPaintDescriptor(reference.classDescriptor) || request.argumentWords.empty())
        return core::Status::ok();
    auto* paint = mutableObject(request.argumentWords[0]);
    if (paint == nullptr || !isPaintDescriptor(paint->classDescriptor))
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
        if (source == nullptr || !isPaintDescriptor(source->classDescriptor))
            return invalid("Paint(Paint) source is invalid");
        paint->instanceFields = source->instanceFields;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    struct Scalar {
        std::string_view setter;
        std::string_view getter;
        std::string_view name;
        uint32_t fallbackBits;
    };
    static constexpr Scalar scalars[] = {
        {"setColor", "getColor", "color", 0xff000000u},
        {"setAlpha", "getAlpha", "alpha", 255u},
        {"setStrokeWidth", "getStrokeWidth", "strokeWidth", 0u},
        {"setStrokeMiter", "getStrokeMiter", "strokeMiter", 0u},
        // android.graphics.Paint defaults: 16px text, unit horizontal scale, no skew.
        {"setTextSize", "getTextSize", "textSize", 0x41800000u},
        {"setTextScaleX", "getTextScaleX", "textScaleX", 0x3f800000u},
        {"setTextSkewX", "getTextSkewX", "textSkewX", 0u},
    };
    for (const auto& scalar : scalars) {
        if (reference.name == scalar.setter && request.argumentWords.size() == 2) {
            paint->instanceFields[key(scalar.name)] = {DexValueKind::Int32, request.argumentWords[1]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == scalar.getter && request.argumentWords.size() == 1) {
            result = fieldValueWithDefault(*paint, scalar.name, scalar.fallbackBits);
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
        {"setStrokeCap", "getStrokeCap", "strokeCap"}, {"setStrokeJoin", "getStrokeJoin", "strokeJoin"},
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
    if (reference.name == "setFlags" && reference.prototypeDescriptor == "(I)I" &&
        request.argumentWords.size() == 2) {
        // android.graphics.Paint.setFlags returns the flags that were in effect before the call.
        const DexResult previous = fieldValue(*paint, "flags");
        paint->instanceFields[key("flags")] = {DexValueKind::Int32, request.argumentWords[1]};
        result = previous;
        return core::Status::ok();
    }
    if (reference.name == "getFlags" && reference.prototypeDescriptor == "()I" &&
        request.argumentWords.size() == 1) {
        result = fieldValue(*paint, "flags");
        return core::Status::ok();
    }
    // Text measurement. Mosaic has no font engine yet, so measurement uses the same
    // deterministic ratios the layout pass applies; guests that lay text out get numbers
    // consistent with the frames the presenter receives.
    auto textSizePx = [&]() -> uint32_t {
        return fieldValueWithDefault(*paint, "textSize", 0x41800000u).bits;
    };
    auto stringArgument = [&](size_t word, std::u16string& out) -> core::Status {
        out.clear();
        if (request.argumentWords.size() <= word || request.argumentWords[word] == 0)
            return core::Status::ok();
        const auto* source = object(request.argumentWords[word]);
        if (source == nullptr) return invalid("Paint text argument handle is invalid");
        return decodeUtf16(source->stringValue, out) ? core::Status::ok()
                                                    : invalid("Paint text argument is not UTF-8");
    };
    if (reference.name == "measureText" &&
        (reference.prototypeDescriptor == "(Ljava/lang/String;)F" ||
         reference.prototypeDescriptor == "(Ljava/lang/CharSequence;II)F")) {
        std::u16string text;
        auto status = stringArgument(1, text);
        if (!status) return status;
        if (reference.prototypeDescriptor == "(Ljava/lang/CharSequence;II)F") {
            if (request.argumentWords.size() != 4)
                return invalid("Paint.measureText(CharSequence,int,int) requires start and end");
            const uint32_t begin = request.argumentWords[2];
            const uint32_t end = request.argumentWords[3];
            if (begin > end || end > text.size())
                return invalid("Paint.measureText range is out of bounds");
            text = text.substr(begin, end - begin);
        }
        const float width = measureTextAdvance(textSizePx(), text.size());
        result = {DexValueKind::Int32, std::bit_cast<uint32_t>(width)};
        return core::Status::ok();
    }
    if (reference.name == "getTextBounds" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;IILandroid/graphics/Rect;)V" &&
        request.argumentWords.size() == 5) {
        std::u16string text;
        auto status = stringArgument(1, text);
        if (!status) return status;
        const uint32_t begin = request.argumentWords[2];
        const uint32_t end = request.argumentWords[3];
        if (begin > end || end > text.size())
            return invalid("Paint.getTextBounds range is out of bounds");
        auto* rect = mutableObject(request.argumentWords[4]);
        if (rect == nullptr) return invalid("Paint.getTextBounds requires a Rect");
        const uint32_t size = textSizePx();
        const uint32_t left = 0;
        const uint32_t right =
            std::bit_cast<uint32_t>(measureTextAdvance(size, end - begin));
        const uint32_t top = std::bit_cast<uint32_t>(-static_cast<float>(size) * kTextAscentRatio);
        const uint32_t bottom =
            std::bit_cast<uint32_t>(static_cast<float>(size) * kTextDescentRatio);
        rect->instanceFields["android.graphics.Rect:left"] = {DexValueKind::Int32, left};
        rect->instanceFields["android.graphics.Rect:top"] = {DexValueKind::Int32, top};
        rect->instanceFields["android.graphics.Rect:right"] = {DexValueKind::Int32, right};
        rect->instanceFields["android.graphics.Rect:bottom"] = {DexValueKind::Int32, bottom};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "getFontMetrics" &&
        (reference.prototypeDescriptor == "(Landroid/graphics/Paint$FontMetrics;)F" ||
         reference.prototypeDescriptor == "(Landroid/graphics/Paint$FontMetrics;)V")) {
        if (request.argumentWords.size() < 2)
            return invalid("Paint.getFontMetrics requires a FontMetrics receiver");
        auto* metrics = mutableObject(request.argumentWords[1]);
        if (metrics == nullptr) return invalid("Paint.getFontMetrics metrics handle is invalid");
        const float size = static_cast<float>(textSizePx());
        metrics->instanceFields["android.graphics.Paint$FontMetrics:ascent"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(-size * kTextAscentRatio)};
        metrics->instanceFields["android.graphics.Paint$FontMetrics:descent"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(size * kTextDescentRatio)};
        metrics->instanceFields["android.graphics.Paint$FontMetrics:top"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(-size * kTextAscentRatio)};
        metrics->instanceFields["android.graphics.Paint$FontMetrics:bottom"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(size * kTextDescentRatio)};
        metrics->instanceFields["android.graphics.Paint$FontMetrics:leading"] =
            {DexValueKind::Int32, 0u};
        if (reference.prototypeDescriptor == "(Landroid/graphics/Paint$FontMetrics;)F") {
            result = {DexValueKind::Int32,
                      std::bit_cast<uint32_t>(size * (kTextAscentRatio + kTextDescentRatio))};
            return core::Status::ok();
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "getFontMetricsInt" &&
        (reference.prototypeDescriptor == "()Landroid/graphics/Paint$FontMetricsInt;" ||
         reference.prototypeDescriptor == "(Landroid/graphics/Paint$FontMetricsInt;)I")) {
        // The integer metrics mirror the float ones so both entry points agree.
        const float size = static_cast<float>(textSizePx());
        AndroidObjectHandle metrics = 0;
        if (reference.prototypeDescriptor == "()Landroid/graphics/Paint$FontMetricsInt;") {
            const auto status = allocateObject("Landroid/graphics/Paint$FontMetricsInt;", metrics);
            if (!status) return status;
        } else {
            if (request.argumentWords.size() < 2)
                return invalid("Paint.getFontMetricsInt requires a FontMetricsInt receiver");
            metrics = request.argumentWords[1];
            if (object(metrics) == nullptr)
                return invalid("Paint.getFontMetricsInt metrics handle is invalid");
        }
        auto* target = mutableObject(metrics);
        if (target == nullptr) return invalid("Paint.getFontMetricsInt lost metrics state");
        auto setInt = [&](std::string_view name, float value) {
            target->instanceFields[std::string("android.graphics.Paint$FontMetricsInt:") +
                                   std::string(name)] =
                {DexValueKind::Int32,
                 std::bit_cast<uint32_t>(static_cast<int32_t>(std::lround(value)))};
        };
        setInt("ascent", -size * kTextAscentRatio);
        setInt("descent", size * kTextDescentRatio);
        setInt("top", -size * kTextAscentRatio);
        setInt("bottom", size * kTextDescentRatio);
        setInt("leading", 0.0f);
        if (reference.prototypeDescriptor == "()Landroid/graphics/Paint$FontMetricsInt;") {
            result = {DexValueKind::ObjectReference, metrics};
            return core::Status::ok();
        }
        result = {DexValueKind::Int32,
                  std::bit_cast<uint32_t>(static_cast<int32_t>(
                      std::lround(size * (kTextAscentRatio + kTextDescentRatio))))};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
