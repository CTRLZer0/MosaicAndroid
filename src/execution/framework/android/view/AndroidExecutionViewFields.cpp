#include "../../../core/AndroidExecutionInternal.h"

#include <array>
#include <string_view>

namespace mosaic::android {
namespace {
struct ViewPropertyField {
    std::string_view field;
    std::string_view property;
};

constexpr std::array kViewProperties{
    ViewPropertyField{"ALPHA", "alpha"},
    ViewPropertyField{"ELEVATION", "elevation"},
    ViewPropertyField{"TRANSLATION_X", "translationX"},
    ViewPropertyField{"TRANSLATION_Y", "translationY"},
    ViewPropertyField{"TRANSLATION_Z", "translationZ"},
    ViewPropertyField{"X", "x"},
    ViewPropertyField{"Y", "y"},
    ViewPropertyField{"Z", "z"},
    ViewPropertyField{"ROTATION", "rotation"},
    ViewPropertyField{"ROTATION_X", "rotationX"},
    ViewPropertyField{"ROTATION_Y", "rotationY"},
    ViewPropertyField{"SCALE_X", "scaleX"},
    ViewPropertyField{"SCALE_Y", "scaleY"},
};
}

core::Status AndroidExecutionContext::readAndroidViewStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    if (reference.classDescriptor == "Landroid/view/ViewGroup;" &&
        reference.name == "EMPTY_STATE_SET" && reference.typeDescriptor == "[I") {
        AndroidObjectHandle states = 0;
        auto status = allocateObject("[I", states);
        if (!status) return status;
        auto* array = mutableObject(states);
        if (array == nullptr)
            return core::Status::error(core::StatusCode::InternalError,
                                       "ViewGroup.EMPTY_STATE_SET allocation lost state");
        array->kind = AndroidObjectKind::ObjectArray;
        array->arrayDescriptor = "[I";
        array->arrayElements.clear();
        out = {DexValueKind::ObjectReference, states};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/view/View;" &&
        reference.typeDescriptor == "Landroid/util/Property;") {
        for (const auto& entry : kViewProperties) {
            if (reference.name != entry.field) continue;
            AndroidObjectHandle property = 0;
            auto status = allocateObject("Landroid/util/Property;", property);
            if (!status) return status;
            auto* state = mutableObject(property);
            if (state == nullptr) {
                return core::Status::error(core::StatusCode::InternalError,
                                           "View Property allocation lost state");
            }
            state->stringValue = entry.property;
            state->textValue = entry.field;
            out = {DexValueKind::ObjectReference, property};
            handled = true;
            return core::Status::ok();
        }
        return core::Status::ok();
    }

    if (reference.classDescriptor != "Landroid/view/ViewOutlineProvider;" ||
        reference.typeDescriptor != "Landroid/view/ViewOutlineProvider;") {
        return core::Status::ok();
    }
    if (reference.name != "BACKGROUND" && reference.name != "BOUNDS" &&
        reference.name != "PADDED_BOUNDS") {
        return core::Status::ok();
    }
    AndroidObjectHandle provider = 0;
    auto status = allocateObject(reference.classDescriptor, provider);
    if (!status) return status;
    auto* state = mutableObject(provider);
    if (state == nullptr) {
        return core::Status::error(core::StatusCode::InternalError,
                                   "ViewOutlineProvider allocation lost state");
    }
    state->stringValue = reference.name;
    out = {DexValueKind::ObjectReference, provider};
    handled = true;
    return core::Status::ok();
}

}  // namespace mosaic::android
