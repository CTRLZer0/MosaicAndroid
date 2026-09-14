/* MosaicAndroid execution: java.lang.reflect semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <optional>

namespace mosaic::android {
using namespace execution_detail;
namespace {

std::optional<std::vector<std::string>> parameterDescriptors(std::string_view prototype) {
    if (prototype.empty() || prototype.front() != '(') return std::nullopt;
    std::vector<std::string> out;
    size_t cursor = 1;
    while (cursor < prototype.size() && prototype[cursor] != ')') {
        const size_t start = cursor;
        while (cursor < prototype.size() && prototype[cursor] == '[') ++cursor;
        if (cursor >= prototype.size()) return std::nullopt;
        if (prototype[cursor] == 'L') {
            const size_t end = prototype.find(';', cursor);
            if (end == std::string_view::npos) return std::nullopt;
            cursor = end + 1;
        } else {
            if (std::string_view("ZBCSIJFD").find(prototype[cursor]) == std::string_view::npos)
                return std::nullopt;
            ++cursor;
        }
        out.emplace_back(prototype.substr(start, cursor - start));
    }
    if (cursor >= prototype.size() || prototype[cursor] != ')') return std::nullopt;
    return out;
}

struct FrameworkMethod {
    std::string_view owner;
    std::string_view name;
    std::string_view prototype;
};

constexpr FrameworkMethod kFrameworkMethods[] = {
    {"Landroid/view/View;", "computeFitSystemWindows", "(Landroid/graphics/Rect;Landroid/graphics/Rect;)V"},
    {"Landroid/view/View;", "makeOptionalFitsSystemWindows", "()V"},
};

}  // namespace

core::Status AndroidExecutionContext::dispatchJavaReflectionSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor == "Ljava/lang/Class;" &&
        reference.name == "getMethod" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/String;[Ljava/lang/Class;)Ljava/lang/reflect/Method;" &&
        request.argumentWords.size() == 3) {
        const auto* klass = object(request.argumentWords[0]);
        const auto* name = object(request.argumentWords[1]);
        const auto* params = object(request.argumentWords[2]);
        if (klass == nullptr || klass->kind != AndroidObjectKind::Class)
            return invalid("Class.getMethod receiver is not java.lang.Class");
        if (name == nullptr || name->kind != AndroidObjectKind::String)
            return invalid("Class.getMethod name is not java.lang.String");
        std::vector<std::string> wanted;
        if (request.argumentWords[2] != 0) {
            if (params == nullptr || params->kind != AndroidObjectKind::ObjectArray)
                return invalid("Class.getMethod parameterTypes is not Class[]");
            if (params->arrayDescriptor != "[Ljava/lang/Class;")
                return invalid("Class.getMethod parameterTypes has unexpected descriptor: " + params->arrayDescriptor);
            for (const auto& slot : params->arrayElements) {
                if (slot.kind != DexValueKind::ObjectReference || slot.bits == 0)
                    return invalid("Class.getMethod parameter is null or not Class");
                const auto* parameterClass = object(static_cast<AndroidObjectHandle>(slot.bits));
                if (parameterClass == nullptr || parameterClass->kind != AndroidObjectKind::Class)
                    return invalid("Class.getMethod parameter Class handle is invalid");
                wanted.push_back(parameterClass->stringValue);
            }
        }

        std::string declaringDescriptor;
        std::string prototype;
        uint32_t accessFlags = 0;
        uint64_t methodIndex = UINT64_MAX;
        std::string current = klass->stringValue;
        for (uint32_t depth = 0; depth < 256 && !current.empty() && prototype.empty(); ++depth) {
            const LoadedDex* owner = nullptr;
            DexClassDefinition definition;
            auto status = findAppClass(current, owner, definition);
            if (!status) {
                if (status.code != core::StatusCode::NotFound) return status;
                break;
            }
            std::vector<DexMethodDefinition> methods;
            status = enumerateDexDefinedMethods(owner->bytes, current, methods);
            if (!status) return status;
            for (const auto& method : methods) {
                if (method.name != name->stringValue || (method.accessFlags & 0x0001u) == 0) continue;
                const auto parsed = parameterDescriptors(method.prototypeDescriptor);
                if (parsed && *parsed == wanted) {
                    declaringDescriptor = current;
                    prototype = method.prototypeDescriptor;
                    accessFlags = method.accessFlags;
                    methodIndex = method.methodIndex;
                    break;
                }
            }
            current = definition.superclassDescriptor;
        }
        if (prototype.empty()) {
            for (const auto& method : kFrameworkMethods) {
                if (method.name != name->stringValue) continue;
                const auto parsed = parameterDescriptors(method.prototype);
                if (!parsed || *parsed != wanted) continue;
                bool assignable = false;
                auto status = isDescriptorAssignableFrom(method.owner, klass->stringValue, assignable);
                if (!status) return status;
                if (!assignable) continue;
                declaringDescriptor.assign(method.owner);
                prototype.assign(method.prototype);
                accessFlags = 0x0001u;
                break;
            }
        }
        if (prototype.empty())
            return unsupported("Class.getMethod could not resolve requested public method");

        AndroidObjectHandle declaringClass = 0;
        auto status = classObjectForDescriptor(declaringDescriptor, declaringClass);
        if (!status) return status;
        AndroidObjectHandle reflected = 0;
        status = allocateObject("Ljava/lang/reflect/Method;", reflected);
        if (!status) return status;
        auto* methodInfo = mutableObject(reflected);
        if (methodInfo == nullptr) return invalid("reflect.Method allocation lost state");
        methodInfo->kind = AndroidObjectKind::ReflectMethod;
        methodInfo->stringValue = name->stringValue;
        methodInfo->textValue = prototype;
        methodInfo->intValue = static_cast<int32_t>(accessFlags);
        methodInfo->longValue = methodIndex;
        methodInfo->relatedHandle = declaringClass;
        result = {DexValueKind::ObjectReference, reflected};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Ljava/lang/Class;" &&
        reference.name == "getDeclaredMethod" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/String;[Ljava/lang/Class;)Ljava/lang/reflect/Method;" &&
        request.argumentWords.size() == 3) {
        const auto* klass = object(request.argumentWords[0]);
        const auto* name = object(request.argumentWords[1]);
        const auto* params = object(request.argumentWords[2]);
        if (klass == nullptr || klass->kind != AndroidObjectKind::Class ||
            name == nullptr || name->kind != AndroidObjectKind::String)
            return invalid("Class.getDeclaredMethod class/name arguments are invalid");

        std::vector<std::string> wanted;
        if (request.argumentWords[2] != 0) {
            if (params == nullptr || params->kind != AndroidObjectKind::ObjectArray ||
                params->arrayDescriptor != "[Ljava/lang/Class;")
                return invalid("Class.getDeclaredMethod parameterTypes is not Class[]");
            wanted.reserve(params->arrayElements.size());
            for (const auto& slot : params->arrayElements) {
                if (slot.kind != DexValueKind::ObjectReference || slot.bits == 0)
                    return invalid("Class.getDeclaredMethod parameter is null or not Class");
                const auto* parameterClass = object(static_cast<AndroidObjectHandle>(slot.bits));
                if (parameterClass == nullptr || parameterClass->kind != AndroidObjectKind::Class)
                    return invalid("Class.getDeclaredMethod parameter Class handle is invalid");
                wanted.push_back(parameterClass->stringValue);
            }
        }

        std::string prototype;
        uint32_t accessFlags = 0;
        uint64_t methodIndex = UINT64_MAX;
        std::vector<DexMethodDefinition> methods;
        const LoadedDex* owner = nullptr;
        DexClassDefinition definition;
        auto status = findAppClass(klass->stringValue, owner, definition);
        if (status) {
            status = enumerateDexDefinedMethods(owner->bytes, klass->stringValue, methods);
            if (!status) return status;
            for (const auto& method : methods) {
                if (method.name != name->stringValue) continue;
                const auto parsed = parameterDescriptors(method.prototypeDescriptor);
                if (parsed && *parsed == wanted) {
                    prototype = method.prototypeDescriptor;
                    accessFlags = method.accessFlags;
                    methodIndex = method.methodIndex;
                    break;
                }
            }
        } else if (status.code != core::StatusCode::NotFound) {
            return status;
        }
        if (prototype.empty()) {
            for (const auto& method : kFrameworkMethods) {
                if (method.owner != klass->stringValue || method.name != name->stringValue) continue;
                const auto parsed = parameterDescriptors(method.prototype);
                if (parsed && *parsed == wanted) { prototype = method.prototype; break; }
            }
        }
        if (prototype.empty())
            return unsupported("Class.getDeclaredMethod could not resolve requested method");

        AndroidObjectHandle reflected = 0;
        status = allocateObject("Ljava/lang/reflect/Method;", reflected);
        if (!status) return status;
        auto* methodInfo = mutableObject(reflected);
        if (methodInfo == nullptr) return invalid("reflect.Method allocation lost state");
        methodInfo->kind = AndroidObjectKind::ReflectMethod;
        methodInfo->stringValue = name->stringValue;
        methodInfo->textValue = prototype;
        methodInfo->intValue = static_cast<int32_t>(accessFlags);
        methodInfo->longValue = methodIndex;
        methodInfo->relatedHandle = request.argumentWords[0];
        result = {DexValueKind::ObjectReference, reflected};
        handled = true;
        return core::Status::ok();
    }

    if ((reference.classDescriptor == "Ljava/lang/reflect/Method;" ||
         reference.classDescriptor == "Ljava/lang/reflect/AccessibleObject;") &&
        !request.argumentWords.empty()) {
        auto* reflected = mutableObject(request.argumentWords[0]);
        if (reflected == nullptr || reflected->kind != AndroidObjectKind::ReflectMethod)
            return core::Status::ok();
        if (reference.name == "isAccessible" && reference.prototypeDescriptor == "()Z" &&
            request.argumentWords.size() == 1) {
            const auto it = reflected->instanceFields.find("java.lang.reflect.AccessibleObject:accessible");
            result = {DexValueKind::Int32,
                      it != reflected->instanceFields.end() && it->second.bits != 0 ? 1u : 0u};
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "setAccessible" && reference.prototypeDescriptor == "(Z)V" &&
            request.argumentWords.size() == 2) {
            reflected->instanceFields["java.lang.reflect.AccessibleObject:accessible"] =
                {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
            result.kind = DexValueKind::Void;
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "invoke" &&
            reference.prototypeDescriptor ==
                "(Ljava/lang/Object;[Ljava/lang/Object;)Ljava/lang/Object;" &&
            request.argumentWords.size() == 3) {
            const auto* declaring = object(reflected->relatedHandle);
            const auto* args = request.argumentWords[2] == 0 ? nullptr : object(request.argumentWords[2]);
            if (declaring == nullptr || declaring->kind != AndroidObjectKind::Class)
                return invalid("Method.invoke declaring Class is invalid");
            if (request.argumentWords[2] != 0 &&
                (args == nullptr || args->kind != AndroidObjectKind::ObjectArray ||
                 args->arrayDescriptor != "[Ljava/lang/Object;"))
                return invalid("Method.invoke args is not Object[]");
            if (declaring->stringValue == "Landroid/view/View;" &&
                reflected->stringValue == "computeFitSystemWindows" &&
                reflected->textValue == "(Landroid/graphics/Rect;Landroid/graphics/Rect;)V") {
                if (request.argumentWords[1] == 0 || args == nullptr ||
                    args->arrayElements.size() != 2)
                    return invalid("computeFitSystemWindows reflection arguments are invalid");
                DexMethodReference target;
                target.classDescriptor = declaring->stringValue;
                target.name = reflected->stringValue;
                target.prototypeDescriptor = reflected->textValue;
                DexRegister words[] = {
                    request.argumentWords[1],
                    static_cast<DexRegister>(args->arrayElements[0].bits),
                    static_cast<DexRegister>(args->arrayElements[1].bits),
                };
                DexInvokeRequest proxy{DexInvokeKind::Virtual, 0, request.dexPc, words};
                DexResult ignored;
                auto status = dispatchFramework(target, proxy, ignored);
                if (!status) return status;
                result = {DexValueKind::ObjectReference, 0};
                handled = true;
                return core::Status::ok();
            }
            if (declaring->stringValue == "Landroid/view/View;" &&
                reflected->stringValue == "makeOptionalFitsSystemWindows" &&
                reflected->textValue == "()V") {
                if (args != nullptr && !args->arrayElements.empty())
                    return invalid("makeOptionalFitsSystemWindows expects no reflection arguments");
                DexMethodReference target;
                target.classDescriptor = declaring->stringValue;
                target.name = reflected->stringValue;
                target.prototypeDescriptor = reflected->textValue;
                DexRegister words[] = {request.argumentWords[1]};
                DexInvokeRequest proxy{DexInvokeKind::Virtual, 0, request.dexPc, words};
                DexResult ignored;
                auto status = dispatchFramework(target, proxy, ignored);
                if (!status) return status;
                result = {DexValueKind::ObjectReference, 0};
                handled = true;
                return core::Status::ok();
            }
        }
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
