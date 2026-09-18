/*
 * MosaicAndroid — android.view.ViewTreeObserver semantics.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Source of truth: AOSP frameworks/base/core/java/android/view/ViewTreeObserver.java.
 * The observer belongs to a view, keeps one ordered listener list per callback family and
 * is notified by the layout pass. Mosaic keeps that shape so widgets which schedule work
 * from onGlobalLayout observe the same ordering as on device.
 */
#include <mosaicandroid/execution/AndroidExecution.h>

#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <string>
#include <vector>

namespace mosaic::android {
using namespace execution_detail;

namespace {

constexpr std::string_view kObserver = "Landroid/view/ViewTreeObserver;";
constexpr std::string_view kGlobalLayoutGroup = "globalLayout";
constexpr std::string_view kPreDrawGroup = "preDraw";
constexpr std::string_view kScrollChangedGroup = "scrollChanged";
constexpr std::string_view kWindowFocusGroup = "windowFocus";

struct Registration {
    std::string_view add;
    std::string_view remove;
    std::string_view prototype;
    std::string_view group;
};

constexpr Registration kRegistrations[] = {
    {"addOnGlobalLayoutListener", "removeOnGlobalLayoutListener",
     "(Landroid/view/ViewTreeObserver$OnGlobalLayoutListener;)V", kGlobalLayoutGroup},
    {"addOnPreDrawListener", "removeOnPreDrawListener",
     "(Landroid/view/ViewTreeObserver$OnPreDrawListener;)V", kPreDrawGroup},
    {"addOnScrollChangedListener", "removeOnScrollChangedListener",
     "(Landroid/view/ViewTreeObserver$OnScrollChangedListener;)V", kScrollChangedGroup},
    {"addOnWindowFocusChangeListener", "removeOnWindowFocusChangeListener",
     "(Landroid/view/ViewTreeObserver$OnWindowFocusChangeListener;)V", kWindowFocusGroup},
};

}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidViewTreeObserverSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kObserver) return core::Status::ok();
    handled = true;
    if (request.argumentWords.empty())
        return invalid("ViewTreeObserver receiver is missing");
    auto* observer = mutableObject(request.argumentWords[0]);
    if (observer == nullptr) return invalid("ViewTreeObserver receiver is invalid");

    for (const auto& registration : kRegistrations) {
        const bool add = reference.name == registration.add;
        if (!add && reference.name != registration.remove) continue;
        if (reference.prototypeDescriptor != registration.prototype) continue;
        if (request.argumentWords.size() != 2)
            return invalid("ViewTreeObserver listener registration requires the listener");
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("ViewTreeObserver listener handle is invalid");
        auto& listeners = observer->listenerGroups[std::string(registration.group)];
        if (add) {
            // AndroidX wrappers remove a listener before re-adding it, but duplicates are
            // legal on the platform, so keep every registration.
            listeners.push_back(request.argumentWords[1]);
        } else {
            std::erase(listeners, request.argumentWords[1]);
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.name == "isAlive" && reference.prototypeDescriptor == "()Z") {
        result = {DexValueKind::Int32, 1u};
        return core::Status::ok();
    }
    if (reference.name == "dispatchOnWindowFocusChanged" &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        auto* observerState = mutableObject(request.argumentWords[0]);
        if (observerState == nullptr) return invalid("ViewTreeObserver receiver is invalid");
        const auto found = observerState->listenerGroups.find(std::string(kWindowFocusGroup));
        if (found == observerState->listenerGroups.end() || found->second.empty()) {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        const bool hasFocus = request.argumentWords[1] != 0;
        const std::vector<AndroidObjectHandle> listeners = found->second;
        for (const auto listener : listeners) {
            if (listener == 0 || object(listener) == nullptr) continue;
            const LoadedDex* dex = nullptr;
            DexMethodDefinition method;
            std::string frameworkClass;
            auto status = resolveVirtualTarget(listener, "onWindowFocusChanged", "(Z)V", dex,
                                              method, frameworkClass);
            if (!status) return status;
            DexResult callback;
            if (dex != nullptr) {
                const DexRegister incoming[] = {listener, hasFocus ? 1u : 0u};
                status = executeDefinedMethodInternal(*dex, method, incoming, 0, callback);
            } else {
                DexMethodReference proxy;
                proxy.classDescriptor = frameworkClass.empty()
                                            ? std::string("Ljava/lang/Object;")
                                            : frameworkClass;
                proxy.name = "onWindowFocusChanged";
                proxy.prototypeDescriptor = "(Z)V";
                const DexRegister words[] = {listener, hasFocus ? 1u : 0u};
                const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
                status = dispatchFramework(proxy, proxyRequest, callback);
            }
            if (!status) return status;
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "dispatchOnGlobalLayout" && reference.prototypeDescriptor == "()V") {
        auto status = dispatchViewTreeObserverCallbacks(request.argumentWords[0], kGlobalLayoutGroup,
                                                       "onGlobalLayout", "()V");
        if (!status) return status;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchViewTreeObserverCallbacks(
    AndroidObjectHandle observerHandle, std::string_view group, std::string_view methodName,
    std::string_view prototype) {
    auto* observer = mutableObject(observerHandle);
    if (observer == nullptr) return core::Status::ok();
    const auto found = observer->listenerGroups.find(std::string(group));
    if (found == observer->listenerGroups.end() || found->second.empty()) return core::Status::ok();
    if (observer->intValue != 0) return core::Status::ok();  // already dispatching this observer
    observer->intValue = 1;
    // Snapshot the registrations: listeners routinely remove themselves from inside the
    // callback, and the platform still finishes the current pass.
    const std::vector<AndroidObjectHandle> listeners = found->second;
    for (const auto listener : listeners) {
        if (listener == 0) continue;
        observer = mutableObject(observerHandle);
        if (observer == nullptr) return core::Status::ok();
        const auto current = observer->listenerGroups.find(std::string(group));
        if (current == observer->listenerGroups.end() ||
            std::find(current->second.begin(), current->second.end(), listener) ==
                current->second.end())
            continue;
        const LoadedDex* dex = nullptr;
        DexMethodDefinition method;
        std::string frameworkClass;
        auto status = resolveVirtualTarget(listener, methodName, prototype, dex, method,
                                          frameworkClass);
        if (!status) {
            observer->intValue = 0;
            return status;
        }
        DexResult callback;
        if (dex != nullptr) {
            const DexRegister incoming[] = {listener};
            status = executeDefinedMethodInternal(*dex, method, incoming, 0, callback);
        } else {
            DexMethodReference proxy;
            proxy.classDescriptor = frameworkClass.empty() ? std::string("Ljava/lang/Object;")
                                                           : frameworkClass;
            proxy.name = std::string(methodName);
            proxy.prototypeDescriptor = std::string(prototype);
            const DexRegister words[] = {listener};
            const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
            status = dispatchFramework(proxy, proxyRequest, callback);
        }
        if (!status) {
            observer = mutableObject(observerHandle);
            if (observer != nullptr) observer->intValue = 0;
            return status;
        }
    }
    observer = mutableObject(observerHandle);
    if (observer != nullptr) observer->intValue = 0;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchViewTreeObserverGlobalLayout() {
    if (contentViewHandle_ == 0) return core::Status::ok();
    // A layout pass notifies every observer in the tree, including observers that were
    // registered while an earlier listener was running.
    std::vector<AndroidObjectHandle> pending{contentViewHandle_};
    std::vector<AndroidObjectHandle> visited;
    while (!pending.empty()) {
        const auto currentHandle = pending.back();
        pending.pop_back();
        if (std::find(visited.begin(), visited.end(), currentHandle) != visited.end()) continue;
        visited.push_back(currentHandle);
        const auto* view = object(currentHandle);
        if (view == nullptr) continue;
        const auto observerField = view->instanceFields.find("android.view.View:viewTreeObserver");
        if (observerField != view->instanceFields.end() && observerField->second.bits != 0) {
            auto status = dispatchViewTreeObserverCallbacks(
                static_cast<AndroidObjectHandle>(observerField->second.bits), kGlobalLayoutGroup,
                "onGlobalLayout", "()V");
            if (!status) return status;
        }
        const auto* refreshed = object(currentHandle);
        if (refreshed == nullptr) continue;
        pending.insert(pending.end(), refreshed->children.begin(), refreshed->children.end());
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
