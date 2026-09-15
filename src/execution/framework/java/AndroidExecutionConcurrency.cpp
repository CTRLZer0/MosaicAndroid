/* MosaicAndroid execution: java.util.concurrent semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../core/AndroidExecutionInternal.h"

#include <limits>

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
          descriptor == "Ljava/util/concurrent/ScheduledThreadPoolExecutor;" ||
          descriptor == "Ljava/util/concurrent/TimeUnit;" ||
          descriptor == "Ljava/util/concurrent/atomic/AtomicBoolean;" ||
          descriptor == "Ljava/util/concurrent/atomic/AtomicInteger;" ||
          descriptor == "Ljava/util/concurrent/atomic/AtomicReference;"))
        return core::Status::ok();
    handled = true;

    if (reference.classDescriptor == "Ljava/util/concurrent/TimeUnit;" &&
        !request.argumentWords.empty()) {
        const auto* unit = object(request.argumentWords[0]);
        if (unit == nullptr || unit->classDescriptor != "Ljava/util/concurrent/TimeUnit;" ||
            unit->longValue <= 0)
            return invalid("TimeUnit receiver is invalid");
        auto readLong = [&](size_t index) -> int64_t {
            const uint64_t bits = static_cast<uint64_t>(request.argumentWords[index]) |
                (static_cast<uint64_t>(request.argumentWords[index + 1]) << 32u);
            return static_cast<int64_t>(bits);
        };
        auto saturatingScale = [](int64_t value, int64_t multiply, int64_t divide) -> int64_t {
            if (divide <= 0 || multiply <= 0) return 0;
            const __int128 scaled = static_cast<__int128>(value) * multiply / divide;
            if (scaled > std::numeric_limits<int64_t>::max())
                return std::numeric_limits<int64_t>::max();
            if (scaled < std::numeric_limits<int64_t>::min())
                return std::numeric_limits<int64_t>::min();
            return static_cast<int64_t>(scaled);
        };
        if ((reference.name == "toNanos" || reference.name == "toMicros" ||
             reference.name == "toMillis" || reference.name == "toSeconds" ||
             reference.name == "toMinutes" || reference.name == "toHours" ||
             reference.name == "toDays") && reference.prototypeDescriptor == "(J)J" &&
            request.argumentWords.size() == 3) {
            int64_t targetNanos = 1;
            if (reference.name == "toMicros") targetNanos = 1000LL;
            else if (reference.name == "toMillis") targetNanos = 1000000LL;
            else if (reference.name == "toSeconds") targetNanos = 1000000000LL;
            else if (reference.name == "toMinutes") targetNanos = 60000000000LL;
            else if (reference.name == "toHours") targetNanos = 3600000000000LL;
            else if (reference.name == "toDays") targetNanos = 86400000000000LL;
            const int64_t converted = saturatingScale(readLong(1), unit->longValue, targetNanos);
            result = {DexValueKind::Wide64, static_cast<uint64_t>(converted)};
            return core::Status::ok();
        }
        if (reference.name == "convert" &&
            reference.prototypeDescriptor == "(JLjava/util/concurrent/TimeUnit;)J" &&
            request.argumentWords.size() == 4) {
            const auto* source = object(request.argumentWords[3]);
            if (source == nullptr || source->classDescriptor != "Ljava/util/concurrent/TimeUnit;" ||
                source->longValue <= 0)
                return invalid("TimeUnit.convert source unit is invalid");
            const int64_t converted = saturatingScale(readLong(1), source->longValue, unit->longValue);
            result = {DexValueKind::Wide64, static_cast<uint64_t>(converted)};
            return core::Status::ok();
        }
    }

    if ((reference.classDescriptor == "Ljava/util/concurrent/ThreadPoolExecutor;" ||
         reference.classDescriptor == "Ljava/util/concurrent/ScheduledThreadPoolExecutor;") &&
        reference.name == "<init>" && !request.argumentWords.empty()) {
        auto* executor = mutableObject(request.argumentWords[0]);
        if (executor == nullptr) return invalid("ThreadPoolExecutor constructor receiver is invalid");

        if (reference.classDescriptor == "Ljava/util/concurrent/ScheduledThreadPoolExecutor;" &&
            reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
            const int32_t coreThreads = static_cast<int32_t>(request.argumentWords[1]);
            if (coreThreads < 0) return invalid("ScheduledThreadPoolExecutor requires non-negative core pool size");
            executor->intValue = 1;
            executor->instanceFields["java.util.concurrent.ThreadPoolExecutor:corePoolSize"] =
                {DexValueKind::Int32, static_cast<uint32_t>(coreThreads)};
            executor->instanceFields["java.util.concurrent.ThreadPoolExecutor:maximumPoolSize"] =
                {DexValueKind::Int32, static_cast<uint32_t>(coreThreads)};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }

        const bool basic = reference.prototypeDescriptor ==
            "(IIJLjava/util/concurrent/TimeUnit;Ljava/util/concurrent/BlockingQueue;)V";
        const bool withFactory = reference.prototypeDescriptor ==
            "(IIJLjava/util/concurrent/TimeUnit;Ljava/util/concurrent/BlockingQueue;Ljava/util/concurrent/ThreadFactory;)V";
        if ((basic && request.argumentWords.size() == 7) ||
            (withFactory && request.argumentWords.size() == 8)) {
            const int32_t coreThreads = static_cast<int32_t>(request.argumentWords[1]);
            const int32_t maxThreads = static_cast<int32_t>(request.argumentWords[2]);
            if (coreThreads < 0 || maxThreads <= 0 || maxThreads < coreThreads)
                return invalid("ThreadPoolExecutor pool sizes are invalid");
            const auto* unit = object(request.argumentWords[5]);
            const auto* queue = object(request.argumentWords[6]);
            if (unit == nullptr || unit->classDescriptor != "Ljava/util/concurrent/TimeUnit;")
                return invalid("ThreadPoolExecutor requires a TimeUnit");
            if (queue == nullptr || !isJavaDequeDescriptor(queue->classDescriptor))
                return invalid("ThreadPoolExecutor requires a BlockingQueue");
            const uint64_t keepAlive = static_cast<uint64_t>(request.argumentWords[3]) |
                (static_cast<uint64_t>(request.argumentWords[4]) << 32u);
            executor->intValue = 1;
            executor->longValue = keepAlive;
            executor->instanceFields["java.util.concurrent.ThreadPoolExecutor:corePoolSize"] =
                {DexValueKind::Int32, static_cast<uint32_t>(coreThreads)};
            executor->instanceFields["java.util.concurrent.ThreadPoolExecutor:maximumPoolSize"] =
                {DexValueKind::Int32, static_cast<uint32_t>(maxThreads)};
            executor->instanceFields["java.util.concurrent.ThreadPoolExecutor:timeUnit"] =
                {DexValueKind::ObjectReference, request.argumentWords[5]};
            executor->instanceFields["java.util.concurrent.ThreadPoolExecutor:workQueue"] =
                {DexValueKind::ObjectReference, request.argumentWords[6]};
            if (withFactory)
                executor->instanceFields["java.util.concurrent.ThreadPoolExecutor:threadFactory"] =
                    {DexValueKind::ObjectReference, request.argumentWords[7]};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
    }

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

    if (reference.classDescriptor == "Ljava/util/concurrent/Executors;" &&
        reference.name == "newSingleThreadExecutor" &&
        reference.prototypeDescriptor == "()Ljava/util/concurrent/ExecutorService;" &&
        request.argumentWords.empty()) {
        AndroidObjectHandle executor = 0;
        auto status = allocateObject("Ljava/util/concurrent/ThreadPoolExecutor;", executor);
        if (!status) return status;
        auto* state = mutableObject(executor);
        if (state == nullptr) return invalid("ExecutorService allocation lost object state");
        state->intValue = 1;
        state->instanceFields["java.util.concurrent.ThreadPoolExecutor:corePoolSize"] = {DexValueKind::Int32, 1};
        state->instanceFields["java.util.concurrent.ThreadPoolExecutor:maximumPoolSize"] = {DexValueKind::Int32, 1};
        result = {DexValueKind::ObjectReference, executor};
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Ljava/util/concurrent/Executors;" &&
        reference.name == "newScheduledThreadPool" &&
        (reference.prototypeDescriptor == "(I)Ljava/util/concurrent/ScheduledExecutorService;" ||
         reference.prototypeDescriptor == "(ILjava/util/concurrent/ThreadFactory;)Ljava/util/concurrent/ScheduledExecutorService;") &&
        (request.argumentWords.size() == 1 || request.argumentWords.size() == 2)) {
        const int32_t threads = static_cast<int32_t>(request.argumentWords[0]);
        if (threads < 0) return invalid("Executors.newScheduledThreadPool requires non-negative thread count");
        AndroidObjectHandle executor = 0;
        auto status = allocateObject("Ljava/util/concurrent/ScheduledThreadPoolExecutor;", executor);
        if (!status) return status;
        auto* state = mutableObject(executor);
        if (state == nullptr) return invalid("ScheduledExecutorService allocation lost object state");
        state->intValue = 1;
        state->instanceFields["java.util.concurrent.ThreadPoolExecutor:corePoolSize"] =
            {DexValueKind::Int32, static_cast<uint32_t>(threads)};
        state->instanceFields["java.util.concurrent.ThreadPoolExecutor:maximumPoolSize"] =
            {DexValueKind::Int32, static_cast<uint32_t>(threads)};
        if (request.argumentWords.size() == 2)
            state->instanceFields["java.util.concurrent.ThreadPoolExecutor:threadFactory"] =
                {DexValueKind::ObjectReference, request.argumentWords[1]};
        result = {DexValueKind::ObjectReference, executor};
        return core::Status::ok();
    }

    if ((reference.classDescriptor == "Ljava/util/concurrent/Executor;" ||
         reference.classDescriptor == "Ljava/util/concurrent/ExecutorService;" ||
         reference.classDescriptor == "Ljava/util/concurrent/ThreadPoolExecutor;" ||
         reference.classDescriptor == "Ljava/util/concurrent/ScheduledThreadPoolExecutor;") && !request.argumentWords.empty()) {
        auto* executor = mutableObject(request.argumentWords[0]);
        if (executor == nullptr) return invalid("ExecutorService receiver is invalid");
        if (reference.name == "execute" && reference.prototypeDescriptor == "(Ljava/lang/Runnable;)V" && request.argumentWords.size() == 2) {
            if (request.argumentWords[1] == 0) return invalid("Executor.execute requires a non-null Runnable");
            executor->objectList.push_back(request.argumentWords[1]); result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.name == "allowCoreThreadTimeOut" &&
            reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
            executor->instanceFields["java.util.concurrent.ThreadPoolExecutor:allowCoreThreadTimeOut"] =
                {DexValueKind::Int32, request.argumentWords[1] != 0 ? 1u : 0u};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.name == "setContinueExistingPeriodicTasksAfterShutdownPolicy" ||
             reference.name == "setExecuteExistingDelayedTasksAfterShutdownPolicy") &&
            reference.prototypeDescriptor == "(Z)V" && request.argumentWords.size() == 2) {
            executor->instanceFields["java.util.concurrent.ScheduledThreadPoolExecutor:" + reference.name] =
                {DexValueKind::Int32, request.argumentWords[1] != 0 ? 1u : 0u};
            result.kind = DexValueKind::Void;
            return core::Status::ok();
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
