#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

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
        handled = false;
        return core::Status::ok();
    }
    if (reference.classDescriptor != "Landroid/view/LayoutInflater;")
        return core::Status::ok();
    handled = true;

    auto validContext = [&](AndroidObjectHandle handle) -> bool {
        if (handle == 0 || object(handle) == nullptr) return false;
        bool assignable = false;
        const auto status = isDescriptorAssignableFrom(
            "Landroid/content/Context;", object(handle)->classDescriptor, assignable);
        return static_cast<bool>(status) && assignable;
    };

    if (reference.name == "from" &&
        reference.prototypeDescriptor == "(Landroid/content/Context;)Landroid/view/LayoutInflater;" &&
        request.argumentWords.size() == 1) {
        const AndroidObjectHandle context = request.argumentWords[0];
        if (!validContext(context)) return invalid("LayoutInflater.from requires a Context");
        if (auto found = layoutInflaterByContext_.find(context); found != layoutInflaterByContext_.end()) {
            result = {DexValueKind::ObjectReference, found->second};
            return core::Status::ok();
        }
        AndroidObjectHandle inflater = 0;
        auto status = allocateObject("Landroid/view/LayoutInflater;", inflater);
        if (!status) return status;
        auto* state = mutableObject(inflater);
        if (state == nullptr) return invalid("LayoutInflater allocation lost state");
        state->contextHandle = context;
        layoutInflaterByContext_.emplace(context, inflater);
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
        if (inflater->factoryHandle != 0)
            return invalid("LayoutInflater.setFactory would throw IllegalStateException");
        inflater->factoryHandle = request.argumentWords[1];
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "setFactory2" &&
        reference.prototypeDescriptor == "(Landroid/view/LayoutInflater$Factory2;)V" &&
        request.argumentWords.size() == 2) {
        if (inflater->factory2Handle != 0)
            return invalid("LayoutInflater.setFactory2 would throw IllegalStateException");
        inflater->factory2Handle = request.argumentWords[1];
        if (inflater->factoryHandle == 0) inflater->factoryHandle = request.argumentWords[1];
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "cloneInContext" &&
        reference.prototypeDescriptor == "(Landroid/content/Context;)Landroid/view/LayoutInflater;" &&
        request.argumentWords.size() == 2) {
        if (!validContext(request.argumentWords[1]))
            return invalid("LayoutInflater.cloneInContext requires a Context");
        AndroidObjectHandle clone = 0;
        auto status = allocateObject("Landroid/view/LayoutInflater;", clone);
        if (!status) return status;
        auto* state = mutableObject(clone);
        if (state == nullptr) return invalid("LayoutInflater clone allocation lost state");
        state->contextHandle = request.argumentWords[1];
        state->factoryHandle = inflater->factoryHandle;
        state->factory2Handle = inflater->factory2Handle;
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
        auto status = inflateLayoutResource(resourceId, inflater->contextHandle, view);
        if (!status) return status;
        if (attach && parent != 0) {
            auto* parentView = mutableObject(parent);
            if (parentView == nullptr || !isViewKind(parentView->kind))
                return invalid("LayoutInflater.inflate root is not a ViewGroup-compatible View");
            parentView->children.push_back(view);
        }
        result = {DexValueKind::ObjectReference, attach && parent != 0 ? parent : view};
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
