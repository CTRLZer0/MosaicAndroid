#include "../../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaThreadLocalSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Ljava/lang/ThreadLocal;" || request.argumentWords.empty())
        return core::Status::ok();
    auto* local = mutableObject(request.argumentWords[0]);
    if (local == nullptr) return invalid("ThreadLocal receiver is invalid");
    handled = true;
    if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
        local->intValue = 0;
        local->relatedHandle = 0;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "set" && reference.prototypeDescriptor == "(Ljava/lang/Object;)V" &&
        request.argumentWords.size() == 2) {
        local->relatedHandle = request.argumentWords[1];
        local->intValue = 1;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "remove" && reference.prototypeDescriptor == "()V") {
        local->relatedHandle = 0;
        local->intValue = 0;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "get" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
        if (local->intValue == 0) {
            const LoadedDex* dex = nullptr;
            DexMethodDefinition method;
            std::string frameworkClass;
            auto status = resolveVirtualTarget(request.argumentWords[0], "initialValue", "()Ljava/lang/Object;",
                                               dex, method, frameworkClass);
            if (!status) return status;
            AndroidObjectHandle value = 0;
            if (dex != nullptr) {
                const DexRegister incoming[] = {request.argumentWords[0]};
                DexResult initial;
                status = executeDefinedMethodInternal(*dex, method, incoming, 0, initial);
                if (!status) return status;
                if (initial.kind != DexValueKind::ObjectReference)
                    return invalid("ThreadLocal.initialValue returned non-object");
                value = static_cast<AndroidObjectHandle>(initial.bits);
            }
            local = mutableObject(request.argumentWords[0]);
            if (local == nullptr) return invalid("ThreadLocal became invalid during initialization");
            local->relatedHandle = value;
            local->intValue = 1;
        }
        result = {DexValueKind::ObjectReference, local->relatedHandle};
        return core::Status::ok();
    }
    if (reference.name == "initialValue" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
        result = {DexValueKind::ObjectReference, 0};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
