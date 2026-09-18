/* MosaicAndroid execution: java.util.Objects semantics.
 *
 * Objects is small but load-bearing: requireNonNull is a validation primitive and applications
 * depend on it raising NullPointerException instead of handing a null back. The rest of the
 * family (isNull, equals, deepEquals, hash, hashCode, toString, checkIndex) is what modern Java
 * and Kotlin code reaches for.
 */
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

namespace {

constexpr const char* kObjectDescriptor = "Ljava/lang/Object;";

}  // namespace

core::Status AndroidExecutionContext::invokeObjectEquals(AndroidObjectHandle lhs,
                                                         AndroidObjectHandle rhs, bool& out) {
    out = false;
    if (lhs == rhs) {
        out = true;
        return core::Status::ok();
    }
    if (lhs == 0 || rhs == 0) return core::Status::ok();
    const auto* left = object(lhs);
    const auto* right = object(rhs);
    if (left == nullptr || right == nullptr) return core::Status::ok();
    if (left->stringValue != right->stringValue) return core::Status::ok();

    const LoadedDex* dex = nullptr;
    DexMethodDefinition method;
    std::string frameworkClass;
    auto status = resolveVirtualTarget(lhs, "equals", "(Ljava/lang/Object;)Z", dex, method,
                                       frameworkClass);
    if (!status) return status;
    DexResult comparison;
    if (dex != nullptr) {
        const DexRegister words[] = {lhs, rhs};
        status = executeDefinedMethodInternal(*dex, method, words, 0, comparison);
    } else if (frameworkClass == kObjectDescriptor || frameworkClass.empty()) {
        // java.lang.Object.equals is identity, which the handle comparison already answered.
        return core::Status::ok();
    } else {
        DexMethodReference proxy;
        proxy.classDescriptor = frameworkClass;
        proxy.name = "equals";
        proxy.prototypeDescriptor = "(Ljava/lang/Object;)Z";
        const DexRegister words[] = {lhs, rhs};
        const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
        status = dispatchFramework(proxy, proxyRequest, comparison);
    }
    if (!status) return status;
    out = comparison.kind == DexValueKind::Int32 && comparison.bits != 0;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::invokeObjectHashCode(AndroidObjectHandle value,
                                                           int32_t& out) {
    out = 0;
    if (value == 0) return core::Status::ok();
    const LoadedDex* dex = nullptr;
    DexMethodDefinition method;
    std::string frameworkClass;
    auto status = resolveVirtualTarget(value, "hashCode", "()I", dex, method, frameworkClass);
    if (!status) return status;
    DexResult hash;
    if (dex != nullptr) {
        const DexRegister words[] = {value};
        status = executeDefinedMethodInternal(*dex, method, words, 0, hash);
    } else if (frameworkClass == kObjectDescriptor || frameworkClass.empty()) {
        out = static_cast<int32_t>(value);
        return core::Status::ok();
    } else {
        DexMethodReference proxy;
        proxy.classDescriptor = frameworkClass;
        proxy.name = "hashCode";
        proxy.prototypeDescriptor = "()I";
        const DexRegister words[] = {value};
        const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
        status = dispatchFramework(proxy, proxyRequest, hash);
    }
    if (!status) return status;
    out = hash.kind == DexValueKind::Int32 ? static_cast<int32_t>(hash.bits)
                                           : static_cast<int32_t>(value);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchJavaObjectsSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Ljava/util/Objects;") return core::Status::ok();
    result.kind = DexValueKind::Void;
    const std::string& name = reference.name;
    const size_t wordCount = request.argumentWords.size();

    if (name == "requireNonNull" &&
        (reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/Object;" ||
         reference.prototypeDescriptor ==
             "(Ljava/lang/Object;Ljava/lang/String;)Ljava/lang/Object;" ||
         reference.prototypeDescriptor ==
             "(Ljava/lang/Object;Ljava/util/function/Supplier;)Ljava/lang/Object;")) {
        handled = true;
        if (wordCount == 0 || request.argumentWords[0] == 0)
            return raiseJavaException("Ljava/lang/NullPointerException;",
                                      "Objects.requireNonNull received null");
        result = {DexValueKind::ObjectReference, request.argumentWords[0]};
        return core::Status::ok();
    }
    if (name == "requireNonNullElse" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;") {
        handled = true;
        const AndroidObjectHandle primary = wordCount > 0 ? request.argumentWords[0] : 0;
        const AndroidObjectHandle fallback = wordCount > 1 ? request.argumentWords[1] : 0;
        if (primary == 0 && fallback == 0)
            return raiseJavaException("Ljava/lang/NullPointerException;",
                                      "Objects.requireNonNullElse received two nulls");
        result = {DexValueKind::ObjectReference, primary != 0 ? primary : fallback};
        return core::Status::ok();
    }
    if (name == "isNull" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z") {
        handled = true;
        result = {DexValueKind::Int32, wordCount == 0 || request.argumentWords[0] == 0 ? 1u : 0u};
        return core::Status::ok();
    }
    if (name == "nonNull" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z") {
        handled = true;
        result = {DexValueKind::Int32, wordCount > 0 && request.argumentWords[0] != 0 ? 1u : 0u};
        return core::Status::ok();
    }
    if ((name == "equals" || name == "deepEquals") &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;Ljava/lang/Object;)Z" &&
        wordCount == 2) {
        handled = true;
        bool equal = false;
        auto status = invokeObjectEquals(request.argumentWords[0], request.argumentWords[1], equal);
        if (!status) return status;
        result = {DexValueKind::Int32, equal ? 1u : 0u};
        return core::Status::ok();
    }
    if (name == "hashCode" && reference.prototypeDescriptor == "(Ljava/lang/Object;)I") {
        handled = true;
        int32_t hash = 0;
        if (wordCount > 0) {
            auto status = invokeObjectHashCode(request.argumentWords[0], hash);
            if (!status) return status;
        }
        result = {DexValueKind::Int32, static_cast<uint32_t>(hash)};
        return core::Status::ok();
    }
    if (name == "hash" && reference.prototypeDescriptor == "([Ljava/lang/Object;)I") {
        handled = true;
        int32_t accumulator = 1;
        const auto* array = wordCount > 0 ? object(request.argumentWords[0]) : nullptr;
        if (array != nullptr) {
            for (const auto element : array->arrayElements) {
                int32_t elementHash = 0;
                if (element.kind == DexValueKind::ObjectReference && element.bits != 0) {
                    auto status = invokeObjectHashCode(element.bits, elementHash);
                    if (!status) return status;
                } else {
                    elementHash = static_cast<int32_t>(element.bits ^ (element.bits >> 32u));
                }
                accumulator = accumulator * 31 + elementHash;
            }
        }
        result = {DexValueKind::Int32, static_cast<uint32_t>(accumulator)};
        return core::Status::ok();
    }
    if (name == "toString" &&
        (reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/String;" ||
         reference.prototypeDescriptor ==
             "(Ljava/lang/Object;Ljava/lang/String;)Ljava/lang/String;")) {
        handled = true;
        std::string text = "null";
        if (wordCount > 0 && request.argumentWords[0] != 0) {
            const auto* value = object(request.argumentWords[0]);
            if (value == nullptr) return invalid("Objects.toString received an invalid handle");
            text = javaObjectTextValue(*value, request.argumentWords[0]);
            if (text.empty() && !value->stringValue.empty()) text = value->stringValue;
        } else if (wordCount > 1 && request.argumentWords[1] != 0) {
            const auto* fallback = object(request.argumentWords[1]);
            if (fallback != nullptr) text = fallback->stringValue;
        }
        AndroidObjectHandle handle = 0;
        auto status = internString(text, handle);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, handle};
        return core::Status::ok();
    }
    if ((name == "checkIndex" && wordCount == 2) ||
        ((name == "checkFromToIndex" || name == "checkFromIndexSize") && wordCount == 3)) {
        handled = true;
        const int32_t index = static_cast<int32_t>(request.argumentWords[0]);
        if (name == "checkIndex") {
            const int32_t length = static_cast<int32_t>(request.argumentWords[1]);
            if (index < 0 || index >= length)
                return raiseJavaException("Ljava/lang/IndexOutOfBoundsException;",
                                          "Objects.checkIndex out of bounds");
        } else {
            const int32_t from = static_cast<int32_t>(request.argumentWords[1]);
            const int32_t size = static_cast<int32_t>(request.argumentWords[2]);
            if (from < 0 || size < 0 || from > index - size)
                return raiseJavaException("Ljava/lang/IndexOutOfBoundsException;",
                                          "Objects range check out of bounds");
        }
        result = {DexValueKind::Int32, static_cast<uint32_t>(index)};
        return core::Status::ok();
    }
    if (name == "requireNonNullElseGet" && wordCount >= 2) {
        handled = true;
        if (request.argumentWords[0] != 0) {
            result = {DexValueKind::ObjectReference, request.argumentWords[0]};
            return core::Status::ok();
        }
        const LoadedDex* dex = nullptr;
        DexMethodDefinition method;
        std::string frameworkClass;
        auto status = resolveVirtualTarget(request.argumentWords[1], "get",
                                           "()Ljava/lang/Object;", dex, method, frameworkClass);
        if (!status) return status;
        DexResult supplied;
        if (dex != nullptr) {
            const DexRegister words[] = {request.argumentWords[1]};
            status = executeDefinedMethodInternal(*dex, method, words, 0, supplied);
        } else {
            DexMethodReference proxy;
            proxy.classDescriptor = frameworkClass;
            proxy.name = "get";
            proxy.prototypeDescriptor = "()Ljava/lang/Object;";
            const DexRegister words[] = {request.argumentWords[1]};
            const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
            status = dispatchFramework(proxy, proxyRequest, supplied);
        }
        if (!status) return status;
        if (supplied.kind != DexValueKind::ObjectReference || supplied.bits == 0)
            return raiseJavaException("Ljava/lang/NullPointerException;",
                                      "Objects.requireNonNullElseGet supplier returned null");
        result = {DexValueKind::ObjectReference, supplied.bits};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
