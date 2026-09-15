#include "../../../core/AndroidExecutionInternal.h"

#include <string>
#include <string_view>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kComponent = "Landroid/content/ComponentName;";

std::string shortClassName(std::string_view packageName, std::string_view className) {
    if (!packageName.empty() && className.starts_with(packageName) &&
        className.size() > packageName.size() && className[packageName.size()] == '.')
        return "." + std::string(className.substr(packageName.size() + 1));
    return std::string(className);
}

int32_t javaStringHash(std::string_view value) {
    uint32_t hash = 0;
    for (unsigned char c : value) hash = hash * 31u + c;
    return static_cast<int32_t>(hash);
}
}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidComponentNameSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kComponent) return core::Status::ok();

    if (reference.name == "unflattenFromString" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)Landroid/content/ComponentName;" &&
        request.argumentWords.size() == 1) {
        const auto* text = object(request.argumentWords[0]);
        if (text == nullptr || text->kind != AndroidObjectKind::String)
            return invalid("ComponentName.unflattenFromString requires a String");
        const auto slash = text->stringValue.find('/');
        handled = true;
        if (slash == std::string::npos || slash == 0 || slash + 1 >= text->stringValue.size()) {
            result = {DexValueKind::ObjectReference, 0};
            return core::Status::ok();
        }
        std::string packageName = text->stringValue.substr(0, slash);
        std::string className = text->stringValue.substr(slash + 1);
        if (!className.empty() && className.front() == '.') className = packageName + className;
        AndroidObjectHandle component = 0;
        auto status = allocateObject(kComponent, component);
        if (!status) return status;
        auto* state = mutableObject(component);
        if (state == nullptr) return invalid("ComponentName allocation lost state");
        state->stringValue = std::move(packageName);
        state->textValue = std::move(className);
        result = {DexValueKind::ObjectReference, component};
        return core::Status::ok();
    }

    if (request.argumentWords.empty()) return core::Status::ok();
    const auto* component = object(request.argumentWords[0]);
    if (component == nullptr || component->classDescriptor != kComponent)
        return invalid("ComponentName receiver is invalid");

    auto stringResult = [&](std::string value) -> core::Status {
        AndroidObjectHandle text = 0;
        auto status = internString(std::move(value), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        handled = true;
        return core::Status::ok();
    };

    if (reference.name == "getPackageName" && reference.prototypeDescriptor == "()Ljava/lang/String;")
        return stringResult(component->stringValue);
    if (reference.name == "getClassName" && reference.prototypeDescriptor == "()Ljava/lang/String;")
        return stringResult(component->textValue);
    if (reference.name == "getShortClassName" && reference.prototypeDescriptor == "()Ljava/lang/String;")
        return stringResult(shortClassName(component->stringValue, component->textValue));
    if ((reference.name == "flattenToString" || reference.name == "flattenToShortString") &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
        const std::string klass = reference.name == "flattenToShortString"
            ? shortClassName(component->stringValue, component->textValue) : component->textValue;
        return stringResult(component->stringValue + "/" + klass);
    }
    if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;")
        return stringResult("ComponentInfo{" + component->stringValue + "/" + component->textValue + "}");
    if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
        const uint32_t packageHash = static_cast<uint32_t>(javaStringHash(component->stringValue));
        const uint32_t classHash = static_cast<uint32_t>(javaStringHash(component->textValue));
        result = {DexValueKind::Int32, packageHash + classHash};
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
        const auto* other = object(request.argumentWords[1]);
        const bool equal = other != nullptr && other->classDescriptor == kComponent &&
            other->stringValue == component->stringValue && other->textValue == component->textValue;
        result = {DexValueKind::Int32, equal ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }

    return core::Status::ok();
}

}  // namespace mosaic::android
