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

#include <array>
#include <span>
#include "../core/AndroidExecutionInternal.h"
#include "AndroidFrameworkHierarchy.generated.h"
#include "JavaBaseHierarchy.generated.h"
#include "../../dex/metadata/DexIndex.h"

namespace mosaic::android {
using namespace execution_detail;

namespace {

std::span<const std::string_view> frameworkDirectSupertypes(std::string_view descriptor) {
    using namespace std::literals;
    static constexpr std::array activity{"Landroid/view/ContextThemeWrapper;"sv};
    static constexpr std::array application{"Landroid/content/ContextWrapper;"sv};
    static constexpr std::array contextThemeWrapper{"Landroid/content/ContextWrapper;"sv};
    static constexpr std::array contextWrapper{"Landroid/content/Context;"sv};
    static constexpr std::array textView{"Landroid/view/View;"sv};
    static constexpr std::array imageView{"Landroid/view/View;"sv};
    static constexpr std::array imageButton{"Landroid/widget/ImageView;"sv};
    static constexpr std::array surfaceView{"Landroid/view/View;"sv};
    static constexpr std::array viewGroup{"Landroid/view/View;"sv};
    static constexpr std::array frameLayout{"Landroid/view/ViewGroup;"sv};
    static constexpr std::array marginLayoutParams{"Landroid/view/ViewGroup$LayoutParams;"sv};
    static constexpr std::array linearLayoutParams{"Landroid/view/ViewGroup$MarginLayoutParams;"sv};
    static constexpr std::array frameLayoutParams{"Landroid/view/ViewGroup$MarginLayoutParams;"sv};
    static constexpr std::array linearLayout{"Landroid/view/ViewGroup;"sv};
    static constexpr std::array decorView{"Landroid/view/ViewGroup;"sv};
    static constexpr std::array string{"Ljava/lang/Object;"sv, "Ljava/lang/CharSequence;"sv};
    static constexpr std::array throwable{"Ljava/lang/Object;"sv};
    static constexpr std::array exception{"Ljava/lang/Throwable;"sv};
    static constexpr std::array runtimeException{"Ljava/lang/Exception;"sv};
    static constexpr std::array indexOutOfBoundsException{"Ljava/lang/RuntimeException;"sv};
    static constexpr std::array reflectiveOperationException{"Ljava/lang/Exception;"sv};
    static constexpr std::array characterStyle{"Ljava/lang/Object;"sv, "Landroid/text/style/UpdateAppearance;"sv};
    static constexpr std::array metricAffectingSpan{"Landroid/text/style/CharacterStyle;"sv, "Landroid/text/style/UpdateLayout;"sv};
    static constexpr std::array clickableSpan{"Landroid/text/style/CharacterStyle;"sv};
    static constexpr std::array replacementSpan{"Landroid/text/style/MetricAffectingSpan;"sv};
    static constexpr std::array simpleCharacterSpan{"Landroid/text/style/CharacterStyle;"sv};
    static constexpr std::array simpleMetricSpan{"Landroid/text/style/MetricAffectingSpan;"sv};
    static constexpr std::array urlSpan{"Landroid/text/style/ClickableSpan;"sv};
    static constexpr std::array imageSpan{"Landroid/text/style/ReplacementSpan;"sv};
    static constexpr std::array drawable{"Landroid/graphics/drawable/Drawable;"sv};
    static constexpr std::array valueAnimator{"Landroid/animation/Animator;"sv};
    static constexpr std::array objectAnimator{"Landroid/animation/ValueAnimator;"sv};
    static constexpr std::array animatorSet{"Landroid/animation/Animator;"sv};
    static constexpr std::array xmlResourceParser{
        "Lorg/xmlpull/v1/XmlPullParser;"sv, "Landroid/util/AttributeSet;"sv};
    static constexpr std::array uri{
        "Landroid/os/Parcelable;"sv, "Ljava/lang/Comparable;"sv};
    static constexpr std::array<std::string_view, 0> empty{};
    if (descriptor == "Landroid/app/Activity;") return activity;
    if (descriptor == "Landroid/app/Application;") return application;
    if (descriptor == "Landroid/view/ContextThemeWrapper;") return contextThemeWrapper;
    if (descriptor == "Landroid/content/ContextWrapper;") return contextWrapper;
    if (descriptor == "Landroid/widget/TextView;") return textView;
    if (descriptor == "Landroid/widget/ImageView;") return imageView;
    if (descriptor == "Landroid/widget/ImageButton;") return imageButton;
    if (descriptor == "Landroid/view/SurfaceView;") return surfaceView;
    if (descriptor == "Landroid/view/ViewGroup;") return viewGroup;
    if (descriptor == "Landroid/widget/FrameLayout;") return frameLayout;
    if (descriptor == "Landroid/view/ViewGroup$MarginLayoutParams;") return marginLayoutParams;
    if (descriptor == "Landroid/widget/LinearLayout$LayoutParams;") return linearLayoutParams;
    if (descriptor == "Landroid/widget/FrameLayout$LayoutParams;") return frameLayoutParams;
    if (descriptor == "Landroid/widget/LinearLayout;") return linearLayout;
    if (descriptor == "Lcom/android/internal/policy/DecorView;") return decorView;
    if (descriptor == "Ljava/lang/String;") return string;
    if (descriptor == "Ljava/lang/Throwable;") return throwable;
    if (descriptor == "Ljava/lang/Exception;") return exception;
    if (descriptor == "Ljava/lang/RuntimeException;" ||
        descriptor == "Ljava/lang/NullPointerException;" ||
        descriptor == "Ljava/lang/IllegalArgumentException;" ||
        descriptor == "Ljava/lang/IllegalStateException;" ||
        descriptor == "Ljava/lang/ClassCastException;" ||
        descriptor == "Ljava/lang/ArithmeticException;" ||
        descriptor == "Ljava/lang/ArrayStoreException;" ||
        descriptor == "Ljava/lang/UnsupportedOperationException;" ||
        descriptor == "Ljava/lang/SecurityException;") return runtimeException;
    if (descriptor == "Ljava/lang/IndexOutOfBoundsException;") return runtimeException;
    if (descriptor == "Ljava/lang/ArrayIndexOutOfBoundsException;" ||
        descriptor == "Ljava/lang/StringIndexOutOfBoundsException;") return indexOutOfBoundsException;
    if (descriptor == "Ljava/lang/ReflectiveOperationException;") return exception;
    if (descriptor == "Ljava/lang/NoSuchFieldException;" ||
        descriptor == "Ljava/lang/NoSuchMethodException;") return reflectiveOperationException;
    if (descriptor == "Landroid/text/style/CharacterStyle;") return characterStyle;
    if (descriptor == "Landroid/text/style/MetricAffectingSpan;") return metricAffectingSpan;
    if (descriptor == "Landroid/text/style/ClickableSpan;") return clickableSpan;
    if (descriptor == "Landroid/text/style/ReplacementSpan;") return replacementSpan;
    if (descriptor == "Landroid/text/style/ForegroundColorSpan;" ||
        descriptor == "Landroid/text/style/BackgroundColorSpan;" ||
        descriptor == "Landroid/text/style/StrikethroughSpan;" ||
        descriptor == "Landroid/text/style/UnderlineSpan;") return simpleCharacterSpan;
    if (descriptor == "Landroid/text/style/StyleSpan;" ||
        descriptor == "Landroid/text/style/RelativeSizeSpan;" ||
        descriptor == "Landroid/text/style/SubscriptSpan;" ||
        descriptor == "Landroid/text/style/SuperscriptSpan;" ||
        descriptor == "Landroid/text/style/TypefaceSpan;" ||
        descriptor == "Landroid/text/style/TextAppearanceSpan;") return simpleMetricSpan;
    if (descriptor == "Landroid/text/style/URLSpan;") return urlSpan;
    if (descriptor == "Landroid/text/style/ImageSpan;") return imageSpan;
    if (descriptor == "Landroid/animation/ValueAnimator;") return valueAnimator;
    if (descriptor == "Landroid/animation/ObjectAnimator;") return objectAnimator;
    if (descriptor == "Landroid/animation/AnimatorSet;") return animatorSet;
    if (descriptor == "Landroid/content/res/XmlResourceParser;") return xmlResourceParser;
    if (descriptor == "Landroid/net/Uri;") return uri;
    if (descriptor == "Landroid/graphics/drawable/VectorDrawable;" ||
        descriptor == "Landroid/graphics/drawable/AnimatedVectorDrawable;" ||
        descriptor == "Landroid/graphics/drawable/BitmapDrawable;" ||
        descriptor == "Landroid/graphics/drawable/ColorDrawable;" ||
        descriptor == "Landroid/graphics/drawable/StateListDrawable;" ||
        descriptor == "Landroid/graphics/drawable/GradientDrawable;" ||
        descriptor == "Landroid/graphics/drawable/LayerDrawable;" ||
        descriptor == "Landroid/graphics/drawable/InsetDrawable;" ||
        descriptor == "Landroid/graphics/drawable/RippleDrawable;") return drawable;
    return empty;
}

}  // namespace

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
    if (const auto provider = config_.dexClassProviders.find(std::string(classDescriptor));
        provider != config_.dexClassProviders.end()) {
        const auto* candidate = dexByName(provider->second);
        if (candidate == nullptr)
            return invalid("Dependency Engine class provider is not loaded: " + provider->second);
        auto status = findDexClassDefinition(candidate->bytes, classDescriptor, definition);
        if (!status) {
            if (status.code == core::StatusCode::NotFound)
                return invalid("Dependency Engine class provider does not contain declared class");
            return status;
        }
        dex = candidate;
        return core::Status::ok();
    }
    // The class data of each file is parsed once into a DexIndex, so repeated resolution is a
    // hash lookup rather than a table walk (profiling showed the walk dominating dispatch).
    for (auto& candidate : dexFiles_) {
        if (candidate.index == nullptr) {
            auto indexStatus = DexIndex::build(candidate.bytes, candidate.index);
            if (!indexStatus) return indexStatus;
        }
        if (const auto* found = candidate.index->findClass(classDescriptor);
            found != nullptr) {
            definition = *found;
            dex = &candidate;
            return core::Status::ok();
        }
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
    if (const auto provider = config_.dexClassProviders.find(std::string(classDescriptor));
        provider != config_.dexClassProviders.end()) {
        const auto* candidate = dexByName(provider->second);
        if (candidate == nullptr)
            return invalid("Dependency Engine method class provider is not loaded: " + provider->second);
        auto status = findDexDefinedMethod(candidate->bytes, classDescriptor, name, prototype, method);
        if (status) {
            dex = candidate;
            return core::Status::ok();
        }
        if (status.code != core::StatusCode::NotFound) return status;
        return core::Status::error(core::StatusCode::NotFound,
                                   "Android method is not declared by the provider DEX class");
    }
    for (auto& candidate : dexFiles_) {
        if (candidate.index == nullptr) {
            auto indexStatus = DexIndex::build(candidate.bytes, candidate.index);
            if (!indexStatus) return indexStatus;
        }
        if (const auto* found = candidate.index->findMethod(classDescriptor, name, prototype);
            found != nullptr) {
            method = *found;
            dex = &candidate;
            return core::Status::ok();
        }
    }
    return core::Status::error(core::StatusCode::NotFound,
                               "Android method is outside application DEX definitions");
}

core::Status AndroidExecutionContext::isInflatableViewType(std::string_view classDescriptor,
                                                           bool& out) const {
    out = false;
    if (classDescriptor.empty()) return core::Status::ok();
    const LoadedDex* dex = nullptr;
    DexClassDefinition definition;
    auto status = findAppClass(classDescriptor, dex, definition);
    if (status) {
        out = true;
        return core::Status::ok();
    }
    if (status.code != core::StatusCode::NotFound) return status;
    // Framework layout elements are the View types the semantic model knows about, which is
    // the same relation data used for casts and assignability.
    bool viewType = false;
    status = isDescriptorAssignableFrom("Landroid/view/View;", classDescriptor, viewType);
    if (!status) return status;
    out = viewType;
    return core::Status::ok();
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


core::Status AndroidExecutionContext::isDescriptorAssignableFrom(
    std::string_view targetDescriptor,
    std::string_view sourceDescriptor,
    bool& out) const {
    out = false;
    if (targetDescriptor.empty() || sourceDescriptor.empty())
        return invalid("Android assignability check received an empty descriptor");
    if (targetDescriptor == sourceDescriptor || targetDescriptor == "Ljava/lang/Object;") {
        out = true;
        return core::Status::ok();
    }
    std::string cacheKey;
    cacheKey.reserve(targetDescriptor.size() + sourceDescriptor.size() + 1);
    cacheKey.append(targetDescriptor);
    cacheKey.push_back('\0');
    cacheKey.append(sourceDescriptor);
    if (const auto cached = assignabilityCache_.find(cacheKey); cached != assignabilityCache_.end()) {
        out = cached->second;
        return core::Status::ok();
    }
    if (sourceDescriptor.front() == '[' || targetDescriptor.front() == '[') {
        out = sourceDescriptor == targetDescriptor;
        assignabilityCache_[std::move(cacheKey)] = out;
        return core::Status::ok();
    }

    std::vector<std::string> pending;
    pending.emplace_back(sourceDescriptor);
    std::unordered_set<std::string> visited;
    for (uint32_t steps = 0; !pending.empty() && steps < 4096u; ++steps) {
        std::string current = std::move(pending.back());
        pending.pop_back();
        if (!visited.insert(current).second) continue;
        if (current == targetDescriptor) {
            out = true;
            assignabilityCache_[std::move(cacheKey)] = true;
            return core::Status::ok();
        }
        const LoadedDex* owner = nullptr;
        DexClassDefinition definition;
        auto status = findAppClass(current, owner, definition);
        if (!status) {
            if (status.code != core::StatusCode::NotFound) return status;
            for (const auto supertype : frameworkDirectSupertypes(current))
                pending.emplace_back(supertype);
            generated_framework_hierarchy::appendDirectSupertypes(
                current, [&](std::string_view supertype) { pending.emplace_back(supertype); });
            generated_java_base_hierarchy::appendDirectSupertypes(
                current, [&](std::string_view supertype) { pending.emplace_back(supertype); });
            continue;
        }
        if (!definition.superclassDescriptor.empty())
            pending.push_back(definition.superclassDescriptor);
        for (const auto& interfaceDescriptor : definition.interfaceDescriptors)
            pending.push_back(interfaceDescriptor);
    }
    if (!pending.empty())
        return core::Status::error(core::StatusCode::ResourceExhausted,
                                   "Android assignability graph exceeds safety limit");
    assignabilityCache_[std::move(cacheKey)] = false;
    return core::Status::ok();
}


}  // namespace mosaic::android
