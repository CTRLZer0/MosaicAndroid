#include "../../../core/AndroidExecutionInternal.h"

#include <bit>
#include <cmath>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kViewConfiguration = "Landroid/view/ViewConfiguration;";
}

core::Status AndroidExecutionContext::dispatchAndroidViewConfigurationSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kViewConfiguration) return core::Status::ok();
    handled = true;

    if (reference.name == "get" &&
        reference.prototypeDescriptor == "(Landroid/content/Context;)Landroid/view/ViewConfiguration;" &&
        request.argumentWords.size() == 1) {
        const auto* context = object(request.argumentWords[0]);
        if (context == nullptr) return invalid("ViewConfiguration.get requires a valid Context");
        bool isContext = false;
        auto status = isDescriptorAssignableFrom("Landroid/content/Context;", context->classDescriptor, isContext);
        if (!status) return status;
        if (!isContext) return invalid("ViewConfiguration.get argument is not a Context");
        if (viewConfigurationHandle_ == 0) {
            status = allocateObject(kViewConfiguration, viewConfigurationHandle_);
            if (!status) return status;
            auto* config = mutableObject(viewConfigurationHandle_);
            if (config == nullptr) return invalid("ViewConfiguration allocation lost state");
            config->contextHandle = request.argumentWords[0];
        }
        result = {DexValueKind::ObjectReference, viewConfigurationHandle_};
        return core::Status::ok();
    }

    if (request.argumentWords.empty()) {
        if (reference.name == "getTapTimeout" && reference.prototypeDescriptor == "()I")
            { result = {DexValueKind::Int32, 100u}; return core::Status::ok(); }
        if (reference.name == "getDoubleTapTimeout" && reference.prototypeDescriptor == "()I")
            { result = {DexValueKind::Int32, 300u}; return core::Status::ok(); }
        if (reference.name == "getLongPressTimeout" && reference.prototypeDescriptor == "()I")
            { result = {DexValueKind::Int32, 500u}; return core::Status::ok(); }
        if (reference.name == "getScrollFriction" && reference.prototypeDescriptor == "()F")
            { result = {DexValueKind::Int32, std::bit_cast<uint32_t>(0.015f)}; return core::Status::ok(); }
        handled = false;
        return core::Status::ok();
    }

    const auto* config = object(request.argumentWords[0]);
    if (config == nullptr || config->classDescriptor != kViewConfiguration)
        return invalid("ViewConfiguration receiver is invalid");
    const float density = static_cast<float>(config_.profile.densityDpi) / 160.0f;
    auto dp = [&](float value) -> uint32_t {
        return static_cast<uint32_t>(std::max(1.0f, std::round(value * density)));
    };
    if (reference.prototypeDescriptor == "()I") {
        uint32_t value = 0;
        if (reference.name == "getScaledTouchSlop") value = dp(8.0f);
        else if (reference.name == "getScaledPagingTouchSlop") value = dp(16.0f);
        else if (reference.name == "getScaledDoubleTapSlop") value = dp(100.0f);
        else if (reference.name == "getScaledMinimumFlingVelocity") value = dp(50.0f);
        else if (reference.name == "getScaledMaximumFlingVelocity") value = dp(8000.0f);
        else if (reference.name == "getScaledOverscrollDistance") value = 0;
        else if (reference.name == "getScaledOverflingDistance") value = dp(6.0f);
        else if (reference.name == "getScaledHoverSlop") value = dp(4.0f);
        else if (reference.name == "getScaledMinimumScalingSpan") value = dp(27.0f);
        else { handled = false; return core::Status::ok(); }
        result = {DexValueKind::Int32, value};
        return core::Status::ok();
    }
    if (reference.prototypeDescriptor == "()F") {
        float value = 0.0f;
        if (reference.name == "getScaledHorizontalScrollFactor" ||
            reference.name == "getScaledVerticalScrollFactor") value = 64.0f * density;
        else { handled = false; return core::Status::ok(); }
        result = {DexValueKind::Int32, std::bit_cast<uint32_t>(value)};
        return core::Status::ok();
    }
    if (reference.name == "hasPermanentMenuKey" && reference.prototypeDescriptor == "()Z") {
        result = {DexValueKind::Int32, 0u};
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
