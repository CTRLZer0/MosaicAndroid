#include <mosaicandroid/execution/AndroidExecution.h>

#include <array>
#include <string_view>

namespace mosaic::android {

core::Status AndroidExecutionContext::readAndroidGraphicsStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Landroid/graphics/PorterDuff$Mode;" ||
        reference.typeDescriptor != "Landroid/graphics/PorterDuff$Mode;") {
        return core::Status::ok();
    }
    struct Mode { std::string_view name; int32_t nativeInt; };
    static constexpr std::array<Mode, 18> modes{{
        {"CLEAR", 0}, {"SRC", 1}, {"DST", 2}, {"SRC_OVER", 3},
        {"DST_OVER", 4}, {"SRC_IN", 5}, {"DST_IN", 6}, {"SRC_OUT", 7},
        {"DST_OUT", 8}, {"SRC_ATOP", 9}, {"DST_ATOP", 10}, {"XOR", 11},
        {"DARKEN", 16}, {"LIGHTEN", 17}, {"MULTIPLY", 13}, {"SCREEN", 14},
        {"ADD", 12}, {"OVERLAY", 15},
    }};
    for (size_t ordinal = 0; ordinal < modes.size(); ++ordinal) {
        if (reference.name != modes[ordinal].name) continue;
        AndroidObjectHandle value = 0;
        auto status = allocateObject(reference.classDescriptor, value);
        if (!status) return status;
        auto* object = mutableObject(value);
        if (object == nullptr)
            return core::Status::error(core::StatusCode::InternalError,
                                       "PorterDuff.Mode allocation lost object state");
        object->stringValue.assign(modes[ordinal].name);
        object->intValue = static_cast<int32_t>(ordinal);
        object->longValue = static_cast<uint32_t>(modes[ordinal].nativeInt);
        out = {DexValueKind::ObjectReference, value};
        handled = true;
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
