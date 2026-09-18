#include "../../../core/AndroidExecutionInternal.h"

#include <cstdio>
#include <cstdlib>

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

core::Status AndroidExecutionContext::ensureLayoutParamsForParent(
    AndroidObjectHandle parentHandle, AndroidObjectHandle childHandle,
    AndroidObjectHandle& paramsOut) {
    paramsOut = 0;
    const auto* parent = object(parentHandle);
    auto* child = mutableObject(childHandle);
    if (parent == nullptr || !isViewKind(parent->kind))
        return invalid("LayoutParams parent is not a ViewGroup-compatible View");
    if (child == nullptr || !isViewKind(child->kind))
        return invalid("LayoutParams child is not a View");

    bool appBarParent = false;
    bool recyclerParent = false;
    bool frameParent = false;
    bool linearParent = false;
    auto status = isDescriptorAssignableFrom("Lcom/google/android/material/appbar/AppBarLayout;",
                                             parent->classDescriptor, appBarParent);
    if (!status) return status;
    status = isDescriptorAssignableFrom("Landroidx/recyclerview/widget/RecyclerView;",
                                        parent->classDescriptor, recyclerParent);
    if (!status) return status;
    status = isDescriptorAssignableFrom("Landroid/widget/FrameLayout;",
                                        parent->classDescriptor, frameParent);
    if (!status) return status;
    status = isDescriptorAssignableFrom("Landroid/widget/LinearLayout;",
                                        parent->classDescriptor, linearParent);
    if (!status) return status;
    const std::string_view expected = appBarParent
        ? "Lcom/google/android/material/appbar/AppBarLayout$LayoutParams;"
        : (recyclerParent ? "Landroidx/recyclerview/widget/RecyclerView$LayoutParams;"
        : (frameParent ? "Landroid/widget/FrameLayout$LayoutParams;"
        : (linearParent ? "Landroid/widget/LinearLayout$LayoutParams;"
                        : "Landroid/view/ViewGroup$MarginLayoutParams;")));


    auto ensureRecyclerLayoutState = [&](AndroidObjectHandle paramsHandle) -> core::Status {
        if (!recyclerParent) return core::Status::ok();
        auto* params = mutableObject(paramsHandle);
        if (params == nullptr) return invalid("RecyclerView.LayoutParams state is invalid");
        constexpr std::string_view kDecorInsets =
            "Landroidx/recyclerview/widget/RecyclerView$LayoutParams;->mDecorInsets:Landroid/graphics/Rect;";
        const auto existingInsets = params->instanceFields.find(std::string(kDecorInsets));
        if (existingInsets == params->instanceFields.end() || existingInsets->second.bits == 0) {
            AndroidObjectHandle rectHandle = 0;
            auto rectStatus = allocateObject("Landroid/graphics/Rect;", rectHandle);
            if (!rectStatus) return rectStatus;
            auto* rect = mutableObject(rectHandle);
            if (rect == nullptr) return invalid("RecyclerView decor inset Rect allocation lost state");
            for (const std::string_view edge : {"left", "top", "right", "bottom"}) {
                rect->instanceFields[std::string("Landroid/graphics/Rect;->") + std::string(edge) + ":I"] =
                    {DexValueKind::Int32, 0u};
            }
            params = mutableObject(paramsHandle);
            if (params == nullptr) return invalid("RecyclerView.LayoutParams vanished while creating decor insets");
            params->instanceFields[std::string(kDecorInsets)] =
                {DexValueKind::ObjectReference, rectHandle};
        }
        params = mutableObject(paramsHandle);
        params->instanceFields["Landroidx/recyclerview/widget/RecyclerView$LayoutParams;->mInsetsDirty:Z"] =
            {DexValueKind::Int32, 1u};
        params->instanceFields["Landroidx/recyclerview/widget/RecyclerView$LayoutParams;->mPendingInvalidate:Z"] =
            {DexValueKind::Int32, 0u};
        return core::Status::ok();
    };

    AndroidObjectHandle existingHandle = 0;
    if (const auto found = child->instanceFields.find("android.view.View:layoutParams");
        found != child->instanceFields.end() &&
        found->second.kind == DexValueKind::ObjectReference)
        existingHandle = static_cast<AndroidObjectHandle>(found->second.bits);
    const auto* existing = object(existingHandle);
    std::unordered_map<std::string, DexResult> existingFields;
    std::string existingDescriptor;
    if (existing != nullptr) {
        existingFields = existing->instanceFields;
        existingDescriptor = existing->classDescriptor;
    }
    if (const char* trace = std::getenv("MOSAIC_ANDROID_LAYOUT_TRACE");
        trace != nullptr && trace[0] != '\0' && trace[0] != '0') {
        std::fprintf(stderr,
                     "[android-layout] parent=%u:%s child=%u:%s existing=%u:%s expected=%.*s\n",
                     parentHandle, parent->classDescriptor.c_str(), childHandle,
                     child->classDescriptor.c_str(), existingHandle,
                     existing != nullptr ? existing->classDescriptor.c_str() : "null",
                     static_cast<int>(expected.size()), expected.data());
    }
    if (existing != nullptr) {
        bool compatible = false;
        status = isDescriptorAssignableFrom(expected, existingDescriptor, compatible);
        if (!status) return status;
        if (compatible) {
            paramsOut = existingHandle;
            status = ensureRecyclerLayoutState(paramsOut);
            if (!status) return status;
            child = mutableObject(childHandle);
            if (child == nullptr) return invalid("LayoutParams child vanished while preserving compatible params");
            child->instanceFields["android.view.View:parent"] =
                {DexValueKind::ObjectReference, parentHandle};
            return core::Status::ok();
        }
    }

    status = allocateObject(expected, paramsOut);
    if (!status) return status;
    auto* params = mutableObject(paramsOut);
    if (params == nullptr) return invalid("LayoutParams normalization lost allocation");
    auto readInt = [&](std::string_view keyName, int32_t fallback) -> int32_t {
        if (existingFields.empty()) return fallback;
        const auto found = existingFields.find(std::string(keyName));
        return found == existingFields.end()
            ? fallback : static_cast<int32_t>(found->second.bits);
    };
    set(*params, kLayoutParams, "width",
        readInt("Landroid/view/ViewGroup$LayoutParams;->width:I", -2));
    set(*params, kLayoutParams, "height",
        readInt("Landroid/view/ViewGroup$LayoutParams;->height:I", -2));
    for (auto name : {"leftMargin", "topMargin", "rightMargin", "bottomMargin",
                      "marginStart", "marginEnd"}) {
        const std::string source = std::string(kMarginLayoutParams) + "->" + name + ":I";
        set(*params, kMarginLayoutParams, name, readInt(source, 0));
    }
    if (frameParent)
        params->instanceFields["Landroid/widget/FrameLayout$LayoutParams;->gravity:I"] =
            {DexValueKind::Int32, static_cast<uint32_t>(-1)};
    if (linearParent) {
        params->instanceFields["Landroid/widget/LinearLayout$LayoutParams;->gravity:I"] =
            {DexValueKind::Int32, static_cast<uint32_t>(-1)};
        params->instanceFields["Landroid/widget/LinearLayout$LayoutParams;->weight:F"] =
            {DexValueKind::Int32, 0u};
    }
    status = ensureRecyclerLayoutState(paramsOut);
    if (!status) return status;
    child = mutableObject(childHandle);
    if (child == nullptr) return invalid("LayoutParams child became invalid during normalization");
    child->instanceFields["android.view.View:layoutParams"] =
        {DexValueKind::ObjectReference, paramsOut};
    child->instanceFields["android.view.View:parent"] =
        {DexValueKind::ObjectReference, parentHandle};
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidLayoutParamsSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    bool base = false;
    bool margins = false;
    auto status = isDescriptorAssignableFrom(kLayoutParams, reference.classDescriptor, base);
    if (!status) return status;
    status = isDescriptorAssignableFrom(kMarginLayoutParams, reference.classDescriptor, margins);
    if (!status) return status;
    if (!base || request.argumentWords.empty()) return core::Status::ok();
    auto* params = mutableObject(request.argumentWords[0]);
    if (params == nullptr) return invalid("ViewGroup.LayoutParams receiver is invalid");
    handled = true;

    bool recyclerParams = false;
    status = isDescriptorAssignableFrom("Landroidx/recyclerview/widget/RecyclerView$LayoutParams;",
                                        reference.classDescriptor, recyclerParams);
    if (!status) return status;
    auto initializeRecyclerState = [&]() -> core::Status {
        if (!recyclerParams) return core::Status::ok();
        params = mutableObject(request.argumentWords[0]);
        if (params == nullptr) return invalid("RecyclerView.LayoutParams receiver is invalid");
        constexpr std::string_view kDecorInsets =
            "Landroidx/recyclerview/widget/RecyclerView$LayoutParams;->mDecorInsets:Landroid/graphics/Rect;";
        if (!params->instanceFields.contains(std::string(kDecorInsets)) ||
            params->instanceFields[std::string(kDecorInsets)].bits == 0) {
            AndroidObjectHandle rectHandle = 0;
            auto rectStatus = allocateObject("Landroid/graphics/Rect;", rectHandle);
            if (!rectStatus) return rectStatus;
            auto* rect = mutableObject(rectHandle);
            if (rect == nullptr) return invalid("RecyclerView decor inset Rect allocation lost state");
            for (const std::string_view edge : {"left", "top", "right", "bottom"})
                rect->instanceFields[std::string("Landroid/graphics/Rect;->") + std::string(edge) + ":I"] =
                    {DexValueKind::Int32, 0u};
            params = mutableObject(request.argumentWords[0]);
            if (params == nullptr) return invalid("RecyclerView.LayoutParams vanished while initializing");
            params->instanceFields[std::string(kDecorInsets)] = {DexValueKind::ObjectReference, rectHandle};
        }
        params = mutableObject(request.argumentWords[0]);
        params->instanceFields["Landroidx/recyclerview/widget/RecyclerView$LayoutParams;->mInsetsDirty:Z"] =
            {DexValueKind::Int32, 1u};
        params->instanceFields["Landroidx/recyclerview/widget/RecyclerView$LayoutParams;->mPendingInvalidate:Z"] =
            {DexValueKind::Int32, 0u};
        return core::Status::ok();
    };

    if (reference.name == "<init>" && reference.prototypeDescriptor == "(II)V" &&
        request.argumentWords.size() == 3) {
        set(*params, kLayoutParams, "width", static_cast<int32_t>(request.argumentWords[1]));
        set(*params, kLayoutParams, "height", static_cast<int32_t>(request.argumentWords[2]));
        if (margins) {
            for (auto name : {"leftMargin", "topMargin", "rightMargin", "bottomMargin",
                              "marginStart", "marginEnd"})
                set(*params, kMarginLayoutParams, name, 0);
        }
        status = initializeRecyclerState();
        if (!status) return status;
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
        status = initializeRecyclerState();
        if (!status) return status;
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
