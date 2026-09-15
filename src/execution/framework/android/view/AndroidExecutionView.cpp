/* MosaicAndroid execution: android.view.View core semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/resources/AndroidResourceTable.h>
#include "../../../core/AndroidExecutionInternal.h"
#include "../../../resources/AndroidExecutionResourceValue.h"

#include <bit>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::performViewClick(AndroidObjectHandle viewHandle,
                                                       bool& outHandled) {
    outHandled = false;
    const auto* view = object(viewHandle);
    if (view == nullptr || !isViewKind(view->kind))
        return invalid("Android host click target is not a View");
    const AndroidObjectHandle listener = view->clickListenerHandle;
    if (listener == 0) return core::Status::ok();

    const LoadedDex* listenerDex = nullptr;
    DexMethodDefinition onClick;
    std::string frameworkClass;
    auto status = resolveVirtualTarget(listener, "onClick", "(Landroid/view/View;)V",
                                       listenerDex, onClick, frameworkClass);
    if (!status) return status;
    if (listenerDex == nullptr)
        return unsupported("View click listener is not implemented by application DEX");

    const DexRegister incoming[] = {listener, viewHandle};
    DexResult callbackResult;
    status = executeDefinedMethodInternal(*listenerDex, onClick, incoming, 0, callbackResult);
    if (!status) return status;
    if (callbackResult.kind != DexValueKind::Void)
        return invalid("View.OnClickListener.onClick returned non-void");
    outHandled = true;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidViewCoreSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor == "Landroid/view/View;" &&
        reference.name == "generateViewId" && reference.prototypeDescriptor == "()I" &&
        request.argumentWords.empty()) {
        if (nextGeneratedViewId_ == 0 || nextGeneratedViewId_ > 0x00ffffffu)
            nextGeneratedViewId_ = 1;
        result = {DexValueKind::Int32, nextGeneratedViewId_++};
        handled = true;
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Landroid/view/PointerIcon;" &&
        reference.name == "getSystemIcon" &&
        reference.prototypeDescriptor == "(Landroid/content/Context;I)Landroid/view/PointerIcon;" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[0] == 0 || object(request.argumentWords[0]) == nullptr)
            return invalid("PointerIcon.getSystemIcon requires a Context");
        AndroidObjectHandle icon = 0;
        auto status = allocateObject("Landroid/view/PointerIcon;", icon);
        if (!status) return status;
        auto* state = mutableObject(icon);
        if (state == nullptr) return invalid("PointerIcon allocation lost state");
        state->relatedHandle = request.argumentWords[0];
        state->intValue = static_cast<int32_t>(request.argumentWords[1]);
        result = {DexValueKind::ObjectReference, icon};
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
    bool textViewApi = reference.classDescriptor == "Landroid/widget/TextView;";
    if (!textViewApi && viewApi) {
        bool assignable = false;
        auto status = isDescriptorAssignableFrom("Landroid/widget/TextView;", reference.classDescriptor, assignable);
        if (!status) return status;
        textViewApi = assignable;
    }
    const bool frameLayoutApi = reference.classDescriptor == "Landroid/widget/FrameLayout;";
    const bool linearLayoutApi = reference.classDescriptor == "Landroid/widget/LinearLayout;";
    if ((!viewApi && !viewGroupApi && !frameLayoutApi && !linearLayoutApi) || request.argumentWords.empty())
        return core::Status::ok();
    auto* view = mutableObject(request.argumentWords[0]);
    if (view == nullptr || !isViewKind(view->kind)) return core::Status::ok();

    if (viewApi && reference.name == "measure" && reference.prototypeDescriptor == "(II)V" &&
        request.argumentWords.size() == 3) {
        auto status = measureView(request.argumentWords[0], request.argumentWords[1], request.argumentWords[2]);
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewApi && reference.name == "onMeasure" && reference.prototypeDescriptor == "(II)V" &&
        request.argumentWords.size() == 3) {
        auto status = baseMeasureView(request.argumentWords[0], request.argumentWords[1], request.argumentWords[2]);
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewApi && reference.name == "onLayout" && reference.prototypeDescriptor == "(ZIIII)V" &&
        request.argumentWords.size() == 6) {
        auto status = baseLayoutView(request.argumentWords[0], request.argumentWords[1] != 0,
                                     static_cast<int32_t>(request.argumentWords[2]),
                                     static_cast<int32_t>(request.argumentWords[3]),
                                     static_cast<int32_t>(request.argumentWords[4]),
                                     static_cast<int32_t>(request.argumentWords[5]));
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewApi && (reference.name == "getMeasuredState" ||
                    reference.name == "getMeasuredWidthAndState" ||
                    reference.name == "getMeasuredHeightAndState") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto width = view->instanceFields.find("android.view.View:measuredWidth");
        const auto height = view->instanceFields.find("android.view.View:measuredHeight");
        uint32_t value = 0;
        if (reference.name == "getMeasuredWidthAndState")
            value = width == view->instanceFields.end() ? 0u : static_cast<uint32_t>(width->second.bits);
        else if (reference.name == "getMeasuredHeightAndState")
            value = height == view->instanceFields.end() ? 0u : static_cast<uint32_t>(height->second.bits);
        result = {DexValueKind::Int32, value}; handled = true; return core::Status::ok();
    }

    auto readViewBool = [&](std::string_view keyName, bool fallback) -> bool {
        const auto found = view->instanceFields.find(std::string("android.view.View:") + std::string(keyName));
        return found == view->instanceFields.end() ? fallback : found->second.bits != 0;
    };
    auto buildBaseDrawableState = [&](uint32_t extraSpace, AndroidObjectHandle& stateOut) -> core::Status {
        std::vector<uint32_t> states;
        if (readViewBool("enabled", true)) states.push_back(0x0101009eu);
        if (readViewBool("focused", false)) states.push_back(0x0101009cu);
        if (readViewBool("selected", false)) states.push_back(0x010100a1u);
        if (readViewBool("pressed", false)) states.push_back(0x010100a7u);
        if (readViewBool("activated", false)) states.push_back(0x010102feu);
        auto status = allocateObject("[I", stateOut);
        if (!status) return status;
        auto* state = mutableObject(stateOut);
        if (state == nullptr) return invalid("View drawable-state array allocation lost state");
        state->kind = AndroidObjectKind::ObjectArray;
        state->arrayDescriptor = "[I";
        state->arrayElements.assign(states.size() + extraSpace, {DexValueKind::Int32, 0u});
        for (size_t index = 0; index < states.size(); ++index)
            state->arrayElements[index] = {DexValueKind::Int32, states[index]};
        return core::Status::ok();
    };
    auto ensureDrawableState = [&](AndroidObjectHandle& stateOut) -> core::Status {
        view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("View became invalid while resolving drawable state");
        const auto found = view->instanceFields.find("android.view.View:drawableState");
        if (found != view->instanceFields.end() && found->second.bits != 0) {
            stateOut = static_cast<AndroidObjectHandle>(found->second.bits);
            return core::Status::ok();
        }
        const LoadedDex* stateDex = nullptr;
        DexMethodDefinition stateMethod;
        std::string frameworkClass;
        auto status = resolveVirtualTarget(request.argumentWords[0], "onCreateDrawableState", "(I)[I",
                                           stateDex, stateMethod, frameworkClass);
        if (!status) return status;
        if (stateDex != nullptr) {
            const DexRegister incoming[] = {request.argumentWords[0], 0u};
            DexResult stateResult;
            status = executeDefinedMethodInternal(*stateDex, stateMethod, incoming, 0, stateResult);
            if (!status) return status;
            if (stateResult.kind != DexValueKind::ObjectReference || stateResult.bits == 0)
                return invalid("View.onCreateDrawableState returned an invalid state array");
            stateOut = static_cast<AndroidObjectHandle>(stateResult.bits);
        } else {
            status = buildBaseDrawableState(0, stateOut);
            if (!status) return status;
        }
        view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("View became invalid while caching drawable state");
        view->instanceFields["android.view.View:drawableState"] =
            {DexValueKind::ObjectReference, stateOut};
        return core::Status::ok();
    };

    if (viewApi && reference.name == "setPointerIcon" &&
        reference.prototypeDescriptor == "(Landroid/view/PointerIcon;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0) {
            const auto* icon = object(request.argumentWords[1]);
            if (icon == nullptr || icon->classDescriptor != "Landroid/view/PointerIcon;")
                return invalid("View.setPointerIcon requires PointerIcon or null");
        }
        view->instanceFields["android.view.View:pointerIcon"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }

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

    if (viewApi && (reference.name == "setSaveEnabled" ||
                    reference.name == "setSaveFromParentEnabled" ||
                    reference.name == "setFitsSystemWindows") &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        std::string_view key;
        if (reference.name == "setSaveEnabled") key = "saveEnabled";
        else if (reference.name == "setSaveFromParentEnabled") key = "saveFromParentEnabled";
        else key = "fitsSystemWindows";
        view->instanceFields[std::string("android.view.View:") + std::string(key)] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "isSaveEnabled" ||
                    reference.name == "isSaveFromParentEnabled" ||
                    reference.name == "getFitsSystemWindows") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        std::string_view key;
        bool fallback = false;
        if (reference.name == "isSaveEnabled") { key = "saveEnabled"; fallback = true; }
        else if (reference.name == "isSaveFromParentEnabled") { key = "saveFromParentEnabled"; fallback = true; }
        else key = "fitsSystemWindows";
        const auto found = view->instanceFields.find(std::string("android.view.View:") + std::string(key));
        result = {DexValueKind::Int32, found == view->instanceFields.end()
            ? (fallback ? 1u : 0u) : (found->second.bits ? 1u : 0u)};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "onCreateDrawableState" &&
        reference.prototypeDescriptor == "(I)[I" && request.argumentWords.size() == 2) {
        AndroidObjectHandle state = 0;
        auto status = buildBaseDrawableState(request.argumentWords[1], state);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, state};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getDrawableState" &&
        reference.prototypeDescriptor == "()[I" && request.argumentWords.size() == 1) {
        AndroidObjectHandle state = 0;
        auto status = ensureDrawableState(state);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, state};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "drawableStateChanged" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        AndroidObjectHandle state = 0;
        auto status = ensureDrawableState(state);
        if (!status) return status;
        const auto background = view->instanceFields.find("android.view.View:background");
        if (background != view->instanceFields.end() && background->second.bits != 0) {
            auto* drawable = mutableObject(static_cast<AndroidObjectHandle>(background->second.bits));
            if (drawable != nullptr)
                drawable->instanceFields["android.graphics.drawable.Drawable:state"] =
                    {DexValueKind::ObjectReference, state};
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "refreshDrawableState" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        view->instanceFields.erase("android.view.View:drawableState");
        const LoadedDex* callbackDex = nullptr;
        DexMethodDefinition callback;
        std::string frameworkClass;
        auto status = resolveVirtualTarget(request.argumentWords[0], "drawableStateChanged", "()V",
                                           callbackDex, callback, frameworkClass);
        if (!status) return status;
        if (callbackDex != nullptr) {
            const DexRegister incoming[] = {request.argumentWords[0]};
            DexResult callbackResult;
            status = executeDefinedMethodInternal(*callbackDex, callback, incoming, 0, callbackResult);
            if (!status) return status;
            if (callbackResult.kind != DexValueKind::Void)
                return invalid("View.drawableStateChanged returned non-void");
        } else {
            AndroidObjectHandle state = 0;
            status = ensureDrawableState(state);
            if (!status) return status;
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "setEnabled" || reference.name == "setSelected" ||
                    reference.name == "setPressed" || reference.name == "setActivated") &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        std::string stateName;
        if (reference.name == "setEnabled") stateName = "enabled";
        else if (reference.name == "setSelected") stateName = "selected";
        else if (reference.name == "setPressed") stateName = "pressed";
        else stateName = "activated";
        view->instanceFields[std::string("android.view.View:") + stateName] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        view->instanceFields.erase("android.view.View:drawableState");
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "isEnabled" || reference.name == "isSelected" ||
                    reference.name == "isPressed" || reference.name == "isActivated") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        bool value = false;
        if (reference.name == "isEnabled") value = readViewBool("enabled", true);
        else if (reference.name == "isSelected") value = readViewBool("selected", false);
        else if (reference.name == "isPressed") value = readViewBool("pressed", false);
        else value = readViewBool("activated", false);
        result = {DexValueKind::Int32, value ? 1u : 0u};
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
        if (attrs != nullptr) {
            bool isAttributeSet = false;
            auto status = isDescriptorAssignableFrom("Landroid/util/AttributeSet;",
                                                     attrs->classDescriptor, isAttributeSet);
            if (!status) return status;
            if (!isAttributeSet)
                return invalid("View.saveAttributeDataForStyleable AttributeSet is invalid");
        }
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

    if (viewApi && reference.name == "setBackgroundResource" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t resourceID = request.argumentWords[1];
        AndroidObjectHandle drawable = 0;
        if (resourceID != 0) {
            auto status = materializeDrawable(resourceID, drawable);
            if (!status) return status;
        }
        view->instanceFields["android.view.View:background"] =
            {DexValueKind::ObjectReference, drawable};
        view->instanceFields["android.view.View:backgroundResource"] =
            {DexValueKind::Int32, resourceID};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "setBackground" || reference.name == "setBackgroundDrawable") &&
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

    if (viewApi && reference.name == "setStateListAnimator" &&
        reference.prototypeDescriptor == "(Landroid/animation/StateListAnimator;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0) {
            const auto* animator = object(request.argumentWords[1]);
            if (animator == nullptr ||
                animator->classDescriptor != "Landroid/animation/StateListAnimator;")
                return invalid("View.setStateListAnimator requires a StateListAnimator");
        }
        view->instanceFields["android.view.View:stateListAnimator"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getStateListAnimator" &&
        reference.prototypeDescriptor == "()Landroid/animation/StateListAnimator;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:stateListAnimator");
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

    if (textViewApi && reference.name == "setTextAppearance" &&
        (reference.prototypeDescriptor == "(I)V" ||
         reference.prototypeDescriptor == "(Landroid/content/Context;I)V")) {
        const bool contextForm = reference.prototypeDescriptor == "(Landroid/content/Context;I)V";
        if ((!contextForm && request.argumentWords.size() != 2) ||
            (contextForm && request.argumentWords.size() != 3))
            return invalid("TextView.setTextAppearance argument count is invalid");
        if (contextForm && object(request.argumentWords[1]) == nullptr)
            return invalid("TextView.setTextAppearance Context is invalid");
        const uint32_t styleResource = request.argumentWords[contextForm ? 2 : 1];
        view->instanceFields["android.widget.TextView:textAppearance"] =
            {DexValueKind::Int32, styleResource};

        if (resourceTable_ != nullptr && styleResource != 0) {
            constexpr uint32_t kTextSizeAttr = 0x01010095u;
            constexpr uint32_t kTextStyleAttr = 0x01010097u;
            constexpr uint32_t kTextColorAttr = 0x01010098u;
            auto resolveOptional = [&](uint32_t attribute, AndroidResourceValue& outValue,
                                       bool& present) -> core::Status {
                present = false;
                auto status = resourceTable_->resolveBagValue(styleResource, attribute, outValue);
                if (!status) {
                    if (status.code == core::StatusCode::NotFound) return core::Status::ok();
                    return status;
                }
                present = true;
                return core::Status::ok();
            };

            AndroidResourceValue value;
            bool present = false;
            auto status = resolveOptional(kTextColorAttr, value, present);
            if (!status) return status;
            if (present) {
                AndroidObjectHandle colors = 0;
                status = materializeColorStateList(value.dataType, value.data, colors);
                if (!status) return status;
                view = mutableObject(request.argumentWords[0]);
                if (view == nullptr) return invalid("TextView became invalid while applying textColor");
                view->instanceFields["android.widget.TextView:textColors"] =
                    {DexValueKind::ObjectReference, colors};
            }

            status = resolveOptional(kTextSizeAttr, value, present);
            if (!status) return status;
            if (present && value.dataType == 0x05u) {
                const float pixels = resource_detail::applyDimension(value.data, config_.profile);
                view = mutableObject(request.argumentWords[0]);
                if (view == nullptr) return invalid("TextView became invalid while applying textSize");
                view->instanceFields["android.widget.TextView:textSizePx"] =
                    {DexValueKind::Int32, std::bit_cast<uint32_t>(pixels)};
            }

            status = resolveOptional(kTextStyleAttr, value, present);
            if (!status) return status;
            if (present) {
                view = mutableObject(request.argumentWords[0]);
                if (view == nullptr) return invalid("TextView became invalid while applying textStyle");
                view->instanceFields["android.widget.TextView:textStyle"] =
                    {DexValueKind::Int32, value.data};
            }
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (textViewApi && reference.name == "setTextColor" &&
        reference.prototypeDescriptor == "(Landroid/content/res/ColorStateList;)V" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle colors = request.argumentWords[1];
        if (colors != 0) {
            const auto* state = object(colors);
            if (state == nullptr || state->classDescriptor != "Landroid/content/res/ColorStateList;")
                return invalid("TextView.setTextColor requires a ColorStateList");
        }
        view->instanceFields["android.widget.TextView:textColors"] =
            {DexValueKind::ObjectReference, colors};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "setTextColor" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        AndroidObjectHandle colors = 0;
        auto status = materializeColorStateList(0x1cu, request.argumentWords[1], colors);
        if (!status) return status;
        view->instanceFields["android.widget.TextView:textColors"] =
            {DexValueKind::ObjectReference, colors};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "getTextColors" &&
        reference.prototypeDescriptor == "()Landroid/content/res/ColorStateList;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:textColors");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "getCurrentTextColor" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        uint32_t color = 0xff000000u;
        const auto found = view->instanceFields.find("android.widget.TextView:textColors");
        if (found != view->instanceFields.end() && found->second.bits != 0) {
            const auto* colors = object(static_cast<AndroidObjectHandle>(found->second.bits));
            if (colors != nullptr) color = static_cast<uint32_t>(colors->longValue);
        }
        result = {DexValueKind::Int32, color};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getBaseline" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        bool receiverIsTextView = false;
        auto status = isDescriptorAssignableFrom("Landroid/widget/TextView;",
                                                  view->classDescriptor, receiverIsTextView);
        if (!status) return status;
        if (!receiverIsTextView) {
            result = {DexValueKind::Int32, static_cast<uint32_t>(-1)};
            handled = true;
            return core::Status::ok();
        }
        const float density = static_cast<float>(config_.profile.densityDpi) / 160.0f;
        const float defaultPx = 14.0f * density * config_.profile.fontScale;
        const auto textSize = view->instanceFields.find("android.widget.TextView:textSizePx");
        const float textSizePx = textSize == view->instanceFields.end()
            ? defaultPx : std::bit_cast<float>(static_cast<uint32_t>(textSize->second.bits));
        const auto paddingTop = view->instanceFields.find("android.view.View:paddingTop");
        const int32_t top = paddingTop == view->instanceFields.end()
            ? 0 : static_cast<int32_t>(paddingTop->second.bits);
        const int32_t baseline = top + static_cast<int32_t>(textSizePx * 0.8f + 0.5f);
        result = {DexValueKind::Int32, static_cast<uint32_t>(baseline)};
        handled = true;
        return core::Status::ok();
    }

    if (textViewApi && reference.name == "getTextSize" &&
        reference.prototypeDescriptor == "()F" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:textSizePx");
        const float density = static_cast<float>(config_.profile.densityDpi) / 160.0f;
        const float defaultPx = 14.0f * density * config_.profile.fontScale;
        const uint32_t bits = found == view->instanceFields.end()
            ? std::bit_cast<uint32_t>(defaultPx)
            : static_cast<uint32_t>(found->second.bits);
        result = {DexValueKind::Int32, bits};
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "setTextSize" &&
        (reference.prototypeDescriptor == "(F)V" || reference.prototypeDescriptor == "(IF)V")) {
        const bool unitForm = reference.prototypeDescriptor == "(IF)V";
        if ((!unitForm && request.argumentWords.size() != 2) ||
            (unitForm && request.argumentWords.size() != 3))
            return invalid("TextView.setTextSize argument count is invalid");
        const uint32_t unit = unitForm ? request.argumentWords[1] : 2u;  // default SP
        float amount = std::bit_cast<float>(request.argumentWords[unitForm ? 2 : 1]);
        const float density = static_cast<float>(config_.profile.densityDpi) / 160.0f;
        const float scaledDensity = density * config_.profile.fontScale;
        const float xdpi = static_cast<float>(config_.profile.densityDpi);
        switch (unit) {
            case 0: break;
            case 1: amount *= density; break;
            case 2: amount *= scaledDensity; break;
            case 3: amount *= xdpi / 72.0f; break;
            case 4: amount *= xdpi; break;
            case 5: amount *= xdpi / 25.4f; break;
            default: return invalid("TextView.setTextSize received unsupported unit");
        }
        view->instanceFields["android.widget.TextView:textSizePx"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(amount)};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (textViewApi && reference.name == "setEllipsize" &&
        reference.prototypeDescriptor == "(Landroid/text/TextUtils$TruncateAt;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("TextView.setEllipsize received invalid TruncateAt handle");
        view->instanceFields["android.widget.TextView:ellipsize"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (textViewApi && reference.name == "getEllipsize" &&
        reference.prototypeDescriptor == "()Landroid/text/TextUtils$TruncateAt;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:ellipsize");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true; return core::Status::ok();
    }

    if (textViewApi && reference.name == "setSingleLine" &&
        (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(Z)V") &&
        (request.argumentWords.size() == 1 || request.argumentWords.size() == 2)) {
        const bool enabled = request.argumentWords.size() == 1 || request.argumentWords[1] != 0;
        view->instanceFields["android.widget.TextView:singleLine"] =
            {DexValueKind::Int32, enabled ? 1u : 0u};
        view->instanceFields["android.widget.TextView:maxLines"] =
            {DexValueKind::Int32, enabled ? 1u : 0x7fffffffu};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "setMaxLines" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        view->instanceFields["android.widget.TextView:maxLines"] =
            {DexValueKind::Int32, request.argumentWords[1]};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (textViewApi && reference.name == "getMaxLines" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:maxLines");
        result = {DexValueKind::Int32, found == view->instanceFields.end() ? 0x7fffffffu : found->second.bits};
        handled = true; return core::Status::ok();
    }

    if (textViewApi && reference.name == "getTransformationMethod" &&
        reference.prototypeDescriptor == "()Landroid/text/method/TransformationMethod;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:transformationMethod");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "setTransformationMethod" &&
        reference.prototypeDescriptor == "(Landroid/text/method/TransformationMethod;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("TextView.setTransformationMethod received invalid method handle");
        view->instanceFields["android.widget.TextView:transformationMethod"] =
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
    if (viewApi && reference.name == "findOnBackInvokedDispatcher" &&
        reference.prototypeDescriptor == "()Landroid/window/OnBackInvokedDispatcher;" &&
        request.argumentWords.size() == 1) {
        AndroidObjectHandle contextHandle = view->contextHandle;
        AndroidObjectHandle activityHandle = 0;
        for (uint32_t depth = 0; contextHandle != 0 && depth < 32; ++depth) {
            const auto* context = object(contextHandle);
            if (context == nullptr) break;
            bool isActivity = false;
            auto status = isDescriptorAssignableFrom("Landroid/app/Activity;",
                                                     context->classDescriptor, isActivity);
            if (!status) return status;
            if (isActivity || context->kind == AndroidObjectKind::Activity) {
                activityHandle = contextHandle;
                break;
            }
            if (context->contextHandle == 0 || context->contextHandle == contextHandle) break;
            contextHandle = context->contextHandle;
        }
        if (activityHandle == 0) {
            result = {DexValueKind::ObjectReference, 0u};
            handled = true;
            return core::Status::ok();
        }
        DexMethodReference activityMethod;
        activityMethod.classDescriptor = "Landroid/app/Activity;";
        activityMethod.name = "getOnBackInvokedDispatcher";
        activityMethod.prototypeDescriptor = "()Landroid/window/OnBackInvokedDispatcher;";
        const DexRegister incoming[] = {activityHandle};
        DexInvokeRequest activityRequest{DexInvokeKind::Virtual, 0, request.dexPc, incoming};
        bool activityHandled = false;
        auto status = dispatchAndroidAppSemantics(activityMethod, activityRequest, result, activityHandled);
        if (!status) return status;
        if (!activityHandled) return invalid("Activity back dispatcher semantics were not handled");
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "isAttachedToWindow" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        bool attached = false;
        if (contentViewHandle_ != 0) {
            std::vector<AndroidObjectHandle> pending{contentViewHandle_};
            while (!pending.empty()) {
                const auto currentHandle = pending.back();
                pending.pop_back();
                if (currentHandle == request.argumentWords[0]) { attached = true; break; }
                const auto* current = object(currentHandle);
                if (current == nullptr) continue;
                pending.insert(pending.end(), current->children.begin(), current->children.end());
            }
        }
        result = {DexValueKind::Int32, attached ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "addOnLayoutChangeListener" ||
                    reference.name == "removeOnLayoutChangeListener") &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnLayoutChangeListener;)V" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle listener = request.argumentWords[1];
        if (listener != 0 && object(listener) == nullptr)
            return invalid("View layout-change listener handle is invalid");
        if (reference.name == "addOnLayoutChangeListener") {
            if (listener != 0 &&
                std::find(view->layoutChangeListeners.begin(), view->layoutChangeListeners.end(), listener) ==
                    view->layoutChangeListeners.end())
                view->layoutChangeListeners.push_back(listener);
        } else {
            std::erase(view->layoutChangeListeners, listener);
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "addOnAttachStateChangeListener" ||
                    reference.name == "removeOnAttachStateChangeListener") &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnAttachStateChangeListener;)V" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle listener = request.argumentWords[1];
        if (listener != 0 && object(listener) == nullptr)
            return invalid("View attach-state listener handle is invalid");
        if (reference.name == "addOnAttachStateChangeListener") {
            if (listener != 0 &&
                std::find(view->attachStateListeners.begin(), view->attachStateListeners.end(), listener) ==
                    view->attachStateListeners.end())
                view->attachStateListeners.push_back(listener);
        } else {
            std::erase(view->attachStateListeners, listener);
        }
        result.kind = DexValueKind::Void;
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

    auto validateListener = [&](AndroidObjectHandle handle, std::string_view interfaceDescriptor) -> core::Status {
        if (handle == 0) return core::Status::ok();
        const auto* listener = object(handle);
        if (listener == nullptr) return invalid("View listener handle is invalid");
        bool assignable = false;
        auto status = isDescriptorAssignableFrom(interfaceDescriptor, listener->classDescriptor, assignable);
        if (!status) return status;
        if (!assignable) return invalid("View listener object does not implement expected interface");
        return core::Status::ok();
    };
    struct SingleListener { const char* name; const char* prototype; const char* interfaceDescriptor; AndroidObjectHandle AndroidObjectInfo::*slot; };
    static constexpr SingleListener kSingleListeners[] = {
        {"setOnTouchListener", "(Landroid/view/View$OnTouchListener;)V", "Landroid/view/View$OnTouchListener;", &AndroidObjectInfo::touchListenerHandle},
        {"setOnHoverListener", "(Landroid/view/View$OnHoverListener;)V", "Landroid/view/View$OnHoverListener;", &AndroidObjectInfo::hoverListenerHandle},
        {"setOnKeyListener", "(Landroid/view/View$OnKeyListener;)V", "Landroid/view/View$OnKeyListener;", &AndroidObjectInfo::keyListenerHandle},
        {"setOnFocusChangeListener", "(Landroid/view/View$OnFocusChangeListener;)V", "Landroid/view/View$OnFocusChangeListener;", &AndroidObjectInfo::focusChangeListenerHandle},
        {"setOnCreateContextMenuListener", "(Landroid/view/View$OnCreateContextMenuListener;)V", "Landroid/view/View$OnCreateContextMenuListener;", &AndroidObjectInfo::createContextMenuListenerHandle},
    };
    if (viewApi && request.argumentWords.size() == 2) {
        for (const auto& listenerSpec : kSingleListeners) {
            if (reference.name != listenerSpec.name || reference.prototypeDescriptor != listenerSpec.prototype) continue;
            auto status = validateListener(request.argumentWords[1], listenerSpec.interfaceDescriptor);
            if (!status) return status;
            view->*(listenerSpec.slot) = request.argumentWords[1];
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
    }
    if (viewApi && reference.name == "getOnFocusChangeListener" &&
        reference.prototypeDescriptor == "()Landroid/view/View$OnFocusChangeListener;" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::ObjectReference, view->focusChangeListenerHandle};
        handled = true; return core::Status::ok();
    }
    if (viewApi && reference.name == "hasOnClickListeners" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, view->clickListenerHandle != 0 ? 1u : 0u};
        handled = true; return core::Status::ok();
    }
    if (viewApi && (reference.name == "addOnUnhandledKeyEventListener" ||
                    reference.name == "removeOnUnhandledKeyEventListener") &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnUnhandledKeyEventListener;)V" &&
        request.argumentWords.size() == 2) {
        auto status = validateListener(request.argumentWords[1], "Landroid/view/View$OnUnhandledKeyEventListener;");
        if (!status) return status;
        const auto listener = request.argumentWords[1];
        if (reference.name == "addOnUnhandledKeyEventListener") {
            if (listener != 0 && std::find(view->unhandledKeyListeners.begin(), view->unhandledKeyListeners.end(), listener) == view->unhandledKeyListeners.end())
                view->unhandledKeyListeners.push_back(listener);
        } else {
            std::erase(view->unhandledKeyListeners, listener);
        }
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewApi && reference.name == "setOnReceiveContentListener" &&
        reference.prototypeDescriptor == "([Ljava/lang/String;Landroid/view/OnReceiveContentListener;)V" &&
        request.argumentWords.size() == 3) {
        if (request.argumentWords[1] != 0) {
            const auto* mimeTypes = object(request.argumentWords[1]);
            if (mimeTypes == nullptr || mimeTypes->arrayDescriptor != "[Ljava/lang/String;")
                return invalid("View.setOnReceiveContentListener MIME types are not String[]");
        }
        auto status = validateListener(request.argumentWords[2], "Landroid/view/OnReceiveContentListener;");
        if (!status) return status;
        view->receiveContentMimeTypesHandle = request.argumentWords[1];
        view->receiveContentListenerHandle = request.argumentWords[2];
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }

    if (viewApi && reference.name == "setOnClickListener" &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnClickListener;)V" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle listener = request.argumentWords[1];
        if (listener != 0 && object(listener) == nullptr)
            return invalid("View.setOnClickListener listener handle is invalid");
        view->clickListenerHandle = listener;
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "performClick" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        bool clicked = false;
        auto status = performViewClick(request.argumentWords[0], clicked);
        if (!status) return status;
        result = {DexValueKind::Int32, clicked ? 1u : 0u};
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
    if (viewApi && reference.name == "clearFocus" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        const bool hadFocus = readViewBool("hasFocus", false);
        view->instanceFields["android.view.View:hasFocus"] = {DexValueKind::Int32, 0u};
        view->instanceFields["android.view.View:focused"] = {DexValueKind::Int32, 0u};
        view->instanceFields.erase("android.view.View:drawableState");
        const AndroidObjectHandle listener = view->focusChangeListenerHandle;
        if (hadFocus && listener != 0) {
            const LoadedDex* listenerDex = nullptr;
            DexMethodDefinition callback;
            std::string frameworkClass;
            auto status = resolveVirtualTarget(
                listener, "onFocusChange", "(Landroid/view/View;Z)V",
                listenerDex, callback, frameworkClass);
            if (!status) return status;
            if (listenerDex != nullptr) {
                const DexRegister incoming[] = {listener, request.argumentWords[0], 0u};
                DexResult callbackResult;
                status = executeDefinedMethodInternal(*listenerDex, callback, incoming, 0, callbackResult);
                if (!status) return status;
                if (callbackResult.kind != DexValueKind::Void)
                    return invalid("View.OnFocusChangeListener.onFocusChange returned non-void");
            }
        }
        result.kind = DexValueKind::Void;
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
        AndroidObjectHandle normalizedParams = 0;
        auto normalizeStatus = ensureLayoutParamsForParent(
            request.argumentWords[0], child, normalizedParams);
        if (!normalizeStatus) return normalizeStatus;
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewGroupApi && reference.name == "measureChild" &&
        reference.prototypeDescriptor == "(Landroid/view/View;II)V" &&
        request.argumentWords.size() == 4) {
        auto status = measureChildView(request.argumentWords[0], request.argumentWords[1],
                                       request.argumentWords[2], request.argumentWords[3]);
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "measureChildWithMargins" &&
        reference.prototypeDescriptor == "(Landroid/view/View;IIII)V" &&
        request.argumentWords.size() == 6) {
        auto status = measureChildView(request.argumentWords[0], request.argumentWords[1],
                                       request.argumentWords[2], request.argumentWords[4],
                                       request.argumentWords[3], request.argumentWords[5], true);
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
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
        AndroidObjectHandle normalizedParams = 0;
        auto normalizeStatus = ensureLayoutParamsForParent(
            request.argumentWords[0], child, normalizedParams);
        if (!normalizeStatus) return normalizeStatus;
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
        AndroidObjectHandle params = 0;
        auto status = ensureLayoutParamsForParent(request.argumentWords[0], child, params);
        if (!status) return status;
        view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("ViewGroup.addView receiver became invalid");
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
        const auto parent = view->instanceFields.find("android.view.View:parent");
        if (const char* trace = std::getenv("MOSAIC_ANDROID_LAYOUT_TRACE");
            trace != nullptr && trace[0] != '\0' && trace[0] != '0') {
            const auto* supplied = object(request.argumentWords[1]);
            std::fprintf(stderr,
                         "[android-layout-set] view=%u:%s params=%u:%s parent=%u\n",
                         request.argumentWords[0], view->classDescriptor.c_str(),
                         request.argumentWords[1],
                         supplied != nullptr ? supplied->classDescriptor.c_str() : "null",
                         parent != view->instanceFields.end()
                             ? static_cast<uint32_t>(parent->second.bits) : 0u);
        }
        if (parent != view->instanceFields.end() && parent->second.bits != 0) {
            AndroidObjectHandle normalizedParams = 0;
            auto status = ensureLayoutParamsForParent(
                static_cast<AndroidObjectHandle>(parent->second.bits),
                request.argumentWords[0], normalizedParams);
            if (!status) return status;
        }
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
        auto status = layoutView(request.argumentWords[0],
                                 static_cast<int32_t>(request.argumentWords[1]),
                                 static_cast<int32_t>(request.argumentWords[2]),
                                 static_cast<int32_t>(request.argumentWords[3]),
                                 static_cast<int32_t>(request.argumentWords[4]));
        if (!status) return status;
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

    if ((reference.name == "getPaddingStart" || reference.name == "getPaddingEnd") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const bool rtl = intField("layoutDirection") == 1;
        const bool start = reference.name == "getPaddingStart";
        const std::string_view key = (start != rtl) ? "paddingLeft" : "paddingRight";
        result = {DexValueKind::Int32, static_cast<uint32_t>(intField(key))};
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "setPaddingRelative" &&
        reference.prototypeDescriptor == "(IIII)V" && request.argumentWords.size() == 5) {
        const bool rtl = intField("layoutDirection") == 1;
        setIntField(rtl ? "paddingRight" : "paddingLeft",
                    static_cast<int32_t>(request.argumentWords[1]));
        setIntField("paddingTop", static_cast<int32_t>(request.argumentWords[2]));
        setIntField(rtl ? "paddingLeft" : "paddingRight",
                    static_cast<int32_t>(request.argumentWords[3]));
        setIntField("paddingBottom", static_cast<int32_t>(request.argumentWords[4]));
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "getLayoutDirection" && reference.prototypeDescriptor == "()I" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, static_cast<uint32_t>(intField("layoutDirection"))};
        handled = true; return core::Status::ok();
    }
    if (reference.name == "setLayoutDirection" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        const uint32_t direction = request.argumentWords[1];
        if (direction > 3u) return invalid("View.setLayoutDirection received invalid value");
        setIntField("layoutDirection", static_cast<int32_t>(direction));
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }

    if ((reference.name == "getSuggestedMinimumWidth" ||
         reference.name == "getSuggestedMinimumHeight") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const bool width = reference.name == "getSuggestedMinimumWidth";
        int32_t suggested = intField(width ? "minimumWidth" : "minimumHeight");
        const auto backgroundIt = view->instanceFields.find("android.view.View:background");
        if (backgroundIt != view->instanceFields.end() && backgroundIt->second.bits != 0) {
            const auto* background = object(static_cast<AndroidObjectHandle>(backgroundIt->second.bits));
            if (background != nullptr) {
                const auto key = std::string("android.graphics.drawable.Drawable:") +
                    (width ? "minimumWidth" : "minimumHeight");
                if (const auto found = background->instanceFields.find(key); found != background->instanceFields.end())
                    suggested = std::max(suggested, static_cast<int32_t>(found->second.bits));
            }
        }
        result = {DexValueKind::Int32, static_cast<uint32_t>(std::max(0, suggested))};
        handled = true;
        return core::Status::ok();
    }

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
