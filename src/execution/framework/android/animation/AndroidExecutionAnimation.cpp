#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <functional>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kAnimator = "Landroid/animation/Animator;";
constexpr std::string_view kValueAnimator = "Landroid/animation/ValueAnimator;";
constexpr std::string_view kObjectAnimator = "Landroid/animation/ObjectAnimator;";
constexpr std::string_view kAnimatorSet = "Landroid/animation/AnimatorSet;";
constexpr std::string_view kAnimatorSetBuilder = "Landroid/animation/AnimatorSet$Builder;";
constexpr std::string_view kAnimatorInflater = "Landroid/animation/AnimatorInflater;";
constexpr std::string_view kStateListAnimator = "Landroid/animation/StateListAnimator;";
constexpr std::string_view kViewPropertyAnimator = "Landroid/view/ViewPropertyAnimator;";
constexpr std::string_view kViewAnimation = "Landroid/view/animation/Animation;";
constexpr std::string_view kTransformation = "Landroid/view/animation/Transformation;";
constexpr std::string_view kLinearInterpolator = "Landroid/view/animation/LinearInterpolator;";
constexpr std::string_view kAccelerateInterpolator = "Landroid/view/animation/AccelerateInterpolator;";
constexpr std::string_view kDecelerateInterpolator = "Landroid/view/animation/DecelerateInterpolator;";
constexpr std::string_view kAccelerateDecelerateInterpolator = "Landroid/view/animation/AccelerateDecelerateInterpolator;";
constexpr std::string_view kOvershootInterpolator = "Landroid/view/animation/OvershootInterpolator;";
constexpr std::string_view kAnticipateInterpolator = "Landroid/view/animation/AnticipateInterpolator;";
constexpr int32_t kXmlStartTag = 2;
constexpr int32_t kXmlEndTag = 3;

std::string key(std::string_view name) {
    return std::string("android.animation:") + std::string(name);
}

std::string viewAnimationKey(std::string_view name) {
    return std::string("android.view.animation:") + std::string(name);
}

DexResult viewAnimationFieldOr(const AndroidObjectInfo& object, std::string_view name,
                               DexResult fallback) {
    const auto it = object.instanceFields.find(viewAnimationKey(name));
    return it == object.instanceFields.end() ? fallback : it->second;
}

float registerFloat(uint32_t word) {
    return std::bit_cast<float>(word);
}

uint32_t floatRegister(float value) {
    return std::bit_cast<uint32_t>(value);
}

DexResult fieldOr(const AndroidObjectInfo& object, std::string_view name, DexResult fallback) {
    const auto it = object.instanceFields.find(key(name));
    return it == object.instanceFields.end() ? fallback : it->second;
}

struct AnimatorXmlAttribute {
    std::string name;
    std::string text;
    int32_t type = 0;
    uint32_t data = 0;
};}

core::Status AndroidExecutionContext::materializeAnimationInterpolator(
    uint32_t resourceID, AndroidObjectHandle& out) {
    out = 0;
    AndroidObjectHandle parserHandle = 0;
    auto status = materializeXmlResourceParser(resourceID, parserHandle);
    if (!status) return status;
    const auto* parser = object(parserHandle);
    if (parser == nullptr) return invalid("Animator interpolator parser allocation lost state");

    const AndroidObjectInfo* root = nullptr;
    for (const auto eventHandle : parser->objectList) {
        const auto* event = object(eventHandle);
        if (event == nullptr || event->intValue != kXmlStartTag || event->relatedHandle == 0) continue;
        root = object(event->relatedHandle);
        if (root != nullptr) break;
    }
    if (root == nullptr) return invalid("Animator interpolator XML has no root tag");

    std::string_view descriptor;
    if (root->stringValue == "linearInterpolator")
        descriptor = "Landroid/view/animation/LinearInterpolator;";
    else if (root->stringValue == "accelerateInterpolator")
        descriptor = "Landroid/view/animation/AccelerateInterpolator;";
    else if (root->stringValue == "decelerateInterpolator")
        descriptor = "Landroid/view/animation/DecelerateInterpolator;";
    else if (root->stringValue == "accelerateDecelerateInterpolator")
        descriptor = "Landroid/view/animation/AccelerateDecelerateInterpolator;";    else
        return unsupported("AnimatorInflater interpolator XML tag is not implemented");

    status = allocateObject(descriptor, out);
    if (!status) return status;
    auto* interpolator = mutableObject(out);
    if (interpolator == nullptr) return invalid("Animator interpolator allocation lost state");
    interpolator->intValue = static_cast<int32_t>(resourceID);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::materializeAnimatorResource(
    uint32_t resourceID, AndroidObjectHandle& out) {
    out = 0;
    AndroidObjectHandle parserHandle = 0;
    auto status = materializeXmlResourceParser(resourceID, parserHandle);
    if (!status) return status;

    auto eventAt = [&](size_t index) -> const AndroidObjectInfo* {
        const auto* parser = object(parserHandle);
        if (parser == nullptr || index >= parser->objectList.size()) return nullptr;
        return object(parser->objectList[index]);
    };
    auto copyNode = [&](AndroidObjectHandle nodeHandle, std::string& tag,
                        std::vector<AnimatorXmlAttribute>& attributes) -> core::Status {
        const auto* node = object(nodeHandle);
        if (node == nullptr) return invalid("AnimatorInflater XML node is invalid");
        tag = node->stringValue;
        attributes.clear();
        attributes.reserve(node->objectList.size());        for (const auto attributeHandle : node->objectList) {
            const auto* attribute = object(attributeHandle);
            if (attribute == nullptr) return invalid("AnimatorInflater XML attribute is invalid");
            attributes.push_back({attribute->stringValue, attribute->textValue,
                                  attribute->intValue,
                                  static_cast<uint32_t>(attribute->longValue)});
        }
        return core::Status::ok();
    };

    std::function<core::Status(size_t&, AndroidObjectHandle&)> inflateNode;
    inflateNode = [&](size_t& index, AndroidObjectHandle& animatorOut) -> core::Status {
        animatorOut = 0;
        const auto* start = eventAt(index);
        if (start == nullptr || start->intValue != kXmlStartTag || start->relatedHandle == 0)
            return invalid("AnimatorInflater expected an XML start tag");
        const uint32_t depth = static_cast<uint32_t>(start->longValue);
        std::string tag;
        std::vector<AnimatorXmlAttribute> attributes;
        auto nodeStatus = copyNode(start->relatedHandle, tag, attributes);
        if (!nodeStatus) return nodeStatus;
        ++index;

        const bool isSet = tag == "set";
        const bool isObjectAnimator = tag == "objectAnimator";
        const bool isValueAnimator = tag == "animator";
        if (!(isSet || isObjectAnimator || isValueAnimator))
            return unsupported("AnimatorInflater XML tag is not implemented: " + tag);        const std::string descriptor = isSet ? std::string(kAnimatorSet) :
            (isObjectAnimator ? std::string(kObjectAnimator) : std::string(kValueAnimator));
        nodeStatus = allocateObject(descriptor, animatorOut);
        if (!nodeStatus) return nodeStatus;
        auto* animator = mutableObject(animatorOut);
        if (animator == nullptr) return invalid("AnimatorInflater allocation lost state");
        animator->intValue = static_cast<int32_t>(resourceID);

        if (!isSet) {
            animator->instanceFields[key("duration")] = {DexValueKind::Wide64, 300u};
            animator->instanceFields[key("startDelay")] = {DexValueKind::Wide64, 0u};
            animator->instanceFields[key("repeatCount")] = {DexValueKind::Int32, 0u};
            animator->instanceFields[key("repeatMode")] = {DexValueKind::Int32, 1u};
            AndroidObjectHandle holders = 0;
            nodeStatus = allocateObject("[Landroid/animation/PropertyValuesHolder;", holders);
            if (!nodeStatus) return nodeStatus;
            auto* holderArray = mutableObject(holders);
            if (holderArray == nullptr) return invalid("Animator values allocation lost state");
            holderArray->arrayDescriptor = "[Landroid/animation/PropertyValuesHolder;";
            animator = mutableObject(animatorOut);
            animator->instanceFields[key("values")] = {DexValueKind::ObjectReference, holders};
        }

        for (const auto& attribute : attributes) {
            animator = mutableObject(animatorOut);
            if (animator == nullptr) return invalid("AnimatorInflater object became invalid");            if (isSet && attribute.name == "ordering") {
                animator->instanceFields[key("ordering")] = {DexValueKind::Int32, attribute.data};
                continue;
            }
            if (!isSet && attribute.name == "duration") {
                animator->instanceFields[key("duration")] = {DexValueKind::Wide64, attribute.data};
                continue;
            }
            if (!isSet && attribute.name == "startOffset") {
                animator->instanceFields[key("startDelay")] = {DexValueKind::Wide64, attribute.data};
                continue;
            }
            if (!isSet && attribute.name == "repeatCount") {
                animator->instanceFields[key("repeatCount")] = {DexValueKind::Int32, attribute.data};
                continue;
            }
            if (!isSet && attribute.name == "repeatMode") {
                animator->instanceFields[key("repeatMode")] = {DexValueKind::Int32, attribute.data};
                continue;
            }
            if (isObjectAnimator && attribute.name == "propertyName") {
                animator->textValue = attribute.text;
                continue;
            }
            if (!isSet && attribute.name == "interpolator") {
                if (attribute.type != 0x01 || attribute.data == 0)
                    return unsupported("AnimatorInflater requires a resource-backed interpolator");
                AndroidObjectHandle interpolator = 0;                nodeStatus = materializeAnimationInterpolator(attribute.data, interpolator);
                if (!nodeStatus) return nodeStatus;
                animator = mutableObject(animatorOut);
                animator->instanceFields[key("interpolator")] =
                    {DexValueKind::ObjectReference, interpolator};
                continue;
            }
            if (!isSet && (attribute.name == "valueFrom" || attribute.name == "valueTo" ||
                           attribute.name == "valueType" || attribute.name == "pathData" ||
                           attribute.name == "propertyXName" || attribute.name == "propertyYName")) {
                return unsupported("AnimatorInflater value/path XML requires PropertyValuesHolder semantics");
            }
            return unsupported("AnimatorInflater XML attribute is not implemented: " + attribute.name);
        }

        while (true) {
            const auto* event = eventAt(index);
            if (event == nullptr) return invalid("AnimatorInflater XML ended before matching end tag");
            if (event->intValue == kXmlEndTag && static_cast<uint32_t>(event->longValue) == depth) {
                ++index;
                break;
            }
            if (event->intValue != kXmlStartTag)
                return invalid("AnimatorInflater encountered an unexpected XML event");
            if (!isSet)
                return unsupported("Nested PropertyValuesHolder animator XML is not implemented yet");
            AndroidObjectHandle child = 0;
            nodeStatus = inflateNode(index, child);
            if (!nodeStatus) return nodeStatus;            animator = mutableObject(animatorOut);
            if (animator == nullptr) return invalid("AnimatorSet became invalid while adding child");
            animator->objectList.push_back(child);
        }
        return core::Status::ok();
    };

    size_t index = 0;
    const auto* parser = object(parserHandle);
    if (parser == nullptr) return invalid("AnimatorInflater parser allocation lost state");
    while (index < parser->objectList.size()) {
        const auto* event = eventAt(index);
        if (event != nullptr && event->intValue == kXmlStartTag) break;
        ++index;
    }
    if (index >= parser->objectList.size()) return invalid("AnimatorInflater XML has no animator root");
    status = inflateNode(index, out);
    if (!status) return status;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidAnimationSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;

    if (reference.classDescriptor == "Landroid/view/animation/AnimationUtils;" &&
        reference.name == "currentAnimationTimeMillis" &&
        reference.prototypeDescriptor == "()J" && request.argumentWords.empty()) {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
        result = {DexValueKind::Wide64, static_cast<uint64_t>(millis)};
        handled = true;
        return core::Status::ok();
    }

    const bool interpolatorClass =
        reference.classDescriptor == kLinearInterpolator ||
        reference.classDescriptor == kAccelerateInterpolator ||
        reference.classDescriptor == kDecelerateInterpolator ||
        reference.classDescriptor == kAccelerateDecelerateInterpolator ||
        reference.classDescriptor == kOvershootInterpolator ||
        reference.classDescriptor == kAnticipateInterpolator;

    if (interpolatorClass && reference.name == "<init>" && !request.argumentWords.empty()) {
        auto* state = mutableObject(request.argumentWords[0]);
        if (state == nullptr) return invalid("Animation interpolator receiver is invalid");
        float parameter = 1.0f;
        if ((reference.classDescriptor == kAccelerateInterpolator ||
             reference.classDescriptor == kDecelerateInterpolator ||
             reference.classDescriptor == kOvershootInterpolator ||
             reference.classDescriptor == kAnticipateInterpolator) &&
            reference.prototypeDescriptor == "(F)V" && request.argumentWords.size() == 2) {
            parameter = registerFloat(request.argumentWords[1]);
        } else if (!(reference.prototypeDescriptor == "()V" ||
                     reference.prototypeDescriptor ==
                         "(Landroid/content/Context;Landroid/util/AttributeSet;)V")) {
            return core::Status::ok();
        }
        state->instanceFields[viewAnimationKey("factor")] =
            {DexValueKind::Int32, floatRegister(parameter)};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (interpolatorClass && reference.name == "getInterpolation" &&
        reference.prototypeDescriptor == "(F)F" && request.argumentWords.size() == 2) {
        const auto* state = object(request.argumentWords[0]);
        if (state == nullptr) return invalid("Animation interpolator receiver is invalid");
        const float input = std::clamp(registerFloat(request.argumentWords[1]), 0.0f, 1.0f);
        const float parameter = registerFloat(static_cast<uint32_t>(
            viewAnimationFieldOr(*state, "factor",
                                 {DexValueKind::Int32, floatRegister(1.0f)}).bits));
        float value = input;
        if (reference.classDescriptor == kAccelerateInterpolator) {
            value = parameter == 1.0f ? input * input : std::pow(input, 2.0f * parameter);
        } else if (reference.classDescriptor == kDecelerateInterpolator) {
            value = parameter == 1.0f
                ? 1.0f - (1.0f - input) * (1.0f - input)
                : 1.0f - std::pow(1.0f - input, 2.0f * parameter);
        } else if (reference.classDescriptor == kAccelerateDecelerateInterpolator) {
            value = static_cast<float>(std::cos((input + 1.0f) * 3.14159265358979323846) / 2.0 + 0.5);
        } else if (reference.classDescriptor == kOvershootInterpolator) {
            const float t = input - 1.0f;
            value = t * t * ((parameter + 1.0f) * t + parameter) + 1.0f;
        } else if (reference.classDescriptor == kAnticipateInterpolator) {
            value = input * input * ((parameter + 1.0f) * input - parameter);
        }
        result = {DexValueKind::Int32, floatRegister(value)};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor == kTransformation) {
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V" &&
            request.argumentWords.size() == 1) {
            auto* state = mutableObject(request.argumentWords[0]);
            if (state == nullptr) return invalid("Transformation receiver is invalid");
            state->instanceFields[viewAnimationKey("alpha")] =
                {DexValueKind::Int32, floatRegister(1.0f)};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (request.argumentWords.empty()) return core::Status::ok();
        auto* state = mutableObject(request.argumentWords[0]);
        if (state == nullptr) return invalid("Transformation receiver is invalid");
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            state->instanceFields[viewAnimationKey("alpha")] =
                {DexValueKind::Int32, floatRegister(1.0f)};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (reference.name == "setAlpha" && reference.prototypeDescriptor == "(F)V" &&
            request.argumentWords.size() == 2) {
            state->instanceFields[viewAnimationKey("alpha")] =
                {DexValueKind::Int32, request.argumentWords[1]};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (reference.name == "getAlpha" && reference.prototypeDescriptor == "()F") {
            result = viewAnimationFieldOr(*state, "alpha",
                {DexValueKind::Int32, floatRegister(1.0f)});
            handled = true; return core::Status::ok();
        }
    }

    if (reference.classDescriptor == kViewAnimation) {
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V" &&
            request.argumentWords.size() == 1) {
            auto* animation = mutableObject(request.argumentWords[0]);
            if (animation == nullptr) return invalid("Animation receiver is invalid");
            animation->instanceFields[viewAnimationKey("duration")] = {DexValueKind::Wide64, 0u};
            animation->instanceFields[viewAnimationKey("startOffset")] = {DexValueKind::Wide64, 0u};
            animation->instanceFields[viewAnimationKey("repeatCount")] = {DexValueKind::Int32, 0u};
            animation->instanceFields[viewAnimationKey("repeatMode")] = {DexValueKind::Int32, 1u};
            animation->instanceFields[viewAnimationKey("fillBefore")] = {DexValueKind::Int32, 1u};
            animation->instanceFields[viewAnimationKey("fillAfter")] = {DexValueKind::Int32, 0u};
            animation->instanceFields[viewAnimationKey("started")] = {DexValueKind::Int32, 0u};
            animation->instanceFields[viewAnimationKey("ended")] = {DexValueKind::Int32, 0u};
            animation->instanceFields[viewAnimationKey("initialized")] = {DexValueKind::Int32, 0u};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (request.argumentWords.empty()) return core::Status::ok();
        auto* animation = mutableObject(request.argumentWords[0]);
        if (animation == nullptr) return invalid("Animation receiver is invalid");
        if (reference.name == "setDuration" && reference.prototypeDescriptor == "(J)V" &&
            request.argumentWords.size() == 3) {
            const uint64_t value = static_cast<uint64_t>(request.argumentWords[1]) |
                (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
            animation->instanceFields[viewAnimationKey("duration")] = {DexValueKind::Wide64, value};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (reference.name == "getDuration" && reference.prototypeDescriptor == "()J") {
            result = viewAnimationFieldOr(*animation, "duration", {DexValueKind::Wide64, 0u});
            handled = true; return core::Status::ok();
        }
        if (reference.name == "setStartOffset" && reference.prototypeDescriptor == "(J)V" &&
            request.argumentWords.size() == 3) {
            const uint64_t value = static_cast<uint64_t>(request.argumentWords[1]) |
                (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
            animation->instanceFields[viewAnimationKey("startOffset")] = {DexValueKind::Wide64, value};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (reference.name == "getStartOffset" && reference.prototypeDescriptor == "()J") {
            result = viewAnimationFieldOr(*animation, "startOffset", {DexValueKind::Wide64, 0u});
            handled = true; return core::Status::ok();
        }
        if (reference.name == "setInterpolator" &&
            reference.prototypeDescriptor == "(Landroid/view/animation/Interpolator;)V" &&
            request.argumentWords.size() == 2) {
            animation->instanceFields[viewAnimationKey("interpolator")] =
                {DexValueKind::ObjectReference, request.argumentWords[1]};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (reference.name == "setAnimationListener" &&
            reference.prototypeDescriptor == "(Landroid/view/animation/Animation$AnimationListener;)V" &&
            request.argumentWords.size() == 2) {
            animation->callbackHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if ((reference.name == "setFillBefore" || reference.name == "setFillAfter") &&
            reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
            animation->instanceFields[viewAnimationKey(reference.name == "setFillBefore" ?
                "fillBefore" : "fillAfter")] = {DexValueKind::Int32, request.argumentWords[1] != 0};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if ((reference.name == "getFillBefore" || reference.name == "getFillAfter") &&
            reference.prototypeDescriptor == "()Z") {
            const auto name = reference.name == "getFillBefore" ? "fillBefore" : "fillAfter";
            result = viewAnimationFieldOr(*animation, name,
                {DexValueKind::Int32, reference.name == "getFillBefore" ? 1u : 0u});
            handled = true; return core::Status::ok();
        }
        if ((reference.name == "setRepeatCount" || reference.name == "setRepeatMode") &&
            reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
            animation->instanceFields[viewAnimationKey(reference.name == "setRepeatCount" ?
                "repeatCount" : "repeatMode")] = {DexValueKind::Int32, request.argumentWords[1]};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if ((reference.name == "getRepeatCount" || reference.name == "getRepeatMode") &&
            reference.prototypeDescriptor == "()I") {
            const auto name = reference.name == "getRepeatCount" ? "repeatCount" : "repeatMode";
            result = viewAnimationFieldOr(*animation, name,
                {DexValueKind::Int32, reference.name == "getRepeatMode" ? 1u : 0u});
            handled = true; return core::Status::ok();
        }
        if (reference.name == "initialize" && reference.prototypeDescriptor == "(IIII)V" &&
            request.argumentWords.size() == 5) {
            animation->instanceFields[viewAnimationKey("initialized")] = {DexValueKind::Int32, 1u};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (reference.name == "isInitialized" && reference.prototypeDescriptor == "()Z") {
            result = viewAnimationFieldOr(*animation, "initialized", {DexValueKind::Int32, 0u});
            handled = true; return core::Status::ok();
        }
        if ((reference.name == "reset" || reference.name == "cancel") &&
            reference.prototypeDescriptor == "()V") {
            animation->instanceFields[viewAnimationKey("started")] = {DexValueKind::Int32, 0u};
            animation->instanceFields[viewAnimationKey("ended")] =
                {DexValueKind::Int32, reference.name == "cancel" ? 1u : 0u};
            if (reference.name == "reset")
                animation->instanceFields[viewAnimationKey("initialized")] = {DexValueKind::Int32, 0u};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (reference.name == "start" && reference.prototypeDescriptor == "()V") {
            animation->instanceFields[viewAnimationKey("started")] = {DexValueKind::Int32, 1u};
            animation->instanceFields[viewAnimationKey("ended")] = {DexValueKind::Int32, 0u};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if ((reference.name == "hasStarted" || reference.name == "hasEnded") &&
            reference.prototypeDescriptor == "()Z") {
            result = viewAnimationFieldOr(*animation, reference.name == "hasStarted" ?
                "started" : "ended", {DexValueKind::Int32, 0u});
            handled = true; return core::Status::ok();
        }
        if (reference.name == "applyTransformation" &&
            reference.prototypeDescriptor == "(FLandroid/view/animation/Transformation;)V" &&
            request.argumentWords.size() == 3) {
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
    }

    // android.view.ViewPropertyAnimator: AndroidX and Material chain property changes and rely
    // on the animation finishing before they continue (hiding a view, revealing a container).
    // Mosaic applies each property to the target view immediately — the same zero-duration
    // strategy used for every other animation — and reports start/end synchronously so guest
    // listeners observe the transition they expect.
    if (reference.classDescriptor == kViewPropertyAnimator) {
        if (request.kind != DexInvokeKind::Static && !request.argumentWords.empty()) {
            auto* animatorObject = mutableObject(request.argumentWords[0]);
            if (animatorObject == nullptr)
                return invalid("ViewPropertyAnimator receiver is invalid");
            AndroidObjectHandle targetHandle = animatorObject->relatedHandle;
            auto* target = mutableObject(targetHandle);
            auto key = [](std::string_view name) {
                return std::string("android.view.View:") + std::string(name);
            };
            auto setFloatProperty = [&](std::string_view name, float value) {
                if (target == nullptr) return;
                target->instanceFields[key(name)] = {DexValueKind::Int32, std::bit_cast<uint32_t>(value)};
            };
            auto readIntProperty = [&](std::string_view name) -> int32_t {
                if (target == nullptr) return 0;
                const auto found = target->instanceFields.find(key(name));
                return found == target->instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
            };
            struct FloatMethod { std::string_view name; std::string_view property; };
            static constexpr FloatMethod kDirect[] = {
                {"translationX", "translationX"}, {"translationY", "translationY"},
                {"translationZ", "translationZ"}, {"rotation", "rotation"},
                {"rotationX", "rotationX"},       {"rotationY", "rotationY"},
                {"scaleX", "scaleX"},             {"scaleY", "scaleY"},
                {"alpha", "alpha"},               {"pivotX", "pivotX"},
                {"pivotY", "pivotY"},
            };
            for (const auto& method : kDirect) {
                if (reference.name != method.name ||
                    reference.prototypeDescriptor != "(F)Landroid/view/ViewPropertyAnimator;" ||
                    request.argumentWords.size() != 2)
                    continue;
                setFloatProperty(method.property, std::bit_cast<float>(request.argumentWords[1]));
                result = {DexValueKind::ObjectReference, request.argumentWords[0]};
                handled = true;
                return core::Status::ok();
            }
            // x/y address the visual position, which is the layout edge plus its translation.
            if ((reference.name == "x" || reference.name == "y") &&
                reference.prototypeDescriptor == "(F)Landroid/view/ViewPropertyAnimator;" &&
                request.argumentWords.size() == 2) {
                const bool horizontal = reference.name == "x";
                const float value = std::bit_cast<float>(request.argumentWords[1]);
                const int32_t origin = readIntProperty(horizontal ? "left" : "top");
                setFloatProperty(horizontal ? "translationX" : "translationY",
                                 value - static_cast<float>(origin));
                result = {DexValueKind::ObjectReference, request.argumentWords[0]};
                handled = true;
                return core::Status::ok();
            }
            const bool relative = reference.name.ends_with("By");
            if (relative && reference.prototypeDescriptor == "(F)Landroid/view/ViewPropertyAnimator;" &&
                request.argumentWords.size() == 2) {
                const std::string_view property = reference.name.substr(0, reference.name.size() - 2);
                auto* current = mutableObject(targetHandle);
                float currentValue = 0.0f;
                if (current != nullptr) {
                    const auto found = current->instanceFields.find(key(property));
                    if (found != current->instanceFields.end())
                        currentValue =
                            std::bit_cast<float>(static_cast<uint32_t>(found->second.bits));
                }
                setFloatProperty(property,
                                 currentValue + std::bit_cast<float>(request.argumentWords[1]));
                result = {DexValueKind::ObjectReference, request.argumentWords[0]};
                handled = true;
                return core::Status::ok();
            }
            if ((reference.name == "setDuration" || reference.name == "setStartDelay") &&
                reference.prototypeDescriptor == "(J)Landroid/view/ViewPropertyAnimator;" &&
                request.argumentWords.size() == 3) {
                animatorObject->instanceFields[key(reference.name)] = {
                    DexValueKind::Wide64,
                    static_cast<uint64_t>(request.argumentWords[1]) |
                        (static_cast<uint64_t>(request.argumentWords[2]) << 32u)};
                result = {DexValueKind::ObjectReference, request.argumentWords[0]};
                handled = true;
                return core::Status::ok();
            }
            const bool storesReference = reference.name == "setListener" ||
                                         reference.name == "setUpdateListener" ||
                                         reference.name == "setInterpolator" ||
                                         reference.name == "withStartAction" ||
                                         reference.name == "withEndAction";
            if (storesReference && request.argumentWords.size() == 2 &&
                reference.prototypeDescriptor.starts_with("(L") &&
                reference.prototypeDescriptor.ends_with(")Landroid/view/ViewPropertyAnimator;")) {
                animatorObject->instanceFields[key(reference.name)] =
                    {DexValueKind::ObjectReference, request.argumentWords[1]};
                result = {DexValueKind::ObjectReference, request.argumentWords[0]};
                handled = true;
                return core::Status::ok();
            }
            if (reference.name == "withLayer" && reference.prototypeDescriptor == "()Landroid/view/ViewPropertyAnimator;") {
                result = {DexValueKind::ObjectReference, request.argumentWords[0]};
                handled = true;
                return core::Status::ok();
            }
            if (reference.name == "start" && reference.prototypeDescriptor == "()V") {
                // Zero-duration: run the queued actions and the end listener now, using normal
                // guest dispatch so interpreted DEX listeners run like any other callback.
                auto invokeRunnable = [&](AndroidObjectHandle runnable) -> core::Status {
                    if (runnable == 0 || object(runnable) == nullptr) return core::Status::ok();
                    const LoadedDex* dex = nullptr;
                    DexMethodDefinition method;
                    std::string frameworkClass;
                    auto status = resolveVirtualTarget(runnable, "run", "()V", dex, method,
                                                       frameworkClass);
                    if (!status) return status;
                    if (dex != nullptr) {
                        DexResult callback;
                        const DexRegister incoming[] = {runnable};
                        return executeDefinedMethodInternal(*dex, method, incoming, 0, callback);
                    }
                    DexMethodReference proxy;
                    proxy.classDescriptor = frameworkClass.empty() ? std::string("Ljava/lang/Object;")
                                                                   : frameworkClass;
                    proxy.name = "run";
                    proxy.prototypeDescriptor = "()V";
                    const DexRegister words[] = {runnable};
                    const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
                    DexResult callback;
                    return dispatchFramework(proxy, proxyRequest, callback);
                };
                auto invokeListener = [&](AndroidObjectHandle listener,
                                          std::string_view methodName) -> core::Status {
                    if (listener == 0 || object(listener) == nullptr) return core::Status::ok();
                    const LoadedDex* dex = nullptr;
                    DexMethodDefinition method;
                    std::string frameworkClass;
                    auto status = resolveVirtualTarget(listener, methodName,
                                                       "(Landroid/animation/Animator;)V", dex,
                                                       method, frameworkClass);
                    if (!status) return status;
                    if (dex != nullptr) {
                        DexResult callback;
                        const DexRegister incoming[] = {listener, request.argumentWords[0]};
                        return executeDefinedMethodInternal(*dex, method, incoming, 0, callback);
                    }
                    DexMethodReference proxy;
                    proxy.classDescriptor = frameworkClass.empty() ? std::string("Ljava/lang/Object;")
                                                                   : frameworkClass;
                    proxy.name = std::string(methodName);
                    proxy.prototypeDescriptor = "(Landroid/animation/Animator;)V";
                    const DexRegister words[] = {listener, request.argumentWords[0]};
                    const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
                    DexResult callback;
                    return dispatchFramework(proxy, proxyRequest, callback);
                };
                auto stored = [&](std::string_view name) -> AndroidObjectHandle {
                    if (animatorObject == nullptr) return 0;
                    const auto found = animatorObject->instanceFields.find(key(name));
                    return found == animatorObject->instanceFields.end()
                               ? 0u
                               : static_cast<AndroidObjectHandle>(found->second.bits);
                };
                auto status = invokeRunnable(stored("withStartAction"));
                if (!status) return status;
                auto* listenerState = animatorObject;
                if (listenerState != nullptr) {
                    const AndroidObjectHandle listener = stored("setListener");
                    if (listener != 0) {
                        const auto* listenerObject = object(listener);
                        if (listenerObject != nullptr) {
                            status = invokeListener(listener, "onAnimationStart");
                            if (!status) return status;
                        }
                    }
                }
                status = invokeRunnable(stored("withEndAction"));
                if (!status) return status;
                const AndroidObjectHandle listener = stored("setListener");
                if (listener != 0) {
                    status = invokeListener(listener, "onAnimationEnd");
                    if (!status) return status;
                }
                result.kind = DexValueKind::Void;
                handled = true;
                return core::Status::ok();
            }
            if (reference.name == "cancel" && reference.prototypeDescriptor == "()V") {
                result.kind = DexValueKind::Void;
                handled = true;
                return core::Status::ok();
            }
        }
        return core::Status::ok();
    }

    if (reference.classDescriptor == kStateListAnimator) {
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V" &&
            request.argumentWords.size() == 1) {
            if (object(request.argumentWords[0]) == nullptr)
                return invalid("StateListAnimator receiver is invalid");
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (reference.name == "addState" &&
            reference.prototypeDescriptor == "([ILandroid/animation/Animator;)V" &&
            request.argumentWords.size() == 3) {
            auto* stateList = mutableObject(request.argumentWords[0]);
            const auto* states = object(request.argumentWords[1]);
            const auto* animator = object(request.argumentWords[2]);
            if (stateList == nullptr || states == nullptr || states->arrayDescriptor != "[I")
                return invalid("StateListAnimator.addState requires a valid state spec");
            if (animator == nullptr) return invalid("StateListAnimator.addState animator is invalid");
            bool isAnimator = false;
            auto status = isDescriptorAssignableFrom(kAnimator, animator->classDescriptor, isAnimator);
            if (!status) return status;
            if (!isAnimator) return invalid("StateListAnimator.addState requires an Animator");
            stateList = mutableObject(request.argumentWords[0]);
            stateList->objectList.push_back(request.argumentWords[1]);
            stateList->objectList.push_back(request.argumentWords[2]);
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
    }
    if (reference.classDescriptor == kAnimatorInflater &&
        reference.name == "loadAnimator" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/Context;I)Landroid/animation/Animator;" &&
        request.argumentWords.size() == 2) {
        AndroidObjectHandle animator = 0;
        auto status = materializeAnimatorResource(request.argumentWords[1], animator);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, animator};
        handled = true;
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Landroid/view/animation/AnimationUtils;" &&
        reference.name == "loadInterpolator" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/Context;I)Landroid/view/animation/Interpolator;" &&
        request.argumentWords.size() == 2) {
        AndroidObjectHandle interpolator = 0;
        auto status = materializeAnimationInterpolator(request.argumentWords[1], interpolator);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, interpolator};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor == kAnimatorSet && reference.name == "play" &&
        reference.prototypeDescriptor ==
            "(Landroid/animation/Animator;)Landroid/animation/AnimatorSet$Builder;" &&
        request.argumentWords.size() == 2) {
        auto* set = mutableObject(request.argumentWords[0]);
        const auto* child = object(request.argumentWords[1]);
        if (set == nullptr || child == nullptr) return invalid("AnimatorSet.play arguments are invalid");
        bool isAnimator = false;
        auto status = isDescriptorAssignableFrom(kAnimator, child->classDescriptor, isAnimator);
        if (!status) return status;
        if (!isAnimator) return invalid("AnimatorSet.play requires an Animator");
        if (std::find(set->objectList.begin(), set->objectList.end(), request.argumentWords[1]) ==
            set->objectList.end()) set->objectList.push_back(request.argumentWords[1]);
        AndroidObjectHandle builderHandle = 0;
        status = allocateObject(kAnimatorSetBuilder, builderHandle);
        if (!status) return status;
        auto* builder = mutableObject(builderHandle);
        if (builder == nullptr) return invalid("AnimatorSet.Builder allocation lost state");
        builder->relatedHandle = request.argumentWords[0];
        builder->objectList = {request.argumentWords[1]};
        result = {DexValueKind::ObjectReference, builderHandle};
        handled = true; return core::Status::ok();
    }
    if (reference.classDescriptor == kAnimatorSetBuilder && reference.name == "with" &&
        reference.prototypeDescriptor ==
            "(Landroid/animation/Animator;)Landroid/animation/AnimatorSet$Builder;" &&
        request.argumentWords.size() == 2) {
        auto* builder = mutableObject(request.argumentWords[0]);
        const auto* child = object(request.argumentWords[1]);
        if (builder == nullptr || child == nullptr || builder->relatedHandle == 0)
            return invalid("AnimatorSet.Builder.with arguments are invalid");
        bool isAnimator = false;
        auto status = isDescriptorAssignableFrom(kAnimator, child->classDescriptor, isAnimator);
        if (!status) return status;
        if (!isAnimator) return invalid("AnimatorSet.Builder.with requires an Animator");
        const auto setHandle = builder->relatedHandle;
        auto* set = mutableObject(setHandle);
        if (set == nullptr || set->classDescriptor != kAnimatorSet)
            return invalid("AnimatorSet.Builder lost its owning AnimatorSet");
        if (std::find(set->objectList.begin(), set->objectList.end(), request.argumentWords[1]) ==
            set->objectList.end()) set->objectList.push_back(request.argumentWords[1]);
        builder = mutableObject(request.argumentWords[0]);
        builder->objectList.push_back(request.argumentWords[1]);
        result = {DexValueKind::ObjectReference, request.argumentWords[0]};
        handled = true; return core::Status::ok();
    }
    if (reference.classDescriptor == kAnimatorSet &&
        (reference.name == "playSequentially" || reference.name == "playTogether") &&
        request.argumentWords.size() == 2) {
        auto* set = mutableObject(request.argumentWords[0]);
        const auto* source = object(request.argumentWords[1]);
        if (set == nullptr || source == nullptr)
            return invalid("AnimatorSet child collection is invalid");
        std::vector<AndroidObjectHandle> children;
        if (source->arrayDescriptor == "[Landroid/animation/Animator;") {
            children.reserve(source->arrayElements.size());
            for (const auto& value : source->arrayElements) {
                if (value.kind != DexValueKind::ObjectReference)
                    return invalid("AnimatorSet child array contains a non-object value");
                if (value.bits != 0) children.push_back(static_cast<AndroidObjectHandle>(value.bits));
            }
        } else if (isJavaListDescriptor(source->classDescriptor) ||
                   source->classDescriptor == "Ljava/util/Collection;") {
            children = source->objectList;
        } else {
            return invalid("AnimatorSet requires Animator[] or Collection children");
        }
        for (const auto childHandle : children) {
            const auto* child = object(childHandle);
            if (child == nullptr) return invalid("AnimatorSet child handle is invalid");
            bool isAnimator = false;
            auto status = isDescriptorAssignableFrom(kAnimator, child->classDescriptor, isAnimator);
            if (!status) return status;
            if (!isAnimator) return invalid("AnimatorSet child is not an Animator");
        }
        set = mutableObject(request.argumentWords[0]);
        set->objectList = std::move(children);
        set->instanceFields[key("ordering")] = {
            DexValueKind::Int32, reference.name == "playSequentially" ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    const bool animatorClass = reference.classDescriptor == kAnimator ||
        reference.classDescriptor == kValueAnimator ||
        reference.classDescriptor == kObjectAnimator || reference.classDescriptor == kAnimatorSet;
    if (!animatorClass) return core::Status::ok();

    if (reference.name == "<init>" && reference.prototypeDescriptor == "()V" &&
        request.argumentWords.size() == 1) {
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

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

    const bool objectPrimitiveFactory = reference.classDescriptor == kObjectAnimator &&
        (reference.name == "ofFloat" || reference.name == "ofInt") &&
        request.argumentWords.size() == 3 &&
        (reference.prototypeDescriptor ==
             "(Ljava/lang/Object;Ljava/lang/String;[F)Landroid/animation/ObjectAnimator;" ||
         reference.prototypeDescriptor ==
             "(Ljava/lang/Object;Ljava/lang/String;[I)Landroid/animation/ObjectAnimator;" ||
         reference.prototypeDescriptor ==
             "(Ljava/lang/Object;Landroid/util/Property;[F)Landroid/animation/ObjectAnimator;" ||
         reference.prototypeDescriptor ==
             "(Ljava/lang/Object;Landroid/util/Property;[I)Landroid/animation/ObjectAnimator;");
    if (objectPrimitiveFactory) {
        if (request.argumentWords[0] == 0 || object(request.argumentWords[0]) == nullptr)
            return invalid("ObjectAnimator target is invalid");
        const auto* property = object(request.argumentWords[1]);
        const auto* values = object(request.argumentWords[2]);
        const std::string_view expected = reference.name == "ofFloat" ? "[F" : "[I";
        const bool stringProperty = property != nullptr && property->kind == AndroidObjectKind::String;
        bool objectProperty = false;
        if (property != nullptr && !stringProperty) {
            auto propertyStatus = isDescriptorAssignableFrom(
                "Landroid/util/Property;", property->classDescriptor, objectProperty);
            if (!propertyStatus) return propertyStatus;
        }
        if ((!stringProperty && !objectProperty) || values == nullptr ||
            values->arrayDescriptor != expected)
            return invalid("ObjectAnimator primitive factory arguments are invalid");
        AndroidObjectHandle animator = 0;
        auto status = allocateObject(std::string(kObjectAnimator), animator);
        if (!status) return status;
        auto* state = mutableObject(animator);
        if (state == nullptr) return invalid("ObjectAnimator factory allocation lost state");
        state->relatedHandle = request.argumentWords[0];
        state->textValue = property->stringValue;
        state->instanceFields[key("property")] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        state->instanceFields[key("values")] =
            {DexValueKind::ObjectReference, request.argumentWords[2]};
        state->instanceFields[key("duration")] = {DexValueKind::Wide64, 300u};
        result = {DexValueKind::ObjectReference, animator};
        handled = true;
        return core::Status::ok();
    }

    const bool objectValueFactory = reference.classDescriptor == kObjectAnimator &&
        reference.name == "ofObject" && request.argumentWords.size() == 4 &&
        (reference.prototypeDescriptor ==
             "(Ljava/lang/Object;Ljava/lang/String;Landroid/animation/TypeEvaluator;[Ljava/lang/Object;)Landroid/animation/ObjectAnimator;" ||
         reference.prototypeDescriptor ==
             "(Ljava/lang/Object;Landroid/util/Property;Landroid/animation/TypeEvaluator;[Ljava/lang/Object;)Landroid/animation/ObjectAnimator;");
    if (objectValueFactory) {
        if (request.argumentWords[0] == 0 || object(request.argumentWords[0]) == nullptr)
            return invalid("ObjectAnimator.ofObject target is invalid");
        const auto* property = object(request.argumentWords[1]);
        const auto* values = object(request.argumentWords[3]);
        const bool stringProperty = property != nullptr && property->kind == AndroidObjectKind::String;
        bool objectProperty = false;
        if (property != nullptr && !stringProperty) {
            auto propertyStatus = isDescriptorAssignableFrom(
                "Landroid/util/Property;", property->classDescriptor, objectProperty);
            if (!propertyStatus) return propertyStatus;
        }
        if ((!stringProperty && !objectProperty) || values == nullptr || values->arrayDescriptor.empty() ||
            values->arrayDescriptor.front() != '[')
            return invalid("ObjectAnimator.ofObject arguments are invalid");
        AndroidObjectHandle animator = 0;
        auto status = allocateObject(std::string(kObjectAnimator), animator);
        if (!status) return status;
        auto* state = mutableObject(animator);
        if (state == nullptr) return invalid("ObjectAnimator.ofObject allocation lost state");
        state->relatedHandle = request.argumentWords[0];
        state->textValue = property->stringValue;
        state->instanceFields[key("property")] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        state->instanceFields[key("evaluator")] =
            {DexValueKind::ObjectReference, request.argumentWords[2]};
        state->instanceFields[key("values")] =
            {DexValueKind::ObjectReference, request.argumentWords[3]};
        state->instanceFields[key("duration")] = {DexValueKind::Wide64, 300u};
        result = {DexValueKind::ObjectReference, animator};
        handled = true;
        return core::Status::ok();
    }

    if (request.argumentWords.empty()) return core::Status::ok();
    auto* animator = mutableObject(request.argumentWords[0]);
    if (animator == nullptr) return invalid("Animator receiver is invalid");

    if (reference.classDescriptor == kAnimatorSet && reference.name == "getChildAnimations" &&
        reference.prototypeDescriptor == "()Ljava/util/ArrayList;") {
        const auto children = animator->objectList;
        AndroidObjectHandle listHandle = 0;
        auto status = allocateObject("Ljava/util/ArrayList;", listHandle);
        if (!status) return status;
        auto* list = mutableObject(listHandle);
        if (list == nullptr) return invalid("AnimatorSet child list allocation lost state");
        list->objectList = children;
        result = {DexValueKind::ObjectReference, listHandle}; handled = true; return core::Status::ok();
    }
    if (reference.classDescriptor == kObjectAnimator && reference.name == "getPropertyName" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
        const std::string propertyName = animator->textValue;
        AndroidObjectHandle property = 0;
        auto status = internString(propertyName, property);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, property}; handled = true; return core::Status::ok();
    }
    if (reference.name == "getValues" &&
        reference.prototypeDescriptor == "()[Landroid/animation/PropertyValuesHolder;") {
        result = fieldOr(*animator, "values", {DexValueKind::ObjectReference, 0u});
        handled = true; return core::Status::ok();
    }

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
        const AndroidObjectHandle animatorHandle = request.argumentWords[0];
        const auto listeners = animator->lifecycleCallbacks;
        auto notifyListeners = [&](std::string_view methodName) -> core::Status {
            for (const AndroidObjectHandle listener : listeners) {
                if (listener == 0 || object(listener) == nullptr) continue;
                const LoadedDex* listenerDex = nullptr;
                DexMethodDefinition callback;
                std::string frameworkClass;
                auto status = resolveVirtualTarget(
                    listener, methodName, "(Landroid/animation/Animator;)V",
                    listenerDex, callback, frameworkClass);
                if (!status) {
                    if (status.code == core::StatusCode::NotFound) continue;
                    return status;
                }
                // AnimatorListenerAdapter's inherited methods are framework no-ops.
                if (listenerDex == nullptr) continue;
                const DexRegister words[] = {listener, animatorHandle};
                DexResult callbackResult;
                status = executeDefinedMethodInternal(*listenerDex, callback, words, 0, callbackResult);
                if (!status) return status;
                if (callbackResult.kind != DexValueKind::Void)
                    return invalid("Animator listener callback returned non-void");
            }
            return core::Status::ok();
        };

        if (reference.name == "start") {
            animator->instanceFields[key("started")] = {DexValueKind::Int32, 1u};
            animator->instanceFields[key("running")] = {DexValueKind::Int32, 1u};
            animator->instanceFields[key("fraction")] =
                {DexValueKind::Int32, std::bit_cast<uint32_t>(0.0f)};
            auto status = notifyListeners("onAnimationStart");
            if (!status) return status;

            // Mosaic presents semantic state directly, so animations complete in
            // zero host time instead of interpreting every intermediate frame.
            animator = mutableObject(animatorHandle);
            if (animator == nullptr) return invalid("Animator state was lost during start callback");
            animator->instanceFields[key("fraction")] =
                {DexValueKind::Int32, std::bit_cast<uint32_t>(1.0f)};
            animator->instanceFields[key("running")] = {DexValueKind::Int32, 0u};
            animator->instanceFields[key("started")] = {DexValueKind::Int32, 0u};
            status = notifyListeners("onAnimationEnd");
            if (!status) return status;
        } else if (reference.name == "cancel") {
            animator->instanceFields[key("running")] = {DexValueKind::Int32, 0u};
            animator->instanceFields[key("started")] = {DexValueKind::Int32, 0u};
            auto status = notifyListeners("onAnimationCancel");
            if (!status) return status;
            status = notifyListeners("onAnimationEnd");
            if (!status) return status;
        } else {
            animator->instanceFields[key("fraction")] =
                {DexValueKind::Int32, std::bit_cast<uint32_t>(1.0f)};
            animator->instanceFields[key("running")] = {DexValueKind::Int32, 0u};
            animator->instanceFields[key("started")] = {DexValueKind::Int32, 0u};
            auto status = notifyListeners("onAnimationEnd");
            if (!status) return status;
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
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
