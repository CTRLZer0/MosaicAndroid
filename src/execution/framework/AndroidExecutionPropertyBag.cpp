/*
 * MosaicAndroid — framework property-bag fallback.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Android widgets expose a long tail of plain property accessors (setGravity/getGravity,
 * setHintTextColor, setImeOptions, ...) whose AOSP implementation only stores a value on the
 * widget and reads it back. Aborting the guest because one of them is unknown costs far more
 * compatibility than storing the value, so this dispatcher handles accessor-shaped methods
 * that no dedicated semantic claimed.
 *
 * Policy, in the order the guest observes it:
 *  - setters with exactly one storable parameter store the value;
 *  - primitive getters answer with the stored value, or with the type's zero value when the
 *    property was never set (widget flags are zero-initialized on the platform);
 *  - object getters without a stored value stay unsupported: inventing null for getParent()
 *    or getContext() would send guests down paths that look valid and fail much later.
 * Every fallback is recorded in its own evidence bucket, so the Toolchain reports these as
 * "stored but not semantically applied" instead of counting them as implemented.
 */
#include <mosaicandroid/execution/AndroidExecution.h>

#include "../core/AndroidExecutionInternal.h"

#include <string>
#include <string_view>
#include <vector>

namespace mosaic::android {
using namespace execution_detail;

namespace {

bool isAccessorPrefix(std::string_view name, std::string_view prefix) noexcept {
    if (!name.starts_with(prefix) || name.size() == prefix.size()) return false;
    const char first = name[prefix.size()];
    return first >= 'A' && first <= 'Z';
}

std::string propertyKey(std::string_view accessorName, std::string_view prefix) {
    std::string key = "android.property:";
    key.append(accessorName.substr(prefix.size()));
    return key;
}

DexValueKind propertyKindForDescriptor(std::string_view descriptor) noexcept {
    if (descriptor == "Z" || descriptor == "B" || descriptor == "S" || descriptor == "C" ||
        descriptor == "I" || descriptor == "F")
        return DexValueKind::Int32;
    if (descriptor == "J" || descriptor == "D") return DexValueKind::Wide64;
    if (!descriptor.empty() && (descriptor.front() == 'L' || descriptor.front() == '['))
        return DexValueKind::ObjectReference;
    return DexValueKind::Void;
}

/// Splits a JVM parameter list into its member descriptors.
std::vector<std::string_view> parameterDescriptors(std::string_view parameters) {
    std::vector<std::string_view> out;
    size_t index = 0;
    while (index < parameters.size()) {
        const size_t start = index;
        while (index < parameters.size() && parameters[index] == '[') ++index;
        if (index >= parameters.size()) break;
        if (parameters[index] == 'L') {
            const size_t close = parameters.find(';', index);
            if (close == std::string_view::npos) return out;
            index = close + 1;
        } else {
            ++index;
        }
        out.push_back(parameters.substr(start, index - start));
    }
    return out;
}

}  // namespace

core::Status AndroidExecutionContext::dispatchFrameworkPropertyBag(
    const DexMethodReference& reference, const DexInvokeRequest& request, DexResult& result,
    bool& handled) {
    handled = false;
    if (reference.classDescriptor.empty() || !isFrameworkDescriptor(reference.classDescriptor))
        return core::Status::ok();
    // Only instance access on Objects the runtime models: a missing receiver is a real error.
    if (request.kind == DexInvokeKind::Static || request.argumentWords.empty())
        return core::Status::ok();
    auto* receiver = mutableObject(request.argumentWords[0]);
    if (receiver == nullptr) return core::Status::ok();

    const std::string& prototype = reference.prototypeDescriptor;
    const size_t close = prototype.find(')');
    if (close == std::string::npos) return core::Status::ok();
    const std::string_view parameters =
        std::string_view(prototype).substr(1, close - 1);
    const std::string_view returnType = std::string_view(prototype).substr(close + 1);
    const auto parameterKinds = parameterDescriptors(parameters);

    if (isAccessorPrefix(reference.name, "set") && returnType == "V" &&
        parameterKinds.size() == 1 && request.argumentWords.size() == 2) {
        const DexValueKind kind = propertyKindForDescriptor(parameterKinds.front());
        if (kind == DexValueKind::Void) return core::Status::ok();
        receiver->instanceFields[propertyKey(reference.name, "set")] =
            {kind, request.argumentWords[1]};
        propertyBagFallbacks_.insert(methodIdentity(reference));
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    const bool getter = isAccessorPrefix(reference.name, "get") ||
                        isAccessorPrefix(reference.name, "is");
    if (!getter || !parameterKinds.empty() || returnType == "V")
        return core::Status::ok();
    const DexValueKind kind = propertyKindForDescriptor(returnType);
    if (kind == DexValueKind::Void) return core::Status::ok();
    const std::string_view prefix = reference.name.starts_with("is") ? "is" : "get";
    auto found = receiver->instanceFields.find(propertyKey(reference.name, prefix));
    if (found == receiver->instanceFields.end() && prefix == "is") {
        // An accessor pair may be spelled setX/isX or setX/getX.
        std::string alternative = "android.property:";
        alternative.append(reference.name.substr(2));
        found = receiver->instanceFields.find(alternative);
    }
    if (found == receiver->instanceFields.end() && kind == DexValueKind::ObjectReference)
        return core::Status::ok();
    propertyBagFallbacks_.insert(methodIdentity(reference));
    result = {kind, found == receiver->instanceFields.end() ? 0u : found->second.bits};
    handled = true;
    return core::Status::ok();
}

}  // namespace mosaic::android
