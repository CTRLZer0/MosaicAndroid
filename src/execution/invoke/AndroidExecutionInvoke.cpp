/* MosaicAndroid execution: interpreter delegate, invoke dispatch and method lifecycle. */
#include <mosaicandroid/jni/AndroidNativeMethodInvoker.h>
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <limits>

#include <cstdio>
#include <cstdlib>

namespace mosaic::android {
using namespace execution_detail;

namespace {
std::string toolchainFrameworkSymbol(const DexMethodReference& reference) {
    std::string symbol;
    symbol.reserve(reference.classDescriptor.size() + reference.name.size() +
                   reference.prototypeDescriptor.size() + 2u);
    symbol.append(reference.classDescriptor);
    symbol.append("->");
    symbol.append(reference.name);
    symbol.append(reference.prototypeDescriptor);
    return symbol;
}
}  // namespace

core::Status AndroidExecutionContext::dispatchFrameworkObserved(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result) {
    const std::string symbol = toolchainFrameworkSymbol(reference);
    auto& hits = frameworkDispatchHits_[symbol];
    if (hits != std::numeric_limits<uint64_t>::max()) ++hits;
    auto status = dispatchFramework(reference, request, result);
    if (std::getenv("MOSAIC_TRACE_INVOKE") != nullptr) {
        // A ring of recent framework answers is what makes a downstream null explainable.
        const char* caller = invokeTraceStack_.empty() ? "<none>" : invokeTraceStack_.back().c_str();
        const char kind = result.kind == DexValueKind::Void      ? 'V'
                          : result.kind == DexValueKind::Int32   ? 'I'
                          : result.kind == DexValueKind::Wide64  ? 'J'
                                                                 : 'O';
        recentFrameworkDispatches_.push_back(std::string(caller) + " -> " + symbol + " [" + kind +
                                             (result.bits == 0 && kind == 'O' ? " null]" : "]"));
        if (recentFrameworkDispatches_.size() > 48) recentFrameworkDispatches_.erase(
            recentFrameworkDispatches_.begin());
    }
    if (status) {
        observedFrameworkSupport_.insert(symbol);
        const bool valueReturning = !reference.prototypeDescriptor.empty() &&
                                    reference.prototypeDescriptor.back() != 'V' &&
                                    reference.name[0] != '<';
        if (valueReturning && result.kind == DexValueKind::Void) {
            // A handler answered void where the descriptor promises a value. Keeping the
            // caller's move-result alive with a zero/null of the right shape is what lets the
            // application continue; the mismatch itself stays visible as evidence.
            const char first = reference.prototypeDescriptor.back();
            if (first == 'L' || first == '[')
                result = {DexValueKind::ObjectReference, 0};
            else if (first == 'J' || first == 'D')
                result = {DexValueKind::Wide64, 0};
            else
                result = {DexValueKind::Int32, 0};
            unimplementedFrameworkCalls_.insert(symbol + " (void result coerced)");
        }
        return status;
    }
    // A framework method Mosaic does not model is reported to the guest as a Java exception
    // instead of a hard abort. AndroidX and application code wrap framework calls in
    // try/finally blocks, so raising keeps guest state consistent (transaction flags, locks,
    // cached values) and lets the app degrade instead of dying mid-operation. The symbol is
    // recorded so the Toolchain still reports the gap.
    if (status.code != core::StatusCode::Unsupported) return status;
    unimplementedFrameworkCalls_.insert(symbol);
    // The underlying reason travels with the exception: "not implemented" and "the semantic
    // exists but rejects these arguments" (a regex feature, a charset, ...) need different
    // follow-up work, and the Toolchain keys off the symbol either way.
    auto raiseStatus = raiseJavaException(
        "Ljava/lang/UnsupportedOperationException;",
        "Mosaic cannot execute " + symbol + ": " + status.message);
    if (!raiseStatus) return raiseStatus;
    // The pending exception is now set; returning the original status lets the interpreter
    // route it through the guest's handlers.
    return status;
}

std::vector<AndroidFrameworkDispatchEvidence>
AndroidExecutionContext::frameworkDispatchEvidence() const {
    std::vector<AndroidFrameworkDispatchEvidence> out;
    out.reserve(frameworkDispatchHits_.size());
    for (const auto& [symbol, hits] : frameworkDispatchHits_) {
        out.push_back({symbol, hits, observedFrameworkSupport_.contains(symbol)});
    }
    std::sort(out.begin(), out.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.symbol < rhs.symbol;
    });
    return out;
}

class AndroidExecutionContext::MethodDelegate final : public DexInterpreterDelegate {
public:
    MethodDelegate(AndroidExecutionContext& context,
                   const LoadedDex& callerDex,
                   uint32_t depth) noexcept
        : context_(context), callerDex_(callerDex), depth_(depth) {}

    core::Status invoke(const DexInvokeRequest& request,
                        DexResult& result) override {
        return context_.dispatchInvoke(callerDex_, request, depth_ + 1, result);
    }

    bool takePendingException(DexRegister& result) override {
        if (context_.pendingExceptionHandle_ == 0) {
            result = 0;
            return false;
        }
        result = context_.pendingExceptionHandle_;
        context_.pendingExceptionHandle_ = 0;
        return true;
    }

    core::Status loadString(const DexStringRequest& request,
                            DexRegister& result) override {
        AndroidObjectHandle handle = 0;
        auto status = context_.cachedStringObject(callerDex_, request.stringIndex, handle);
        if (!status) return status;
        result = handle;
        return core::Status::ok();
    }

    core::Status newInstance(const DexTypeRequest& request,
                             DexRegister& result) override {
        std::string descriptor;
        auto status = context_.cachedTypeDescriptor(callerDex_, request.typeIndex, descriptor);
        if (!status) return status;
        status = context_.ensureClassInitialized(descriptor);
        if (!status) return status;
        AndroidObjectHandle handle = 0;
        status = context_.allocateObject(descriptor, handle);
        if (!status) return status;
        result = handle;
        return core::Status::ok();
    }

    core::Status monitorEnter(DexRegister object) override {
        return context_.monitorEnter(object);
    }

    core::Status monitorExit(DexRegister object) override {
        return context_.monitorExit(object);
    }

    core::Status loadClass(const DexTypeRequest& request,
                           DexRegister& result) override {
        std::string descriptor;
        auto status = context_.cachedTypeDescriptor(callerDex_, request.typeIndex, descriptor);
        if (!status) return status;
        AndroidObjectHandle handle = 0;
        status = context_.classObjectForDescriptor(descriptor, handle);
        if (!status) return status;
        result = handle;
        return core::Status::ok();
    }

    core::Status isInstanceOf(const DexTypeRequest& request,
                              DexRegister object, bool& result) override {
        return context_.isInstanceOf(callerDex_, request.typeIndex, object, result);
    }

    bool describeTypeCheck(uint32_t typeIndex, DexRegister object,
                           std::string& out) const override {
        std::string target;
        if (!context_.cachedTypeDescriptor(callerDex_, typeIndex, target)) return false;
        out = "target " + binaryClassName(target);
        const auto* value = context_.object(object);
        out += value == nullptr
                   ? ", object handle is not a live object"
                   : ", object class " + binaryClassName(value->classDescriptor);
        return true;
    }

    core::Status newArray(const DexTypeRequest& request, uint32_t length,
                          DexRegister& result) override {
        AndroidObjectHandle handle = 0;
        auto status = context_.newArray(callerDex_, request.typeIndex, length, handle);
        result = handle;
        return status;
    }
    core::Status arrayLength(DexRegister array, uint32_t& result) override {
        return context_.arrayLength(array, result);
    }
    core::Status arrayElementKind(DexRegister array, DexValueKind& result) override {
        return context_.arrayElementKind(array, result);
    }
    core::Status arrayElementWidth(DexRegister array, uint32_t& result) override {
        return context_.arrayElementWidth(array, result);
    }
    core::Status readArrayElement(DexRegister array, uint32_t index, DexResult& result) override {
        return context_.readArrayElement(array, index, result);
    }
    core::Status writeArrayElement(DexRegister array, uint32_t index, const DexResult& value) override {
        return context_.writeArrayElement(array, index, value);
    }

    core::Status readStaticField(const DexFieldRequest& request, DexResult& result) override {
        return context_.readStaticField(callerDex_, request.fieldIndex, result);
    }
    core::Status writeStaticField(const DexFieldRequest& request, const DexResult& value) override {
        return context_.writeStaticField(callerDex_, request.fieldIndex, value);
    }
    core::Status readInstanceField(const DexFieldRequest& request, DexRegister object, DexResult& result) override {
        return context_.readInstanceField(callerDex_, request.fieldIndex, object, result);
    }
    core::Status writeInstanceField(const DexFieldRequest& request, DexRegister object, const DexResult& value) override {
        return context_.writeInstanceField(callerDex_, request.fieldIndex, object, value);
    }

private:
    AndroidExecutionContext& context_;
    const LoadedDex& callerDex_;
    uint32_t depth_ = 0;
};


core::Status AndroidExecutionContext::raiseJavaException(
    std::string_view classDescriptor, std::string_view message) {
    if (classDescriptor.empty())
        return invalid("Android Java exception descriptor is empty");
    if (pendingExceptionHandle_ != 0)
        return core::Status::error(core::StatusCode::InternalError,
                                   "Android Java exception raised while another exception is pending");

    AndroidObjectHandle exception = 0;
    auto status = allocateObject(std::string(classDescriptor), exception);
    if (!status) return status;
    auto* state = mutableObject(exception);
    if (state == nullptr)
        return invalid("Android Java exception allocation lost state");
    state->stringValue.assign(message);
    pendingExceptionHandle_ = exception;

    std::string detail = "Android Java exception: ";
    detail.append(classDescriptor);
    if (!message.empty()) {
        detail.append(": ");
        detail.append(message);
    }
    return core::Status::error(core::StatusCode::InvalidArgument, std::move(detail));
}

core::Status AndroidExecutionContext::dispatchInvoke(const LoadedDex& callerDex,
                                                      const DexInvokeRequest& request,
                                                      uint32_t depth,
                                                      DexResult& result) {
    if (depth > config_.maximumCallDepth) {
        return unsupported("Android interpreted call depth exceeded runtime limit");
    }

    DexMethodReference reference;
    auto status = cachedMethodReference(callerDex, request.methodIndex, reference);
    if (!status) return status;

    const LoadedDex* targetDex = nullptr;
    DexMethodDefinition targetMethod;

    // AndroidX transitions are presentation-only work. Interpreting the full
    // TransitionManager capture/animation pipeline recursively walks the entire
    // semantic View tree on the UI thread and can turn a simple navigation tap
    // into seconds of guest execution. Mosaic presents the resulting state
    // directly, so treat delayed transitions as zero-duration transitions while
    // leaving all state mutations after this call in guest code untouched.
    if (request.kind == DexInvokeKind::Static &&
        reference.classDescriptor == "Landroidx/transition/TransitionManager;" &&
        ((reference.name == "beginDelayedTransition" &&
          (reference.prototypeDescriptor == "(Landroid/view/ViewGroup;)V" ||
           reference.prototypeDescriptor == "(Landroid/view/ViewGroup;Landroidx/transition/Transition;)V")) ||
         (reference.name == "endTransitions" &&
          reference.prototypeDescriptor == "(Landroid/view/ViewGroup;)V"))) {
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (request.kind != DexInvokeKind::Static) {
        if (request.argumentWords.empty())
            return invalid("Android instance invoke has no receiver: " + methodIdentity(reference));
        if (request.argumentWords[0] == 0) {
            return raiseJavaException(
                "Ljava/lang/NullPointerException;",
                "null receiver at dex pc " + std::to_string(request.dexPc) +
                    ": " + methodIdentity(reference));
        }
    }

    switch (request.kind) {
        case DexInvokeKind::Virtual:
        case DexInvokeKind::Interface: {
            if (const auto* receiver = object(request.argumentWords[0]);
                receiver != nullptr && receiver->kind == AndroidObjectKind::Annotation &&
                request.argumentWords.size() == 1) {
                if (auto found = receiver->bundleValues.find(reference.name);
                    found != receiver->bundleValues.end()) {
                    result = found->second;
                    return core::Status::ok();
                }
            }
            if (auto* receiver = mutableObject(request.argumentWords[0]);
                receiver != nullptr && receiver->kind == AndroidObjectKind::KotlinLazy) {
                if (reference.name == "isInitialized" &&
                    reference.prototypeDescriptor == "()Z" && request.argumentWords.size() == 1) {
                    result.kind = DexValueKind::Int32;
                    result.bits = receiver->intValue != 0 ? 1u : 0u;
                    return core::Status::ok();
                }
                if (reference.name == "getValue" &&
                    reference.prototypeDescriptor == "()Ljava/lang/Object;" &&
                    request.argumentWords.size() == 1) {
                    if (receiver->intValue == 0) {
                        const AndroidObjectHandle initializer = receiver->relatedHandle;
                        if (initializer == 0 || object(initializer) == nullptr)
                            return invalid("Kotlin Lazy lost its initializer");
                        const LoadedDex* initializerDex = nullptr;
                        DexMethodDefinition initializerMethod;
                        std::string frameworkClass;
                        status = resolveVirtualTarget(initializer, "invoke", "()Ljava/lang/Object;",
                                                      initializerDex, initializerMethod, frameworkClass);
                        if (!status) return status;
                        DexResult value;
                        if (initializerDex != nullptr) {
                            const DexRegister incoming[] = {initializer};
                            status = executeDefinedMethodInternal(*initializerDex, initializerMethod,
                                                                 incoming, depth, value);
                        } else {
                            DexMethodReference invokeReference;
                            invokeReference.classDescriptor = frameworkClass.empty()
                                ? "Lkotlin/jvm/functions/Function0;" : frameworkClass;
                            invokeReference.name = "invoke";
                            invokeReference.prototypeDescriptor = "()Ljava/lang/Object;";
                            const DexRegister incoming[] = {initializer};
                            DexInvokeRequest proxyRequest{DexInvokeKind::Interface, 0, request.dexPc, incoming};
                            status = dispatchFramework(invokeReference, proxyRequest, value);
                        }
                        if (!status) return status;
                        if (value.kind != DexValueKind::ObjectReference)
                            return invalid("Kotlin Lazy initializer returned a non-object value");
                        receiver = mutableObject(request.argumentWords[0]);
                        if (receiver == nullptr) return invalid("Kotlin Lazy handle became invalid");
                        receiver->bundleValues["value"] = value;
                        receiver->intValue = 1;
                    }
                    result = receiver->bundleValues["value"];
                    return core::Status::ok();
                }
            }
            std::string frameworkClass;
            status = resolveVirtualTarget(request.argumentWords[0], reference.name,
                                          reference.prototypeDescriptor,
                                          targetDex, targetMethod, frameworkClass);
            if (!status) return status;
            if (targetDex != nullptr) {
                return executeDefinedMethodInternal(*targetDex, targetMethod,
                                                    request.argumentWords, depth, result);
            }
            if (!isFrameworkDescriptor(reference.classDescriptor) && !frameworkClass.empty()) {
                reference.classDescriptor = std::move(frameworkClass);
            }
            return dispatchFrameworkObserved(reference, request, result);
        }

        case DexInvokeKind::Super:
        case DexInvokeKind::Direct:
        case DexInvokeKind::Static:
            if (request.kind == DexInvokeKind::Static && reference.name != "<clinit>") {
                status = ensureClassInitialized(reference.classDescriptor);
                if (!status) return status;
            }
            status = findAppMethod(reference.classDescriptor, reference.name,
                                   reference.prototypeDescriptor, targetDex, targetMethod);
            if (status) {
                return executeDefinedMethodInternal(*targetDex, targetMethod,
                                                    request.argumentWords, depth, result);
            }
            if (status.code != core::StatusCode::NotFound) return status;
            return dispatchFrameworkObserved(reference, request, result);
    }

    return unsupported("Android invoke dispatch category is unsupported");
}

core::Status AndroidExecutionContext::executeDefinedMethodInternal(
    const LoadedDex& dex,
    const DexMethodDefinition& method,
    std::span<const DexRegister> incomingWords,
    uint32_t depth,
    DexResult& result) {
    result = {};
    if (depth > config_.maximumCallDepth) {
        return unsupported("Android interpreted call depth exceeded runtime limit");
    }
    if ((method.accessFlags & kAccAbstract) != 0) {
        return unsupported("Android attempted to execute an abstract application method");
    }
    if ((method.accessFlags & kAccNative) != 0) {
        if (method.codeOffset != 0) {
            return invalid("Android native DEX method unexpectedly has a code_item");
        }
        auto invoker = nativeMethodInvoker_.lock();
        if (!invoker) {
            return unsupported("Android application native/JNI method has no attached native invoker");
        }
        return invoker->invokeNativeMethod(method, incomingWords, result);
    }
    if (method.codeOffset == 0) {
        return invalid("Android non-native application method has no code_item");
    }

    DexCodeItemView code;
    auto status = parseDexCodeItem(dex.bytes, method.codeOffset, code);
    if (!status) return status;
    if (incomingWords.size() != code.insSize) {
        return invalid("Android interpreted call argument words do not match code_item ins_size");
    }

    DexFrame frame;
    frame.registers.resize(code.registersSize, 0);
    const size_t firstIncoming = frame.registers.size() - code.insSize;
    std::copy(incomingWords.begin(), incomingWords.end(),
              frame.registers.begin() + static_cast<std::ptrdiff_t>(firstIncoming));

    // A handler that answers void for a non-void method leaves the following move-result
    // without a value, which aborts the caller. Tracing the mismatch names the exact method.
    const bool tracingInvokes = std::getenv("MOSAIC_TRACE_INVOKE") != nullptr;
    if (tracingInvokes) {
        invokeTraceStack_.push_back(method.classDescriptor + "->" + method.name +
                                    method.prototypeDescriptor);
    }
    MethodDelegate delegate(*this, dex, depth);
    DexInterpreterOutcome outcome;
    status = interpretDexCode(code, frame, &delegate,
                              config_.maximumStepsPerMethod, outcome);
    if (!status) {
        return core::Status::error(
            status.code,
            "Android DEX method " + method.classDescriptor + "->" + method.name +
                method.prototypeDescriptor + ": " + status.message);
    }
    const bool throwTrace = tracingInvokes && outcome.exit == DexInterpreterExit::Threw;
    if (throwTrace) {
        // The escaping method chain is the only way to see which framework call produced the
        // value the application rejected, so it is printed before the stack unwinds.
        std::fprintf(stderr, "invoke-threw: %s\n", invokeTraceStack_.back().c_str());
        if (!recentFrameworkDispatches_.empty()) {
            std::fprintf(stderr, "  recent framework answers:\n");
            for (const auto& entry : recentFrameworkDispatches_)
                std::fprintf(stderr, "    %s\n", entry.c_str());
        }
        for (auto entry = invokeTraceStack_.rbegin(); entry != invokeTraceStack_.rend(); ++entry)
            std::fprintf(stderr, "  at %s\n", entry->c_str());
    }
    if (tracingInvokes && !invokeTraceStack_.empty()) invokeTraceStack_.pop_back();
    if (outcome.exit == DexInterpreterExit::Threw) {
        if (outcome.result.kind != DexValueKind::ObjectReference || outcome.result.bits == 0)
            return invalid("Android interpreted method produced an invalid Java exception");
        if (pendingExceptionHandle_ != 0)
            return core::Status::error(core::StatusCode::InternalError,
                                       "Android pending Java exception was not consumed before unwind");
        pendingExceptionHandle_ = static_cast<AndroidObjectHandle>(outcome.result.bits);
        std::string detail = "Android Java exception escaped interpreted method";
        if (const auto* exception = object(pendingExceptionHandle_); exception != nullptr) {
            detail.append(": ");
            detail.append(exception->classDescriptor);
            if (!exception->stringValue.empty()) {
                detail.append(": ");
                detail.append(exception->stringValue);
            }
        }
        return core::Status::error(core::StatusCode::InvalidArgument, std::move(detail));
    }
    if (outcome.exit != DexInterpreterExit::Returned) {
        return core::Status::error(core::StatusCode::InternalError,
                                   "Android interpreted method ended without a return");
    }
    result = outcome.result;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::executeDefinedMethod(
    std::string_view dexEntryName,
    const DexMethodDefinition& method,
    std::span<const DexRegister> incomingWords,
    DexResult& result) {
    const auto* dex = dexByName(dexEntryName);
    if (dex == nullptr) {
        return core::Status::error(core::StatusCode::NotFound,
                                   "Android method owner DEX is not loaded");
    }
    return executeDefinedMethodInternal(*dex, method, incomingWords, 0, result);
}

core::Status AndroidExecutionContext::executeActivityOnCreate(
    std::string_view launcherClassDescriptor,
    const DexApkMethodDefinition& method,
    AndroidObjectHandle activity,
    AndroidObjectHandle savedInstanceState) {
    auto* objectInfo = mutableObject(activity);
    if (objectInfo == nullptr || objectInfo->classDescriptor != launcherClassDescriptor) {
        return invalid("Android launcher Activity handle has the wrong runtime class");
    }
    objectInfo->kind = AndroidObjectKind::Activity;

    const DexRegister incoming[] = {activity, savedInstanceState};
    DexResult result;
    auto status = executeDefinedMethod(method.dexEntryName, method.method, incoming, result);
    if (!status) return status;
    if (result.kind != DexValueKind::Void) {
        return invalid("Android Activity.onCreate returned a non-void value");
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::executeActivityLifecycleCallback(
    AndroidObjectHandle activity, std::string_view callbackName) {
    const auto* activityObject = object(activity);
    if (activityObject == nullptr || activityObject->kind != AndroidObjectKind::Activity)
        return invalid("Android Activity lifecycle callback receiver is invalid");
    if (callbackName != "onStart" && callbackName != "onResume" &&
        callbackName != "onPause" && callbackName != "onStop" &&
        callbackName != "onRestart" && callbackName != "onDestroy")
        return invalid("Android Activity lifecycle callback name is unsupported");

    const LoadedDex* dex = nullptr;
    DexMethodDefinition method;
    std::string frameworkClass;
    auto status = resolveVirtualTarget(activity, callbackName, "()V",
                                       dex, method, frameworkClass);
    if (!status) return status;

    const DexRegister incoming[] = {activity};
    DexResult result;
    if (dex != nullptr) {
        status = executeDefinedMethodInternal(*dex, method, incoming, 0, result);
    } else {
        DexMethodReference reference;
        reference.classDescriptor = frameworkClass.empty()
            ? std::string("Landroid/app/Activity;") : frameworkClass;
        reference.name = std::string(callbackName);
        reference.prototypeDescriptor = "()V";
        DexInvokeRequest request;
        request.kind = DexInvokeKind::Virtual;
        request.argumentWords = incoming;
        status = dispatchFramework(reference, request, result);
    }
    if (!status) return status;
    if (result.kind != DexValueKind::Void)
        return invalid("Android Activity lifecycle callback returned a non-void value");
    return core::Status::ok();
}


}  // namespace mosaic::android
