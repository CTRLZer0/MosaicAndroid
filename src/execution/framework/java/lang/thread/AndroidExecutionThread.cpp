/* MosaicAndroid execution: java.lang.Thread semantics.
 *
 * Android applications spawn threads constantly (Flutter, network clients, image loaders), so
 * Thread has to be a real family rather than a stub. The runtime executes one interpreter, so a
 * started thread runs to completion on the caller's stack: that keeps every side effect the
 * application relies on while the guest observes the states it expects (RUNNABLE, TERMINATED,
 * join returning immediately, sleep as a scheduling hint).
 */
#include "../../../../core/AndroidExecutionInternal.h"

#include <cstdio>
#include <cstdlib>

namespace mosaic::android {
using namespace execution_detail;

namespace {

// Thread state values from java.lang.Thread.State.
constexpr int32_t kStateNew = 0;
constexpr int32_t kStateRunnable = 1;
constexpr int32_t kStateTerminated = 4;

constexpr const char* kTargetField = "java.lang.Thread:target";
constexpr const char* kThreadStateField = "java.lang.Thread:state";
constexpr const char* kThreadDaemonField = "java.lang.Thread:daemon";
constexpr const char* kThreadPriorityField = "java.lang.Thread:priority";

// java.lang.Thread.State ordinals, in declaration order.
constexpr const char* kThreadStateNames[] = {"NEW", "RUNNABLE", "BLOCKED", "WAITING",
                                             "TIMED_WAITING", "TERMINATED"};

bool isThreadDescriptor(const std::string& descriptor) {
    return descriptor == "Ljava/lang/Thread;" || descriptor == "Ljava/lang/ThreadGroup;";
}

}  // namespace

core::Status AndroidExecutionContext::invokeRunnableRun(AndroidObjectHandle runnable) {
    const LoadedDex* dex = nullptr;
    DexMethodDefinition method;
    std::string frameworkClass;
    auto status = resolveVirtualTarget(runnable, "run", "()V", dex, method, frameworkClass);
    if (!status) return status;
    DexResult outcome;
    if (dex != nullptr) {
        const DexRegister incoming[] = {runnable};
        status = executeDefinedMethodInternal(*dex, method, incoming, 0, outcome);
    } else {
        DexMethodReference proxy;
        proxy.classDescriptor = frameworkClass;
        proxy.name = "run";
        proxy.prototypeDescriptor = "()V";
        const DexRegister incoming[] = {runnable};
        const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, incoming};
        status = dispatchFramework(proxy, proxyRequest, outcome);
    }
    return status;
}

core::Status AndroidExecutionContext::dispatchJavaThreadSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (std::getenv("MOSAIC_TRACE_THREAD") != nullptr &&
        reference.classDescriptor.find("Thread") != std::string::npos)
        std::fprintf(stderr, "thread-dispatch: %s->%s%s words=%zu receiver=%u\n",
                     reference.classDescriptor.c_str(), reference.name.c_str(),
                     reference.prototypeDescriptor.c_str(), request.argumentWords.size(),
                     request.argumentWords.empty() ? 0u : request.argumentWords[0]);
    if (reference.classDescriptor != "Ljava/lang/Thread;") return core::Status::ok();
    result.kind = DexValueKind::Void;

    if (reference.name == "currentThread" &&
        reference.prototypeDescriptor == "()Ljava/lang/Thread;") {
        handled = true;
        auto status = ensureMainRuntimeThread();
        if (!status) return status;
        result = {DexValueKind::ObjectReference, mainThreadHandle_};
        return core::Status::ok();
    }
    // The static family carries no receiver: sleep/yield receive their own arguments, and the
    // first word of a static invoke is that argument, not a thread handle.
    const bool isStaticCall = request.kind == DexInvokeKind::Static;
    if (isStaticCall || reference.name == "sleep" || reference.name == "yield" ||
        reference.name == "onSpinWait" || reference.name == "interrupted" ||
        reference.name == "activeCount" || reference.name == "holdsLock") {
        if (reference.name == "interrupted" || reference.name == "holdsLock") {
            handled = true;
            if (reference.name == "holdsLock") {
                // One interpreter means the caller is the only runnable thread; answering true
                // for a live object keeps the monitor assertions AndroidX writes intact.
                result = {DexValueKind::Int32,
                          !request.argumentWords.empty() && request.argumentWords[0] != 0 ? 1u : 0u};
            } else {
                result = {DexValueKind::Int32, 0};
            }
            return core::Status::ok();
        }
        if (reference.name == "activeCount") {
            handled = true;
            result = {DexValueKind::Int32, 1};
            return core::Status::ok();
        }
        if (reference.name == "sleep" || reference.name == "yield" ||
            reference.name == "onSpinWait") {
            // Started threads already ran to completion on this stack, so a sleep is a
            // scheduling hint with nothing to wait for.
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "getDefaultUncaughtExceptionHandler" ||
            reference.name == "getUncaughtExceptionHandler") {
            handled = true;
            auto status = ensureDefaultUncaughtExceptionHandler();
            if (!status) return status;
            result = {DexValueKind::ObjectReference, defaultUncaughtExceptionHandler_};
            return core::Status::ok();
        }
        if (reference.name == "setDefaultUncaughtExceptionHandler" &&
            request.argumentWords.size() == 1) {
            handled = true;
            defaultUncaughtExceptionHandler_ = request.argumentWords[0];
            return core::Status::ok();
        }
        if (reference.name == "setDefaultUncaughtExceptionHandler" ||
            reference.name == "setUncaughtExceptionPreHandler" ||
            reference.name == "setUncaughtExceptionHandler") {
            handled = true;
            return core::Status::ok();
        }
    }
    if (request.argumentWords.empty()) return core::Status::ok();

    const AndroidObjectHandle self = request.argumentWords[0];
    auto* thread = mutableObject(self);
    if (thread == nullptr) return invalid("java.lang.Thread receiver is invalid");

    if (reference.name == "<init>") {
        handled = true;
        // Every public constructor ends up with the same state: an optional Runnable target and
        // an optional name. Scanning the arguments keeps hidden overloads working too.
        AndroidObjectHandle target = 0;
        std::string name = "Thread";
        for (size_t index = 1; index < request.argumentWords.size(); ++index) {
            const auto* argument = object(request.argumentWords[index]);
            if (argument == nullptr) continue;
            if (!argument->stringValue.empty()) {
                name = argument->stringValue;
                continue;
            }
            if (target == 0) target = request.argumentWords[index];
        }
        thread = mutableObject(self);
        if (thread == nullptr) return invalid("java.lang.Thread became invalid while initializing");
        thread->instanceFields[kTargetField] = {DexValueKind::ObjectReference, target};
        thread->instanceFields[kThreadStateField] = {DexValueKind::Int32,
                                                     static_cast<uint32_t>(kStateNew)};
        thread->instanceFields[kThreadPriorityField] = {DexValueKind::Int32, 5u};
        thread->stringValue = name;
        if (thread->longValue == 0) {
            static uint64_t nextThreadId = 1;
            thread->longValue = ++nextThreadId;
        }
        return core::Status::ok();
    }

    if (reference.name == "start" && reference.prototypeDescriptor == "()V") {
        handled = true;
        thread->instanceFields[kThreadStateField] = {DexValueKind::Int32,
                                                     static_cast<uint32_t>(kStateRunnable)};
        const auto target = thread->instanceFields.find(kTargetField);
        const AndroidObjectHandle runnable =
            target == thread->instanceFields.end()
                ? self
                : static_cast<AndroidObjectHandle>(target->second.bits);
        auto status = invokeRunnableRun(runnable == 0 ? self : runnable);
        if (!status) return status;
        thread = mutableObject(self);
        if (thread == nullptr) return invalid("java.lang.Thread became invalid after start");
        thread->instanceFields[kThreadStateField] = {DexValueKind::Int32,
                                                     static_cast<uint32_t>(kStateTerminated)};
        return core::Status::ok();
    }
    if (reference.name == "run" && reference.prototypeDescriptor == "()V") {
        // The base implementation delegates to the target; a subclass that overrides run() is
        // invoked by the interpreter instead of reaching here.
        handled = true;
        const auto target = thread->instanceFields.find(kTargetField);
        if (target != thread->instanceFields.end() && target->second.bits != 0 &&
            static_cast<AndroidObjectHandle>(target->second.bits) != self) {
            auto status = invokeRunnableRun(static_cast<AndroidObjectHandle>(target->second.bits));
            if (!status) return status;
        }
        return core::Status::ok();
    }

    if (reference.name == "join" || reference.name == "sleep" || reference.name == "yield" ||
        reference.name == "onSpinWait" || reference.name == "interrupt") {
        // Started threads already finished on this stack and there is nothing to wait for, so
        // join is immediate and sleep is a scheduling hint.
        handled = true;
        return core::Status::ok();
    }
    if (reference.name == "isInterrupted" && reference.prototypeDescriptor == "()Z") {
        handled = true;
        result = {DexValueKind::Int32, 0};
        return core::Status::ok();
    }
    if (reference.name == "interrupted" && reference.prototypeDescriptor == "()Z") {
        handled = true;
        result = {DexValueKind::Int32, 0};
        return core::Status::ok();
    }

    if (reference.name == "setName" && reference.prototypeDescriptor == "(Ljava/lang/String;)V" &&
        request.argumentWords.size() == 2) {
        handled = true;
        const auto* value = object(request.argumentWords[1]);
        thread->stringValue = value == nullptr ? std::string() : value->stringValue;
        return core::Status::ok();
    }
    if (reference.name == "getName" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        handled = true;
        AndroidObjectHandle name = 0;
        auto status = internString(thread->stringValue.empty() ? "Thread" : thread->stringValue,
                                   name);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, name};
        return core::Status::ok();
    }
    if (reference.name == "getId" && reference.prototypeDescriptor == "()J") {
        handled = true;
        result = {DexValueKind::Wide64, thread->longValue};
        return core::Status::ok();
    }
    if (reference.name == "setPriority" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
        handled = true;
        thread->instanceFields[kThreadPriorityField] = {DexValueKind::Int32,
                                                        request.argumentWords[1]};
        return core::Status::ok();
    }
    if ((reference.name == "getPriority" || reference.name == "getThreadGroupPriority") &&
        reference.prototypeDescriptor == "()I") {
        handled = true;
        const auto priority = thread->instanceFields.find(kThreadPriorityField);
        result = {DexValueKind::Int32,
                  priority == thread->instanceFields.end() ? 5u : priority->second.bits};
        return core::Status::ok();
    }
    if (reference.name == "setDaemon" && reference.prototypeDescriptor == "(Z)V" &&
        request.argumentWords.size() == 2) {
        handled = true;
        thread->instanceFields[kThreadDaemonField] = {DexValueKind::Int32,
                                                      request.argumentWords[1] == 0 ? 0u : 1u};
        return core::Status::ok();
    }
    if (reference.name == "isDaemon" && reference.prototypeDescriptor == "()Z") {
        handled = true;
        const auto daemon = thread->instanceFields.find(kThreadDaemonField);
        result = {DexValueKind::Int32, daemon == thread->instanceFields.end() ? 0u
                                                                             : daemon->second.bits};
        return core::Status::ok();
    }
    if (reference.name == "isAlive" && reference.prototypeDescriptor == "()Z") {
        handled = true;
        result = {DexValueKind::Int32, 1};
        return core::Status::ok();
    }
    if (reference.name == "getState" &&
        reference.prototypeDescriptor == "()Ljava/lang/Thread$State;") {
        handled = true;
        const auto state = thread->instanceFields.find(kThreadStateField);
        const int32_t ordinal = state == thread->instanceFields.end()
            ? kStateTerminated
            : static_cast<int32_t>(state->second.bits);
        AndroidObjectHandle stateHandle = 0;
        auto status = allocateObject("Ljava/lang/Thread$State;", stateHandle);
        if (!status) return status;
        auto* enumState = mutableObject(stateHandle);
        if (enumState == nullptr) return invalid("Thread state allocation lost state");
        enumState->intValue = ordinal;
        enumState->stringValue = kThreadStateNames[static_cast<size_t>(ordinal)];
        result = {DexValueKind::ObjectReference, stateHandle};
        return core::Status::ok();
    }
    if (reference.name == "getContextClassLoader" &&
        reference.prototypeDescriptor == "()Ljava/lang/ClassLoader;") {
        handled = true;
        result = {DexValueKind::ObjectReference, 0};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::ensureDefaultUncaughtExceptionHandler() {
    if (defaultUncaughtExceptionHandler_ != 0) return core::Status::ok();
    auto status = allocateObject("Ljava/lang/Thread$UncaughtExceptionHandler;",
                                 defaultUncaughtExceptionHandler_);
    if (!status) return status;
    auto* handler = mutableObject(defaultUncaughtExceptionHandler_);
    if (handler == nullptr)
        return invalid("Android default uncaught exception handler allocation lost state");
    handler->stringValue = "MosaicAndroidKillApplicationHandler";
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchJavaUncaughtHandlerSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Ljava/lang/Thread$UncaughtExceptionHandler;" &&
        reference.classDescriptor !=
            "Ljava/lang/Thread$UncaughtExceptionHandler$DefaultUncaughtExceptionHandler;")
        return core::Status::ok();
    if (reference.name != "uncaughtException" ||
        reference.prototypeDescriptor !=
            "(Ljava/lang/Thread;Ljava/lang/Throwable;)V")
        return core::Status::ok();
    handled = true;
    result = {DexValueKind::Void, 0};
    if (request.argumentWords.size() < 3) return core::Status::ok();

    const auto* thread = object(request.argumentWords[1]);
    const auto* throwable = object(request.argumentWords[2]);
    std::string detail = "Android uncaught exception in thread ";
    detail += thread != nullptr && !thread->stringValue.empty() ? thread->stringValue : "Thread";
    detail += ": ";
    detail += throwable != nullptr ? throwable->classDescriptor : "Ljava/lang/Throwable;";
    if (throwable != nullptr && !throwable->stringValue.empty()) {
        detail += ": ";
        detail += throwable->stringValue;
    }
    // This is where Android's KillApplicationHandler logs and ends the process.
    uncaughtGuestException_ = detail;
    std::fprintf(stderr, "mosaic-android-run: %s\n", detail.c_str());
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchJavaThreadStateSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != "Ljava/lang/Thread$State;") return core::Status::ok();
    if (request.argumentWords.empty()) return core::Status::ok();
    result.kind = DexValueKind::Void;

    if (reference.name == "ordinal" && reference.prototypeDescriptor == "()I") {
        handled = true;
        const auto* state = object(request.argumentWords[0]);
        if (state == nullptr) return invalid("Thread.State receiver is invalid");
        result = {DexValueKind::Int32, static_cast<uint32_t>(state->intValue)};
        return core::Status::ok();
    }
    if (reference.name == "name" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        handled = true;
        const auto* state = object(request.argumentWords[0]);
        if (state == nullptr) return invalid("Thread.State receiver is invalid");
        AndroidObjectHandle name = 0;
        auto status = internString(state->stringValue, name);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, name};
        return core::Status::ok();
    }
    if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        handled = true;
        const auto* state = object(request.argumentWords[0]);
        if (state == nullptr) return invalid("Thread.State receiver is invalid");
        AndroidObjectHandle text = 0;
        auto status = internString("Thread.State." + state->stringValue, text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.name == "compareTo" &&
        reference.prototypeDescriptor == "(Ljava/lang/Enum;)I" &&
        request.argumentWords.size() == 2) {
        handled = true;
        const auto* lhs = object(request.argumentWords[0]);
        const auto* rhs = object(request.argumentWords[1]);
        if (lhs == nullptr || rhs == nullptr) return invalid("Thread.State compareTo receiver is invalid");
        const int32_t order = lhs->intValue < rhs->intValue ? -1 : (lhs->intValue > rhs->intValue ? 1 : 0);
        result = {DexValueKind::Int32, static_cast<uint32_t>(order)};
        return core::Status::ok();
    }
    if (reference.name == "equals" &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
        handled = true;
        const auto* lhs = object(request.argumentWords[0]);
        const auto* rhs = object(request.argumentWords[1]);
        result = {DexValueKind::Int32,
                  lhs != nullptr && rhs != nullptr && lhs->intValue == rhs->intValue ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
        handled = true;
        const auto* state = object(request.argumentWords[0]);
        if (state == nullptr) return invalid("Thread.State receiver is invalid");
        result = {DexValueKind::Int32, static_cast<uint32_t>(state->intValue)};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
