#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <bit>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kAnimator = "Landroid/animation/Animator;";
constexpr std::string_view kValueAnimator = "Landroid/animation/ValueAnimator;";
constexpr std::string_view kObjectAnimator = "Landroid/animation/ObjectAnimator;";

std::string key(std::string_view name) { return std::string("android.animation:") + std::string(name); }
DexResult fieldOr(const AndroidObjectInfo& object, std::string_view name, DexResult fallback) {
    const auto it = object.instanceFields.find(key(name));
    return it == object.instanceFields.end() ? fallback : it->second;
}
}

core::Status AndroidExecutionContext::dispatchAndroidAnimationSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const bool animatorClass = reference.classDescriptor == kAnimator ||
        reference.classDescriptor == kValueAnimator || reference.classDescriptor == kObjectAnimator;
    if (!animatorClass) return core::Status::ok();

    const bool valueFactory = reference.classDescriptor == kValueAnimator &&
        (reference.name == "ofFloat" || reference.name == "ofInt") &&
        request.argumentWords.size() == 1;
    if (valueFactory) {
        const auto* values = object(request.argumentWords[0]);
        const std::string_view expected = reference.name == "ofFloat" ? "[F" : "[I";
        if (values == nullptr || values->arrayDescriptor != expected)
            return invalid("ValueAnimator factory requires the expected primitive array");
        AndroidObjectHandle animator = 0;
        auto status = allocateObject(std::string(kValueAnimator), animator);
        if (!status) return status;
        auto* state = mutableObject(animator);
        if (state == nullptr) return invalid("ValueAnimator factory allocation lost state");
        state->instanceFields[key("values")] = {DexValueKind::ObjectReference, request.argumentWords[0]};
        state->instanceFields[key("duration")] = {DexValueKind::Wide64, 300u};
        result = {DexValueKind::ObjectReference, animator};
        handled = true;
        return core::Status::ok();
    }

    const bool objectFloatFactory = reference.classDescriptor == kObjectAnimator &&
        reference.name == "ofFloat" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/Object;Ljava/lang/String;[F)Landroid/animation/ObjectAnimator;" &&
        request.argumentWords.size() == 3;
    if (objectFloatFactory) {
        if (request.argumentWords[0] == 0 || object(request.argumentWords[0]) == nullptr)
            return invalid("ObjectAnimator.ofFloat target is invalid");
        const auto* property = object(request.argumentWords[1]);
        const auto* values = object(request.argumentWords[2]);
        if (property == nullptr || property->kind != AndroidObjectKind::String ||
            values == nullptr || values->arrayDescriptor != "[F")
            return invalid("ObjectAnimator.ofFloat arguments are invalid");
        AndroidObjectHandle animator = 0;
        auto status = allocateObject(std::string(kObjectAnimator), animator);
        if (!status) return status;
        auto* state = mutableObject(animator);
        if (state == nullptr) return invalid("ObjectAnimator factory allocation lost state");
        state->relatedHandle = request.argumentWords[0];
        state->textValue = property->stringValue;
        state->instanceFields[key("values")] = {DexValueKind::ObjectReference, request.argumentWords[2]};
        state->instanceFields[key("duration")] = {DexValueKind::Wide64, 300u};
        result = {DexValueKind::ObjectReference, animator}; handled = true; return core::Status::ok();
    }

    if (request.argumentWords.empty()) return core::Status::ok();
    auto* animator = mutableObject(request.argumentWords[0]);
    if (animator == nullptr) return invalid("Animator receiver is invalid");

    if ((reference.name == "setFloatValues" || reference.name == "setIntValues") &&
        request.argumentWords.size() == 2) {
        const auto* values = object(request.argumentWords[1]);
        const std::string_view expected = reference.name == "setFloatValues" ? "[F" : "[I";
        if (values == nullptr || values->arrayDescriptor != expected)
            return invalid("ValueAnimator values array has the wrong type");
        animator->instanceFields[key("values")] = {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "setDuration" && request.argumentWords.size() == 3) {
        const uint64_t duration = static_cast<uint64_t>(request.argumentWords[1]) |
            (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
        animator->instanceFields[key("duration")] = {DexValueKind::Wide64, duration};
        result = {DexValueKind::ObjectReference, request.argumentWords[0]};
        handled = true; return core::Status::ok();
    }
    if (reference.name == "getDuration" && reference.prototypeDescriptor == "()J") {
        result = fieldOr(*animator, "duration", {DexValueKind::Wide64, 300u});
        handled = true; return core::Status::ok();
    }
    if (reference.name == "setStartDelay" && request.argumentWords.size() == 3) {
        const uint64_t delay = static_cast<uint64_t>(request.argumentWords[1]) |
            (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
        animator->instanceFields[key("startDelay")] = {DexValueKind::Wide64, delay};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "getStartDelay" && reference.prototypeDescriptor == "()J") {
        result = fieldOr(*animator, "startDelay", {DexValueKind::Wide64, 0u});
        handled = true; return core::Status::ok();
    }
    if (reference.name == "setInterpolator" && request.argumentWords.size() == 2) {
        animator->instanceFields[key("interpolator")] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "getInterpolator" &&
        reference.prototypeDescriptor == "()Landroid/animation/TimeInterpolator;") {
        result = fieldOr(*animator, "interpolator", {DexValueKind::ObjectReference, 0u});
        handled = true; return core::Status::ok();
    }
    if (reference.name == "addListener" && request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("Animator.addListener listener is invalid");
        if (request.argumentWords[1] != 0 &&
            std::find(animator->lifecycleCallbacks.begin(), animator->lifecycleCallbacks.end(),
                      request.argumentWords[1]) == animator->lifecycleCallbacks.end())
            animator->lifecycleCallbacks.push_back(request.argumentWords[1]);
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "removeListener" && request.argumentWords.size() == 2) {
        std::erase(animator->lifecycleCallbacks, request.argumentWords[1]);
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "removeAllListeners" && reference.prototypeDescriptor == "()V") {
        animator->lifecycleCallbacks.clear();
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "addUpdateListener" && request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("ValueAnimator.addUpdateListener listener is invalid");
        if (request.argumentWords[1] != 0 &&
            std::find(animator->objectList.begin(), animator->objectList.end(), request.argumentWords[1]) == animator->objectList.end())
            animator->objectList.push_back(request.argumentWords[1]);
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "removeAllUpdateListeners" && reference.prototypeDescriptor == "()V") {
        animator->objectList.clear();
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if ((reference.name == "setRepeatCount" || reference.name == "setRepeatMode") &&
        request.argumentWords.size() == 2) {
        animator->instanceFields[key(reference.name == "setRepeatCount" ? "repeatCount" : "repeatMode")] =
            {DexValueKind::Int32, request.argumentWords[1]};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if ((reference.name == "getRepeatCount" || reference.name == "getRepeatMode") &&
        reference.prototypeDescriptor == "()I") {
        const auto name = reference.name == "getRepeatCount" ? "repeatCount" : "repeatMode";
        result = fieldOr(*animator, name, {DexValueKind::Int32, reference.name == "getRepeatMode" ? 1u : 0u});
        handled = true; return core::Status::ok();
    }
    if ((reference.name == "start" || reference.name == "end" || reference.name == "cancel") &&
        reference.prototypeDescriptor == "()V") {
        animator->instanceFields[key("started")] = {DexValueKind::Int32, reference.name == "start" ? 1u : 0u};
        animator->instanceFields[key("running")] = {DexValueKind::Int32, reference.name == "start" ? 1u : 0u};
        if (reference.name != "start")
            animator->instanceFields[key("fraction")] = {DexValueKind::Int32, std::bit_cast<uint32_t>(1.0f)};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if ((reference.name == "isRunning" || reference.name == "isStarted") &&
        reference.prototypeDescriptor == "()Z") {
        const auto name = reference.name == "isRunning" ? "running" : "started";
        result = fieldOr(*animator, name, {DexValueKind::Int32, 0u});
        handled = true; return core::Status::ok();
    }
    if (reference.name == "getAnimatedFraction" && reference.prototypeDescriptor == "()F") {
        result = fieldOr(*animator, "fraction", {DexValueKind::Int32, std::bit_cast<uint32_t>(0.0f)});
        handled = true; return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
