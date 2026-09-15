#include "../../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kManager = "Landroid/view/accessibility/AccessibilityManager;";
constexpr std::string_view kAction = "Landroid/view/accessibility/AccessibilityNodeInfo$AccessibilityAction;";
}

core::Status AndroidExecutionContext::dispatchAndroidAccessibilitySemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;

    if (reference.classDescriptor == kAction) {
        if (reference.name == "<init>" &&
            reference.prototypeDescriptor == "(ILjava/lang/CharSequence;)V" &&
            request.argumentWords.size() == 3) {
            auto* action = mutableObject(request.argumentWords[0]);
            if (action == nullptr || action->classDescriptor != kAction)
                return invalid("AccessibilityAction constructor receiver is invalid");
            if (request.argumentWords[2] != 0 && object(request.argumentWords[2]) == nullptr)
                return invalid("AccessibilityAction label is invalid");
            action->intValue = static_cast<int32_t>(request.argumentWords[1]);
            action->relatedHandle = request.argumentWords[2];
            result.kind = DexValueKind::Void;
            handled = true;
            return core::Status::ok();
        }
        if (request.argumentWords.size() == 1 && reference.name == "getId" &&
            reference.prototypeDescriptor == "()I") {
            const auto* action = object(request.argumentWords[0]);
            if (action == nullptr || action->classDescriptor != kAction)
                return invalid("AccessibilityAction.getId receiver is invalid");
            result = {DexValueKind::Int32, static_cast<uint32_t>(action->intValue)};
            handled = true;
            return core::Status::ok();
        }
        if (request.argumentWords.size() == 1 && reference.name == "getLabel" &&
            reference.prototypeDescriptor == "()Ljava/lang/CharSequence;") {
            const auto* action = object(request.argumentWords[0]);
            if (action == nullptr || action->classDescriptor != kAction)
                return invalid("AccessibilityAction.getLabel receiver is invalid");
            result = {DexValueKind::ObjectReference, action->relatedHandle};
            handled = true;
            return core::Status::ok();
        }
        return core::Status::ok();
    }

    if (reference.classDescriptor != kManager || request.argumentWords.empty())
        return core::Status::ok();
    auto* manager = mutableObject(request.argumentWords[0]);
    if (manager == nullptr || manager->classDescriptor != kManager)
        return invalid("AccessibilityManager receiver is invalid");
    handled = true;

    if ((reference.name == "isEnabled" || reference.name == "isTouchExplorationEnabled") &&
        reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
        const std::string key = reference.name == "isEnabled"
            ? "android.view.accessibility.AccessibilityManager:enabled"
            : "android.view.accessibility.AccessibilityManager:touchExplorationEnabled";
        const auto found = manager->instanceFields.find(key);
        result = {DexValueKind::Int32,
                  found != manager->instanceFields.end() && found->second.bits != 0 ? 1u : 0u};
        return core::Status::ok();
    }

    const bool addAccessibility = reference.name == "addAccessibilityStateChangeListener" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/accessibility/AccessibilityManager$AccessibilityStateChangeListener;)Z";
    const bool removeAccessibility = reference.name == "removeAccessibilityStateChangeListener" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/accessibility/AccessibilityManager$AccessibilityStateChangeListener;)Z";
    const bool addTouch = reference.name == "addTouchExplorationStateChangeListener" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/accessibility/AccessibilityManager$TouchExplorationStateChangeListener;)Z";
    const bool removeTouch = reference.name == "removeTouchExplorationStateChangeListener" &&
        reference.prototypeDescriptor ==
            "(Landroid/view/accessibility/AccessibilityManager$TouchExplorationStateChangeListener;)Z";
    if ((addAccessibility || removeAccessibility || addTouch || removeTouch) &&
        request.argumentWords.size() == 2) {
        const AndroidObjectHandle listener = request.argumentWords[1];
        if (listener == 0 || object(listener) == nullptr)
            return invalid("AccessibilityManager listener is invalid");
        const bool adding = addAccessibility || addTouch;
        const auto found = std::find(manager->objectList.begin(), manager->objectList.end(), listener);
        bool changed = false;
        if (adding && found == manager->objectList.end()) {
            manager->objectList.push_back(listener);
            changed = true;
        } else if (!adding && found != manager->objectList.end()) {
            manager->objectList.erase(found);
            changed = true;
        }
        result = {DexValueKind::Int32, changed ? 1u : 0u};
        return core::Status::ok();
    }

    if ((reference.name == "getEnabledAccessibilityServiceList" &&
         reference.prototypeDescriptor == "(I)Ljava/util/List;" &&
         request.argumentWords.size() == 2) ||
        (reference.name == "getInstalledAccessibilityServiceList" &&
         reference.prototypeDescriptor == "()Ljava/util/List;" &&
         request.argumentWords.size() == 1)) {
        AndroidObjectHandle list = 0;
        auto status = allocateObject("Ljava/util/ArrayList;", list);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, list};
        return core::Status::ok();
    }

    if (reference.name == "sendAccessibilityEvent" &&
        reference.prototypeDescriptor == "(Landroid/view/accessibility/AccessibilityEvent;)V" &&
        request.argumentWords.size() == 2) {
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::readAndroidAccessibilityStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kAction || reference.typeDescriptor != kAction)
        return core::Status::ok();

    struct ActionField { std::string_view name; uint32_t id; };
    static constexpr ActionField fields[] = {
        {"ACTION_SHOW_ON_SCREEN", 0x01020036u},
        {"ACTION_SCROLL_TO_POSITION", 0x01020037u},
        {"ACTION_SCROLL_UP", 0x01020038u},
        {"ACTION_SCROLL_LEFT", 0x01020039u},
        {"ACTION_SCROLL_DOWN", 0x0102003au},
        {"ACTION_SCROLL_RIGHT", 0x0102003bu},
        {"ACTION_CONTEXT_CLICK", 0x0102003cu},
        {"ACTION_SET_PROGRESS", 0x0102003du},
        {"ACTION_MOVE_WINDOW", 0x01020042u},
        {"ACTION_SHOW_TOOLTIP", 0x01020044u},
        {"ACTION_HIDE_TOOLTIP", 0x01020045u},
        {"ACTION_PAGE_UP", 0x01020046u},
        {"ACTION_PAGE_DOWN", 0x01020047u},
        {"ACTION_PAGE_LEFT", 0x01020048u},
        {"ACTION_PAGE_RIGHT", 0x01020049u},
        {"ACTION_PRESS_AND_HOLD", 0x0102004au},
        {"ACTION_IME_ENTER", 0x01020054u},
        {"ACTION_DRAG_START", 0x01020055u},
        {"ACTION_DRAG_DROP", 0x01020056u},
        {"ACTION_DRAG_CANCEL", 0x01020057u},
        {"ACTION_SHOW_TEXT_SUGGESTIONS", 0x01020058u},
    };
    for (const auto& field : fields) {
        if (reference.name != field.name) continue;
        AndroidObjectHandle action = 0;
        auto status = allocateObject(kAction, action);
        if (!status) return status;
        auto* state = mutableObject(action);
        if (state == nullptr) return invalid("AccessibilityAction static allocation lost state");
        state->intValue = static_cast<int32_t>(field.id);
        state->relatedHandle = 0;
        out = {DexValueKind::ObjectReference, action};
        handled = true;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
