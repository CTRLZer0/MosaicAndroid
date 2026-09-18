/* MosaicAndroid execution: java.util collection semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::invokeComparatorCompare(AndroidObjectHandle comparator,
                                                             AndroidObjectHandle lhs,
                                                             AndroidObjectHandle rhs,
                                                             int32_t& out) {
    const LoadedDex* dex = nullptr;
    DexMethodDefinition method;
    std::string frameworkClass;
    auto status = resolveVirtualTarget(comparator, "compare",
                                       "(Ljava/lang/Object;Ljava/lang/Object;)I", dex, method,
                                       frameworkClass);
    if (!status) return status;
    DexResult comparison;
    if (dex != nullptr) {
        const DexRegister words[] = {comparator, lhs, rhs};
        status = executeDefinedMethodInternal(*dex, method, words, 0, comparison);
    } else {
        DexMethodReference proxy;
        proxy.classDescriptor = frameworkClass;
        proxy.name = "compare";
        proxy.prototypeDescriptor = "(Ljava/lang/Object;Ljava/lang/Object;)I";
        const DexRegister words[] = {comparator, lhs, rhs};
        const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
        status = dispatchFramework(proxy, proxyRequest, comparison);
    }
    if (!status) return status;
    if (comparison.kind != DexValueKind::Int32)
        return invalid("java.util.Comparator.compare returned a non-int value");
    out = static_cast<int32_t>(comparison.bits);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::invokeNaturalCompare(AndroidObjectHandle lhs,
                                                           AndroidObjectHandle rhs,
                                                           int32_t& out) {
    const LoadedDex* dex = nullptr;
    DexMethodDefinition method;
    std::string frameworkClass;
    auto status = resolveVirtualTarget(lhs, "compareTo", "(Ljava/lang/Object;)I", dex, method,
                                       frameworkClass);
    if (!status) return status;
    DexResult comparison;
    if (dex != nullptr) {
        const DexRegister words[] = {lhs, rhs};
        status = executeDefinedMethodInternal(*dex, method, words, 0, comparison);
    } else {
        DexMethodReference proxy;
        proxy.classDescriptor = frameworkClass;
        proxy.name = "compareTo";
        proxy.prototypeDescriptor = "(Ljava/lang/Object;)I";
        const DexRegister words[] = {lhs, rhs};
        const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
        status = dispatchFramework(proxy, proxyRequest, comparison);
    }
    if (!status) return status;
    if (comparison.kind != DexValueKind::Int32)
        return invalid("java.lang.Comparable.compareTo returned a non-int value");
    out = static_cast<int32_t>(comparison.bits);
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchJavaCollectionSemantics(
    const DexMethodReference& declared, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    // Collection calls dispatch virtually: the reference may name an abstract library type
    // (java.util.AbstractCollection.addAll) while the receiver is the concrete collection
    // that owns the state. Key the semantics on the receiver whenever it is a collection
    // Mosaic models, so inherited implementations resolve the way they do on ART. Static
    // entry points such as Collections.synchronizedMap carry no receiver, so their first
    // argument must not be mistaken for one.
    DexMethodReference effective = declared;
    if (request.kind != DexInvokeKind::Static && !request.argumentWords.empty()) {
        const auto* receiver = object(request.argumentWords[0]);
        if (receiver != nullptr &&
            isJavaCollectionSemanticDescriptor(receiver->classDescriptor) &&
            !isJavaCollectionSemanticDescriptor(declared.classDescriptor))
            effective.classDescriptor = receiver->classDescriptor;
    }
    const DexMethodReference& reference = effective;
    // Ordering goes through the shared comparator helpers so java.util.Comparator and
    // java.lang.Comparable implementations behave identically for sort, TreeSet and TreeMap.
    auto compareValues = [&](AndroidObjectHandle comparator, AndroidObjectHandle lhs,
                             AndroidObjectHandle rhs, core::Status& failure) -> int32_t {
        int32_t order = 0;
        auto status = invokeComparatorCompare(comparator, lhs, rhs, order);
        if (!status) {
            failure = status;
            return 0;
        }
        return order;
    };
    auto naturalOrder = [&](AndroidObjectHandle lhs, AndroidObjectHandle rhs,
                            core::Status& failure) -> int32_t {
        int32_t order = 0;
        auto status = invokeNaturalCompare(lhs, rhs, order);
        if (!status) {
            failure = status;
            return 0;
        }
        return order;
    };
    auto sortList = [&](AndroidObjectHandle listHandle, AndroidObjectHandle comparator,
                        bool natural, std::string_view callerDescription) -> core::Status {
        auto* list = mutableObject(listHandle);
        if (list == nullptr) return invalid("java.util sort receiver is invalid");
        core::Status failure;
        // Java's List.sort/Collections.sort are stable (TimSort), so preserve element order
        // for equal elements instead of using the median-of-three quicksort of std::sort.
        std::stable_sort(list->objectList.begin(), list->objectList.end(),
                         [&](AndroidObjectHandle lhs, AndroidObjectHandle rhs) {
                             if (failure.code != core::StatusCode::Ok) return false;
                             const int32_t order = natural
                                 ? naturalOrder(lhs, rhs, failure)
                                 : compareValues(comparator, lhs, rhs, failure);
                             if (failure.code != core::StatusCode::Ok) return false;
                             return order < 0;
                         });
        if (failure.code == core::StatusCode::Ok) return core::Status::ok();
        // A comparator failure aborts the sort; the guest observes the exception it raised
        // rather than a partially ordered collection reported as success. Name the
        // comparator class, because the failing frame usually sits inside guest DEX.
        std::string detail(callerDescription);
        if (natural) {
            detail += " could not order the elements";
        } else {
            const auto* comparatorInfo = object(comparator);
            detail += " comparator ";
            detail += comparatorInfo == nullptr
                          ? "<invalid>"
                          : binaryClassName(comparatorInfo->classDescriptor);
        }
        detail += " failed: ";
        detail += failure.message.empty() ? "(no message)" : failure.message;
        return core::Status::error(failure.code, std::move(detail));
    };
    auto status = dispatchJavaSetSemantics(reference, request, result, handled);
    if (!status || handled) return status;
    status = dispatchJavaDequeSemantics(reference, request, result, handled);
    if (!status || handled) return status;
    status = dispatchJavaIteratorSemantics(reference, request, result, handled);
    if (!status || handled) return status;
    if (!(reference.classDescriptor == "Ljava/util/Collections;" ||
          reference.classDescriptor == "Ljava/util/Arrays;" ||
          isJavaMapDescriptor(reference.classDescriptor) ||
          isJavaListDescriptor(reference.classDescriptor) ||
          reference.classDescriptor == "Ljava/util/Map$Entry;"))
        return core::Status::ok();
    handled = true;

    if (reference.classDescriptor == "Ljava/util/Arrays;" &&
        reference.name == "asList" &&
        reference.prototypeDescriptor == "([Ljava/lang/Object;)Ljava/util/List;" &&
        request.argumentWords.size() == 1) {
        const auto* array = object(request.argumentWords[0]);
        if (array == nullptr || array->kind != AndroidObjectKind::ObjectArray)
            return invalid("Arrays.asList requires an Object[]");
        AndroidObjectHandle listHandle = 0;
        auto status = allocateObject("Ljava/util/Arrays$ArrayList;", listHandle);
        if (!status) return status;
        auto* list = mutableObject(listHandle);
        if (list == nullptr) return invalid("Arrays.asList allocation lost state");
        list->relatedHandle = request.argumentWords[0];
        list->objectList.reserve(array->arrayElements.size());
        for (const auto& element : array->arrayElements) {
            if (element.kind != DexValueKind::ObjectReference)
                return invalid("Arrays.asList Object[] contains a non-object slot");
            list->objectList.push_back(static_cast<AndroidObjectHandle>(element.bits));
        }
        result = {DexValueKind::ObjectReference, listHandle};
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Ljava/util/Collections;" && request.argumentWords.empty()) {
        const char* descriptor = nullptr;
        if (reference.name == "emptyList" && reference.prototypeDescriptor == "()Ljava/util/List;")
            descriptor = "Ljava/util/List;";
        else if (reference.name == "emptySet" && reference.prototypeDescriptor == "()Ljava/util/Set;")
            descriptor = "Ljava/util/Set;";
        else if (reference.name == "emptyMap" && reference.prototypeDescriptor == "()Ljava/util/Map;")
            descriptor = "Ljava/util/HashMap;";
        if (descriptor != nullptr) {
            AndroidObjectHandle handle = 0;
            auto status = allocateObject(descriptor, handle);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, handle};
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/util/Collections;" &&
        (reference.name == "singleton" || reference.name == "singletonList") &&
        request.argumentWords.size() == 1) {
        const bool set = reference.name == "singleton" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/util/Set;";
        const bool list = reference.name == "singletonList" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/util/List;";
        if (set || list) {
            AndroidObjectHandle handle = 0;
            auto status = allocateObject(set ? "Ljava/util/Set;" : "Ljava/util/List;", handle);
            if (!status) return status;
            auto* collection = mutableObject(handle);
            if (collection == nullptr) return invalid("Collections singleton allocation lost state");
            collection->objectList = {request.argumentWords[0]};
            result = {DexValueKind::ObjectReference, handle};
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/util/Collections;" &&
        reference.name == "unmodifiableList" &&
        reference.prototypeDescriptor == "(Ljava/util/List;)Ljava/util/List;" &&
        request.argumentWords.size() == 1) {
        const auto* source = object(request.argumentWords[0]);
        if (source == nullptr || !isJavaListDescriptor(source->classDescriptor))
            return invalid("Collections.unmodifiableList requires a valid List");
        AndroidObjectHandle wrapper = 0;
        auto status = allocateObject("Ljava/util/Collections$UnmodifiableList;", wrapper);
        if (!status) return status;
        auto* proxy = mutableObject(wrapper);
        if (proxy == nullptr) return invalid("unmodifiableList wrapper allocation lost state");
        proxy->relatedHandle = request.argumentWords[0];
        proxy->objectList = source->objectList;
        result = {DexValueKind::ObjectReference, wrapper};
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Ljava/util/Collections;" &&
        reference.name == "synchronizedMap" &&
        reference.prototypeDescriptor == "(Ljava/util/Map;)Ljava/util/Map;" &&
        request.argumentWords.size() == 1) {
        const auto* source = object(request.argumentWords[0]);
        if (source == nullptr || !isJavaMapDescriptor(source->classDescriptor))
            return invalid("Collections.synchronizedMap requires a valid Map");
        AndroidObjectHandle wrapper = 0;
        auto status = allocateObject("Ljava/util/Collections$SynchronizedMap;", wrapper);
        if (!status) return status;
        auto* proxy = mutableObject(wrapper);
        if (proxy == nullptr) return invalid("synchronizedMap wrapper allocation lost state");
        proxy->relatedHandle = request.argumentWords[0];
        result.kind = DexValueKind::ObjectReference;
        result.bits = wrapper;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Ljava/util/Collections;" &&
        reference.name == "sort" && reference.prototypeDescriptor == "(Ljava/util/List;)V" &&
        request.argumentWords.size() == 1) {
        const auto* source = object(request.argumentWords[0]);
        if (source == nullptr || !isJavaListDescriptor(source->classDescriptor))
            return invalid("Collections.sort requires a List");
        auto status = sortList(request.argumentWords[0], 0, true, "Collections.sort");
        if (!status) return status;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Ljava/util/Collections;" &&
        reference.name == "sort" &&
        reference.prototypeDescriptor == "(Ljava/util/List;Ljava/util/Comparator;)V" &&
        request.argumentWords.size() == 2) {
        const auto* source = object(request.argumentWords[0]);
        const auto* comparator = object(request.argumentWords[1]);
        if (source == nullptr || !isJavaListDescriptor(source->classDescriptor))
            return invalid("Collections.sort requires a List");
        if (comparator == nullptr) return invalid("Collections.sort requires a Comparator");
        auto status = sortList(request.argumentWords[0], request.argumentWords[1], false,
                               "Collections.sort");
        if (!status) return status;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (isJavaMapDescriptor(reference.classDescriptor) && !request.argumentWords.empty()) {
        auto* receiverMap = mutableObject(request.argumentWords[0]);
        if (receiverMap == nullptr) return invalid("java.util.Map receiver is invalid");
        AndroidObjectHandle mapHandle = request.argumentWords[0];
        if (receiverMap->classDescriptor == "Ljava/util/Collections$SynchronizedMap;") {
            mapHandle = receiverMap->relatedHandle;
            if (mapHandle == 0) return invalid("synchronizedMap wrapper lost backing Map");
        }
        auto* map = mutableObject(mapHandle);
        if (map == nullptr || !isJavaMapDescriptor(map->classDescriptor))
            return invalid("java.util.Map backing storage is invalid");
        if (reference.name == "put" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;" &&
            request.argumentWords.size() == 3) {
            const AndroidObjectHandle key = request.argumentWords[1];
            const AndroidObjectHandle value = request.argumentWords[2];
            AndroidObjectHandle previous = 0;
            const auto found = map->objectMap.find(key);
            if (found != map->objectMap.end()) previous = found->second;
            else map->objectList.push_back(key);
            map->objectMap[key] = value;
            if (map->mapAccessOrder && found != map->objectMap.end()) {
                const auto order = std::find(map->objectList.begin(), map->objectList.end(), key);
                if (order != map->objectList.end()) {
                    map->objectList.erase(order);
                    map->objectList.push_back(key);
                }
            }
            result.kind = DexValueKind::ObjectReference;
            result.bits = previous;
            return core::Status::ok();
        }
        if ((reference.name == "get" || reference.name == "remove") &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/Object;" &&
            request.argumentWords.size() == 2) {
            const AndroidObjectHandle key = request.argumentWords[1];
            AndroidObjectHandle value = 0;
            if (auto found = map->objectMap.find(key); found != map->objectMap.end()) {
                value = found->second;
                if (reference.name == "remove") {
                    map->objectMap.erase(found);
                    const auto order = std::find(map->objectList.begin(), map->objectList.end(), key);
                    if (order != map->objectList.end()) map->objectList.erase(order);
                } else if (map->mapAccessOrder) {
                    const auto order = std::find(map->objectList.begin(), map->objectList.end(), key);
                    if (order != map->objectList.end()) {
                        map->objectList.erase(order);
                        map->objectList.push_back(key);
                    }
                }
            }
            result.kind = DexValueKind::ObjectReference;
            result.bits = value;
            return core::Status::ok();
        }
        if (reference.name == "containsKey" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            result.kind = DexValueKind::Int32;
            result.bits = map->objectMap.contains(request.argumentWords[1]) ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = static_cast<uint32_t>(map->objectMap.size());
            return core::Status::ok();
        }
        if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32;
            result.bits = map->objectMap.empty() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            map->objectMap.clear();
            map->objectList.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "putAll" &&
            reference.prototypeDescriptor == "(Ljava/util/Map;)V" &&
            request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr) return invalid("java.util.Map.putAll source is invalid");
            auto insert = [&](AndroidObjectHandle key, AndroidObjectHandle value) {
                if (!map->objectMap.contains(key)) map->objectList.push_back(key);
                map->objectMap[key] = value;
            };
            for (const auto key : source->objectList) {
                if (auto found = source->objectMap.find(key); found != source->objectMap.end())
                    insert(key, found->second);
            }
            for (const auto& [key, value] : source->objectMap)
                if (std::find(source->objectList.begin(), source->objectList.end(), key) == source->objectList.end())
                    insert(key, value);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.name == "values" &&
             reference.prototypeDescriptor == "()Ljava/util/Collection;") ||
            (reference.name == "keySet" &&
             reference.prototypeDescriptor == "()Ljava/util/Set;")) {
            const bool keys = reference.name == "keySet";
            AndroidObjectHandle viewHandle = 0;
            auto status = allocateObject(keys ? "Ljava/util/Set;" : "Ljava/util/Collection;", viewHandle);
            if (!status) return status;
            auto* view = mutableObject(viewHandle);
            if (view == nullptr) return invalid("Map view allocation lost state");
            view->relatedHandle = mapHandle;
            view->stringValue = keys ? "map-keys" : "map-values";
            status = refreshJavaMapView(*view);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, viewHandle};
            return core::Status::ok();
        }
        if (reference.name == "entrySet" &&
            reference.prototypeDescriptor == "()Ljava/util/Set;") {
            AndroidObjectHandle setHandle = 0;
            auto status = allocateObject("Ljava/util/Set;", setHandle);
            if (!status) return status;
            auto* set = mutableObject(setHandle);
            if (set == nullptr) return invalid("Map.entrySet allocation lost state");
            set->relatedHandle = mapHandle;
            set->objectList.reserve(map->objectMap.size());
            auto appendEntry = [&](AndroidObjectHandle key, AndroidObjectHandle value) -> core::Status {
                AndroidObjectHandle entryHandle = 0;
                auto entryStatus = allocateObject("Ljava/util/Map$Entry;", entryHandle);
                if (!entryStatus) return entryStatus;
                auto* entry = mutableObject(entryHandle);
                if (entry == nullptr) return invalid("Map.Entry allocation lost state");
                entry->relatedHandle = mapHandle;
                entry->objectList = {key, value};
                set->objectList.push_back(entryHandle);
                return core::Status::ok();
            };
            for (const auto key : map->objectList) {
                if (auto found = map->objectMap.find(key); found != map->objectMap.end()) {
                    status = appendEntry(key, found->second);
                    if (!status) return status;
                }
            }
            for (const auto& [key, value] : map->objectMap) {
                if (std::find(map->objectList.begin(), map->objectList.end(), key) != map->objectList.end()) continue;
                status = appendEntry(key, value);
                if (!status) return status;
            }
            result.kind = DexValueKind::ObjectReference;
            result.bits = setHandle;
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/util/Map$Entry;" && !request.argumentWords.empty()) {
        auto* entry = mutableObject(request.argumentWords[0]);
        if (entry == nullptr || entry->objectList.size() < 2)
            return invalid("java.util.Map.Entry receiver is invalid");
        if (reference.name == "getKey" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            result.kind = DexValueKind::ObjectReference;
            result.bits = entry->objectList[0];
            return core::Status::ok();
        }
        if (reference.name == "getValue" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            result.kind = DexValueKind::ObjectReference;
            result.bits = entry->objectList[1];
            return core::Status::ok();
        }
        if (reference.name == "setValue" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/Object;" &&
            request.argumentWords.size() == 2) {
            const auto previous = entry->objectList[1];
            entry->objectList[1] = request.argumentWords[1];
            if (auto* owner = mutableObject(entry->relatedHandle); owner != nullptr)
                owner->objectMap[entry->objectList[0]] = request.argumentWords[1];
            result.kind = DexValueKind::ObjectReference;
            result.bits = previous;
            return core::Status::ok();
        }
    }

    if (isJavaListDescriptor(reference.classDescriptor) && !request.argumentWords.empty()) {
        auto* list = mutableObject(request.argumentWords[0]);
        if (list == nullptr) return invalid("java.util.List receiver is invalid");
        const bool arraysBacked = list->classDescriptor == "Ljava/util/Arrays$ArrayList;";
        if (arraysBacked) {
            const auto* backing = object(list->relatedHandle);
            if (backing == nullptr || backing->kind != AndroidObjectKind::ObjectArray)
                return invalid("Arrays.asList wrapper lost backing Object[]");
            list->objectList.clear();
            list->objectList.reserve(backing->arrayElements.size());
            for (const auto& element : backing->arrayElements) {
                if (element.kind != DexValueKind::ObjectReference)
                    return invalid("Arrays.asList backing array contains a non-object slot");
                list->objectList.push_back(static_cast<AndroidObjectHandle>(element.bits));
            }
        }
        const bool unmodifiable = list->classDescriptor == "Ljava/util/Collections$UnmodifiableList;";
        if (unmodifiable) {
            const auto* backing = object(list->relatedHandle);
            if (backing == nullptr || !isJavaListDescriptor(backing->classDescriptor))
                return invalid("unmodifiableList wrapper lost backing List");
            list->objectList = backing->objectList;
        }
        auto viewStatus = refreshJavaMapView(*list);
        if (!viewStatus) return viewStatus;
        if (reference.name == "sort" &&
            reference.prototypeDescriptor == "(Ljava/util/Comparator;)V" &&
            request.argumentWords.size() == 2) {
            if (unmodifiable)
                return unsupported("java.util.Collections.unmodifiableList rejects mutation");
            // List.sort(null) sorts by natural ordering, exactly like Collections.sort(List).
            const bool natural = request.argumentWords[1] == 0;
            if (!natural && object(request.argumentWords[1]) == nullptr)
                return invalid("List.sort requires a Comparator");
            const AndroidObjectHandle listHandle = request.argumentWords[0];
            auto sortStatus = sortList(listHandle, request.argumentWords[1], natural, "List.sort");
            if (!sortStatus) return sortStatus;
            if (arraysBacked) {
                // Arrays.asList is a view over the caller's array, so the sorted order has to
                // reach that array for the guest to observe it.
                auto* backing = mutableObject(list->relatedHandle);
                if (backing == nullptr) return invalid("Arrays.asList backing array became invalid");
                if (backing->arrayElements.size() != list->objectList.size())
                    return invalid("Arrays.asList backing array size changed during sorting");
                for (size_t index = 0; index < list->objectList.size(); ++index)
                    backing->arrayElements[index] = {DexValueKind::ObjectReference,
                                                     list->objectList[index]};
            }
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        const bool mutator = reference.name == "add" || reference.name == "set" ||
                             reference.name == "remove" || reference.name == "clear" ||
                             reference.name == "addAll" || reference.name == "removeAll" ||
                             reference.name == "retainAll" || reference.name == "sort";
        if (unmodifiable && mutator)
            return unsupported("java.util.Collections.unmodifiableList rejects mutation");
        if (arraysBacked && mutator && reference.name != "set")
            return unsupported("java.util.Arrays.asList is fixed-size");
        auto validIndex = [&](uint32_t index) { return index < list->objectList.size(); };
        auto validAddIndex = [&](uint32_t index) { return index <= list->objectList.size(); };

        if (reference.classDescriptor == "Ljava/util/Stack;") {
            if (reference.name == "push" &&
                reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/Object;" &&
                request.argumentWords.size() == 2) {
                list->objectList.push_back(request.argumentWords[1]);
                result = {DexValueKind::ObjectReference, request.argumentWords[1]};
                return core::Status::ok();
            }
            if ((reference.name == "pop" || reference.name == "peek") &&
                reference.prototypeDescriptor == "()Ljava/lang/Object;" &&
                request.argumentWords.size() == 1) {
                if (list->objectList.empty())
                    return invalid("java.util.Stack access would throw EmptyStackException");
                const AndroidObjectHandle value = list->objectList.back();
                if (reference.name == "pop") list->objectList.pop_back();
                result = {DexValueKind::ObjectReference, value};
                return core::Status::ok();
            }
            if (reference.name == "empty" && reference.prototypeDescriptor == "()Z" &&
                request.argumentWords.size() == 1) {
                result = {DexValueKind::Int32, list->objectList.empty() ? 1u : 0u};
                return core::Status::ok();
            }
            if (reference.name == "search" &&
                reference.prototypeDescriptor == "(Ljava/lang/Object;)I" &&
                request.argumentWords.size() == 2) {
                int32_t distance = -1;
                for (size_t index = list->objectList.size(); index > 0; --index) {
                    if (list->objectList[index - 1] == request.argumentWords[1]) {
                        distance = static_cast<int32_t>(list->objectList.size() - index + 1u);
                        break;
                    }
                }
                result = {DexValueKind::Int32, static_cast<uint32_t>(distance)};
                return core::Status::ok();
            }
        }

        if (reference.name == "add" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            list->objectList.push_back(request.argumentWords[1]);
            result.kind = DexValueKind::Int32;
            result.bits = 1;
            return core::Status::ok();
        }
        if (reference.name == "add" &&
            reference.prototypeDescriptor == "(ILjava/lang/Object;)V" &&
            request.argumentWords.size() == 3) {
            const uint32_t index = request.argumentWords[1];
            if (!validAddIndex(index)) return invalid("java.util.List.add index is out of bounds");
            list->objectList.insert(list->objectList.begin() + static_cast<std::ptrdiff_t>(index),
                                    request.argumentWords[2]);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "get" &&
            reference.prototypeDescriptor == "(I)Ljava/lang/Object;" &&
            request.argumentWords.size() == 2) {
            const uint32_t index = request.argumentWords[1];
            if (!validIndex(index)) return invalid("java.util.List.get index is out of bounds");
            result.kind = DexValueKind::ObjectReference;
            result.bits = list->objectList[index];
            return core::Status::ok();
        }
        if (reference.name == "set" &&
            reference.prototypeDescriptor == "(ILjava/lang/Object;)Ljava/lang/Object;" &&
            request.argumentWords.size() == 3) {
            const uint32_t index = request.argumentWords[1];
            if (!validIndex(index)) return invalid("java.util.List.set index is out of bounds");
            const AndroidObjectHandle previous = list->objectList[index];
            list->objectList[index] = request.argumentWords[2];
            if (arraysBacked) {
                auto* backing = mutableObject(list->relatedHandle);
                if (backing == nullptr || backing->kind != AndroidObjectKind::ObjectArray ||
                    index >= backing->arrayElements.size())
                    return invalid("Arrays.asList backing Object[] became invalid");
                backing->arrayElements[index] = {DexValueKind::ObjectReference, request.argumentWords[2]};
            }
            result.kind = DexValueKind::ObjectReference;
            result.bits = previous;
            return core::Status::ok();
        }
        if (reference.name == "remove" &&
            reference.prototypeDescriptor == "(I)Ljava/lang/Object;" &&
            request.argumentWords.size() == 2) {
            const uint32_t index = request.argumentWords[1];
            if (!validIndex(index)) return invalid("java.util.List.remove index is out of bounds");
            const AndroidObjectHandle previous = list->objectList[index];
            list->objectList.erase(list->objectList.begin() + static_cast<std::ptrdiff_t>(index));
            result.kind = DexValueKind::ObjectReference;
            result.bits = previous;
            return core::Status::ok();
        }
        if (reference.name == "remove" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            const auto found = std::find(list->objectList.begin(), list->objectList.end(),
                                         request.argumentWords[1]);
            const bool removed = found != list->objectList.end();
            if (removed) list->objectList.erase(found);
            result.kind = DexValueKind::Int32;
            result.bits = removed ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "contains" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            result.kind = DexValueKind::Int32;
            result.bits = std::find(list->objectList.begin(), list->objectList.end(),
                                    request.argumentWords[1]) != list->objectList.end();
            return core::Status::ok();
        }
        if ((reference.name == "indexOf" || reference.name == "lastIndexOf") &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)I" &&
            request.argumentWords.size() == 2) {
            int32_t index = -1;
            if (reference.name == "indexOf") {
                const auto found = std::find(list->objectList.begin(), list->objectList.end(),
                                             request.argumentWords[1]);
                if (found != list->objectList.end()) index = static_cast<int32_t>(found - list->objectList.begin());
            } else {
                const auto found = std::find(list->objectList.rbegin(), list->objectList.rend(),
                                             request.argumentWords[1]);
                if (found != list->objectList.rend())
                    index = static_cast<int32_t>(list->objectList.size() - 1u -
                                                static_cast<size_t>(found - list->objectList.rbegin()));
            }
            result.kind = DexValueKind::Int32;
            result.bits = static_cast<uint32_t>(index);
            return core::Status::ok();
        }
        if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = static_cast<uint32_t>(list->objectList.size());
            return core::Status::ok();
        }
        if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32;
            result.bits = list->objectList.empty() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            list->objectList.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "toArray" &&
            reference.prototypeDescriptor == "([Ljava/lang/Object;)[Ljava/lang/Object;" &&
            request.argumentWords.size() == 2) {
            const auto* destination = object(request.argumentWords[1]);
            if (destination == nullptr || destination->arrayDescriptor.size() < 2 ||
                destination->arrayDescriptor.front() != '[' ||
                (destination->arrayDescriptor[1] != 'L' && destination->arrayDescriptor[1] != '['))
                return invalid("java.util.List.toArray requires an object array");
            AndroidObjectHandle outputHandle = request.argumentWords[1];
            if (destination->arrayElements.size() < list->objectList.size()) {
                auto status = allocateObject(destination->arrayDescriptor, outputHandle);
                if (!status) return status;
                auto* output = mutableObject(outputHandle);
                if (output == nullptr) return invalid("java.util.List.toArray allocation lost state");
                output->kind = AndroidObjectKind::ObjectArray;
                output->arrayDescriptor = destination->arrayDescriptor;
                output->arrayElements.assign(list->objectList.size(),
                                             {DexValueKind::ObjectReference, 0u});
            }
            auto* output = mutableObject(outputHandle);
            if (output == nullptr) return invalid("java.util.List.toArray output is invalid");
            for (size_t index = 0; index < list->objectList.size(); ++index)
                output->arrayElements[index] = {DexValueKind::ObjectReference, list->objectList[index]};
            if (output->arrayElements.size() > list->objectList.size())
                output->arrayElements[list->objectList.size()] = {DexValueKind::ObjectReference, 0u};
            result = {DexValueKind::ObjectReference, outputHandle};
            return core::Status::ok();
        }
        if ((reference.name == "iterator" && reference.prototypeDescriptor == "()Ljava/util/Iterator;") ||
            (reference.name == "listIterator" && reference.prototypeDescriptor == "()Ljava/util/ListIterator;")) {
            AndroidObjectHandle iterator = 0;
            const char* descriptor = reference.name == "iterator" ? "Ljava/util/Iterator;" : "Ljava/util/ListIterator;";
            auto status = allocateObject(descriptor, iterator);
            if (!status) return status;
            auto* state = mutableObject(iterator);
            state->iteratorOwner = request.argumentWords[0];
            state->iteratorIndex = 0;
            state->iteratorLastIndex = -1;
            result.kind = DexValueKind::ObjectReference;
            result.bits = iterator;
            return core::Status::ok();
        }
        if (reference.name == "listIterator" &&
            reference.prototypeDescriptor == "(I)Ljava/util/ListIterator;" &&
            request.argumentWords.size() == 2) {
            const uint32_t index = request.argumentWords[1];
            if (!validAddIndex(index)) return invalid("java.util.List.listIterator index is out of bounds");
            AndroidObjectHandle iterator = 0;
            auto status = allocateObject("Ljava/util/ListIterator;", iterator);
            if (!status) return status;
            auto* state = mutableObject(iterator);
            state->iteratorOwner = request.argumentWords[0];
            state->iteratorIndex = index;
            state->iteratorLastIndex = -1;
            result.kind = DexValueKind::ObjectReference;
            result.bits = iterator;
            return core::Status::ok();
        }
        if ((reference.name == "removeAll" || reference.name == "retainAll" ||
             reference.name == "containsAll") &&
            reference.prototypeDescriptor == "(Ljava/util/Collection;)Z" &&
            request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr) return invalid("java.util.Collection operation source is invalid");
            auto contains = [&](AndroidObjectHandle value) {
                return std::find(source->objectList.begin(), source->objectList.end(), value) != source->objectList.end();
            };
            if (reference.name == "containsAll") {
                bool all = true;
                for (const auto value : list->objectList) {
                    if (!contains(value)) { all = false; break; }
                }
                result = {DexValueKind::Int32, all ? 1u : 0u};
                return core::Status::ok();
            }
            bool changed = false;
            if (list->relatedHandle != 0 &&
                (list->stringValue == "map-values" || list->stringValue == "map-keys")) {
                auto* owner = mutableObject(list->relatedHandle);
                if (owner == nullptr || !isJavaMapDescriptor(owner->classDescriptor))
                    return invalid("java.util.Map view lost backing Map");
                for (auto it = owner->objectMap.begin(); it != owner->objectMap.end();) {
                    const AndroidObjectHandle candidate = list->stringValue == "map-keys" ? it->first : it->second;
                    const bool inSource = contains(candidate);
                    const bool erase = reference.name == "removeAll" ? inSource : !inSource;
                    if (!erase) { ++it; continue; }
                    const auto key = it->first;
                    it = owner->objectMap.erase(it);
                    std::erase(owner->objectList, key);
                    changed = true;
                }
                auto status = refreshJavaMapView(*list);
                if (!status) return status;
            } else {
                const auto before = list->objectList.size();
                std::erase_if(list->objectList, [&](AndroidObjectHandle value) {
                    const bool inSource = contains(value);
                    return reference.name == "removeAll" ? inSource : !inSource;
                });
                changed = list->objectList.size() != before;
            }
            result = {DexValueKind::Int32, changed ? 1u : 0u};
            return core::Status::ok();
        }
        if ((reference.name == "addAll" &&
             reference.prototypeDescriptor == "(Ljava/util/Collection;)Z" &&
             request.argumentWords.size() == 2) ||
            (reference.name == "addAll" &&
             reference.prototypeDescriptor == "(ILjava/util/Collection;)Z" &&
             request.argumentWords.size() == 3)) {
            const bool indexed = request.argumentWords.size() == 3;
            const uint32_t index = indexed ? request.argumentWords[1] : static_cast<uint32_t>(list->objectList.size());
            const AndroidObjectHandle sourceHandle = indexed ? request.argumentWords[2] : request.argumentWords[1];
            if (!validAddIndex(index)) return invalid("java.util.List.addAll index is out of bounds");
            const auto* source = object(sourceHandle);
            if (source == nullptr) return invalid("java.util.List.addAll source is invalid");
            const auto values = source->objectList;
            list->objectList.insert(list->objectList.begin() + static_cast<std::ptrdiff_t>(index),
                                    values.begin(), values.end());
            result.kind = DexValueKind::Int32;
            result.bits = values.empty() ? 0u : 1u;
            return core::Status::ok();
        }
    }

                handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
