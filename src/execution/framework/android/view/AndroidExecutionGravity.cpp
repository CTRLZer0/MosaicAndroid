#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <array>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kGravity = "Landroid/view/Gravity;";
constexpr std::string_view kRect = "Landroid/graphics/Rect;";
constexpr uint32_t kRelativeLayoutDirection = 0x00800000u;
constexpr uint32_t kLeft = 0x00000003u;
constexpr uint32_t kRight = 0x00000005u;
constexpr uint32_t kStart = kRelativeLayoutDirection | kLeft;
constexpr uint32_t kEnd = kRelativeLayoutDirection | kRight;
constexpr uint32_t kHorizontalPullMask = 0x00000006u;
constexpr uint32_t kVerticalPullMask = 0x00000060u;
constexpr uint32_t kHorizontalClip = 0x00000008u;
constexpr uint32_t kVerticalClip = 0x00000080u;
constexpr uint32_t kDisplayClipHorizontal = 0x01000000u;
constexpr uint32_t kDisplayClipVertical = 0x10000000u;

std::string rectField(std::string_view name) {
    return std::string(kRect) + "->" + std::string(name) + ":I";
}
int32_t getRect(const AndroidObjectInfo& rect, std::string_view name) {
    const auto found = rect.instanceFields.find(rectField(name));
    return found == rect.instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
}
void setRect(AndroidObjectInfo& rect, std::string_view name, int32_t value) {
    rect.instanceFields[rectField(name)] = {DexValueKind::Int32, static_cast<uint32_t>(value)};
}
uint32_t absoluteGravity(uint32_t gravity, uint32_t layoutDirection) {
    const bool rtl = layoutDirection == 1u;
    if ((gravity & kStart) == kStart) {
        gravity &= ~kStart;
        gravity |= rtl ? kRight : kLeft;
    } else if ((gravity & kEnd) == kEnd) {
        gravity &= ~kEnd;
        gravity |= rtl ? kLeft : kRight;
    }
    return gravity & ~kRelativeLayoutDirection;
}

void applyGravity(uint32_t gravity, int32_t width, int32_t height,
                  const AndroidObjectInfo& container, int32_t xAdj, int32_t yAdj,
                  AndroidObjectInfo& out) {
    const int32_t cl = getRect(container, "left");
    const int32_t ct = getRect(container, "top");
    const int32_t cr = getRect(container, "right");
    const int32_t cb = getRect(container, "bottom");
    int32_t left = cl, right = cr, top = ct, bottom = cb;

    switch (gravity & kHorizontalPullMask) {
        case 0:
            left = cl + (cr - cl - width) / 2 + xAdj;
            right = left + width;
            if ((gravity & kHorizontalClip) != 0) {
                left = std::max(left, cl);
                right = std::min(right, cr);
            }
            break;
        case 0x2:
            left = cl + xAdj;
            right = left + width;
            if ((gravity & kHorizontalClip) != 0) right = std::min(right, cr);
            break;
        case 0x4:
            right = cr - xAdj;
            left = right - width;
            if ((gravity & kHorizontalClip) != 0) left = std::max(left, cl);
            break;
        default:
            left = cl + xAdj;
            right = cr + xAdj;
            break;
    }

    switch (gravity & kVerticalPullMask) {
        case 0:
            top = ct + (cb - ct - height) / 2 + yAdj;
            bottom = top + height;
            if ((gravity & kVerticalClip) != 0) {
                top = std::max(top, ct);
                bottom = std::min(bottom, cb);
            }
            break;
        case 0x20:
            top = ct + yAdj;
            bottom = top + height;
            if ((gravity & kVerticalClip) != 0) bottom = std::min(bottom, cb);
            break;
        case 0x40:
            bottom = cb - yAdj;
            top = bottom - height;
            if ((gravity & kVerticalClip) != 0) top = std::max(top, ct);
            break;
        default:
            top = ct + yAdj;
            bottom = cb + yAdj;
            break;
    }
    setRect(out, "left", left); setRect(out, "top", top);
    setRect(out, "right", right); setRect(out, "bottom", bottom);
}

void applyDisplay(uint32_t gravity, const AndroidObjectInfo& display, AndroidObjectInfo& inout) {
    const int32_t dl = getRect(display, "left"), dt = getRect(display, "top");
    const int32_t dr = getRect(display, "right"), db = getRect(display, "bottom");
    int32_t l = getRect(inout, "left"), t = getRect(inout, "top");
    int32_t r = getRect(inout, "right"), b = getRect(inout, "bottom");
    if ((gravity & kDisplayClipVertical) != 0) {
        t = std::max(t, dt); b = std::min(b, db);
    } else {
        int32_t off = 0;
        if (t < dt) off = dt - t;
        else if (b > db) off = db - b;
        if (t + off < dt || b + off > db) { t = dt; b = db; }
        else { t += off; b += off; }
    }
    if ((gravity & kDisplayClipHorizontal) != 0) {
        l = std::max(l, dl); r = std::min(r, dr);
    } else {
        int32_t off = 0;
        if (l < dl) off = dl - l;
        else if (r > dr) off = dr - r;
        if (l + off < dl || r + off > dr) { l = dl; r = dr; }
        else { l += off; r += off; }
    }
    setRect(inout, "left", l); setRect(inout, "top", t);
    setRect(inout, "right", r); setRect(inout, "bottom", b);
}
}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidGravitySemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kGravity) return core::Status::ok();

    if (reference.name == "getAbsoluteGravity" && reference.prototypeDescriptor == "(II)I" &&
        request.argumentWords.size() == 2) {
        result = {DexValueKind::Int32, absoluteGravity(request.argumentWords[0], request.argumentWords[1])};
        handled = true;
        return core::Status::ok();
    }

    const bool simpleApply = reference.name == "apply" &&
        reference.prototypeDescriptor == "(IIILandroid/graphics/Rect;Landroid/graphics/Rect;)V" &&
        request.argumentWords.size() == 5;
    const bool adjustedApply = reference.name == "apply" &&
        reference.prototypeDescriptor == "(IIILandroid/graphics/Rect;IILandroid/graphics/Rect;)V" &&
        request.argumentWords.size() == 7;
    const bool directionalApply = reference.name == "apply" &&
        reference.prototypeDescriptor == "(IIILandroid/graphics/Rect;Landroid/graphics/Rect;I)V" &&
        request.argumentWords.size() == 6;
    const bool adjustedDirectionalApply = reference.name == "apply" &&
        reference.prototypeDescriptor == "(IIILandroid/graphics/Rect;IILandroid/graphics/Rect;I)V" &&
        request.argumentWords.size() == 8;
    if (simpleApply || adjustedApply || directionalApply || adjustedDirectionalApply) {
        const bool adjusted = adjustedApply || adjustedDirectionalApply;
        const size_t containerIndex = 3;
        const size_t outIndex = adjusted ? 6 : 4;
        const size_t directionIndex = adjusted ? 7 : 5;
        const auto* container = object(request.argumentWords[containerIndex]);
        auto* out = mutableObject(request.argumentWords[outIndex]);
        if (container == nullptr || container->classDescriptor != kRect ||
            out == nullptr || out->classDescriptor != kRect)
            return invalid("Gravity.apply requires Rect container and output");
        uint32_t gravity = request.argumentWords[0];
        if (directionalApply || adjustedDirectionalApply)
            gravity = absoluteGravity(gravity, request.argumentWords[directionIndex]);
        const int32_t xAdj = adjusted ? static_cast<int32_t>(request.argumentWords[4]) : 0;
        const int32_t yAdj = adjusted ? static_cast<int32_t>(request.argumentWords[5]) : 0;
        applyGravity(gravity, static_cast<int32_t>(request.argumentWords[1]),
                     static_cast<int32_t>(request.argumentWords[2]), *container, xAdj, yAdj, *out);
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    const bool displayApply = reference.name == "applyDisplay" &&
        reference.prototypeDescriptor == "(ILandroid/graphics/Rect;Landroid/graphics/Rect;)V" &&
        request.argumentWords.size() == 3;
    const bool directionalDisplayApply = reference.name == "applyDisplay" &&
        reference.prototypeDescriptor == "(ILandroid/graphics/Rect;Landroid/graphics/Rect;I)V" &&
        request.argumentWords.size() == 4;
    if (displayApply || directionalDisplayApply) {
        const auto* display = object(request.argumentWords[1]);
        auto* inout = mutableObject(request.argumentWords[2]);
        if (display == nullptr || display->classDescriptor != kRect ||
            inout == nullptr || inout->classDescriptor != kRect)
            return invalid("Gravity.applyDisplay requires Rect arguments");
        uint32_t gravity = request.argumentWords[0];
        if (directionalDisplayApply) gravity = absoluteGravity(gravity, request.argumentWords[3]);
        applyDisplay(gravity, *display, *inout);
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
