/* MosaicAndroid execution: Android and libcore framework semantics. */
#include <mosaicandroid/resources/AndroidResources.h>
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

#include <cstring>

core::Status AndroidExecutionContext::dispatchFramework(
    const DexMethodReference& reference,
    const DexInvokeRequest& request,
    DexResult& result) {
    result = {};

    if (reference.classDescriptor == "Landroid/app/Activity;" &&
        reference.name == "onCreate" &&
        reference.prototypeDescriptor == "(Landroid/os/Bundle;)V") {
        if (request.argumentWords.size() != 2 || request.argumentWords[0] == 0) {
            return invalid("Activity.onCreate requires receiver and Bundle word");
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    {
        bool handled = false;
        auto status = dispatchConstructorSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }


#if defined(MOSAIC_ANDROID_HAS_GENERATED_FRAMEWORK)
    {
        bool handled = false;
        auto status = dispatchGeneratedAndroidFrameworkSemantics(reference, request, result, handled);
        if (!status || handled) return status;

        const bool inheritedInstance = reference.name != "<init>" &&
            (request.kind == DexInvokeKind::Virtual || request.kind == DexInvokeKind::Super ||
             request.kind == DexInvokeKind::Interface) && !request.argumentWords.empty();
        if (inheritedInstance) {
            for (const std::string_view generatedBase :
                 {std::string_view("Landroid/widget/ImageView;"),
                  std::string_view("Landroid/view/View;")}) {
                if (reference.classDescriptor == generatedBase) continue;
                bool assignable = false;
                status = isDescriptorAssignableFrom(generatedBase, reference.classDescriptor, assignable);
                if (!status) return status;
                if (!assignable) continue;
                DexMethodReference inherited = reference;
                inherited.classDescriptor.assign(generatedBase);
                status = dispatchGeneratedAndroidFrameworkSemantics(inherited, request, result, handled);
                if (!status || handled) return status;
            }
        }
    }
#endif

    {
        bool handled = false;
        auto status = dispatchAndroidAnimationSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidAppSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidFragmentSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidGraphicsSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidPaintSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidBlendSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidMatrixSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidPathSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidRegionSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidDrawableCoreSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidPackageSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaArraySemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaReflectionSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaCoreSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaLocaleSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaTextSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaStringSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaSystemSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaIoSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaBitSetSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaThreadLocalSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchKotlinSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidOsSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidUriSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidIntentSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidComponentNameSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidTextSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidTextStyleSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidTypedValueSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidLogSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidGravitySemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidSparseArraySemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidStateSetSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidXmlSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidContextStorageSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidContentSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidDatabaseSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidColorStateListSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidResourceSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidLayoutParamsSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidAccessibilitySemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidViewConfigurationSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidWidgetSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidViewCoreSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidViewSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidWindowSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchAndroidWebkitSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaConcurrentSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }

    {
        bool handled = false;
        auto status = dispatchJavaCollectionSemantics(reference, request, result, handled);
        if (!status || handled) return status;
    }



    if ((reference.classDescriptor == "Landroid/os/Bundle;" ||
         reference.classDescriptor == "Landroid/os/BaseBundle;") &&
        !request.argumentWords.empty()) {
        auto* bundle = mutableObject(request.argumentWords[0]);
        if (bundle == nullptr) return invalid("android.os.Bundle receiver is invalid");
        bundle->kind = AndroidObjectKind::Bundle;
        auto keyFrom = [&](AndroidObjectHandle handle, std::string& key) -> core::Status {
            const auto* value = object(handle);
            if (value == nullptr || value->kind != AndroidObjectKind::String)
                return invalid("android.os.Bundle key is not a String");
            key = value->stringValue;
            return core::Status::ok();
        };
        auto lookup = [&](std::string_view key, DexResult& value) -> bool {
            if (auto found = bundle->bundleValues.find(std::string(key)); found != bundle->bundleValues.end()) {
                value = found->second;
                return true;
            }
            return false;
        };
        if ((reference.name == "putString" || reference.name == "putBundle" ||
             reference.name == "putParcelable" || reference.name == "putSerializable" ||
             reference.name == "putStringArrayList") && request.argumentWords.size() == 3) {
            std::string key; auto status = keyFrom(request.argumentWords[1], key); if (!status) return status;
            bundle->bundleValues[key] = DexResult{DexValueKind::ObjectReference, request.argumentWords[2]};
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "putInt" || reference.name == "putBoolean") &&
            request.argumentWords.size() == 3) {
            std::string key; auto status = keyFrom(request.argumentWords[1], key); if (!status) return status;
            bundle->bundleValues[key] = DexResult{DexValueKind::Int32, request.argumentWords[2]};
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.name == "putLong" && request.argumentWords.size() == 4) {
            std::string key; auto status = keyFrom(request.argumentWords[1], key); if (!status) return status;
            const uint64_t value = static_cast<uint64_t>(request.argumentWords[2]) |
                                   (static_cast<uint64_t>(request.argumentWords[3]) << 32u);
            bundle->bundleValues[key] = DexResult{DexValueKind::Wide64, value};
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "getString" || reference.name == "getBundle" ||
             reference.name == "getParcelable" || reference.name == "getSerializable" ||
             reference.name == "getStringArrayList") && request.argumentWords.size() >= 2) {
            std::string key; auto status = keyFrom(request.argumentWords[1], key); if (!status) return status;
            DexResult stored;
            AndroidObjectHandle fallback = request.argumentWords.size() >= 3 ? request.argumentWords[2] : 0;
            result.kind = DexValueKind::ObjectReference;
            result.bits = (lookup(key, stored) && stored.kind == DexValueKind::ObjectReference) ? stored.bits : fallback;
            return core::Status::ok();
        }
        if ((reference.name == "getInt" || reference.name == "getBoolean") && request.argumentWords.size() >= 2) {
            std::string key; auto status = keyFrom(request.argumentWords[1], key); if (!status) return status;
            DexResult stored;
            const uint32_t fallback = request.argumentWords.size() >= 3 ? request.argumentWords[2] : 0;
            result.kind = DexValueKind::Int32;
            result.bits = (lookup(key, stored) && stored.kind == DexValueKind::Int32) ? stored.bits : fallback;
            return core::Status::ok();
        }
        if (reference.name == "getLong" && request.argumentWords.size() >= 2) {
            std::string key; auto status = keyFrom(request.argumentWords[1], key); if (!status) return status;
            DexResult stored;
            uint64_t fallback = 0;
            if (request.argumentWords.size() >= 4)
                fallback = static_cast<uint64_t>(request.argumentWords[2]) |
                           (static_cast<uint64_t>(request.argumentWords[3]) << 32u);
            result.kind = DexValueKind::Wide64;
            result.bits = (lookup(key, stored) && stored.kind == DexValueKind::Wide64) ? stored.bits : fallback;
            return core::Status::ok();
        }
        if (reference.name == "containsKey" && reference.prototypeDescriptor == "(Ljava/lang/String;)Z" &&
            request.argumentWords.size() == 2) {
            std::string key; auto status = keyFrom(request.argumentWords[1], key); if (!status) return status;
            result.kind = DexValueKind::Int32; result.bits = bundle->bundleValues.contains(key) ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "remove" && reference.prototypeDescriptor == "(Ljava/lang/String;)V" &&
            request.argumentWords.size() == 2) {
            std::string key; auto status = keyFrom(request.argumentWords[1], key); if (!status) return status;
            bundle->bundleValues.erase(key); result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            bundle->bundleValues.clear(); result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
            result.kind = DexValueKind::Int32; result.bits = static_cast<uint32_t>(bundle->bundleValues.size());
            return core::Status::ok();
        }
        if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
            result.kind = DexValueKind::Int32; result.bits = bundle->bundleValues.empty() ? 1u : 0u;
            return core::Status::ok();
        }
        if (reference.name == "putAll" && reference.prototypeDescriptor == "(Landroid/os/Bundle;)V" &&
            request.argumentWords.size() == 2) {
            const auto* other = object(request.argumentWords[1]);
            if (other == nullptr || other->kind != AndroidObjectKind::Bundle)
                return invalid("Bundle.putAll source is invalid");
            for (const auto& [key, value] : other->bundleValues) bundle->bundleValues[key] = value;
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
    }

    if (reference.classDescriptor == "Landroid/view/SurfaceView;" &&
        reference.name == "getHolder" &&
        reference.prototypeDescriptor == "()Landroid/view/SurfaceHolder;") {
        if (request.argumentWords.size() != 1 || request.argumentWords[0] == 0) {
            return invalid("SurfaceView.getHolder requires a receiver");
        }
        AndroidObjectHandle surface = 0;
        auto status = ensureSurfaceForView(request.argumentWords[0], surface);
        if (!status) return status;
        const auto* view = object(request.argumentWords[0]);
        if (view == nullptr || view->relatedHandle == 0) {
            return invalid("SurfaceView.getHolder lost its SurfaceHolder relation");
        }
        result.kind = DexValueKind::ObjectReference;
        result.bits = view->relatedHandle;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/view/SurfaceHolder;" &&
        reference.name == "getSurface" &&
        reference.prototypeDescriptor == "()Landroid/view/Surface;") {
        if (request.argumentWords.size() != 1 || request.argumentWords[0] == 0) {
            return invalid("SurfaceHolder.getSurface requires a receiver");
        }
        const auto* holder = object(request.argumentWords[0]);
        if (holder == nullptr || holder->kind != AndroidObjectKind::SurfaceHolder ||
            holder->relatedHandle == 0 || nativeWindowForSurface(holder->relatedHandle) == nullptr) {
            return invalid("SurfaceHolder.getSurface has no live Mosaic Surface");
        }
        result.kind = DexValueKind::ObjectReference;
        result.bits = holder->relatedHandle;
        return core::Status::ok();
    }

    if ((reference.classDescriptor == "Landroid/app/Activity;" ||
         reference.classDescriptor == "Landroid/content/Context;") &&
        reference.name == "getString" &&
        reference.prototypeDescriptor == "(I)Ljava/lang/String;") {
        if (request.argumentWords.size() != 2)
            return invalid("Context.getString(int) requires receiver and resource ID");
        std::string text;
        auto status = formatStringResource(request.argumentWords[1], 0, text);
        if (!status) return status;
        AndroidObjectHandle string = 0;
        status = internString(std::move(text), string);
        if (!status) return status;
        result.kind = DexValueKind::ObjectReference;
        result.bits = string;
        return core::Status::ok();
    }

    if ((reference.classDescriptor == "Landroid/app/Activity;" ||
         reference.classDescriptor == "Landroid/content/Context;") &&
        reference.name == "getString" &&
        reference.prototypeDescriptor == "(I[Ljava/lang/Object;)Ljava/lang/String;") {
        if (request.argumentWords.size() != 3)
            return invalid("Context.getString(int,Object[]) requires receiver, resource ID and arguments");
        std::string text;
        auto status = formatStringResource(request.argumentWords[1], request.argumentWords[2], text);
        if (!status) return status;
        AndroidObjectHandle string = 0;
        status = internString(std::move(text), string);
        if (!status) return status;
        result.kind = DexValueKind::ObjectReference;
        result.bits = string;
        return core::Status::ok();
    }

    if ((reference.classDescriptor == "Landroid/view/View;" ||
         reference.classDescriptor == "Landroid/widget/TextView;") &&
        reference.name == "setOnLongClickListener" &&
        reference.prototypeDescriptor == "(Landroid/view/View$OnLongClickListener;)V") {
        if (request.argumentWords.size() != 2)
            return invalid("View.setOnLongClickListener requires receiver and listener");
        auto* view = mutableObject(request.argumentWords[0]);
        if (view == nullptr || !isViewKind(view->kind))
            return invalid("View.setOnLongClickListener receiver is not a View");
        if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
            return invalid("View.setOnLongClickListener listener handle is invalid");
        view->longClickListenerHandle = request.argumentWords[1];
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/widget/TextView;" &&
        reference.name == "setText" &&
        reference.prototypeDescriptor == "(I)V") {
        if (request.argumentWords.size() != 2) {
            return invalid("TextView.setText(int) requires receiver and resource ID");
        }
        auto* view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("TextView.setText(int) receiver is invalid");
        bool textViewReceiver = false;
        auto status = isDescriptorAssignableFrom("Landroid/widget/TextView;",
                                                 view->classDescriptor, textViewReceiver);
        if (!status) return status;
        if (!textViewReceiver)
            return invalid("TextView.setText(int) receiver is not assignable to TextView: " +
                           view->classDescriptor);
        std::string text;
        status = resolveAndroidFrameworkString(request.argumentWords[1], text);
        if (!status) {
            const auto decoded = decodeAndroidResourceID(request.argumentWords[1]);
            if (decoded.package == 0x7fu) {
                return unsupported("TextView.setText app resource requires resources.arsc resolution");
            }
            return status;
        }
        view->textValue = std::move(text);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/widget/TextView;" &&
        reference.name == "setText" &&
        reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)V") {
        if (request.argumentWords.size() != 2) {
            return invalid("TextView.setText requires receiver and CharSequence");
        }
        auto* view = mutableObject(request.argumentWords[0]);
        if (view == nullptr) return invalid("TextView.setText receiver is invalid");
        bool textViewReceiver = false;
        auto status = isDescriptorAssignableFrom("Landroid/widget/TextView;",
                                                 view->classDescriptor, textViewReceiver);
        if (!status) return status;
        if (!textViewReceiver)
            return invalid("TextView.setText receiver is not assignable to TextView: " +
                           view->classDescriptor);
        if (request.argumentWords[1] == 0) {
            view->textValue.clear();
        } else {
            const auto* text = object(request.argumentWords[1]);
            if (text == nullptr || text->kind != AndroidObjectKind::String) {
                return unsupported("TextView.setText currently supports String CharSequence values");
            }
            view->textValue = text->stringValue;
        }
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/app/Activity;" &&
        reference.name == "setContentView" &&
        reference.prototypeDescriptor == "(I)V") {
        if (request.argumentWords.size() != 2 || request.argumentWords[0] == 0 ||
            request.argumentWords[1] == 0) {
            return invalid("Activity.setContentView(int) requires Activity and layout resource ID");
        }
        const auto* activity = object(request.argumentWords[0]);
        if (activity == nullptr || activity->kind != AndroidObjectKind::Activity) {
            return invalid("Activity.setContentView(int) receiver is not an Activity");
        }
        AndroidObjectHandle root = 0;
        auto status = inflateLayoutResource(request.argumentWords[1], request.argumentWords[0], root);
        if (!status) return status;
        contentViewHandle_ = root;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.name == "findViewById" &&
        reference.prototypeDescriptor == "(I)Landroid/view/View;" &&
        request.argumentWords.size() == 2 && request.argumentWords[0] != 0) {
        const auto* receiver = object(request.argumentWords[0]);
        if (receiver == nullptr) return invalid("findViewById receiver is invalid");
        AndroidObjectHandle searchRoot = request.argumentWords[0];
        if (receiver->kind == AndroidObjectKind::Activity) searchRoot = contentViewHandle_;
        if (searchRoot != 0 && receiver->kind != AndroidObjectKind::Activity &&
            !isViewKind(receiver->kind)) {
            return invalid("findViewById receiver is not Activity or View");
        }
        result.kind = DexValueKind::ObjectReference;
        result.bits = findViewById(searchRoot, request.argumentWords[1]);
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/app/Activity;" &&
        reference.name == "setContentView" &&
        reference.prototypeDescriptor == "(Landroid/view/View;)V") {
        if (request.argumentWords.size() != 2 || request.argumentWords[0] == 0 ||
            request.argumentWords[1] == 0) {
            return invalid("Activity.setContentView requires Activity and View");
        }
        const auto* activity = object(request.argumentWords[0]);
        const auto* view = object(request.argumentWords[1]);
        if (activity == nullptr || activity->kind != AndroidObjectKind::Activity ||
            view == nullptr || !isViewKind(view->kind)) {
            return invalid("Activity.setContentView received incompatible object handles");
        }
        contentViewHandle_ = request.argumentWords[1];
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }

    if (reference.name == "getContentResolver" &&
        reference.prototypeDescriptor == "()Landroid/content/ContentResolver;" &&
        !request.argumentWords.empty() && request.argumentWords[0] != 0) {
        if (object(request.argumentWords[0]) == nullptr) {
            return invalid("Context.getContentResolver receiver is invalid");
        }
        AndroidObjectHandle resolver = 0;
        auto status = allocateObject("Landroid/content/ContentResolver;", resolver);
        if (!status) return status;
        auto* resolverObject = mutableObject(resolver);
        if (resolverObject == nullptr) return invalid("ContentResolver allocation lost object handle");
        resolverObject->contextHandle = request.argumentWords[0];
        result.kind = DexValueKind::ObjectReference;
        result.bits = resolver;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/provider/Settings$Secure;" &&
        reference.name == "getString" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/ContentResolver;Ljava/lang/String;)Ljava/lang/String;") {
        if (request.argumentWords.size() != 2) {
            return invalid("Settings.Secure.getString requires ContentResolver and name");
        }
        const auto* resolver = object(request.argumentWords[0]);
        const auto* name = object(request.argumentWords[1]);
        if (resolver == nullptr || resolver->kind != AndroidObjectKind::ContentResolver ||
            name == nullptr || name->kind != AndroidObjectKind::String) {
            return invalid("Settings.Secure.getString arguments are invalid");
        }
        if (name->stringValue != "android_id") {
            return unsupported("Settings.Secure key is not implemented: " + name->stringValue);
        }
        AndroidObjectHandle value = 0;
        auto status = internString(config_.profile.androidId, value);
        if (!status) return status;
        result.kind = DexValueKind::ObjectReference;
        result.bits = value;
        return core::Status::ok();
    }

    if (reference.name == "getApplicationContext" &&
        reference.prototypeDescriptor == "()Landroid/content/Context;" &&
        !request.argumentWords.empty() && request.argumentWords[0] != 0) {
        auto status = initializeApplication();
        if (!status) return status;
        result.kind = DexValueKind::ObjectReference;
        result.bits = applicationHandle_;
        return core::Status::ok();
    }

    const bool objectFallback = !request.argumentWords.empty() &&
        ((reference.name == "hashCode" && reference.prototypeDescriptor == "()I") ||
         (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z") ||
         (reference.name == "getClass" && reference.prototypeDescriptor == "()Ljava/lang/Class;") ||
         (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;"));
    if (objectFallback && object(request.argumentWords[0]) != nullptr) {
        DexMethodReference objectReference = reference;
        objectReference.classDescriptor = "Ljava/lang/Object;";
        bool handled = false;
        auto status = dispatchJavaCoreSemantics(objectReference, request, result, handled);
        if (!status || handled) return status;
    }

    return unsupported(std::string("Android framework method is not implemented yet: ") +
                       methodIdentity(reference));
}


}  // namespace mosaic::android
