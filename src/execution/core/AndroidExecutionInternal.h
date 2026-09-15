/*
 * MosaicAndroid — private execution helpers shared across implementation units.
 * SPDX-License-Identifier: AGPL-3.0-only
 */
#pragma once

#include <mosaicandroid/execution/AndroidExecution.h>

#include <algorithm>
#include <string>
#include <string_view>

namespace mosaic::android::execution_detail {


constexpr size_t kMaximumDexBytes = 256u * 1024u * 1024u;
constexpr uint32_t kMaximumHierarchyDepth = 256;
constexpr uint32_t kAccNative = 0x0100u;
constexpr uint32_t kAccAbstract = 0x0400u;

inline core::Status invalid(std::string_view message) {
    return core::Status::error(core::StatusCode::InvalidFormat, message);
}

inline core::Status unsupported(std::string_view message) {
    return core::Status::error(core::StatusCode::Unsupported, message);
}

inline bool isObjectDescriptor(std::string_view descriptor) noexcept {
    return descriptor.size() >= 3 && descriptor.front() == 'L' &&
           descriptor.back() == ';' && descriptor.find('\0') == std::string_view::npos;
}

inline bool isFrameworkDescriptor(std::string_view descriptor) noexcept {
    return descriptor.starts_with("Landroid/") || descriptor.starts_with("Ljava/") ||
           descriptor.starts_with("Ljavax/");
}

inline AndroidObjectKind kindForDescriptor(std::string_view descriptor) noexcept {
    if (!descriptor.empty() && descriptor.front() == '[') return AndroidObjectKind::ObjectArray;
    if (descriptor == "Ljava/lang/String;") return AndroidObjectKind::String;
    if (descriptor == "Ljava/lang/Class;") return AndroidObjectKind::Class;
    if (descriptor == "Ljava/lang/Integer;") return AndroidObjectKind::Integer;
    if (descriptor == "Landroid/content/ContentResolver;") return AndroidObjectKind::ContentResolver;
    if (descriptor == "Landroid/os/Bundle;" || descriptor == "Landroid/os/BaseBundle;") return AndroidObjectKind::Bundle;
    if (descriptor == "Landroid/widget/TextView;") return AndroidObjectKind::TextView;
    if (descriptor == "Landroid/view/SurfaceView;") return AndroidObjectKind::SurfaceView;
    if (descriptor == "Landroid/view/SurfaceHolder;") return AndroidObjectKind::SurfaceHolder;
    if (descriptor == "Landroid/view/Surface;") return AndroidObjectKind::Surface;
    if (descriptor == "Landroid/view/View;") return AndroidObjectKind::View;
    if (descriptor == "Landroid/app/Activity;") return AndroidObjectKind::Activity;
    if (descriptor == "Landroid/app/Application;") return AndroidObjectKind::Application;
    if (descriptor == "Landroid/webkit/WebView;") return AndroidObjectKind::WebView;
    if (descriptor.starts_with("Landroid/widget/") || descriptor.starts_with("Landroid/view/"))
        return AndroidObjectKind::View;
    return AndroidObjectKind::Generic;
}

inline std::string layoutDescriptor(std::string_view tag) {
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

inline bool isViewKind(AndroidObjectKind kind) noexcept {
    return kind == AndroidObjectKind::View || kind == AndroidObjectKind::TextView ||
           kind == AndroidObjectKind::SurfaceView || kind == AndroidObjectKind::WebView;
}

inline bool isJavaMapDescriptor(std::string_view descriptor) noexcept {
    return descriptor == "Ljava/util/Map;" ||
           descriptor == "Ljava/util/HashMap;" ||
           descriptor == "Ljava/util/LinkedHashMap;" ||
           descriptor == "Ljava/util/WeakHashMap;" ||
           descriptor == "Ljava/util/TreeMap;" ||
           descriptor == "Ljava/util/concurrent/ConcurrentHashMap;" ||
           descriptor == "Ljava/util/Collections$SynchronizedMap;";
}

inline bool isJavaListDescriptor(std::string_view descriptor) noexcept {
    return descriptor == "Ljava/util/Collection;" ||
           descriptor == "Ljava/util/List;" ||
           descriptor == "Ljava/util/ArrayList;" ||
           descriptor == "Ljava/util/LinkedList;" ||
           descriptor == "Ljava/util/Vector;" ||
           descriptor == "Ljava/util/Collections$UnmodifiableList;" ||
           descriptor == "Ljava/util/concurrent/CopyOnWriteArrayList;";
}

inline bool isJavaIteratorDescriptor(std::string_view descriptor) noexcept {
    return descriptor == "Ljava/util/Iterator;" ||
           descriptor == "Ljava/util/ListIterator;";
}

inline bool isJavaSetDescriptor(std::string_view descriptor) noexcept {
    return descriptor == "Ljava/util/Set;" ||
           descriptor == "Ljava/util/HashSet;" ||
           descriptor == "Ljava/util/LinkedHashSet;" ||
           descriptor == "Ljava/util/concurrent/CopyOnWriteArraySet;";
}

inline bool isJavaDequeDescriptor(std::string_view descriptor) noexcept {
    return descriptor == "Ljava/util/Queue;" ||
           descriptor == "Ljava/util/Deque;" ||
           descriptor == "Ljava/util/ArrayDeque;" ||
           descriptor == "Ljava/util/concurrent/BlockingQueue;" ||
           descriptor == "Ljava/util/concurrent/BlockingDeque;" ||
           descriptor == "Ljava/util/concurrent/SynchronousQueue;" ||
           descriptor == "Ljava/util/concurrent/ArrayBlockingQueue;" ||
           descriptor == "Ljava/util/concurrent/LinkedBlockingQueue;" ||
           descriptor == "Ljava/util/concurrent/LinkedBlockingDeque;" ||
           descriptor == "Ljava/util/concurrent/ConcurrentLinkedQueue;";
}

inline std::string fieldIdentity(const DexFieldReference& reference) {
    return reference.classDescriptor + "->" + reference.name + ":" + reference.typeDescriptor;
}

inline DexValueKind valueKindForField(std::string_view type) {
    if (type == "J" || type == "D") return DexValueKind::Wide64;
    if (!type.empty() && (type.front() == 'L' || type.front() == '[')) return DexValueKind::ObjectReference;
    return DexValueKind::Int32;
}

inline std::string methodIdentity(const DexMethodReference& reference) {
    std::string identity;
    identity.reserve(reference.classDescriptor.size() + reference.name.size() +
                     reference.prototypeDescriptor.size() + 2);
    identity.append(reference.classDescriptor);
    identity.append("->");
    identity.append(reference.name);
    identity.append(reference.prototypeDescriptor);
    return identity;
}

inline std::string binaryClassName(std::string_view descriptor) {
    if (descriptor.size() >= 2 && descriptor.front() == 'L' && descriptor.back() == ';') {
        std::string name(descriptor.substr(1, descriptor.size() - 2));
        std::replace(name.begin(), name.end(), '/', '.');
        return name;
    }
    if (!descriptor.empty() && descriptor.front() == '[') {
        std::string name(descriptor);
        std::replace(name.begin(), name.end(), '/', '.');
        return name;
    }
    return std::string(descriptor);
}


}  // namespace mosaic::android::execution_detail
