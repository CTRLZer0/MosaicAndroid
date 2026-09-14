#include "../../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

namespace {
constexpr std::string_view kManager = "Landroid/app/FragmentManager;";
constexpr std::string_view kTransaction = "Landroid/app/FragmentTransaction;";
constexpr std::string_view kFragment = "Landroid/app/Fragment;";
constexpr std::string_view kManagerField = "android.app.Activity:fragmentManager";

core::Status stringObject(const AndroidExecutionContext& context,
                          AndroidObjectHandle handle, std::string& out) {
    const auto* value = context.object(handle);
    if (value == nullptr || value->kind != AndroidObjectKind::String)
        return core::Status::error(core::StatusCode::InvalidArgument,
                                   "Fragment tag must be a String");
    out = value->stringValue;
    return core::Status::ok();
}
}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidFragmentSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor == "Landroid/app/Activity;" &&
        reference.name == "getFragmentManager" &&
        reference.prototypeDescriptor == "()Landroid/app/FragmentManager;" &&
        request.argumentWords.size() == 1) {
        auto* activity = mutableObject(request.argumentWords[0]);
        if (activity == nullptr) return invalid("Activity.getFragmentManager receiver is invalid");
        AndroidObjectHandle manager = 0;
        if (auto found = activity->instanceFields.find(std::string(kManagerField));
            found != activity->instanceFields.end() &&
            found->second.kind == DexValueKind::ObjectReference) {
            manager = static_cast<AndroidObjectHandle>(found->second.bits);
        }
        if (manager == 0) {
            auto status = allocateObject(kManager, manager);
            if (!status) return status;
            auto* state = mutableObject(manager);
            if (state == nullptr) return invalid("FragmentManager allocation lost state");
            state->contextHandle = request.argumentWords[0];
            activity->instanceFields[std::string(kManagerField)] =
                {DexValueKind::ObjectReference, manager};
        }
        handled = true;
        result = {DexValueKind::ObjectReference, manager};
        return core::Status::ok();
    }
    if (reference.classDescriptor == kManager && !request.argumentWords.empty()) {
        auto* manager = mutableObject(request.argumentWords[0]);
        if (manager == nullptr) return invalid("FragmentManager receiver is invalid");
        if (reference.name == "findFragmentByTag" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;)Landroid/app/Fragment;" &&
            request.argumentWords.size() == 2) {
            std::string tag;
            auto status = stringObject(*this, request.argumentWords[1], tag);
            if (!status) return status;
            AndroidObjectHandle fragment = 0;
            if (auto found = manager->bundleValues.find(tag);
                found != manager->bundleValues.end() &&
                found->second.kind == DexValueKind::ObjectReference)
                fragment = static_cast<AndroidObjectHandle>(found->second.bits);
            handled = true;
            result = {DexValueKind::ObjectReference, fragment};
            return core::Status::ok();
        }
        if (reference.name == "beginTransaction" &&
            reference.prototypeDescriptor == "()Landroid/app/FragmentTransaction;") {
            AndroidObjectHandle transaction = 0;
            auto status = allocateObject(kTransaction, transaction);
            if (!status) return status;
            auto* state = mutableObject(transaction);
            if (state == nullptr) return invalid("FragmentTransaction allocation lost state");
            state->relatedHandle = request.argumentWords[0];
            handled = true;
            result = {DexValueKind::ObjectReference, transaction};
            return core::Status::ok();
        }
        if (reference.name == "executePendingTransactions" &&
            reference.prototypeDescriptor == "()Z") {
            bool changed = false;
            for (const auto transactionHandle : manager->objectList) {
                const auto* transaction = object(transactionHandle);
                if (transaction == nullptr || transaction->objectList.empty()) continue;
                const AndroidObjectHandle fragment = transaction->objectList.front();
                const std::string& tag = transaction->stringValue;
                if (tag.empty()) continue;
                manager->bundleValues[tag] = {DexValueKind::ObjectReference, fragment};
                changed = true;
            }
            manager->objectList.clear();
            handled = true;
            result = {DexValueKind::Int32, changed ? 1u : 0u};
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == kTransaction && !request.argumentWords.empty()) {
        auto* transaction = mutableObject(request.argumentWords[0]);
        if (transaction == nullptr) return invalid("FragmentTransaction receiver is invalid");
        if (reference.name == "add" &&
            reference.prototypeDescriptor == "(Landroid/app/Fragment;Ljava/lang/String;)Landroid/app/FragmentTransaction;" &&
            request.argumentWords.size() == 3) {
            if (request.argumentWords[1] == 0 || object(request.argumentWords[1]) == nullptr)
                return invalid("FragmentTransaction.add requires a Fragment");
            std::string tag;
            auto status = stringObject(*this, request.argumentWords[2], tag);
            if (!status) return status;
            transaction->objectList = {request.argumentWords[1]};
            transaction->stringValue = std::move(tag);
            handled = true;
            result = {DexValueKind::ObjectReference, request.argumentWords[0]};
            return core::Status::ok();
        }
        if (reference.name == "commit" && reference.prototypeDescriptor == "()I") {
            auto* manager = mutableObject(transaction->relatedHandle);
            if (manager == nullptr || manager->classDescriptor != kManager)
                return invalid("FragmentTransaction lost its FragmentManager");
            manager->objectList.push_back(request.argumentWords[0]);
            handled = true;
            result = {DexValueKind::Int32, static_cast<uint32_t>(manager->objectList.size())};
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == kFragment && reference.name == "<init>" &&
        reference.prototypeDescriptor == "()V") {
        handled = true;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    return core::Status::ok();
}

}  // namespace mosaic::android
