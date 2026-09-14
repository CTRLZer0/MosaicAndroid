#include "../../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchAndroidPackageSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;

    if (reference.name == "getPackageManager" &&
        reference.prototypeDescriptor == "()Landroid/content/pm/PackageManager;" &&
        request.argumentWords.size() == 1) {
        handled = true;
        if (request.argumentWords[0] == 0)
            return invalid("Context.getPackageManager receiver is null");
        if (packageManagerHandle_ == 0) {
            auto status = allocateObject("Landroid/content/pm/PackageManager;",
                                         packageManagerHandle_);
            if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, packageManagerHandle_};
        return core::Status::ok();
    }
    if (reference.name == "getPackageName" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;" &&
        request.argumentWords.size() == 1) {
        handled = true;
        AndroidObjectHandle packageName = 0;
        auto status = internString(config_.packageName, packageName);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, packageName};
        return core::Status::ok();
    }

    if (reference.classDescriptor != "Landroid/content/pm/PackageManager;" ||
        request.argumentWords.empty()) {
        return core::Status::ok();
    }

    if (reference.name == "getActivityInfo" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/ComponentName;I)Landroid/content/pm/ActivityInfo;" &&
        request.argumentWords.size() == 3) {
        handled = true;
        const auto* component = object(request.argumentWords[1]);
        if (component == nullptr ||
            component->classDescriptor != "Landroid/content/ComponentName;") {
            return invalid("PackageManager.getActivityInfo component is invalid");
        }
        if (component->stringValue != config_.packageName) {
            return core::Status::error(core::StatusCode::NotFound,
                                       "PackageManager component package is not installed");
        }
        const LoadedDex* owner = nullptr;
        DexClassDefinition definition;
        auto status = findAppClass(component->textValue, owner, definition);
        if (!status) return status;

        if (launcherActivityInfoHandle_ == 0) {
            status = allocateObject("Landroid/content/pm/ActivityInfo;",
                                    launcherActivityInfoHandle_);
            if (!status) return status;
        }
        auto* info = mutableObject(launcherActivityInfoHandle_);
        if (info == nullptr)
            return invalid("PackageManager ActivityInfo allocation lost state");
        info->stringValue = config_.packageName;
        info->textValue = component->textValue;
        info->instanceFields["Landroid/content/pm/ActivityInfo;->configChanges:I"] =
            {DexValueKind::Int32, config_.activityConfigChanges};
        result = {DexValueKind::ObjectReference, launcherActivityInfoHandle_};
        return core::Status::ok();
    }

    return core::Status::ok();
}

}  // namespace mosaic::android
