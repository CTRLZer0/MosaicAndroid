/* MosaicAndroid execution: android.view.View core semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchAndroidViewCoreSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor == "Landroid/view/View;" &&
        reference.name == "generateViewId" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.empty()) {
        constexpr uint32_t kMaximumGeneratedId = 0x00ffffffu;
        if (nextGeneratedViewId_ == 0 || nextGeneratedViewId_ > kMaximumGeneratedId)
            nextGeneratedViewId_ = 1;
        result = {DexValueKind::Int32, nextGeneratedViewId_++};
        handled = true;
        return core::Status::ok();
    }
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

    if (viewApi && reference.name == "saveAttributeDataForStyleable" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/Context;[ILandroid/util/AttributeSet;Landroid/content/res/TypedArray;II)V" &&
        request.argumentWords.size() == 7) {
        const auto* context = object(request.argumentWords[1]);
        const auto* styleable = object(request.argumentWords[2]);
        const auto* attrs = request.argumentWords[3] == 0 ? nullptr : object(request.argumentWords[3]);
        const auto* typedArray = object(request.argumentWords[4]);
        if (context == nullptr)
            return invalid("View.saveAttributeDataForStyleable Context is invalid");
        if (styleable == nullptr || styleable->arrayDescriptor != "[I")
            return invalid("View.saveAttributeDataForStyleable styleable is not int[]");
        if (attrs != nullptr && attrs->classDescriptor != "Landroid/util/AttributeSet;")
            return invalid("View.saveAttributeDataForStyleable AttributeSet is invalid");
        if (typedArray == nullptr || typedArray->classDescriptor != "Landroid/content/res/TypedArray;")
            return invalid("View.saveAttributeDataForStyleable TypedArray is invalid");
        view->instanceFields["android.view.View:styleableContext"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        view->instanceFields["android.view.View:styleableAttrs"] =
            {DexValueKind::ObjectReference, request.argumentWords[2]};
        view->instanceFields["android.view.View:styleableAttributeSet"] =
            {DexValueKind::ObjectReference, request.argumentWords[3]};
        view->instanceFields["android.view.View:styleableTypedArray"] =
            {DexValueKind::ObjectReference, request.argumentWords[4]};
        view->instanceFields["android.view.View:styleableDefStyleAttr"] =
            {DexValueKind::Int32, request.argumentWords[5]};
        view->instanceFields["android.view.View:styleableDefStyleRes"] =
            {DexValueKind::Int32, request.argumentWords[6]};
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
    if (viewApi && reference.name == "getResources" &&
        reference.prototypeDescriptor == "()Landroid/content/res/Resources;" &&
        request.argumentWords.size() == 1) {
        if (resourcesHandle_ == 0) {
            auto status = allocateObject("Landroid/content/res/Resources;", resourcesHandle_);
            if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, resourcesHandle_};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getParent" &&
        reference.prototypeDescriptor == "()Landroid/view/ViewParent;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:parent");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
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
    if (viewApi && reference.name == "saveAttributeDataForStyleable" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/Context;[ILandroid/util/AttributeSet;Landroid/content/res/TypedArray;II)V" &&
        request.argumentWords.size() == 7) {
        const auto* context = object(request.argumentWords[1]);
        const auto* styleable = object(request.argumentWords[2]);
        const auto* attrs = request.argumentWords[3] == 0 ? nullptr : object(request.argumentWords[3]);
        const auto* typedArray = object(request.argumentWords[4]);
        if (context == nullptr)
            return invalid("View.saveAttributeDataForStyleable Context is invalid");
        if (styleable == nullptr || styleable->arrayDescriptor != "[I")
            return invalid("View.saveAttributeDataForStyleable styleable is not int[]");
        if (attrs != nullptr && attrs->classDescriptor != "Landroid/util/AttributeSet;")
            return invalid("View.saveAttributeDataForStyleable AttributeSet is invalid");
        if (typedArray == nullptr || typedArray->classDescriptor != "Landroid/content/res/TypedArray;")
            return invalid("View.saveAttributeDataForStyleable TypedArray is invalid");
        view->instanceFields["android.view.View:styleableContext"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        view->instanceFields["android.view.View:styleableAttrs"] =
            {DexValueKind::ObjectReference, request.argumentWords[2]};
        view->instanceFields["android.view.View:styleableAttributeSet"] =
            {DexValueKind::ObjectReference, request.argumentWords[3]};
        view->instanceFields["android.view.View:styleableTypedArray"] =
            {DexValueKind::ObjectReference, request.argumentWords[4]};
        view->instanceFields["android.view.View:styleableDefStyleAttr"] =
            {DexValueKind::Int32, request.argumentWords[5]};
        view->instanceFields["android.view.View:styleableDefStyleRes"] =
            {DexValueKind::Int32, request.argumentWords[6]};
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

    if (viewApi && (reference.name == "setFocusable" || reference.name == "setFocusableInTouchMode") &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        const std::string key = reference.name == "setFocusable"
            ? "android.view.View:focusable" : "android.view.View:focusableInTouchMode";
        view->instanceFields[key] = {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        if (reference.name == "setFocusableInTouchMode" && request.argumentWords[1] != 0)
            view->instanceFields["android.view.View:focusable"] = {DexValueKind::Int32, 1u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "isFocusable" || reference.name == "isFocusableInTouchMode" ||
                    reference.name == "hasFocus") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        std::string key;
        if (reference.name == "isFocusable") key = "android.view.View:focusable";
        else if (reference.name == "isFocusableInTouchMode") key = "android.view.View:focusableInTouchMode";
        else key = "android.view.View:hasFocus";
        const auto found = view->instanceFields.find(key);
        result = {DexValueKind::Int32,
                  found != view->instanceFields.end() && found->second.bits != 0 ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "requestFocus" &&
        (reference.prototypeDescriptor == "()Z" || reference.prototypeDescriptor == "(I)Z") &&
        (request.argumentWords.size() == 1 || request.argumentWords.size() == 2)) {
        view->instanceFields["android.view.View:hasFocus"] = {DexValueKind::Int32, 1u};
        result = {DexValueKind::Int32, 1u};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setAccessibilityDelegate" &&
        reference.prototypeDescriptor == "(Landroid/view/View$AccessibilityDelegate;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0) {
            const auto* delegate = object(request.argumentWords[1]);
            if (delegate == nullptr) return invalid("View.setAccessibilityDelegate argument is invalid");
            bool assignable = false;
            auto status = isDescriptorAssignableFrom("Landroid/view/View$AccessibilityDelegate;",
                                                     delegate->classDescriptor, assignable);
            if (!status) return status;
            if (!assignable) return invalid("View.setAccessibilityDelegate argument has incompatible type");
        }
        view->instanceFields["android.view.View:accessibilityDelegate"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getAccessibilityDelegate" &&
        reference.prototypeDescriptor == "()Landroid/view/View$AccessibilityDelegate;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:accessibilityDelegate");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "getImportantForAutofill" ||
                    reference.name == "getImportantForAccessibility") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const std::string key = reference.name == "getImportantForAutofill"
            ? "android.view.View:importantForAutofill"
            : "android.view.View:importantForAccessibility";
        const auto found = view->instanceFields.find(key);
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "setImportantForAutofill" ||
                    reference.name == "setImportantForAccessibility") &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const std::string key = reference.name == "setImportantForAutofill"
            ? "android.view.View:importantForAutofill"
            : "android.view.View:importantForAccessibility";
        view->instanceFields[key] = {DexValueKind::Int32, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getOverScrollMode" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:overScrollMode");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 1u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setOverScrollMode" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t mode = request.argumentWords[1];
        if (mode > 2u) return invalid("View.setOverScrollMode received invalid mode");
        view->instanceFields["android.view.View:overScrollMode"] = {DexValueKind::Int32, mode};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setScrollContainer" &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:scrollContainer"] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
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
    if (viewGroupApi && reference.name == "setDescendantFocusability" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t mode = request.argumentWords[1];
        if (mode != 0x00020000u && mode != 0x00040000u && mode != 0x00060000u)
            return invalid("ViewGroup.setDescendantFocusability received invalid mode");
        view->instanceFields["android.view.ViewGroup:descendantFocusability"] =
            {DexValueKind::Int32, mode};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "getDescendantFocusability" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.ViewGroup:descendantFocusability");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 0x00020000u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "setClipToPadding" &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        view->instanceFields["android.view.ViewGroup:clipToPadding"] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "getClipToPadding" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.ViewGroup:clipToPadding");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 1u : (found->second.bits ? 1u : 0u)};
        handled = true;
        return core::Status::ok();
    }

    if (viewGroupApi && reference.name == "attachViewToParent" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/View;ILandroid/view/ViewGroup$LayoutParams;)V" &&
        request.argumentWords.size() == 4) {
        const AndroidObjectHandle child = request.argumentWords[1];
        const int32_t requestedIndex = static_cast<int32_t>(request.argumentWords[2]);
        const AndroidObjectHandle params = request.argumentWords[3];
        auto* childObject = mutableObject(child);
        if (childObject == nullptr || !isViewKind(childObject->kind))
            return invalid("ViewGroup.attachViewToParent child is not a View");
        if (params == 0 || object(params) == nullptr)
            return invalid("ViewGroup.attachViewToParent LayoutParams is invalid");
        std::erase(view->children, child);
        const size_t index = requestedIndex < 0 || static_cast<size_t>(requestedIndex) > view->children.size()
            ? view->children.size() : static_cast<size_t>(requestedIndex);
        view->children.insert(view->children.begin() + static_cast<std::ptrdiff_t>(index), child);
        childObject = mutableObject(child);
        if (childObject == nullptr) return invalid("ViewGroup child became invalid while attaching");
        childObject->instanceFields["android.view.View:layoutParams"] =
            {DexValueKind::ObjectReference, params};
        childObject->instanceFields["android.view.View:parent"] =
            {DexValueKind::ObjectReference, request.argumentWords[0]};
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
        const AndroidObjectHandle child = view->children[index];
        view->children.erase(view->children.begin() + index);
        if (auto* childObject = mutableObject(child); childObject != nullptr)
            childObject->instanceFields.erase("android.view.View:parent");
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "removeAllViews" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        for (const auto child : view->children)
            if (auto* childObject = mutableObject(child); childObject != nullptr)
                childObject->instanceFields.erase("android.view.View:parent");
        view->children.clear();
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "removeView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;)V" && request.argumentWords.size() == 2) {
        std::erase(view->children, request.argumentWords[1]);
        if (auto* childObject = mutableObject(request.argumentWords[1]); childObject != nullptr)
            childObject->instanceFields.erase("android.view.View:parent");
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    const bool addViewWithParams = viewGroupApi && reference.name == "addView" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V" &&
        request.argumentWords.size() == 3;
    const bool addViewIndexedWithParams = viewGroupApi && reference.name == "addView" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/View;ILandroid/view/ViewGroup$LayoutParams;)V" &&
        request.argumentWords.size() == 4;
    if (addViewWithParams || addViewIndexedWithParams) {
        const AndroidObjectHandle child = request.argumentWords[1];
        auto* childObject = mutableObject(child);
        if (childObject == nullptr || !isViewKind(childObject->kind))
            return invalid("ViewGroup.addView child is not a View");
        const uint32_t paramsWord = addViewWithParams ? request.argumentWords[2] : request.argumentWords[3];
        if (paramsWord == 0 || object(paramsWord) == nullptr)
            return invalid("ViewGroup.addView LayoutParams is invalid");
        childObject->instanceFields["android.view.View:layoutParams"] =
            {DexValueKind::ObjectReference, paramsWord};
        view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("ViewGroup.addView receiver became invalid");
        if (addViewIndexedWithParams) {
            const int32_t index = static_cast<int32_t>(request.argumentWords[2]);
            if (index < 0 || static_cast<size_t>(index) >= view->children.size())
                view->children.push_back(child);
            else
                view->children.insert(view->children.begin() + index, child);
        } else {
            view->children.push_back(child);
        }
        childObject = mutableObject(child);
        if (childObject == nullptr) return invalid("ViewGroup.addView child became invalid");
        childObject->instanceFields["android.view.View:parent"] =
            {DexValueKind::ObjectReference, request.argumentWords[0]};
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
        if (auto* mutableChild = mutableObject(child); mutableChild != nullptr)
            mutableChild->instanceFields["android.view.View:parent"] =
                {DexValueKind::ObjectReference, request.argumentWords[0]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setLayoutParams" &&
        reference.prototypeDescriptor == "(Landroid/view/ViewGroup$LayoutParams;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("View.setLayoutParams argument is invalid");
        view->instanceFields["android.view.View:layoutParams"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getLayoutParams" &&
        reference.prototypeDescriptor == "()Landroid/view/ViewGroup$LayoutParams;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:layoutParams");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "getLeft" || reference.name == "getTop" ||
                    reference.name == "getRight" || reference.name == "getBottom" ||
                    reference.name == "getWidth" || reference.name == "getHeight" ||
                    reference.name == "getMeasuredWidth" || reference.name == "getMeasuredHeight") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        auto readViewInt = [&](std::string_view key) -> int32_t {
            const auto found = view->instanceFields.find(std::string("android.view.View:") + std::string(key));
            return found == view->instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
        };
        int32_t value = 0;
        if (reference.name == "getLeft") value = readViewInt("left");
        else if (reference.name == "getTop") value = readViewInt("top");
        else if (reference.name == "getRight") value = readViewInt("right");
        else if (reference.name == "getBottom") value = readViewInt("bottom");
        else if (reference.name == "getWidth") value = readViewInt("right") - readViewInt("left");
        else if (reference.name == "getHeight") value = readViewInt("bottom") - readViewInt("top");
        else if (reference.name == "getMeasuredWidth") value = readViewInt("measuredWidth");
        else value = readViewInt("measuredHeight");
        result = {DexValueKind::Int32, static_cast<uint32_t>(value)};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setMeasuredDimension" &&
        reference.prototypeDescriptor == "(II)V" && request.argumentWords.size() == 3) {
        view->instanceFields["android.view.View:measuredWidth"] =
            {DexValueKind::Int32, request.argumentWords[1] & 0x00ffffffu};
        view->instanceFields["android.view.View:measuredHeight"] =
            {DexValueKind::Int32, request.argumentWords[2] & 0x00ffffffu};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "layout" && reference.prototypeDescriptor == "(IIII)V" &&
        request.argumentWords.size() == 5) {
        view->instanceFields["android.view.View:left"] = {DexValueKind::Int32, request.argumentWords[1]};
        view->instanceFields["android.view.View:top"] = {DexValueKind::Int32, request.argumentWords[2]};
        view->instanceFields["android.view.View:right"] = {DexValueKind::Int32, request.argumentWords[3]};
        view->instanceFields["android.view.View:bottom"] = {DexValueKind::Int32, request.argumentWords[4]};
        view->instanceFields["android.view.View:laidOut"] = {DexValueKind::Int32, 1u};
        view->instanceFields["android.view.View:layoutRequested"] = {DexValueKind::Int32, 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "offsetLeftAndRight" || reference.name == "offsetTopAndBottom") &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const int32_t delta = static_cast<int32_t>(request.argumentWords[1]);
        const char* firstKey = reference.name == "offsetLeftAndRight" ? "left" : "top";
        const char* secondKey = reference.name == "offsetLeftAndRight" ? "right" : "bottom";
        auto read = [&](const char* key) -> int32_t {
            const auto found = view->instanceFields.find(std::string("android.view.View:") + key);
            return found == view->instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
        };
        view->instanceFields[std::string("android.view.View:") + firstKey] =
            {DexValueKind::Int32, static_cast<uint32_t>(read(firstKey) + delta)};
        view->instanceFields[std::string("android.view.View:") + secondKey] =
            {DexValueKind::Int32, static_cast<uint32_t>(read(secondKey) + delta)};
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
