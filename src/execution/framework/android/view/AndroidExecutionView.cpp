/* MosaicAndroid execution: android.view.View core semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/resources/AndroidResourceTable.h>
#include "../../../core/AndroidExecutionInternal.h"
#include "../../../resources/AndroidExecutionResourceValue.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <chrono>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::performViewClick(AndroidObjectHandle viewHandle,
                                                       bool& outHandled) {
    outHandled = false;
    const auto* view = object(viewHandle);
    if (view == nullptr || !isViewKind(view->kind))
        return invalid("Android host click target is not a View");

    bool compoundButton = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/CompoundButton;", view->classDescriptor, compoundButton);
    if (!status) return status;
    if (compoundButton) {
        DexMethodReference toggle;
        toggle.classDescriptor = "Landroid/widget/CompoundButton;";
        toggle.name = "toggle";
        toggle.prototypeDescriptor = "()V";
        const DexRegister words[] = {viewHandle};
        DexInvokeRequest request{DexInvokeKind::Virtual, 0, 0, words};
        DexResult ignored;
        status = dispatchFramework(toggle, request, ignored);
        if (!status) return status;
    }

    view = object(viewHandle);
    if (view == nullptr) return invalid("Android host click target was lost");
    const AndroidObjectHandle listener = view->clickListenerHandle;
    if (listener == 0) {
        outHandled = compoundButton;
        return core::Status::ok();
    }

    const LoadedDex* listenerDex = nullptr;
    DexMethodDefinition onClick;
    std::string frameworkClass;
    status = resolveVirtualTarget(listener, "onClick", "(Landroid/view/View;)V",
                                  listenerDex, onClick, frameworkClass);
    if (!status) return status;
    if (listenerDex == nullptr)
        return unsupported("View click listener is not implemented by application DEX");

    const DexRegister incoming[] = {listener, viewHandle};
    DexResult callbackResult;
    status = executeDefinedMethodInternal(*listenerDex, onClick, incoming, 0, callbackResult);
    if (!status) return status;
    if (callbackResult.kind != DexValueKind::Void)
        return invalid("View.OnClickListener.onClick returned non-void");
    outHandled = true;
    return core::Status::ok();
}

void AndroidExecutionContext::setViewVisibility(AndroidObjectHandle viewHandle, uint32_t visibility) {
    auto* view = mutableObject(viewHandle);
    if (view == nullptr) return;
    view->instanceFields["android.view.View:visibility"] = {DexValueKind::Int32, visibility};
    view->instanceFields.erase("android.view.View:drawableState");
}

core::Status AndroidExecutionContext::focusView(AndroidObjectHandle viewHandle) {
    auto* view = mutableObject(viewHandle);
    if (view == nullptr) return invalid("View focus target is invalid");
    view->instanceFields["android.view.View:hasFocus"] = {DexValueKind::Int32, 1u};
    view->instanceFields["android.view.View:focused"] = {DexValueKind::Int32, 1u};
    view->instanceFields.erase("android.view.View:drawableState");
    // Focus propagates up the tree: every ancestor records which child holds it, and focus
    // change listeners fire for the view that actually gained or lost focus.
    const AndroidObjectHandle listener = view->focusChangeListenerHandle;
    AndroidObjectHandle child = viewHandle;
    AndroidObjectHandle current = viewHandle;
    for (unsigned depth = 0; depth < kMaximumHierarchyDepth; ++depth) {
        const auto* currentInfo = object(current);
        if (currentInfo == nullptr) break;
        const auto parentIt = currentInfo->instanceFields.find("android.view.View:parent");
        if (parentIt == currentInfo->instanceFields.end() || parentIt->second.bits == 0) break;
        const AndroidObjectHandle parentHandle =
            static_cast<AndroidObjectHandle>(parentIt->second.bits);
        auto* parent = mutableObject(parentHandle);
        if (parent == nullptr) break;
        parent->instanceFields["android.view.ViewGroup:focusedChild"] =
            {DexValueKind::ObjectReference, child};
        parent->instanceFields["android.view.View:hasFocus"] = {DexValueKind::Int32, 1u};
        parent->instanceFields.erase("android.view.View:drawableState");
        child = parentHandle;
        current = parentHandle;
    }
    if (listener != 0 && object(listener) != nullptr) {
        const LoadedDex* listenerDex = nullptr;
        DexMethodDefinition callback;
        std::string frameworkClass;
        auto status = resolveVirtualTarget(listener, "onFocusChange", "(Landroid/view/View;Z)V",
                                           listenerDex, callback, frameworkClass);
        if (!status) return status;
        DexResult ignored;
        if (listenerDex != nullptr) {
            const DexRegister incoming[] = {listener, viewHandle, 1u};
            status = executeDefinedMethodInternal(*listenerDex, callback, incoming, 0, ignored);
        } else {
            DexMethodReference proxy;
            proxy.classDescriptor = frameworkClass.empty() ? std::string("Ljava/lang/Object;")
                                                           : frameworkClass;
            proxy.name = "onFocusChange";
            proxy.prototypeDescriptor = "(Landroid/view/View;Z)V";
            const DexRegister incoming[] = {listener, viewHandle, 1u};
            const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, incoming};
            status = dispatchFramework(proxy, proxyRequest, ignored);
        }
        if (!status) return status;
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::performPointerEvent(AndroidPointerAction action,
                                                          float x, float y,
                                                          bool& outHandled) {
    outHandled = false;
    if (contentViewHandle_ == 0 || object(contentViewHandle_) == nullptr)
        return core::Status::ok();

    const auto nowMillis = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    if (action == AndroidPointerAction::Down) {
        activePointerView_ = 0;
        pointerDownTimeMillis_ = nowMillis;
    }
    pointerX_ = x;
    pointerY_ = y;

    auto viewInt = [](const AndroidObjectInfo& view, std::string_view key, int32_t fallback = 0) {
        const auto found = view.instanceFields.find(std::string(key));
        return found == view.instanceFields.end()
            ? fallback : static_cast<int32_t>(found->second.bits);
    };
    struct HitNode { AndroidObjectHandle handle = 0; float originX = 0.0f; float originY = 0.0f; };
    std::vector<HitNode> hitPath;
    auto descend = [&](auto&& self, AndroidObjectHandle handle, float localX, float localY,
                       float originX, float originY) -> bool {
        const auto* view = object(handle);
        if (view == nullptr || !isViewKind(view->kind) ||
            viewInt(*view, "android.view.View:visibility", 0) != 0)
            return false;
        hitPath.push_back({handle, originX, originY});
        const float scrollX = static_cast<float>(viewInt(*view, "android.view.View:scrollX", 0));
        const float scrollY = static_cast<float>(viewInt(*view, "android.view.View:scrollY", 0));
        for (auto it = view->children.rbegin(); it != view->children.rend(); ++it) {
            const auto* child = object(*it);
            if (child == nullptr || !isViewKind(child->kind) ||
                viewInt(*child, "android.view.View:visibility", 0) != 0)
                continue;
            int32_t left = viewInt(*child, "android.view.View:left", 0);
            int32_t top = viewInt(*child, "android.view.View:top", 0);
            int32_t right = viewInt(*child, "android.view.View:right", left);
            int32_t bottom = viewInt(*child, "android.view.View:bottom", top);
            if (right <= left)
                right = left + viewInt(*child, "android.view.View:measuredWidth", 0);
            if (bottom <= top)
                bottom = top + viewInt(*child, "android.view.View:measuredHeight", 0);
            const float visualLeft = static_cast<float>(left) - scrollX;
            const float visualTop = static_cast<float>(top) - scrollY;
            if (localX < visualLeft || localY < visualTop ||
                localX >= static_cast<float>(right) - scrollX ||
                localY >= static_cast<float>(bottom) - scrollY)
                continue;
            self(self, *it, localX - visualLeft, localY - visualTop,
                 originX + visualLeft, originY + visualTop);
            break;
        }
        return true;
    };

    if (action == AndroidPointerAction::Down) {
        descend(descend, contentViewHandle_, x, y, 0.0f, 0.0f);
        // Touch mode focuses what it touches: without this step a tap on an editor updates no
        // focus, so host text input would have no widget to reach.
        if (!hitPath.empty()) {
            // hitPath is ordered root-first, so the deepest node is the tap target.
            const AndroidObjectHandle tapped = hitPath.back().handle;
            const auto* tappedInfo = object(tapped);
            bool focusable = false;
            if (tappedInfo != nullptr) {
                bool textWidget = false;
                auto status = isDescriptorAssignableFrom(
                    "Landroid/widget/TextView;", tappedInfo->classDescriptor, textWidget);
                if (!status) return status;
                focusable = textWidget ||
                            viewInt(*tappedInfo, "android.view.View:focusable", 0) != 0 ||
                            viewInt(*tappedInfo, "android.view.View:focusableInTouchMode", 0) != 0 ||
                            tappedInfo->clickListenerHandle != 0;
            }
            if (std::getenv("MOSAIC_TEXT_INPUT_TRACE") != nullptr) {
                std::fprintf(stderr, "mosaic touch focus: tapped=%u class=%s focusable=%d depth=%zu\n",
                             tapped,
                             tappedInfo == nullptr ? "(none)" : tappedInfo->classDescriptor.c_str(),
                             focusable ? 1 : 0, hitPath.size());
            }
            if (focusable) {
                auto status = focusView(tapped);
                if (!status) return status;
            } else if (!hitPath.empty()) {
                // A tap that lands on a non-focusable container still moves touch-mode focus
                // to the nearest focusable ancestor or descendant, like the platform does.
                for (auto it = hitPath.rbegin(); it != hitPath.rend(); ++it) {
                    const auto* candidate = object(it->handle);
                    if (candidate == nullptr) continue;
                    bool textWidget = false;
                    auto status = isDescriptorAssignableFrom(
                        "Landroid/widget/TextView;", candidate->classDescriptor, textWidget);
                    if (!status) return status;
                    if (!textWidget) continue;
                    if (std::getenv("MOSAIC_TEXT_INPUT_TRACE") != nullptr)
                        std::fprintf(stderr, "mosaic touch focus: ancestor=%u class=%s\n",
                                     it->handle, candidate->classDescriptor.c_str());
                    status = focusView(it->handle);
                    if (!status) return status;
                    break;
                }
            }
        }
    } else if (activePointerView_ != 0) {
        float originX = 0.0f;
        float originY = 0.0f;
        std::vector<AndroidObjectHandle> ancestors;
        AndroidObjectHandle current = activePointerView_;
        while (current != 0) {
            ancestors.push_back(current);
            const auto* node = object(current);
            if (node == nullptr) break;
            const auto parent = node->instanceFields.find("android.view.View:parent");
            current = parent != node->instanceFields.end() &&
                      parent->second.kind == DexValueKind::ObjectReference
                ? static_cast<AndroidObjectHandle>(parent->second.bits) : 0;
        }
        for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it) {
            if (*it == contentViewHandle_) continue;
            const auto* node = object(*it);
            if (node == nullptr) continue;
            originX += static_cast<float>(viewInt(*node, "android.view.View:left", 0));
            originY += static_cast<float>(viewInt(*node, "android.view.View:top", 0));
        }
        hitPath.push_back({activePointerView_, originX, originY});
    } else {
        return core::Status::ok();
    }

    auto dispatchTo = [&](const HitNode& target, bool& handled) -> core::Status {
        AndroidObjectHandle event = 0;
        auto status = allocateObject("Landroid/view/MotionEvent;", event);
        if (!status) return status;
        auto* motion = mutableObject(event);
        if (motion == nullptr) return invalid("MotionEvent allocation lost state");
        const float localX = x - target.originX;
        const float localY = y - target.originY;
        motion->instanceFields["android.view.MotionEvent:action"] =
            {DexValueKind::Int32, static_cast<uint32_t>(action)};
        motion->instanceFields["android.view.MotionEvent:x"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(localX)};
        motion->instanceFields["android.view.MotionEvent:y"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(localY)};
        motion->instanceFields["android.view.MotionEvent:rawX"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(x)};
        motion->instanceFields["android.view.MotionEvent:rawY"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(y)};
        motion->instanceFields["android.view.MotionEvent:downTime"] =
            {DexValueKind::Wide64, pointerDownTimeMillis_};
        motion->instanceFields["android.view.MotionEvent:eventTime"] =
            {DexValueKind::Wide64, nowMillis};

        const DexRegister words[] = {target.handle, event};
        DexMethodReference reference;
        reference.classDescriptor = "Landroid/view/View;";
        reference.name = "dispatchTouchEvent";
        reference.prototypeDescriptor = "(Landroid/view/MotionEvent;)Z";
        DexInvokeRequest request{DexInvokeKind::Virtual, 0, 0, words};
        DexResult touchResult;
        status = dispatchFramework(reference, request, touchResult);
        if (!status) return status;
        if (touchResult.kind != DexValueKind::Int32)
            return invalid("View.dispatchTouchEvent returned non-boolean");
        handled = touchResult.bits != 0;
        return core::Status::ok();
    };

    if (action == AndroidPointerAction::Down) {
        for (auto it = hitPath.rbegin(); it != hitPath.rend(); ++it) {
            bool handled = false;
            auto status = dispatchTo(*it, handled);
            if (!status) return status;
            if (!handled) continue;
            activePointerView_ = it->handle;
            outHandled = true;
            return core::Status::ok();
        }
        return core::Status::ok();
    }

    bool handled = false;
    auto status = dispatchTo(hitPath.front(), handled);
    if (!status) return status;
    outHandled = handled;
    if (action == AndroidPointerAction::Up || action == AndroidPointerAction::Cancel)
        activePointerView_ = 0;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidViewCoreSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;

    // android.view.ViewParent nested-scrolling protocol. ViewPager2, RecyclerView and ScrollView
    // negotiate scrolling through these callbacks before any movement is applied; a parent that
    // cannot scroll along the requested axes answers false and leaves the gesture to its child.
    if (reference.name == "onStartNestedScroll" &&
        (reference.prototypeDescriptor ==
             "(Landroid/view/View;Landroid/view/View;I)Z" ||
         reference.prototypeDescriptor ==
             "(Landroid/view/View;Landroid/view/View;II)Z") &&
        !request.argumentWords.empty()) {
        const auto* parent = object(request.argumentWords[0]);
        if (parent == nullptr) return invalid("ViewParent.onStartNestedScroll receiver is invalid");
        bool container = false;
        for (const std::string_view type : {"Landroid/widget/ScrollView;",
                                            "Landroid/widget/HorizontalScrollView;",
                                            "Landroidx/recyclerview/widget/RecyclerView;",
                                            "Landroid/widget/ListView;",
                                            "Landroidx/viewpager2/widget/ViewPager2;"}) {
            auto status = isDescriptorAssignableFrom(type, parent->classDescriptor, container);
            if (!status) return status;
            if (container) break;
        }
        const uint32_t axesIndex = reference.prototypeDescriptor.ends_with("II)Z") ? 3u : 2u;
        const uint32_t axes = request.argumentWords.size() > axesIndex
                                  ? request.argumentWords[axesIndex]
                                  : 0u;
        const bool scrollable = container && !parent->children.empty() &&
                                ((axes & 1u) != 0 || (axes & 2u) != 0);
        result = {DexValueKind::Int32, scrollable ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if ((reference.name == "onNestedScrollAccepted" || reference.name == "onStopNestedScroll") &&
        !request.argumentWords.empty()) {
        if (reference.name == "onStopNestedScroll") {
            // The gesture ended: nothing is left tracking it in the semantic model.
            result.kind = DexValueKind::Void;
            handled = true;
            return core::Status::ok();
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if ((reference.name == "onNestedPreScroll" || reference.name == "onNestedScroll") &&
        !request.argumentWords.empty()) {
        // A parent that does not scroll along the axes reports that it consumed nothing; the
        // consumed array stays as the child left it (zeroes), which is the platform default
        // for a non-scrolling parent.
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if ((reference.name == "onNestedPreFling" || reference.name == "onNestedFling") &&
        !request.argumentWords.empty()) {
        result = {DexValueKind::Int32, 0u};
        handled = true;
        return core::Status::ok();
    }

    // android.view.VelocityTracker: fling detection reads the velocity this tracker computes
    // from the movement stream the guest fed it. Samples are kept as (time, x, y) triples and
    // the velocity is the displacement over the sample window, which is what scroll code uses
    // to decide whether a gesture becomes a fling.
    if (reference.classDescriptor == "Landroid/view/VelocityTracker;") {
        handled = true;
        if (request.kind == DexInvokeKind::Static && reference.name == "obtain" &&
            (reference.prototypeDescriptor == "()Landroid/view/VelocityTracker;" ||
             reference.prototypeDescriptor == "(Ljava/lang/String;)Landroid/view/VelocityTracker;")) {
            AndroidObjectHandle tracker = 0;
            auto status = allocateObject("Landroid/view/VelocityTracker;", tracker);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, tracker};
            return core::Status::ok();
        }
        if (!request.argumentWords.empty()) {
            auto* tracker = mutableObject(request.argumentWords[0]);
            if (tracker == nullptr) return invalid("VelocityTracker receiver is invalid");
            if (reference.name == "addMovement" &&
                reference.prototypeDescriptor == "(Landroid/view/MotionEvent;)V" &&
                request.argumentWords.size() == 2) {
                const auto* event = object(request.argumentWords[1]);
                if (event == nullptr) return invalid("VelocityTracker.addMovement event is invalid");
                auto readEvent = [&](std::string_view name) -> float {
                    const auto found = event->instanceFields.find(
                        std::string("android.view.MotionEvent:") + std::string(name));
                    return found == event->instanceFields.end()
                               ? 0.0f
                               : std::bit_cast<float>(static_cast<uint32_t>(found->second.bits));
                };
                auto readTime = [&]() -> uint64_t {
                    const auto found = event->instanceFields.find("android.view.MotionEvent:eventTime");
                    return found == event->instanceFields.end() ? 0u : found->second.bits;
                };
                tracker->instanceFields["android.view.VelocityTracker:sampleTime"] =
                    {DexValueKind::Wide64, readTime()};
                tracker->instanceFields["android.view.VelocityTracker:sampleX"] =
                    {DexValueKind::Int32, std::bit_cast<uint32_t>(readEvent("x"))};
                tracker->instanceFields["android.view.VelocityTracker:sampleY"] =
                    {DexValueKind::Int32, std::bit_cast<uint32_t>(readEvent("y"))};
                if (const auto time = tracker->instanceFields.find("android.view.VelocityTracker:firstTime");
                    time == tracker->instanceFields.end()) {
                    tracker->instanceFields["android.view.VelocityTracker:firstTime"] =
                        {DexValueKind::Wide64, readTime()};
                    tracker->instanceFields["android.view.VelocityTracker:firstX"] =
                        {DexValueKind::Int32, std::bit_cast<uint32_t>(readEvent("x"))};
                    tracker->instanceFields["android.view.VelocityTracker:firstY"] =
                        {DexValueKind::Int32, std::bit_cast<uint32_t>(readEvent("y"))};
                }
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
            auto computeVelocity = [&](std::string_view axis, uint32_t units) -> uint32_t {
                const auto firstTime = tracker->instanceFields.find("android.view.VelocityTracker:firstTime");
                const auto lastTime = tracker->instanceFields.find("android.view.VelocityTracker:sampleTime");
                const auto first = tracker->instanceFields.find(
                    std::string("android.view.VelocityTracker:first") + std::string(axis));
                const auto last = tracker->instanceFields.find(
                    std::string("android.view.VelocityTracker:sample") + std::string(axis));
                if (firstTime == tracker->instanceFields.end() || lastTime == tracker->instanceFields.end() ||
                    first == tracker->instanceFields.end() || last == tracker->instanceFields.end())
                    return 0u;
                const int64_t elapsed = static_cast<int64_t>(lastTime->second.bits) -
                                        static_cast<int64_t>(firstTime->second.bits);
                if (elapsed <= 0) return 0u;
                const float firstValue = std::bit_cast<float>(static_cast<uint32_t>(first->second.bits));
                const float lastValue = std::bit_cast<float>(static_cast<uint32_t>(last->second.bits));
                constexpr float kUnitsPerSecond = 1000.0f;
                float velocity = (lastValue - firstValue) * kUnitsPerSecond / static_cast<float>(elapsed);
                if (units == 1u) velocity /= kUnitsPerSecond;  // UNITS_PER_SECOND scaling
                return std::bit_cast<uint32_t>(velocity);
            };
            if (reference.name == "addMovement") {
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
            if (reference.name == "computeCurrentVelocity" &&
                (reference.prototypeDescriptor == "(I)V" || reference.prototypeDescriptor == "(IF)V")) {
                const uint32_t units = request.argumentWords.size() >= 2 ? request.argumentWords[1] : 0u;
                tracker->instanceFields["android.view.VelocityTracker:xVelocity"] =
                    {DexValueKind::Int32, computeVelocity("X", units)};
                tracker->instanceFields["android.view.VelocityTracker:yVelocity"] =
                    {DexValueKind::Int32, computeVelocity("Y", units)};
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
            if ((reference.name == "getXVelocity" || reference.name == "getYVelocity") &&
                (reference.prototypeDescriptor == "()F" || reference.prototypeDescriptor == "(I)F")) {
                const char* field = reference.name == "getXVelocity"
                                        ? "android.view.VelocityTracker:xVelocity"
                                        : "android.view.VelocityTracker:yVelocity";
                const auto found = tracker->instanceFields.find(field);
                result = {DexValueKind::Int32, found == tracker->instanceFields.end() ? 0u : found->second.bits};
                return core::Status::ok();
            }
            if ((reference.name == "clear" || reference.name == "recycle") &&
                reference.prototypeDescriptor == "()V") {
                const auto xVelocity = tracker->instanceFields.find("android.view.VelocityTracker:xVelocity");
                (void)xVelocity;
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
        }
        handled = false;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/view/MotionEvent;") {
        auto readEventField = [&](const AndroidObjectInfo& event, std::string_view name,
                                  DexResult fallback) -> DexResult {
            const auto found = event.instanceFields.find(
                std::string("android.view.MotionEvent:") + std::string(name));
            return found == event.instanceFields.end() ? fallback : found->second;
        };
        if (request.kind == DexInvokeKind::Static && reference.name == "obtain" &&
            reference.prototypeDescriptor == "(Landroid/view/MotionEvent;)Landroid/view/MotionEvent;" &&
            request.argumentWords.size() == 1) {
            const auto* source = object(request.argumentWords[0]);
            if (source == nullptr || source->classDescriptor != "Landroid/view/MotionEvent;")
                return invalid("MotionEvent.obtain requires a MotionEvent");
            AndroidObjectHandle clone = 0;
            auto status = allocateObject("Landroid/view/MotionEvent;", clone);
            if (!status) return status;
            auto* target = mutableObject(clone);
            if (target == nullptr) return invalid("MotionEvent clone allocation lost state");
            target->instanceFields = source->instanceFields;
            result = {DexValueKind::ObjectReference, clone};
            handled = true;
            return core::Status::ok();
        }
        if (request.argumentWords.empty()) return core::Status::ok();
        auto* event = mutableObject(request.argumentWords[0]);
        if (event == nullptr || event->classDescriptor != "Landroid/view/MotionEvent;")
            return core::Status::ok();

        if ((reference.name == "getAction" || reference.name == "getActionMasked") &&
            reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
            auto value = readEventField(*event, "action", {DexValueKind::Int32, 0});
            if (reference.name == "getActionMasked") value.bits &= 0xffu;
            result = value; handled = true; return core::Status::ok();
        }
        if (reference.name == "getActionIndex" && reference.prototypeDescriptor == "()I" &&
            request.argumentWords.size() == 1) {
            result = {DexValueKind::Int32, 0}; handled = true; return core::Status::ok();
        }
        if ((reference.name == "getX" || reference.name == "getY" ||
             reference.name == "getRawX" || reference.name == "getRawY") &&
            (reference.prototypeDescriptor == "()F" || reference.prototypeDescriptor == "(I)F") &&
            (request.argumentWords.size() == 1 || request.argumentWords.size() == 2)) {
            if (request.argumentWords.size() == 2 && request.argumentWords[1] != 0)
                return invalid("MotionEvent single-pointer index must be zero");
            std::string_view key = reference.name == "getX" ? "x" :
                                   reference.name == "getY" ? "y" :
                                   reference.name == "getRawX" ? "rawX" : "rawY";
            result = readEventField(*event, key,
                                    {DexValueKind::Int32, std::bit_cast<uint32_t>(0.0f)});
            handled = true; return core::Status::ok();
        }
        if ((reference.name == "getPressure" || reference.name == "getSize") &&
            (reference.prototypeDescriptor == "()F" || reference.prototypeDescriptor == "(I)F")) {
            if (request.argumentWords.size() == 2 && request.argumentWords[1] != 0)
                return invalid("MotionEvent single-pointer index must be zero");
            result = {DexValueKind::Int32, std::bit_cast<uint32_t>(1.0f)};
            handled = true; return core::Status::ok();
        }
        if (reference.name == "getPointerCount" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, 1}; handled = true; return core::Status::ok();
        }
        if (reference.name == "getPointerId" && reference.prototypeDescriptor == "(I)I" &&
            request.argumentWords.size() == 2) {
            if (request.argumentWords[1] != 0)
                return invalid("MotionEvent single-pointer index must be zero");
            result = {DexValueKind::Int32, 0}; handled = true; return core::Status::ok();
        }
        if (reference.name == "findPointerIndex" && reference.prototypeDescriptor == "(I)I" &&
            request.argumentWords.size() == 2) {
            result = {DexValueKind::Int32,
                      request.argumentWords[1] == 0 ? 0u : static_cast<uint32_t>(-1)};
            handled = true; return core::Status::ok();
        }
        if ((reference.name == "getEventTime" || reference.name == "getDownTime") &&
            reference.prototypeDescriptor == "()J" && request.argumentWords.size() == 1) {
            result = readEventField(*event,
                reference.name == "getEventTime" ? "eventTime" : "downTime",
                {DexValueKind::Wide64, 0});
            handled = true; return core::Status::ok();
        }
        if ((reference.name == "getMetaState" || reference.name == "getButtonState" ||
             reference.name == "getEdgeFlags" || reference.name == "getFlags" ||
             reference.name == "getDeviceId" || reference.name == "getHistorySize") &&
            reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, 0}; handled = true; return core::Status::ok();
        }
        if (reference.name == "getSource" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, 0x00001002u}; handled = true; return core::Status::ok();
        }
        if (reference.name == "getToolType" && reference.prototypeDescriptor == "(I)I" &&
            request.argumentWords.size() == 2) {
            if (request.argumentWords[1] != 0)
                return invalid("MotionEvent single-pointer index must be zero");
            result = {DexValueKind::Int32, 1}; handled = true; return core::Status::ok();
        }
        if (reference.name == "isTouchEvent" && reference.prototypeDescriptor == "()Z") {
            result = {DexValueKind::Int32, 1}; handled = true; return core::Status::ok();
        }
        if (reference.name == "setAction" && reference.prototypeDescriptor == "(I)V" &&
            request.argumentWords.size() == 2) {
            event->instanceFields["android.view.MotionEvent:action"] =
                {DexValueKind::Int32, request.argumentWords[1]};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if ((reference.name == "offsetLocation" || reference.name == "setLocation") &&
            reference.prototypeDescriptor == "(FF)V" && request.argumentWords.size() == 3) {
            const float first = std::bit_cast<float>(request.argumentWords[1]);
            const float second = std::bit_cast<float>(request.argumentWords[2]);
            const float oldX = std::bit_cast<float>(static_cast<uint32_t>(
                readEventField(*event, "x", {DexValueKind::Int32, 0}).bits));
            const float oldY = std::bit_cast<float>(static_cast<uint32_t>(
                readEventField(*event, "y", {DexValueKind::Int32, 0}).bits));
            event->instanceFields["android.view.MotionEvent:x"] = {DexValueKind::Int32,
                std::bit_cast<uint32_t>(reference.name == "setLocation" ? first : oldX + first)};
            event->instanceFields["android.view.MotionEvent:y"] = {DexValueKind::Int32,
                std::bit_cast<uint32_t>(reference.name == "setLocation" ? second : oldY + second)};
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
        if (reference.name == "recycle" && reference.prototypeDescriptor == "()V") {
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Landroid/view/View;") {
        constexpr uint32_t kModeMask = 0xc0000000u;
        constexpr uint32_t kSizeMask = 0x3fffffffu;
        constexpr uint32_t kMeasuredSizeMask = 0x00ffffffu;
        constexpr uint32_t kMeasuredStateMask = 0xff000000u;
        constexpr uint32_t kExactly = 0x40000000u;
        constexpr uint32_t kAtMost = 0x80000000u;
        constexpr uint32_t kMeasuredStateTooSmall = 0x01000000u;

        if (reference.name == "combineMeasuredStates" &&
            reference.prototypeDescriptor == "(II)I" && request.argumentWords.size() == 2) {
            result = {DexValueKind::Int32, request.argumentWords[0] | request.argumentWords[1]};
            handled = true;
            return core::Status::ok();
        }
        if ((reference.name == "resolveSize" && reference.prototypeDescriptor == "(II)I" &&
             request.argumentWords.size() == 2) ||
            (reference.name == "resolveSizeAndState" && reference.prototypeDescriptor == "(III)I" &&
             request.argumentWords.size() == 3)) {
            const uint32_t desired = request.argumentWords[0];
            const uint32_t spec = request.argumentWords[1];
            const uint32_t mode = spec & kModeMask;
            const uint32_t specSize = spec & kSizeMask;
            uint32_t measured = desired;
            if (mode == kAtMost) {
                if (specSize < desired) measured = specSize | kMeasuredStateTooSmall;
            } else if (mode == kExactly) {
                measured = specSize;
            }
            if (reference.name == "resolveSizeAndState")
                measured |= request.argumentWords[2] & kMeasuredStateMask;
            else
                measured &= kMeasuredSizeMask;
            result = {DexValueKind::Int32, measured};
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "getDefaultSize" && reference.prototypeDescriptor == "(II)I" &&
            request.argumentWords.size() == 2) {
            const uint32_t desired = request.argumentWords[0];
            const uint32_t spec = request.argumentWords[1];
            const uint32_t mode = spec & kModeMask;
            result = {DexValueKind::Int32, mode == 0u ? desired : (spec & kSizeMask)};
            handled = true;
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Landroid/view/ViewGroup;" &&
        reference.name == "getChildMeasureSpec" &&
        reference.prototypeDescriptor == "(III)I" && request.argumentWords.size() == 3) {
        constexpr uint32_t kModeMask = 0xc0000000u;
        constexpr uint32_t kSizeMask = 0x3fffffffu;
        constexpr uint32_t kExactly = 0x40000000u;
        constexpr uint32_t kAtMost = 0x80000000u;
        constexpr int32_t kMatchParent = -1;
        constexpr int32_t kWrapContent = -2;

        const uint32_t parentSpec = request.argumentWords[0];
        const uint32_t parentMode = parentSpec & kModeMask;
        const uint32_t parentSize = parentSpec & kSizeMask;
        const uint32_t padding = request.argumentWords[1];
        const int32_t childDimension = static_cast<int32_t>(request.argumentWords[2]);
        const uint32_t size = parentSize > padding ? parentSize - padding : 0u;

        uint32_t resultMode = 0u;
        uint32_t resultSize = 0u;
        if (parentMode == kExactly) {
            if (childDimension >= 0) {
                resultMode = kExactly;
                resultSize = static_cast<uint32_t>(childDimension);
            } else if (childDimension == kMatchParent) {
                resultMode = kExactly;
                resultSize = size;
            } else if (childDimension == kWrapContent) {
                resultMode = kAtMost;
                resultSize = size;
            }
        } else if (parentMode == kAtMost) {
            if (childDimension >= 0) {
                resultMode = kExactly;
                resultSize = static_cast<uint32_t>(childDimension);
            } else if (childDimension == kMatchParent || childDimension == kWrapContent) {
                resultMode = kAtMost;
                resultSize = size;
            }
        } else {
            if (childDimension >= 0) {
                resultMode = kExactly;
                resultSize = static_cast<uint32_t>(childDimension);
            }
        }
        result = {DexValueKind::Int32,
                  (resultSize & kSizeMask) | (resultMode & kModeMask)};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/view/View$MeasureSpec;") {
        constexpr uint32_t kModeMask = 0xc0000000u;
        constexpr uint32_t kSizeMask = 0x3fffffffu;
        if (reference.name == "getMode" && reference.prototypeDescriptor == "(I)I" &&
            request.argumentWords.size() == 1) {
            result = {DexValueKind::Int32, request.argumentWords[0] & kModeMask};
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "getSize" && reference.prototypeDescriptor == "(I)I" &&
            request.argumentWords.size() == 1) {
            result = {DexValueKind::Int32, request.argumentWords[0] & kSizeMask};
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "makeMeasureSpec" && reference.prototypeDescriptor == "(II)I" &&
            request.argumentWords.size() == 2) {
            result = {DexValueKind::Int32,
                      (request.argumentWords[0] & kSizeMask) |
                          (request.argumentWords[1] & kModeMask)};
            handled = true;
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Landroid/view/View;" &&
        reference.name == "mergeDrawableStates" &&
        reference.prototypeDescriptor == "([I[I)[I" && request.argumentWords.size() == 2) {
        const AndroidObjectHandle baseHandle = request.argumentWords[0];
        const AndroidObjectHandle additionalHandle = request.argumentWords[1];
        auto* base = mutableObject(baseHandle);
        const auto* additional = object(additionalHandle);
        if (base == nullptr || base->arrayDescriptor != "[I" ||
            additional == nullptr || additional->arrayDescriptor != "[I")
            return invalid("View.mergeDrawableStates requires int[] arguments");

        size_t used = base->arrayElements.size();
        while (used > 0) {
            const auto& value = base->arrayElements[used - 1];
            if (value.kind != DexValueKind::Int32)
                return invalid("View.mergeDrawableStates base contains a non-int value");
            if (static_cast<uint32_t>(value.bits) != 0u) break;
            --used;
        }
        if (additional->arrayElements.size() > base->arrayElements.size() - used)
            return invalid("View.mergeDrawableStates base has insufficient trailing space");

        std::vector<DexResult> values = additional->arrayElements;
        for (const auto& value : values) {
            if (value.kind != DexValueKind::Int32)
                return invalid("View.mergeDrawableStates additional state contains a non-int value");
        }
        base = mutableObject(baseHandle);
        for (size_t index = 0; index < values.size(); ++index)
            base->arrayElements[used + index] = values[index];
        result = {DexValueKind::ObjectReference, baseHandle};
        handled = true;
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Landroid/view/View;" &&
        reference.name == "generateViewId" && reference.prototypeDescriptor == "()I" &&
        request.argumentWords.empty()) {
        if (nextGeneratedViewId_ == 0 || nextGeneratedViewId_ > 0x00ffffffu)
            nextGeneratedViewId_ = 1;
        result = {DexValueKind::Int32, nextGeneratedViewId_++};
        handled = true;
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Landroid/view/PointerIcon;" &&
        reference.name == "getSystemIcon" &&
        reference.prototypeDescriptor == "(Landroid/content/Context;I)Landroid/view/PointerIcon;" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[0] == 0 || object(request.argumentWords[0]) == nullptr)
            return invalid("PointerIcon.getSystemIcon requires a Context");
        AndroidObjectHandle icon = 0;
        auto status = allocateObject("Landroid/view/PointerIcon;", icon);
        if (!status) return status;
        auto* state = mutableObject(icon);
        if (state == nullptr) return invalid("PointerIcon allocation lost state");
        state->relatedHandle = request.argumentWords[0];
        state->intValue = static_cast<int32_t>(request.argumentWords[1]);
        result = {DexValueKind::ObjectReference, icon};
        handled = true;
        return core::Status::ok();
    }
    // View semantics apply to every descriptor that derives from android.view.View, including
    // application and library widgets such as androidx.viewpager2.widget.ViewPager2$RecyclerViewImpl
    // whose call sites name the concrete class rather than View itself.
    bool viewApi = reference.classDescriptor == "Landroid/view/View;";
    if (!viewApi && !reference.classDescriptor.empty() &&
        reference.classDescriptor.front() == 'L') {
        bool assignable = false;
        auto status = isDescriptorAssignableFrom("Landroid/view/View;", reference.classDescriptor, assignable);
        if (!status) return status;
        viewApi = assignable;
    }
    bool viewGroupApi = reference.classDescriptor == "Landroid/view/ViewGroup;";
    if (!viewGroupApi && viewApi) {
        bool assignable = false;
        auto status = isDescriptorAssignableFrom("Landroid/view/ViewGroup;", reference.classDescriptor, assignable);
        if (!status) return status;
        viewGroupApi = assignable;
    }
    bool textViewApi = reference.classDescriptor == "Landroid/widget/TextView;";
    if (!textViewApi && viewApi) {
        bool assignable = false;
        auto status = isDescriptorAssignableFrom("Landroid/widget/TextView;", reference.classDescriptor, assignable);
        if (!status) return status;
        textViewApi = assignable;
    }
    bool compoundButtonApi = reference.classDescriptor == "Landroid/widget/CompoundButton;";
    if (!compoundButtonApi && viewApi) {
        bool assignable = false;
        auto status = isDescriptorAssignableFrom(
            "Landroid/widget/CompoundButton;", reference.classDescriptor, assignable);
        if (!status) return status;
        compoundButtonApi = assignable;
    }
    const bool frameLayoutApi = reference.classDescriptor == "Landroid/widget/FrameLayout;";
    const bool linearLayoutApi = reference.classDescriptor == "Landroid/widget/LinearLayout;";
    if ((!viewApi && !viewGroupApi && !frameLayoutApi && !linearLayoutApi) || request.argumentWords.empty())
        return core::Status::ok();
    auto* view = mutableObject(request.argumentWords[0]);
    if (view == nullptr || !isViewKind(view->kind)) return core::Status::ok();

    auto viewBool = [&](AndroidObjectHandle handle, std::string_view key, bool fallback) {
        const auto* state = object(handle);
        if (state == nullptr) return fallback;
        const auto found = state->instanceFields.find(
            std::string("android.view.View:") + std::string(key));
        return found == state->instanceFields.end() ? fallback : found->second.bits != 0;
    };
    auto baseOnTouchEvent = [&](AndroidObjectHandle viewHandle, AndroidObjectHandle eventHandle,
                                DexResult& touchResult) -> core::Status {
        auto* target = mutableObject(viewHandle);
        const auto* event = object(eventHandle);
        if (target == nullptr || !isViewKind(target->kind) || event == nullptr ||
            event->classDescriptor != "Landroid/view/MotionEvent;")
            return invalid("View.onTouchEvent requires View and MotionEvent");
        const auto actionField = event->instanceFields.find("android.view.MotionEvent:action");
        const uint32_t action = actionField == event->instanceFields.end()
            ? 0u : static_cast<uint32_t>(actionField->second.bits) & 0xffu;
        const bool clickable = target->clickListenerHandle != 0 ||
            viewBool(viewHandle, "clickable", false) ||
            viewBool(viewHandle, "longClickable", false);
        bool consumed = clickable;
        if (action == static_cast<uint32_t>(AndroidPointerAction::Down)) {
            if (clickable)
                target->instanceFields["android.view.View:pressed"] = {DexValueKind::Int32, 1};
        } else if (action == static_cast<uint32_t>(AndroidPointerAction::Up)) {
            const bool wasPressed = viewBool(viewHandle, "pressed", false);
            target = mutableObject(viewHandle);
            if (target != nullptr)
                target->instanceFields["android.view.View:pressed"] = {DexValueKind::Int32, 0};
            if (clickable && wasPressed) {
                bool clicked = false;
                auto status = performViewClick(viewHandle, clicked);
                if (!status) return status;
                consumed = clicked || clickable;
            }
        } else if (action == static_cast<uint32_t>(AndroidPointerAction::Cancel)) {
            target->instanceFields["android.view.View:pressed"] = {DexValueKind::Int32, 0};
        }
        touchResult = {DexValueKind::Int32, consumed ? 1u : 0u};
        return core::Status::ok();
    };

    auto setCompoundButtonChecked = [&](AndroidObjectHandle handle,
                                        bool checked) -> core::Status {
        auto* button = mutableObject(handle);
        if (button == nullptr) return invalid("CompoundButton receiver is invalid");
        constexpr std::string_view kChecked = "android.widget.CompoundButton:checked";
        const auto found = button->instanceFields.find(std::string(kChecked));
        const bool previous = found != button->instanceFields.end() && found->second.bits != 0;
        if (previous == checked) return core::Status::ok();
        button->instanceFields[std::string(kChecked)] =
            {DexValueKind::Int32, checked ? 1u : 0u};

        for (const std::string_view listenerKey : {
                 "android.widget.CompoundButton:onCheckedChangeListener",
                 "android.widget.CompoundButton:onCheckedChangeWidgetListener"}) {
            button = mutableObject(handle);
            if (button == nullptr) return invalid("CompoundButton state was lost");
            const auto listenerField = button->instanceFields.find(std::string(listenerKey));
            if (listenerField == button->instanceFields.end() || listenerField->second.bits == 0)
                continue;
            const AndroidObjectHandle listener =
                static_cast<AndroidObjectHandle>(listenerField->second.bits);
            const LoadedDex* listenerDex = nullptr;
            DexMethodDefinition callback;
            std::string frameworkClass;
            auto status = resolveVirtualTarget(
                listener, "onCheckedChanged", "(Landroid/widget/CompoundButton;Z)V",
                listenerDex, callback, frameworkClass);
            if (!status) return status;
            if (listenerDex == nullptr)
                return unsupported("CompoundButton checked listener is not implemented by application DEX");
            const DexRegister words[] = {listener, handle, checked ? 1u : 0u};
            DexResult callbackResult;
            status = executeDefinedMethodInternal(*listenerDex, callback, words, 0, callbackResult);
            if (!status) return status;
            if (callbackResult.kind != DexValueKind::Void)
                return invalid("CompoundButton.OnCheckedChangeListener returned non-void");
        }
        return core::Status::ok();
    };

    if (compoundButtonApi && reference.name == "setChecked" &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        auto status = setCompoundButtonChecked(request.argumentWords[0],
                                               request.argumentWords[1] != 0);
        if (!status) return status;
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (compoundButtonApi && reference.name == "isChecked" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.CompoundButton:checked");
        result = {DexValueKind::Int32,
                  found != view->instanceFields.end() && found->second.bits != 0 ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (compoundButtonApi && reference.name == "toggle" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.CompoundButton:checked");
        const bool checked = found != view->instanceFields.end() && found->second.bits != 0;
        auto status = setCompoundButtonChecked(request.argumentWords[0], !checked);
        if (!status) return status;
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (compoundButtonApi &&
        (reference.name == "setOnCheckedChangeListener" ||
         reference.name == "setOnCheckedChangeWidgetListener") &&
        reference.prototypeDescriptor ==
            "(Landroid/widget/CompoundButton$OnCheckedChangeListener;)V" &&
        request.argumentWords.size() == 2) {
        const char* key = reference.name == "setOnCheckedChangeListener"
            ? "android.widget.CompoundButton:onCheckedChangeListener"
            : "android.widget.CompoundButton:onCheckedChangeWidgetListener";
        view->instanceFields[key] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "onTouchEvent" &&
        reference.prototypeDescriptor == "(Landroid/view/MotionEvent;)Z" &&
        request.argumentWords.size() == 2) {
        auto status = baseOnTouchEvent(request.argumentWords[0], request.argumentWords[1], result);
        if (!status) return status;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "dispatchTouchEvent" &&
        reference.prototypeDescriptor == "(Landroid/view/MotionEvent;)Z" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle viewHandle = request.argumentWords[0];
        const AndroidObjectHandle eventHandle = request.argumentWords[1];
        const auto* event = object(eventHandle);
        if (event == nullptr || event->classDescriptor != "Landroid/view/MotionEvent;")
            return invalid("View.dispatchTouchEvent requires MotionEvent");

        const AndroidObjectHandle listener = view->touchListenerHandle;
        if (listener != 0) {
            const LoadedDex* listenerDex = nullptr;
            DexMethodDefinition onTouch;
            std::string listenerFrameworkClass;
            auto status = resolveVirtualTarget(listener, "onTouch",
                "(Landroid/view/View;Landroid/view/MotionEvent;)Z",
                listenerDex, onTouch, listenerFrameworkClass);
            if (!status) return status;
            if (listenerDex == nullptr)
                return unsupported("View touch listener is not implemented by application DEX");
            const DexRegister words[] = {listener, viewHandle, eventHandle};
            DexResult listenerResult;
            status = executeDefinedMethodInternal(*listenerDex, onTouch, words, 0, listenerResult);
            if (!status) return status;
            if (listenerResult.kind != DexValueKind::Int32)
                return invalid("View.OnTouchListener.onTouch returned non-boolean");
            if (listenerResult.bits != 0) {
                result = {DexValueKind::Int32, 1};
                handled = true;
                return core::Status::ok();
            }
        }

        const LoadedDex* touchDex = nullptr;
        DexMethodDefinition onTouchEvent;
        std::string frameworkClass;
        auto status = resolveVirtualTarget(viewHandle, "onTouchEvent",
            "(Landroid/view/MotionEvent;)Z", touchDex, onTouchEvent, frameworkClass);
        if (status && touchDex != nullptr) {
            const DexRegister words[] = {viewHandle, eventHandle};
            status = executeDefinedMethodInternal(*touchDex, onTouchEvent, words, 0, result);
            if (!status) return status;
            if (result.kind != DexValueKind::Int32)
                return invalid("View.onTouchEvent override returned non-boolean");
        } else {
            if (!status && status.code != core::StatusCode::NotFound) return status;
            status = baseOnTouchEvent(viewHandle, eventHandle, result);
            if (!status) return status;
        }
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "setClickable" || reference.name == "setLongClickable") &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        const char* key = reference.name == "setClickable"
            ? "android.view.View:clickable" : "android.view.View:longClickable";
        view->instanceFields[key] = {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewApi && (reference.name == "isClickable" || reference.name == "isLongClickable") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, viewBool(request.argumentWords[0],
            reference.name == "isClickable" ? "clickable" : "longClickable", false) ? 1u : 0u};
        handled = true; return core::Status::ok();
    }

    if (viewApi && reference.name == "measure" && reference.prototypeDescriptor == "(II)V" &&
        request.argumentWords.size() == 3) {
        auto status = measureView(request.argumentWords[0], request.argumentWords[1], request.argumentWords[2]);
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewApi && reference.name == "onMeasure" && reference.prototypeDescriptor == "(II)V" &&
        request.argumentWords.size() == 3) {
        auto status = baseMeasureView(request.argumentWords[0], request.argumentWords[1], request.argumentWords[2]);
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewApi && reference.name == "onLayout" && reference.prototypeDescriptor == "(ZIIII)V" &&
        request.argumentWords.size() == 6) {
        auto status = baseLayoutView(request.argumentWords[0], request.argumentWords[1] != 0,
                                     static_cast<int32_t>(request.argumentWords[2]),
                                     static_cast<int32_t>(request.argumentWords[3]),
                                     static_cast<int32_t>(request.argumentWords[4]),
                                     static_cast<int32_t>(request.argumentWords[5]));
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewApi && (reference.name == "getMeasuredState" ||
                    reference.name == "getMeasuredWidthAndState" ||
                    reference.name == "getMeasuredHeightAndState") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto width = view->instanceFields.find("android.view.View:measuredWidth");
        const auto height = view->instanceFields.find("android.view.View:measuredHeight");
        uint32_t value = 0;
        if (reference.name == "getMeasuredWidthAndState")
            value = width == view->instanceFields.end() ? 0u : static_cast<uint32_t>(width->second.bits);
        else if (reference.name == "getMeasuredHeightAndState")
            value = height == view->instanceFields.end() ? 0u : static_cast<uint32_t>(height->second.bits);
        result = {DexValueKind::Int32, value}; handled = true; return core::Status::ok();
    }

    auto readViewBool = [&](std::string_view keyName, bool fallback) -> bool {
        const auto found = view->instanceFields.find(std::string("android.view.View:") + std::string(keyName));
        return found == view->instanceFields.end() ? fallback : found->second.bits != 0;
    };
    auto buildBaseDrawableState = [&](uint32_t extraSpace, AndroidObjectHandle& stateOut) -> core::Status {
        std::vector<uint32_t> states;
        if (readViewBool("enabled", true)) states.push_back(0x0101009eu);
        if (readViewBool("focused", false)) states.push_back(0x0101009cu);
        if (readViewBool("selected", false)) states.push_back(0x010100a1u);
        if (readViewBool("pressed", false)) states.push_back(0x010100a7u);
        if (readViewBool("activated", false)) states.push_back(0x010102feu);
        auto status = allocateObject("[I", stateOut);
        if (!status) return status;
        auto* state = mutableObject(stateOut);
        if (state == nullptr) return invalid("View drawable-state array allocation lost state");
        state->kind = AndroidObjectKind::ObjectArray;
        state->arrayDescriptor = "[I";
        state->arrayElements.assign(states.size() + extraSpace, {DexValueKind::Int32, 0u});
        for (size_t index = 0; index < states.size(); ++index)
            state->arrayElements[index] = {DexValueKind::Int32, states[index]};
        return core::Status::ok();
    };
    auto ensureDrawableState = [&](AndroidObjectHandle& stateOut) -> core::Status {
        view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("View became invalid while resolving drawable state");
        const auto found = view->instanceFields.find("android.view.View:drawableState");
        if (found != view->instanceFields.end() && found->second.bits != 0) {
            stateOut = static_cast<AndroidObjectHandle>(found->second.bits);
            return core::Status::ok();
        }
        const LoadedDex* stateDex = nullptr;
        DexMethodDefinition stateMethod;
        std::string frameworkClass;
        auto status = resolveVirtualTarget(request.argumentWords[0], "onCreateDrawableState", "(I)[I",
                                           stateDex, stateMethod, frameworkClass);
        if (!status) return status;
        if (stateDex != nullptr) {
            const DexRegister incoming[] = {request.argumentWords[0], 0u};
            DexResult stateResult;
            status = executeDefinedMethodInternal(*stateDex, stateMethod, incoming, 0, stateResult);
            if (!status) return status;
            if (stateResult.kind != DexValueKind::ObjectReference || stateResult.bits == 0)
                return invalid("View.onCreateDrawableState returned an invalid state array");
            stateOut = static_cast<AndroidObjectHandle>(stateResult.bits);
        } else {
            status = buildBaseDrawableState(0, stateOut);
            if (!status) return status;
        }
        view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("View became invalid while caching drawable state");
        view->instanceFields["android.view.View:drawableState"] =
            {DexValueKind::ObjectReference, stateOut};
        return core::Status::ok();
    };

    if (viewApi && reference.name == "setPointerIcon" &&
        reference.prototypeDescriptor == "(Landroid/view/PointerIcon;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0) {
            const auto* icon = object(request.argumentWords[1]);
            if (icon == nullptr || icon->classDescriptor != "Landroid/view/PointerIcon;")
                return invalid("View.setPointerIcon requires PointerIcon or null");
        }
        view->instanceFields["android.view.View:pointerIcon"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }

    if (linearLayoutApi && reference.name == "setOrientation" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t orientation = request.argumentWords[1];
        if (orientation > 1u) return invalid("LinearLayout.setOrientation received invalid value");
        view->instanceFields["android.widget.LinearLayout:orientation"] =
            {DexValueKind::Int32, orientation};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (linearLayoutApi && reference.name == "getOrientation" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.LinearLayout:orientation");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (frameLayoutApi && reference.name == "setForeground" &&
        reference.prototypeDescriptor == "(Landroid/graphics/drawable/Drawable;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.widget.FrameLayout:foreground"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (frameLayoutApi && reference.name == "getForeground" &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.FrameLayout:foreground");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "postOnAnimation" || reference.name == "post") &&
        ((reference.name == "postOnAnimation" && reference.prototypeDescriptor == "(Ljava/lang/Runnable;)V") ||
         (reference.name == "post" && reference.prototypeDescriptor == "(Ljava/lang/Runnable;)Z")) &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle runnable = request.argumentWords[1];
        if (runnable == 0 || object(runnable) == nullptr)
            return invalid("View callback scheduling requires a non-null Runnable");
        view->objectList.push_back(runnable);
        result.kind = reference.name == "post" ? DexValueKind::Int32 : DexValueKind::Void;
        result.bits = reference.name == "post" ? 1u : 0u;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "postOnAnimationDelayed" || reference.name == "postDelayed") &&
        ((reference.name == "postOnAnimationDelayed" &&
          reference.prototypeDescriptor == "(Ljava/lang/Runnable;J)V") ||
         (reference.name == "postDelayed" &&
          reference.prototypeDescriptor == "(Ljava/lang/Runnable;J)Z")) &&
        request.argumentWords.size() == 4) {
        const AndroidObjectHandle runnable = request.argumentWords[1];
        if (runnable == 0 || object(runnable) == nullptr)
            return invalid("View delayed callback scheduling requires a non-null Runnable");
        view->objectList.push_back(runnable);
        result.kind = reference.name == "postDelayed" ? DexValueKind::Int32 : DexValueKind::Void;
        result.bits = reference.name == "postDelayed" ? 1u : 0u;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "removeCallbacks" &&
        reference.prototypeDescriptor == "(Ljava/lang/Runnable;)Z" &&
        request.argumentWords.size() == 2) {
        const size_t before = view->objectList.size();
        std::erase(view->objectList, request.argumentWords[1]);
        result = {DexValueKind::Int32, view->objectList.size() != before ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "setSaveEnabled" ||
                    reference.name == "setSaveFromParentEnabled" ||
                    reference.name == "setFitsSystemWindows") &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        std::string_view key;
        if (reference.name == "setSaveEnabled") key = "saveEnabled";
        else if (reference.name == "setSaveFromParentEnabled") key = "saveFromParentEnabled";
        else key = "fitsSystemWindows";
        view->instanceFields[std::string("android.view.View:") + std::string(key)] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "isSaveEnabled" ||
                    reference.name == "isSaveFromParentEnabled" ||
                    reference.name == "getFitsSystemWindows") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        std::string_view key;
        bool fallback = false;
        if (reference.name == "isSaveEnabled") { key = "saveEnabled"; fallback = true; }
        else if (reference.name == "isSaveFromParentEnabled") { key = "saveFromParentEnabled"; fallback = true; }
        else key = "fitsSystemWindows";
        const auto found = view->instanceFields.find(std::string("android.view.View:") + std::string(key));
        result = {DexValueKind::Int32, found == view->instanceFields.end()
            ? (fallback ? 1u : 0u) : (found->second.bits ? 1u : 0u)};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "onCreateDrawableState" &&
        reference.prototypeDescriptor == "(I)[I" && request.argumentWords.size() == 2) {
        AndroidObjectHandle state = 0;
        auto status = buildBaseDrawableState(request.argumentWords[1], state);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, state};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getDrawableState" &&
        reference.prototypeDescriptor == "()[I" && request.argumentWords.size() == 1) {
        AndroidObjectHandle state = 0;
        auto status = ensureDrawableState(state);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, state};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "drawableStateChanged" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        AndroidObjectHandle state = 0;
        auto status = ensureDrawableState(state);
        if (!status) return status;
        const auto background = view->instanceFields.find("android.view.View:background");
        if (background != view->instanceFields.end() && background->second.bits != 0) {
            auto* drawable = mutableObject(static_cast<AndroidObjectHandle>(background->second.bits));
            if (drawable != nullptr)
                drawable->instanceFields["android.graphics.drawable.Drawable:state"] =
                    {DexValueKind::ObjectReference, state};
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "refreshDrawableState" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        view->instanceFields.erase("android.view.View:drawableState");
        const LoadedDex* callbackDex = nullptr;
        DexMethodDefinition callback;
        std::string frameworkClass;
        auto status = resolveVirtualTarget(request.argumentWords[0], "drawableStateChanged", "()V",
                                           callbackDex, callback, frameworkClass);
        if (!status) return status;
        if (callbackDex != nullptr) {
            const DexRegister incoming[] = {request.argumentWords[0]};
            DexResult callbackResult;
            status = executeDefinedMethodInternal(*callbackDex, callback, incoming, 0, callbackResult);
            if (!status) return status;
            if (callbackResult.kind != DexValueKind::Void)
                return invalid("View.drawableStateChanged returned non-void");
        } else {
            AndroidObjectHandle state = 0;
            status = ensureDrawableState(state);
            if (!status) return status;
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "setEnabled" || reference.name == "setSelected" ||
                    reference.name == "setPressed" || reference.name == "setActivated") &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        std::string stateName;
        if (reference.name == "setEnabled") stateName = "enabled";
        else if (reference.name == "setSelected") stateName = "selected";
        else if (reference.name == "setPressed") stateName = "pressed";
        else stateName = "activated";
        view->instanceFields[std::string("android.view.View:") + stateName] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        view->instanceFields.erase("android.view.View:drawableState");
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "isEnabled" || reference.name == "isSelected" ||
                    reference.name == "isPressed" || reference.name == "isActivated") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        bool value = false;
        if (reference.name == "isEnabled") value = readViewBool("enabled", true);
        else if (reference.name == "isSelected") value = readViewBool("selected", false);
        else if (reference.name == "isPressed") value = readViewBool("pressed", false);
        else value = readViewBool("activated", false);
        result = {DexValueKind::Int32, value ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "isLaidOut" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:laidOut");
        result = {DexValueKind::Int32,
                  found != view->instanceFields.end() && found->second.bits != 0 ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "requestLayout" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        view->instanceFields["android.view.View:layoutRequested"] = {DexValueKind::Int32, 1u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "getScrollX" || reference.name == "getScrollY") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const char* key = reference.name == "getScrollX"
            ? "android.view.View:scrollX" : "android.view.View:scrollY";
        const auto found = view->instanceFields.find(key);
        result = {DexValueKind::Int32, found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "scrollTo" && reference.prototypeDescriptor == "(II)V" &&
        request.argumentWords.size() == 3) {
        view->instanceFields["android.view.View:scrollX"] =
            {DexValueKind::Int32, request.argumentWords[1]};
        view->instanceFields["android.view.View:scrollY"] =
            {DexValueKind::Int32, request.argumentWords[2]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "scrollBy" && reference.prototypeDescriptor == "(II)V" &&
        request.argumentWords.size() == 3) {
        const auto sx = view->instanceFields.find("android.view.View:scrollX");
        const auto sy = view->instanceFields.find("android.view.View:scrollY");
        const int32_t x = sx == view->instanceFields.end() ? 0 : static_cast<int32_t>(sx->second.bits);
        const int32_t y = sy == view->instanceFields.end() ? 0 : static_cast<int32_t>(sy->second.bits);
        view->instanceFields["android.view.View:scrollX"] =
            {DexValueKind::Int32, static_cast<uint32_t>(x + static_cast<int32_t>(request.argumentWords[1]))};
        view->instanceFields["android.view.View:scrollY"] =
            {DexValueKind::Int32, static_cast<uint32_t>(y + static_cast<int32_t>(request.argumentWords[2]))};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    // android.view.View scrollbar state. AOSP keeps two independent enablement flags
    // (mVerticalScrollBarEnabled/mHorizontalScrollBarEnabled, both defaulting to true) and
    // starts a fade animation only while at least one of them is active; that boolean is the
    // value RecyclerView/ScrollView observe when they finish a programmatic scroll.
    if (viewApi && (reference.name == "setVerticalScrollBarEnabled" ||
                    reference.name == "setHorizontalScrollBarEnabled") &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        const bool vertical = reference.name == "setVerticalScrollBarEnabled";
        view->instanceFields[vertical ? "android.view.View:verticalScrollBarEnabled"
                                      : "android.view.View:horizontalScrollBarEnabled"] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "isVerticalScrollBarEnabled" ||
                    reference.name == "isHorizontalScrollBarEnabled") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const bool vertical = reference.name == "isVerticalScrollBarEnabled";
        result = {DexValueKind::Int32,
                  readViewBool(vertical ? "verticalScrollBarEnabled" : "horizontalScrollBarEnabled",
                               true)
                      ? 1u
                      : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "awakenScrollBars" &&
        (reference.prototypeDescriptor == "()Z" || reference.prototypeDescriptor == "(I)Z" ||
         reference.prototypeDescriptor == "(IZ)Z")) {
        const bool fades = readViewBool("verticalScrollBarEnabled", true) ||
                           readViewBool("horizontalScrollBarEnabled", true);
        result = {DexValueKind::Int32, fades ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "onScrollChanged" &&
        reference.prototypeDescriptor == "(IIII)V" && request.argumentWords.size() == 5) {
        // Android's base View hook observes the already-applied scroll position.
        // Keep that state synchronized so RecyclerView/ViewPager2 callbacks see
        // the same values as getScrollX()/getScrollY().
        view->instanceFields["android.view.View:scrollX"] =
            {DexValueKind::Int32, request.argumentWords[1]};
        view->instanceFields["android.view.View:scrollY"] =
            {DexValueKind::Int32, request.argumentWords[2]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "isLayoutRequested" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const auto requested = view->instanceFields.find("android.view.View:layoutRequested");
        if (requested != view->instanceFields.end()) {
            result = {DexValueKind::Int32, requested->second.bits != 0 ? 1u : 0u};
        } else {
            const auto laidOut = view->instanceFields.find("android.view.View:laidOut");
            result = {DexValueKind::Int32,
                      laidOut == view->instanceFields.end() || laidOut->second.bits == 0 ? 1u : 0u};
        }
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "forceLayout" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        view->instanceFields["android.view.View:layoutRequested"] = {DexValueKind::Int32, 1u};
        view->instanceFields["android.view.View:laidOut"] = {DexValueKind::Int32, 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "saveAttributeDataForStyleable" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/Context;[ILandroid/util/AttributeSet;Landroid/content/res/TypedArray;II)V" &&
        request.argumentWords.size() == 7) {
        const auto* context = object(request.argumentWords[1]);
        const auto* styleable = object(request.argumentWords[2]);
        const auto* attrs = request.argumentWords[3] == 0 ? nullptr : object(request.argumentWords[3]);
        const auto* typedArray = object(request.argumentWords[4]);
        if (context == nullptr)
            return invalid("View.saveAttributeDataForStyleable Context is invalid");
        if (styleable == nullptr || styleable->arrayDescriptor != "[I")
            return invalid("View.saveAttributeDataForStyleable styleable is not int[]");
        if (attrs != nullptr) {
            bool isAttributeSet = false;
            auto status = isDescriptorAssignableFrom("Landroid/util/AttributeSet;",
                                                     attrs->classDescriptor, isAttributeSet);
            if (!status) return status;
            if (!isAttributeSet)
                return invalid("View.saveAttributeDataForStyleable AttributeSet is invalid");
        }
        if (typedArray == nullptr || typedArray->classDescriptor != "Landroid/content/res/TypedArray;")
            return invalid("View.saveAttributeDataForStyleable TypedArray is invalid");
        view->instanceFields["android.view.View:styleableContext"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        view->instanceFields["android.view.View:styleableAttrs"] =
            {DexValueKind::ObjectReference, request.argumentWords[2]};
        view->instanceFields["android.view.View:styleableAttributeSet"] =
            {DexValueKind::ObjectReference, request.argumentWords[3]};
        view->instanceFields["android.view.View:styleableTypedArray"] =
            {DexValueKind::ObjectReference, request.argumentWords[4]};
        view->instanceFields["android.view.View:styleableDefStyleAttr"] =
            {DexValueKind::Int32, request.argumentWords[5]};
        view->instanceFields["android.view.View:styleableDefStyleRes"] =
            {DexValueKind::Int32, request.argumentWords[6]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setBackgroundResource" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t resourceID = request.argumentWords[1];
        AndroidObjectHandle drawable = 0;
        if (resourceID != 0) {
            auto status = materializeDrawable(resourceID, drawable);
            if (!status) return status;
        }
        view->instanceFields["android.view.View:background"] =
            {DexValueKind::ObjectReference, drawable};
        view->instanceFields["android.view.View:backgroundResource"] =
            {DexValueKind::Int32, resourceID};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    // ImageView keeps its image in the same field the generated framework semantics and the
    // presenters read, so widgets that set icons programmatically are rendered like the ones
    // configured from XML.
    if (viewApi && reference.name == "setImageResource" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t resourceID = request.argumentWords[1];
        AndroidObjectHandle drawable = 0;
        if (resourceID != 0) {
            auto status = materializeDrawable(resourceID, drawable);
            if (!status) return status;
        }
        view->instanceFields["generated:Landroid/widget/ImageView;:drawable"] =
            {DexValueKind::ObjectReference, drawable};
        view->instanceFields["android.widget.ImageView:imageResource"] =
            {DexValueKind::Int32, resourceID};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setImageDrawable" &&
        reference.prototypeDescriptor == "(Landroid/graphics/drawable/Drawable;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("ImageView.setImageDrawable received an invalid Drawable handle");
        view->instanceFields["generated:Landroid/widget/ImageView;:drawable"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setImageBitmap" &&
        reference.prototypeDescriptor == "(Landroid/graphics/Bitmap;)V" &&
        request.argumentWords.size() == 2) {
        // A Bitmap is not a Drawable; Android wraps it, and presenters consume the same
        // BitmapDrawable payload they receive for resource-backed images.
        AndroidObjectHandle wrapped = 0;
        if (request.argumentWords[1] != 0) {
            const auto* bitmap = object(request.argumentWords[1]);
            if (bitmap == nullptr) return invalid("ImageView.setImageBitmap bitmap handle is invalid");
            auto status = allocateObject("Landroid/graphics/drawable/BitmapDrawable;", wrapped);
            if (!status) return status;
            auto* drawable = mutableObject(wrapped);
            if (drawable == nullptr) return invalid("ImageView.setImageBitmap lost drawable state");
            drawable->bytePayload = bitmap->bytePayload;
            drawable->intValue = bitmap->intValue;
            drawable->longValue = bitmap->longValue;
        }
        view->instanceFields["generated:Landroid/widget/ImageView;:drawable"] =
            {DexValueKind::ObjectReference, wrapped};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "getDrawable" || reference.name == "getImageDrawable") &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("generated:Landroid/widget/ImageView;:drawable");
        result = {DexValueKind::ObjectReference, found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setBackgroundColor" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        // A color background is a ColorDrawable on the platform, and presenters read the same
        // Drawable color field they use for resource-backed backgrounds.
        AndroidObjectHandle drawable = 0;
        auto status = allocateObject("Landroid/graphics/drawable/ColorDrawable;", drawable);
        if (!status) return status;
        auto* colorDrawable = mutableObject(drawable);
        if (colorDrawable == nullptr) return invalid("View.setBackgroundColor lost drawable state");
        colorDrawable->intValue = static_cast<int32_t>(request.argumentWords[1]);
        colorDrawable->instanceFields["android.graphics.drawable.Drawable:color"] =
            {DexValueKind::Int32, request.argumentWords[1]};
        view->instanceFields["android.view.View:background"] =
            {DexValueKind::ObjectReference, drawable};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "setBackground" || reference.name == "setBackgroundDrawable") &&
        reference.prototypeDescriptor == "(Landroid/graphics/drawable/Drawable;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:background"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getBackground" &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:background");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setStateListAnimator" &&
        reference.prototypeDescriptor == "(Landroid/animation/StateListAnimator;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0) {
            const auto* animator = object(request.argumentWords[1]);
            if (animator == nullptr ||
                animator->classDescriptor != "Landroid/animation/StateListAnimator;")
                return invalid("View.setStateListAnimator requires a StateListAnimator");
        }
        view->instanceFields["android.view.View:stateListAnimator"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getStateListAnimator" &&
        reference.prototypeDescriptor == "()Landroid/animation/StateListAnimator;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:stateListAnimator");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getOutlineProvider" &&
        reference.prototypeDescriptor == "()Landroid/view/ViewOutlineProvider;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:outlineProvider");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setOutlineProvider" &&
        reference.prototypeDescriptor == "(Landroid/view/ViewOutlineProvider;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:outlineProvider"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (textViewApi && reference.name == "setTextAppearance" &&
        (reference.prototypeDescriptor == "(I)V" ||
         reference.prototypeDescriptor == "(Landroid/content/Context;I)V")) {
        const bool contextForm = reference.prototypeDescriptor == "(Landroid/content/Context;I)V";
        if ((!contextForm && request.argumentWords.size() != 2) ||
            (contextForm && request.argumentWords.size() != 3))
            return invalid("TextView.setTextAppearance argument count is invalid");
        if (contextForm && object(request.argumentWords[1]) == nullptr)
            return invalid("TextView.setTextAppearance Context is invalid");
        const uint32_t styleResource = request.argumentWords[contextForm ? 2 : 1];
        view->instanceFields["android.widget.TextView:textAppearance"] =
            {DexValueKind::Int32, styleResource};

        if (resourceTable_ != nullptr && styleResource != 0) {
            constexpr uint32_t kTextSizeAttr = 0x01010095u;
            constexpr uint32_t kTextStyleAttr = 0x01010097u;
            constexpr uint32_t kTextColorAttr = 0x01010098u;
            auto resolveOptional = [&](uint32_t attribute, AndroidResourceValue& outValue,
                                       bool& present) -> core::Status {
                present = false;
                auto status = resourceTable_->resolveBagValue(styleResource, attribute, outValue);
                if (!status) {
                    if (status.code == core::StatusCode::NotFound) return core::Status::ok();
                    return status;
                }
                present = true;
                return core::Status::ok();
            };

            AndroidResourceValue value;
            bool present = false;
            auto status = resolveOptional(kTextColorAttr, value, present);
            if (!status) return status;
            if (present) {
                AndroidObjectHandle colors = 0;
                status = materializeColorStateList(value.dataType, value.data, colors);
                if (!status) return status;
                view = mutableObject(request.argumentWords[0]);
                if (view == nullptr) return invalid("TextView became invalid while applying textColor");
                view->instanceFields["android.widget.TextView:textColors"] =
                    {DexValueKind::ObjectReference, colors};
            }

            status = resolveOptional(kTextSizeAttr, value, present);
            if (!status) return status;
            if (present && value.dataType == 0x05u) {
                const float pixels = resource_detail::applyDimension(value.data, config_.profile);
                view = mutableObject(request.argumentWords[0]);
                if (view == nullptr) return invalid("TextView became invalid while applying textSize");
                view->instanceFields["android.widget.TextView:textSizePx"] =
                    {DexValueKind::Int32, std::bit_cast<uint32_t>(pixels)};
            }

            status = resolveOptional(kTextStyleAttr, value, present);
            if (!status) return status;
            if (present) {
                view = mutableObject(request.argumentWords[0]);
                if (view == nullptr) return invalid("TextView became invalid while applying textStyle");
                view->instanceFields["android.widget.TextView:textStyle"] =
                    {DexValueKind::Int32, value.data};
            }
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (textViewApi && reference.name == "setTextColor" &&
        reference.prototypeDescriptor == "(Landroid/content/res/ColorStateList;)V" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle colors = request.argumentWords[1];
        if (colors != 0) {
            const auto* state = object(colors);
            if (state == nullptr || state->classDescriptor != "Landroid/content/res/ColorStateList;")
                return invalid("TextView.setTextColor requires a ColorStateList");
        }
        view->instanceFields["android.widget.TextView:textColors"] =
            {DexValueKind::ObjectReference, colors};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "setTextColor" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        AndroidObjectHandle colors = 0;
        auto status = materializeColorStateList(0x1cu, request.argumentWords[1], colors);
        if (!status) return status;
        view->instanceFields["android.widget.TextView:textColors"] =
            {DexValueKind::ObjectReference, colors};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "getTextColors" &&
        reference.prototypeDescriptor == "()Landroid/content/res/ColorStateList;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:textColors");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "getCurrentTextColor" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        uint32_t color = 0xff000000u;
        const auto found = view->instanceFields.find("android.widget.TextView:textColors");
        if (found != view->instanceFields.end() && found->second.bits != 0) {
            const auto* colors = object(static_cast<AndroidObjectHandle>(found->second.bits));
            if (colors != nullptr) color = static_cast<uint32_t>(colors->longValue);
        }
        result = {DexValueKind::Int32, color};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getBaseline" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        bool receiverIsTextView = false;
        auto status = isDescriptorAssignableFrom("Landroid/widget/TextView;",
                                                  view->classDescriptor, receiverIsTextView);
        if (!status) return status;
        if (!receiverIsTextView) {
            result = {DexValueKind::Int32, static_cast<uint32_t>(-1)};
            handled = true;
            return core::Status::ok();
        }
        const float density = static_cast<float>(config_.profile.densityDpi) / 160.0f;
        const float defaultPx = 14.0f * density * config_.profile.fontScale;
        const auto textSize = view->instanceFields.find("android.widget.TextView:textSizePx");
        const float textSizePx = textSize == view->instanceFields.end()
            ? defaultPx : std::bit_cast<float>(static_cast<uint32_t>(textSize->second.bits));
        const auto paddingTop = view->instanceFields.find("android.view.View:paddingTop");
        const int32_t top = paddingTop == view->instanceFields.end()
            ? 0 : static_cast<int32_t>(paddingTop->second.bits);
        const int32_t baseline = top + static_cast<int32_t>(textSizePx * 0.8f + 0.5f);
        result = {DexValueKind::Int32, static_cast<uint32_t>(baseline)};
        handled = true;
        return core::Status::ok();
    }

    if (textViewApi && reference.name == "getTextSize" &&
        reference.prototypeDescriptor == "()F" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:textSizePx");
        const float density = static_cast<float>(config_.profile.densityDpi) / 160.0f;
        const float defaultPx = 14.0f * density * config_.profile.fontScale;
        const uint32_t bits = found == view->instanceFields.end()
            ? std::bit_cast<uint32_t>(defaultPx)
            : static_cast<uint32_t>(found->second.bits);
        result = {DexValueKind::Int32, bits};
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "setTextSize" &&
        (reference.prototypeDescriptor == "(F)V" || reference.prototypeDescriptor == "(IF)V")) {
        const bool unitForm = reference.prototypeDescriptor == "(IF)V";
        if ((!unitForm && request.argumentWords.size() != 2) ||
            (unitForm && request.argumentWords.size() != 3))
            return invalid("TextView.setTextSize argument count is invalid");
        const uint32_t unit = unitForm ? request.argumentWords[1] : 2u;  // default SP
        float amount = std::bit_cast<float>(request.argumentWords[unitForm ? 2 : 1]);
        const float density = static_cast<float>(config_.profile.densityDpi) / 160.0f;
        const float scaledDensity = density * config_.profile.fontScale;
        const float xdpi = static_cast<float>(config_.profile.densityDpi);
        switch (unit) {
            case 0: break;
            case 1: amount *= density; break;
            case 2: amount *= scaledDensity; break;
            case 3: amount *= xdpi / 72.0f; break;
            case 4: amount *= xdpi; break;
            case 5: amount *= xdpi / 25.4f; break;
            default: return invalid("TextView.setTextSize received unsupported unit");
        }
        view->instanceFields["android.widget.TextView:textSizePx"] =
            {DexValueKind::Int32, std::bit_cast<uint32_t>(amount)};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (textViewApi && reference.name == "setEllipsize" &&
        reference.prototypeDescriptor == "(Landroid/text/TextUtils$TruncateAt;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("TextView.setEllipsize received invalid TruncateAt handle");
        view->instanceFields["android.widget.TextView:ellipsize"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (textViewApi && reference.name == "getEllipsize" &&
        reference.prototypeDescriptor == "()Landroid/text/TextUtils$TruncateAt;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:ellipsize");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true; return core::Status::ok();
    }

    if (textViewApi && reference.name == "setSingleLine" &&
        (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(Z)V") &&
        (request.argumentWords.size() == 1 || request.argumentWords.size() == 2)) {
        const bool enabled = request.argumentWords.size() == 1 || request.argumentWords[1] != 0;
        view->instanceFields["android.widget.TextView:singleLine"] =
            {DexValueKind::Int32, enabled ? 1u : 0u};
        view->instanceFields["android.widget.TextView:maxLines"] =
            {DexValueKind::Int32, enabled ? 1u : 0x7fffffffu};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "setMaxLines" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        view->instanceFields["android.widget.TextView:maxLines"] =
            {DexValueKind::Int32, request.argumentWords[1]};
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (textViewApi && reference.name == "getMaxLines" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:maxLines");
        result = {DexValueKind::Int32, found == view->instanceFields.end() ? 0x7fffffffu : found->second.bits};
        handled = true; return core::Status::ok();
    }

    if (textViewApi && reference.name == "getTransformationMethod" &&
        reference.prototypeDescriptor == "()Landroid/text/method/TransformationMethod;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.widget.TextView:transformationMethod");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (textViewApi && reference.name == "setTransformationMethod" &&
        reference.prototypeDescriptor == "(Landroid/text/method/TransformationMethod;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("TextView.setTransformationMethod received invalid method handle");
        view->instanceFields["android.widget.TextView:transformationMethod"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getContext" &&
        reference.prototypeDescriptor == "()Landroid/content/Context;" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::ObjectReference, view->contextHandle};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getResources" &&
        reference.prototypeDescriptor == "()Landroid/content/res/Resources;" &&
        request.argumentWords.size() == 1) {
        if (resourcesHandle_ == 0) {
            auto status = allocateObject("Landroid/content/res/Resources;", resourcesHandle_);
            if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, resourcesHandle_};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "findOnBackInvokedDispatcher" &&
        reference.prototypeDescriptor == "()Landroid/window/OnBackInvokedDispatcher;" &&
        request.argumentWords.size() == 1) {
        AndroidObjectHandle contextHandle = view->contextHandle;
        AndroidObjectHandle activityHandle = 0;
        for (uint32_t depth = 0; contextHandle != 0 && depth < 32; ++depth) {
            const auto* context = object(contextHandle);
            if (context == nullptr) break;
            bool isActivity = false;
            auto status = isDescriptorAssignableFrom("Landroid/app/Activity;",
                                                     context->classDescriptor, isActivity);
            if (!status) return status;
            if (isActivity || context->kind == AndroidObjectKind::Activity) {
                activityHandle = contextHandle;
                break;
            }
            if (context->contextHandle == 0 || context->contextHandle == contextHandle) break;
            contextHandle = context->contextHandle;
        }
        if (activityHandle == 0) {
            result = {DexValueKind::ObjectReference, 0u};
            handled = true;
            return core::Status::ok();
        }
        DexMethodReference activityMethod;
        activityMethod.classDescriptor = "Landroid/app/Activity;";
        activityMethod.name = "getOnBackInvokedDispatcher";
        activityMethod.prototypeDescriptor = "()Landroid/window/OnBackInvokedDispatcher;";
        const DexRegister incoming[] = {activityHandle};
        DexInvokeRequest activityRequest{DexInvokeKind::Virtual, 0, request.dexPc, incoming};
        bool activityHandled = false;
        auto status = dispatchAndroidAppSemantics(activityMethod, activityRequest, result, activityHandled);
        if (!status) return status;
        if (!activityHandled) return invalid("Activity back dispatcher semantics were not handled");
        handled = true;
        return core::Status::ok();
    }

    auto viewIntField = [](const AndroidObjectInfo& target, std::string_view key,
                           int32_t fallback = 0) -> int32_t {
        const auto found = target.instanceFields.find(std::string(key));
        return found == target.instanceFields.end() ? fallback
                                                    : static_cast<int32_t>(found->second.bits);
    };
    // android.view.ViewStub defers inflation of an optional subtree. inflate() creates that
    // subtree in the stub's parent and hides the stub itself, which is what guests observe.
    if (viewApi && reference.name == "inflate" &&
        reference.prototypeDescriptor == "()Landroid/view/View;" &&
        request.argumentWords.size() == 1) {
        const auto stubField = view->instanceFields.find("android.view.ViewStub:layoutResource");
        if (stubField == view->instanceFields.end() || stubField->second.bits == 0)
            return invalid("ViewStub.inflate requires a layout resource");
        AndroidObjectHandle inflated = 0;
        auto status = inflateLayoutResource(static_cast<uint32_t>(stubField->second.bits),
                                            view->contextHandle, inflated);
        if (!status) return status;
        AndroidObjectHandle parentHandle = 0;
        if (const auto parent = view->instanceFields.find("android.view.View:parent");
            parent != view->instanceFields.end())
            parentHandle = static_cast<AndroidObjectHandle>(parent->second.bits);
        if (parentHandle != 0 && inflated != 0) {
            if (auto* parent = mutableObject(parentHandle); parent != nullptr) {
                const auto position = std::find(parent->children.begin(), parent->children.end(),
                                                request.argumentWords[0]);
                if (position != parent->children.end()) *position = inflated;
                else parent->children.push_back(inflated);
            }
            if (auto* inflatedView = mutableObject(inflated); inflatedView != nullptr) {
                inflatedView->instanceFields["android.view.View:parent"] =
                    {DexValueKind::ObjectReference, parentHandle};
                if (const auto inflatedId =
                        view->instanceFields.find("android.view.ViewStub:inflatedId");
                    inflatedId != view->instanceFields.end() && inflatedId->second.bits != 0)
                    inflatedView->viewID = static_cast<uint32_t>(inflatedId->second.bits);
            }
        }
        setViewVisibility(request.argumentWords[0], 8u);
        result = {DexValueKind::ObjectReference, inflated};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "setLayoutResource" || reference.name == "getLayoutResource" ||
                    reference.name == "setInflatedId" || reference.name == "getInflatedId") &&
        (reference.prototypeDescriptor == "(I)V" || reference.prototypeDescriptor == "()I")) {
        const std::string field = std::string("android.view.ViewStub:") +
                                  (reference.name.find("Layout") != std::string::npos
                                       ? "layoutResource"
                                       : "inflatedId");
        if (reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
            view->instanceFields[field] = {DexValueKind::Int32, request.argumentWords[1]};
            result.kind = DexValueKind::Void;
            handled = true;
            return core::Status::ok();
        }
        const auto found = view->instanceFields.find(field);
        result = {DexValueKind::Int32, found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    // Rendering hints. The presenter rebuilds its view hierarchy from the semantic tree after
    // every guest action, so a repaint request needs no work: Android's invalidate/postInvalidate
    // exist to schedule a draw pass that Mosaic performs unconditionally.
    if (viewApi &&
        (reference.name == "invalidate" || reference.name == "postInvalidate" ||
         reference.name == "postInvalidateOnAnimation" ||
         reference.name == "postInvalidateOnAnimation" ||
         reference.name == "jumpDrawablesToCurrentState") &&
        reference.prototypeDescriptor.ends_with(")V")) {
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    // Deferred work posted to the view is drained by the host loop, which runs queued
    // runnables before the next layout pass; storing them keeps the ordering the guest expects.
    if (viewApi &&
        (reference.name == "postOnAnimation" || reference.name == "postOnAnimationDelayed") &&
        reference.prototypeDescriptor.starts_with("(Ljava/lang/Runnable;)")) {
        if (request.argumentWords.size() >= 2 && request.argumentWords[1] != 0 &&
            object(request.argumentWords[1]) != nullptr) {
            view->objectList.push_back(request.argumentWords[1]);
            result.kind = DexValueKind::Void;
            handled = true;
            return core::Status::ok();
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    // View-level animations run as semantic zero-duration transitions in Mosaic, so starting or
    // clearing one only has to keep the recorded animation reference consistent.
    if (viewApi && (reference.name == "startAnimation" || reference.name == "setAnimation") &&
        reference.prototypeDescriptor == "(Landroid/view/animation/Animation;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:animation"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "clearAnimation" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        view->instanceFields["android.view.View:animation"] = {DexValueKind::ObjectReference, 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getAnimation" &&
        reference.prototypeDescriptor == "()Landroid/view/animation/Animation;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:animation");
        result = {DexValueKind::ObjectReference, found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "isShown" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        // AOSP reports true when the view and every ancestor are visible and the view is
        // attached to a window that is showing.
        bool shown = contentViewHandle_ != 0;
        if (shown) {
            std::vector<AndroidObjectHandle> pending{request.argumentWords[0]};
            std::vector<AndroidObjectHandle> visited;
            shown = false;
            while (!pending.empty()) {
                const auto currentHandle = pending.back();
                pending.pop_back();
                if (std::find(visited.begin(), visited.end(), currentHandle) != visited.end())
                    continue;
                visited.push_back(currentHandle);
                const auto* current = object(currentHandle);
                if (current == nullptr) break;
                if (viewIntField(*current, "android.view.View:visibility", 0) == 8) break;
                if (currentHandle == contentViewHandle_) { shown = true; break; }
                pending.insert(pending.end(), current->children.begin(), current->children.end());
            }
        }
        result = {DexValueKind::Int32, shown ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "canScrollVertically" ||
                    reference.name == "canScrollHorizontally") &&
        reference.prototypeDescriptor == "(I)Z" && request.argumentWords.size() == 2) {
        const int32_t direction = static_cast<int32_t>(request.argumentWords[1]);
        const bool vertical = reference.name == "canScrollVertically";
        bool scrollable = false;
        if (direction != 0 && !view->children.empty()) {
            // Scrolling containers report true while content remains in the requested
            // direction; Mosaic tracks the scroll offset the guest applied, not a content
            // range, so a container with children is treated as scrollable.
            bool container = false;
            auto status = isDescriptorAssignableFrom("Landroid/widget/ScrollView;",
                                                     view->classDescriptor, container);
            if (!status) return status;
            if (!container)
                status = isDescriptorAssignableFrom("Landroid/widget/HorizontalScrollView;",
                                                    view->classDescriptor, container);
            if (!status) return status;
            if (!container)
                status = isDescriptorAssignableFrom("Landroidx/recyclerview/widget/RecyclerView;",
                                                    view->classDescriptor, container);
            if (!status) return status;
            if (!container)
                status = isDescriptorAssignableFrom("Landroid/widget/ListView;",
                                                    view->classDescriptor, container);
            if (!status) return status;
            scrollable = container && (vertical || !vertical);
        }
        result = {DexValueKind::Int32, scrollable ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getWindowVisibility" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const bool attached = contentViewHandle_ != 0;
        result = {DexValueKind::Int32, attached ? 0u : 8u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getLocalVisibleRect" &&
        reference.prototypeDescriptor == "(Landroid/graphics/Rect;)Z" &&
        request.argumentWords.size() == 2) {
        auto* rect = mutableObject(request.argumentWords[1]);
        if (rect == nullptr) return invalid("View.getLocalVisibleRect requires a Rect");
        // The visible rect is the view's own box clipped by every ancestor box, expressed in
        // the view's coordinates; guests use it to decide whether they are actually on screen.
        int32_t left = 0;
        int32_t top = 0;
        int32_t right = viewIntField(*view, "android.view.View:measuredWidth");
        int32_t bottom = viewIntField(*view, "android.view.View:measuredHeight");
        AndroidObjectHandle currentHandle = request.argumentWords[0];
        for (uint32_t depth = 0; depth < kMaximumHierarchyDepth && left < right && top < bottom;
             ++depth) {
            const auto* current = object(currentHandle);
            if (current == nullptr) break;
            const auto parent = current->instanceFields.find("android.view.View:parent");
            if (parent == current->instanceFields.end() || parent->second.bits == 0) break;
            const auto parentHandle = static_cast<AndroidObjectHandle>(parent->second.bits);
            const auto* ancestor = object(parentHandle);
            if (ancestor == nullptr) break;
            const int32_t childLeft = viewIntField(*current, "android.view.View:left");
            const int32_t childTop = viewIntField(*current, "android.view.View:top");
            const int32_t clipLeft = viewIntField(*ancestor, "android.view.View:left") - childLeft;
            const int32_t clipTop = viewIntField(*ancestor, "android.view.View:top") - childTop;
            const int32_t clipRight = viewIntField(*ancestor, "android.view.View:right") - childLeft;
            const int32_t clipBottom = viewIntField(*ancestor, "android.view.View:bottom") - childTop;
            if (clipLeft > left) left = clipLeft;
            if (clipTop > top) top = clipTop;
            if (clipRight < right) right = clipRight;
            if (clipBottom < bottom) bottom = clipBottom;
            currentHandle = parentHandle;
        }
        const bool visible = left < right && top < bottom;
        rect->instanceFields["android.graphics.Rect:left"] =
            {DexValueKind::Int32, static_cast<uint32_t>(visible ? left : 0)};
        rect->instanceFields["android.graphics.Rect:top"] =
            {DexValueKind::Int32, static_cast<uint32_t>(visible ? top : 0)};
        rect->instanceFields["android.graphics.Rect:right"] =
            {DexValueKind::Int32, static_cast<uint32_t>(visible ? right : 0)};
        rect->instanceFields["android.graphics.Rect:bottom"] =
            {DexValueKind::Int32, static_cast<uint32_t>(visible ? bottom : 0)};
        result = {DexValueKind::Int32, visible ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getDrawingRect" &&
        reference.prototypeDescriptor == "(Landroid/graphics/Rect;)V" &&
        request.argumentWords.size() == 2) {
        auto* rect = mutableObject(request.argumentWords[1]);
        if (rect == nullptr) return invalid("View.getDrawingRect requires a Rect");
        const int32_t width = viewIntField(*view, "android.view.View:measuredWidth");
        const int32_t height = viewIntField(*view, "android.view.View:measuredHeight");
        rect->instanceFields["android.graphics.Rect:left"] = {DexValueKind::Int32, 0u};
        rect->instanceFields["android.graphics.Rect:top"] = {DexValueKind::Int32, 0u};
        rect->instanceFields["android.graphics.Rect:right"] =
            {DexValueKind::Int32, static_cast<uint32_t>(std::max(0, width))};
        rect->instanceFields["android.graphics.Rect:bottom"] =
            {DexValueKind::Int32, static_cast<uint32_t>(std::max(0, height))};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getRootView" &&
        reference.prototypeDescriptor == "()Landroid/view/View;" &&
        request.argumentWords.size() == 1) {
        AndroidObjectHandle root = request.argumentWords[0];
        for (uint32_t depth = 0; depth < kMaximumHierarchyDepth; ++depth) {
            const auto* current = object(root);
            if (current == nullptr) break;
            const auto parent = current->instanceFields.find("android.view.View:parent");
            if (parent == current->instanceFields.end() || parent->second.bits == 0) break;
            root = static_cast<AndroidObjectHandle>(parent->second.bits);
        }
        result = {DexValueKind::ObjectReference, root};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getWindowToken" &&
        reference.prototypeDescriptor == "()Landroid/os/IBinder;" &&
        request.argumentWords.size() == 1) {
        // Real windows expose their token once attached; Mosaic answers with the content
        // window handle so guests keep a stable non-null identity while attached.
        if (contentViewHandle_ == 0) {
            result = {DexValueKind::ObjectReference, 0};
            handled = true;
            return core::Status::ok();
        }
        if (windowTokenHandle_ == 0) {
            auto status = allocateObject("Landroid/os/Binder;", windowTokenHandle_);
            if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, windowTokenHandle_};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getKeyDispatcherState" &&
        reference.prototypeDescriptor == "()Landroid/view/KeyEvent$DispatcherState;" &&
        request.argumentWords.size() == 1) {
        if (keyDispatcherStateHandle_ == 0) {
            auto status = allocateObject("Landroid/view/KeyEvent$DispatcherState;",
                                         keyDispatcherStateHandle_);
            if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, keyDispatcherStateHandle_};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getViewTreeObserver" &&
        reference.prototypeDescriptor == "()Landroid/view/ViewTreeObserver;" &&
        request.argumentWords.size() == 1) {
        // One observer per view, created on first use like the platform does.
        constexpr std::string_view kObserverField = "android.view.View:viewTreeObserver";
        AndroidObjectHandle observer = 0;
        if (const auto found = view->instanceFields.find(std::string(kObserverField));
            found != view->instanceFields.end() && found->second.bits != 0) {
            observer = static_cast<AndroidObjectHandle>(found->second.bits);
        } else {
            auto status = allocateObject("Landroid/view/ViewTreeObserver;", observer);
            if (!status) return status;
            view->instanceFields[std::string(kObserverField)] =
                {DexValueKind::ObjectReference, observer};
        }
        result = {DexValueKind::ObjectReference, observer};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getHandler" &&
        reference.prototypeDescriptor == "()Landroid/os/Handler;" &&
        request.argumentWords.size() == 1) {
        // AOSP answers from AttachInfo: the handler exists only once the view is attached to
        // a window, and it is the main-thread Handler. Detached views return null so guest
        // detach guards keep working.
        bool attached = false;
        if (contentViewHandle_ != 0) {
            std::vector<AndroidObjectHandle> pending{contentViewHandle_};
            while (!pending.empty()) {
                const auto currentHandle = pending.back();
                pending.pop_back();
                if (currentHandle == request.argumentWords[0]) { attached = true; break; }
                const auto* current = object(currentHandle);
                if (current == nullptr) continue;
                pending.insert(pending.end(), current->children.begin(), current->children.end());
            }
        }
        if (!attached) {
            result = {DexValueKind::ObjectReference, 0};
            handled = true;
            return core::Status::ok();
        }
        if (viewHandlerHandle_ == 0) {
            auto status = ensureMainRuntimeThread();
            if (!status) return status;
            status = allocateObject("Landroid/os/Handler;", viewHandlerHandle_);
            if (!status) return status;
            auto* handler = mutableObject(viewHandlerHandle_);
            if (handler == nullptr) return invalid("View Handler allocation lost state");
            handler->relatedHandle = mainLooperHandle_;
        }
        result = {DexValueKind::ObjectReference, viewHandlerHandle_};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "isAttachedToWindow" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        bool attached = false;
        if (contentViewHandle_ != 0) {
            std::vector<AndroidObjectHandle> pending{contentViewHandle_};
            while (!pending.empty()) {
                const auto currentHandle = pending.back();
                pending.pop_back();
                if (currentHandle == request.argumentWords[0]) { attached = true; break; }
                const auto* current = object(currentHandle);
                if (current == nullptr) continue;
                pending.insert(pending.end(), current->children.begin(), current->children.end());
            }
        }
        result = {DexValueKind::Int32, attached ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "addOnLayoutChangeListener" ||
                    reference.name == "removeOnLayoutChangeListener") &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnLayoutChangeListener;)V" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle listener = request.argumentWords[1];
        if (listener != 0 && object(listener) == nullptr)
            return invalid("View layout-change listener handle is invalid");
        if (reference.name == "addOnLayoutChangeListener") {
            if (listener != 0 &&
                std::find(view->layoutChangeListeners.begin(), view->layoutChangeListeners.end(), listener) ==
                    view->layoutChangeListeners.end())
                view->layoutChangeListeners.push_back(listener);
        } else {
            std::erase(view->layoutChangeListeners, listener);
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "addOnAttachStateChangeListener" ||
                    reference.name == "removeOnAttachStateChangeListener") &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnAttachStateChangeListener;)V" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle listener = request.argumentWords[1];
        if (listener != 0 && object(listener) == nullptr)
            return invalid("View attach-state listener handle is invalid");
        if (reference.name == "addOnAttachStateChangeListener") {
            if (listener != 0 &&
                std::find(view->attachStateListeners.begin(), view->attachStateListeners.end(), listener) ==
                    view->attachStateListeners.end())
                view->attachStateListeners.push_back(listener);
        } else {
            std::erase(view->attachStateListeners, listener);
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getParent" &&
        reference.prototypeDescriptor == "()Landroid/view/ViewParent;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:parent");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    auto validateListener = [&](AndroidObjectHandle handle, std::string_view interfaceDescriptor) -> core::Status {
        if (handle == 0) return core::Status::ok();
        const auto* listener = object(handle);
        if (listener == nullptr) return invalid("View listener handle is invalid");
        bool assignable = false;
        auto status = isDescriptorAssignableFrom(interfaceDescriptor, listener->classDescriptor, assignable);
        if (!status) return status;
        if (!assignable) return invalid("View listener object does not implement expected interface");
        return core::Status::ok();
    };
    struct SingleListener { const char* name; const char* prototype; const char* interfaceDescriptor; AndroidObjectHandle AndroidObjectInfo::*slot; };
    static constexpr SingleListener kSingleListeners[] = {
        {"setOnTouchListener", "(Landroid/view/View$OnTouchListener;)V", "Landroid/view/View$OnTouchListener;", &AndroidObjectInfo::touchListenerHandle},
        {"setOnHoverListener", "(Landroid/view/View$OnHoverListener;)V", "Landroid/view/View$OnHoverListener;", &AndroidObjectInfo::hoverListenerHandle},
        {"setOnKeyListener", "(Landroid/view/View$OnKeyListener;)V", "Landroid/view/View$OnKeyListener;", &AndroidObjectInfo::keyListenerHandle},
        {"setOnFocusChangeListener", "(Landroid/view/View$OnFocusChangeListener;)V", "Landroid/view/View$OnFocusChangeListener;", &AndroidObjectInfo::focusChangeListenerHandle},
        {"setOnCreateContextMenuListener", "(Landroid/view/View$OnCreateContextMenuListener;)V", "Landroid/view/View$OnCreateContextMenuListener;", &AndroidObjectInfo::createContextMenuListenerHandle},
    };
    if (viewApi && request.argumentWords.size() == 2) {
        for (const auto& listenerSpec : kSingleListeners) {
            if (reference.name != listenerSpec.name || reference.prototypeDescriptor != listenerSpec.prototype) continue;
            auto status = validateListener(request.argumentWords[1], listenerSpec.interfaceDescriptor);
            if (!status) return status;
            view->*(listenerSpec.slot) = request.argumentWords[1];
            result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
        }
    }
    if (viewApi && reference.name == "getOnFocusChangeListener" &&
        reference.prototypeDescriptor == "()Landroid/view/View$OnFocusChangeListener;" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::ObjectReference, view->focusChangeListenerHandle};
        handled = true; return core::Status::ok();
    }
    if (viewApi && reference.name == "hasOnClickListeners" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, view->clickListenerHandle != 0 ? 1u : 0u};
        handled = true; return core::Status::ok();
    }
    if (viewApi && (reference.name == "addOnUnhandledKeyEventListener" ||
                    reference.name == "removeOnUnhandledKeyEventListener") &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnUnhandledKeyEventListener;)V" &&
        request.argumentWords.size() == 2) {
        auto status = validateListener(request.argumentWords[1], "Landroid/view/View$OnUnhandledKeyEventListener;");
        if (!status) return status;
        const auto listener = request.argumentWords[1];
        if (reference.name == "addOnUnhandledKeyEventListener") {
            if (listener != 0 && std::find(view->unhandledKeyListeners.begin(), view->unhandledKeyListeners.end(), listener) == view->unhandledKeyListeners.end())
                view->unhandledKeyListeners.push_back(listener);
        } else {
            std::erase(view->unhandledKeyListeners, listener);
        }
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewApi && reference.name == "setOnReceiveContentListener" &&
        reference.prototypeDescriptor == "([Ljava/lang/String;Landroid/view/OnReceiveContentListener;)V" &&
        request.argumentWords.size() == 3) {
        if (request.argumentWords[1] != 0) {
            const auto* mimeTypes = object(request.argumentWords[1]);
            if (mimeTypes == nullptr || mimeTypes->arrayDescriptor != "[Ljava/lang/String;")
                return invalid("View.setOnReceiveContentListener MIME types are not String[]");
        }
        auto status = validateListener(request.argumentWords[2], "Landroid/view/OnReceiveContentListener;");
        if (!status) return status;
        view->receiveContentMimeTypesHandle = request.argumentWords[1];
        view->receiveContentListenerHandle = request.argumentWords[2];
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }

    if (viewApi && reference.name == "setOnClickListener" &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnClickListener;)V" &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle listener = request.argumentWords[1];
        if (listener != 0 && object(listener) == nullptr)
            return invalid("View.setOnClickListener listener handle is invalid");
        view->clickListenerHandle = listener;
        if (listener != 0)
            view->instanceFields["android.view.View:clickable"] = {DexValueKind::Int32, 1};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "performClick" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        bool clicked = false;
        auto status = performViewClick(request.argumentWords[0], clicked);
        if (!status) return status;
        result = {DexValueKind::Int32, clicked ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setTag" &&
        reference.prototypeDescriptor == "(ILjava/lang/Object;)V" &&
        request.argumentWords.size() == 3) {
        view->indexedValues[request.argumentWords[1]] =
            {DexValueKind::ObjectReference, request.argumentWords[2]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getTag" &&
        reference.prototypeDescriptor == "(I)Ljava/lang/Object;" &&
        request.argumentWords.size() == 2) {
        const auto found = view->indexedValues.find(request.argumentWords[1]);
        result = {DexValueKind::ObjectReference,
                  found == view->indexedValues.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getBackground" &&
        reference.prototypeDescriptor == "()Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:background");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getOutlineProvider" &&
        reference.prototypeDescriptor == "()Landroid/view/ViewOutlineProvider;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:outlineProvider");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setOutlineProvider" &&
        reference.prototypeDescriptor == "(Landroid/view/ViewOutlineProvider;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:outlineProvider"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getContext" &&
        reference.prototypeDescriptor == "()Landroid/content/Context;" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::ObjectReference, view->contextHandle};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setTag" &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:tag"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getTag" &&
        reference.prototypeDescriptor == "()Ljava/lang/Object;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:tag");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setWillNotDraw" &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:willNotDraw"] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "willNotDraw" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:willNotDraw");
        result = {DexValueKind::Int32,
                  found != view->instanceFields.end() && found->second.bits != 0 ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }

    auto directFocusedChild = [&](AndroidObjectHandle parentHandle) -> AndroidObjectHandle {
        const auto* parent = object(parentHandle);
        if (parent == nullptr) return 0;
        const auto saved = parent->instanceFields.find("android.view.ViewGroup:focusedChild");
        if (saved != parent->instanceFields.end() && saved->second.kind == DexValueKind::ObjectReference &&
            saved->second.bits != 0) {
            const AndroidObjectHandle candidate = static_cast<AndroidObjectHandle>(saved->second.bits);
            if (std::find(parent->children.begin(), parent->children.end(), candidate) != parent->children.end())
                return candidate;
        }
        auto subtreeHasFocus = [&](auto&& self, AndroidObjectHandle candidate) -> bool {
            const auto* node = object(candidate);
            if (node == nullptr) return false;
            const auto has = node->instanceFields.find("android.view.View:hasFocus");
            const auto focused = node->instanceFields.find("android.view.View:focused");
            if ((has != node->instanceFields.end() && has->second.bits != 0) ||
                (focused != node->instanceFields.end() && focused->second.bits != 0))
                return true;
            for (const auto child : node->children)
                if (self(self, child)) return true;
            return false;
        };
        for (const auto child : parent->children)
            if (subtreeHasFocus(subtreeHasFocus, child)) return child;
        return 0;
    };

    auto findFocusedDescendant = [&](AndroidObjectHandle start) -> AndroidObjectHandle {
        auto find = [&](auto&& self, AndroidObjectHandle current) -> AndroidObjectHandle {
            const auto* node = object(current);
            if (node == nullptr) return 0;
            const auto focused = node->instanceFields.find("android.view.View:focused");
            if (focused != node->instanceFields.end() && focused->second.bits != 0) return current;
            for (const auto child : node->children) {
                if (const auto resultHandle = self(self, child); resultHandle != 0) return resultHandle;
            }
            const auto has = node->instanceFields.find("android.view.View:hasFocus");
            return has != node->instanceFields.end() && has->second.bits != 0 ? current : 0;
        };
        return find(find, start);
    };

    if (viewGroupApi && reference.name == "getFocusedChild" &&
        reference.prototypeDescriptor == "()Landroid/view/View;" && request.argumentWords.size() == 1) {
        result = {DexValueKind::ObjectReference, directFocusedChild(request.argumentWords[0])};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "findFocus" &&
        reference.prototypeDescriptor == "()Landroid/view/View;" && request.argumentWords.size() == 1) {
        result = {DexValueKind::ObjectReference, findFocusedDescendant(request.argumentWords[0])};
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "hasFocus" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, findFocusedDescendant(request.argumentWords[0]) != 0 ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "requestChildFocus" &&
        reference.prototypeDescriptor == "(Landroid/view/View;Landroid/view/View;)V" &&
        request.argumentWords.size() == 3) {
        const AndroidObjectHandle child = request.argumentWords[1];
        const AndroidObjectHandle focused = request.argumentWords[2];
        if (child != 0 && object(child) == nullptr) return invalid("ViewGroup.requestChildFocus child is invalid");
        if (focused != 0 && object(focused) == nullptr) return invalid("ViewGroup.requestChildFocus focused view is invalid");
        view->instanceFields["android.view.ViewGroup:focusedChild"] =
            {DexValueKind::ObjectReference, child};
        view->instanceFields["android.view.View:hasFocus"] = {DexValueKind::Int32, child != 0 ? 1u : 0u};
        const auto parentIt = view->instanceFields.find("android.view.View:parent");
        if (child != 0 && parentIt != view->instanceFields.end() && parentIt->second.bits != 0) {
            auto* parent = mutableObject(static_cast<AndroidObjectHandle>(parentIt->second.bits));
            if (parent != nullptr) {
                parent->instanceFields["android.view.ViewGroup:focusedChild"] =
                    {DexValueKind::ObjectReference, request.argumentWords[0]};
                parent->instanceFields["android.view.View:hasFocus"] = {DexValueKind::Int32, 1u};
            }
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "clearChildFocus" &&
        reference.prototypeDescriptor == "(Landroid/view/View;)V" && request.argumentWords.size() == 2) {
        const auto found = view->instanceFields.find("android.view.ViewGroup:focusedChild");
        if (found != view->instanceFields.end() && found->second.bits == request.argumentWords[1])
            view->instanceFields.erase(found);
        const AndroidObjectHandle remaining = directFocusedChild(request.argumentWords[0]);
        view = mutableObject(request.argumentWords[0]);
        if (view != nullptr)
            view->instanceFields["android.view.View:hasFocus"] = {DexValueKind::Int32, remaining != 0 ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "setFocusable" || reference.name == "setFocusableInTouchMode") &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        const std::string key = reference.name == "setFocusable"
            ? "android.view.View:focusable" : "android.view.View:focusableInTouchMode";
        view->instanceFields[key] = {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        if (reference.name == "setFocusableInTouchMode" && request.argumentWords[1] != 0)
            view->instanceFields["android.view.View:focusable"] = {DexValueKind::Int32, 1u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "hasFocusable" || reference.name == "hasExplicitFocusable") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        auto hasFocusable = [&](auto&& self, AndroidObjectHandle handle) -> bool {
            const auto* node = object(handle);
            if (node == nullptr || !isViewKind(node->kind)) return false;
            const auto visibility = node->instanceFields.find("android.view.View:visibility");
            if (visibility != node->instanceFields.end() && visibility->second.bits != 0) return false;
            const auto enabled = node->instanceFields.find("android.view.View:enabled");
            if (enabled != node->instanceFields.end() && enabled->second.bits == 0) return false;
            const auto focusable = node->instanceFields.find("android.view.View:focusable");
            if (focusable != node->instanceFields.end() && focusable->second.bits != 0) return true;
            for (const auto child : node->children)
                if (self(self, child)) return true;
            return false;
        };
        result = {DexValueKind::Int32, hasFocusable(hasFocusable, request.argumentWords[0]) ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "isFocusable" || reference.name == "isFocusableInTouchMode" ||
                    reference.name == "hasFocus") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        std::string key;
        if (reference.name == "isFocusable") key = "android.view.View:focusable";
        else if (reference.name == "isFocusableInTouchMode") key = "android.view.View:focusableInTouchMode";
        else key = "android.view.View:hasFocus";
        const auto found = view->instanceFields.find(key);
        result = {DexValueKind::Int32,
                  found != view->instanceFields.end() && found->second.bits != 0 ? 1u : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "requestFocus" &&
        (reference.prototypeDescriptor == "()Z" || reference.prototypeDescriptor == "(I)Z") &&
        (request.argumentWords.size() == 1 || request.argumentWords.size() == 2)) {
        auto status = focusView(request.argumentWords[0]);
        if (!status) return status;
        result = {DexValueKind::Int32, 1u};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "clearFocus" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        const bool hadFocus = readViewBool("hasFocus", false);
        view->instanceFields["android.view.View:hasFocus"] = {DexValueKind::Int32, 0u};
        view->instanceFields["android.view.View:focused"] = {DexValueKind::Int32, 0u};
        view->instanceFields.erase("android.view.View:drawableState");
        const AndroidObjectHandle listener = view->focusChangeListenerHandle;
        if (hadFocus && listener != 0) {
            const LoadedDex* listenerDex = nullptr;
            DexMethodDefinition callback;
            std::string frameworkClass;
            auto status = resolveVirtualTarget(
                listener, "onFocusChange", "(Landroid/view/View;Z)V",
                listenerDex, callback, frameworkClass);
            if (!status) return status;
            if (listenerDex != nullptr) {
                const DexRegister incoming[] = {listener, request.argumentWords[0], 0u};
                DexResult callbackResult;
                status = executeDefinedMethodInternal(*listenerDex, callback, incoming, 0, callbackResult);
                if (!status) return status;
                if (callbackResult.kind != DexValueKind::Void)
                    return invalid("View.OnFocusChangeListener.onFocusChange returned non-void");
            }
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setAccessibilityDelegate" &&
        reference.prototypeDescriptor == "(Landroid/view/View$AccessibilityDelegate;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0) {
            const auto* delegate = object(request.argumentWords[1]);
            if (delegate == nullptr) return invalid("View.setAccessibilityDelegate argument is invalid");
            bool assignable = false;
            auto status = isDescriptorAssignableFrom("Landroid/view/View$AccessibilityDelegate;",
                                                     delegate->classDescriptor, assignable);
            if (!status) return status;
            if (!assignable) return invalid("View.setAccessibilityDelegate argument has incompatible type");
        }
        view->instanceFields["android.view.View:accessibilityDelegate"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getAccessibilityDelegate" &&
        reference.prototypeDescriptor == "()Landroid/view/View$AccessibilityDelegate;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:accessibilityDelegate");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "getImportantForAutofill" ||
                    reference.name == "getImportantForAccessibility") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const std::string key = reference.name == "getImportantForAutofill"
            ? "android.view.View:importantForAutofill"
            : "android.view.View:importantForAccessibility";
        const auto found = view->instanceFields.find(key);
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "setImportantForAutofill" ||
                    reference.name == "setImportantForAccessibility") &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const std::string key = reference.name == "setImportantForAutofill"
            ? "android.view.View:importantForAutofill"
            : "android.view.View:importantForAccessibility";
        view->instanceFields[key] = {DexValueKind::Int32, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getOverScrollMode" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:overScrollMode");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 1u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setOverScrollMode" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t mode = request.argumentWords[1];
        if (mode > 2u) return invalid("View.setOverScrollMode received invalid mode");
        view->instanceFields["android.view.View:overScrollMode"] = {DexValueKind::Int32, mode};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setScrollContainer" &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:scrollContainer"] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setVisibility" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t visibility = request.argumentWords[1];
        if (visibility != 0u && visibility != 4u && visibility != 8u)
            return invalid("View.setVisibility received an invalid visibility constant");
        view->instanceFields["android.view.View:visibility"] =
            {DexValueKind::Int32, visibility};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getVisibility" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:visibility");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "bringToFront" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        const auto parentField = view->instanceFields.find("android.view.View:parent");
        if (parentField != view->instanceFields.end() && parentField->second.bits != 0) {
            const AndroidObjectHandle parentHandle =
                static_cast<AndroidObjectHandle>(parentField->second.bits);
            auto* parent = mutableObject(parentHandle);
            if (parent != nullptr) {
                std::erase(parent->children, request.argumentWords[0]);
                parent->children.push_back(request.argumentWords[0]);
                parent->instanceFields["android.view.View:invalidated"] =
                    {DexValueKind::Int32, 1u};
            }
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "getId" && reference.prototypeDescriptor == "()I" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, view->viewID};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setId" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        view->viewID = request.argumentWords[1];
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "setDescendantFocusability" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t mode = request.argumentWords[1];
        if (mode != 0x00020000u && mode != 0x00040000u && mode != 0x00060000u)
            return invalid("ViewGroup.setDescendantFocusability received invalid mode");
        view->instanceFields["android.view.ViewGroup:descendantFocusability"] =
            {DexValueKind::Int32, mode};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "getDescendantFocusability" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.ViewGroup:descendantFocusability");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 0x00020000u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "setChildrenDrawingOrderEnabled" &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        view->instanceFields["android.view.ViewGroup:childrenDrawingOrderEnabled"] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "getChildDrawingOrder" &&
        reference.prototypeDescriptor == "(II)I" && request.argumentWords.size() == 3) {
        const uint32_t childCount = request.argumentWords[1];
        const uint32_t drawingPosition = request.argumentWords[2];
        result = {DexValueKind::Int32, drawingPosition < childCount ? drawingPosition : 0u};
        handled = true;
        return core::Status::ok();
    }

    if (viewGroupApi && reference.name == "setClipToPadding" &&
        reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
        view->instanceFields["android.view.ViewGroup:clipToPadding"] =
            {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "getClipToPadding" &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.ViewGroup:clipToPadding");
        result = {DexValueKind::Int32,
                  found == view->instanceFields.end() ? 1u : (found->second.bits ? 1u : 0u)};
        handled = true;
        return core::Status::ok();
    }

    if (viewGroupApi && reference.name == "detachViewFromParent" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        if (index >= view->children.size())
            return invalid("ViewGroup.detachViewFromParent index exceeds child count");
        const AndroidObjectHandle child = view->children[index];
        view->children.erase(view->children.begin() + static_cast<std::ptrdiff_t>(index));
        if (auto* childObject = mutableObject(child); childObject != nullptr) {
            childObject->instanceFields.erase("android.view.View:parent");
            childObject->instanceFields["android.view.View:temporarilyDetached"] =
                {DexValueKind::Int32, 1u};
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "detachViewsFromParent" &&
        reference.prototypeDescriptor == "(II)V" && request.argumentWords.size() == 3) {
        const uint32_t start = request.argumentWords[1];
        const uint32_t count = request.argumentWords[2];
        if (start > view->children.size() || count > view->children.size() - start)
            return invalid("ViewGroup.detachViewsFromParent range exceeds child count");
        const std::vector<AndroidObjectHandle> detached(
            view->children.begin() + static_cast<std::ptrdiff_t>(start),
            view->children.begin() + static_cast<std::ptrdiff_t>(start + count));
        view->children.erase(view->children.begin() + static_cast<std::ptrdiff_t>(start),
                             view->children.begin() + static_cast<std::ptrdiff_t>(start + count));
        for (const auto child : detached) {
            if (auto* childObject = mutableObject(child); childObject != nullptr) {
                childObject->instanceFields.erase("android.view.View:parent");
                childObject->instanceFields["android.view.View:temporarilyDetached"] =
                    {DexValueKind::Int32, 1u};
            }
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "detachAllViewsFromParent" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        const auto detached = view->children;
        view->children.clear();
        for (const auto child : detached) {
            if (auto* childObject = mutableObject(child); childObject != nullptr) {
                childObject->instanceFields.erase("android.view.View:parent");
                childObject->instanceFields["android.view.View:temporarilyDetached"] =
                    {DexValueKind::Int32, 1u};
            }
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "removeDetachedView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;Z)V" && request.argumentWords.size() == 3) {
        const AndroidObjectHandle child = request.argumentWords[1];
        std::erase(view->children, child);
        if (auto* childObject = mutableObject(child); childObject != nullptr) {
            childObject->instanceFields.erase("android.view.View:parent");
            childObject->instanceFields.erase("android.view.View:temporarilyDetached");
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewGroupApi && reference.name == "attachViewToParent" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/View;ILandroid/view/ViewGroup$LayoutParams;)V" &&
        request.argumentWords.size() == 4) {
        const AndroidObjectHandle child = request.argumentWords[1];
        const int32_t requestedIndex = static_cast<int32_t>(request.argumentWords[2]);
        const AndroidObjectHandle params = request.argumentWords[3];
        auto* childObject = mutableObject(child);
        if (childObject == nullptr || !isViewKind(childObject->kind))
            return invalid("ViewGroup.attachViewToParent child is not a View");
        if (params == 0 || object(params) == nullptr)
            return invalid("ViewGroup.attachViewToParent LayoutParams is invalid");
        std::erase(view->children, child);
        const size_t index = requestedIndex < 0 || static_cast<size_t>(requestedIndex) > view->children.size()
            ? view->children.size() : static_cast<size_t>(requestedIndex);
        view->children.insert(view->children.begin() + static_cast<std::ptrdiff_t>(index), child);
        childObject = mutableObject(child);
        if (childObject == nullptr) return invalid("ViewGroup child became invalid while attaching");
        childObject->instanceFields["android.view.View:layoutParams"] =
            {DexValueKind::ObjectReference, params};
        childObject->instanceFields["android.view.View:parent"] =
            {DexValueKind::ObjectReference, request.argumentWords[0]};
        childObject->instanceFields.erase("android.view.View:temporarilyDetached");
        AndroidObjectHandle normalizedParams = 0;
        auto normalizeStatus = ensureLayoutParamsForParent(
            request.argumentWords[0], child, normalizedParams);
        if (!normalizeStatus) return normalizeStatus;
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewGroupApi && reference.name == "measureChild" &&
        reference.prototypeDescriptor == "(Landroid/view/View;II)V" &&
        request.argumentWords.size() == 4) {
        auto status = measureChildView(request.argumentWords[0], request.argumentWords[1],
                                       request.argumentWords[2], request.argumentWords[3]);
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "measureChildWithMargins" &&
        reference.prototypeDescriptor == "(Landroid/view/View;IIII)V" &&
        request.argumentWords.size() == 6) {
        auto status = measureChildView(request.argumentWords[0], request.argumentWords[1],
                                       request.argumentWords[2], request.argumentWords[4],
                                       request.argumentWords[3], request.argumentWords[5], true);
        if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }

    if (viewGroupApi && reference.name == "getChildCount" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, static_cast<uint32_t>(view->children.size())};
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "getChildAt" &&
        reference.prototypeDescriptor == "(I)Landroid/view/View;" && request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        result = {DexValueKind::ObjectReference,
                  index < view->children.size() ? view->children[index] : 0u};
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "indexOfChild" &&
        reference.prototypeDescriptor == "(Landroid/view/View;)I" && request.argumentWords.size() == 2) {
        const auto found = std::find(view->children.begin(), view->children.end(), request.argumentWords[1]);
        const int32_t index = found == view->children.end()
            ? -1 : static_cast<int32_t>(std::distance(view->children.begin(), found));
        result = {DexValueKind::Int32, static_cast<uint32_t>(index)};
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "removeViewAt" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const uint32_t index = request.argumentWords[1];
        if (index >= view->children.size()) return invalid("ViewGroup.removeViewAt index exceeds child count");
        const AndroidObjectHandle child = view->children[index];
        view->children.erase(view->children.begin() + index);
        if (auto* childObject = mutableObject(child); childObject != nullptr)
            childObject->instanceFields.erase("android.view.View:parent");
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "removeAllViews" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        for (const auto child : view->children)
            if (auto* childObject = mutableObject(child); childObject != nullptr)
                childObject->instanceFields.erase("android.view.View:parent");
        view->children.clear();
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewGroupApi && reference.name == "removeView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;)V" && request.argumentWords.size() == 2) {
        std::erase(view->children, request.argumentWords[1]);
        if (auto* childObject = mutableObject(request.argumentWords[1]); childObject != nullptr)
            childObject->instanceFields.erase("android.view.View:parent");
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    const bool addViewWithParams = viewGroupApi && reference.name == "addView" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V" &&
        request.argumentWords.size() == 3;
    const bool addViewIndexedWithParams = viewGroupApi && reference.name == "addView" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/View;ILandroid/view/ViewGroup$LayoutParams;)V" &&
        request.argumentWords.size() == 4;
    if (addViewWithParams || addViewIndexedWithParams) {
        const AndroidObjectHandle child = request.argumentWords[1];
        auto* childObject = mutableObject(child);
        if (childObject == nullptr || !isViewKind(childObject->kind))
            return invalid("ViewGroup.addView child is not a View");
        const uint32_t paramsWord = addViewWithParams ? request.argumentWords[2] : request.argumentWords[3];
        if (paramsWord == 0 || object(paramsWord) == nullptr)
            return invalid("ViewGroup.addView LayoutParams is invalid");
        childObject->instanceFields["android.view.View:layoutParams"] =
            {DexValueKind::ObjectReference, paramsWord};
        AndroidObjectHandle normalizedParams = 0;
        auto normalizeStatus = ensureLayoutParamsForParent(
            request.argumentWords[0], child, normalizedParams);
        if (!normalizeStatus) return normalizeStatus;
        view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("ViewGroup.addView receiver became invalid");
        if (addViewIndexedWithParams) {
            const int32_t index = static_cast<int32_t>(request.argumentWords[2]);
            if (index < 0 || static_cast<size_t>(index) >= view->children.size())
                view->children.push_back(child);
            else
                view->children.insert(view->children.begin() + index, child);
        } else {
            view->children.push_back(child);
        }
        childObject = mutableObject(child);
        if (childObject == nullptr) return invalid("ViewGroup.addView child became invalid");
        childObject->instanceFields["android.view.View:parent"] =
            {DexValueKind::ObjectReference, request.argumentWords[0]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    const bool addView1 = viewGroupApi && reference.name == "addView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;)V" && request.argumentWords.size() == 2;
    const bool addView2 = viewGroupApi && reference.name == "addView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;I)V" && request.argumentWords.size() == 3;
    if (addView1 || addView2) {
        const AndroidObjectHandle child = request.argumentWords[1];
        const auto* childObject = object(child);
        if (childObject == nullptr || !isViewKind(childObject->kind))
            return invalid("ViewGroup.addView child is not a View");
        AndroidObjectHandle params = 0;
        auto status = ensureLayoutParamsForParent(request.argumentWords[0], child, params);
        if (!status) return status;
        view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("ViewGroup.addView receiver became invalid");
        if (addView2) {
            const int32_t requestedIndex = static_cast<int32_t>(request.argumentWords[2]);
            if (requestedIndex < 0 || static_cast<size_t>(requestedIndex) >= view->children.size())
                view->children.push_back(child);
            else
                view->children.insert(view->children.begin() + requestedIndex, child);
        } else {
            view->children.push_back(child);
        }
        if (auto* mutableChild = mutableObject(child); mutableChild != nullptr)
            mutableChild->instanceFields["android.view.View:parent"] =
                {DexValueKind::ObjectReference, request.argumentWords[0]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && reference.name == "setLayoutParams" &&
        reference.prototypeDescriptor == "(Landroid/view/ViewGroup$LayoutParams;)V" &&
        request.argumentWords.size() == 2) {
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("View.setLayoutParams argument is invalid");
        view->instanceFields["android.view.View:layoutParams"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        const auto parent = view->instanceFields.find("android.view.View:parent");
        if (const char* trace = std::getenv("MOSAIC_ANDROID_LAYOUT_TRACE");
            trace != nullptr && trace[0] != '\0' && trace[0] != '0') {
            const auto* supplied = object(request.argumentWords[1]);
            std::fprintf(stderr,
                         "[android-layout-set] view=%u:%s params=%u:%s parent=%u\n",
                         request.argumentWords[0], view->classDescriptor.c_str(),
                         request.argumentWords[1],
                         supplied != nullptr ? supplied->classDescriptor.c_str() : "null",
                         parent != view->instanceFields.end()
                             ? static_cast<uint32_t>(parent->second.bits) : 0u);
        }
        if (parent != view->instanceFields.end() && parent->second.bits != 0) {
            AndroidObjectHandle normalizedParams = 0;
            auto status = ensureLayoutParamsForParent(
                static_cast<AndroidObjectHandle>(parent->second.bits),
                request.argumentWords[0], normalizedParams);
            if (!status) return status;
        }
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getLayoutParams" &&
        reference.prototypeDescriptor == "()Landroid/view/ViewGroup$LayoutParams;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:layoutParams");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }

    if (viewApi && (reference.name == "getLeft" || reference.name == "getTop" ||
                    reference.name == "getRight" || reference.name == "getBottom" ||
                    reference.name == "getWidth" || reference.name == "getHeight" ||
                    reference.name == "getMeasuredWidth" || reference.name == "getMeasuredHeight") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        auto readViewInt = [&](std::string_view key) -> int32_t {
            const auto found = view->instanceFields.find(std::string("android.view.View:") + std::string(key));
            return found == view->instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
        };
        int32_t value = 0;
        if (reference.name == "getLeft") value = readViewInt("left");
        else if (reference.name == "getTop") value = readViewInt("top");
        else if (reference.name == "getRight") value = readViewInt("right");
        else if (reference.name == "getBottom") value = readViewInt("bottom");
        else if (reference.name == "getWidth") value = readViewInt("right") - readViewInt("left");
        else if (reference.name == "getHeight") value = readViewInt("bottom") - readViewInt("top");
        else if (reference.name == "getMeasuredWidth") value = readViewInt("measuredWidth");
        else value = readViewInt("measuredHeight");
        result = {DexValueKind::Int32, static_cast<uint32_t>(value)};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "setAlpha" || reference.name == "setTransitionAlpha") &&
        reference.prototypeDescriptor == "(F)V" && request.argumentWords.size() == 2) {
        const char* key = reference.name == "setAlpha"
            ? "android.view.View:alpha" : "android.view.View:transitionAlpha";
        view->instanceFields[key] = {DexValueKind::Int32, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "getAlpha" || reference.name == "getTransitionAlpha") &&
        reference.prototypeDescriptor == "()F" && request.argumentWords.size() == 1) {
        const char* key = reference.name == "getAlpha"
            ? "android.view.View:alpha" : "android.view.View:transitionAlpha";
        const auto found = view->instanceFields.find(key);
        uint32_t bits = std::bit_cast<uint32_t>(1.0f);
        if (found != view->instanceFields.end())
            bits = static_cast<uint32_t>(found->second.bits);
        else if (reference.name == "getTransitionAlpha") {
            const auto alpha = view->instanceFields.find("android.view.View:alpha");
            if (alpha != view->instanceFields.end())
                bits = static_cast<uint32_t>(alpha->second.bits);
        }
        result = {DexValueKind::Int32, bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setTransitionName" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:transitionName"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "getTransitionName" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;" &&
        request.argumentWords.size() == 1) {
        const auto found = view->instanceFields.find("android.view.View:transitionName");
        result = {DexValueKind::ObjectReference,
                  found == view->instanceFields.end() ? 0u : found->second.bits};
        handled = true;
        return core::Status::ok();
    }
    if (viewApi &&
        (reference.name == "getLocationOnScreen" || reference.name == "getLocationInWindow") &&
        reference.prototypeDescriptor == "([I)V" && request.argumentWords.size() == 2) {
        auto* location = mutableObject(request.argumentWords[1]);
        if (location == nullptr || location->arrayDescriptor != "[I" ||
            location->arrayElements.size() < 2)
            return invalid("View location API requires int[2]");

        int32_t x = 0;
        int32_t y = 0;
        AndroidObjectHandle current = request.argumentWords[0];
        for (unsigned depth = 0; current != 0 && depth < 256; ++depth) {
            const auto* node = object(current);
            if (node == nullptr) break;
            auto readNodeInt = [&](std::string_view key) -> int32_t {
                const auto found = node->instanceFields.find(
                    std::string("android.view.View:") + std::string(key));
                return found == node->instanceFields.end()
                    ? 0 : static_cast<int32_t>(found->second.bits);
            };
            x += readNodeInt("left");
            y += readNodeInt("top");

            const auto parentField = node->instanceFields.find("android.view.View:parent");
            if (parentField == node->instanceFields.end() ||
                parentField->second.kind != DexValueKind::ObjectReference ||
                parentField->second.bits == 0)
                break;
            const AndroidObjectHandle parentHandle =
                static_cast<AndroidObjectHandle>(parentField->second.bits);
            const auto* parent = object(parentHandle);
            if (parent != nullptr) {
                const auto scrollX = parent->instanceFields.find("android.view.View:scrollX");
                const auto scrollY = parent->instanceFields.find("android.view.View:scrollY");
                if (scrollX != parent->instanceFields.end())
                    x -= static_cast<int32_t>(scrollX->second.bits);
                if (scrollY != parent->instanceFields.end())
                    y -= static_cast<int32_t>(scrollY->second.bits);
            }
            current = parentHandle;
        }

        location = mutableObject(request.argumentWords[1]);
        location->arrayElements[0] =
            {DexValueKind::Int32, static_cast<uint32_t>(x)};
        location->arrayElements[1] =
            {DexValueKind::Int32, static_cast<uint32_t>(y)};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "setMeasuredDimension" &&
        reference.prototypeDescriptor == "(II)V" && request.argumentWords.size() == 3) {
        view->instanceFields["android.view.View:measuredWidth"] =
            {DexValueKind::Int32, request.argumentWords[1] & 0x00ffffffu};
        view->instanceFields["android.view.View:measuredHeight"] =
            {DexValueKind::Int32, request.argumentWords[2] & 0x00ffffffu};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && reference.name == "layout" && reference.prototypeDescriptor == "(IIII)V" &&
        request.argumentWords.size() == 5) {
        auto status = layoutView(request.argumentWords[0],
                                 static_cast<int32_t>(request.argumentWords[1]),
                                 static_cast<int32_t>(request.argumentWords[2]),
                                 static_cast<int32_t>(request.argumentWords[3]),
                                 static_cast<int32_t>(request.argumentWords[4]));
        if (!status) return status;
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (viewApi && (reference.name == "offsetLeftAndRight" || reference.name == "offsetTopAndBottom") &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const int32_t delta = static_cast<int32_t>(request.argumentWords[1]);
        const char* firstKey = reference.name == "offsetLeftAndRight" ? "left" : "top";
        const char* secondKey = reference.name == "offsetLeftAndRight" ? "right" : "bottom";
        auto read = [&](const char* key) -> int32_t {
            const auto found = view->instanceFields.find(std::string("android.view.View:") + key);
            return found == view->instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
        };
        view->instanceFields[std::string("android.view.View:") + firstKey] =
            {DexValueKind::Int32, static_cast<uint32_t>(read(firstKey) + delta)};
        view->instanceFields[std::string("android.view.View:") + secondKey] =
            {DexValueKind::Int32, static_cast<uint32_t>(read(secondKey) + delta)};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    auto intField = [&](std::string_view name) -> int32_t {
        const auto found = view->instanceFields.find(std::string("android.view.View:") + std::string(name));
        return found == view->instanceFields.end() ? 0 : static_cast<int32_t>(found->second.bits);
    };
    auto setIntField = [&](std::string_view name, int32_t value) {
        view->instanceFields[std::string("android.view.View:") + std::string(name)] =
            {DexValueKind::Int32, static_cast<uint32_t>(value)};
    };

    if ((reference.name == "getPaddingStart" || reference.name == "getPaddingEnd") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const bool rtl = intField("layoutDirection") == 1;
        const bool start = reference.name == "getPaddingStart";
        const std::string_view key = (start != rtl) ? "paddingLeft" : "paddingRight";
        result = {DexValueKind::Int32, static_cast<uint32_t>(intField(key))};
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "setPaddingRelative" &&
        reference.prototypeDescriptor == "(IIII)V" && request.argumentWords.size() == 5) {
        const bool rtl = intField("layoutDirection") == 1;
        setIntField(rtl ? "paddingRight" : "paddingLeft",
                    static_cast<int32_t>(request.argumentWords[1]));
        setIntField("paddingTop", static_cast<int32_t>(request.argumentWords[2]));
        setIntField(rtl ? "paddingLeft" : "paddingRight",
                    static_cast<int32_t>(request.argumentWords[3]));
        setIntField("paddingBottom", static_cast<int32_t>(request.argumentWords[4]));
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "getLayoutDirection" && reference.prototypeDescriptor == "()I" &&
        request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, static_cast<uint32_t>(intField("layoutDirection"))};
        handled = true; return core::Status::ok();
    }
    if (reference.name == "setLayoutDirection" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        const uint32_t direction = request.argumentWords[1];
        if (direction > 3u) return invalid("View.setLayoutDirection received invalid value");
        setIntField("layoutDirection", static_cast<int32_t>(direction));
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }

    if ((reference.name == "getSuggestedMinimumWidth" ||
         reference.name == "getSuggestedMinimumHeight") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        const bool width = reference.name == "getSuggestedMinimumWidth";
        int32_t suggested = intField(width ? "minimumWidth" : "minimumHeight");
        const auto backgroundIt = view->instanceFields.find("android.view.View:background");
        if (backgroundIt != view->instanceFields.end() && backgroundIt->second.bits != 0) {
            const auto* background = object(static_cast<AndroidObjectHandle>(backgroundIt->second.bits));
            if (background != nullptr) {
                const auto key = std::string("android.graphics.drawable.Drawable:") +
                    (width ? "minimumWidth" : "minimumHeight");
                if (const auto found = background->instanceFields.find(key); found != background->instanceFields.end())
                    suggested = std::max(suggested, static_cast<int32_t>(found->second.bits));
            }
        }
        result = {DexValueKind::Int32, static_cast<uint32_t>(std::max(0, suggested))};
        handled = true;
        return core::Status::ok();
    }

    if ((reference.name == "getPaddingLeft" || reference.name == "getPaddingTop" ||
         reference.name == "getPaddingRight" || reference.name == "getPaddingBottom" ||
         reference.name == "getMinimumWidth" || reference.name == "getMinimumHeight") &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
        std::string_view key;
        if (reference.name == "getPaddingLeft") key = "paddingLeft";
        else if (reference.name == "getPaddingTop") key = "paddingTop";
        else if (reference.name == "getPaddingRight") key = "paddingRight";
        else if (reference.name == "getPaddingBottom") key = "paddingBottom";
        else if (reference.name == "getMinimumWidth") key = "minimumWidth";
        else key = "minimumHeight";
        result = {DexValueKind::Int32, static_cast<uint32_t>(intField(key))};
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "setPadding" && reference.prototypeDescriptor == "(IIII)V" &&
        request.argumentWords.size() == 5) {
        setIntField("paddingLeft", static_cast<int32_t>(request.argumentWords[1]));
        setIntField("paddingTop", static_cast<int32_t>(request.argumentWords[2]));
        setIntField("paddingRight", static_cast<int32_t>(request.argumentWords[3]));
        setIntField("paddingBottom", static_cast<int32_t>(request.argumentWords[4]));
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if ((reference.name == "setMinimumWidth" || reference.name == "setMinimumHeight") &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        setIntField(reference.name == "setMinimumWidth" ? "minimumWidth" : "minimumHeight",
                    static_cast<int32_t>(request.argumentWords[1]));
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (reference.name == "setOnApplyWindowInsetsListener" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/View$OnApplyWindowInsetsListener;)V" &&
        request.argumentWords.size() == 2) {
        view->instanceFields["android.view.View:onApplyWindowInsetsListener"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "computeFitSystemWindows" &&
        reference.prototypeDescriptor == "(Landroid/graphics/Rect;Landroid/graphics/Rect;)V" &&
        request.argumentWords.size() == 3) {
        if (request.argumentWords[1] == 0 || request.argumentWords[2] == 0)
            return invalid("View.computeFitSystemWindows requires Rect arguments");
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "makeOptionalFitsSystemWindows" &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if ((reference.name == "requestApplyInsets" || reference.name == "requestFitSystemWindows") &&
        reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        // Registration is persistent; delivery is owned by the window/insets pipeline.
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
