#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;


core::Status AndroidExecutionContext::initializeApplication() {
    if (applicationInitialized_ || applicationInitializing_) return core::Status::ok();
    const std::string descriptor = config_.applicationClassDescriptor.empty()
        ? std::string("Landroid/app/Application;") : config_.applicationClassDescriptor;

    applicationInitializing_ = true;
    auto fail = [&](core::Status status) {
        applicationInitializing_ = false;
        return status;
    };

    auto status = ensureClassInitialized(descriptor);
    if (!status) return fail(status);
    if (applicationHandle_ == 0) {
        status = allocateObject(descriptor, applicationHandle_);
        if (!status) return fail(status);
        status = constructObject(applicationHandle_);
        if (!status) return fail(status);
    }
    auto* app = mutableObject(applicationHandle_);
    if (app == nullptr) return fail(invalid("Android Application allocation lost state"));
    app->kind = AndroidObjectKind::Application;

    const LoadedDex* methodDex = nullptr;
    DexMethodDefinition onCreate;
    std::string current = descriptor;
    for (uint32_t depth = 0; depth < kMaximumHierarchyDepth; ++depth) {
        status = findAppMethod(current, "onCreate", "()V", methodDex, onCreate);
        if (status) break;
        if (status.code != core::StatusCode::NotFound) return fail(status);
        const LoadedDex* classDex = nullptr;
        DexClassDefinition klass;
        status = findAppClass(current, classDex, klass);
        if (!status) {
            if (status.code == core::StatusCode::NotFound) break;
            return fail(status);
        }
        if (klass.superclassDescriptor.empty() ||
            klass.superclassDescriptor == "Landroid/app/Application;" ||
            klass.superclassDescriptor == "Ljava/lang/Object;") {
            methodDex = nullptr;
            break;
        }
        current = klass.superclassDescriptor;
    }

    applicationInitialized_ = true;
    applicationInitializing_ = false;
    if (methodDex != nullptr) {
        const DexRegister incoming[] = {applicationHandle_};
        DexResult result;
        status = executeDefinedMethodInternal(*methodDex, onCreate, incoming, 0, result);
        if (!status) {
            applicationInitialized_ = false;
            return status;
        }
        if (result.kind != DexValueKind::Void) {
            applicationInitialized_ = false;
            return invalid("Android Application.onCreate returned a non-void value");
        }
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidAppSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const bool activity = reference.classDescriptor == "Landroid/app/Activity;";
    const bool application = reference.classDescriptor == "Landroid/app/Application;";
    const bool activityManager = reference.classDescriptor == "Landroid/app/ActivityManager;";
    if (!activity && !application && !activityManager) return core::Status::ok();

    if (activityManager && request.argumentWords.size() == 1) {
        if (reference.name == "isLowRamDevice" && reference.prototypeDescriptor == "()Z") {
            handled = true; result = {DexValueKind::Int32, config_.profile.lowRamDevice ? 1u : 0u};
            return core::Status::ok();
        }
        if ((reference.name == "getMemoryClass" || reference.name == "getLargeMemoryClass") &&
            reference.prototypeDescriptor == "()I") {
            handled = true; result = {DexValueKind::Int32, config_.profile.memoryClassMb};
            return core::Status::ok();
        }
    }

    if ((activity || application) &&
        (reference.name == "registerActivityLifecycleCallbacks" ||
         reference.name == "unregisterActivityLifecycleCallbacks") &&
        reference.prototypeDescriptor ==
            "(Landroid/app/Application$ActivityLifecycleCallbacks;)V" &&
        request.argumentWords.size() == 2) {
        auto* owner = mutableObject(request.argumentWords[0]);
        const AndroidObjectHandle callback = request.argumentWords[1];
        if (owner == nullptr || callback == 0 || object(callback) == nullptr)
            return invalid("ActivityLifecycleCallbacks registration arguments are invalid");
        handled = true;
        if (reference.name == "registerActivityLifecycleCallbacks") {
            if (std::find(owner->lifecycleCallbacks.begin(), owner->lifecycleCallbacks.end(), callback) ==
                owner->lifecycleCallbacks.end())
                owner->lifecycleCallbacks.push_back(callback);
        } else {
            std::erase(owner->lifecycleCallbacks, callback);
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (activity &&
        (reference.name == "onStart" || reference.name == "onResume" ||
         reference.name == "onPause" || reference.name == "onStop" ||
         reference.name == "onRestart" || reference.name == "onDestroy") &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        auto* activityObject = mutableObject(request.argumentWords[0]);
        if (activityObject == nullptr) return invalid("Activity lifecycle receiver is invalid");
        activityObject->instanceFields[std::string("android.app.Activity:lifecycle:") + reference.name] =
            {DexValueKind::Int32, 1u};
        handled = true;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (activity && reference.name == "getLayoutInflater" &&
        reference.prototypeDescriptor == "()Landroid/view/LayoutInflater;" &&
        request.argumentWords.size() == 1) {
        AndroidObjectHandle inflater = 0;
        auto status = layoutInflaterForContext(request.argumentWords[0], inflater);
        if (!status) return status;
        handled = true;
        result = {DexValueKind::ObjectReference, inflater};
        return core::Status::ok();
    }

    const bool startActivity = activity && reference.name == "startActivity" &&
        (reference.prototypeDescriptor == "(Landroid/content/Intent;)V" ||
         reference.prototypeDescriptor == "(Landroid/content/Intent;Landroid/os/Bundle;)V");
    const bool startActivityForResult = activity && reference.name == "startActivityForResult" &&
        (reference.prototypeDescriptor == "(Landroid/content/Intent;I)V" ||
         reference.prototypeDescriptor == "(Landroid/content/Intent;ILandroid/os/Bundle;)V");
    if ((startActivity || startActivityForResult) && request.argumentWords.size() >= 2) {
        auto* activityObject = mutableObject(request.argumentWords[0]);
        const auto* intent = object(request.argumentWords[1]);
        if (activityObject == nullptr) return invalid("Activity launch receiver is invalid");
        if (intent == nullptr || intent->classDescriptor != "Landroid/content/Intent;")
            return invalid("Activity launch requires an Intent");
        activityObject->instanceFields["android.app.Activity:lastStartedActivityIntent"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        activityObject->instanceFields["android.app.Activity:lastStartedActivityRequestCode"] =
            {DexValueKind::Int32, startActivityForResult && request.argumentWords.size() >= 3
                ? request.argumentWords[2] : static_cast<uint32_t>(-1)};
        const size_t optionsIndex = startActivityForResult ? 3u : 2u;
        if (request.argumentWords.size() > optionsIndex) {
            activityObject->instanceFields["android.app.Activity:lastStartedActivityOptions"] =
                {DexValueKind::ObjectReference, request.argumentWords[optionsIndex]};
        } else {
            activityObject->instanceFields.erase("android.app.Activity:lastStartedActivityOptions");
        }
        handled = true;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (activity && reference.name == "getIntent" &&
        reference.prototypeDescriptor == "()Landroid/content/Intent;" &&
        request.argumentWords.size() == 1) {
        auto* activityObject = mutableObject(request.argumentWords[0]);
        if (activityObject == nullptr) return invalid("Activity.getIntent receiver is invalid");
        handled = true;
        constexpr std::string_view key = "android.app.Activity:intent";
        if (auto found = activityObject->instanceFields.find(std::string(key));
            found != activityObject->instanceFields.end() &&
            found->second.kind == DexValueKind::ObjectReference && found->second.bits != 0) {
            result = found->second;
            return core::Status::ok();
        }

        const std::string activityDescriptor = activityObject->classDescriptor;
        AndroidObjectHandle action = 0;
        auto status = internString("android.intent.action.MAIN", action);
        if (!status) return status;
        AndroidObjectHandle component = 0;
        status = allocateObject("Landroid/content/ComponentName;", component);
        if (!status) return status;
        auto* componentState = mutableObject(component);
        if (componentState == nullptr) return invalid("Activity launch ComponentName allocation lost state");
        componentState->stringValue = config_.packageName;
        componentState->textValue = activityDescriptor;

        AndroidObjectHandle intent = 0;
        status = allocateObject("Landroid/content/Intent;", intent);
        if (!status) return status;
        auto* intentState = mutableObject(intent);
        if (intentState == nullptr) return invalid("Activity launch Intent allocation lost state");
        intentState->instanceFields["android.content.Intent:action"] =
            {DexValueKind::ObjectReference, action};
        intentState->instanceFields["android.content.Intent:component"] =
            {DexValueKind::ObjectReference, component};

        activityObject = mutableObject(request.argumentWords[0]);
        if (activityObject == nullptr) return invalid("Activity became invalid while creating launch Intent");
        activityObject->instanceFields[std::string(key)] =
            {DexValueKind::ObjectReference, intent};
        result = {DexValueKind::ObjectReference, intent};
        return core::Status::ok();
    }

    if (activity && reference.name == "setIntent" &&
        reference.prototypeDescriptor == "(Landroid/content/Intent;)V" &&
        request.argumentWords.size() == 2) {
        auto* activityObject = mutableObject(request.argumentWords[0]);
        if (activityObject == nullptr) return invalid("Activity.setIntent receiver is invalid");
        if (request.argumentWords[1] != 0) {
            const auto* intent = object(request.argumentWords[1]);
            if (intent == nullptr || intent->classDescriptor != "Landroid/content/Intent;")
                return invalid("Activity.setIntent requires an Intent");
        }
        activityObject->instanceFields["android.app.Activity:intent"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        handled = true;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (activity && reference.name == "getTitle" &&
        reference.prototypeDescriptor == "()Ljava/lang/CharSequence;" &&
        request.argumentWords.size() == 1) {
        if (object(request.argumentWords[0]) == nullptr)
            return invalid("Activity.getTitle receiver is invalid");
        handled = true;
        AndroidObjectHandle title = 0;
        auto status = internString(config_.activityLabel, title);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, title};
        return core::Status::ok();
    }

    if (activity && reference.name == "getLastNonConfigurationInstance" &&
        reference.prototypeDescriptor == "()Ljava/lang/Object;" &&
        request.argumentWords.size() == 1) {
        const auto* activityObject = object(request.argumentWords[0]);
        if (activityObject == nullptr) return invalid("Activity.getLastNonConfigurationInstance receiver is invalid");
        handled = true;
        result.kind = DexValueKind::ObjectReference;
        const auto found = activityObject->instanceFields.find("android.app.Activity:lastNonConfigurationInstance");
        result.bits = found != activityObject->instanceFields.end() && found->second.kind == DexValueKind::ObjectReference
            ? found->second.bits : 0;
        return core::Status::ok();
    }

    if (activity && reference.name == "getComponentName" &&
        reference.prototypeDescriptor == "()Landroid/content/ComponentName;" &&
        request.argumentWords.size() == 1) {
        auto* activityObject = mutableObject(request.argumentWords[0]);
        if (activityObject == nullptr) return invalid("Activity.getComponentName receiver is invalid");
        handled = true;
        constexpr std::string_view key = "android.app.Activity:componentName";
        if (auto found = activityObject->instanceFields.find(std::string(key));
            found != activityObject->instanceFields.end() && found->second.bits != 0) {
            result = found->second;
            return core::Status::ok();
        }
        AndroidObjectHandle component = 0;
        auto status = allocateObject("Landroid/content/ComponentName;", component);
        if (!status) return status;
        auto* state = mutableObject(component);
        if (state == nullptr) return invalid("Activity ComponentName allocation lost state");
        state->stringValue = config_.packageName;
        state->textValue = activityObject->classDescriptor;
        activityObject->instanceFields[std::string(key)] = {DexValueKind::ObjectReference, component};
        result = {DexValueKind::ObjectReference, component};
        return core::Status::ok();
    }

    if (activity && reference.name == "getOnBackInvokedDispatcher" &&
        reference.prototypeDescriptor == "()Landroid/window/OnBackInvokedDispatcher;" &&
        request.argumentWords.size() == 1) {
        auto* activityObject = mutableObject(request.argumentWords[0]);
        if (activityObject == nullptr) return invalid("Activity.getOnBackInvokedDispatcher receiver is invalid");
        handled = true;
        constexpr std::string_view key = "android.app.Activity:onBackInvokedDispatcher";
        if (auto found = activityObject->instanceFields.find(std::string(key));
            found != activityObject->instanceFields.end() && found->second.bits != 0) {
            result = found->second; return core::Status::ok();
        }
        AndroidObjectHandle dispatcher = 0;
        auto status = allocateObject("Landroid/window/OnBackInvokedDispatcher;", dispatcher);
        if (!status) return status;
        auto* state = mutableObject(dispatcher);
        if (state == nullptr) return invalid("OnBackInvokedDispatcher allocation lost state");
        state->contextHandle = request.argumentWords[0];
        activityObject->instanceFields[std::string(key)] = {DexValueKind::ObjectReference, dispatcher};
        result = {DexValueKind::ObjectReference, dispatcher};
        return core::Status::ok();
    }

    if (activity && reference.name == "getWindow" &&
        reference.prototypeDescriptor == "()Landroid/view/Window;" &&
        request.argumentWords.size() == 1) {
        auto* activityObject = mutableObject(request.argumentWords[0]);
        if (activityObject == nullptr) return invalid("Activity.getWindow receiver is invalid");
        handled = true;
        constexpr std::string_view key = "android.app.Activity:window";
        if (auto found = activityObject->instanceFields.find(std::string(key));
            found != activityObject->instanceFields.end() &&
            found->second.kind == DexValueKind::ObjectReference && found->second.bits != 0) {
            result = found->second;
            return core::Status::ok();
        }
        AndroidObjectHandle window = 0;
        auto status = allocateObject("Landroid/view/Window;", window);
        if (!status) return status;
        auto* state = mutableObject(window);
        if (state == nullptr) return invalid("Activity Window allocation lost state");
        state->contextHandle = request.argumentWords[0];
        state->callbackHandle = request.argumentWords[0];
        if (auto binding = activityWindows_.find(request.argumentWords[0]); binding != activityWindows_.end())
            state->longValue = binding->second.windowID;
        activityObject->instanceFields[std::string(key)] = {DexValueKind::ObjectReference, window};
        result = {DexValueKind::ObjectReference, window};
        return core::Status::ok();
    }

    if (activity && reference.name == "getApplication" &&
        reference.prototypeDescriptor == "()Landroid/app/Application;" &&
        request.argumentWords.size() == 1) {
        auto status = initializeApplication();
        if (!status) return status;
        handled = true;
        result.kind = DexValueKind::ObjectReference;
        result.bits = applicationHandle_;
        return core::Status::ok();
    }
    if (application && reference.name == "onCreate" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        handled = true;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
