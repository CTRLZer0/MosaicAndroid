#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kLayoutParams = "Landroid/view/ViewGroup$LayoutParams;";
constexpr std::string_view kMarginLayoutParams = "Landroid/view/ViewGroup$MarginLayoutParams;";
std::string field(std::string_view owner, std::string_view name) {
    return std::string(owner) + "->" + std::string(name) + ":I";
}
void set(AndroidObjectInfo& object, std::string_view owner, std::string_view name, int32_t value) {
    object.instanceFields[field(owner, name)] = {DexValueKind::Int32, static_cast<uint32_t>(value)};
}
int32_t get(const AndroidObjectInfo& object, std::string_view owner, std::string_view name) {
    const auto found = object.instanceFields.find(field(owner, name));
    return found == object.instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
}
void copyLayout(AndroidObjectInfo& dst, const AndroidObjectInfo& src) {
    set(dst, kLayoutParams, "width", get(src, kLayoutParams, "width"));
    set(dst, kLayoutParams, "height", get(src, kLayoutParams, "height"));
}
void copyMargins(AndroidObjectInfo& dst, const AndroidObjectInfo& src) {
    copyLayout(dst, src);
    for (auto name : {"leftMargin", "topMargin", "rightMargin", "bottomMargin",
                      "marginStart", "marginEnd"})
        set(dst, kMarginLayoutParams, name, get(src, kMarginLayoutParams, name));
}
}

core::Status AndroidExecutionContext::dispatchAndroidLayoutParamsSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const bool base = reference.classDescriptor == kLayoutParams;
    const bool margins = reference.classDescriptor == kMarginLayoutParams;
    if ((!base && !margins) || request.argumentWords.empty()) return core::Status::ok();
    auto* params = mutableObject(request.argumentWords[0]);
    if (params == nullptr) return invalid("ViewGroup.LayoutParams receiver is invalid");
    handled = true;

    if (reference.name == "<init>" && reference.prototypeDescriptor == "(II)V" &&
        request.argumentWords.size() == 3) {
        set(*params, kLayoutParams, "width", static_cast<int32_t>(request.argumentWords[1]));
        set(*params, kLayoutParams, "height", static_cast<int32_t>(request.argumentWords[2]));
        if (margins) {
            for (auto name : {"leftMargin", "topMargin", "rightMargin", "bottomMargin",
                              "marginStart", "marginEnd"})
                set(*params, kMarginLayoutParams, name, 0);
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "<init>" &&
        (reference.prototypeDescriptor == "(Landroid/view/ViewGroup$LayoutParams;)V" ||
         reference.prototypeDescriptor == "(Landroid/view/ViewGroup$MarginLayoutParams;)V") &&
        request.argumentWords.size() == 2) {
        const auto* source = object(request.argumentWords[1]);
        if (source == nullptr) return invalid("LayoutParams copy source is invalid");
        if (margins && reference.prototypeDescriptor.find("MarginLayoutParams") != std::string::npos)
            copyMargins(*params, *source);
        else
            copyLayout(*params, *source);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "<init>" &&
        reference.prototypeDescriptor == "(Landroid/content/Context;Landroid/util/AttributeSet;)V" &&
        request.argumentWords.size() == 3) {
        if (object(request.argumentWords[1]) == nullptr)
            return invalid("LayoutParams XML constructor requires Context");
        set(*params, kLayoutParams, "width", -2);  // WRAP_CONTENT until attrs resolve.
        set(*params, kLayoutParams, "height", -2);
        if (margins) {
            for (auto name : {"leftMargin", "topMargin", "rightMargin", "bottomMargin",
                              "marginStart", "marginEnd"})
                set(*params, kMarginLayoutParams, name, 0);
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (margins && reference.name == "setMargins" && reference.prototypeDescriptor == "(IIII)V" &&
        request.argumentWords.size() == 5) {
        set(*params, kMarginLayoutParams, "leftMargin", static_cast<int32_t>(request.argumentWords[1]));
        set(*params, kMarginLayoutParams, "topMargin", static_cast<int32_t>(request.argumentWords[2]));
        set(*params, kMarginLayoutParams, "rightMargin", static_cast<int32_t>(request.argumentWords[3]));
        set(*params, kMarginLayoutParams, "bottomMargin", static_cast<int32_t>(request.argumentWords[4]));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (margins && (reference.name == "setMarginStart" || reference.name == "setMarginEnd") &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        set(*params, kMarginLayoutParams,
            reference.name == "setMarginStart" ? "marginStart" : "marginEnd",
            static_cast<int32_t>(request.argumentWords[1]));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (margins && (reference.name == "getMarginStart" || reference.name == "getMarginEnd") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto relative = get(*params, kMarginLayoutParams,
                                  reference.name == "getMarginStart" ? "marginStart" : "marginEnd");
        const auto fallback = get(*params, kMarginLayoutParams,
                                  reference.name == "getMarginStart" ? "leftMargin" : "rightMargin");
        result = {DexValueKind::Int32, static_cast<uint32_t>(relative != 0 ? relative : fallback)};
        return core::Status::ok();
    }
    if (margins && reference.name == "isMarginRelative" && reference.prototypeDescriptor == "()Z") {
        const bool relative = get(*params, kMarginLayoutParams, "marginStart") != 0 ||
                              get(*params, kMarginLayoutParams, "marginEnd") != 0;
        result = {DexValueKind::Int32, relative ? 1u : 0u};
        return core::Status::ok();
    }
    if (margins && reference.name == "resolveLayoutDirection" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const bool rtl = request.argumentWords[1] == 1u;
        const int32_t start = get(*params, kMarginLayoutParams, "marginStart");
        const int32_t end = get(*params, kMarginLayoutParams, "marginEnd");
        if (start != 0) set(*params, kMarginLayoutParams, rtl ? "rightMargin" : "leftMargin", start);
        if (end != 0) set(*params, kMarginLayoutParams, rtl ? "leftMargin" : "rightMargin", end);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
