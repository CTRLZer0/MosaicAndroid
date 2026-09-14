#include <mosaicandroid/execution/AndroidExecution.h>

#include <string_view>

namespace mosaic::android {

core::Status AndroidExecutionContext::readAndroidViewStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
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
