#include "../../../../core/AndroidExecutionInternal.h"

#include <string>
#include <string_view>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kPackageManager = "Landroid/content/pm/PackageManager;";
constexpr std::string_view kIntent = "Landroid/content/Intent;";
constexpr std::string_view kComponent = "Landroid/content/ComponentName;";
constexpr std::string_view kActionField = "android.content.Intent:action";
constexpr std::string_view kDataField = "android.content.Intent:data";
constexpr std::string_view kPackageField = "android.content.Intent:package";
constexpr std::string_view kComponentField = "android.content.Intent:component";

std::string uriScheme(std::string_view encoded) {
    const auto colon = encoded.find(':');
    if (colon == std::string_view::npos) return {};
    return std::string(encoded.substr(0, colon));
}
}  // namespace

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
            auto status = allocateObject(kPackageManager, packageManagerHandle_);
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

    if (reference.classDescriptor != kPackageManager || request.argumentWords.empty())
        return core::Status::ok();
    const auto* managerObject = object(request.argumentWords[0]);
    if (managerObject == nullptr || managerObject->classDescriptor != kPackageManager)
        return invalid("PackageManager receiver is invalid");

    auto componentStateKey = [](const AndroidObjectInfo& component) {
        return std::string("android.content.pm.PackageManager:componentState:") +
               component.stringValue + "/" + component.textValue;
    };
    auto componentEnabled = [&](const AndroidObjectInfo& component) {
        const auto* manager = object(request.argumentWords[0]);
        if (manager == nullptr) return false;
        const auto found = manager->instanceFields.find(componentStateKey(component));
        if (found == manager->instanceFields.end()) return true;
        const int32_t state = static_cast<int32_t>(found->second.bits);
        return state == 0 || state == 1;
    };

    auto readString = [&](AndroidObjectHandle handle, std::string& out) -> core::Status {
        const auto* value = object(handle);
        if (value == nullptr || value->kind != AndroidObjectKind::String)
            return invalid("PackageManager String argument is invalid");
        out = value->stringValue;
        return core::Status::ok();
    };
    auto makeApplicationInfo = [&](std::string package, AndroidObjectHandle& out) -> core::Status {
        AndroidObjectHandle packageString = 0;
        auto status = internString(package, packageString);
        if (!status) return status;
        AndroidObjectHandle classString = 0;
        status = internString(config_.applicationClassDescriptor, classString);
        if (!status) return status;
        status = allocateObject("Landroid/content/pm/ApplicationInfo;", out);
        if (!status) return status;
        auto* info = mutableObject(out);
        if (info == nullptr) return invalid("PackageManager ApplicationInfo allocation lost state");
        info->stringValue = std::move(package);
        info->textValue = config_.applicationClassDescriptor;
        info->instanceFields["Landroid/content/pm/PackageItemInfo;->packageName:Ljava/lang/String;"] =
            {DexValueKind::ObjectReference, packageString};
        info->instanceFields["Landroid/content/pm/PackageItemInfo;->name:Ljava/lang/String;"] =
            {DexValueKind::ObjectReference, classString};
        info->instanceFields["Landroid/content/pm/ApplicationInfo;->packageName:Ljava/lang/String;"] =
            {DexValueKind::ObjectReference, packageString};
        return core::Status::ok();
    };
    auto makeActivityInfo = [&](std::string package, std::string className,
                                AndroidObjectHandle& out) -> core::Status {
        AndroidObjectHandle packageString = 0;
        auto status = internString(package, packageString);
        if (!status) return status;
        AndroidObjectHandle nameString = 0;
        status = internString(className, nameString);
        if (!status) return status;
        AndroidObjectHandle application = 0;
        status = makeApplicationInfo(package, application);
        if (!status) return status;
        status = allocateObject("Landroid/content/pm/ActivityInfo;", out);
        if (!status) return status;
        auto* info = mutableObject(out);
        if (info == nullptr) return invalid("PackageManager ActivityInfo allocation lost state");
        info->stringValue = std::move(package);
        info->textValue = std::move(className);
        info->instanceFields["Landroid/content/pm/ActivityInfo;->configChanges:I"] =
            {DexValueKind::Int32, config_.activityConfigChanges};
        info->instanceFields["Landroid/content/pm/PackageItemInfo;->packageName:Ljava/lang/String;"] =
            {DexValueKind::ObjectReference, packageString};
        info->instanceFields["Landroid/content/pm/PackageItemInfo;->name:Ljava/lang/String;"] =
            {DexValueKind::ObjectReference, nameString};
        info->instanceFields["Landroid/content/pm/ComponentInfo;->applicationInfo:Landroid/content/pm/ApplicationInfo;"] =
            {DexValueKind::ObjectReference, application};
        return core::Status::ok();
    };
    auto makeResolveInfo = [&](std::string package, std::string className,
                               AndroidObjectHandle& out) -> core::Status {
        AndroidObjectHandle activityInfo = 0;
        auto status = makeActivityInfo(std::move(package), std::move(className), activityInfo);
        if (!status) return status;
        status = allocateObject("Landroid/content/pm/ResolveInfo;", out);
        if (!status) return status;
        auto* resolve = mutableObject(out);
        if (resolve == nullptr) return invalid("PackageManager ResolveInfo allocation lost state");
        resolve->relatedHandle = activityInfo;
        resolve->instanceFields["Landroid/content/pm/ResolveInfo;->activityInfo:Landroid/content/pm/ActivityInfo;"] =
            {DexValueKind::ObjectReference, activityInfo};
        return core::Status::ok();
    };
    auto resolveIntent = [&](AndroidObjectHandle intentHandle,
                             AndroidObjectHandle& resolveOut) -> core::Status {
        resolveOut = 0;
        const auto* intent = object(intentHandle);
        if (intent == nullptr || intent->classDescriptor != kIntent)
            return invalid("PackageManager intent argument is invalid");
        auto getObjectField = [&](std::string_view key) -> AndroidObjectHandle {
            const auto found = intent->instanceFields.find(std::string(key));
            return found != intent->instanceFields.end() &&
                   found->second.kind == DexValueKind::ObjectReference
                ? static_cast<AndroidObjectHandle>(found->second.bits) : 0;
        };

        const AndroidObjectHandle componentHandle = getObjectField(kComponentField);
        if (componentHandle != 0) {
            const auto* component = object(componentHandle);
            if (component == nullptr || component->classDescriptor != kComponent)
                return invalid("PackageManager intent component is invalid");
            if (component->stringValue != config_.packageName) return core::Status::ok();
            if (!componentEnabled(*component)) return core::Status::ok();
            const LoadedDex* owner = nullptr;
            DexClassDefinition definition;
            auto status = findAppClass(component->textValue, owner, definition);
            if (!status) {
                if (status.code == core::StatusCode::NotFound) return core::Status::ok();
                return status;
            }
            return makeResolveInfo(config_.packageName, component->textValue, resolveOut);
        }

        const AndroidObjectHandle packageHandle = getObjectField(kPackageField);
        if (packageHandle != 0) {
            const auto* package = object(packageHandle);
            if (package == nullptr || package->kind != AndroidObjectKind::String)
                return invalid("PackageManager intent package is invalid");
            if (package->stringValue != config_.packageName) return core::Status::ok();
        }

        std::string action;
        const AndroidObjectHandle actionHandle = getObjectField(kActionField);
        if (actionHandle != 0) {
            const auto* actionObject = object(actionHandle);
            if (actionObject == nullptr || actionObject->kind != AndroidObjectKind::String)
                return invalid("PackageManager intent action is invalid");
            action = actionObject->stringValue;
        }
        std::string scheme;
        const AndroidObjectHandle dataHandle = getObjectField(kDataField);
        if (dataHandle != 0) {
            const auto* data = object(dataHandle);
            if (data == nullptr || data->classDescriptor != "Landroid/net/Uri;")
                return invalid("PackageManager intent data is invalid");
            scheme = uriScheme(data->stringValue);
        }

        if (action == "android.intent.action.VIEW") {
            if (scheme == "market")
                return makeResolveInfo("com.android.vending", "Lcom/android/vending/AssetBrowserActivity;", resolveOut);
            if (scheme == "http" || scheme == "https")
                return makeResolveInfo("com.mosaic.browser", "Lcom/mosaic/browser/HostBrowserActivity;", resolveOut);
            if (scheme == "mailto" || scheme == "tel" || scheme == "geo")
                return makeResolveInfo("com.mosaic.hostresolver", "Lcom/mosaic/host/ExternalIntentActivity;", resolveOut);
        }
        if (action == "android.intent.action.SEND" || action == "android.intent.action.SENDTO")
            return makeResolveInfo("com.mosaic.hostresolver", "Lcom/mosaic/host/ExternalIntentActivity;", resolveOut);
        return core::Status::ok();
    };
    auto makeResolveList = [&](AndroidObjectHandle intentHandle, AndroidObjectHandle& out) -> core::Status {
        AndroidObjectHandle resolved = 0;
        auto status = resolveIntent(intentHandle, resolved);
        if (!status) return status;
        status = allocateObject("Ljava/util/ArrayList;", out);
        if (!status) return status;
        if (resolved != 0) {
            auto* list = mutableObject(out);
            if (list == nullptr) return invalid("PackageManager result list lost state");
            list->objectList.push_back(resolved);
        }
        return core::Status::ok();
    };

    if (reference.name == "setComponentEnabledSetting" &&
        reference.prototypeDescriptor == "(Landroid/content/ComponentName;II)V" &&
        request.argumentWords.size() == 4) {
        const auto* component = object(request.argumentWords[1]);
        if (component == nullptr || component->classDescriptor != kComponent)
            return invalid("PackageManager.setComponentEnabledSetting component is invalid");
        const int32_t state = static_cast<int32_t>(request.argumentWords[2]);
        if (state < 0 || state > 4)
            return invalid("PackageManager.setComponentEnabledSetting state is invalid");
        const std::string key = componentStateKey(*component);
        auto* manager = mutableObject(request.argumentWords[0]);
        if (manager == nullptr) return invalid("PackageManager receiver became invalid");
        manager->instanceFields[key] = {DexValueKind::Int32, static_cast<uint32_t>(state)};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "getComponentEnabledSetting" &&
        reference.prototypeDescriptor == "(Landroid/content/ComponentName;)I" &&
        request.argumentWords.size() == 2) {
        const auto* component = object(request.argumentWords[1]);
        if (component == nullptr || component->classDescriptor != kComponent)
            return invalid("PackageManager.getComponentEnabledSetting component is invalid");
        const std::string key = componentStateKey(*component);
        const auto* manager = object(request.argumentWords[0]);
        if (manager == nullptr) return invalid("PackageManager receiver became invalid");
        const auto found = manager->instanceFields.find(key);
        result = {DexValueKind::Int32, found == manager->instanceFields.end() ? 0u :
                  static_cast<uint32_t>(found->second.bits)};
        handled = true;
        return core::Status::ok();
    }

    if (reference.name == "queryIntentActivities" &&
        reference.prototypeDescriptor == "(Landroid/content/Intent;I)Ljava/util/List;" &&
        request.argumentWords.size() == 3) {
        AndroidObjectHandle list = 0;
        auto status = makeResolveList(request.argumentWords[1], list);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, list};
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "resolveActivity" &&
        reference.prototypeDescriptor == "(Landroid/content/Intent;I)Landroid/content/pm/ResolveInfo;" &&
        request.argumentWords.size() == 3) {
        AndroidObjectHandle resolved = 0;
        auto status = resolveIntent(request.argumentWords[1], resolved);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, resolved};
        handled = true;
        return core::Status::ok();
    }

    if (reference.name == "getActivityInfo" &&
        reference.prototypeDescriptor == "(Landroid/content/ComponentName;I)Landroid/content/pm/ActivityInfo;" &&
        request.argumentWords.size() == 3) {
        const auto* component = object(request.argumentWords[1]);
        if (component == nullptr || component->classDescriptor != kComponent)
            return invalid("PackageManager.getActivityInfo component is invalid");
        if (component->stringValue != config_.packageName)
            return core::Status::error(core::StatusCode::NotFound,
                                       "PackageManager component package is not installed");
        const LoadedDex* owner = nullptr;
        DexClassDefinition definition;
        auto status = findAppClass(component->textValue, owner, definition);
        if (!status) return status;
        AndroidObjectHandle info = 0;
        status = makeActivityInfo(config_.packageName, component->textValue, info);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, info};
        handled = true;
        return core::Status::ok();
    }

    if ((reference.name == "getPackageInfo" &&
         reference.prototypeDescriptor == "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;") &&
        request.argumentWords.size() == 3) {
        std::string package;
        auto status = readString(request.argumentWords[1], package);
        if (!status) return status;
        if (package != config_.packageName)
            return core::Status::error(core::StatusCode::NotFound, "PackageManager package is not installed");
        AndroidObjectHandle packageString = 0;
        status = internString(package, packageString); if (!status) return status;
        AndroidObjectHandle application = 0;
        status = makeApplicationInfo(package, application); if (!status) return status;
        AndroidObjectHandle info = 0;
        status = allocateObject("Landroid/content/pm/PackageInfo;", info); if (!status) return status;
        auto* state = mutableObject(info); if (state == nullptr) return invalid("PackageInfo allocation lost state");
        state->stringValue = package;
        state->instanceFields["Landroid/content/pm/PackageInfo;->packageName:Ljava/lang/String;"] = {DexValueKind::ObjectReference, packageString};
        state->instanceFields["Landroid/content/pm/PackageInfo;->applicationInfo:Landroid/content/pm/ApplicationInfo;"] = {DexValueKind::ObjectReference, application};
        result = {DexValueKind::ObjectReference, info}; handled = true; return core::Status::ok();
    }
    if (reference.name == "getApplicationInfo" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;I)Landroid/content/pm/ApplicationInfo;" &&
        request.argumentWords.size() == 3) {
        std::string package;
        auto status = readString(request.argumentWords[1], package); if (!status) return status;
        if (package != config_.packageName)
            return core::Status::error(core::StatusCode::NotFound, "PackageManager application is not installed");
        AndroidObjectHandle info = 0; status = makeApplicationInfo(package, info); if (!status) return status;
        result = {DexValueKind::ObjectReference, info}; handled = true; return core::Status::ok();
    }
    if (reference.name == "getApplicationLabel" &&
        reference.prototypeDescriptor == "(Landroid/content/pm/ApplicationInfo;)Ljava/lang/CharSequence;" &&
        request.argumentWords.size() == 2) {
        const auto* info = object(request.argumentWords[1]);
        if (info == nullptr || info->classDescriptor != "Landroid/content/pm/ApplicationInfo;")
            return invalid("PackageManager.getApplicationLabel requires ApplicationInfo");
        AndroidObjectHandle label = 0;
        auto status = internString(config_.activityLabel.empty() ? config_.packageName : config_.activityLabel, label);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, label}; handled = true; return core::Status::ok();
    }
    if (reference.name == "checkPermission" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;)I" &&
        request.argumentWords.size() == 3) {
        std::string package;
        auto status = readString(request.argumentWords[2], package); if (!status) return status;
        result = {DexValueKind::Int32, package == config_.packageName ? 0u : static_cast<uint32_t>(-1)};
        handled = true; return core::Status::ok();
    }
    if (reference.name == "getInstallerPackageName" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/String;" &&
        request.argumentWords.size() == 2) {
        std::string package;
        auto status = readString(request.argumentWords[1], package); if (!status) return status;
        if (package != config_.packageName)
            return core::Status::error(core::StatusCode::NotFound, "PackageManager package is not installed");
        result = {DexValueKind::ObjectReference, 0}; handled = true; return core::Status::ok();
    }
    if (reference.name == "canRequestPackageInstalls" && reference.prototypeDescriptor == "()Z") {
        result = {DexValueKind::Int32, 0}; handled = true; return core::Status::ok();
    }

    return core::Status::ok();
}

}  // namespace mosaic::android
