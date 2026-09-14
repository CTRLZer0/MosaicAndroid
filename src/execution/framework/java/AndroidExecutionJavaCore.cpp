/* MosaicAndroid execution: java.lang and core java.util semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <cstring>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaCoreSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const auto& descriptor = reference.classDescriptor;
    if (!(descriptor == "Ljava/lang/Thread;" || descriptor == "Ljava/util/Random;" ||
          descriptor == "Ljava/lang/Object;" || descriptor == "Ljava/lang/Class;" ||
          descriptor == "Ljava/lang/Enum;" || descriptor == "Ljava/lang/ref/WeakReference;" ||
          descriptor == "Ljava/lang/ref/Reference;" || descriptor == "Ljava/lang/Integer;"))
        return core::Status::ok();
    handled = true;

    if (reference.classDescriptor == "Ljava/lang/Thread;" && reference.name == "currentThread" &&
        reference.prototypeDescriptor == "()Ljava/lang/Thread;") {
        auto status = ensureMainRuntimeThread();
        if (!status) return status;
        result.kind = DexValueKind::ObjectReference;
        result.bits = mainThreadHandle_;
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Ljava/lang/Thread;" && !request.argumentWords.empty()) {
        const auto* thread = object(request.argumentWords[0]);
        if (thread == nullptr) return invalid("java.lang.Thread receiver is invalid");
        if (reference.name == "getName" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle name = 0;
            auto status = internString(thread->stringValue.empty() ? "Thread" : thread->stringValue, name);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference; result.bits = name; return core::Status::ok();
        }
        if (reference.name == "getId" && reference.prototypeDescriptor == "()J") {
            result.kind = DexValueKind::Wide64; result.bits = thread->longValue; return core::Status::ok();
        }
        if (reference.name == "isAlive" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32; result.bits = 1; return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/util/Random;" && !request.argumentWords.empty()) {
        auto* random = mutableObject(request.argumentWords[0]);
        if (random == nullptr) return invalid("java.util.Random receiver is invalid");
        constexpr uint64_t kMultiplier = 0x5deece66dULL;
        constexpr uint64_t kAddend = 0xbULL;
        constexpr uint64_t kMask = (1ULL << 48u) - 1u;
        auto nextBits = [&](uint32_t bits) -> uint32_t {
            random->longValue = (random->longValue * kMultiplier + kAddend) & kMask;
            return static_cast<uint32_t>(random->longValue >> (48u - bits));
        };
        if (reference.name == "setSeed" && reference.prototypeDescriptor == "(J)V" && request.argumentWords.size() == 3) {
            const uint64_t seed = static_cast<uint64_t>(request.argumentWords[1]) |
                                  (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
            random->longValue = (seed ^ kMultiplier) & kMask;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "nextInt" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32; result.bits = nextBits(32); return core::Status::ok();
        }
        if (reference.name == "nextInt" && reference.prototypeDescriptor == "(I)I" && request.argumentWords.size() == 2) {
            const int32_t bound = static_cast<int32_t>(request.argumentWords[1]);
            if (bound <= 0) return invalid("java.util.Random.nextInt bound must be positive");
            int32_t value = 0; const int32_t mask = bound - 1;
            if ((bound & mask) == 0) value = static_cast<int32_t>((static_cast<int64_t>(bound) * nextBits(31)) >> 31u);
            else { int32_t bits = 0; do { bits = static_cast<int32_t>(nextBits(31)); value = bits % bound; } while (bits - value + mask < 0); }
            result.kind = DexValueKind::Int32; result.bits = static_cast<uint32_t>(value); return core::Status::ok();
        }
        if (reference.name == "nextLong" && reference.prototypeDescriptor == "()J") {
            result.kind = DexValueKind::Wide64; result.bits = (static_cast<uint64_t>(nextBits(32)) << 32u) | nextBits(32); return core::Status::ok();
        }
        if (reference.name == "nextBoolean" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32; result.bits = nextBits(1); return core::Status::ok();
        }
        if (reference.name == "nextFloat" && reference.prototypeDescriptor == "()F") {
            const float value = static_cast<float>(nextBits(24)) / static_cast<float>(1u << 24u);
            uint32_t raw = 0; std::memcpy(&raw, &value, sizeof(raw)); result.kind = DexValueKind::Int32; result.bits = raw; return core::Status::ok();
        }
        if (reference.name == "nextDouble" && reference.prototypeDescriptor == "()D") {
            const double value = (static_cast<uint64_t>(nextBits(26)) * 134217728.0 + nextBits(27)) / 9007199254740992.0;
            uint64_t raw = 0; std::memcpy(&raw, &value, sizeof(raw)); result.kind = DexValueKind::Wide64; result.bits = raw; return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/lang/Object;" && !request.argumentWords.empty()) {
        const auto* receiver = object(request.argumentWords[0]);
        if (receiver == nullptr) return invalid("java.lang.Object receiver is invalid");
        if (reference.name == "getClass" && reference.prototypeDescriptor == "()Ljava/lang/Class;") {
            AndroidObjectHandle klass = 0;
            auto status = classObjectForDescriptor(receiver->classDescriptor, klass);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference;
            result.bits = klass;
            return core::Status::ok();
        }
        if (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            result.kind = DexValueKind::Int32;
            result.bits = request.argumentWords[0] == request.argumentWords[1] ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = request.argumentWords[0];
            return core::Status::ok();
        }
        if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            std::string value = binaryClassName(receiver->classDescriptor) + "@" +
                                std::to_string(request.argumentWords[0]);
            AndroidObjectHandle text = 0;
            auto status = internString(std::move(value), text);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference;
            result.bits = text;
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/lang/Class;" && !request.argumentWords.empty()) {
        const auto* klass = object(request.argumentWords[0]);
        if (klass == nullptr || klass->kind != AndroidObjectKind::Class)
            return invalid("java.lang.Class receiver is invalid");
        if (reference.name == "getName" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle text = 0;
            auto status = internString(binaryClassName(klass->stringValue), text);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference;
            result.bits = text;
            return core::Status::ok();
        }
        auto isAnonymousDescriptor = [](std::string_view descriptor) {
            for (size_t pos = descriptor.find('$'); pos != std::string_view::npos;
                 pos = descriptor.find('$', pos + 1)) {
                if (pos + 1 < descriptor.size() && descriptor[pos + 1] >= '0' && descriptor[pos + 1] <= '9')
                    return true;
            }
            return false;
        };
        auto canonicalName = [&](std::string_view descriptor, std::string& out) -> bool {
            out.clear();
            size_t dimensions = 0;
            while (dimensions < descriptor.size() && descriptor[dimensions] == '[') ++dimensions;
            auto component = descriptor.substr(dimensions);
            if (component.size() >= 2 && component.front() == 'L' && component.back() == ';') {
                if (isAnonymousDescriptor(component)) return false;
                out.assign(component.substr(1, component.size() - 2));
                std::replace(out.begin(), out.end(), '/', '.');
                std::replace(out.begin(), out.end(), '$', '.');
            } else if (component.size() == 1) {
                switch (component.front()) {
                    case 'Z': out = "boolean"; break; case 'B': out = "byte"; break;
                    case 'S': out = "short"; break; case 'C': out = "char"; break;
                    case 'I': out = "int"; break; case 'J': out = "long"; break;
                    case 'F': out = "float"; break; case 'D': out = "double"; break;
                    case 'V': out = "void"; break; default: return false;
                }
            } else {
                return false;
            }
            for (size_t i = 0; i < dimensions; ++i) out += "[]";
            return true;
        };
        if (reference.name == "getCanonicalName" &&
            reference.prototypeDescriptor == "()Ljava/lang/String;") {
            std::string value;
            if (!canonicalName(klass->stringValue, value)) {
                result.kind = DexValueKind::ObjectReference;
                result.bits = 0;
                return core::Status::ok();
            }
            AndroidObjectHandle text = 0;
            auto status = internString(std::move(value), text);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference; result.bits = text;
            return core::Status::ok();
        }
        if (reference.name == "getSimpleName" &&
            reference.prototypeDescriptor == "()Ljava/lang/String;") {
            std::string descriptor = klass->stringValue;
            size_t dimensions = 0;
            while (dimensions < descriptor.size() && descriptor[dimensions] == '[') ++dimensions;
            std::string_view component(descriptor.data() + dimensions, descriptor.size() - dimensions);
            std::string value;
            if (component.size() >= 2 && component.front() == 'L' && component.back() == ';') {
                auto body = component.substr(1, component.size() - 2);
                const size_t slash = body.rfind('/');
                if (slash != std::string_view::npos) body.remove_prefix(slash + 1);
                const size_t dollar = body.rfind('$');
                if (dollar != std::string_view::npos) body.remove_prefix(dollar + 1);
                if (!body.empty() && body.front() >= '0' && body.front() <= '9') body = {};
                value.assign(body);
            } else {
                canonicalName(component, value);
            }
            for (size_t i = 0; i < dimensions; ++i) value += "[]";
            AndroidObjectHandle text = 0;
            auto status = internString(std::move(value), text);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference; result.bits = text;
            return core::Status::ok();
        }
        if (reference.name == "getInterfaces" &&
            reference.prototypeDescriptor == "()[Ljava/lang/Class;") {
            std::vector<std::string> interfaces;
            const LoadedDex* owner = nullptr; DexClassDefinition definition;
            auto status = findAppClass(klass->stringValue, owner, definition);
            if (status) interfaces = definition.interfaceDescriptors;
            else if (status.code != core::StatusCode::NotFound) return status;

            AndroidObjectHandle array = 0;
            status = allocateObject("[Ljava/lang/Class;", array);
            if (!status) return status;
            auto* arrayInfo = mutableObject(array);
            if (arrayInfo == nullptr) return invalid("Class.getInterfaces array allocation lost state");
            arrayInfo->kind = AndroidObjectKind::ObjectArray;
            arrayInfo->arrayDescriptor = "[Ljava/lang/Class;";
            arrayInfo->arrayElements.reserve(interfaces.size());
            for (const auto& interfaceDescriptor : interfaces) {
                AndroidObjectHandle interfaceClass = 0;
                status = classObjectForDescriptor(interfaceDescriptor, interfaceClass);
                if (!status) return status;
                arrayInfo->arrayElements.push_back(DexResult{DexValueKind::ObjectReference, interfaceClass});
            }
            result.kind = DexValueKind::ObjectReference; result.bits = array;
            return core::Status::ok();
        }
        if (reference.name == "getSuperclass" &&
            reference.prototypeDescriptor == "()Ljava/lang/Class;") {
            if (klass->stringValue == "Ljava/lang/Object;") {
                result.kind = DexValueKind::ObjectReference; result.bits = 0;
                return core::Status::ok();
            }
            std::string superclass;
            if (!klass->stringValue.empty() && klass->stringValue.front() == '[') {
                superclass = "Ljava/lang/Object;";
            } else {
                const LoadedDex* owner = nullptr;
                DexClassDefinition definition;
                auto status = findAppClass(klass->stringValue, owner, definition);
                if (status) superclass = definition.superclassDescriptor;
                else if (status.code == core::StatusCode::NotFound) superclass = "Ljava/lang/Object;";
                else return status;
            }
            AndroidObjectHandle parent = 0;
            if (!superclass.empty()) {
                auto status = classObjectForDescriptor(superclass, parent);
                if (!status) return status;
            }
            result.kind = DexValueKind::ObjectReference; result.bits = parent;
            return core::Status::ok();
        }
        if (reference.name == "isInterface" && reference.prototypeDescriptor == "()Z") {
            bool value = false;
            const LoadedDex* owner = nullptr; DexClassDefinition definition;
            auto status = findAppClass(klass->stringValue, owner, definition);
            if (status) value = (definition.accessFlags & 0x0200u) != 0;
            else if (status.code != core::StatusCode::NotFound) return status;
            result.kind = DexValueKind::Int32; result.bits = value ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "isAnonymousClass" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32;
            result.bits = isAnonymousDescriptor(klass->stringValue) ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "isAssignableFrom" &&
            reference.prototypeDescriptor == "(Ljava/lang/Class;)Z" && request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr || source->kind != AndroidObjectKind::Class)
                return invalid("Class.isAssignableFrom requires a Class argument");
            const std::string& targetDescriptor = klass->stringValue;
            std::string current = source->stringValue;
            bool assignable = targetDescriptor == current || targetDescriptor == "Ljava/lang/Object;";
            for (uint32_t depth = 0; !assignable && depth < 256; ++depth) {
                const LoadedDex* owner = nullptr; DexClassDefinition definition;
                auto status = findAppClass(current, owner, definition);
                if (!status) {
                    if (status.code == core::StatusCode::NotFound) break;
                    return status;
                }
                if (definition.superclassDescriptor.empty()) break;
                current = definition.superclassDescriptor;
                assignable = current == targetDescriptor;
            }
            result.kind = DexValueKind::Int32; result.bits = assignable ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle text = 0;
            auto status = internString("class " + binaryClassName(klass->stringValue), text);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference;
            result.bits = text;
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/lang/Enum;" && !request.argumentWords.empty()) {
        auto* value = mutableObject(request.argumentWords[0]);
        if (value == nullptr) return invalid("java.lang.Enum receiver is invalid");
        if (reference.name == "name" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle name = 0;
            auto status = internString(value->stringValue, name);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference;
            result.bits = name;
            return core::Status::ok();
        }
        if (reference.name == "ordinal" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = static_cast<uint32_t>(value->intValue);
            return core::Status::ok();
        }
        if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle name = 0;
            auto status = internString(value->stringValue, name);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference;
            result.bits = name;
            return core::Status::ok();
        }
        if (reference.name == "compareTo" &&
            reference.prototypeDescriptor == "(Ljava/lang/Enum;)I" &&
            request.argumentWords.size() == 2) {
            const auto* other = object(request.argumentWords[1]);
            if (other == nullptr) return invalid("java.lang.Enum.compareTo requires non-null peer");
            result.kind = DexValueKind::Int32;
            result.bits = static_cast<uint32_t>(value->intValue - other->intValue);
            return core::Status::ok();
        }
        if (reference.name == "equals" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            result.kind = DexValueKind::Int32;
            result.bits = request.argumentWords[0] == request.argumentWords[1] ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = request.argumentWords[0];
            return core::Status::ok();
        }
    }

    if ((reference.classDescriptor == "Ljava/lang/ref/WeakReference;" ||
         reference.classDescriptor == "Ljava/lang/ref/Reference;") &&
        !request.argumentWords.empty()) {
        auto* referenceObject = mutableObject(request.argumentWords[0]);
        if (referenceObject == nullptr) return invalid("java.lang.ref.Reference receiver is invalid");
        if (reference.name == "get" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            result.kind = DexValueKind::ObjectReference;
            result.bits = referenceObject->relatedHandle;
            return core::Status::ok();
        }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            referenceObject->relatedHandle = 0;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "refersTo" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            result.kind = DexValueKind::Int32;
            result.bits = referenceObject->relatedHandle == request.argumentWords[1] ? 1u : 0u;
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/lang/Integer;" &&
        reference.name == "valueOf" && reference.prototypeDescriptor == "(I)Ljava/lang/Integer;") {
        if (request.argumentWords.size() != 1) return invalid("Integer.valueOf requires one int argument");
        AndroidObjectHandle boxed = 0;
        auto status = allocateObject("Ljava/lang/Integer;", boxed);
        if (!status) return status;
        auto* objectInfo = mutableObject(boxed);
        if (objectInfo == nullptr) return invalid("Integer.valueOf allocation lost object handle");
        objectInfo->kind = AndroidObjectKind::Integer;
        objectInfo->intValue = static_cast<int32_t>(request.argumentWords[0]);
        result.kind = DexValueKind::ObjectReference;
        result.bits = boxed;
        return core::Status::ok();
    }


    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
