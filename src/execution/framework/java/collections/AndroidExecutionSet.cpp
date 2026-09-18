#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaSetSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (!(isJavaSetDescriptor(reference.classDescriptor) && !request.argumentWords.empty())) return core::Status::ok();
    handled = true;

        auto* set = mutableObject(request.argumentWords[0]);
        if (set == nullptr) return invalid("java.util.Set receiver is invalid");
        auto viewStatus = refreshJavaMapView(*set);
        if (!viewStatus) return viewStatus;
        const bool sorted = set->classDescriptor == "Ljava/util/TreeSet;";
        // TreeSet keeps its elements ordered by the comparator it was constructed with, or by
        // natural ordering when none was supplied; insertions therefore have to find the
        // position that preserves that order.
        constexpr std::string_view kComparatorField = "java.util.TreeSet:comparator";
        auto comparatorHandle = [&]() -> AndroidObjectHandle {
            const auto found = set->instanceFields.find(std::string(kComparatorField));
            return found == set->instanceFields.end() ? 0u
                                                      : static_cast<AndroidObjectHandle>(found->second.bits);
        };
        auto orderElements = [&](AndroidObjectHandle lhs, AndroidObjectHandle rhs,
                                 core::Status& failure) -> int32_t {
            int32_t order = 0;
            const AndroidObjectHandle comparator = comparatorHandle();
            auto status = comparator == 0 ? invokeNaturalCompare(lhs, rhs, order)
                                          : invokeComparatorCompare(comparator, lhs, rhs, order);
            if (!status) {
                failure = status;
                return 0;
            }
            return order;
        };
        auto insertSorted = [&](AndroidObjectHandle value) -> core::Status {
            core::Status failure;
            auto position = std::find_if(set->objectList.begin(), set->objectList.end(),
                                         [&](AndroidObjectHandle existing) {
                                             if (failure.code != core::StatusCode::Ok) return false;
                                             return orderElements(value, existing, failure) < 0;
                                         });
            if (failure.code != core::StatusCode::Ok) return failure;
            set->objectList.insert(position, value);
            return core::Status::ok();
        };

        if (reference.name == "<init>" && set->classDescriptor == "Ljava/util/TreeSet;") {
            set->objectList.clear();
            set->instanceFields.erase(std::string(kComparatorField));
            if ((reference.prototypeDescriptor == "(Ljava/util/Comparator;)V") &&
                request.argumentWords.size() == 2) {
                if (request.argumentWords[1] != 0 &&
                    object(request.argumentWords[1]) == nullptr)
                    return invalid("TreeSet comparator handle is invalid");
                set->instanceFields[std::string(kComparatorField)] = {DexValueKind::ObjectReference,
                                                                      request.argumentWords[1]};
            } else if ((reference.prototypeDescriptor == "(Ljava/util/Collection;)V" ||
                        reference.prototypeDescriptor == "(Ljava/util/SortedSet;)V" ||
                        reference.prototypeDescriptor == "(Ljava/util/NavigableSet;)V") &&
                       request.argumentWords.size() == 2) {
                const auto* source = object(request.argumentWords[1]);
                if (source == nullptr) return invalid("TreeSet source collection is invalid");
                for (const auto value : source->objectList) {
                    if (std::find(set->objectList.begin(), set->objectList.end(), value) !=
                        set->objectList.end())
                        continue;
                    auto status = insertSorted(value);
                    if (!status) return status;
                }
            } else if (reference.prototypeDescriptor != "()V") {
                handled = false;
                return core::Status::ok();
            }
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "comparator" &&
            reference.prototypeDescriptor == "()Ljava/util/Comparator;") {
            result = {DexValueKind::ObjectReference, comparatorHandle()};
            return core::Status::ok();
        }
        if (sorted && (reference.name == "first" || reference.name == "last" ||
                       reference.name == "pollFirst" || reference.name == "pollLast") &&
            reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            if (set->objectList.empty())
                return invalid("java.util.TreeSet access would throw NoSuchElementException");
            const bool takeFirst = reference.name == "first" || reference.name == "pollFirst";
            const AndroidObjectHandle value =
                takeFirst ? set->objectList.front() : set->objectList.back();
            if (reference.name == "pollFirst" || reference.name == "pollLast")
                set->objectList.erase(takeFirst ? set->objectList.begin()
                                                : std::prev(set->objectList.end()));
            result = {DexValueKind::ObjectReference, value};
            return core::Status::ok();
        }
        if (reference.name == "add" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            const auto found = std::find(set->objectList.begin(), set->objectList.end(), request.argumentWords[1]);
            const bool inserted = found == set->objectList.end();
            if (inserted) {
                if (sorted) {
                    auto status = insertSorted(request.argumentWords[1]);
                    if (!status) return status;
                } else {
                    set->objectList.push_back(request.argumentWords[1]);
                }
            }
            result.kind = DexValueKind::Int32;
            result.bits = inserted ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "remove" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            const auto found = std::find(set->objectList.begin(), set->objectList.end(), request.argumentWords[1]);
            const bool removed = found != set->objectList.end();
            if (removed) set->objectList.erase(found);
            result.kind = DexValueKind::Int32;
            result.bits = removed ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "contains" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            result.kind = DexValueKind::Int32;
            result.bits = std::find(set->objectList.begin(), set->objectList.end(), request.argumentWords[1]) !=
                          set->objectList.end() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = static_cast<uint32_t>(set->objectList.size());
            return core::Status::ok();
        }
        if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32;
            result.bits = set->objectList.empty() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            set->objectList.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "iterator" && reference.prototypeDescriptor == "()Ljava/util/Iterator;") {
            AndroidObjectHandle iterator = 0;
            auto status = allocateObject("Ljava/util/Iterator;", iterator);
            if (!status) return status;
            auto* state = mutableObject(iterator);
            state->iteratorOwner = request.argumentWords[0];
            state->iteratorIndex = 0;
            state->iteratorLastIndex = -1;
            result.kind = DexValueKind::ObjectReference;
            result.bits = iterator;
            return core::Status::ok();
        }
        if (reference.name == "addAll" &&
            reference.prototypeDescriptor == "(Ljava/util/Collection;)Z" &&
            request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr) return invalid("java.util.Set.addAll source is invalid");
            bool changed = false;
            for (const auto value : source->objectList) {
                if (std::find(set->objectList.begin(), set->objectList.end(), value) != set->objectList.end())
                    continue;
                if (sorted) {
                    auto insertStatus = insertSorted(value);
                    if (!insertStatus) return insertStatus;
                } else {
                    set->objectList.push_back(value);
                }
                changed = true;
            }
            result.kind = DexValueKind::Int32;
            result.bits = changed ? 1u : 0u;
            return core::Status::ok();
        }
        // Bulk membership operations complete the java.util.Set contract: set algebra used by
        // collection helpers maps directly onto these three.
        if ((reference.name == "containsAll" || reference.name == "removeAll" ||
             reference.name == "retainAll") &&
            reference.prototypeDescriptor == "(Ljava/util/Collection;)Z" &&
            request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr) return invalid("java.util.Set bulk operation source is invalid");
            auto contains = [&](AndroidObjectHandle value) {
                return std::find(set->objectList.begin(), set->objectList.end(), value) !=
                       set->objectList.end();
            };
            auto inSource = [&](AndroidObjectHandle value) {
                return std::find(source->objectList.begin(), source->objectList.end(), value) !=
                       source->objectList.end();
            };
            if (reference.name == "containsAll") {
                bool all = true;
                for (const auto value : source->objectList) {
                    if (contains(value)) continue;
                    all = false;
                    break;
                }
                result = {DexValueKind::Int32, all ? 1u : 0u};
                return core::Status::ok();
            }
            const size_t before = set->objectList.size();
            if (reference.name == "removeAll") {
                std::erase_if(set->objectList, [&](AndroidObjectHandle value) { return inSource(value); });
            } else {
                std::erase_if(set->objectList, [&](AndroidObjectHandle value) { return !inSource(value); });
            }
            result = {DexValueKind::Int32, set->objectList.size() != before ? 1u : 0u};
            return core::Status::ok();
        }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
