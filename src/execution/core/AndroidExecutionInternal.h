/*
 * MosaicAndroid — private execution helpers shared across implementation units.
 * SPDX-License-Identifier: AGPL-3.0-only
 */
#pragma once

#include <mosaicandroid/execution/AndroidExecution.h>

#include "JavaValueFormat.h"

#include <algorithm>
#include <bit>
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

// AOSP's LayoutInflater resolves a bare XML tag through these packages in order; the base
// LayoutInflater ends with android.view., which is how <ViewStub> and <TextureView> resolve
// while <TextView> resolves through android.widget.
inline std::span<const std::string_view> layoutTagPrefixes() noexcept {
    using namespace std::literals;
    static constexpr std::array prefixes{"android.widget."sv, "android.webkit."sv,
                                         "android.app."sv, "android.view."sv};
    return prefixes;
}

inline std::string descriptorForTypeName(std::string_view name) {
    std::string body(name);
    std::replace(body.begin(), body.end(), '.', '/');
    return "L" + body + ";";
}

/// Candidate descriptors for one layout tag, most specific package first. A tag containing
/// a dot is already fully qualified and yields a single candidate.
inline std::vector<std::string> layoutTagCandidates(std::string_view tag) {
    std::vector<std::string> candidates;
    if (tag.empty()) return candidates;
    if (tag.find('.') != std::string_view::npos) {
        candidates.push_back(descriptorForTypeName(tag));
        return candidates;
    }
    for (const auto prefix : layoutTagPrefixes())
        candidates.push_back(descriptorForTypeName(std::string(prefix) + std::string(tag)));
    return candidates;
}

inline bool isViewKind(AndroidObjectKind kind) noexcept {
    return kind == AndroidObjectKind::View || kind == AndroidObjectKind::TextView ||
           kind == AndroidObjectKind::SurfaceView || kind == AndroidObjectKind::WebView;
}

// Text metrics are host-neutral: until a real font engine is available, both the layout pass
// and android.graphics.Paint measure text from the same deterministic advance and line-height
// ratios so guest-visible numbers stay self-consistent.
constexpr float kTextAdvanceRatio = 0.56f;
constexpr float kTextAscentRatio = 0.80f;
constexpr float kTextDescentRatio = 0.35f;

inline float measureTextAdvance(uint32_t textSizePx, size_t utf16Units) noexcept {
    return static_cast<float>(utf16Units) * textSizePx * kTextAdvanceRatio;
}

inline float measureTextLineHeight(uint32_t textSizePx) noexcept {
    return textSizePx * (kTextAscentRatio + kTextDescentRatio);
}

// Guest-visible path handling shared by java.io.File and java.nio.file: paths are
// normalized lexically so both APIs report the same identity for the same file.
inline std::string normalizedGuestPath(std::string_view value) {
    if (value.empty()) return {};
    return std::filesystem::path(value).lexically_normal().generic_string();
}

inline std::string guestAbsolutePath(std::string_view value) {
    if (value.empty()) return "/";
    const std::filesystem::path path(value);
    if (path.is_absolute()) return path.lexically_normal().generic_string();
    return (std::filesystem::path("/") / path).lexically_normal().generic_string();
}

inline std::string joinGuestPath(std::string_view parent, std::string_view child) {
    if (parent.empty()) return normalizedGuestPath(child);
    if (child.empty()) return normalizedGuestPath(parent);
    return (std::filesystem::path(parent) / std::filesystem::path(child))
        .lexically_normal()
        .generic_string();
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
           descriptor == "Ljava/util/Stack;" ||
           descriptor == "Ljava/util/Arrays$ArrayList;" ||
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
           descriptor == "Ljava/util/TreeSet;" ||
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

// Descriptors the java.util collection semantics can actually dispatch. It intentionally
// excludes abstract library types such as java.util.AbstractCollection: a virtual call may
// name one of those while the receiver is the concrete collection holding the state, and
// the dispatcher resolves that by keying on the receiver.
inline bool isJavaCollectionSemanticDescriptor(std::string_view descriptor) noexcept {
    return isJavaMapDescriptor(descriptor) || isJavaListDescriptor(descriptor) ||
           isJavaSetDescriptor(descriptor) || isJavaDequeDescriptor(descriptor);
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

// Shared UTF-16 <-> UTF-8 conversion. Java strings are sequences of UTF-16 units, so every
// java.lang semantic that materializes text (String, StringBuilder, Character, text views)
// has to agree on the same encoding rules.
inline bool decodeUtf16(std::string_view input, std::u16string& out) {
    out.clear();
    for (size_t i = 0; i < input.size();) {
        uint32_t cp = 0;
        const uint8_t lead = static_cast<uint8_t>(input[i]);
        size_t count = 0;
        if (lead < 0x80) { cp = lead; count = 1; }
        else if ((lead & 0xe0u) == 0xc0u) { cp = lead & 0x1fu; count = 2; }
        else if ((lead & 0xf0u) == 0xe0u) { cp = lead & 0x0fu; count = 3; }
        else if ((lead & 0xf8u) == 0xf0u) { cp = lead & 0x07u; count = 4; }
        else return false;
        if (i + count > input.size()) return false;
        for (size_t j = 1; j < count; ++j) {
            const uint8_t ch = static_cast<uint8_t>(input[i + j]);
            if ((ch & 0xc0u) != 0x80u) return false;
            cp = (cp << 6u) | (ch & 0x3fu);
        }
        if ((count == 2 && cp < 0x80u) || (count == 3 && cp < 0x800u) ||
            (count == 4 && cp < 0x10000u) || cp > 0x10ffffu ||
            (cp >= 0xd800u && cp <= 0xdfffu)) return false;
        if (cp <= 0xffffu) out.push_back(static_cast<char16_t>(cp));
        else {
            cp -= 0x10000u;
            out.push_back(static_cast<char16_t>(0xd800u + (cp >> 10u)));
            out.push_back(static_cast<char16_t>(0xdc00u + (cp & 0x3ffu)));
        }
        i += count;
    }
    return true;
}

inline void appendUtf8CodePoint(std::string& out, uint32_t cp) {
    if (cp < 0x80u) out.push_back(static_cast<char>(cp));
    else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xc0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xe0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
    } else {
        out.push_back(static_cast<char>(0xf0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
    }
}

inline std::string encodeUtf16(std::u16string_view input) {
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        uint32_t cp = input[i];
        if (cp >= 0xd800u && cp <= 0xdbffu && i + 1 < input.size()) {
            const uint32_t low = input[i + 1];
            if (low >= 0xdc00u && low <= 0xdfffu) {
                cp = 0x10000u + ((cp - 0xd800u) << 10u) + (low - 0xdc00u);
                ++i;
            }
        }
        appendUtf8CodePoint(out, cp);
    }
    return out;
}

inline std::string encodeUtf16Unit(char16_t unit) {
    std::string out;
    appendUtf8CodePoint(out, unit);
    return out;
}

/// java.lang.Object.toString for values Mosaic does not model with a dedicated semantic:
/// java.lang.String and the boxed primitives keep their textual value, everything else keeps
/// the ClassName@identityHashCode form the Java core also reports.
inline std::string javaObjectTextValue(const AndroidObjectInfo& value,
                                       AndroidObjectHandle handle) {
    switch (value.kind) {
        case AndroidObjectKind::String: return value.stringValue;
        case AndroidObjectKind::Boolean: return value.intValue ? "true" : "false";
        case AndroidObjectKind::Integer: return std::to_string(value.intValue);
        default: break;
    }
    if (value.classDescriptor == "Ljava/lang/Character;")
        return encodeUtf16Unit(static_cast<char16_t>(value.intValue));
    if (value.classDescriptor == "Ljava/lang/Float;" && value.intValue != 0)
        return java_format::javaFloatString(
            std::bit_cast<float>(static_cast<uint32_t>(value.intValue)));
    return binaryClassName(value.classDescriptor) + "@" + std::to_string(handle);
}


}  // namespace mosaic::android::execution_detail
