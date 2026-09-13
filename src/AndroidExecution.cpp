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
#include <mosaic/android/AndroidExecution.h>
#include <mosaic/android/AndroidBinaryXml.h>
#include <mosaic/android/AndroidResourceTable.h>
#include <mosaic/android/AndroidResources.h>

#include <mosaic/android/AndroidNativeMethodInvoker.h>
#include <mosaic/android/AndroidPlatformBackend.h>
#include <mosaic/android/ApkPackage.h>
#include <mosaic/android/DexFile.h>
#include <mosaic/android/DexPool.h>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>

namespace mosaic::android {
namespace {

constexpr size_t kMaximumDexBytes = 256u * 1024u * 1024u;
constexpr uint32_t kMaximumHierarchyDepth = 256;
constexpr uint32_t kAccNative = 0x0100u;
constexpr uint32_t kAccAbstract = 0x0400u;

core::Status invalid(std::string_view message) {
    return core::Status::error(core::StatusCode::InvalidFormat, message);
}

core::Status unsupported(std::string_view message) {
    return core::Status::error(core::StatusCode::Unsupported, message);
}

bool isObjectDescriptor(std::string_view descriptor) noexcept {
    return descriptor.size() >= 3 && descriptor.front() == 'L' &&
           descriptor.back() == ';' && descriptor.find('\0') == std::string_view::npos;
}

bool isFrameworkDescriptor(std::string_view descriptor) noexcept {
    return descriptor.starts_with("Landroid/") || descriptor.starts_with("Ljava/") ||
           descriptor.starts_with("Ljavax/");
}

AndroidObjectKind kindForDescriptor(std::string_view descriptor) noexcept {
    if (!descriptor.empty() && descriptor.front() == '[') return AndroidObjectKind::ObjectArray;
    if (descriptor == "Ljava/lang/String;") return AndroidObjectKind::String;
    if (descriptor == "Ljava/lang/Integer;") return AndroidObjectKind::Integer;
    if (descriptor == "Landroid/content/ContentResolver;") return AndroidObjectKind::ContentResolver;
    if (descriptor == "Landroid/widget/TextView;") return AndroidObjectKind::TextView;
    if (descriptor == "Landroid/view/SurfaceView;") return AndroidObjectKind::SurfaceView;
    if (descriptor == "Landroid/view/SurfaceHolder;") return AndroidObjectKind::SurfaceHolder;
    if (descriptor == "Landroid/view/Surface;") return AndroidObjectKind::Surface;
    if (descriptor == "Landroid/view/View;") return AndroidObjectKind::View;
    if (descriptor == "Landroid/app/Activity;") return AndroidObjectKind::Activity;
    if (descriptor.starts_with("Landroid/widget/") || descriptor.starts_with("Landroid/view/"))
        return AndroidObjectKind::View;
    return AndroidObjectKind::Generic;
}

std::string layoutDescriptor(std::string_view tag) {
    if (tag.empty()) return {};
    if (tag == "View") return "Landroid/view/View;";
    std::string body;
    if (tag.find('.') != std::string_view::npos) {
        body.assign(tag);
        std::replace(body.begin(), body.end(), '.', '/');
    } else {
        body = "android/widget/";
        body.append(tag);
    }
    return "L" + body + ";";
}

bool isViewKind(AndroidObjectKind kind) noexcept {
    return kind == AndroidObjectKind::View || kind == AndroidObjectKind::TextView ||
           kind == AndroidObjectKind::SurfaceView;
}

std::string fieldIdentity(const DexFieldReference& reference) {
    return reference.classDescriptor + "->" + reference.name + ":" + reference.typeDescriptor;
}

DexValueKind valueKindForField(std::string_view type) {
    if (type == "J" || type == "D") return DexValueKind::Wide64;
    if (!type.empty() && (type.front() == 'L' || type.front() == '[')) return DexValueKind::ObjectReference;
    return DexValueKind::Int32;
}

std::string methodIdentity(const DexMethodReference& reference) {
    std::string identity;
    identity.reserve(reference.classDescriptor.size() + reference.name.size() +
                     reference.prototypeDescriptor.size() + 2);
    identity.append(reference.classDescriptor);
    identity.append("->");
    identity.append(reference.name);
    identity.append(reference.prototypeDescriptor);
    return identity;
}

}  // namespace

class AndroidExecutionContext::MethodDelegate final : public DexInterpreterDelegate {
public:
    MethodDelegate(AndroidExecutionContext& context,
                   const LoadedDex& callerDex,
                   uint32_t depth) noexcept
        : context_(context), callerDex_(callerDex), depth_(depth) {}

    core::Status invoke(const DexInvokeRequest& request,
                        DexResult& result) override {
        return context_.dispatchInvoke(callerDex_, request, depth_ + 1, result);
    }

    core::Status loadString(const DexStringRequest& request,
                            DexRegister& result) override {
        AndroidObjectHandle handle = 0;
        auto status = context_.cachedStringObject(callerDex_, request.stringIndex, handle);
        if (!status) return status;
        result = handle;
        return core::Status::ok();
    }

    core::Status newInstance(const DexTypeRequest& request,
                             DexRegister& result) override {
        std::string descriptor;
        auto status = context_.cachedTypeDescriptor(callerDex_, request.typeIndex, descriptor);
        if (!status) return status;
        AndroidObjectHandle handle = 0;
        status = context_.allocateObject(descriptor, handle);
        if (!status) return status;
        result = handle;
        return core::Status::ok();
    }

    core::Status isInstanceOf(const DexTypeRequest& request,
                              DexRegister object, bool& result) override {
        return context_.isInstanceOf(callerDex_, request.typeIndex, object, result);
    }

    core::Status newArray(const DexTypeRequest& request, uint32_t length,
                          DexRegister& result) override {
        AndroidObjectHandle handle = 0;
        auto status = context_.newArray(callerDex_, request.typeIndex, length, handle);
        result = handle;
        return status;
    }
    core::Status arrayLength(DexRegister array, uint32_t& result) override {
        return context_.arrayLength(array, result);
    }
    core::Status readArrayElement(DexRegister array, uint32_t index, DexResult& result) override {
        return context_.readArrayElement(array, index, result);
    }
    core::Status writeArrayElement(DexRegister array, uint32_t index, const DexResult& value) override {
        return context_.writeArrayElement(array, index, value);
    }

    core::Status readStaticField(const DexFieldRequest& request, DexResult& result) override {
        return context_.readStaticField(callerDex_, request.fieldIndex, result);
    }
    core::Status writeStaticField(const DexFieldRequest& request, const DexResult& value) override {
        return context_.writeStaticField(callerDex_, request.fieldIndex, value);
    }
    core::Status readInstanceField(const DexFieldRequest& request, DexRegister object, DexResult& result) override {
        return context_.readInstanceField(callerDex_, request.fieldIndex, object, result);
    }
    core::Status writeInstanceField(const DexFieldRequest& request, DexRegister object, const DexResult& value) override {
        return context_.writeInstanceField(callerDex_, request.fieldIndex, object, value);
    }

private:
    AndroidExecutionContext& context_;
    const LoadedDex& callerDex_;
    uint32_t depth_ = 0;
};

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
    object.classDescriptor.assign(classDescriptor);
    objects_.push_back(std::move(object));
    out = objects_.back().handle;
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
    const std::string key = fieldIdentity(reference);
    if (reference.classDescriptor == "Landroid/os/Build$VERSION;" &&
        reference.name == "SDK_INT" && reference.typeDescriptor == "I") {
        out = {DexValueKind::Int32, config_.profile.sdkInt};
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Landroid/os/Build$VERSION;" &&
        reference.name == "RELEASE" && reference.typeDescriptor == "Ljava/lang/String;") {
        AndroidObjectHandle string = 0;
        auto status = internString(config_.profile.release, string);
        if (!status) return status;
        out = {DexValueKind::ObjectReference, string};
        return core::Status::ok();
    }
    if (auto found = staticFields_.find(key); found != staticFields_.end()) {
        out = found->second;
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
    if (objectInfo == nullptr) return invalid("Android instance field write uses null or invalid object");
    if (value.kind != valueKindForField(reference.typeDescriptor)) return invalid("Android instance field write value kind does not match field type");
    objectInfo->instanceFields[fieldIdentity(reference)] = value;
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

    // Application classes retain their DEX superclass chain. Walk it until a
    // framework boundary is reached, matching ART's resolved-class ancestry.
    std::string current = value->classDescriptor;
    for (uint32_t depth = 0; depth < kMaximumHierarchyDepth; ++depth) {
        const LoadedDex* classDex = nullptr;
        DexClassDefinition definition;
        status = findAppClass(current, classDex, definition);
        if (!status) {
            if (status.code == core::StatusCode::NotFound) break;
            return status;
        }
        if (definition.superclassDescriptor.empty()) break;
        current = definition.superclassDescriptor;
        if (current == target) {
            out = true;
            return core::Status::ok();
        }
        if (isFrameworkDescriptor(current)) break;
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
    if (index >= array->arrayElements.size())
        return core::Status::error(core::StatusCode::InvalidArgument,
                                   "Android array write would throw ArrayIndexOutOfBoundsException");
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

std::string_view AndroidExecutionContext::contentViewText() const noexcept {
    if (contentViewHandle_ == 0) return {};
    std::vector<AndroidObjectHandle> pending{contentViewHandle_};
    while (!pending.empty()) {
        const AndroidObjectHandle handle = pending.back();
        pending.pop_back();
        const auto* current = object(handle);
        if (current == nullptr) continue;
        if (!current->textValue.empty()) return current->textValue;
        pending.insert(pending.end(), current->children.rbegin(), current->children.rend());
    }
    return {};
}

core::Status AndroidExecutionContext::inflateXmlNode(const AndroidBinaryXmlNode& node,
                                                     AndroidObjectHandle context,
                                                     AndroidObjectHandle& out) {
    out = 0;
    const std::string descriptor = layoutDescriptor(node.name);
    if (descriptor.empty()) return invalid("Android layout element has no class descriptor");
    auto status = allocateObject(descriptor, out);
    if (!status) return status;
    auto* info = mutableObject(out);
    if (info == nullptr) return core::Status::error(core::StatusCode::InternalError,
                                                    "Android layout allocation lost object handle");
    if (!isViewKind(info->kind)) info->kind = AndroidObjectKind::View;
    info->contextHandle = context;
    for (const auto& attribute : node.attributes) {
        if (attribute.resourceID == 0x010100d0u || attribute.name == "id") {
            if (attribute.dataType == 0x01u || attribute.dataType == 0x10u ||
                attribute.dataType == 0x11u) info->viewID = attribute.data;
        } else if (attribute.name == "text") {
            if (attribute.dataType == 0x03u) {
                info->textValue = attribute.rawValue;
            } else if (attribute.dataType == 0x01u && resourceTable_ != nullptr) {
                std::string text;
                status = resourceTable_->resolveString(attribute.data, text);
                if (!status) return status;
                info->textValue = std::move(text);
            }
        }
    }
    for (const auto& childNode : node.children) {
        AndroidObjectHandle child = 0;
        status = inflateXmlNode(childNode, context, child);
        if (!status) return status;
        info = mutableObject(out);
        if (info == nullptr) return core::Status::error(core::StatusCode::InternalError,
                                                        "Android layout parent was invalidated");
        info->children.push_back(child);
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::inflateLayoutResource(uint32_t resourceID,
                                                            AndroidObjectHandle context,
                                                            AndroidObjectHandle& rootOut) {
    rootOut = 0;
    if (resourceTable_ == nullptr) {
        return core::Status::error(core::StatusCode::NotFound,
                                   "Android application has no resources.arsc");
    }
    std::string member;
    auto status = resourceTable_->resolveFilePath(resourceID, member);
    if (!status) return status;
    std::shared_ptr<AndroidBinaryXmlDocument> document;
    status = AndroidBinaryXmlDocument::loadFromApk(config_.apkPath, member, document);
    if (!status) return status;
    if (document == nullptr || document->root() == nullptr) return invalid("Android layout resource has no root element");
    return inflateXmlNode(*document->root(), context, rootOut);
}

AndroidObjectHandle AndroidExecutionContext::findViewById(AndroidObjectHandle root,
                                                           uint32_t viewID) const noexcept {
    if (root == 0 || viewID == 0) return 0;
    std::vector<AndroidObjectHandle> pending{root};
    while (!pending.empty()) {
        const AndroidObjectHandle handle = pending.back();
        pending.pop_back();
        const auto* current = object(handle);
        if (current == nullptr) continue;
        if (current->viewID == viewID) return handle;
        pending.insert(pending.end(), current->children.rbegin(), current->children.rend());
    }
    return 0;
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

core::Status AndroidExecutionContext::formatStringResource(uint32_t resourceID,
                                                         AndroidObjectHandle arguments,
                                                         std::string& out) const {
    out.clear();
    if (resourceTable_ == nullptr) return invalid("Android resource table is unavailable");
    std::string format;
    auto status = resourceTable_->resolveString(resourceID, format);
    if (!status) return status;
    if (arguments == 0) {
        out = std::move(format);
        return core::Status::ok();
    }
    const auto* array = object(arguments);
    if (array == nullptr || array->kind != AndroidObjectKind::ObjectArray ||
        array->arrayDescriptor != "[Ljava/lang/Object;") {
        return invalid("Resources.getString formatting arguments are not Object[]");
    }

    size_t automaticIndex = 0;
    for (size_t cursor = 0; cursor < format.size();) {
        if (format[cursor] != '%') {
            out.push_back(format[cursor++]);
            continue;
        }
        if (cursor + 1 < format.size() && format[cursor + 1] == '%') {
            out.push_back('%');
            cursor += 2;
            continue;
        }
        ++cursor;
        size_t argumentIndex = automaticIndex;
        size_t number = 0;
        const size_t numberStart = cursor;
        while (cursor < format.size() && format[cursor] >= '0' && format[cursor] <= '9') {
            number = number * 10u + static_cast<size_t>(format[cursor] - '0');
            ++cursor;
        }
        if (cursor < format.size() && cursor > numberStart && format[cursor] == '$') {
            if (number == 0) return invalid("Android string format uses argument index zero");
            argumentIndex = number - 1u;
            ++cursor;
        } else if (cursor == numberStart) {
            ++automaticIndex;
        } else {
            return unsupported("Android string format width/flags are not implemented yet");
        }
        if (cursor >= format.size()) return invalid("Android string format specifier is truncated");
        const char conversion = format[cursor++];
        if (argumentIndex >= array->arrayElements.size())
            return invalid("Android string format argument index exceeds Object[]");
        const DexResult& slot = array->arrayElements[argumentIndex];
        if (slot.kind != DexValueKind::ObjectReference)
            return invalid("Android string format Object[] contains non-reference slot");
        const auto* value = object(static_cast<AndroidObjectHandle>(slot.bits));
        if (conversion == 's') {
            if (value == nullptr) out.append("null");
            else if (value->kind == AndroidObjectKind::String) out.append(value->stringValue);
            else if (value->kind == AndroidObjectKind::Integer) out.append(std::to_string(value->intValue));
            else return unsupported("Android %s formatting needs Object.toString support for this type");
        } else if (conversion == 'd') {
            if (value == nullptr || value->kind != AndroidObjectKind::Integer)
                return invalid("Android %d formatting requires boxed Integer");
            out.append(std::to_string(value->intValue));
        } else {
            return unsupported(std::string("Android string format conversion is not implemented: %") + conversion);
        }
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchFramework(
    const DexMethodReference& reference,
    const DexInvokeRequest& request,
    DexResult& result) {
    result = {};

    if (reference.classDescriptor == "Landroid/app/Activity;" &&
        reference.name == "onCreate" &&
        reference.prototypeDescriptor == "(Landroid/os/Bundle;)V") {
        if (request.argumentWords.size() != 2 || request.argumentWords[0] == 0) {
            return invalid("Activity.onCreate requires receiver and Bundle word");
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.name == "<init>" && !request.argumentWords.empty()) {
        auto* receiver = mutableObject(request.argumentWords[0]);
        if (receiver == nullptr) return invalid("Android constructor receiver is invalid");

        if (reference.classDescriptor == "Landroid/widget/TextView;" &&
            reference.prototypeDescriptor == "(Landroid/content/Context;)V") {
            if (request.argumentWords.size() != 2 || request.argumentWords[1] == 0) {
                return invalid("TextView(Context) requires a non-null Context");
            }
            receiver->kind = AndroidObjectKind::TextView;
            receiver->contextHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/view/SurfaceView;" &&
            reference.prototypeDescriptor == "(Landroid/content/Context;)V") {
            if (request.argumentWords.size() != 2 || request.argumentWords[1] == 0) {
                return invalid("SurfaceView(Context) requires a non-null Context");
            }
            const auto* context = object(request.argumentWords[1]);
            if (context == nullptr || context->kind != AndroidObjectKind::Activity) {
                return invalid("SurfaceView(Context) currently requires an Activity Context");
            }
            receiver->kind = AndroidObjectKind::SurfaceView;
            receiver->contextHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/view/View;" &&
            reference.prototypeDescriptor == "(Landroid/content/Context;)V") {
            if (request.argumentWords.size() != 2 || request.argumentWords[1] == 0) {
                return invalid("View(Context) requires a non-null Context");
            }
            receiver->kind = AndroidObjectKind::View;
            receiver->contextHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }

        if (reference.classDescriptor == "Ljava/lang/Object;" ||
            reference.classDescriptor == "Landroid/content/ContextWrapper;" ||
            reference.classDescriptor == "Landroid/view/ContextThemeWrapper;" ||
            reference.classDescriptor == "Landroid/app/Activity;") {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Landroid/view/SurfaceView;" &&
        reference.name == "getHolder" &&
        reference.prototypeDescriptor == "()Landroid/view/SurfaceHolder;") {
        if (request.argumentWords.size() != 1 || request.argumentWords[0] == 0) {
            return invalid("SurfaceView.getHolder requires a receiver");
        }
        AndroidObjectHandle surface = 0;
        auto status = ensureSurfaceForView(request.argumentWords[0], surface);
        if (!status) return status;
        const auto* view = object(request.argumentWords[0]);
        if (view == nullptr || view->relatedHandle == 0) {
            return invalid("SurfaceView.getHolder lost its SurfaceHolder relation");
        }
        result.kind = DexValueKind::ObjectReference;
        result.bits = view->relatedHandle;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/view/SurfaceHolder;" &&
        reference.name == "getSurface" &&
        reference.prototypeDescriptor == "()Landroid/view/Surface;") {
        if (request.argumentWords.size() != 1 || request.argumentWords[0] == 0) {
            return invalid("SurfaceHolder.getSurface requires a receiver");
        }
        const auto* holder = object(request.argumentWords[0]);
        if (holder == nullptr || holder->kind != AndroidObjectKind::SurfaceHolder ||
            holder->relatedHandle == 0 || nativeWindowForSurface(holder->relatedHandle) == nullptr) {
            return invalid("SurfaceHolder.getSurface has no live Mosaic Surface");
        }
        result.kind = DexValueKind::ObjectReference;
        result.bits = holder->relatedHandle;
        return core::Status::ok();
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

    if ((reference.classDescriptor == "Landroid/app/Activity;" ||
         reference.classDescriptor == "Landroid/content/Context;") &&
        reference.name == "getString" &&
        reference.prototypeDescriptor == "(I)Ljava/lang/String;") {
        if (request.argumentWords.size() != 2)
            return invalid("Context.getString(int) requires receiver and resource ID");
        std::string text;
        auto status = formatStringResource(request.argumentWords[1], 0, text);
        if (!status) return status;
        AndroidObjectHandle string = 0;
        status = internString(std::move(text), string);
        if (!status) return status;
        result.kind = DexValueKind::ObjectReference;
        result.bits = string;
        return core::Status::ok();
    }

    if ((reference.classDescriptor == "Landroid/app/Activity;" ||
         reference.classDescriptor == "Landroid/content/Context;") &&
        reference.name == "getString" &&
        reference.prototypeDescriptor == "(I[Ljava/lang/Object;)Ljava/lang/String;") {
        if (request.argumentWords.size() != 3)
            return invalid("Context.getString(int,Object[]) requires receiver, resource ID and arguments");
        std::string text;
        auto status = formatStringResource(request.argumentWords[1], request.argumentWords[2], text);
        if (!status) return status;
        AndroidObjectHandle string = 0;
        status = internString(std::move(text), string);
        if (!status) return status;
        result.kind = DexValueKind::ObjectReference;
        result.bits = string;
        return core::Status::ok();
    }

    if ((reference.classDescriptor == "Landroid/view/View;" ||
         reference.classDescriptor == "Landroid/widget/TextView;") &&
        reference.name == "setOnLongClickListener" &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnLongClickListener;)V") {
        if (request.argumentWords.size() != 2)
            return invalid("View.setOnLongClickListener requires receiver and listener");
        auto* view = mutableObject(request.argumentWords[0]);
        if (view == nullptr || !isViewKind(view->kind))
            return invalid("View.setOnLongClickListener receiver is not a View");
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("View.setOnLongClickListener listener handle is invalid");
        view->longClickListenerHandle = request.argumentWords[1];
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/widget/TextView;" &&
        reference.name == "setText" &&
        reference.prototypeDescriptor == "(I)V") {
        if (request.argumentWords.size() != 2) {
            return invalid("TextView.setText(int) requires receiver and resource ID");
        }
        auto* view = mutableObject(request.argumentWords[0]);
        if (view == nullptr || view->kind != AndroidObjectKind::TextView) {
            return invalid("TextView.setText(int) receiver is not a TextView");
        }
        std::string text;
        auto status = resolveAndroidFrameworkString(request.argumentWords[1], text);
        if (!status) {
            const auto decoded = decodeAndroidResourceID(request.argumentWords[1]);
            if (decoded.package == 0x7fu) {
                return unsupported("TextView.setText app resource requires resources.arsc resolution");
            }
            return status;
        }
        view->textValue = std::move(text);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/widget/TextView;" &&
        reference.name == "setText" &&
        reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)V") {
        if (request.argumentWords.size() != 2) {
            return invalid("TextView.setText requires receiver and CharSequence");
        }
        auto* view = mutableObject(request.argumentWords[0]);
        if (view == nullptr || view->kind != AndroidObjectKind::TextView) {
            return invalid("TextView.setText receiver is not a TextView");
        }
        if (request.argumentWords[1] == 0) {
            view->textValue.clear();
        } else {
            const auto* text = object(request.argumentWords[1]);
            if (text == nullptr || text->kind != AndroidObjectKind::String) {
                return unsupported("TextView.setText currently supports String CharSequence values");
            }
            view->textValue = text->stringValue;
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/app/Activity;" &&
        reference.name == "setContentView" &&
        reference.prototypeDescriptor == "(I)V") {
        if (request.argumentWords.size() != 2 || request.argumentWords[0] == 0 ||
            request.argumentWords[1] == 0) {
            return invalid("Activity.setContentView(int) requires Activity and layout resource ID");
        }
        const auto* activity = object(request.argumentWords[0]);
        if (activity == nullptr || activity->kind != AndroidObjectKind::Activity) {
            return invalid("Activity.setContentView(int) receiver is not an Activity");
        }
        AndroidObjectHandle root = 0;
        auto status = inflateLayoutResource(request.argumentWords[1], request.argumentWords[0], root);
        if (!status) return status;
        contentViewHandle_ = root;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.name == "findViewById" &&
        reference.prototypeDescriptor == "(I)Landroid/view/View;" &&
        request.argumentWords.size() == 2 && request.argumentWords[0] != 0) {
        const auto* receiver = object(request.argumentWords[0]);
        if (receiver == nullptr) return invalid("findViewById receiver is invalid");
        AndroidObjectHandle searchRoot = request.argumentWords[0];
        if (receiver->kind == AndroidObjectKind::Activity) searchRoot = contentViewHandle_;
        if (searchRoot != 0 && receiver->kind != AndroidObjectKind::Activity &&
            !isViewKind(receiver->kind)) {
            return invalid("findViewById receiver is not Activity or View");
        }
        result.kind = DexValueKind::ObjectReference;
        result.bits = findViewById(searchRoot, request.argumentWords[1]);
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/app/Activity;" &&
        reference.name == "setContentView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;)V") {
        if (request.argumentWords.size() != 2 || request.argumentWords[0] == 0 ||
            request.argumentWords[1] == 0) {
            return invalid("Activity.setContentView requires Activity and View");
        }
        const auto* activity = object(request.argumentWords[0]);
        const auto* view = object(request.argumentWords[1]);
        if (activity == nullptr || activity->kind != AndroidObjectKind::Activity ||
            view == nullptr || !isViewKind(view->kind)) {
            return invalid("Activity.setContentView received incompatible object handles");
        }
        contentViewHandle_ = request.argumentWords[1];
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.name == "getContentResolver" &&
        reference.prototypeDescriptor == "()Landroid/content/ContentResolver;" &&
        !request.argumentWords.empty() && request.argumentWords[0] != 0) {
        if (object(request.argumentWords[0]) == nullptr) {
            return invalid("Context.getContentResolver receiver is invalid");
        }
        AndroidObjectHandle resolver = 0;
        auto status = allocateObject("Landroid/content/ContentResolver;", resolver);
        if (!status) return status;
        auto* resolverObject = mutableObject(resolver);
        if (resolverObject == nullptr) return invalid("ContentResolver allocation lost object handle");
        resolverObject->contextHandle = request.argumentWords[0];
        result.kind = DexValueKind::ObjectReference;
        result.bits = resolver;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/provider/Settings$Secure;" &&
        reference.name == "getString" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/ContentResolver;Ljava/lang/String;)Ljava/lang/String;") {
        if (request.argumentWords.size() != 2) {
            return invalid("Settings.Secure.getString requires ContentResolver and name");
        }
        const auto* resolver = object(request.argumentWords[0]);
        const auto* name = object(request.argumentWords[1]);
        if (resolver == nullptr || resolver->kind != AndroidObjectKind::ContentResolver ||
            name == nullptr || name->kind != AndroidObjectKind::String) {
            return invalid("Settings.Secure.getString arguments are invalid");
        }
        if (name->stringValue != "android_id") {
            return unsupported("Settings.Secure key is not implemented: " + name->stringValue);
        }
        AndroidObjectHandle value = 0;
        auto status = internString(config_.profile.androidId, value);
        if (!status) return status;
        result.kind = DexValueKind::ObjectReference;
        result.bits = value;
        return core::Status::ok();
    }

    if (reference.name == "getApplicationContext" &&
        reference.prototypeDescriptor == "()Landroid/content/Context;" &&
        !request.argumentWords.empty() && request.argumentWords[0] != 0) {
        result.kind = DexValueKind::ObjectReference;
        result.bits = request.argumentWords[0];
        return core::Status::ok();
    }

    return unsupported(std::string("Android framework method is not implemented yet: ") +
                       methodIdentity(reference));
}

core::Status AndroidExecutionContext::dispatchInvoke(const LoadedDex& callerDex,
                                                      const DexInvokeRequest& request,
                                                      uint32_t depth,
                                                      DexResult& result) {
    if (depth > config_.maximumCallDepth) {
        return unsupported("Android interpreted call depth exceeded runtime limit");
    }

    DexMethodReference reference;
    auto status = cachedMethodReference(callerDex, request.methodIndex, reference);
    if (!status) return status;

    const LoadedDex* targetDex = nullptr;
    DexMethodDefinition targetMethod;

    switch (request.kind) {
        case DexInvokeKind::Virtual:
        case DexInvokeKind::Interface: {
            if (request.argumentWords.empty()) {
                return invalid("Android virtual/interface invoke has no receiver");
            }
            std::string frameworkClass;
            status = resolveVirtualTarget(request.argumentWords[0], reference.name,
                                          reference.prototypeDescriptor,
                                          targetDex, targetMethod, frameworkClass);
            if (!status) return status;
            if (targetDex != nullptr) {
                return executeDefinedMethodInternal(*targetDex, targetMethod,
                                                    request.argumentWords, depth, result);
            }
            if (!isFrameworkDescriptor(reference.classDescriptor) && !frameworkClass.empty()) {
                reference.classDescriptor = std::move(frameworkClass);
            }
            return dispatchFramework(reference, request, result);
        }

        case DexInvokeKind::Super:
        case DexInvokeKind::Direct:
        case DexInvokeKind::Static:
            status = findAppMethod(reference.classDescriptor, reference.name,
                                   reference.prototypeDescriptor, targetDex, targetMethod);
            if (status) {
                return executeDefinedMethodInternal(*targetDex, targetMethod,
                                                    request.argumentWords, depth, result);
            }
            if (status.code != core::StatusCode::NotFound) return status;
            return dispatchFramework(reference, request, result);
    }

    return unsupported("Android invoke dispatch category is unsupported");
}

core::Status AndroidExecutionContext::executeDefinedMethodInternal(
    const LoadedDex& dex,
    const DexMethodDefinition& method,
    std::span<const DexRegister> incomingWords,
    uint32_t depth,
    DexResult& result) {
    result = {};
    if (depth > config_.maximumCallDepth) {
        return unsupported("Android interpreted call depth exceeded runtime limit");
    }
    if ((method.accessFlags & kAccAbstract) != 0) {
        return unsupported("Android attempted to execute an abstract application method");
    }
    if ((method.accessFlags & kAccNative) != 0) {
        if (method.codeOffset != 0) {
            return invalid("Android native DEX method unexpectedly has a code_item");
        }
        auto invoker = nativeMethodInvoker_.lock();
        if (!invoker) {
            return unsupported("Android application native/JNI method has no attached native invoker");
        }
        return invoker->invokeNativeMethod(method, incomingWords, result);
    }
    if (method.codeOffset == 0) {
        return invalid("Android non-native application method has no code_item");
    }

    DexCodeItemView code;
    auto status = parseDexCodeItem(dex.bytes, method.codeOffset, code);
    if (!status) return status;
    if (incomingWords.size() != code.insSize) {
        return invalid("Android interpreted call argument words do not match code_item ins_size");
    }

    DexFrame frame;
    frame.registers.resize(code.registersSize, 0);
    const size_t firstIncoming = frame.registers.size() - code.insSize;
    std::copy(incomingWords.begin(), incomingWords.end(),
              frame.registers.begin() + static_cast<std::ptrdiff_t>(firstIncoming));

    MethodDelegate delegate(*this, dex, depth);
    DexInterpreterOutcome outcome;
    status = interpretDexCode(code, frame, &delegate,
                              config_.maximumStepsPerMethod, outcome);
    if (!status) {
        return core::Status::error(
            status.code,
            "Android DEX method " + method.classDescriptor + "->" + method.name +
                method.prototypeDescriptor + ": " + status.message);
    }
    if (outcome.exit != DexInterpreterExit::Returned) {
        return core::Status::error(core::StatusCode::InternalError,
                                   "Android interpreted method ended without a return");
    }
    result = outcome.result;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::executeDefinedMethod(
    std::string_view dexEntryName,
    const DexMethodDefinition& method,
    std::span<const DexRegister> incomingWords,
    DexResult& result) {
    const auto* dex = dexByName(dexEntryName);
    if (dex == nullptr) {
        return core::Status::error(core::StatusCode::NotFound,
                                   "Android method owner DEX is not loaded");
    }
    return executeDefinedMethodInternal(*dex, method, incomingWords, 0, result);
}

core::Status AndroidExecutionContext::executeActivityOnCreate(
    std::string_view launcherClassDescriptor,
    const DexApkMethodDefinition& method,
    AndroidObjectHandle activity,
    AndroidObjectHandle savedInstanceState) {
    auto* objectInfo = mutableObject(activity);
    if (objectInfo == nullptr || objectInfo->classDescriptor != launcherClassDescriptor) {
        return invalid("Android launcher Activity handle has the wrong runtime class");
    }
    objectInfo->kind = AndroidObjectKind::Activity;

    const DexRegister incoming[] = {activity, savedInstanceState};
    DexResult result;
    auto status = executeDefinedMethod(method.dexEntryName, method.method, incoming, result);
    if (!status) return status;
    if (result.kind != DexValueKind::Void) {
        return invalid("Android Activity.onCreate returned a non-void value");
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
