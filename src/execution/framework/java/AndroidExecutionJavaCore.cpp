/* MosaicAndroid execution: java.lang and core java.util semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <random>
#include <sstream>

namespace mosaic::android {
using namespace execution_detail;


core::Status AndroidExecutionContext::boxedBoolean(bool value, AndroidObjectHandle& out) {
    auto& cached = value ? trueBooleanHandle_ : falseBooleanHandle_;
    if (cached == 0) {
        auto status = allocateObject("Ljava/lang/Boolean;", cached);
        if (!status) return status;
        auto* boxed = mutableObject(cached);
        if (boxed == nullptr) return invalid("Boolean singleton allocation lost object handle");
        boxed->kind = AndroidObjectKind::Boolean;
        boxed->intValue = value ? 1 : 0;
    }
    out = cached;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchJavaCoreSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const auto& descriptor = reference.classDescriptor;
    if (!(descriptor == "Ljava/lang/Thread;" || descriptor == "Ljava/util/Random;" ||
          descriptor == "Ljava/lang/Object;" || descriptor == "Ljava/lang/Class;" ||
          descriptor == "Ljava/lang/ClassLoader;" ||
          descriptor == "Ljava/lang/Enum;" || descriptor == "Ljava/lang/ref/WeakReference;" ||
          descriptor == "Ljava/lang/ref/Reference;" || descriptor == "Ljava/lang/Boolean;" || descriptor == "Ljava/lang/Runtime;" ||
          descriptor == "Ljava/lang/Integer;" || descriptor == "Ljava/lang/Double;" ||
          descriptor == "Ljava/lang/reflect/Method;" || descriptor == "Ljava/lang/reflect/Modifier;" ||
          descriptor == "Ljava/util/UUID;"))
        return core::Status::ok();
    handled = true;

    if (reference.classDescriptor == "Ljava/lang/reflect/Modifier;") {
        if (request.argumentWords.size() != 1)
            return unsupported("java.lang.reflect.Modifier method has unsupported signature: " + reference.name);
        const uint32_t modifiers = request.argumentWords[0];
        uint32_t mask = 0;
        if (reference.name == "isPublic" && reference.prototypeDescriptor == "(I)Z") mask = 0x0001u;
        else if (reference.name == "isPrivate" && reference.prototypeDescriptor == "(I)Z") mask = 0x0002u;
        else if (reference.name == "isProtected" && reference.prototypeDescriptor == "(I)Z") mask = 0x0004u;
        else if (reference.name == "isStatic" && reference.prototypeDescriptor == "(I)Z") mask = 0x0008u;
        else if (reference.name == "isFinal" && reference.prototypeDescriptor == "(I)Z") mask = 0x0010u;
        else if (reference.name == "isInterface" && reference.prototypeDescriptor == "(I)Z") mask = 0x0200u;
        else if (reference.name == "isAbstract" && reference.prototypeDescriptor == "(I)Z") mask = 0x0400u;
        else return unsupported("java.lang.reflect.Modifier method is not implemented yet: " + reference.name);
        result = {DexValueKind::Int32, (modifiers & mask) != 0 ? 1u : 0u};
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Ljava/util/UUID;") {
        constexpr std::string_view kMsb = "java.util.UUID:msb";
        constexpr std::string_view kLsb = "java.util.UUID:lsb";
        auto readBits = [&](const AndroidObjectInfo& uuid, std::string_view key) -> uint64_t {
            const auto found = uuid.instanceFields.find(std::string(key));
            return found == uuid.instanceFields.end() ? 0u : found->second.bits;
        };
        if (reference.name == "randomUUID" && reference.prototypeDescriptor == "()Ljava/util/UUID;" &&
            request.argumentWords.empty()) {
            static std::mt19937_64 generator{std::random_device{}()};
            uint64_t msb = generator(), lsb = generator();
            msb = (msb & 0xffffffffffff0fffull) | 0x0000000000004000ull;
            lsb = (lsb & 0x3fffffffffffffffull) | 0x8000000000000000ull;
            AndroidObjectHandle handle = 0;
            auto status = allocateObject("Ljava/util/UUID;", handle);
            if (!status) return status;
            auto* uuid = mutableObject(handle);
            if (uuid == nullptr) return invalid("UUID allocation lost state");
            uuid->instanceFields[std::string(kMsb)] = {DexValueKind::Wide64, msb};
            uuid->instanceFields[std::string(kLsb)] = {DexValueKind::Wide64, lsb};
            result = {DexValueKind::ObjectReference, handle};
            return core::Status::ok();
        }
        if (!request.argumentWords.empty()) {
            const auto* uuid = object(request.argumentWords[0]);
            if (uuid == nullptr) return invalid("UUID receiver is invalid");
            const uint64_t msb = readBits(*uuid, kMsb), lsb = readBits(*uuid, kLsb);
            if (reference.name == "getMostSignificantBits" && reference.prototypeDescriptor == "()J") {
                result = {DexValueKind::Wide64, msb}; return core::Status::ok();
            }
            if (reference.name == "getLeastSignificantBits" && reference.prototypeDescriptor == "()J") {
                result = {DexValueKind::Wide64, lsb}; return core::Status::ok();
            }
            if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
                const uint64_t mixed = msb ^ lsb;
                result = {DexValueKind::Int32, static_cast<uint32_t>(mixed ^ (mixed >> 32u))};
                return core::Status::ok();
            }
            if (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
                request.argumentWords.size() == 2) {
                const auto* other = object(request.argumentWords[1]);
                const bool equal = other != nullptr && other->classDescriptor == "Ljava/util/UUID;" &&
                    readBits(*other, kMsb) == msb && readBits(*other, kLsb) == lsb;
                result = {DexValueKind::Int32, equal ? 1u : 0u}; return core::Status::ok();
            }
            if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
                std::ostringstream stream;
                stream << std::hex << std::setfill('0')
                       << std::setw(8) << static_cast<uint32_t>(msb >> 32u) << '-'
                       << std::setw(4) << static_cast<uint16_t>(msb >> 16u) << '-'
                       << std::setw(4) << static_cast<uint16_t>(msb) << '-'
                       << std::setw(4) << static_cast<uint16_t>(lsb >> 48u) << '-'
                       << std::setw(12) << (lsb & 0x0000ffffffffffffull);
                AndroidObjectHandle text = 0;
                auto status = internString(stream.str(), text);
                if (!status) return status;
                result = {DexValueKind::ObjectReference, text}; return core::Status::ok();
            }
        }
        return unsupported("java.util.UUID method is not implemented yet: " + reference.name);
    }

    if (reference.classDescriptor == "Ljava/lang/ClassLoader;") {
        auto descriptorForBinaryName = [](std::string_view name) -> std::string {
            if (name.empty()) return {};
            if (name.front() == '[') {
                std::string descriptor(name);
                std::replace(descriptor.begin(), descriptor.end(), '.', '/');
                return descriptor;
            }
            if (name.size() == 1 && std::string_view("VZBSCIJFD").find(name.front()) != std::string_view::npos)
                return std::string(name);
            std::string descriptor;
            descriptor.reserve(name.size() + 2);
            descriptor.push_back('L');
            for (const char ch : name) descriptor.push_back(ch == '.' ? '/' : ch);
            descriptor.push_back(';');
            return descriptor;
        };
        if (reference.name == "getSystemClassLoader" &&
            reference.prototypeDescriptor == "()Ljava/lang/ClassLoader;" && request.argumentWords.empty()) {
            auto found = systemServiceHandles_.find("__mosaic_context_class_loader");
            if (found == systemServiceHandles_.end()) {
                AndroidObjectHandle loader = 0;
                auto status = allocateObject("Ljava/lang/ClassLoader;", loader);
                if (!status) return status;
                found = systemServiceHandles_.emplace("__mosaic_context_class_loader", loader).first;
            }
            result = {DexValueKind::ObjectReference, found->second};
            return core::Status::ok();
        }
        if (reference.name == "loadClass" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/Class;" &&
            request.argumentWords.size() == 2) {
            if (object(request.argumentWords[0]) == nullptr)
                return invalid("ClassLoader.loadClass receiver is invalid");
            const auto* name = object(request.argumentWords[1]);
            if (name == nullptr || name->kind != AndroidObjectKind::String)
                return invalid("ClassLoader.loadClass requires a String class name");
            const std::string descriptor = descriptorForBinaryName(name->stringValue);
            if (descriptor.empty()) return invalid("ClassLoader.loadClass class name is empty");
            AndroidObjectHandle klass = 0;
            auto status = classObjectForDescriptor(descriptor, klass);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, klass};
            return core::Status::ok();
        }
        return unsupported("java.lang.ClassLoader method is not implemented yet: " + reference.name);
    }

    if (reference.classDescriptor == "Ljava/lang/Double;" &&
        reference.name == "isNaN" && reference.prototypeDescriptor == "(D)Z" &&
        request.argumentWords.size() == 2) {
        const uint64_t raw = static_cast<uint64_t>(request.argumentWords[0]) |
                             (static_cast<uint64_t>(request.argumentWords[1]) << 32u);
        double value = 0.0;
        std::memcpy(&value, &raw, sizeof(value));
        result = {DexValueKind::Int32, std::isnan(value) ? 1u : 0u};
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Ljava/lang/Runtime;" && reference.name == "getRuntime" &&
        reference.prototypeDescriptor == "()Ljava/lang/Runtime;" && request.argumentWords.empty()) {
        if (runtimeHandle_ == 0) {
            auto status = allocateObject("Ljava/lang/Runtime;", runtimeHandle_);
            if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, runtimeHandle_};
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Ljava/lang/Runtime;" && reference.name == "availableProcessors" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, config_.profile.availableProcessors};
        return core::Status::ok();
    }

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
        if (reference.name == "getDeclaredMethods" &&
            reference.prototypeDescriptor == "()[Ljava/lang/reflect/Method;") {
            std::vector<DexMethodDefinition> methods;
            const LoadedDex* owner = nullptr;
            DexClassDefinition definition;
            auto status = findAppClass(klass->stringValue, owner, definition);
            if (status) {
                status = enumerateDexDefinedMethods(owner->bytes, klass->stringValue, methods);
                if (!status) return status;
            } else if (status.code != core::StatusCode::NotFound) {
                return status;
            }

            size_t visibleCount = 0;
            for (const auto& method : methods)
                if (method.name != "<init>" && method.name != "<clinit>") ++visibleCount;

            AndroidObjectHandle array = 0;
            status = allocateObject("[Ljava/lang/reflect/Method;", array);
            if (!status) return status;
            auto* arrayInfo = mutableObject(array);
            if (arrayInfo == nullptr) return invalid("Class.getDeclaredMethods array allocation lost state");
            arrayInfo->kind = AndroidObjectKind::ObjectArray;
            arrayInfo->arrayDescriptor = "[Ljava/lang/reflect/Method;";
            arrayInfo->arrayElements.reserve(visibleCount);

            AndroidObjectHandle declaringClass = request.argumentWords[0];
            for (const auto& method : methods) {
                if (method.name == "<init>" || method.name == "<clinit>") continue;
                AndroidObjectHandle reflected = 0;
                status = allocateObject("Ljava/lang/reflect/Method;", reflected);
                if (!status) return status;
                auto* methodInfo = mutableObject(reflected);
                if (methodInfo == nullptr) return invalid("reflect.Method allocation lost state");
                methodInfo->kind = AndroidObjectKind::ReflectMethod;
                methodInfo->stringValue = method.name;
                methodInfo->textValue = method.prototypeDescriptor;
                methodInfo->intValue = static_cast<int32_t>(method.accessFlags);
                methodInfo->longValue = method.methodIndex;
                methodInfo->relatedHandle = declaringClass;
                arrayInfo->arrayElements.push_back(
                    DexResult{DexValueKind::ObjectReference, reflected});
            }
            result.kind = DexValueKind::ObjectReference;
            result.bits = array;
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
        if (reference.name == "getModifiers" && reference.prototypeDescriptor == "()I") {
            uint32_t modifiers = 0x0001u;  // framework classes exposed here are public by default
            const LoadedDex* owner = nullptr;
            DexClassDefinition definition;
            auto status = findAppClass(klass->stringValue, owner, definition);
            if (status) modifiers = definition.accessFlags;
            else if (status.code != core::StatusCode::NotFound) return status;
            result = {DexValueKind::Int32, modifiers};
            return core::Status::ok();
        }
        if (reference.name == "isMemberClass" && reference.prototypeDescriptor == "()Z") {
            const auto dollar = klass->stringValue.find('$');
            const bool member = dollar != std::string::npos && !isAnonymousDescriptor(klass->stringValue);
            result = {DexValueKind::Int32, member ? 1u : 0u};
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
        if (reference.name == "isInstance" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" && request.argumentWords.size() == 2) {
            if (request.argumentWords[1] == 0) {
                result = {DexValueKind::Int32, 0};
                return core::Status::ok();
            }
            const auto* candidate = object(request.argumentWords[1]);
            if (candidate == nullptr) return invalid("Class.isInstance candidate handle is invalid");
            bool assignable = false;
            auto status = isDescriptorAssignableFrom(klass->stringValue, candidate->classDescriptor, assignable);
            if (!status) return status;
            result = {DexValueKind::Int32, assignable ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "isAssignableFrom" &&
            reference.prototypeDescriptor == "(Ljava/lang/Class;)Z" && request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr || source->kind != AndroidObjectKind::Class)
                return invalid("Class.isAssignableFrom requires a Class argument");
            bool assignable = false;
            auto status = isDescriptorAssignableFrom(klass->stringValue, source->stringValue, assignable);
            if (!status) return status;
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

    if (reference.classDescriptor == "Ljava/lang/reflect/Method;" && !request.argumentWords.empty()) {
        auto* reflected = mutableObject(request.argumentWords[0]);
        if (reflected == nullptr || reflected->kind != AndroidObjectKind::ReflectMethod)
            return invalid("java.lang.reflect.Method receiver is invalid");
        if (reference.name == "getName" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle text = 0;
            auto status = internString(reflected->stringValue, text);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference; result.bits = text;
            return core::Status::ok();
        }
        if (reference.name == "getDeclaringClass" &&
            reference.prototypeDescriptor == "()Ljava/lang/Class;") {
            result.kind = DexValueKind::ObjectReference; result.bits = reflected->relatedHandle;
            return core::Status::ok();
        }
        if (reference.name == "getModifiers" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32; result.bits = static_cast<uint32_t>(reflected->intValue);
            return core::Status::ok();
        }
        if ((reference.name == "getAnnotation" || reference.name == "isAnnotationPresent") &&
            ((reference.name == "getAnnotation" &&
              reference.prototypeDescriptor == "(Ljava/lang/Class;)Ljava/lang/annotation/Annotation;") ||
             (reference.name == "isAnnotationPresent" &&
              reference.prototypeDescriptor == "(Ljava/lang/Class;)Z")) &&
            request.argumentWords.size() == 2) {
            const auto* requestedClass = object(request.argumentWords[1]);
            const auto* declaringClass = object(reflected->relatedHandle);
            if (requestedClass == nullptr || requestedClass->kind != AndroidObjectKind::Class ||
                declaringClass == nullptr || declaringClass->kind != AndroidObjectKind::Class)
                return invalid("Method annotation query requires valid Class objects");

            const LoadedDex* owner = nullptr;
            DexClassDefinition definition;
            auto status = findAppClass(declaringClass->stringValue, owner, definition);
            if (!status) {
                if (status.code == core::StatusCode::NotFound) {
                    result.kind = reference.name == "isAnnotationPresent" ? DexValueKind::Int32
                                                                          : DexValueKind::ObjectReference;
                    result.bits = 0;
                    return core::Status::ok();
                }
                return status;
            }

            DexAnnotation annotation;
            status = findDexMethodAnnotation(owner->bytes, static_cast<uint32_t>(reflected->longValue),
                                             requestedClass->stringValue, annotation);
            if (!status) {
                if (status.code == core::StatusCode::NotFound) {
                    result.kind = reference.name == "isAnnotationPresent" ? DexValueKind::Int32
                                                                          : DexValueKind::ObjectReference;
                    result.bits = 0;
                    return core::Status::ok();
                }
                return status;
            }
            if (reference.name == "isAnnotationPresent") {
                result.kind = DexValueKind::Int32; result.bits = 1;
                return core::Status::ok();
            }

            AndroidObjectHandle annotationHandle = 0;
            status = allocateObject(annotation.typeDescriptor, annotationHandle);
            if (!status) return status;
            auto* annotationObject = mutableObject(annotationHandle);
            if (annotationObject == nullptr) return invalid("annotation proxy allocation lost state");
            annotationObject->kind = AndroidObjectKind::Annotation;
            annotationObject->relatedHandle = request.argumentWords[0];

            for (const auto& element : annotation.elements) {
                DexResult value;
                switch (element.value.kind) {
                    case DexAnnotationValueKind::Boolean:
                    case DexAnnotationValueKind::Byte:
                    case DexAnnotationValueKind::Short:
                    case DexAnnotationValueKind::Char:
                    case DexAnnotationValueKind::Int:
                    case DexAnnotationValueKind::Float:
                        value = {DexValueKind::Int32, static_cast<uint32_t>(element.value.bits)};
                        break;
                    case DexAnnotationValueKind::Long:
                    case DexAnnotationValueKind::Double:
                        value = {DexValueKind::Wide64, element.value.bits};
                        break;
                    case DexAnnotationValueKind::NullReference:
                        value = {DexValueKind::ObjectReference, 0};
                        break;
                    case DexAnnotationValueKind::StringIndex: {
                        AndroidObjectHandle text = 0;
                        status = cachedStringObject(*owner, static_cast<uint32_t>(element.value.bits), text);
                        if (!status) return status;
                        value = {DexValueKind::ObjectReference, text};
                        break;
                    }
                    case DexAnnotationValueKind::TypeIndex: {
                        std::string descriptor;
                        status = cachedTypeDescriptor(*owner, static_cast<uint32_t>(element.value.bits), descriptor);
                        if (!status) return status;
                        AndroidObjectHandle klass = 0;
                        status = classObjectForDescriptor(descriptor, klass);
                        if (!status) return status;
                        value = {DexValueKind::ObjectReference, klass};
                        break;
                    }
                    case DexAnnotationValueKind::EnumFieldIndex: {
                        status = readStaticField(*owner, static_cast<uint32_t>(element.value.bits), value);
                        if (!status) return status;
                        break;
                    }
                    case DexAnnotationValueKind::FieldIndex:
                    case DexAnnotationValueKind::MethodIndex:
                        return unsupported("reflect annotation field/method literal is not materialized yet");
                }
                annotationObject->bundleValues[element.name] = value;
            }
            result.kind = DexValueKind::ObjectReference; result.bits = annotationHandle;
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/lang/Boolean;") {
        if (reference.name == "valueOf" &&
            reference.prototypeDescriptor == "(Z)Ljava/lang/Boolean;" &&
            request.argumentWords.size() == 1) {
            AndroidObjectHandle cached = 0;
            auto status = boxedBoolean(request.argumentWords[0] != 0, cached);
            if (!status) return status;
            result.kind = DexValueKind::ObjectReference;
            result.bits = cached;
            return core::Status::ok();
        }
        if (!request.argumentWords.empty()) {
            const auto* boxed = object(request.argumentWords[0]);
            if (boxed == nullptr || boxed->kind != AndroidObjectKind::Boolean)
                return invalid("java.lang.Boolean receiver is invalid");
            if (reference.name == "booleanValue" && reference.prototypeDescriptor == "()Z") {
                result.kind = DexValueKind::Int32; result.bits = boxed->intValue != 0 ? 1u : 0u;
                return core::Status::ok();
            }
            if (reference.name == "equals" &&
                reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" && request.argumentWords.size() == 2) {
                const auto* other = object(request.argumentWords[1]);
                result.kind = DexValueKind::Int32;
                result.bits = other != nullptr && other->kind == AndroidObjectKind::Boolean &&
                              other->intValue == boxed->intValue ? 1u : 0u;
                return core::Status::ok();
            }
            if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
                result.kind = DexValueKind::Int32;
                result.bits = boxed->intValue != 0 ? 1231u : 1237u;
                return core::Status::ok();
            }
            if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
                AndroidObjectHandle text = 0;
                auto status = internString(boxed->intValue != 0 ? "true" : "false", text);
                if (!status) return status;
                result.kind = DexValueKind::ObjectReference; result.bits = text;
                return core::Status::ok();
            }
        }
    }

    if (reference.classDescriptor == "Ljava/lang/Integer;" && !request.argumentWords.empty() &&
        reference.name != "valueOf") {
        const auto* boxed = object(request.argumentWords[0]);
        if (boxed == nullptr || boxed->kind != AndroidObjectKind::Integer)
            return invalid("Integer receiver is invalid");
        if (reference.name == "intValue" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(boxed->intValue)};
            return core::Status::ok();
        }
        if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(boxed->intValue)};
            return core::Status::ok();
        }
        if (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            const auto* other = object(request.argumentWords[1]);
            result = {DexValueKind::Int32, other != nullptr && other->kind == AndroidObjectKind::Integer &&
                other->intValue == boxed->intValue ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle text = 0;
            auto status = internString(std::to_string(boxed->intValue), text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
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
