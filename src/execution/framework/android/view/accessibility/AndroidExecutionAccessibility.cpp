#include "../../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kManager = "Landroid/view/accessibility/AccessibilityManager;";
}

core::Status AndroidExecutionContext::dispatchAndroidAccessibilitySemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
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

}  // namespace mosaic::android
