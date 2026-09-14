/* MosaicAndroid execution: android.view.View core semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchAndroidViewCoreSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    bool viewApi = reference.classDescriptor == "Landroid/view/View;";
    bool viewGroupApi = reference.classDescriptor == "Landroid/view/ViewGroup;";
    if (!viewApi && (reference.classDescriptor.starts_with("Landroid/view/") ||
                     reference.classDescriptor.starts_with("Landroid/widget/"))) {
        bool assignable = false;
        auto status = isDescriptorAssignableFrom("Landroid/view/View;", reference.classDescriptor, assignable);
        if (!status) return status;
        viewApi = assignable;
    }
    if (!viewGroupApi && viewApi) {
        bool assignable = false;
        auto status = isDescriptorAssignableFrom("Landroid/view/ViewGroup;", reference.classDescriptor, assignable);
        if (!status) return status;
        viewGroupApi = assignable;
    }
    const bool frameLayoutApi = reference.classDescriptor == "Landroid/widget/FrameLayout;";
    const bool linearLayoutApi = reference.classDescriptor == "Landroid/widget/LinearLayout;";
    if ((!viewApi && !viewGroupApi && !frameLayoutApi && !linearLayoutApi) || request.argumentWords.empty())
        return core::Status::ok();
    auto* view = mutableObject(request.argumentWords[0]);
    if (view == nullptr || !isViewKind(view->kind)) return core::Status::ok();

    if (linearLayoutApi && reference.name == "setOrientation" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t orientation = request.argumentWords[1];
        if (orientation > 1u) return invalid("LinearLayout.setOrientation received invalid value");
        view->instanceFields["android.widget.LinearLayout:orientation"] =
            {DexValueKind::Int32, orientation};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (linearLayoutApi && reference.name == "getOrientation" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.LinearLayout:orientation");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (frameLayoutApi && reference.name == "setForeground" &&
        reference.prototypeDescriptor == "(Landroid/graphics/drawable/Drawable;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.widget.FrameLayout:foreground"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (frameLayoutApi && reference.name == "getForeground" &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.FrameLayout:foreground");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "postOnAnimation" || reference.name == "post") &&
        ((reference.name == "postOnAnimation" && reference.prototypeDescriptor == "(Ljava/lang/Runnable;)V") ||
         (reference.name == "post" && reference.prototypeDescriptor == "(Ljava/lang/Runnable;)Z")) &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle runnable = request.argumentWords[1];
        if (runnable == 0 || object(runnable) == nullptr)
            return invalid("View callback scheduling requires a non-null Runnable");
        view->objectList.push_back(runnable);
        result.kind = reference.name == "post" ? DexValueKind::Int32 : DexValueKind::Void;
        result.bits = reference.name == "post" ? 1u : 0u;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "postOnAnimationDelayed" || reference.name == "postDelayed") &&
        ((reference.name == "postOnAnimationDelayed" &&
          reference.prototypeDescriptor == "(Ljava/lang/Runnable;J)V") ||
         (reference.name == "postDelayed" &&
          reference.prototypeDescriptor == "(Ljava/lang/Runnable;J)Z")) &&
        request.argumentWords.size() == 4) {
        const AndroidObjectHandle runnable = request.argumentWords[1];
        if (runnable == 0 || object(runnable) == nullptr)
            return invalid("View delayed callback scheduling requires a non-null Runnable");
        view->objectList.push_back(runnable);
        result.kind = reference.name == "postDelayed" ? DexValueKind::Int32 : DexValueKind::Void;
        result.bits = reference.name == "postDelayed" ? 1u : 0u;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "removeCallbacks" &&
        reference.prototypeDescriptor == "(Ljava/lang/Runnable;)Z" &&
        request.argumentWords.size() == 2) {
        const size_t before = view->objectList.size();
        std::erase(view->objectList, request.argumentWords[1]);
        result = {DexValueKind::Int32, view->objectList.size() != before ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "isLaidOut" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:laidOut");
        result = {DexValueKind::Int32,
                  found != view->instanceFields.end() && found->second.bits != 0 ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "requestLayout" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        view->instanceFields["android.view.View:layoutRequested"] = {DexValueKind::Int32, 1u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setBackground" &&
        reference.prototypeDescriptor == "(Landroid/graphics/drawable/Drawable;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:background"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getBackground" &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:background");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getOutlineProvider" &&
        reference.prototypeDescriptor == "()Landroid/view/ViewOutlineProvider;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:outlineProvider");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setOutlineProvider" &&
        reference.prototypeDescriptor == "(Landroid/view/ViewOutlineProvider;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:outlineProvider"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getContext" &&
        reference.prototypeDescriptor == "()Landroid/content/Context;" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::ObjectReference, view->contextHandle};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setTag" &&
        reference.prototypeDescriptor == "(ILjava/lang/Object;)V" &&
        request.argumentWords.size() == 3) {
        view->indexedValues[request.argumentWords[1]] =
            {DexValueKind::ObjectReference, request.argumentWords[2]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getTag" &&
        reference.prototypeDescriptor == "(I)Ljava/lang/Object;" &&
        request.argumentWords.size() == 2) {
        const auto found = view->indexedValues.find(request.argumentWords[1]);
        result = {DexValueKind::ObjectReference,
                  found == view->indexedValues.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setBackground" &&
        reference.prototypeDescriptor == "(Landroid/graphics/drawable/Drawable;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:background"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getBackground" &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:background");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getOutlineProvider" &&
        reference.prototypeDescriptor == "()Landroid/view/ViewOutlineProvider;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:outlineProvider");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setOutlineProvider" &&
        reference.prototypeDescriptor == "(Landroid/view/ViewOutlineProvider;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:outlineProvider"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getContext" &&
        reference.prototypeDescriptor == "()Landroid/content/Context;" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::ObjectReference, view->contextHandle};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setTag" &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:tag"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getTag" &&
        reference.prototypeDescriptor == "()Ljava/lang/Object;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:tag");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setWillNotDraw" &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:willNotDraw"] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "willNotDraw" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:willNotDraw");
        result = {DexValueKind::Int32,
                  found != view->instanceFields.end() && found->second.bits != 0 ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setVisibility" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t visibility = request.argumentWords[1];
        if (visibility != 0u && visibility != 4u && visibility != 8u)
            return invalid("View.setVisibility received an invalid visibility constant");
        view->instanceFields["android.view.View:visibility"] =
            {DexValueKind::Int32, visibility};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getVisibility" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:visibility");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getId" && reference.prototypeDescriptor == "()I" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, view->viewID};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setId" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        view->viewID = request.argumentWords[1];
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "getChildCount" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, static_cast<uint32_t>(view->children.size())};
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "getChildAt" &&
        reference.prototypeDescriptor == "(I)Landroid/view/View;" && request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        result = {DexValueKind::ObjectReference,
                  index < view->children.size() ? view->children[index] : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "removeViewAt" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        if (index >= view->children.size()) return invalid("ViewGroup.removeViewAt index exceeds child count");
        view->children.erase(view->children.begin() + index);
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "removeAllViews" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        view->children.clear();
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "removeView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;)V" && request.argumentWords.size() == 2) {
        std::erase(view->children, request.argumentWords[1]);
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    const bool addView1 = viewGroupApi && reference.name == "addView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;)V" && request.argumentWords.size() == 2;
    const bool addView2 = viewGroupApi && reference.name == "addView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;I)V" && request.argumentWords.size() == 3;
    if (addView1 || addView2) {
        const AndroidObjectHandle child = request.argumentWords[1];
        const auto* childObject = object(child);
        if (childObject == nullptr || !isViewKind(childObject->kind))
            return invalid("ViewGroup.addView child is not a View");
        if (addView2) {
            const int32_t requestedIndex = static_cast<int32_t>(request.argumentWords[2]);
            if (requestedIndex < 0 || static_cast<size_t>(requestedIndex) >= view->children.size())
                view->children.push_back(child);
            else
                view->children.insert(view->children.begin() + requestedIndex, child);
        } else {
            view->children.push_back(child);
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    auto intField = [&](std::string_view name) -> int32_t {
        const auto found = view->instanceFields.find(std::string("android.view.View:") + std::string(name));
        return found == view->instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
    };
    auto setIntField = [&](std::string_view name, int32_t value) {
        view->instanceFields[std::string("android.view.View:") + std::string(name)] =
            {DexValueKind::Int32, static_cast<uint32_t>(value)};
    };

    if ((reference.name == "getPaddingLeft" || reference.name == "getPaddingTop" ||
         reference.name == "getPaddingRight" || reference.name == "getPaddingBottom" ||
         reference.name == "getMinimumWidth" || reference.name == "getMinimumHeight") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        std::string_view key;
        if (reference.name == "getPaddingLeft") key = "paddingLeft";
        else if (reference.name == "getPaddingTop") key = "paddingTop";
        else if (reference.name == "getPaddingRight") key = "paddingRight";
        else if (reference.name == "getPaddingBottom") key = "paddingBottom";
        else if (reference.name == "getMinimumWidth") key = "minimumWidth";
        else key = "minimumHeight";
        result = {DexValueKind::Int32, static_cast<uint32_t>(intField(key))};
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "setPadding" && reference.prototypeDescriptor == "(IIII)V" &&
        request.argumentWords.size() == 5) {
        setIntField("paddingLeft", static_cast<int32_t>(request.argumentWords[1]));
        setIntField("paddingTop", static_cast<int32_t>(request.argumentWords[2]));
        setIntField("paddingRight", static_cast<int32_t>(request.argumentWords[3]));
        setIntField("paddingBottom", static_cast<int32_t>(request.argumentWords[4]));
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if ((reference.name == "setMinimumWidth" || reference.name == "setMinimumHeight") &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        setIntField(reference.name == "setMinimumWidth" ? "minimumWidth" : "minimumHeight",
                    static_cast<int32_t>(request.argumentWords[1]));
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (reference.name == "setOnApplyWindowInsetsListener" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/View$OnApplyWindowInsetsListener;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:onApplyWindowInsetsListener"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "computeFitSystemWindows" &&
        reference.prototypeDescriptor == "(Landroid/graphics/Rect;Landroid/graphics/Rect;)V" &&
        request.argumentWords.size() == 3) {
        if (request.argumentWords[1] == 0 || request.argumentWords[2] == 0)
            return invalid("View.computeFitSystemWindows requires Rect arguments");
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "makeOptionalFitsSystemWindows" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if ((reference.name == "requestApplyInsets" || reference.name == "requestFitSystemWindows") &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        // Registration is persistent; delivery is owned by the window/insets pipeline.
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
