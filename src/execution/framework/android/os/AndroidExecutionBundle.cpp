/*
 * MosaicAndroid — android.os.Bundle / BaseBundle semantics.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Source of truth: AOSP frameworks/base/core/java/android/os/Bundle.java. A Bundle is a
 * typed string-keyed map, so Mosaic stores entries in the object's bundleValues map and
 * reproduces the platform's typed accessors, including the "missing key returns the
 * supplied default" contract that Android callers rely on.
 */
#include <mosaicandroid/execution/AndroidExecution.h>

#include "../../../core/AndroidExecutionInternal.h"

#include <bit>
#include <vector>

namespace mosaic::android {
using namespace execution_detail;

namespace {

constexpr std::string_view kBundle = "Landroid/os/Bundle;";
constexpr std::string_view kBaseBundle = "Landroid/os/BaseBundle;";

bool isBundleDescriptor(std::string_view descriptor) noexcept {
    return descriptor == kBundle || descriptor == kBaseBundle;
}

}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidBundleSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (!isBundleDescriptor(reference.classDescriptor)) return core::Status::ok();
    handled = true;
    if (request.argumentWords.empty()) return invalid("android.os.Bundle receiver is missing");
    auto* bundle = mutableObject(request.argumentWords[0]);
    if (bundle == nullptr) return invalid("android.os.Bundle receiver is invalid");
    const std::string& prototype = reference.prototypeDescriptor;

    if (reference.name == "<init>" &&
        (prototype == "()V" || prototype == "(I)V" || prototype == "(Landroid/os/Bundle;)V")) {
        bundle->bundleValues.clear();
        if (prototype == "(Landroid/os/Bundle;)V" && request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr || source->kind != AndroidObjectKind::Bundle)
                return invalid("android.os.Bundle copy constructor requires a Bundle");
            bundle->bundleValues = source->bundleValues;
        }
        bundle->kind = AndroidObjectKind::Bundle;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    auto keyArgument = [&](std::string& out) -> core::Status {
        const auto* key = object(request.argumentWords[1]);
        if (key == nullptr || key->kind != AndroidObjectKind::String)
            return invalid("android.os.Bundle key is not a String");
        out = key->stringValue;
        return core::Status::ok();
    };
    auto store = [&](std::string key, DexResult value) {
        bundle->bundleValues[std::move(key)] = value;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    };
    auto load = [&](const std::string& key) -> const DexResult* {
        const auto found = bundle->bundleValues.find(key);
        return found == bundle->bundleValues.end() ? nullptr : &found->second;
    };
    // Bundle.get returns the boxed form of whatever put* stored, matching the platform where
    // every primitive entry is held as its wrapper object.
    auto boxedValue = [&](const DexResult& stored, DexResult& out) -> core::Status {
        if (stored.kind == DexValueKind::ObjectReference) {
            out = stored;
            return core::Status::ok();
        }
        if (stored.kind == DexValueKind::Int32) {
            AndroidObjectHandle box = 0;
            auto status = allocateObject("Ljava/lang/Integer;", box);
            if (!status) return status;
            auto* internal = mutableObject(box);
            if (internal == nullptr) return invalid("Bundle.get lost Integer box state");
            internal->kind = AndroidObjectKind::Integer;
            internal->intValue = static_cast<int32_t>(stored.bits);
            out = {DexValueKind::ObjectReference, box};
            return core::Status::ok();
        }
        if (stored.kind == DexValueKind::Wide64) {
            AndroidObjectHandle box = 0;
            auto status = allocateObject("Ljava/lang/Long;", box);
            if (!status) return status;
            auto* internal = mutableObject(box);
            if (internal == nullptr) return invalid("Bundle.get lost Long box state");
            internal->longValue = stored.bits;
            out = {DexValueKind::ObjectReference, box};
            return core::Status::ok();
        }
        return unsupported("android.os.Bundle entry has no boxed representation yet");
    };

    if (reference.name == "get" && prototype == "(Ljava/lang/String;)Ljava/lang/Object;" &&
        request.argumentWords.size() == 2) {
        std::string key;
        auto status = keyArgument(key);
        if (!status) return status;
        const DexResult* stored = load(key);
        if (stored == nullptr) {
            result = {DexValueKind::ObjectReference, 0};
            return core::Status::ok();
        }
        return boxedValue(*stored, result);
    }
    if (reference.name == "getString" &&
        (prototype == "(Ljava/lang/String;)Ljava/lang/String;" ||
         prototype == "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;") &&
        request.argumentWords.size() >= 2) {
        std::string key;
        auto status = keyArgument(key);
        if (!status) return status;
        const DexResult* stored = load(key);
        if (stored != nullptr && stored->kind == DexValueKind::ObjectReference) {
            result = *stored;
            return core::Status::ok();
        }
        if (prototype == "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;" &&
            request.argumentWords.size() == 3) {
            result = {DexValueKind::ObjectReference, request.argumentWords[2]};
            return core::Status::ok();
        }
        result = {DexValueKind::ObjectReference, 0};
        return core::Status::ok();
    }
    const bool intGetter = reference.name == "getInt" &&
        (prototype == "(Ljava/lang/String;)I" || prototype == "(Ljava/lang/String;I)I");
    const bool longGetter = reference.name == "getLong" &&
        (prototype == "(Ljava/lang/String;)J" || prototype == "(Ljava/lang/String;J)J");
    const bool boolGetter = reference.name == "getBoolean" &&
        (prototype == "(Ljava/lang/String;)Z" || prototype == "(Ljava/lang/String;Z)Z");
    const bool floatGetter = reference.name == "getFloat" &&
        (prototype == "(Ljava/lang/String;)F" || prototype == "(Ljava/lang/String;F)F");
    const bool doubleGetter = reference.name == "getDouble" &&
        (prototype == "(Ljava/lang/String;)D" || prototype == "(Ljava/lang/String;D)D");
    if (intGetter || longGetter || boolGetter || floatGetter || doubleGetter) {
        std::string key;
        auto status = keyArgument(key);
        if (!status) return status;
        const DexResult* stored = load(key);
        const bool wide = longGetter || doubleGetter;
        const bool hasDefault = prototype.find(';') != std::string::npos;
        DexResult fallback{wide ? DexValueKind::Wide64 : DexValueKind::Int32, 0};
        if (hasDefault) {
            if (wide) {
                fallback.bits = static_cast<uint64_t>(request.argumentWords[2]) |
                                (static_cast<uint64_t>(request.argumentWords[3]) << 32u);
            } else {
                fallback.bits = request.argumentWords[2];
            }
        }
        if (stored == nullptr) {
            result = fallback;
            return core::Status::ok();
        }
        if (wide && stored->kind == DexValueKind::Wide64) {
            result = *stored;
            return core::Status::ok();
        }
        if (!wide && stored->kind == DexValueKind::Int32) {
            result = *stored;
            return core::Status::ok();
        }
        // Reading an entry with a different type is a platform ClassCastException; report the
        // mismatch instead of silently returning the default.
        return invalid("android.os.Bundle." + reference.name + " type mismatch for key " + key);
    }

    const bool objectGetter = (reference.name == "getStringArrayList" && prototype == "(Ljava/lang/String;)Ljava/util/ArrayList;") ||
                              (reference.name == "getStringArray" && prototype == "(Ljava/lang/String;)[Ljava/lang/String;") ||
                              (reference.name == "getBundle" && prototype == "(Ljava/lang/String;)Landroid/os/Bundle;") ||
                              (reference.name == "getParcelable" && prototype == "(Ljava/lang/String;)Landroid/os/Parcelable;") ||
                              (reference.name == "getSerializable" && prototype == "(Ljava/lang/String;)Ljava/io/Serializable;") ||
                              (reference.name == "getCharSequence" && prototype == "(Ljava/lang/String;)Ljava/lang/CharSequence;");
    if (objectGetter) {
        std::string key;
        auto status = keyArgument(key);
        if (!status) return status;
        const DexResult* stored = load(key);
        result = stored == nullptr ? DexResult{DexValueKind::ObjectReference, 0} : *stored;
        return core::Status::ok();
    }

    const bool putObject = (reference.name == "putString" && prototype == "(Ljava/lang/String;Ljava/lang/String;)V") ||
                           (reference.name == "putCharSequence" && prototype == "(Ljava/lang/String;Ljava/lang/CharSequence;)V") ||
                           (reference.name == "putStringArrayList" && prototype == "(Ljava/lang/String;Ljava/util/ArrayList;)V") ||
                           (reference.name == "putStringArray" && prototype == "(Ljava/lang/String;[Ljava/lang/String;)V") ||
                           (reference.name == "putBundle" && prototype == "(Ljava/lang/String;Landroid/os/Bundle;)V") ||
                           (reference.name == "putParcelable" && prototype == "(Ljava/lang/String;Landroid/os/Parcelable;)V") ||
                           (reference.name == "putSerializable" && prototype == "(Ljava/lang/String;Ljava/io/Serializable;)V");
    if (putObject && request.argumentWords.size() == 3) {
        std::string key;
        auto status = keyArgument(key);
        if (!status) return status;
        return store(std::move(key), {DexValueKind::ObjectReference, request.argumentWords[2]});
    }
    const bool putPrimitive = (reference.name == "putInt" && prototype == "(Ljava/lang/String;I)V") ||
                              (reference.name == "putBoolean" && prototype == "(Ljava/lang/String;Z)V") ||
                              (reference.name == "putFloat" && prototype == "(Ljava/lang/String;F)V") ||
                              (reference.name == "putLong" && prototype == "(Ljava/lang/String;J)V") ||
                              (reference.name == "putDouble" && prototype == "(Ljava/lang/String;D)V");
    if (putPrimitive) {
        std::string key;
        auto status = keyArgument(key);
        if (!status) return status;
        const bool wide = reference.name == "putLong" || reference.name == "putDouble";
        DexResult value;
        if (wide) {
            value = {DexValueKind::Wide64,
                     static_cast<uint64_t>(request.argumentWords[2]) |
                         (static_cast<uint64_t>(request.argumentWords[3]) << 32u)};
        } else {
            value = {DexValueKind::Int32, request.argumentWords[2]};
        }
        return store(std::move(key), value);
    }

    if (reference.name == "putAll" && prototype == "(Landroid/os/Bundle;)V" &&
        request.argumentWords.size() == 2) {
        const auto* source = object(request.argumentWords[1]);
        if (source == nullptr || source->kind != AndroidObjectKind::Bundle)
            return invalid("android.os.Bundle.putAll requires a Bundle");
        for (const auto& [key, value] : source->bundleValues) bundle->bundleValues[key] = value;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "containsKey" && prototype == "(Ljava/lang/String;)Z" &&
        request.argumentWords.size() == 2) {
        std::string key;
        auto status = keyArgument(key);
        if (!status) return status;
        result = {DexValueKind::Int32, load(key) == nullptr ? 0u : 1u};
        return core::Status::ok();
    }
    if (reference.name == "isEmpty" && prototype == "()Z") {
        result = {DexValueKind::Int32, bundle->bundleValues.empty() ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "size" && prototype == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(bundle->bundleValues.size())};
        return core::Status::ok();
    }
    if (reference.name == "clear" && prototype == "()V") {
        bundle->bundleValues.clear();
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "remove" && prototype == "(Ljava/lang/String;)V" &&
        request.argumentWords.size() == 2) {
        std::string key;
        auto status = keyArgument(key);
        if (!status) return status;
        bundle->bundleValues.erase(key);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "keySet" && prototype == "()Ljava/util/Set;" &&
        request.argumentWords.size() == 1) {
        AndroidObjectHandle set = 0;
        auto status = allocateObject("Ljava/util/Set;", set);
        if (!status) return status;
        auto* internal = mutableObject(set);
        if (internal == nullptr) return invalid("Bundle.keySet lost set state");
        std::vector<std::string> keys;
        keys.reserve(bundle->bundleValues.size());
        for (const auto& [key, value] : bundle->bundleValues) keys.push_back(key);
        for (const auto& key : keys) {
            AndroidObjectHandle text = 0;
            status = internString(key, text);
            if (!status) return status;
            internal->objectList.push_back(text);
        }
        result = {DexValueKind::ObjectReference, set};
        return core::Status::ok();
    }
    if (reference.name == "clone" && prototype == "()Ljava/lang/Object;") {
        AndroidObjectHandle copy = 0;
        auto status = allocateObject(std::string(kBundle), copy);
        if (!status) return status;
        auto* internal = mutableObject(copy);
        if (internal == nullptr) return invalid("Bundle.clone lost state");
        internal->kind = AndroidObjectKind::Bundle;
        internal->bundleValues = bundle->bundleValues;
        result = {DexValueKind::ObjectReference, copy};
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
