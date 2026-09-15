#include "../../../core/AndroidExecutionInternal.h"

#include <array>
#include <string_view>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kPrefix = "Landroid/text/style/";
constexpr std::array<std::string_view, 8> kMarkerSpans = {
    "Landroid/text/style/CharacterStyle;",
    "Landroid/text/style/ClickableSpan;",
    "Landroid/text/style/MetricAffectingSpan;",
    "Landroid/text/style/ReplacementSpan;",
    "Landroid/text/style/StrikethroughSpan;",
    "Landroid/text/style/UnderlineSpan;",
    "Landroid/text/style/SubscriptSpan;",
    "Landroid/text/style/SuperscriptSpan;",
};

bool isMarkerSpan(std::string_view descriptor) noexcept {
    for (const auto value : kMarkerSpans)
        if (descriptor == value) return true;
    return false;
}
}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidTextStyleSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (!reference.classDescriptor.starts_with(kPrefix)) return core::Status::ok();

    if (reference.name == "<init>" && !request.argumentWords.empty()) {
        auto* span = mutableObject(request.argumentWords[0]);
        if (span == nullptr) return invalid("android.text.style constructor receiver is invalid");
        bool compatible = false;
        auto status = isDescriptorAssignableFrom(reference.classDescriptor,
                                                 span->classDescriptor, compatible);
        if (!status) return status;
        if (!compatible)
            return invalid("android.text.style constructor receiver has incompatible type");
        handled = true;

        if (reference.prototypeDescriptor == "()V" && isMarkerSpan(reference.classDescriptor)) {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.classDescriptor == "Landroid/text/style/ForegroundColorSpan;" ||
             reference.classDescriptor == "Landroid/text/style/BackgroundColorSpan;" ||
             reference.classDescriptor == "Landroid/text/style/StyleSpan;") &&
            reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
            span->intValue = static_cast<int32_t>(request.argumentWords[1]);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/text/style/RelativeSizeSpan;" &&
            reference.prototypeDescriptor == "(F)V" && request.argumentWords.size() == 2) {
            span->instanceFields["android.text.style.RelativeSizeSpan:proportion"] =
                {DexValueKind::Int32, request.argumentWords[1]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.classDescriptor == "Landroid/text/style/TypefaceSpan;" ||
             reference.classDescriptor == "Landroid/text/style/URLSpan;") &&
            reference.prototypeDescriptor == "(Ljava/lang/String;)V" &&
            request.argumentWords.size() == 2) {
            if (request.argumentWords[1] != 0) {
                const auto* text = object(request.argumentWords[1]);
                if (text == nullptr || text->kind != AndroidObjectKind::String)
                    return invalid("android.text.style String constructor argument is invalid");
                span->stringValue = text->stringValue;
            } else {
                span->stringValue.clear();
            }
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/text/style/ImageSpan;" &&
            reference.prototypeDescriptor == "(Landroid/graphics/drawable/Drawable;)V" &&
            request.argumentWords.size() == 2) {
            if (request.argumentWords[1] == 0)
                return raiseJavaException("Ljava/lang/NullPointerException;",
                                          "ImageSpan requires a Drawable");
            const auto* drawable = object(request.argumentWords[1]);
            if (drawable == nullptr) return invalid("ImageSpan Drawable handle is invalid");
            bool isDrawable = false;
            status = isDescriptorAssignableFrom("Landroid/graphics/drawable/Drawable;",
                                                drawable->classDescriptor, isDrawable);
            if (!status) return status;
            if (!isDrawable) return invalid("ImageSpan argument is not a Drawable");
            span->relatedHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/text/style/TextAppearanceSpan;" &&
            reference.prototypeDescriptor ==
                "(Ljava/lang/String;IILandroid/content/res/ColorStateList;Landroid/content/res/ColorStateList;)V" &&
            request.argumentWords.size() == 6) {
            if (request.argumentWords[1] != 0) {
                const auto* family = object(request.argumentWords[1]);
                if (family == nullptr || family->kind != AndroidObjectKind::String)
                    return invalid("TextAppearanceSpan family is invalid");
                span->stringValue = family->stringValue;
            } else {
                span->stringValue.clear();
            }
            span->intValue = static_cast<int32_t>(request.argumentWords[2]);
            span->instanceFields["android.text.style.TextAppearanceSpan:textSize"] =
                {DexValueKind::Int32, request.argumentWords[3]};
            span->instanceFields["android.text.style.TextAppearanceSpan:textColor"] =
                {DexValueKind::ObjectReference, request.argumentWords[4]};
            span->instanceFields["android.text.style.TextAppearanceSpan:linkTextColor"] =
                {DexValueKind::ObjectReference, request.argumentWords[5]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if (request.argumentWords.empty()) return core::Status::ok();
    const auto* span = object(request.argumentWords[0]);
    if (span == nullptr) return invalid("android.text.style receiver is invalid");

    if (reference.name == "getForegroundColor" && reference.prototypeDescriptor == "()I" &&
        reference.classDescriptor == "Landroid/text/style/ForegroundColorSpan;") {
        handled = true; result = {DexValueKind::Int32, static_cast<uint32_t>(span->intValue)};
        return core::Status::ok();
    }
    if (reference.name == "getBackgroundColor" && reference.prototypeDescriptor == "()I" &&
        reference.classDescriptor == "Landroid/text/style/BackgroundColorSpan;") {
        handled = true; result = {DexValueKind::Int32, static_cast<uint32_t>(span->intValue)};
        return core::Status::ok();
    }
    if (reference.name == "getStyle" && reference.prototypeDescriptor == "()I" &&
        (reference.classDescriptor == "Landroid/text/style/StyleSpan;" ||
         reference.classDescriptor == "Landroid/text/style/TextAppearanceSpan;")) {
        handled = true; result = {DexValueKind::Int32, static_cast<uint32_t>(span->intValue)};
        return core::Status::ok();
    }
    if (reference.name == "getSizeChange" && reference.prototypeDescriptor == "()F" &&
        reference.classDescriptor == "Landroid/text/style/RelativeSizeSpan;") {
        handled = true;
        const auto found = span->instanceFields.find("android.text.style.RelativeSizeSpan:proportion");
        result = {DexValueKind::Int32, found == span->instanceFields.end() ? 0u
                                                                          : static_cast<uint32_t>(found->second.bits)};
        return core::Status::ok();
    }
    if ((reference.name == "getFamily" || reference.name == "getURL") &&
        reference.prototypeDescriptor == "()Ljava/lang/String;" &&
        ((reference.name == "getFamily" &&
          (reference.classDescriptor == "Landroid/text/style/TypefaceSpan;" ||
           reference.classDescriptor == "Landroid/text/style/TextAppearanceSpan;")) ||
         (reference.name == "getURL" && reference.classDescriptor == "Landroid/text/style/URLSpan;"))) {
        handled = true;
        if (span->stringValue.empty()) { result = {DexValueKind::ObjectReference, 0}; return core::Status::ok(); }
        AndroidObjectHandle text = 0;
        auto status = internString(span->stringValue, text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Landroid/text/style/TextAppearanceSpan;") {
        const bool textSize = reference.name == "getTextSize" && reference.prototypeDescriptor == "()I";
        const bool textColor = reference.name == "getTextColor" &&
            reference.prototypeDescriptor == "()Landroid/content/res/ColorStateList;";
        const bool linkColor = reference.name == "getLinkTextColor" &&
            reference.prototypeDescriptor == "()Landroid/content/res/ColorStateList;";
        if (textSize || textColor || linkColor) {
            handled = true;
            const char* key = textSize ? "android.text.style.TextAppearanceSpan:textSize"
                : textColor ? "android.text.style.TextAppearanceSpan:textColor"
                            : "android.text.style.TextAppearanceSpan:linkTextColor";
            const auto found = span->instanceFields.find(key);
            result = found == span->instanceFields.end()
                ? DexResult{textSize ? DexValueKind::Int32 : DexValueKind::ObjectReference, 0}
                : found->second;
            return core::Status::ok();
        }
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
