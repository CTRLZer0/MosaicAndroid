/* MosaicAndroid execution: constructor semantics. */
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::dispatchConstructorSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.name != "<init>" || request.argumentWords.empty())
        return core::Status::ok();
    handled = true;

        auto* receiver = mutableObject(request.argumentWords[0]);
        if (receiver == nullptr) return invalid("Android constructor receiver is invalid");

        bool throwableConstructor = false;
        auto throwableStatus = isDescriptorAssignableFrom(
            "Ljava/lang/Throwable;", reference.classDescriptor, throwableConstructor);
        if (!throwableStatus) return throwableStatus;
        if (throwableConstructor &&
            (reference.prototypeDescriptor == "()V" ||
             reference.prototypeDescriptor == "(Ljava/lang/String;)V" ||
             reference.prototypeDescriptor == "(Ljava/lang/Throwable;)V" ||
             reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/Throwable;)V")) {
            receiver->stringValue.clear();
            receiver->relatedHandle = 0;
            if ((reference.prototypeDescriptor == "(Ljava/lang/String;)V" ||
                 reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/Throwable;)V") &&
                request.argumentWords.size() >= 2 && request.argumentWords[1] != 0) {
                const auto* message = object(request.argumentWords[1]);
                if (message == nullptr || message->kind != AndroidObjectKind::String)
                    return invalid("Throwable(String) requires a String message");
                receiver->stringValue = message->stringValue;
            }
            if (reference.prototypeDescriptor == "(Ljava/lang/Throwable;)V" &&
                request.argumentWords.size() == 2) {
                receiver->relatedHandle = request.argumentWords[1];
            } else if (reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/Throwable;)V" &&
                       request.argumentWords.size() == 3) {
                receiver->relatedHandle = request.argumentWords[2];
            }
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }

        if ((reference.classDescriptor == "Landroid/os/Bundle;" ||
             reference.classDescriptor == "Landroid/os/BaseBundle;") &&
            reference.prototypeDescriptor == "()V") {
            receiver->kind = AndroidObjectKind::Bundle;
            receiver->bundleValues.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/os/Bundle;" &&
            reference.prototypeDescriptor == "(Landroid/os/Bundle;)V" &&
            request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr || source->kind != AndroidObjectKind::Bundle)
                return invalid("Bundle(Bundle) source is invalid");
            receiver->kind = AndroidObjectKind::Bundle;
            receiver->bundleValues = source->bundleValues;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/content/ComponentName;" &&
            reference.prototypeDescriptor == "(Landroid/content/Context;Ljava/lang/Class;)V" &&
            request.argumentWords.size() == 3) {
            if (request.argumentWords[1] == 0)
                return invalid("ComponentName(Context, Class) requires a non-null Context");
            const auto* klass = object(request.argumentWords[2]);
            if (klass == nullptr || klass->kind != AndroidObjectKind::Class)
                return invalid("ComponentName(Context, Class) requires a java.lang.Class");
            receiver->stringValue = config_.packageName;
            receiver->textValue = klass->stringValue;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/content/ComponentName;" &&
            reference.prototypeDescriptor == "(Landroid/content/Context;Ljava/lang/String;)V" &&
            request.argumentWords.size() == 3) {
            if (request.argumentWords[1] == 0)
                return invalid("ComponentName(Context, String) requires a non-null Context");
            const auto* className = object(request.argumentWords[2]);
            if (className == nullptr || className->kind != AndroidObjectKind::String)
                return invalid("ComponentName(Context, String) requires a String class name");
            receiver->stringValue = config_.packageName;
            receiver->textValue = className->stringValue;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/content/ComponentName;" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;)V" &&
            request.argumentWords.size() == 3) {
            const auto* packageName = object(request.argumentWords[1]);
            const auto* className = object(request.argumentWords[2]);
            if (packageName == nullptr || packageName->kind != AndroidObjectKind::String ||
                className == nullptr || className->kind != AndroidObjectKind::String)
                return invalid("ComponentName(String, String) requires String arguments");
            receiver->stringValue = packageName->stringValue;
            receiver->textValue = className->stringValue;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/widget/TextView;" &&
            reference.prototypeDescriptor == "(Landroid/content/Context;)V") {
            if (request.argumentWords.size() != 2 || request.argumentWords[1] == 0)
                return invalid("TextView(Context) requires a non-null Context");
            receiver->kind = AndroidObjectKind::TextView;
            receiver->contextHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/view/SurfaceView;" &&
            reference.prototypeDescriptor == "(Landroid/content/Context;)V") {
            if (request.argumentWords.size() != 2 || request.argumentWords[1] == 0)
                return invalid("SurfaceView(Context) requires a non-null Context");
            const auto* context = object(request.argumentWords[1]);
            if (context == nullptr || context->kind != AndroidObjectKind::Activity)
                return invalid("SurfaceView(Context) currently requires an Activity Context");
            receiver->kind = AndroidObjectKind::SurfaceView;
            receiver->contextHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/view/View;" &&
            reference.prototypeDescriptor == "(Landroid/content/Context;)V") {
            if (request.argumentWords.size() != 2 || request.argumentWords[1] == 0)
                return invalid("View(Context) requires a non-null Context");
            receiver->kind = AndroidObjectKind::View;
            receiver->contextHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        const bool frameworkViewConstructor =
            (reference.classDescriptor.starts_with("Landroid/view/") ||
             reference.classDescriptor.starts_with("Landroid/widget/")) &&
            (reference.prototypeDescriptor == "(Landroid/content/Context;)V" ||
             reference.prototypeDescriptor == "(Landroid/content/Context;Landroid/util/AttributeSet;)V" ||
             reference.prototypeDescriptor == "(Landroid/content/Context;Landroid/util/AttributeSet;I)V" ||
             reference.prototypeDescriptor == "(Landroid/content/Context;Landroid/util/AttributeSet;II)V");
        if (frameworkViewConstructor) {
            if (request.argumentWords.size() < 2 || request.argumentWords[1] == 0)
                return invalid("Android View constructor requires a non-null Context");
            const auto* context = object(request.argumentWords[1]);
            if (context == nullptr) return invalid("Android View constructor Context is invalid");
            bool isContext = false;
            auto status = isDescriptorAssignableFrom("Landroid/content/Context;",
                                                     context->classDescriptor, isContext);
            if (!status) return status;
            if (!isContext) return invalid("Android View constructor argument is not a Context");
            if (!isViewKind(receiver->kind)) receiver->kind = AndroidObjectKind::View;
            receiver->contextHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }

        if (reference.classDescriptor == "Ljava/util/concurrent/atomic/AtomicReference;" &&
            (reference.prototypeDescriptor == "()V" ||
             reference.prototypeDescriptor == "(Ljava/lang/Object;)V")) {
            receiver->relatedHandle = request.argumentWords.size() > 1 ? request.argumentWords[1] : 0;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Ljava/util/concurrent/atomic/AtomicInteger;" &&
            (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(I)V")) {
            receiver->intValue = request.argumentWords.size() > 1
                ? static_cast<int32_t>(request.argumentWords[1]) : 0;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Ljava/util/concurrent/atomic/AtomicBoolean;" &&
            (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(Z)V")) {
            receiver->intValue = request.argumentWords.size() > 1 && request.argumentWords[1] != 0 ? 1 : 0;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Ljava/util/Random;" &&
            (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(J)V")) {
            constexpr uint64_t kMultiplier = 0x5deece66dULL;
            constexpr uint64_t kMask = (1ULL << 48u) - 1u;
            uint64_t seed = 0x4d6f73616963ULL ^ static_cast<uint64_t>(request.argumentWords[0]);
            if (request.argumentWords.size() == 3) {
                seed = static_cast<uint64_t>(request.argumentWords[1]) |
                       (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
            }
            receiver->longValue = (seed ^ kMultiplier) & kMask;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.classDescriptor == "Ljava/lang/ref/WeakReference;" ||
             reference.classDescriptor == "Ljava/lang/ref/Reference;") &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)V" &&
            request.argumentWords.size() == 2) {
            receiver->relatedHandle = request.argumentWords[1];
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/util/Property;" &&
            reference.prototypeDescriptor == "(Ljava/lang/Class;Ljava/lang/String;)V" &&
            request.argumentWords.size() == 3) {
            const auto* type = object(request.argumentWords[1]);
            const auto* name = object(request.argumentWords[2]);
            if (type == nullptr || type->kind != AndroidObjectKind::Class ||
                name == nullptr || name->kind != AndroidObjectKind::String)
                return invalid("android.util.Property constructor requires Class and String");
            receiver->relatedHandle = request.argumentWords[1];
            receiver->stringValue = name->stringValue;
            receiver->textValue = type->stringValue;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Ljava/lang/Enum;" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;I)V" &&
            request.argumentWords.size() == 3) {
            const auto* name = object(request.argumentWords[1]);
            if (name == nullptr || name->kind != AndroidObjectKind::String)
                return invalid("java.lang.Enum constructor requires String name");
            receiver->stringValue = name->stringValue;
            receiver->intValue = static_cast<int32_t>(request.argumentWords[2]);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (isJavaMapDescriptor(reference.classDescriptor) &&
            (reference.prototypeDescriptor == "()V" ||
             reference.prototypeDescriptor == "(I)V" ||
             reference.prototypeDescriptor == "(IF)V" ||
             reference.prototypeDescriptor == "(IFZ)V")) {
            receiver->objectMap.clear();
            receiver->objectList.clear();
            receiver->mapAccessOrder = reference.prototypeDescriptor == "(IFZ)V" &&
                                       request.argumentWords.size() == 4 &&
                                       request.argumentWords[3] != 0;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (isJavaListDescriptor(reference.classDescriptor) &&
            (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(I)V")) {
            receiver->objectList.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (isJavaListDescriptor(reference.classDescriptor) &&
            reference.prototypeDescriptor == "(Ljava/util/Collection;)V" && request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr) return invalid("java.util.List(Collection) source is invalid");
            receiver->objectList = source->objectList;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (isJavaSetDescriptor(reference.classDescriptor) && reference.prototypeDescriptor == "()V") {
            receiver->objectList.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (isJavaSetDescriptor(reference.classDescriptor) &&
            reference.prototypeDescriptor == "(Ljava/util/Collection;)V" && request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr) return invalid("java.util.Set(Collection) source is invalid");
            receiver->objectList.clear();
            for (const auto value : source->objectList) {
                if (std::find(receiver->objectList.begin(), receiver->objectList.end(), value) == receiver->objectList.end())
                    receiver->objectList.push_back(value);
            }
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (isJavaDequeDescriptor(reference.classDescriptor) &&
            (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(I)V")) {
            receiver->objectList.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (isJavaDequeDescriptor(reference.classDescriptor) &&
            reference.prototypeDescriptor == "(Ljava/util/Collection;)V" && request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr) return invalid("java.util.ArrayDeque(Collection) source is invalid");
            receiver->objectList = source->objectList;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Landroid/view/View$AccessibilityDelegate;" &&
            reference.prototypeDescriptor == "()V") {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.classDescriptor == "Ljava/lang/Object;" ||
            reference.classDescriptor == "Landroid/content/ContextWrapper;" ||
            reference.classDescriptor == "Landroid/view/ContextThemeWrapper;" ||
            reference.classDescriptor == "Landroid/app/Activity;" ||
            reference.classDescriptor == "Landroid/app/Application;" ||
            reference.classDescriptor == "Landroid/app/Fragment;" ||
            reference.classDescriptor == "Landroid/graphics/drawable/Drawable;" ||
            reference.classDescriptor == "Landroid/graphics/drawable/Drawable$ConstantState;") {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }

    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
