#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kObservable = "Landroid/database/Observable;";
constexpr std::string_view kObserversField =
    "Landroid/database/Observable;->mObservers:Ljava/util/ArrayList;";
}

core::Status AndroidExecutionContext::dispatchAndroidDatabaseSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kObservable || request.argumentWords.empty())
        return core::Status::ok();
    auto* observable = mutableObject(request.argumentWords[0]);
    if (observable == nullptr) return invalid("android.database.Observable receiver is invalid");
    handled = true;

    auto observers = [&]() -> AndroidObjectInfo* {
        const auto found = observable->instanceFields.find(std::string(kObserversField));
        if (found == observable->instanceFields.end() || found->second.bits == 0) return nullptr;
        return mutableObject(static_cast<AndroidObjectHandle>(found->second.bits));
    };
    if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
        AndroidObjectHandle listHandle = 0;
        auto status = allocateObject("Ljava/util/ArrayList;", listHandle);
        if (!status) return status;
        auto* list = mutableObject(listHandle);
        if (list == nullptr) return invalid("Observable observer list allocation lost state");
        list->objectList.clear();
        observable = mutableObject(request.argumentWords[0]);
        observable->instanceFields[std::string(kObserversField)] =
            {DexValueKind::ObjectReference, listHandle};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "registerObserver" || reference.name == "unregisterObserver") &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)V" && request.argumentWords.size() == 2) {
        auto* list = observers();
        if (list == nullptr) return invalid("Observable has no initialized observer list");
        const AndroidObjectHandle observer = request.argumentWords[1];
        if (observer == 0 || object(observer) == nullptr)
            return invalid("Observable observer is null or invalid");
        if (reference.name == "registerObserver") {
            if (std::find(list->objectList.begin(), list->objectList.end(), observer) == list->objectList.end())
                list->objectList.push_back(observer);
        } else {
            std::erase(list->objectList, observer);
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "unregisterAll" && reference.prototypeDescriptor == "()V") {
        auto* list = observers();
        if (list == nullptr) return invalid("Observable has no initialized observer list");
        list->objectList.clear();
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
