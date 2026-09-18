#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kOverScroller = "Landroid/widget/OverScroller;";
constexpr std::string_view kScroller = "Landroid/widget/Scroller;";
constexpr std::string_view kFilter = "Landroid/widget/Filter;";
constexpr std::string_view kFilterResults = "Landroid/widget/Filter$FilterResults;";
std::string field(std::string_view name) {
    return std::string(kOverScroller) + ":" + std::string(name);
}
int32_t getInt(const AndroidObjectInfo& object, std::string_view name) {
    const auto it = object.instanceFields.find(field(name));
    return it == object.instanceFields.end() ? 0 : static_cast<int32_t>(it->second.bits);
}
void setInt(AndroidObjectInfo& object, std::string_view name, int32_t value) {
    object.instanceFields[field(name)] = {DexValueKind::Int32, static_cast<uint32_t>(value)};
}
}

core::Status AndroidExecutionContext::dispatchAndroidWidgetSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;

    if (reference.classDescriptor == kFilterResults) {
        if (reference.name != "<init>" || reference.prototypeDescriptor != "()V" ||
            request.argumentWords.size() != 1)
            return core::Status::ok();
        auto* results = mutableObject(request.argumentWords[0]);
        if (results == nullptr) return invalid("FilterResults constructor receiver is invalid");
        results->instanceFields[std::string(kFilterResults) + "->count:I"] = {DexValueKind::Int32, 0};
        results->instanceFields[std::string(kFilterResults) + "->values:Ljava/lang/Object;"] =
            {DexValueKind::ObjectReference, 0};
        result.kind = DexValueKind::Void;
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor == kFilter) {
        if (request.argumentWords.empty()) return invalid("Filter receiver is missing");
        auto* filter = mutableObject(request.argumentWords[0]);
        if (filter == nullptr) return invalid("Filter receiver is invalid");
        handled = true;
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V" &&
            request.argumentWords.size() == 1) {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        const bool simpleFilter = reference.name == "filter" &&
            reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)V" &&
            request.argumentWords.size() == 2;
        const bool listenerFilter = reference.name == "filter" &&
            reference.prototypeDescriptor ==
                "(Ljava/lang/CharSequence;Landroid/widget/Filter$FilterListener;)V" &&
            request.argumentWords.size() == 3;
        if (simpleFilter || listenerFilter) {
            const AndroidObjectHandle receiver = request.argumentWords[0];
            const AndroidObjectHandle constraint = request.argumentWords[1];
            const LoadedDex* targetDex = nullptr;
            DexMethodDefinition targetMethod;
            std::string frameworkClass;
            auto status = resolveVirtualTarget(receiver, "performFiltering",
                "(Ljava/lang/CharSequence;)Landroid/widget/Filter$FilterResults;",
                targetDex, targetMethod, frameworkClass);
            if (!status) return status;
            if (targetDex == nullptr)
                return unsupported("Filter subclass does not implement performFiltering");
            const DexRegister filteringArgs[] = {receiver, constraint};
            DexResult filteringResult;
            status = executeDefinedMethodInternal(*targetDex, targetMethod, filteringArgs, 0, filteringResult);
            if (!status) return status;
            if (filteringResult.kind != DexValueKind::ObjectReference)
                return invalid("Filter.performFiltering returned a non-object result");
            const AndroidObjectHandle results = static_cast<AndroidObjectHandle>(filteringResult.bits);
            if (results != 0 && object(results) == nullptr)
                return invalid("Filter.performFiltering returned an invalid FilterResults handle");

            targetDex = nullptr;
            targetMethod = {};
            frameworkClass.clear();
            status = resolveVirtualTarget(receiver, "publishResults",
                "(Ljava/lang/CharSequence;Landroid/widget/Filter$FilterResults;)V",
                targetDex, targetMethod, frameworkClass);
            if (!status) return status;
            if (targetDex == nullptr)
                return unsupported("Filter subclass does not implement publishResults");
            const DexRegister publishArgs[] = {receiver, constraint, results};
            DexResult publishResult;
            status = executeDefinedMethodInternal(*targetDex, targetMethod, publishArgs, 0, publishResult);
            if (!status) return status;
            if (publishResult.kind != DexValueKind::Void)
                return invalid("Filter.publishResults returned a non-void value");

            if (listenerFilter && request.argumentWords[2] != 0) {
                int32_t count = 0;
                if (const auto* state = object(results); state != nullptr) {
                    for (const auto& [key, value] : state->instanceFields) {
                        if (key.ends_with("->count:I")) {
                            count = static_cast<int32_t>(value.bits);
                            break;
                        }
                    }
                }
                const AndroidObjectHandle listener = request.argumentWords[2];
                targetDex = nullptr;
                targetMethod = {};
                frameworkClass.clear();
                status = resolveVirtualTarget(listener, "onFilterComplete", "(I)V",
                                              targetDex, targetMethod, frameworkClass);
                if (!status) return status;
                if (targetDex != nullptr) {
                    const DexRegister listenerArgs[] = {listener, static_cast<uint32_t>(count)};
                    DexResult listenerResult;
                    status = executeDefinedMethodInternal(*targetDex, targetMethod,
                                                          listenerArgs, 0, listenerResult);
                    if (!status) return status;
                }
            }
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if ((reference.classDescriptor != kOverScroller && reference.classDescriptor != kScroller) ||
        request.argumentWords.empty())
        return core::Status::ok();
    auto* scroller = mutableObject(request.argumentWords[0]);
    if (scroller == nullptr) return invalid("Scroller receiver is invalid");
    handled = true;

    if (reference.name == "<init>" &&
        (reference.prototypeDescriptor == "(Landroid/content/Context;)V" ||
         reference.prototypeDescriptor ==
             "(Landroid/content/Context;Landroid/view/animation/Interpolator;)V")) {
        if (request.argumentWords.size() < 2 || object(request.argumentWords[1]) == nullptr)
            return invalid("OverScroller requires a valid Context");
        scroller->contextHandle = request.argumentWords[1];
        scroller->relatedHandle = request.argumentWords.size() > 2 ? request.argumentWords[2] : 0;
        for (auto name : {"startX","startY","currX","currY","finalX","finalY","duration","velocity"})
            setInt(*scroller, name, 0);
        setInt(*scroller, "finished", 1);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "isFinished" && reference.prototypeDescriptor == "()Z") {
        result = {DexValueKind::Int32, getInt(*scroller, "finished") != 0 ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "forceFinished" && reference.prototypeDescriptor == "(Z)V" &&
        request.argumentWords.size() == 2) {
        setInt(*scroller, "finished", request.argumentWords[1] != 0 ? 1 : 0);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "abortAnimation" && reference.prototypeDescriptor == "()V") {
        setInt(*scroller, "currX", getInt(*scroller, "finalX"));
        setInt(*scroller, "currY", getInt(*scroller, "finalY"));
        setInt(*scroller, "finished", 1);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "getCurrX" || reference.name == "getCurrY" ||
         reference.name == "getFinalX" || reference.name == "getFinalY" ||
         reference.name == "getStartX" || reference.name == "getStartY" ||
         reference.name == "timePassed") && reference.prototypeDescriptor == "()I") {
        std::string_view key;
        if (reference.name == "getCurrX") key = "currX";
        else if (reference.name == "getCurrY") key = "currY";
        else if (reference.name == "getFinalX") key = "finalX";
        else if (reference.name == "getFinalY") key = "finalY";
        else if (reference.name == "getStartX") key = "startX";
        else if (reference.name == "getStartY") key = "startY";
        else key = "duration";
        result = {DexValueKind::Int32, static_cast<uint32_t>(getInt(*scroller, key))};
        return core::Status::ok();
    }
    if (reference.name == "getCurrVelocity" && reference.prototypeDescriptor == "()F") {
        result = {DexValueKind::Int32,
                  std::bit_cast<uint32_t>(static_cast<float>(std::abs(getInt(*scroller, "velocity"))))};
        return core::Status::ok();
    }
    if (reference.name == "startScroll" &&
        (reference.prototypeDescriptor == "(IIII)V" ||
         reference.prototypeDescriptor == "(IIIII)V") &&
        (request.argumentWords.size() == 5 || request.argumentWords.size() == 6)) {
        const int32_t startX = static_cast<int32_t>(request.argumentWords[1]);
        const int32_t startY = static_cast<int32_t>(request.argumentWords[2]);
        const int32_t dx = static_cast<int32_t>(request.argumentWords[3]);
        const int32_t dy = static_cast<int32_t>(request.argumentWords[4]);
        setInt(*scroller, "startX", startX); setInt(*scroller, "startY", startY);
        setInt(*scroller, "currX", startX); setInt(*scroller, "currY", startY);
        setInt(*scroller, "finalX", startX + dx); setInt(*scroller, "finalY", startY + dy);
        setInt(*scroller, "duration", request.argumentWords.size() == 6
            ? static_cast<int32_t>(request.argumentWords[5]) : 250);
        setInt(*scroller, "finished", 0);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    const bool fling8 = reference.name == "fling" &&
        reference.prototypeDescriptor == "(IIIIIIII)V" && request.argumentWords.size() == 9;
    const bool fling10 = reference.name == "fling" &&
        reference.prototypeDescriptor == "(IIIIIIIIII)V" && request.argumentWords.size() == 11;
    if (fling8 || fling10) {
        const int32_t startX = static_cast<int32_t>(request.argumentWords[1]);
        const int32_t startY = static_cast<int32_t>(request.argumentWords[2]);
        const int32_t velocityX = static_cast<int32_t>(request.argumentWords[3]);
        const int32_t velocityY = static_cast<int32_t>(request.argumentWords[4]);
        const int32_t minX = static_cast<int32_t>(request.argumentWords[5]);
        const int32_t maxX = static_cast<int32_t>(request.argumentWords[6]);
        const int32_t minY = static_cast<int32_t>(request.argumentWords[7]);
        const int32_t maxY = static_cast<int32_t>(request.argumentWords[8]);
        const int64_t projectedX = static_cast<int64_t>(startX) + velocityX / 4;
        const int64_t projectedY = static_cast<int64_t>(startY) + velocityY / 4;
        setInt(*scroller, "startX", startX); setInt(*scroller, "startY", startY);
        setInt(*scroller, "currX", startX); setInt(*scroller, "currY", startY);
        setInt(*scroller, "finalX", static_cast<int32_t>(std::clamp<int64_t>(projectedX, minX, maxX)));
        setInt(*scroller, "finalY", static_cast<int32_t>(std::clamp<int64_t>(projectedY, minY, maxY)));
        setInt(*scroller, "velocity", std::max(std::abs(velocityX), std::abs(velocityY)));
        setInt(*scroller, "finished", 0);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "computeScrollOffset" && reference.prototypeDescriptor == "()Z") {
        if (getInt(*scroller, "finished") != 0) {
            result = {DexValueKind::Int32, 0};
            return core::Status::ok();
        }
        setInt(*scroller, "currX", getInt(*scroller, "finalX"));
        setInt(*scroller, "currY", getInt(*scroller, "finalY"));
        setInt(*scroller, "finished", 1);
        result = {DexValueKind::Int32, 1};
        return core::Status::ok();
    }
    if (reference.name == "setFriction" && reference.prototypeDescriptor == "(F)V") {
        scroller->instanceFields[field("friction")] = {DexValueKind::Int32, request.argumentWords[1]};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
