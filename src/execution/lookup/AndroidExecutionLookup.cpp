/*
 * Mosaic — Android execution metadata lookup bridge.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * License: GNU Affero General Public License v3.0
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Module: Reuses already-loaded DEX metadata for JNI/class-linker consumers.
 * Changelog:
 * - 2026-09-01: expose application class/method lookup without APK re-read.
 */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::resolveApplicationClass(
    std::string_view classDescriptor,
    DexClassDefinition& out) const {
    const LoadedDex* dex = nullptr;
    return findAppClass(classDescriptor, dex, out);
}

core::Status AndroidExecutionContext::resolveApplicationMethod(
    std::string_view classDescriptor,
    std::string_view name,
    std::string_view prototype,
    DexMethodDefinition& out) const {
    const LoadedDex* dex = nullptr;
    return findAppMethod(classDescriptor, name, prototype, dex, out);
}

const AndroidExecutionContext::LoadedDex* AndroidExecutionContext::dexByName(
    std::string_view entryName) const noexcept {
    const auto iterator = std::find_if(dexFiles_.begin(), dexFiles_.end(),
        [&](const LoadedDex& dex) { return dex.entryName == entryName; });
    return iterator == dexFiles_.end() ? nullptr : &*iterator;
}

core::Status AndroidExecutionContext::findAppClass(std::string_view classDescriptor,
                                                   const LoadedDex*& dex,
                                                   DexClassDefinition& definition) const {
    dex = nullptr;
    definition = {};
    for (const auto& candidate : dexFiles_) {
        auto status = findDexClassDefinition(candidate.bytes, classDescriptor, definition);
        if (status) {
            dex = &candidate;
            return core::Status::ok();
        }
        if (status.code != core::StatusCode::NotFound) return status;
    }
    return core::Status::error(core::StatusCode::NotFound,
                               "Android class is outside application DEX definitions");
}

core::Status AndroidExecutionContext::findAppMethod(std::string_view classDescriptor,
                                                    std::string_view name,
                                                    std::string_view prototype,
                                                    const LoadedDex*& dex,
                                                    DexMethodDefinition& method) const {
    dex = nullptr;
    method = {};
    for (const auto& candidate : dexFiles_) {
        auto status = findDexDefinedMethod(candidate.bytes, classDescriptor,
                                           name, prototype, method);
        if (status) {
            dex = &candidate;
            return core::Status::ok();
        }
        if (status.code != core::StatusCode::NotFound) return status;
    }
    return core::Status::error(core::StatusCode::NotFound,
                               "Android method is outside application DEX definitions");
}

core::Status AndroidExecutionContext::resolveVirtualTarget(
    AndroidObjectHandle receiver,
    std::string_view name,
    std::string_view prototype,
    const LoadedDex*& dex,
    DexMethodDefinition& method,
    std::string& frameworkClass) const {
    dex = nullptr;
    method = {};
    frameworkClass.clear();

    const auto* receiverObject = object(receiver);
    if (receiverObject == nullptr) {
        return invalid("Android virtual invoke receiver is null or invalid");
    }

    std::string current = receiverObject->classDescriptor;
    std::vector<std::string> visited;
    visited.reserve(16);

    for (uint32_t depth = 0; depth < kMaximumHierarchyDepth; ++depth) {
        if (std::find(visited.begin(), visited.end(), current) != visited.end()) {
            return invalid("Android application class hierarchy contains a cycle");
        }
        visited.push_back(current);

        auto methodStatus = findAppMethod(current, name, prototype, dex, method);
        if (methodStatus) return methodStatus;
        if (methodStatus.code != core::StatusCode::NotFound) return methodStatus;

        const LoadedDex* classDex = nullptr;
        DexClassDefinition klass;
        auto classStatus = findAppClass(current, classDex, klass);
        if (!classStatus) {
            if (classStatus.code != core::StatusCode::NotFound) return classStatus;
            frameworkClass = current;
            return core::Status::ok();
        }

        if (klass.superclassDescriptor.empty()) {
            frameworkClass = "Ljava/lang/Object;";
            return core::Status::ok();
        }
        current = klass.superclassDescriptor;
    }

    return unsupported("Android virtual dispatch exceeded class hierarchy limit");
}


}  // namespace mosaic::android
