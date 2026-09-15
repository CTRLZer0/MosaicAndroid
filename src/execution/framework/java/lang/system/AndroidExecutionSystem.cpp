#include "../../../../core/AndroidExecutionInternal.h"

#include <chrono>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaSystemSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Ljava/lang/System;")
        return core::Status::ok();

    if (reference.name == "currentTimeMillis" &&
        reference.prototypeDescriptor == "()J" && request.argumentWords.empty()) {
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
        result = {DexValueKind::Wide64, static_cast<uint64_t>(millis)};
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "nanoTime" &&
        reference.prototypeDescriptor == "()J" && request.argumentWords.empty()) {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
        result = {DexValueKind::Wide64, static_cast<uint64_t>(nanos)};
        handled = true;
        return core::Status::ok();
    }

    if (reference.name == "arraycopy" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/Object;ILjava/lang/Object;II)V" &&
        request.argumentWords.size() == 5) {
        handled = true;
        const auto* source = object(request.argumentWords[0]);
        auto* destination = mutableObject(request.argumentWords[2]);
        if (source == nullptr || destination == nullptr ||
            source->kind != AndroidObjectKind::ObjectArray ||
            destination->kind != AndroidObjectKind::ObjectArray) {
            return invalid("System.arraycopy requires array source and destination");
        }
        const int32_t sourceIndex = static_cast<int32_t>(request.argumentWords[1]);
        const int32_t destinationIndex = static_cast<int32_t>(request.argumentWords[3]);
        const int32_t length = static_cast<int32_t>(request.argumentWords[4]);
        if (sourceIndex < 0 || destinationIndex < 0 || length < 0)
            return invalid("System.arraycopy would throw IndexOutOfBoundsException");
        const size_t src = static_cast<size_t>(sourceIndex);
        const size_t dst = static_cast<size_t>(destinationIndex);
        const size_t count = static_cast<size_t>(length);
        if (src > source->arrayElements.size() ||
            count > source->arrayElements.size() - src ||
            dst > destination->arrayElements.size() ||
            count > destination->arrayElements.size() - dst) {
            return invalid("System.arraycopy range exceeds array bounds");
        }
        if (source->arrayDescriptor.size() < 2 || destination->arrayDescriptor.size() < 2)
            return invalid("System.arraycopy array descriptor is malformed");
        const bool sourcePrimitive = source->arrayDescriptor[1] != 'L' &&
                                     source->arrayDescriptor[1] != '[';
        const bool destinationPrimitive = destination->arrayDescriptor[1] != 'L' &&
                                          destination->arrayDescriptor[1] != '[';
        if (sourcePrimitive || destinationPrimitive) {
            if (source->arrayDescriptor != destination->arrayDescriptor)
                return invalid("System.arraycopy primitive component types differ");
        }
        std::vector<DexResult> values(source->arrayElements.begin() + static_cast<std::ptrdiff_t>(src),
                                      source->arrayElements.begin() + static_cast<std::ptrdiff_t>(src + count));
        if (!destinationPrimitive) {
            const std::string destinationComponent = destination->arrayDescriptor.substr(1);
            for (const auto& value : values) {
                if (value.kind != DexValueKind::ObjectReference)
                    return invalid("System.arraycopy reference array contains non-reference value");
                if (value.bits == 0) continue;
                const auto* objectValue = object(static_cast<AndroidObjectHandle>(value.bits));
                if (objectValue == nullptr)
                    return invalid("System.arraycopy source contains invalid object handle");
                bool assignable = false;
                auto status = isDescriptorAssignableFrom(destinationComponent,
                                                         objectValue->classDescriptor,
                                                         assignable);
                if (!status) return status;
                if (!assignable)
                    return invalid("System.arraycopy would throw ArrayStoreException");
            }
        }
        std::copy(values.begin(), values.end(),
                  destination->arrayElements.begin() + static_cast<std::ptrdiff_t>(dst));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    return core::Status::ok();
}

}  // namespace mosaic::android
