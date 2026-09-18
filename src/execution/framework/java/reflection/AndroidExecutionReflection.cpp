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

    auto makeReflectedField = [&](const DexFieldDefinition& field,
                                  AndroidObjectHandle declaringClass,
                                  AndroidObjectHandle& out) -> core::Status {
        auto status = allocateObject("Ljava/lang/reflect/Field;", out);
        if (!status) return status;
        auto* reflected = mutableObject(out);
        if (reflected == nullptr) return invalid("reflect.Field allocation lost state");
        reflected->kind = AndroidObjectKind::ReflectField;
        reflected->stringValue = field.name;
        reflected->textValue = field.typeDescriptor;
        reflected->intValue = static_cast<int32_t>(field.accessFlags);
        reflected->longValue = field.fieldIndex;
        reflected->relatedHandle = declaringClass;
        return core::Status::ok();
    };

    if (reference.classDescriptor == "Ljava/lang/Class;" &&
        (reference.name == "getDeclaredField" || reference.name == "getField") &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/reflect/Field;" &&
        request.argumentWords.size() == 2) {
        const auto* klassObject = object(request.argumentWords[0]);
        const auto* nameObject = object(request.argumentWords[1]);
        if (klassObject == nullptr || klassObject->kind != AndroidObjectKind::Class ||
            nameObject == nullptr || nameObject->kind != AndroidObjectKind::String)
            return invalid("Class field lookup requires Class and String arguments");
        const std::string classDescriptor = klassObject->stringValue;
        const std::string fieldName = nameObject->stringValue;

        DexFieldDefinition field;
        AndroidObjectHandle declaringClass = request.argumentWords[0];
        std::string current = classDescriptor;
        bool found = false;
        for (uint32_t depth = 0; depth < kMaximumHierarchyDepth && !current.empty(); ++depth) {
            const LoadedDex* owner = nullptr;
            DexClassDefinition definition;
            auto status = findAppClass(current, owner, definition);
            if (!status) {
                if (status.code != core::StatusCode::NotFound) return status;
                break;
            }
            status = findDexDefinedField(owner->bytes, current, fieldName, field);
            if (status) {
                if (reference.name == "getDeclaredField" || (field.accessFlags & 0x0001u) != 0) {
                    if (current != classDescriptor) {
                        status = classObjectForDescriptor(current, declaringClass);
                        if (!status) return status;
                    }
                    found = true;
                    break;
                }
            } else if (status.code != core::StatusCode::NotFound) {
                return status;
            }
            if (reference.name == "getDeclaredField") break;
            current = definition.superclassDescriptor;
        }
        if (!found) return unsupported("Class field lookup could not resolve requested field");

        AndroidObjectHandle reflected = 0;
        auto status = makeReflectedField(field, declaringClass, reflected);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, reflected};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Ljava/lang/Class;" &&
        (reference.name == "getDeclaredFields" || reference.name == "getFields") &&
        reference.prototypeDescriptor == "()[Ljava/lang/reflect/Field;" &&
        request.argumentWords.size() == 1) {
        const auto* klassObject = object(request.argumentWords[0]);
        if (klassObject == nullptr || klassObject->kind != AndroidObjectKind::Class)
            return invalid("Class field enumeration receiver is invalid");
        const std::string rootDescriptor = klassObject->stringValue;

        struct PendingField { DexFieldDefinition field; std::string owner; };
        std::vector<PendingField> pending;
        std::string current = rootDescriptor;
        for (uint32_t depth = 0; depth < kMaximumHierarchyDepth && !current.empty(); ++depth) {
            const LoadedDex* ownerDex = nullptr;
            DexClassDefinition definition;
            auto status = findAppClass(current, ownerDex, definition);
            if (!status) {
                if (status.code != core::StatusCode::NotFound) return status;
                break;
            }
            std::vector<DexFieldDefinition> fields;
            status = enumerateDexDefinedFields(ownerDex->bytes, current, fields);
            if (!status) return status;
            for (auto& field : fields) {
                if (reference.name == "getFields" && (field.accessFlags & 0x0001u) == 0) continue;
                pending.push_back({std::move(field), current});
            }
            if (reference.name == "getDeclaredFields") break;
            current = definition.superclassDescriptor;
        }

        AndroidObjectHandle array = 0;
        auto status = allocateObject("[Ljava/lang/reflect/Field;", array);
        if (!status) return status;
        auto* arrayInfo = mutableObject(array);
        if (arrayInfo == nullptr) return invalid("Class field array allocation lost state");
        arrayInfo->kind = AndroidObjectKind::ObjectArray;
        arrayInfo->arrayDescriptor = "[Ljava/lang/reflect/Field;";
        arrayInfo->arrayElements.reserve(pending.size());

        for (const auto& item : pending) {
            AndroidObjectHandle declaringClass = request.argumentWords[0];
            if (item.owner != rootDescriptor) {
                status = classObjectForDescriptor(item.owner, declaringClass);
                if (!status) return status;
            }
            AndroidObjectHandle reflected = 0;
            status = makeReflectedField(item.field, declaringClass, reflected);
            if (!status) return status;
            arrayInfo = mutableObject(array);
            if (arrayInfo == nullptr) return invalid("Class field array lost state while populating");
            arrayInfo->arrayElements.push_back({DexValueKind::ObjectReference, reflected});
        }
        result = {DexValueKind::ObjectReference, array};
        handled = true;
        return core::Status::ok();
    }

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
                params->arrayDescriptor != "[Ljava/lang/Class;") {
                std::string detail = "Class.getDeclaredMethod parameterTypes is not Class[]";
                if (params == nullptr) detail += ": null/invalid handle=" + std::to_string(request.argumentWords[2]);
                else detail += ": handle=" + std::to_string(request.argumentWords[2]) +
                    " descriptor=" + params->arrayDescriptor +
                    " class=" + params->classDescriptor +
                    " kind=" + std::to_string(static_cast<unsigned>(params->kind)) +
                    " length=" + std::to_string(params->arrayElements.size());
                return invalid(detail);
            }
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

    if (reference.classDescriptor == "Ljava/lang/Class;" &&
        (reference.name == "getConstructor" || reference.name == "getDeclaredConstructor") &&
        reference.prototypeDescriptor ==
            "([Ljava/lang/Class;)Ljava/lang/reflect/Constructor;" &&
        request.argumentWords.size() == 2) {
        const auto* klass = object(request.argumentWords[0]);
        const auto* params = request.argumentWords[1] == 0 ? nullptr : object(request.argumentWords[1]);
        if (klass == nullptr || klass->kind != AndroidObjectKind::Class)
            return invalid("Class constructor lookup receiver is not java.lang.Class");
        std::vector<std::string> wanted;
        if (request.argumentWords[1] != 0) {
            if (params == nullptr || params->kind != AndroidObjectKind::ObjectArray ||
                params->arrayDescriptor != "[Ljava/lang/Class;")
                return invalid("Class constructor lookup parameterTypes is not Class[]");
            wanted.reserve(params->arrayElements.size());
            for (const auto& slot : params->arrayElements) {
                if (slot.kind != DexValueKind::ObjectReference || slot.bits == 0)
                    return invalid("Class constructor lookup parameter is null");
                const auto* parameterClass = object(static_cast<AndroidObjectHandle>(slot.bits));
                if (parameterClass == nullptr || parameterClass->kind != AndroidObjectKind::Class)
                    return invalid("Class constructor lookup parameter is not Class");
                wanted.push_back(parameterClass->stringValue);
            }
        }

        std::string prototype;
        uint32_t accessFlags = 0;
        uint64_t methodIndex = UINT64_MAX;
        const LoadedDex* owner = nullptr;
        DexClassDefinition definition;
        auto status = findAppClass(klass->stringValue, owner, definition);
        if (status) {
            std::vector<DexMethodDefinition> methods;
            status = enumerateDexDefinedMethods(owner->bytes, klass->stringValue, methods);
            if (!status) return status;
            const bool requirePublic = reference.name == "getConstructor";
            for (const auto& method : methods) {
                if (method.name != "<init>" || (requirePublic && (method.accessFlags & 0x0001u) == 0))
                    continue;
                const auto parsed = parameterDescriptors(method.prototypeDescriptor);
                if (!parsed || *parsed != wanted) continue;
                prototype = method.prototypeDescriptor;
                accessFlags = method.accessFlags;
                methodIndex = method.methodIndex;
                break;
            }
        } else if (status.code != core::StatusCode::NotFound) {
            return status;
        }
        if (prototype.empty())
            return unsupported("Class constructor lookup could not resolve requested constructor");

        AndroidObjectHandle reflected = 0;
        status = allocateObject("Ljava/lang/reflect/Constructor;", reflected);
        if (!status) return status;
        auto* constructorInfo = mutableObject(reflected);
        if (constructorInfo == nullptr) return invalid("reflect.Constructor allocation lost state");
        constructorInfo->kind = AndroidObjectKind::ReflectMethod;
        constructorInfo->stringValue = "<init>";
        constructorInfo->textValue = prototype;
        constructorInfo->intValue = static_cast<int32_t>(accessFlags);
        constructorInfo->longValue = methodIndex;
        constructorInfo->relatedHandle = request.argumentWords[0];
        result = {DexValueKind::ObjectReference, reflected};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Ljava/lang/reflect/Field;" &&
        !request.argumentWords.empty()) {
        auto* reflected = mutableObject(request.argumentWords[0]);
        if (reflected == nullptr || reflected->kind != AndroidObjectKind::ReflectField)
            return invalid("java.lang.reflect.Field receiver is invalid");

        if (reference.name == "getName" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle name = 0;
            auto status = internString(reflected->stringValue, name);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, name};
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "getDeclaringClass" && reference.prototypeDescriptor == "()Ljava/lang/Class;") {
            result = {DexValueKind::ObjectReference, reflected->relatedHandle};
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "getModifiers" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(reflected->intValue)};
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "getType" && reference.prototypeDescriptor == "()Ljava/lang/Class;") {
            const std::string typeDescriptor = reflected->textValue;
            AndroidObjectHandle type = 0;
            auto status = classObjectForDescriptor(typeDescriptor, type);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, type};
            handled = true;
            return core::Status::ok();
        }

        const auto accessible = [&]() {
            if ((static_cast<uint32_t>(reflected->intValue) & 0x0001u) != 0) return true;
            const auto it = reflected->instanceFields.find("java.lang.reflect.AccessibleObject:accessible");
            return it != reflected->instanceFields.end() && it->second.bits != 0;
        };
        const bool readGeneric = reference.name == "get" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/Object;" &&
            request.argumentWords.size() == 2;
        const bool readInt = reference.name == "getInt" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)I" && request.argumentWords.size() == 2;
        const bool writeGeneric = reference.name == "set" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;Ljava/lang/Object;)V" &&
            request.argumentWords.size() == 3;
        const bool writeInt = reference.name == "setInt" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;I)V" && request.argumentWords.size() == 3;
        if (readGeneric || readInt || writeGeneric || writeInt) {
            if (!accessible()) return unsupported("reflect.Field access requires a public field or setAccessible(true)");
            const auto* declaring = object(reflected->relatedHandle);
            if (declaring == nullptr || declaring->kind != AndroidObjectKind::Class)
                return invalid("reflect.Field declaring Class is invalid");
            const std::string declaringDescriptor = declaring->stringValue;
            const uint32_t fieldIndex = static_cast<uint32_t>(reflected->longValue);
            const std::string typeDescriptor = reflected->textValue;
            const bool staticField = (static_cast<uint32_t>(reflected->intValue) & 0x0008u) != 0;
            const LoadedDex* owner = nullptr;
            DexClassDefinition definition;
            auto status = findAppClass(declaringDescriptor, owner, definition);
            if (!status) return status;

            auto validateReceiver = [&](AndroidObjectHandle receiver) -> core::Status {
                if (staticField) return core::Status::ok();
                const auto* target = object(receiver);
                if (target == nullptr) return invalid("reflect.Field instance receiver is null or invalid");
                bool assignable = false;
                auto check = isDescriptorAssignableFrom(declaringDescriptor, target->classDescriptor, assignable);
                if (!check) return check;
                if (!assignable) return invalid("reflect.Field receiver is not an instance of declaring class");
                return core::Status::ok();
            };
            status = validateReceiver(request.argumentWords[1]);
            if (!status) return status;

            if (readGeneric || readInt) {
                DexResult value;
                status = staticField ? readStaticField(*owner, fieldIndex, value)
                                     : readInstanceField(*owner, fieldIndex, request.argumentWords[1], value);
                if (!status) return status;
                if (readInt) {
                    if (value.kind != DexValueKind::Int32)
                        return invalid("Field.getInt target is not an int-compatible field");
                    result = value;
                    handled = true;
                    return core::Status::ok();
                }
                if (value.kind == DexValueKind::ObjectReference) {
                    result = value;
                    handled = true;
                    return core::Status::ok();
                }
                if (value.kind == DexValueKind::Int32 && typeDescriptor == "Z") {
                    AndroidObjectHandle boxed = 0;
                    status = boxedBoolean(value.bits != 0, boxed);
                    if (!status) return status;
                    result = {DexValueKind::ObjectReference, boxed};
                    handled = true;
                    return core::Status::ok();
                }
                if (value.kind == DexValueKind::Int32) {
                    AndroidObjectHandle boxed = 0;
                    status = allocateObject("Ljava/lang/Integer;", boxed);
                    if (!status) return status;
                    auto* integer = mutableObject(boxed);
                    if (integer == nullptr) return invalid("Field.get integer boxing lost state");
                    integer->kind = AndroidObjectKind::Integer;
                    integer->intValue = static_cast<int32_t>(value.bits);
                    result = {DexValueKind::ObjectReference, boxed};
                    handled = true;
                    return core::Status::ok();
                }
                return unsupported("Field.get boxing is not implemented for this primitive width");
            }

            DexResult value;
            if (writeInt) {
                if (typeDescriptor != "I")
                    return invalid("Field.setInt target is not an int field");
                value = {DexValueKind::Int32, request.argumentWords[2]};
            } else if (!typeDescriptor.empty() && (typeDescriptor.front() == 'L' || typeDescriptor.front() == '[')) {
                if (request.argumentWords[2] != 0 && object(request.argumentWords[2]) == nullptr)
                    return invalid("Field.set object value is invalid");
                value = {DexValueKind::ObjectReference, request.argumentWords[2]};
            } else if (typeDescriptor == "Z") {
                const auto* boxed = object(request.argumentWords[2]);
                if (boxed == nullptr || boxed->kind != AndroidObjectKind::Boolean)
                    return invalid("Field.set boolean value is not Boolean");
                value = {DexValueKind::Int32, boxed->intValue != 0 ? 1u : 0u};
            } else {
                const auto* boxed = object(request.argumentWords[2]);
                if (boxed == nullptr || boxed->kind != AndroidObjectKind::Integer)
                    return invalid("Field.set primitive value is not Integer");
                value = {DexValueKind::Int32, static_cast<uint32_t>(boxed->intValue)};
            }
            status = staticField ? writeStaticField(*owner, fieldIndex, value)
                                 : writeInstanceField(*owner, fieldIndex, request.argumentWords[1], value);
            if (!status) return status;
            result.kind = DexValueKind::Void;
            handled = true;
            return core::Status::ok();
        }
    }

    if ((reference.classDescriptor == "Ljava/lang/reflect/Method;" ||
         reference.classDescriptor == "Ljava/lang/reflect/Constructor;" ||
         reference.classDescriptor == "Ljava/lang/reflect/Field;" ||
         reference.classDescriptor == "Ljava/lang/reflect/AccessibleObject;") &&
        !request.argumentWords.empty()) {
        auto* reflected = mutableObject(request.argumentWords[0]);
        if (reflected == nullptr ||
            (reflected->kind != AndroidObjectKind::ReflectMethod &&
             reflected->kind != AndroidObjectKind::ReflectField))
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
        if (reflected->kind != AndroidObjectKind::ReflectMethod) return core::Status::ok();
        if (reference.classDescriptor == "Ljava/lang/reflect/Constructor;" &&
            reference.name == "newInstance" &&
            reference.prototypeDescriptor == "([Ljava/lang/Object;)Ljava/lang/Object;" &&
            request.argumentWords.size() == 2) {
            const auto* declaring = object(reflected->relatedHandle);
            const auto* args = request.argumentWords[1] == 0 ? nullptr : object(request.argumentWords[1]);
            if (declaring == nullptr || declaring->kind != AndroidObjectKind::Class)
                return invalid("Constructor.newInstance declaring Class is invalid");
            if (request.argumentWords[1] != 0 &&
                (args == nullptr || args->kind != AndroidObjectKind::ObjectArray ||
                 args->arrayDescriptor != "[Ljava/lang/Object;"))
                return invalid("Constructor.newInstance args is not Object[]");
            const auto params = parameterDescriptors(reflected->textValue);
            if (!params) return invalid("Constructor.newInstance prototype is malformed");
            const size_t argumentCount = args == nullptr ? 0u : args->arrayElements.size();
            if (argumentCount != params->size())
                return invalid("Constructor.newInstance argument count mismatch");

            AndroidObjectHandle instance = 0;
            auto status = ensureClassInitialized(declaring->stringValue);
            if (!status) return status;
            status = allocateObject(declaring->stringValue, instance);
            if (!status) return status;
            std::vector<DexRegister> words;
            words.reserve(1u + params->size() * 2u);
            words.push_back(instance);
            for (size_t i = 0; i < params->size(); ++i) {
                const auto& parameter = (*params)[i];
                const auto slot = args->arrayElements[i];
                if (!parameter.empty() && (parameter.front() == 'L' || parameter.front() == '[')) {
                    if (slot.kind != DexValueKind::ObjectReference)
                        return invalid("Constructor.newInstance object argument has non-object value");
                    words.push_back(static_cast<DexRegister>(slot.bits));
                    continue;
                }
                if (slot.kind != DexValueKind::ObjectReference || slot.bits == 0)
                    return invalid("Constructor.newInstance primitive argument is null");
                const auto* boxed = object(static_cast<AndroidObjectHandle>(slot.bits));
                if (boxed == nullptr)
                    return invalid("Constructor.newInstance boxed primitive handle is invalid");
                switch (parameter.empty() ? '\0' : parameter.front()) {
                case 'Z':
                    words.push_back(boxed->kind == AndroidObjectKind::Boolean
                        ? (boxed->intValue != 0 ? 1u : 0u)
                        : static_cast<DexRegister>(boxed->intValue));
                    break;
                case 'B': case 'S': case 'C': case 'I': case 'F':
                    words.push_back(static_cast<DexRegister>(boxed->intValue));
                    break;
                case 'J': case 'D': {
                    const uint64_t wide = boxed->longValue;
                    words.push_back(static_cast<DexRegister>(wide));
                    words.push_back(static_cast<DexRegister>(wide >> 32u));
                    break;
                }
                default:
                    return unsupported("Constructor.newInstance primitive parameter is unsupported");
                }
            }

            const LoadedDex* owner = nullptr;
            DexMethodDefinition constructor;
            status = findAppMethod(declaring->stringValue, "<init>", reflected->textValue,
                                   owner, constructor);
            if (!status) return status;
            DexResult constructorResult;
            status = executeDefinedMethodInternal(*owner, constructor, words, 0, constructorResult);
            if (!status) return status;
            if (constructorResult.kind != DexValueKind::Void)
                return invalid("Constructor.newInstance constructor returned non-void");
            result = {DexValueKind::ObjectReference, instance};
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
