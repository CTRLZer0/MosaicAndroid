#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::ensureWindowDecorView(
    AndroidObjectHandle windowHandle, AndroidObjectHandle& decorOut) {
    decorOut = 0;
    auto* window = mutableObject(windowHandle);
    if (window == nullptr || window->classDescriptor != "Landroid/view/Window;")
        return invalid("Window DecorView owner is invalid");
    constexpr std::string_view key = "android.view.Window:decorView";
    if (auto found = window->instanceFields.find(std::string(key));
        found != window->instanceFields.end() &&
        found->second.kind == DexValueKind::ObjectReference && found->second.bits != 0) {
        decorOut = static_cast<AndroidObjectHandle>(found->second.bits);
        return core::Status::ok();
    }
    AndroidObjectHandle decor = 0;
    auto status = allocateObject("Lcom/android/internal/policy/DecorView;", decor);
    if (!status) return status;
    auto* state = mutableObject(decor);
    if (state == nullptr) return invalid("Window DecorView allocation lost state");
    state->kind = AndroidObjectKind::View;
    state->contextHandle = window->contextHandle;
    state->longValue = window->longValue;

    // PhoneWindow installs an initial content parent before AppCompat replaces
    // the decor content. AppCompat relies on this exact android.R.id.content
    // node to migrate pre-existing children into its ContentFrameLayout.
    constexpr uint32_t kAndroidContentId = 0x01020002u;
    AndroidObjectHandle contentParent = 0;
    status = allocateObject("Landroid/widget/FrameLayout;", contentParent);
    if (!status) return status;
    auto* contentState = mutableObject(contentParent);
    if (contentState == nullptr) return invalid("Window content parent allocation lost state");
    contentState->kind = AndroidObjectKind::View;
    contentState->contextHandle = state->contextHandle;
    contentState->viewID = kAndroidContentId;
    state = mutableObject(decor);
    if (state == nullptr) return invalid("Window DecorView became invalid while attaching content parent");
    state->children.push_back(contentParent);

    window = mutableObject(windowHandle);
    if (window == nullptr) return invalid("Window became invalid while creating DecorView");
    window->instanceFields[std::string(key)] = {DexValueKind::ObjectReference, decor};
    window->instanceFields["android.view.Window:contentParent"] =
        {DexValueKind::ObjectReference, contentParent};
    decorOut = decor;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::layoutInflaterForContext(
    AndroidObjectHandle context, AndroidObjectHandle& out) {
    out = 0;
    const auto* contextObject = object(context);
    if (context == 0 || contextObject == nullptr)
        return invalid("LayoutInflater requires a valid Context");
    bool assignable = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/content/Context;", contextObject->classDescriptor, assignable);
    if (!status) return status;
    if (!assignable) return invalid("LayoutInflater requires a Context");
    if (auto found = layoutInflaterByContext_.find(context);
        found != layoutInflaterByContext_.end()) {
        out = found->second;
        return core::Status::ok();
    }
    AndroidObjectHandle inflater = 0;
    status = allocateObject("Landroid/view/LayoutInflater;", inflater);
    if (!status) return status;
    auto* state = mutableObject(inflater);
    if (state == nullptr) return invalid("LayoutInflater allocation lost state");
    state->contextHandle = context;
    layoutInflaterByContext_.emplace(context, inflater);
    out = inflater;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidViewSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor == "Landroid/view/Window;") {
        handled = true;
        if (request.argumentWords.empty()) return invalid("Window receiver is missing");
        auto* window = mutableObject(request.argumentWords[0]);
        if (window == nullptr) return invalid("Window receiver is invalid");
        if (reference.name == "getCallback" &&
            reference.prototypeDescriptor == "()Landroid/view/Window$Callback;") {
            result = {DexValueKind::ObjectReference, window->callbackHandle};
            return core::Status::ok();
        }
        if (reference.name == "getDecorView" &&
            reference.prototypeDescriptor == "()Landroid/view/View;") {
            AndroidObjectHandle decor = 0;
            auto status = ensureWindowDecorView(request.argumentWords[0], decor);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, decor};
            return core::Status::ok();
        }
        const bool setTransition =
            (reference.name == "setEnterTransition" || reference.name == "setExitTransition" ||
             reference.name == "setReenterTransition" || reference.name == "setReturnTransition" ||
             reference.name == "setSharedElementEnterTransition" ||
             reference.name == "setSharedElementExitTransition" ||
             reference.name == "setSharedElementReenterTransition" ||
             reference.name == "setSharedElementReturnTransition") &&
            reference.prototypeDescriptor == "(Landroid/transition/Transition;)V" &&
            request.argumentWords.size() == 2;
        if (setTransition) {
            window->instanceFields[std::string("android.view.Window:") + reference.name] =
                {DexValueKind::ObjectReference, request.argumentWords[1]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        const bool getTransition =
            (reference.name == "getEnterTransition" || reference.name == "getExitTransition" ||
             reference.name == "getReenterTransition" || reference.name == "getReturnTransition" ||
             reference.name == "getSharedElementEnterTransition" ||
             reference.name == "getSharedElementExitTransition" ||
             reference.name == "getSharedElementReenterTransition" ||
             reference.name == "getSharedElementReturnTransition") &&
            reference.prototypeDescriptor == "()Landroid/transition/Transition;" &&
            request.argumentWords.size() == 1;
        if (getTransition) {
            std::string setter = reference.name;
            setter.replace(0, 3, "set");
            const auto found = window->instanceFields.find(std::string("android.view.Window:") + setter);
            result = {DexValueKind::ObjectReference,
                      found == window->instanceFields.end() ? 0u : found->second.bits};
            return core::Status::ok();
        }

        if (reference.name == "setCallback" &&
            reference.prototypeDescriptor == "(Landroid/view/Window$Callback;)V" &&
            request.argumentWords.size() == 2) {
            window->callbackHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.name == "addFlags" || reference.name == "clearFlags") &&
            reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
            const uint32_t mask = request.argumentWords[1];
            if (reference.name == "addFlags") window->intValue |= static_cast<int32_t>(mask);
            else window->intValue &= ~static_cast<int32_t>(mask);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.name == "setNavigationBarColor" || reference.name == "setStatusBarColor") &&
            reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
            const std::string key = reference.name == "setNavigationBarColor"
                ? "android.view.Window:navigationBarColor" : "android.view.Window:statusBarColor";
            window->instanceFields[key] = {DexValueKind::Int32, request.argumentWords[1]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "setBackgroundDrawable" &&
            reference.prototypeDescriptor == "(Landroid/graphics/drawable/Drawable;)V" &&
            request.argumentWords.size() == 2) {
            window->instanceFields["android.view.Window:backgroundDrawable"] =
                {DexValueKind::ObjectReference, request.argumentWords[1]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "setContentView" &&
            reference.prototypeDescriptor == "(Landroid/view/View;)V" &&
            request.argumentWords.size() == 2) {
            const auto* content = object(request.argumentWords[1]);
            if (content == nullptr || !isViewKind(content->kind))
                return invalid("Window.setContentView requires a View");
            AndroidObjectHandle decor = 0;
            auto status = ensureWindowDecorView(request.argumentWords[0], decor);
            if (!status) return status;
            window = mutableObject(request.argumentWords[0]);
            if (window == nullptr) return invalid("Window became invalid during setContentView");
            AndroidObjectHandle contentParent = 0;
            if (auto found = window->instanceFields.find("android.view.Window:contentParent");
                found != window->instanceFields.end() &&
                found->second.kind == DexValueKind::ObjectReference) {
                contentParent = static_cast<AndroidObjectHandle>(found->second.bits);
            }
            auto* parent = mutableObject(contentParent);
            if (parent == nullptr || !isViewKind(parent->kind))
                return invalid("Window content parent is missing or invalid");
            parent->children.clear();
            parent->children.push_back(request.argumentWords[1]);
            window = mutableObject(request.argumentWords[0]);
            if (window == nullptr) return invalid("Window became invalid after updating content parent");
            window->instanceFields["android.view.Window:contentView"] =
                {DexValueKind::ObjectReference, request.argumentWords[1]};
            contentViewHandle_ = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "findViewById" &&
            reference.prototypeDescriptor == "(I)Landroid/view/View;" &&
            request.argumentWords.size() == 2) {
            AndroidObjectHandle decor = 0;
            auto status = ensureWindowDecorView(request.argumentWords[0], decor);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, findViewById(decor, request.argumentWords[1])};
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }
    if (reference.classDescriptor != "Landroid/view/LayoutInflater;")
        return core::Status::ok();
    handled = true;

    if (reference.name == "from" &&
        reference.prototypeDescriptor == "(Landroid/content/Context;)Landroid/view/LayoutInflater;" &&
        request.argumentWords.size() == 1) {
        AndroidObjectHandle inflater = 0;
        auto status = layoutInflaterForContext(request.argumentWords[0], inflater);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, inflater};
        return core::Status::ok();
    }

    if (request.argumentWords.empty()) return invalid("LayoutInflater receiver is missing");
    auto* inflater = mutableObject(request.argumentWords[0]);
    if (inflater == nullptr || inflater->classDescriptor != "Landroid/view/LayoutInflater;")
        return invalid("LayoutInflater receiver is invalid");

    if (reference.name == "getContext" &&
        reference.prototypeDescriptor == "()Landroid/content/Context;") {
        result = {DexValueKind::ObjectReference, inflater->contextHandle};
        return core::Status::ok();
    }
    if (reference.name == "getFactory" &&
        reference.prototypeDescriptor == "()Landroid/view/LayoutInflater$Factory;") {
        result = {DexValueKind::ObjectReference, inflater->factoryHandle};
        return core::Status::ok();
    }
    if (reference.name == "getFactory2" &&
        reference.prototypeDescriptor == "()Landroid/view/LayoutInflater$Factory2;") {
        result = {DexValueKind::ObjectReference, inflater->factory2Handle};
        return core::Status::ok();
    }
    if (reference.name == "setFactory" &&
        reference.prototypeDescriptor == "(Landroid/view/LayoutInflater$Factory;)V" &&
        request.argumentWords.size() == 2) {
        if (inflater->factorySet)
            return invalid("LayoutInflater.setFactory would throw IllegalStateException");
        if (request.argumentWords[1] == 0)
            return invalid("LayoutInflater.setFactory would throw NullPointerException");
        inflater->factorySet = true;
        inflater->factoryHandle = request.argumentWords[1];
        inflater->factory2Chain.insert(inflater->factory2Chain.begin(), request.argumentWords[1]);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "setFactory2" &&
        reference.prototypeDescriptor == "(Landroid/view/LayoutInflater$Factory2;)V" &&
        request.argumentWords.size() == 2) {
        if (inflater->factorySet)
            return invalid("LayoutInflater.setFactory2 would throw IllegalStateException");
        if (request.argumentWords[1] == 0)
            return invalid("LayoutInflater.setFactory2 would throw NullPointerException");
        inflater->factorySet = true;
        inflater->factoryHandle = request.argumentWords[1];
        inflater->factory2Handle = request.argumentWords[1];
        inflater->factory2Chain.insert(inflater->factory2Chain.begin(), request.argumentWords[1]);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "setPrivateFactory" &&
        reference.prototypeDescriptor == "(Landroid/view/LayoutInflater$Factory2;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] == 0)
            return invalid("LayoutInflater.setPrivateFactory requires a non-null factory");
        inflater->privateFactoryHandle = request.argumentWords[1];
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.name == "cloneInContext" &&
        reference.prototypeDescriptor == "(Landroid/content/Context;)Landroid/view/LayoutInflater;" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle context = request.argumentWords[1];
        const auto* contextObject = object(context);
        if (context == 0 || contextObject == nullptr)
            return invalid("LayoutInflater.cloneInContext requires a Context");
        bool assignable = false;
        auto status = isDescriptorAssignableFrom(
            "Landroid/content/Context;", contextObject->classDescriptor, assignable);
        if (!status) return status;
        if (!assignable) return invalid("LayoutInflater.cloneInContext requires a Context");

        const AndroidObjectHandle factory = inflater->factoryHandle;
        const AndroidObjectHandle factory2 = inflater->factory2Handle;
        const AndroidObjectHandle privateFactory = inflater->privateFactoryHandle;
        const auto factory2Chain = inflater->factory2Chain;
        AndroidObjectHandle clone = 0;
        status = allocateObject("Landroid/view/LayoutInflater;", clone);
        if (!status) return status;
        auto* state = mutableObject(clone);
        if (state == nullptr) return invalid("LayoutInflater clone allocation lost state");
        state->contextHandle = context;
        state->factoryHandle = factory;
        state->factory2Handle = factory2;
        state->privateFactoryHandle = privateFactory;
        state->factory2Chain = factory2Chain;
        // AOSP's copy constructor intentionally does not copy mFactorySet.
        // A clone may inherit factories and still accept one setFactory* call,
        // which merges the new factory in front of the inherited chain.
        state->factorySet = false;
        result = {DexValueKind::ObjectReference, clone};
        return core::Status::ok();
    }

    const bool inflate2 = reference.name == "inflate" &&
        reference.prototypeDescriptor == "(ILandroid/view/ViewGroup;)Landroid/view/View;" &&
        request.argumentWords.size() == 3;
    const bool inflate3 = reference.name == "inflate" &&
        reference.prototypeDescriptor == "(ILandroid/view/ViewGroup;Z)Landroid/view/View;" &&
        request.argumentWords.size() == 4;
    if (inflate2 || inflate3) {
        const uint32_t resourceId = request.argumentWords[1];
        const AndroidObjectHandle parent = request.argumentWords[2];
        const bool attach = inflate3 ? request.argumentWords[3] != 0 : parent != 0;
        AndroidObjectHandle view = 0;
        auto status = inflateLayoutResourceForParent(
            resourceId, inflater->contextHandle, parent, attach, view);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, view};
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
