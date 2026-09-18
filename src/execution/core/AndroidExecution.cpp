/*
 * Mosaic — Android interpreted execution context implementation.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Module: package-scoped DEX loading, recursive interpreted calls and Android
 *         framework semantics backed by Mosaic rather than a parallel VM.
 * Changelog:
 * - 2026-09-01: delegate ACC_NATIVE methods through the runtime-neutral invoker.
 * - 2026-08-31: route SurfaceView/SurfaceHolder/Surface to AndroidNativeWindow.
 * - 2026-08-31: use validated DEX pool caches in interpreter hot dispatch paths.
 * - 2026-08-31: add delegated String/new-instance and basic Activity/TextView semantics.
 * - 2026-08-31: initial app call stack and Activity framework dispatch.
 */
#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/resources/AndroidBinaryXml.h>
#include <mosaicandroid/resources/AndroidResourceTable.h>
#include <mosaicandroid/resources/AndroidResources.h>

#include <mosaicandroid/jni/AndroidNativeMethodInvoker.h>
#include <mosaicandroid/runtime/AndroidPlatformBackend.h>
#include <mosaicandroid/package/ApkPackage.h>
#include <mosaicandroid/dex/DexFile.h>
#include <mosaicandroid/dex/DexPool.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>

#include "AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::create(AndroidExecutionConfig config,
                                             AndroidPlatformBackend* backend,
                                             std::shared_ptr<AndroidExecutionContext>& out) {
    out.reset();
    if (config.apkPath.empty()) return invalid("Android execution APK path is empty");
    if (config.dexEntries.empty()) return invalid("Android execution context has no DEX entries");
    if (config.maximumCallDepth == 0 || config.maximumCallDepth > 4096) {
        return invalid("Android execution call-depth limit is invalid");
    }
    if (config.maximumStepsPerMethod == 0) {
        return invalid("Android execution step limit must be non-zero");
    }
    if (config.maximumObjects == 0 || config.maximumObjects > 16u * 1024u * 1024u) {
        return invalid("Android execution object limit is invalid");
    }

    auto context = std::make_shared<AndroidExecutionContext>();
    context->config_ = std::move(config);
    context->backend_ = backend;
    std::shared_ptr<AndroidResourceTable> resources;
    auto resourceStatus = AndroidResourceTable::loadFromApk(context->config_.apkPath, resources);
    if (resourceStatus) {
        context->resourceTable_ = std::move(resources);
    } else if (resourceStatus.code != core::StatusCode::NotFound) {
        return core::Status::error(resourceStatus.code,
                                   std::string("Android execution rejected resources.arsc: ") +
                                       resourceStatus.message);
    }
    context->dexFiles_.reserve(context->config_.dexEntries.size());

    for (const auto& entry : context->config_.dexEntries) {
        if (entry.empty()) return invalid("Android execution DEX entry name is empty");
        if (context->dexByName(entry) != nullptr) {
            return invalid("Android execution DEX entry list contains a duplicate");
        }

        LoadedDex loaded;
        loaded.entryName = entry;
        auto status = readApkEntry(context->config_.apkPath, entry,
                                   kMaximumDexBytes, loaded.bytes);
        if (!status) {
            return core::Status::error(status.code,
                std::string("Android execution could not load ") + entry + ": " + status.message);
        }

        DexFileInfo info;
        status = inspectDex(loaded.bytes, info);
        if (!status) {
            return core::Status::error(status.code,
                std::string("Android execution rejected ") + entry + ": " + status.message);
        }
        context->dexFiles_.push_back(std::move(loaded));
    }

    out = std::move(context);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::allocateObject(std::string_view classDescriptor,
                                                     AndroidObjectHandle& out) {
    out = 0;
    if (!(isObjectDescriptor(classDescriptor) ||
          (!classDescriptor.empty() && classDescriptor.front() == '['))) {
        return invalid("Android object allocation requires a reference type descriptor");
    }
    if (objects_.size() >= config_.maximumObjects ||
        objects_.size() >= static_cast<size_t>(std::numeric_limits<AndroidObjectHandle>::max() - 1u)) {
        return core::Status::error(core::StatusCode::InternalError,
                                   "Android execution object table is exhausted");
    }

    AndroidObjectInfo object;
    object.handle = static_cast<AndroidObjectHandle>(objects_.size() + 1u);
    object.kind = kindForDescriptor(classDescriptor);
    if (object.kind == AndroidObjectKind::Generic && classDescriptor.front() == 'L') {
        struct KindBase { std::string_view descriptor; AndroidObjectKind kind; };
        static constexpr KindBase kBases[] = {
            {"Landroid/app/Activity;", AndroidObjectKind::Activity},
            {"Landroid/app/Application;", AndroidObjectKind::Application},
            {"Landroid/widget/TextView;", AndroidObjectKind::TextView},
            {"Landroid/view/SurfaceView;", AndroidObjectKind::SurfaceView},
            {"Landroid/webkit/WebView;", AndroidObjectKind::WebView},
            {"Landroid/view/View;", AndroidObjectKind::View},
        };
        for (const auto& base : kBases) {
            bool assignable = false;
            auto status = isDescriptorAssignableFrom(base.descriptor, classDescriptor, assignable);
            if (!status) return status;
            if (!assignable) continue;
            object.kind = base.kind;
            break;
        }
    }
    object.classDescriptor.assign(classDescriptor);
    objects_.push_back(std::move(object));
    out = objects_.back().handle;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::constructObject(AndroidObjectHandle objectHandle) {
    const auto* info = object(objectHandle);
    if (info == nullptr) return invalid("Android constructor target is null or invalid");

    const LoadedDex* dex = nullptr;
    DexMethodDefinition constructor;
    auto status = findAppMethod(info->classDescriptor, "<init>", "()V", dex, constructor);
    if (!status) {
        if (status.code == core::StatusCode::NotFound && isFrameworkDescriptor(info->classDescriptor)) {
            return core::Status::ok();
        }
        return status;
    }
    const DexRegister incoming[] = {objectHandle};
    DexResult result;
    status = executeDefinedMethodInternal(*dex, constructor, incoming, 0, result);
    if (!status) return status;
    if (result.kind != DexValueKind::Void) {
        return invalid("Android default constructor returned a non-void value");
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::ensureClassInitialized(std::string_view classDescriptor) {
    if (classDescriptor.empty() || classDescriptor.front() == '[') return core::Status::ok();
    const std::string key(classDescriptor);
    if (initializedClasses_.contains(key) || initializingClasses_.contains(key)) {
        return core::Status::ok();
    }

    const LoadedDex* classDex = nullptr;
    DexClassDefinition klass;
    auto status = findAppClass(classDescriptor, classDex, klass);
    if (!status) {
        if (status.code == core::StatusCode::NotFound) return core::Status::ok();
        return status;
    }

    initializingClasses_.insert(key);
    auto fail = [&](core::Status value) {
        initializingClasses_.erase(key);
        return value;
    };

    if (!klass.superclassDescriptor.empty() && klass.superclassDescriptor != "Ljava/lang/Object;") {
        status = ensureClassInitialized(klass.superclassDescriptor);
        if (!status) return fail(status);
    }

    const LoadedDex* methodDex = nullptr;
    DexMethodDefinition clinit;
    status = findAppMethod(classDescriptor, "<clinit>", "()V", methodDex, clinit);
    if (status) {
        DexResult result;
        status = executeDefinedMethodInternal(*methodDex, clinit, {}, 0, result);
        if (!status) return fail(status);
        if (result.kind != DexValueKind::Void) {
            return fail(invalid("Android class initializer returned a non-void value"));
        }
    } else if (status.code != core::StatusCode::NotFound) {
        return fail(status);
    }

    initializingClasses_.erase(key);
    initializedClasses_.insert(key);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::ensureMainRuntimeThread() {
    if (mainThreadHandle_ == 0) {
        auto status = allocateObject("Ljava/lang/Thread;", mainThreadHandle_);
        if (!status) return status;
        auto* thread = mutableObject(mainThreadHandle_);
        if (thread == nullptr) return invalid("Android main Thread allocation lost state");
        thread->stringValue = "main";
        thread->longValue = 1;
    }
    if (mainLooperHandle_ == 0) {
        auto status = allocateObject("Landroid/os/Looper;", mainLooperHandle_);
        if (!status) return status;
        auto* looper = mutableObject(mainLooperHandle_);
        if (looper == nullptr) return invalid("Android main Looper allocation lost state");
        looper->relatedHandle = mainThreadHandle_;
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::monitorEnter(AndroidObjectHandle objectHandle) {
    if (object(objectHandle) == nullptr) {
        return invalid("Android monitor-enter requires a non-null object");
    }
    auto& depth = monitorDepth_[objectHandle];
    if (depth == std::numeric_limits<uint32_t>::max()) {
        return core::Status::error(core::StatusCode::ResourceExhausted,
                                   "Android monitor reentrancy depth overflow");
    }
    ++depth;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::monitorExit(AndroidObjectHandle objectHandle) {
    if (object(objectHandle) == nullptr) {
        return invalid("Android monitor-exit requires a non-null object");
    }
    auto found = monitorDepth_.find(objectHandle);
    if (found == monitorDepth_.end() || found->second == 0) {
        return invalid("Android monitor-exit would throw IllegalMonitorStateException");
    }
    if (--found->second == 0) monitorDepth_.erase(found);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::internString(std::string value,
                                                   AndroidObjectHandle& out) {
    const auto existing = internedStrings_.find(value);
    if (existing != internedStrings_.end()) {
        out = existing->second;
        return core::Status::ok();
    }

    AndroidObjectHandle handle = 0;
    auto status = allocateObject("Ljava/lang/String;", handle);
    if (!status) return status;
    auto* objectInfo = mutableObject(handle);
    if (objectInfo == nullptr) {
        return core::Status::error(core::StatusCode::InternalError,
                                   "Android string allocation lost object handle");
    }
    objectInfo->kind = AndroidObjectKind::String;
    objectInfo->stringValue = value;
    internedStrings_.emplace(std::move(value), handle);
    out = handle;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::classObjectForDescriptor(std::string_view descriptor,
                                                                  AndroidObjectHandle& out) {
    out = 0;
    if (descriptor.empty()) return invalid("java.lang.Class descriptor is empty");
    const std::string key(descriptor);
    if (auto found = classObjects_.find(key); found != classObjects_.end()) {
        out = found->second;
        return core::Status::ok();
    }
    AndroidObjectHandle handle = 0;
    auto status = allocateObject("Ljava/lang/Class;", handle);
    if (!status) return status;
    auto* info = mutableObject(handle);
    if (info == nullptr) return invalid("java.lang.Class allocation lost object handle");
    info->kind = AndroidObjectKind::Class;
    info->stringValue = key;
    classObjects_.emplace(key, handle);
    out = handle;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::cachedMethodReference(const LoadedDex& dex,
                                                            uint32_t methodIndex,
                                                            DexMethodReference& out) {
    const auto cached = dex.methodReferences.find(methodIndex);
    if (cached != dex.methodReferences.end()) {
        out = cached->second;
        return core::Status::ok();
    }
    DexMethodReference resolved;
    auto status = resolveDexMethodReference(dex.bytes, methodIndex, resolved);
    if (!status) return status;
    dex.methodReferences.emplace(methodIndex, resolved);
    out = std::move(resolved);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::cachedFieldReference(const LoadedDex& dex,
                                                         uint32_t fieldIndex,
                                                         DexFieldReference& out) {
    if (auto found = dex.fieldReferences.find(fieldIndex); found != dex.fieldReferences.end()) {
        out = found->second;
        return core::Status::ok();
    }
    DexFieldReference reference;
    auto status = resolveDexFieldReference(dex.bytes, fieldIndex, reference);
    if (!status) return status;
    dex.fieldReferences.emplace(fieldIndex, reference);
    out = std::move(reference);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::readStaticField(const LoadedDex& dex,
                                                       uint32_t fieldIndex,
                                                       DexResult& out) {
    DexFieldReference reference;
    auto status = cachedFieldReference(dex, fieldIndex, reference);
    if (!status) return status;
    status = ensureClassInitialized(reference.classDescriptor);
    if (!status) return status;
    const std::string key = fieldIdentity(reference);
    if (auto found = staticFields_.find(key); found != staticFields_.end()) {
        out = found->second;
        return core::Status::ok();
    }
    {
        bool handled = false;
        status = readFrameworkStaticField(reference, out, handled);
        if (!status) return status;
        if (handled) {
            staticFields_.emplace(key, out);
            return core::Status::ok();
        }
    }
    if (reference.classDescriptor == "Ljava/lang/Boolean;" &&
        reference.typeDescriptor == "Ljava/lang/Boolean;" &&
        (reference.name == "TRUE" || reference.name == "FALSE")) {
        AndroidObjectHandle boxed = 0;
        auto status = boxedBoolean(reference.name == "TRUE", boxed);
        if (!status) return status;
        out = {DexValueKind::ObjectReference, boxed};
        return core::Status::ok();
    }
    DexResult value;
    value.kind = valueKindForField(reference.typeDescriptor);
    value.bits = 0;
    DexStaticFieldValue initial;
    status = resolveDexStaticFieldValue(dex.bytes, fieldIndex, initial);
    if (!status && status.code != core::StatusCode::NotFound) return status;
    if (status && initial.explicitValue) {
        switch (initial.kind) {
            case DexStaticValueKind::Int32:
                value.kind = DexValueKind::Int32; value.bits = initial.bits; break;
            case DexStaticValueKind::Wide64:
                value.kind = DexValueKind::Wide64; value.bits = initial.bits; break;
            case DexStaticValueKind::StringIndex: {
                AndroidObjectHandle string = 0;
                status = cachedStringObject(dex, static_cast<uint32_t>(initial.bits), string);
                if (!status) return status;
                value.kind = DexValueKind::ObjectReference; value.bits = string; break;
            }
            case DexStaticValueKind::NullReference:
                value.kind = DexValueKind::ObjectReference; value.bits = 0; break;
            case DexStaticValueKind::DefaultZero:
                break;
        }
    } else if (!status && isFrameworkDescriptor(reference.classDescriptor)) {
        return unsupported("Android framework static field is not implemented: " + key);
    }
    staticFields_.emplace(key, value);
    out = value;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::writeStaticField(const LoadedDex& dex,
                                                        uint32_t fieldIndex,
                                                        const DexResult& value) {
    DexFieldReference reference;
    auto status = cachedFieldReference(dex, fieldIndex, reference);
    if (!status) return status;
    status = ensureClassInitialized(reference.classDescriptor);
    if (!status) return status;
    if (value.kind != valueKindForField(reference.typeDescriptor)) return invalid("Android static field write value kind does not match field type");
    staticFields_[fieldIdentity(reference)] = value;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::readInstanceField(const LoadedDex& dex,
                                                         uint32_t fieldIndex,
                                                         AndroidObjectHandle objectHandle,
                                                         DexResult& out) {
    DexFieldReference reference;
    auto status = cachedFieldReference(dex, fieldIndex, reference);
    if (!status) return status;
    auto* objectInfo = mutableObject(objectHandle);
    if (objectInfo == nullptr) return invalid("Android instance field read uses null or invalid object");
    const std::string key = fieldIdentity(reference);
    if (auto found = objectInfo->instanceFields.find(key); found != objectInfo->instanceFields.end()) {
        out = found->second;
        return core::Status::ok();
    }

    // DEX field references may name a subclass even when the field is declared by
    // one of its superclasses (for example MarginLayoutParams.width, declared by
    // LayoutParams). ART resolves that reference to the declaring field. Mirror
    // that behavior over the host-neutral instance-field store.
    const std::string suffix = "->" + reference.name + ":" + reference.typeDescriptor;
    const DexResult* inherited = nullptr;
    std::string inheritedOwner;
    for (const auto& [candidateKey, candidateValue] : objectInfo->instanceFields) {
        const auto arrow = candidateKey.find("->");
        if (arrow == std::string::npos || candidateKey.substr(arrow) != suffix) continue;
        const std::string candidateOwner = candidateKey.substr(0, arrow);
        if (candidateOwner.empty() || candidateOwner.front() != 'L') continue;
        bool compatible = false;
        status = isDescriptorAssignableFrom(candidateOwner, reference.classDescriptor, compatible);
        if (!status) return status;
        if (!compatible) continue;
        if (inherited == nullptr) {
            inherited = &candidateValue;
            inheritedOwner = candidateOwner;
            continue;
        }
        bool candidateIsMoreDerived = false;
        status = isDescriptorAssignableFrom(inheritedOwner, candidateOwner, candidateIsMoreDerived);
        if (!status) return status;
        if (candidateIsMoreDerived) {
            inherited = &candidateValue;
            inheritedOwner = candidateOwner;
        }
    }
    if (inherited != nullptr) {
        out = *inherited;
        return core::Status::ok();
    }
    out = {valueKindForField(reference.typeDescriptor), 0};
    return core::Status::ok();
}

core::Status AndroidExecutionContext::writeInstanceField(const LoadedDex& dex,
                                                          uint32_t fieldIndex,
                                                          AndroidObjectHandle objectHandle,
                                                          const DexResult& value) {
    DexFieldReference reference;
    auto status = cachedFieldReference(dex, fieldIndex, reference);
    if (!status) return status;
    auto* objectInfo = mutableObject(objectHandle);
    if (objectInfo == nullptr) {
        return invalid(std::string("Android instance field write uses null or invalid object: handle=") +
                       std::to_string(objectHandle) + " field=" + fieldIdentity(reference));
    }
    if (value.kind != valueKindForField(reference.typeDescriptor)) return invalid("Android instance field write value kind does not match field type");
    const std::string key = fieldIdentity(reference);
    if (objectInfo->instanceFields.contains(key)) {
        objectInfo->instanceFields[key] = value;
        return core::Status::ok();
    }

    const std::string suffix = "->" + reference.name + ":" + reference.typeDescriptor;
    std::string inheritedKey;
    std::string inheritedOwner;
    for (const auto& [candidateKey, candidateValue] : objectInfo->instanceFields) {
        (void)candidateValue;
        const auto arrow = candidateKey.find("->");
        if (arrow == std::string::npos || candidateKey.substr(arrow) != suffix) continue;
        const std::string candidateOwner = candidateKey.substr(0, arrow);
        if (candidateOwner.empty() || candidateOwner.front() != 'L') continue;
        bool compatible = false;
        status = isDescriptorAssignableFrom(candidateOwner, reference.classDescriptor, compatible);
        if (!status) return status;
        if (!compatible) continue;
        if (inheritedKey.empty()) {
            inheritedKey = candidateKey;
            inheritedOwner = candidateOwner;
            continue;
        }
        bool candidateIsMoreDerived = false;
        status = isDescriptorAssignableFrom(inheritedOwner, candidateOwner, candidateIsMoreDerived);
        if (!status) return status;
        if (candidateIsMoreDerived) {
            inheritedKey = candidateKey;
            inheritedOwner = candidateOwner;
        }
    }
    objectInfo->instanceFields[inheritedKey.empty() ? key : inheritedKey] = value;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::cachedTypeDescriptor(const LoadedDex& dex,
                                                           uint32_t typeIndex,
                                                           std::string& out) {
    const auto cached = dex.typeDescriptors.find(typeIndex);
    if (cached != dex.typeDescriptors.end()) {
        out = cached->second;
        return core::Status::ok();
    }
    std::string resolved;
    auto status = resolveDexTypeDescriptor(dex.bytes, typeIndex, resolved);
    if (!status) return status;
    dex.typeDescriptors.emplace(typeIndex, resolved);
    out = std::move(resolved);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::isInstanceOf(const LoadedDex& dex,
                                                   uint32_t typeIndex,
                                                   AndroidObjectHandle objectHandle,
                                                   bool& out) {
    out = false;
    std::string target;
    auto status = cachedTypeDescriptor(dex, typeIndex, target);
    if (!status) return status;
    if (!(isObjectDescriptor(target) || (!target.empty() && target.front() == '['))) {
        return invalid("Android runtime type check target is not a reference type");
    }
    if (objectHandle == 0) {
        out = true;
        return core::Status::ok();
    }
    const auto* value = object(objectHandle);
    if (value == nullptr) return invalid("Android runtime type check uses an invalid object handle");
    if (value->classDescriptor == target || target == "Ljava/lang/Object;") {
        out = true;
        return core::Status::ok();
    }

    // Framework relations needed by the object model are explicit rather than
    // inferred from descriptor spelling. This mirrors ART's assignability check
    // while keeping framework class metadata host-neutral.
    if (target == "Landroid/view/View;" && isViewKind(value->kind)) {
        out = true;
        return core::Status::ok();
    }
    if (value->kind == AndroidObjectKind::Activity &&
        (target == "Landroid/content/Context;" ||
         target == "Landroid/content/ContextWrapper;" ||
         target == "Landroid/view/ContextThemeWrapper;")) {
        out = true;
        return core::Status::ok();
    }
    if (value->kind == AndroidObjectKind::String && target == "Ljava/lang/CharSequence;") {
        out = true;
        return core::Status::ok();
    }

    // Application assignability follows both superclass and interface graphs,
    // matching ART rather than only walking the concrete superclass chain.
    status = isDescriptorAssignableFrom(target, value->classDescriptor, out);
    if (!status) return status;
    if (!out) {
        if (const char* trace = std::getenv("MOSAIC_ANDROID_TYPECHECK_TRACE");
            trace != nullptr && trace[0] != '\0' && trace[0] != '0') {
            std::fprintf(stderr,
                         "[android-typecheck] handle=%u actual=%s target=%s type_idx=%u\n",
                         objectHandle, value->classDescriptor.c_str(), target.c_str(), typeIndex);
        }
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::newArray(const LoadedDex& dex,
                                              uint32_t typeIndex,
                                              uint32_t length,
                                              AndroidObjectHandle& out) {
    out = 0;
    if (length > 1'048'576u) {
        return core::Status::error(core::StatusCode::ResourceExhausted,
                                   "Android array exceeds runtime safety limit");
    }
    std::string descriptor;
    auto status = cachedTypeDescriptor(dex, typeIndex, descriptor);
    if (!status) return status;
    if (descriptor.size() < 2 || descriptor.front() != '[')
        return invalid("Android new-array target is not an array type");
    status = allocateObject(descriptor, out);
    if (!status) return status;
    auto* array = mutableObject(out);
    if (array == nullptr) return invalid("Android array allocation lost object handle");
    array->kind = AndroidObjectKind::ObjectArray;
    array->arrayDescriptor = descriptor;
    DexValueKind kind = DexValueKind::Int32;
    const char component = descriptor[1];
    if (component == 'J' || component == 'D') kind = DexValueKind::Wide64;
    else if (component == 'L' || component == '[') kind = DexValueKind::ObjectReference;
    array->arrayElements.assign(length, DexResult{kind, 0});
    return core::Status::ok();
}

core::Status AndroidExecutionContext::arrayLength(AndroidObjectHandle arrayHandle,
                                                   uint32_t& out) const {
    out = 0;
    const auto* array = object(arrayHandle);
    if (array == nullptr || array->kind != AndroidObjectKind::ObjectArray)
        return invalid("Android array-length receiver is not an array");
    out = static_cast<uint32_t>(array->arrayElements.size());
    return core::Status::ok();
}

core::Status AndroidExecutionContext::arrayElementKind(AndroidObjectHandle arrayHandle,
                                                        DexValueKind& out) const {
    out = DexValueKind::Void;
    const auto* array = object(arrayHandle);
    if (array == nullptr || array->kind != AndroidObjectKind::ObjectArray ||
        array->arrayDescriptor.size() < 2 || array->arrayDescriptor.front() != '[')
        return invalid("Android array element-kind receiver is not an array");
    const char component = array->arrayDescriptor[1];
    if (component == 'J' || component == 'D') out = DexValueKind::Wide64;
    else if (component == 'L' || component == '[') out = DexValueKind::ObjectReference;
    else out = DexValueKind::Int32;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::arrayElementWidth(AndroidObjectHandle arrayHandle,
                                                         uint32_t& out) const {
    out = 0;
    const auto* array = object(arrayHandle);
    if (array == nullptr || array->kind != AndroidObjectKind::ObjectArray ||
        array->arrayDescriptor.size() < 2 || array->arrayDescriptor.front() != '[')
        return invalid("Android array element-width receiver is not an array");
    switch (array->arrayDescriptor[1]) {
        case 'Z': case 'B': out = 1; break;
        case 'C': case 'S': out = 2; break;
        case 'F': case 'I': out = 4; break;
        case 'D': case 'J': out = 8; break;
        default: return invalid("Android fill-array-data requires a primitive array");
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::readArrayElement(AndroidObjectHandle arrayHandle,
                                                        uint32_t index,
                                                        DexResult& out) const {
    out = {};
    const auto* array = object(arrayHandle);
    if (array == nullptr || array->kind != AndroidObjectKind::ObjectArray)
        return invalid("Android array read receiver is not an array");
    if (index >= array->arrayElements.size())
        return core::Status::error(core::StatusCode::InvalidArgument,
                                   "Android array read would throw ArrayIndexOutOfBoundsException");
    out = array->arrayElements[index];
    return core::Status::ok();
}

core::Status AndroidExecutionContext::writeArrayElement(AndroidObjectHandle arrayHandle,
                                                         uint32_t index,
                                                         const DexResult& value) {
    auto* array = mutableObject(arrayHandle);
    if (array == nullptr || array->kind != AndroidObjectKind::ObjectArray)
        return invalid("Android array write receiver is not an array");
    if (index >= array->arrayElements.size()) {
        return core::Status::error(
            core::StatusCode::InvalidArgument,
            "Android array write would throw ArrayIndexOutOfBoundsException: handle=" +
                std::to_string(arrayHandle) + " descriptor=" + array->arrayDescriptor +
                " index=" + std::to_string(index) +
                " length=" + std::to_string(array->arrayElements.size()));
    }
    if (array->arrayElements[index].kind != value.kind)
        return invalid("Android array write value kind does not match component type");
    array->arrayElements[index] = value;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::cachedStringObject(const LoadedDex& dex,
                                                         uint32_t stringIndex,
                                                         AndroidObjectHandle& out) {
    const auto cached = dex.stringObjects.find(stringIndex);
    if (cached != dex.stringObjects.end()) {
        out = cached->second;
        return core::Status::ok();
    }
    std::string value;
    auto status = resolveDexString(dex.bytes, stringIndex, value);
    if (!status) return status;
    AndroidObjectHandle handle = 0;
    status = internString(std::move(value), handle);
    if (!status) return status;
    dex.stringObjects.emplace(stringIndex, handle);
    out = handle;
    return core::Status::ok();
}

const AndroidObjectInfo* AndroidExecutionContext::object(AndroidObjectHandle handle) const noexcept {
    if (handle == 0) return nullptr;
    const size_t index = static_cast<size_t>(handle - 1u);
    return index < objects_.size() ? &objects_[index] : nullptr;
}

AndroidObjectInfo* AndroidExecutionContext::mutableObject(AndroidObjectHandle handle) noexcept {
    if (handle == 0) return nullptr;
    const size_t index = static_cast<size_t>(handle - 1u);
    return index < objects_.size() ? &objects_[index] : nullptr;
}


}  // namespace mosaic::android
