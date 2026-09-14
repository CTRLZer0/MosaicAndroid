#include "../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchAndroidTypedArraySemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;

    const bool obtain2 = reference.name == "obtainStyledAttributes" &&
        reference.prototypeDescriptor ==
            "(Landroid/util/AttributeSet;[I)Landroid/content/res/TypedArray;" &&
        request.argumentWords.size() == 3;
    const bool obtain4 = reference.name == "obtainStyledAttributes" &&
        reference.prototypeDescriptor ==
            "(Landroid/util/AttributeSet;[III)Landroid/content/res/TypedArray;" &&
        request.argumentWords.size() == 5;
    const bool obtain1 = reference.name == "obtainStyledAttributes" &&
        reference.prototypeDescriptor == "([I)Landroid/content/res/TypedArray;" &&
        request.argumentWords.size() == 2;
    if (obtain1 || obtain2 || obtain4) {
        if (request.argumentWords[0] == 0)
            return invalid("Context.obtainStyledAttributes receiver is null");
        const auto* context = object(request.argumentWords[0]);
        if (context == nullptr) return invalid("Context.obtainStyledAttributes receiver is invalid");
        bool isContext = false;
        auto status = isDescriptorAssignableFrom("Landroid/content/Context;",
                                                 context->classDescriptor, isContext);
        if (!status) return status;
        if (!isContext) return core::Status::ok();
        const AndroidObjectHandle attrs = request.argumentWords[obtain1 ? 1 : 2];
        const auto* attrArray = object(attrs);
        if (attrArray == nullptr || attrArray->kind != AndroidObjectKind::ObjectArray ||
            attrArray->arrayDescriptor != "[I")
            return invalid("Context.obtainStyledAttributes requires an int[] styleable");
        AndroidObjectHandle typedArray = 0;
        status = allocateObject("Landroid/content/res/TypedArray;", typedArray);
        if (!status) return status;
        auto* state = mutableObject(typedArray);
        state->relatedHandle = attrs;
        result = {DexValueKind::ObjectReference, typedArray};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor != "Landroid/content/res/TypedArray;" ||
        request.argumentWords.empty()) return core::Status::ok();
    handled = true;
    const auto* typedArray = object(request.argumentWords[0]);
    if (typedArray == nullptr)
        return invalid("TypedArray receiver is invalid");

    if (reference.name == "recycle" && reference.prototypeDescriptor == "()V") {
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "hasValue" && reference.prototypeDescriptor == "(I)Z" &&
        request.argumentWords.size() == 2) {
        result = {DexValueKind::Int32, 0};
        return core::Status::ok();
    }
    if (reference.name == "getIndexCount" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, 0};
        return core::Status::ok();
    }
    if (reference.name == "length" && reference.prototypeDescriptor == "()I") {
        uint32_t length = 0;
        auto status = arrayLength(typedArray->relatedHandle, length);
        if (!status) return status;
        result = {DexValueKind::Int32, length};
        return core::Status::ok();
    }
    const bool intDefault =
        (reference.name == "getResourceId" || reference.name == "getInt" ||
         reference.name == "getInteger" || reference.name == "getColor" ||
         reference.name == "getDimensionPixelSize" ||
         reference.name == "getLayoutDimension") &&
        reference.prototypeDescriptor == "(II)I" && request.argumentWords.size() == 3;
    if (intDefault) {
        result = {DexValueKind::Int32, request.argumentWords[2]};
        return core::Status::ok();
    }
    if (reference.name == "getBoolean" &&
        reference.prototypeDescriptor == "(IZ)Z" && request.argumentWords.size() == 3) {
        result = {DexValueKind::Int32, request.argumentWords[2] ? 1u : 0u};
        return core::Status::ok();
    }
    if ((reference.name == "getString" || reference.name == "getText") &&
        request.argumentWords.size() == 2) {
        result = {DexValueKind::ObjectReference, 0};
        return core::Status::ok();
    }
    if (reference.name == "getDrawable" &&
        reference.prototypeDescriptor == "(I)Landroid/graphics/drawable/Drawable;" &&
        request.argumentWords.size() == 2) {
        result = {DexValueKind::ObjectReference, 0};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
