/* MosaicAndroid execution: java.util.concurrent semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchJavaConcurrentSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const auto& descriptor = reference.classDescriptor;
    if (!(descriptor == "Ljava/util/concurrent/Executors;" ||
          descriptor == "Ljava/util/concurrent/Executor;" ||
          descriptor == "Ljava/util/concurrent/ExecutorService;" ||
          descriptor == "Ljava/util/concurrent/ThreadPoolExecutor;" ||
          descriptor == "Ljava/util/concurrent/atomic/AtomicBoolean;" ||
          descriptor == "Ljava/util/concurrent/atomic/AtomicInteger;" ||
          descriptor == "Ljava/util/concurrent/atomic/AtomicReference;"))
        return core::Status::ok();
    handled = true;

    if (reference.classDescriptor == "Ljava/util/concurrent/Executors;" && reference.name == "newFixedThreadPool") {
        if (request.argumentWords.size() != 1 && request.argumentWords.size() != 2)
            return invalid("Executors.newFixedThreadPool argument count is invalid");
        const int32_t threads = static_cast<int32_t>(request.argumentWords[0]);
        if (threads <= 0) return invalid("Executors.newFixedThreadPool requires a positive thread count");
        AndroidObjectHandle executor = 0;
        auto status = allocateObject("Ljava/util/concurrent/ThreadPoolExecutor;", executor);
        if (!status) return status;
        auto* state = mutableObject(executor);
        if (state == nullptr) return invalid("ExecutorService allocation lost object state");
        state->intValue = threads;
        state->relatedHandle = request.argumentWords.size() == 2 ? request.argumentWords[1] : 0;
        result.kind = DexValueKind::ObjectReference; result.bits = executor; return core::Status::ok();
    }

    if ((reference.classDescriptor == "Ljava/util/concurrent/Executor;" ||
         reference.classDescriptor == "Ljava/util/concurrent/ExecutorService;" ||
         reference.classDescriptor == "Ljava/util/concurrent/ThreadPoolExecutor;") && !request.argumentWords.empty()) {
        auto* executor = mutableObject(request.argumentWords[0]);
        if (executor == nullptr) return invalid("ExecutorService receiver is invalid");
        if (reference.name == "execute" && reference.prototypeDescriptor == "(Ljava/lang/Runnable;)V" && request.argumentWords.size() == 2) {
            if (request.argumentWords[1] == 0) return invalid("Executor.execute requires a non-null Runnable");
            executor->objectList.push_back(request.argumentWords[1]); result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "shutdown" || reference.name == "shutdownNow") &&
            (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "()Ljava/util/List;")) {
            executor->intValue = 0;
            if (reference.name == "shutdownNow") {
                AndroidObjectHandle pending = 0; auto status = allocateObject("Ljava/util/ArrayList;", pending); if (!status) return status;
                auto* list = mutableObject(pending); if (list == nullptr) return invalid("shutdownNow list allocation failed");
                list->objectList = executor->objectList; executor->objectList.clear(); result.kind = DexValueKind::ObjectReference; result.bits = pending;
            } else result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.name == "isShutdown" || reference.name == "isTerminated") && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32; result.bits = executor->intValue == 0 ? 1u : 0u; return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/util/concurrent/atomic/AtomicBoolean;" && !request.argumentWords.empty()) {
        auto* atomic = mutableObject(request.argumentWords[0]);
        if (atomic == nullptr) return invalid("AtomicBoolean receiver is invalid");
        if (reference.name == "get" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32; result.bits = atomic->intValue != 0 ? 1u : 0u;
            return core::Status::ok();
        }
        if ((reference.name == "set" || reference.name == "lazySet") &&
            reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
            atomic->intValue = request.argumentWords[1] != 0 ? 1 : 0;
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "compareAndSet" || reference.name == "weakCompareAndSet") &&
            reference.prototypeDescriptor == "(ZZ)Z" && request.argumentWords.size() == 3) {
            const int32_t expected = request.argumentWords[1] != 0 ? 1 : 0;
            const bool matches = atomic->intValue == expected;
            if (matches) atomic->intValue = request.argumentWords[2] != 0 ? 1 : 0;
            result.kind = DexValueKind::Int32; result.bits = matches ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "getAndSet" && reference.prototypeDescriptor == "(Z)Z" &&
            request.argumentWords.size() == 2) {
            const int32_t previous = atomic->intValue;
            atomic->intValue = request.argumentWords[1] != 0 ? 1 : 0;
            result.kind = DexValueKind::Int32; result.bits = previous != 0 ? 1u : 0u;
            return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Ljava/util/concurrent/atomic/AtomicInteger;" && !request.argumentWords.empty()) {
        auto* atomic = mutableObject(request.argumentWords[0]);
        if (atomic == nullptr) return invalid("AtomicInteger receiver is invalid");
        if (reference.name == "get" && reference.prototypeDescriptor == "()I") { result.kind = DexValueKind::Int32; result.bits = static_cast<uint32_t>(atomic->intValue); return core::Status::ok(); }
        if ((reference.name == "set" || reference.name == "lazySet") && reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) { atomic->intValue = static_cast<int32_t>(request.argumentWords[1]); result.kind = DexValueKind::Void; return core::Status::ok(); }
        if ((reference.name == "compareAndSet" || reference.name == "weakCompareAndSet") && reference.prototypeDescriptor == "(II)Z" && request.argumentWords.size() == 3) { const int32_t expected = static_cast<int32_t>(request.argumentWords[1]); const bool matches = atomic->intValue == expected; if (matches) atomic->intValue = static_cast<int32_t>(request.argumentWords[2]); result.kind = DexValueKind::Int32; result.bits = matches ? 1u : 0u; return core::Status::ok(); }
        if (reference.name == "getAndSet" && reference.prototypeDescriptor == "(I)I" && request.argumentWords.size() == 2) { const int32_t old = atomic->intValue; atomic->intValue = static_cast<int32_t>(request.argumentWords[1]); result.kind = DexValueKind::Int32; result.bits = static_cast<uint32_t>(old); return core::Status::ok(); }
        if ((reference.name == "getAndAdd" || reference.name == "addAndGet") && reference.prototypeDescriptor == "(I)I" && request.argumentWords.size() == 2) { const int32_t old = atomic->intValue; atomic->intValue += static_cast<int32_t>(request.argumentWords[1]); result.kind = DexValueKind::Int32; result.bits = static_cast<uint32_t>(reference.name == "getAndAdd" ? old : atomic->intValue); return core::Status::ok(); }
        if ((reference.name == "getAndIncrement" || reference.name == "incrementAndGet" || reference.name == "getAndDecrement" || reference.name == "decrementAndGet") && reference.prototypeDescriptor == "()I") { const int32_t old = atomic->intValue; atomic->intValue += (reference.name == "getAndDecrement" || reference.name == "decrementAndGet") ? -1 : 1; result.kind = DexValueKind::Int32; result.bits = static_cast<uint32_t>((reference.name == "getAndIncrement" || reference.name == "getAndDecrement") ? old : atomic->intValue); return core::Status::ok(); }
    }


    if (reference.classDescriptor == "Ljava/util/concurrent/atomic/AtomicReference;" &&
        !request.argumentWords.empty()) {
        auto* atomic = mutableObject(request.argumentWords[0]);
        if (atomic == nullptr) return invalid("AtomicReference receiver is invalid");
        if (reference.name == "get" && reference.prototypeDescriptor == "()Ljava/lang/Object;") {
            result.kind = DexValueKind::ObjectReference;
            result.bits = atomic->relatedHandle;
            return core::Status::ok();
        }
        if ((reference.name == "set" || reference.name == "lazySet") &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)V" &&
            request.argumentWords.size() == 2) {
            atomic->relatedHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.name == "compareAndSet" || reference.name == "weakCompareAndSet") &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 3) {
            const bool matches = atomic->relatedHandle == request.argumentWords[1];
            if (matches) atomic->relatedHandle = request.argumentWords[2];
            result.kind = DexValueKind::Int32;
            result.bits = matches ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "getAndSet" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/Object;" &&
            request.argumentWords.size() == 2) {
            const AndroidObjectHandle previous = atomic->relatedHandle;
            atomic->relatedHandle = request.argumentWords[1];
            result.kind = DexValueKind::ObjectReference;
            result.bits = previous;
            return core::Status::ok();
        }
    }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
