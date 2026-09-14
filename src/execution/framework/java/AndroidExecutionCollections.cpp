/* MosaicAndroid execution: java.util collection semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaCollectionSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (!(reference.classDescriptor == "Ljava/util/Collections;" ||
          isJavaMapDescriptor(reference.classDescriptor) ||
          isJavaListDescriptor(reference.classDescriptor) ||
          isJavaSetDescriptor(reference.classDescriptor) ||
          isJavaDequeDescriptor(reference.classDescriptor) ||
          isJavaIteratorDescriptor(reference.classDescriptor) ||
          reference.classDescriptor == "Ljava/util/Map$Entry;"))
        return core::Status::ok();
    handled = true;

    auto refreshMapView = [&](AndroidObjectInfo& view) -> core::Status {
        if (view.relatedHandle == 0 ||
            (view.stringValue != "map-values" && view.stringValue != "map-keys"))
            return core::Status::ok();
        const auto* owner = object(view.relatedHandle);
        if (owner == nullptr || !isJavaMapDescriptor(owner->classDescriptor))
            return invalid("java.util.Map view lost backing Map");
        view.objectList.clear();
        view.objectList.reserve(owner->objectMap.size());
        auto append = [&](AndroidObjectHandle key) {
            if (view.stringValue == "map-keys") view.objectList.push_back(key);
            else if (auto found = owner->objectMap.find(key); found != owner->objectMap.end())
                view.objectList.push_back(found->second);
        };
        for (const auto key : owner->objectList)
            if (owner->objectMap.contains(key)) append(key);
        for (const auto& [key, value] : owner->objectMap) {
            (void)value;
            if (std::find(owner->objectList.begin(), owner->objectList.end(), key) == owner->objectList.end())
                append(key);
        }
        return core::Status::ok();
    };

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
            status = refreshMapView(*view);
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
        auto viewStatus = refreshMapView(*list);
        if (!viewStatus) return viewStatus;
        auto validIndex = [&](uint32_t index) { return index < list->objectList.size(); };
        auto validAddIndex = [&](uint32_t index) { return index <= list->objectList.size(); };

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
                auto status = refreshMapView(*list);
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

    if (isJavaSetDescriptor(reference.classDescriptor) && !request.argumentWords.empty()) {
        auto* set = mutableObject(request.argumentWords[0]);
        if (set == nullptr) return invalid("java.util.Set receiver is invalid");
        auto viewStatus = refreshMapView(*set);
        if (!viewStatus) return viewStatus;
        if (reference.name == "add" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            const auto found = std::find(set->objectList.begin(), set->objectList.end(), request.argumentWords[1]);
            const bool inserted = found == set->objectList.end();
            if (inserted) set->objectList.push_back(request.argumentWords[1]);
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
                if (std::find(set->objectList.begin(), set->objectList.end(), value) == set->objectList.end()) {
                    set->objectList.push_back(value);
                    changed = true;
                }
            }
            result.kind = DexValueKind::Int32;
            result.bits = changed ? 1u : 0u;
            return core::Status::ok();
        }
    }

    if (isJavaDequeDescriptor(reference.classDescriptor) && !request.argumentWords.empty()) {
        auto* deque = mutableObject(request.argumentWords[0]);
        if (deque == nullptr) return invalid("java.util.Deque receiver is invalid");
        if ((reference.name == "add" || reference.name == "addLast" || reference.name == "offer" ||
             reference.name == "offerLast") && request.argumentWords.size() == 2 &&
            (reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" ||
             reference.prototypeDescriptor == "(Ljava/lang/Object;)V")) {
            deque->objectList.push_back(request.argumentWords[1]);
            result.kind = reference.prototypeDescriptor.ends_with("Z") ? DexValueKind::Int32 : DexValueKind::Void;
            result.bits = result.kind == DexValueKind::Int32 ? 1u : 0u;
            return core::Status::ok();
        }
        if ((reference.name == "addFirst" || reference.name == "offerFirst" || reference.name == "push") &&
            request.argumentWords.size() == 2 &&
            (reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" ||
             reference.prototypeDescriptor == "(Ljava/lang/Object;)V")) {
            deque->objectList.insert(deque->objectList.begin(), request.argumentWords[1]);
            result.kind = reference.prototypeDescriptor.ends_with("Z") ? DexValueKind::Int32 : DexValueKind::Void;
            result.bits = result.kind == DexValueKind::Int32 ? 1u : 0u;
            return core::Status::ok();
        }
        if ((reference.name == "removeFirst" || reference.name == "pop" || reference.name == "poll" ||
             reference.name == "pollFirst" || reference.name == "getFirst" || reference.name == "peek" ||
             reference.name == "peekFirst" || reference.name == "element") &&
            reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            const bool removing = reference.name == "removeFirst" || reference.name == "pop" ||
                                  reference.name == "poll" || reference.name == "pollFirst";
            if (deque->objectList.empty()) {
                if (reference.name == "poll" || reference.name == "pollFirst" ||
                    reference.name == "peek" || reference.name == "peekFirst") {
                    result.kind = DexValueKind::ObjectReference; result.bits = 0; return core::Status::ok();
                }
                return invalid("java.util.Deque front access on empty deque");
            }
            const auto value = deque->objectList.front();
            if (removing) deque->objectList.erase(deque->objectList.begin());
            result.kind = DexValueKind::ObjectReference; result.bits = value;
            return core::Status::ok();
        }
        if ((reference.name == "removeLast" || reference.name == "pollLast" ||
             reference.name == "getLast" || reference.name == "peekLast") &&
            reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            const bool removing = reference.name == "removeLast" || reference.name == "pollLast";
            if (deque->objectList.empty()) {
                if (reference.name == "pollLast" || reference.name == "peekLast") {
                    result.kind = DexValueKind::ObjectReference; result.bits = 0; return core::Status::ok();
                }
                return invalid("java.util.Deque back access on empty deque");
            }
            const auto value = deque->objectList.back();
            if (removing) deque->objectList.pop_back();
            result.kind = DexValueKind::ObjectReference; result.bits = value;
            return core::Status::ok();
        }
        if ((reference.name == "remove" || reference.name == "removeFirstOccurrence" ||
             reference.name == "removeLastOccurrence") &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" && request.argumentWords.size() == 2) {
            bool removed = false;
            if (reference.name == "removeLastOccurrence") {
                auto found = std::find(deque->objectList.rbegin(), deque->objectList.rend(), request.argumentWords[1]);
                if (found != deque->objectList.rend()) {
                    deque->objectList.erase(std::next(found).base());
                    removed = true;
                }
            } else {
                auto found = std::find(deque->objectList.begin(), deque->objectList.end(), request.argumentWords[1]);
                if (found != deque->objectList.end()) { deque->objectList.erase(found); removed = true; }
            }
            result.kind = DexValueKind::Int32; result.bits = removed ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "contains" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            result.kind = DexValueKind::Int32;
            result.bits = std::find(deque->objectList.begin(), deque->objectList.end(), request.argumentWords[1]) !=
                          deque->objectList.end() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32; result.bits = static_cast<uint32_t>(deque->objectList.size());
            return core::Status::ok();
        }
        if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32; result.bits = deque->objectList.empty() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            deque->objectList.clear(); result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "iterator" || reference.name == "descendingIterator") &&
            reference.prototypeDescriptor == "()Ljava/util/Iterator;") {
            AndroidObjectHandle iterator = 0;
            auto status = allocateObject("Ljava/util/Iterator;", iterator);
            if (!status) return status;
            auto* state = mutableObject(iterator);
            state->iteratorOwner = request.argumentWords[0];
            state->iteratorReverse = reference.name == "descendingIterator";
            state->iteratorIndex = state->iteratorReverse ? static_cast<uint32_t>(deque->objectList.size()) : 0u;
            state->iteratorLastIndex = -1;
            result.kind = DexValueKind::ObjectReference; result.bits = iterator;
            return core::Status::ok();
        }
    }

    if (isJavaIteratorDescriptor(reference.classDescriptor) && !request.argumentWords.empty()) {
        auto* iterator = mutableObject(request.argumentWords[0]);
        if (iterator == nullptr || iterator->iteratorOwner == 0)
            return invalid("java.util.Iterator receiver is invalid");
        auto* list = mutableObject(iterator->iteratorOwner);
        if (list == nullptr) return invalid("java.util.Iterator owner is invalid");

        if (reference.name == "hasNext" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32;
            result.bits = iterator->iteratorReverse
                ? (iterator->iteratorIndex > 0 ? 1u : 0u)
                : (iterator->iteratorIndex < list->objectList.size() ? 1u : 0u);
            return core::Status::ok();
        }
        if (reference.name == "next" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            uint32_t index = 0;
            if (iterator->iteratorReverse) {
                if (iterator->iteratorIndex == 0) return invalid("java.util.Iterator.next reached end of collection");
                index = --iterator->iteratorIndex;
            } else {
                if (iterator->iteratorIndex >= list->objectList.size())
                    return invalid("java.util.Iterator.next reached end of collection");
                index = iterator->iteratorIndex++;
            }
            iterator->iteratorLastIndex = static_cast<int32_t>(index);
            result.kind = DexValueKind::ObjectReference;
            result.bits = list->objectList[index];
            return core::Status::ok();
        }
        if (reference.name == "remove" && reference.prototypeDescriptor == "()V") {
            if (iterator->iteratorLastIndex < 0 ||
                static_cast<size_t>(iterator->iteratorLastIndex) >= list->objectList.size())
                return invalid("java.util.Iterator.remove has no current element");
            const uint32_t index = static_cast<uint32_t>(iterator->iteratorLastIndex);
            list->objectList.erase(list->objectList.begin() + static_cast<std::ptrdiff_t>(index));
            iterator->iteratorIndex = index;
            iterator->iteratorLastIndex = -1;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "hasPrevious" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32;
            result.bits = iterator->iteratorIndex != 0 ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "previous" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            if (iterator->iteratorIndex == 0) return invalid("java.util.ListIterator.previous reached start of collection");
            const uint32_t index = --iterator->iteratorIndex;
            iterator->iteratorLastIndex = static_cast<int32_t>(index);
            result.kind = DexValueKind::ObjectReference;
            result.bits = list->objectList[index];
            return core::Status::ok();
        }
        if (reference.name == "nextIndex" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = iterator->iteratorIndex;
            return core::Status::ok();
        }
        if (reference.name == "previousIndex" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32;
            result.bits = static_cast<uint32_t>(static_cast<int32_t>(iterator->iteratorIndex) - 1);
            return core::Status::ok();
        }
        if (reference.name == "add" && reference.prototypeDescriptor == "(Ljava/lang/Object;)V" &&
            request.argumentWords.size() == 2) {
            list->objectList.insert(list->objectList.begin() + static_cast<std::ptrdiff_t>(iterator->iteratorIndex),
                                    request.argumentWords[1]);
            ++iterator->iteratorIndex;
            iterator->iteratorLastIndex = -1;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "set" && reference.prototypeDescriptor == "(Ljava/lang/Object;)V" &&
            request.argumentWords.size() == 2) {
            if (iterator->iteratorLastIndex < 0 ||
                static_cast<size_t>(iterator->iteratorLastIndex) >= list->objectList.size())
                return invalid("java.util.ListIterator.set has no current element");
            list->objectList[static_cast<size_t>(iterator->iteratorLastIndex)] = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
    }


    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
