#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <string>
#include <vector>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr uint32_t kModeMask = 0xc0000000u;
constexpr uint32_t kSizeMask = 0x3fffffffu;
constexpr uint32_t kExactly = 0x40000000u;
constexpr uint32_t kAtMost = 0x80000000u;
constexpr int32_t kMatchParent = -1;
constexpr int32_t kWrapContent = -2;

uint32_t specMode(uint32_t spec) noexcept { return spec & kModeMask; }
uint32_t specSize(uint32_t spec) noexcept { return spec & kSizeMask; }
uint32_t makeSpec(uint32_t size, uint32_t mode) noexcept {
    return (std::min(size, kSizeMask) & kSizeMask) | (mode & kModeMask);
}
int32_t intField(const AndroidObjectInfo& object, std::string_view key, int32_t fallback = 0) {
    const auto found = object.instanceFields.find(std::string(key));
    return found == object.instanceFields.end() ? fallback : static_cast<int32_t>(found->second.bits);
}
int32_t layoutParam(const AndroidExecutionContext& context, const AndroidObjectInfo& view,
                    std::string_view key, int32_t fallback) {
    const auto found = view.instanceFields.find("android.view.View:layoutParams");
    if (found == view.instanceFields.end() || found->second.bits == 0) return fallback;
    const auto* params = context.object(static_cast<AndroidObjectHandle>(found->second.bits));
    if (params == nullptr) return fallback;
    return intField(*params, key, fallback);
}
uint32_t resolveSize(uint32_t desired, uint32_t spec) noexcept {
    const auto mode = specMode(spec), size = specSize(spec);
    if (mode == kExactly) return size;
    if (mode == kAtMost) return std::min(desired, size);
    return desired;
}
uint32_t childMeasureSpec(uint32_t parentSpec, uint32_t consumed, int32_t dimension) noexcept {
    const uint32_t mode = specMode(parentSpec);
    const uint32_t size = specSize(parentSpec);
    const uint32_t available = size > consumed ? size - consumed : 0u;
    if (dimension >= 0) return makeSpec(static_cast<uint32_t>(dimension), kExactly);
    if (dimension == kMatchParent) {
        if (mode == kExactly) return makeSpec(available, kExactly);
        if (mode == kAtMost) return makeSpec(available, kAtMost);
        return makeSpec(0, 0);
    }
    if (mode == kExactly || mode == kAtMost) return makeSpec(available, kAtMost);
    return makeSpec(0, 0);
}
}

core::Status AndroidExecutionContext::measureView(AndroidObjectHandle handle,
                                                  uint32_t widthMeasureSpec,
                                                  uint32_t heightMeasureSpec) {
    const auto* view = object(handle);
    if (view == nullptr || !isViewKind(view->kind)) return invalid("measure target is not a View");
    const LoadedDex* dex = nullptr;
    DexMethodDefinition method;
    std::string frameworkClass;
    auto status = resolveVirtualTarget(handle, "onMeasure", "(II)V", dex, method, frameworkClass);
    if (status && dex != nullptr) {
        const DexRegister incoming[] = {handle, widthMeasureSpec, heightMeasureSpec};
        DexResult callback;
        status = executeDefinedMethodInternal(*dex, method, incoming, 0, callback);
        if (!status) return status;
        if (callback.kind != DexValueKind::Void) return invalid("View.onMeasure returned non-void");
        const auto* measured = object(handle);
        if (measured != nullptr &&
            measured->instanceFields.contains("android.view.View:measuredWidth") &&
            measured->instanceFields.contains("android.view.View:measuredHeight"))
            return core::Status::ok();
    } else if (!status && status.code != core::StatusCode::NotFound) {
        return status;
    }
    return baseMeasureView(handle, widthMeasureSpec, heightMeasureSpec);
}

core::Status AndroidExecutionContext::measureChildView(
    AndroidObjectHandle parentHandle, AndroidObjectHandle childHandle,
    uint32_t parentWidthMeasureSpec, uint32_t parentHeightMeasureSpec,
    uint32_t widthUsed, uint32_t heightUsed, bool includeMargins) {
    const auto* parent = object(parentHandle);
    const auto* child = object(childHandle);
    if (parent == nullptr || !isViewKind(parent->kind)) return invalid("measureChild parent is not a ViewGroup");
    if (child == nullptr || !isViewKind(child->kind)) return invalid("measureChild child is not a View");
    uint32_t horizontal = std::max(0, intField(*parent, "android.view.View:paddingLeft")) +
                          std::max(0, intField(*parent, "android.view.View:paddingRight")) + widthUsed;
    uint32_t vertical = std::max(0, intField(*parent, "android.view.View:paddingTop")) +
                        std::max(0, intField(*parent, "android.view.View:paddingBottom")) + heightUsed;
    if (includeMargins) {
        horizontal += std::max(0, layoutParam(*this, *child,
            "Landroid/view/ViewGroup$MarginLayoutParams;->leftMargin:I", 0));
        horizontal += std::max(0, layoutParam(*this, *child,
            "Landroid/view/ViewGroup$MarginLayoutParams;->rightMargin:I", 0));
        vertical += std::max(0, layoutParam(*this, *child,
            "Landroid/view/ViewGroup$MarginLayoutParams;->topMargin:I", 0));
        vertical += std::max(0, layoutParam(*this, *child,
            "Landroid/view/ViewGroup$MarginLayoutParams;->bottomMargin:I", 0));
    }
    const int32_t width = layoutParam(*this, *child,
        "Landroid/view/ViewGroup$LayoutParams;->width:I", kWrapContent);
    const int32_t height = layoutParam(*this, *child,
        "Landroid/view/ViewGroup$LayoutParams;->height:I", kWrapContent);
    return measureView(childHandle,
                       childMeasureSpec(parentWidthMeasureSpec, horizontal, width),
                       childMeasureSpec(parentHeightMeasureSpec, vertical, height));
}

core::Status AndroidExecutionContext::baseMeasureView(AndroidObjectHandle handle,
                                                      uint32_t widthMeasureSpec,
                                                      uint32_t heightMeasureSpec) {
    auto* view = mutableObject(handle);
    if (view == nullptr || !isViewKind(view->kind)) return invalid("onMeasure target is not a View");
    const std::string descriptor = view->classDescriptor;
    const auto children = view->children;
    const uint32_t padLeft = std::max(0, intField(*view, "android.view.View:paddingLeft"));
    const uint32_t padTop = std::max(0, intField(*view, "android.view.View:paddingTop"));
    const uint32_t padRight = std::max(0, intField(*view, "android.view.View:paddingRight"));
    const uint32_t padBottom = std::max(0, intField(*view, "android.view.View:paddingBottom"));
    const int32_t lpWidth = layoutParam(*this, *view,
        "Landroid/view/ViewGroup$LayoutParams;->width:I", kWrapContent);
    const int32_t lpHeight = layoutParam(*this, *view,
        "Landroid/view/ViewGroup$LayoutParams;->height:I", kWrapContent);

    bool group = false, linear = false;
    auto status = isDescriptorAssignableFrom("Landroid/view/ViewGroup;", descriptor, group);
    if (!status) return status;
    status = isDescriptorAssignableFrom("Landroid/widget/LinearLayout;", descriptor, linear);
    if (!status) return status;

    uint32_t desiredWidth = padLeft + padRight;
    uint32_t desiredHeight = padTop + padBottom;
    if (!group) {
        if (view->kind == AndroidObjectKind::TextView || descriptor.find("TextView") != std::string::npos) {
            float textPx = 16.0f;
            if (const auto it = view->instanceFields.find("android.widget.TextView:textSizePx");
                it != view->instanceFields.end()) {
                textPx = std::bit_cast<float>(static_cast<uint32_t>(it->second.bits));
                if (!std::isfinite(textPx) || textPx <= 0.0f) textPx = 16.0f;
            }
            const size_t chars = !view->textValue.empty() ? view->textValue.size() : view->stringValue.size();
            desiredWidth += static_cast<uint32_t>(std::ceil(std::max<size_t>(1, chars) * textPx * 0.56f));
            desiredHeight += static_cast<uint32_t>(std::ceil(textPx * 1.35f));
        } else {
            desiredWidth += static_cast<uint32_t>(std::max(0, intField(*view, "android.view.View:minWidth")));
            desiredHeight += static_cast<uint32_t>(std::max(0, intField(*view, "android.view.View:minHeight")));
        }
    } else {
        const int32_t orientation = intField(*view, "android.widget.LinearLayout:orientation", 1);
        uint32_t usedWidth = 0, usedHeight = 0, maxWidth = 0, maxHeight = 0;
        for (const auto childHandle : children) {
            const auto* child = object(childHandle);
            if (child == nullptr || intField(*child, "android.view.View:visibility", 0) == 8) continue;
            const int32_t leftMargin = layoutParam(*this, *child,
                "Landroid/view/ViewGroup$MarginLayoutParams;->leftMargin:I", 0);
            const int32_t rightMargin = layoutParam(*this, *child,
                "Landroid/view/ViewGroup$MarginLayoutParams;->rightMargin:I", 0);
            const int32_t topMargin = layoutParam(*this, *child,
                "Landroid/view/ViewGroup$MarginLayoutParams;->topMargin:I", 0);
            const int32_t bottomMargin = layoutParam(*this, *child,
                "Landroid/view/ViewGroup$MarginLayoutParams;->bottomMargin:I", 0);
            const uint32_t horizontal = padLeft + padRight + std::max(0, leftMargin) + std::max(0, rightMargin);
            const uint32_t vertical = padTop + padBottom + std::max(0, topMargin) + std::max(0, bottomMargin);
            const int32_t childWidth = layoutParam(*this, *child,
                "Landroid/view/ViewGroup$LayoutParams;->width:I", kWrapContent);
            const int32_t childHeight = layoutParam(*this, *child,
                "Landroid/view/ViewGroup$LayoutParams;->height:I", kWrapContent);
            status = measureView(childHandle,
                                 childMeasureSpec(widthMeasureSpec, horizontal, childWidth),
                                 childMeasureSpec(heightMeasureSpec, vertical, childHeight));
            if (!status) return status;
            child = object(childHandle);
            if (child == nullptr) return invalid("child vanished during measure");
            const uint32_t cw = std::max(0, intField(*child, "android.view.View:measuredWidth")) +
                std::max(0, leftMargin) + std::max(0, rightMargin);
            const uint32_t ch = std::max(0, intField(*child, "android.view.View:measuredHeight")) +
                std::max(0, topMargin) + std::max(0, bottomMargin);
            if (linear && orientation == 0) { usedWidth += cw; maxHeight = std::max(maxHeight, ch); }
            else if (linear) { usedHeight += ch; maxWidth = std::max(maxWidth, cw); }
            else { maxWidth = std::max(maxWidth, cw); maxHeight = std::max(maxHeight, ch); }
        }
        if (linear && orientation == 0) { desiredWidth += usedWidth; desiredHeight += maxHeight; }
        else if (linear) { desiredWidth += maxWidth; desiredHeight += usedHeight; }
        else { desiredWidth += maxWidth; desiredHeight += maxHeight; }
    }

    if (lpWidth >= 0) desiredWidth = static_cast<uint32_t>(lpWidth);
    else if (lpWidth == kMatchParent && specMode(widthMeasureSpec) != 0) desiredWidth = specSize(widthMeasureSpec);
    if (lpHeight >= 0) desiredHeight = static_cast<uint32_t>(lpHeight);
    else if (lpHeight == kMatchParent && specMode(heightMeasureSpec) != 0) desiredHeight = specSize(heightMeasureSpec);

    view = mutableObject(handle);
    if (view == nullptr) return invalid("View vanished while storing measured dimensions");
    view->instanceFields["android.view.View:measuredWidth"] =
        {DexValueKind::Int32, resolveSize(desiredWidth, widthMeasureSpec)};
    view->instanceFields["android.view.View:measuredHeight"] =
        {DexValueKind::Int32, resolveSize(desiredHeight, heightMeasureSpec)};
    return core::Status::ok();
}

core::Status AndroidExecutionContext::layoutView(AndroidObjectHandle handle, int32_t left, int32_t top,
                                                 int32_t right, int32_t bottom) {
    auto* view = mutableObject(handle);
    if (view == nullptr || !isViewKind(view->kind)) return invalid("layout target is not a View");
    auto old = [&](std::string_view key) { return intField(*view, std::string("android.view.View:") + std::string(key)); };
    const int32_t oldLeft = old("left"), oldTop = old("top"), oldRight = old("right"), oldBottom = old("bottom");
    const bool changed = left != oldLeft || top != oldTop || right != oldRight || bottom != oldBottom;
    const auto listeners = view->layoutChangeListeners;
    view->instanceFields["android.view.View:left"] = {DexValueKind::Int32, static_cast<uint32_t>(left)};
    view->instanceFields["android.view.View:top"] = {DexValueKind::Int32, static_cast<uint32_t>(top)};
    view->instanceFields["android.view.View:right"] = {DexValueKind::Int32, static_cast<uint32_t>(right)};
    view->instanceFields["android.view.View:bottom"] = {DexValueKind::Int32, static_cast<uint32_t>(bottom)};
    view->instanceFields["android.view.View:laidOut"] = {DexValueKind::Int32, 1u};
    view->instanceFields["android.view.View:layoutRequested"] = {DexValueKind::Int32, 0u};

    const LoadedDex* dex = nullptr;
    DexMethodDefinition method;
    std::string frameworkClass;
    auto status = resolveVirtualTarget(handle, "onLayout", "(ZIIII)V", dex, method, frameworkClass);
    if (status && dex != nullptr) {
        const DexRegister incoming[] = {handle, changed ? 1u : 0u,
            static_cast<uint32_t>(left), static_cast<uint32_t>(top),
            static_cast<uint32_t>(right), static_cast<uint32_t>(bottom)};
        DexResult callback;
        status = executeDefinedMethodInternal(*dex, method, incoming, 0, callback);
        if (!status) return status;
        if (callback.kind != DexValueKind::Void) return invalid("View.onLayout returned non-void");
    } else if (!status && status.code != core::StatusCode::NotFound) {
        return status;
    } else {
        status = baseLayoutView(handle, changed, left, top, right, bottom);
        if (!status) return status;
    }

    if (changed) {
        for (const auto listener : listeners) {
            const LoadedDex* listenerDex = nullptr;
            DexMethodDefinition callbackMethod;
            std::string callbackFramework;
            status = resolveVirtualTarget(listener, "onLayoutChange", "(Landroid/view/View;IIIIIIII)V",
                                          listenerDex, callbackMethod, callbackFramework);
            if (!status) return status;
            if (listenerDex == nullptr) continue;
            const DexRegister incoming[] = {listener, handle,
                static_cast<uint32_t>(left), static_cast<uint32_t>(top), static_cast<uint32_t>(right), static_cast<uint32_t>(bottom),
                static_cast<uint32_t>(oldLeft), static_cast<uint32_t>(oldTop), static_cast<uint32_t>(oldRight), static_cast<uint32_t>(oldBottom)};
            DexResult callback;
            status = executeDefinedMethodInternal(*listenerDex, callbackMethod, incoming, 0, callback);
            if (!status) return status;
        }
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::baseLayoutView(AndroidObjectHandle handle, bool,
                                                     int32_t, int32_t, int32_t, int32_t) {
    const auto* view = object(handle);
    if (view == nullptr || !isViewKind(view->kind)) return invalid("onLayout target is not a View");
    bool group = false, linear = false;
    auto status = isDescriptorAssignableFrom("Landroid/view/ViewGroup;", view->classDescriptor, group);
    if (!status || !group) return status;
    status = isDescriptorAssignableFrom("Landroid/widget/LinearLayout;", view->classDescriptor, linear);
    if (!status) return status;
    const int32_t orientation = intField(*view, "android.widget.LinearLayout:orientation", 1);
    const int32_t padLeft = std::max(0, intField(*view, "android.view.View:paddingLeft"));
    const int32_t padTop = std::max(0, intField(*view, "android.view.View:paddingTop"));
    const auto children = view->children;
    int32_t cursorX = padLeft, cursorY = padTop;
    for (const auto childHandle : children) {
        const auto* child = object(childHandle);
        if (child == nullptr || intField(*child, "android.view.View:visibility", 0) == 8) continue;
        const int32_t lm = std::max(0, layoutParam(*this, *child, "Landroid/view/ViewGroup$MarginLayoutParams;->leftMargin:I", 0));
        const int32_t tm = std::max(0, layoutParam(*this, *child, "Landroid/view/ViewGroup$MarginLayoutParams;->topMargin:I", 0));
        const int32_t rm = std::max(0, layoutParam(*this, *child, "Landroid/view/ViewGroup$MarginLayoutParams;->rightMargin:I", 0));
        const int32_t bm = std::max(0, layoutParam(*this, *child, "Landroid/view/ViewGroup$MarginLayoutParams;->bottomMargin:I", 0));
        const int32_t cw = std::max(0, intField(*child, "android.view.View:measuredWidth"));
        const int32_t ch = std::max(0, intField(*child, "android.view.View:measuredHeight"));
        const int32_t childLeft = (linear && orientation == 0 ? cursorX : padLeft) + lm;
        const int32_t childTop = (linear && orientation != 0 ? cursorY : padTop) + tm;
        status = layoutView(childHandle, childLeft, childTop, childLeft + cw, childTop + ch);
        if (!status) return status;
        if (linear && orientation == 0) cursorX = childLeft + cw + rm;
        else if (linear) cursorY = childTop + ch + bm;
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::performViewLayoutPass(uint32_t width, uint32_t height) {
    if (contentViewHandle_ == 0) return core::Status::ok();
    const uint32_t widthSpec = makeSpec(width, kExactly);
    const uint32_t heightSpec = makeSpec(height, kExactly);
    auto status = measureView(contentViewHandle_, widthSpec, heightSpec);
    if (!status) return status;
    return layoutView(contentViewHandle_, 0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height));
}

} // namespace mosaic::android
