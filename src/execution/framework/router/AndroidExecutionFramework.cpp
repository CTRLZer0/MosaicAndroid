/* MosaicAndroid execution: Android and libcore framework semantics. */
#include "../../core/AndroidExecutionInternal.h"
#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/resources/AndroidResources.h>

namespace mosaic::android {
using namespace execution_detail;

#include <cstring>

core::Status
AndroidExecutionContext::dispatchFramework(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result) {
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
    auto status =
        dispatchConstructorSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

#if defined(MOSAIC_ANDROID_HAS_GENERATED_FRAMEWORK)
  {
    bool handled = false;
    auto status = dispatchGeneratedAndroidFrameworkSemantics(reference, request,
                                                             result, handled);
    if (!status || handled)
      return status;

    const bool inheritedInstance = reference.name != "<init>" &&
                                   (request.kind == DexInvokeKind::Virtual ||
                                    request.kind == DexInvokeKind::Super ||
                                    request.kind == DexInvokeKind::Interface) &&
                                   !request.argumentWords.empty();
    if (inheritedInstance) {
      for (const std::string_view generatedBase :
           {std::string_view("Landroid/widget/ImageView;"),
            std::string_view("Landroid/view/View;")}) {
        if (reference.classDescriptor == generatedBase)
          continue;
        bool assignable = false;
        status = isDescriptorAssignableFrom(
            generatedBase, reference.classDescriptor, assignable);
        if (!status)
          return status;
        if (!assignable)
          continue;
        DexMethodReference inherited = reference;
        inherited.classDescriptor.assign(generatedBase);
        status = dispatchGeneratedAndroidFrameworkSemantics(inherited, request,
                                                            result, handled);
        if (!status || handled)
          return status;
      }
    }
  }
#endif

  {
    bool handled = false;
    auto status =
        dispatchAndroidAnimationSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidAppSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidFragmentSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidGraphicsSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidPaintSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidBlendSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidMatrixSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidPathSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidRegionSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchAndroidShapeDrawableSemantics(reference, request,
                                                        result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchAndroidDrawableCoreSemantics(reference, request,
                                                       result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidPackageSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaArraySemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaReflectionSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaCoreSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaRegexSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaLocaleSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaTextSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaStringSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaCharacterSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaSystemSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchJavaIoSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaStreamSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaNioFileSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaUtilDateSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaBitSetSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaObjectsSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaThreadSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaUncaughtHandlerSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaThreadStateSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaThreadLocalSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchKotlinSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidOsSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidBundleSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidViewTreeObserverSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidUriSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidIntentSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchAndroidComponentNameSemantics(reference, request,
                                                        result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidTextSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidTextStyleSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidTypedValueSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidLogSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidGravitySemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchAndroidSparseArraySemantics(reference, request,
                                                      result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidStateSetSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidXmlSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchAndroidContextStorageSemantics(reference, request,
                                                         result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidContentSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidDatabaseSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchAndroidColorStateListSemantics(reference, request,
                                                         result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidResourceSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchAndroidLayoutParamsSemantics(reference, request,
                                                       result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchAndroidAccessibilitySemantics(reference, request,
                                                        result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchAndroidViewConfigurationSemantics(reference, request,
                                                            result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidWidgetSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidViewCoreSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidViewSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidWindowSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchAndroidWebkitSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaConcurrentSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status =
        dispatchJavaCollectionSemantics(reference, request, result, handled);
    if (!status || handled)
      return status;
  }

  if ((reference.classDescriptor == "Landroid/os/Bundle;" ||
       reference.classDescriptor == "Landroid/os/BaseBundle;") &&
      !request.argumentWords.empty()) {
    auto *bundle = mutableObject(request.argumentWords[0]);
    if (bundle == nullptr)
      return invalid("android.os.Bundle receiver is invalid");
    bundle->kind = AndroidObjectKind::Bundle;
    auto keyFrom = [&](AndroidObjectHandle handle,
                       std::string &key) -> core::Status {
      const auto *value = object(handle);
      if (value == nullptr || value->kind != AndroidObjectKind::String)
        return invalid("android.os.Bundle key is not a String");
      key = value->stringValue;
      return core::Status::ok();
    };
    auto lookup = [&](std::string_view key, DexResult &value) -> bool {
      if (auto found = bundle->bundleValues.find(std::string(key));
          found != bundle->bundleValues.end()) {
        value = found->second;
        return true;
      }
      return false;
    };
    if ((reference.name == "putString" || reference.name == "putBundle" ||
         reference.name == "putParcelable" ||
         reference.name == "putSerializable" ||
         reference.name == "putStringArrayList") &&
        request.argumentWords.size() == 3) {
      std::string key;
      auto status = keyFrom(request.argumentWords[1], key);
      if (!status)
        return status;
      bundle->bundleValues[key] =
          DexResult{DexValueKind::ObjectReference, request.argumentWords[2]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if ((reference.name == "putInt" || reference.name == "putBoolean") &&
        request.argumentWords.size() == 3) {
      std::string key;
      auto status = keyFrom(request.argumentWords[1], key);
      if (!status)
        return status;
      bundle->bundleValues[key] =
          DexResult{DexValueKind::Int32, request.argumentWords[2]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "putLong" && request.argumentWords.size() == 4) {
      std::string key;
      auto status = keyFrom(request.argumentWords[1], key);
      if (!status)
        return status;
      const uint64_t value =
          static_cast<uint64_t>(request.argumentWords[2]) |
          (static_cast<uint64_t>(request.argumentWords[3]) << 32u);
      bundle->bundleValues[key] = DexResult{DexValueKind::Wide64, value};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if ((reference.name == "getString" || reference.name == "getBundle" ||
         reference.name == "getParcelable" ||
         reference.name == "getSerializable" ||
         reference.name == "getStringArrayList") &&
        request.argumentWords.size() >= 2) {
      std::string key;
      auto status = keyFrom(request.argumentWords[1], key);
      if (!status)
        return status;
      DexResult stored;
      AndroidObjectHandle fallback =
          request.argumentWords.size() >= 3 ? request.argumentWords[2] : 0;
      result.kind = DexValueKind::ObjectReference;
      result.bits =
          (lookup(key, stored) && stored.kind == DexValueKind::ObjectReference)
              ? stored.bits
              : fallback;
      return core::Status::ok();
    }
    if ((reference.name == "getInt" || reference.name == "getBoolean") &&
        request.argumentWords.size() >= 2) {
      std::string key;
      auto status = keyFrom(request.argumentWords[1], key);
      if (!status)
        return status;
      DexResult stored;
      const uint32_t fallback =
          request.argumentWords.size() >= 3 ? request.argumentWords[2] : 0;
      result.kind = DexValueKind::Int32;
      result.bits = (lookup(key, stored) && stored.kind == DexValueKind::Int32)
                        ? stored.bits
                        : fallback;
      return core::Status::ok();
    }
    if (reference.name == "getLong" && request.argumentWords.size() >= 2) {
      std::string key;
      auto status = keyFrom(request.argumentWords[1], key);
      if (!status)
        return status;
      DexResult stored;
      uint64_t fallback = 0;
      if (request.argumentWords.size() >= 4)
        fallback = static_cast<uint64_t>(request.argumentWords[2]) |
                   (static_cast<uint64_t>(request.argumentWords[3]) << 32u);
      result.kind = DexValueKind::Wide64;
      result.bits = (lookup(key, stored) && stored.kind == DexValueKind::Wide64)
                        ? stored.bits
                        : fallback;
      return core::Status::ok();
    }
    if (reference.name == "containsKey" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)Z" &&
        request.argumentWords.size() == 2) {
      std::string key;
      auto status = keyFrom(request.argumentWords[1], key);
      if (!status)
        return status;
      result.kind = DexValueKind::Int32;
      result.bits = bundle->bundleValues.contains(key) ? 1u : 0u;
      return core::Status::ok();
    }
    if (reference.name == "remove" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)V" &&
        request.argumentWords.size() == 2) {
      std::string key;
      auto status = keyFrom(request.argumentWords[1], key);
      if (!status)
        return status;
      bundle->bundleValues.erase(key);
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
      bundle->bundleValues.clear();
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
      result.kind = DexValueKind::Int32;
      result.bits = static_cast<uint32_t>(bundle->bundleValues.size());
      return core::Status::ok();
    }
    if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
      result.kind = DexValueKind::Int32;
      result.bits = bundle->bundleValues.empty() ? 1u : 0u;
      return core::Status::ok();
    }
    if (reference.name == "putAll" &&
        reference.prototypeDescriptor == "(Landroid/os/Bundle;)V" &&
        request.argumentWords.size() == 2) {
      const auto *other = object(request.argumentWords[1]);
      if (other == nullptr || other->kind != AndroidObjectKind::Bundle)
        return invalid("Bundle.putAll source is invalid");
      for (const auto &[key, value] : other->bundleValues)
        bundle->bundleValues[key] = value;
      result.kind = DexValueKind::Void;
      return core::Status::ok();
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
    if (!status)
      return status;
    const auto *view = object(request.argumentWords[0]);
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
    const auto *holder = object(request.argumentWords[0]);
    if (holder == nullptr || holder->kind != AndroidObjectKind::SurfaceHolder ||
        holder->relatedHandle == 0 ||
        nativeWindowForSurface(holder->relatedHandle) == nullptr) {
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
      return invalid(
          "Context.getString(int) requires receiver and resource ID");
    std::string text;
    auto status = formatStringResource(request.argumentWords[1], 0, text);
    if (!status)
      return status;
    AndroidObjectHandle string = 0;
    status = internString(std::move(text), string);
    if (!status)
      return status;
    result.kind = DexValueKind::ObjectReference;
    result.bits = string;
    return core::Status::ok();
  }

  if ((reference.classDescriptor == "Landroid/app/Activity;" ||
       reference.classDescriptor == "Landroid/content/Context;") &&
      reference.name == "getString" &&
      reference.prototypeDescriptor ==
          "(I[Ljava/lang/Object;)Ljava/lang/String;") {
    if (request.argumentWords.size() != 3)
      return invalid("Context.getString(int,Object[]) requires receiver, "
                     "resource ID and arguments");
    std::string text;
    auto status = formatStringResource(request.argumentWords[1],
                                       request.argumentWords[2], text);
    if (!status)
      return status;
    AndroidObjectHandle string = 0;
    status = internString(std::move(text), string);
    if (!status)
      return status;
    result.kind = DexValueKind::ObjectReference;
    result.bits = string;
    return core::Status::ok();
  }

  if ((reference.classDescriptor == "Landroid/view/View;" ||
       reference.classDescriptor == "Landroid/widget/TextView;") &&
      reference.name == "setOnLongClickListener" &&
      reference.prototypeDescriptor ==
          "(Landroid/view/View$OnLongClickListener;)V") {
    if (request.argumentWords.size() != 2)
      return invalid(
          "View.setOnLongClickListener requires receiver and listener");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr || !isViewKind(view->kind))
      return invalid("View.setOnLongClickListener receiver is not a View");
    if (request.argumentWords[1] != 0 &&
        object(request.argumentWords[1]) == nullptr)
      return invalid("View.setOnLongClickListener listener handle is invalid");
    view->longClickListenerHandle = request.argumentWords[1];
    result.kind = DexValueKind::Void;
    return core::Status::ok();
  }

  // TextView behavior applies to every widget whose class derives from it: a DEX call site
  // names the static receiver type (EditText, AppCompatEditText, MaterialButton, ...), so a
  // descriptor equality test would miss most real callers.
  auto textViewReference = [&](std::string_view descriptor) -> bool {
    if (descriptor == "Landroid/widget/TextView;") return true;
    bool assignable = false;
    const auto status =
        isDescriptorAssignableFrom("Landroid/widget/TextView;", descriptor, assignable);
    return status && assignable;
  };

  // A TextView owns one Editable for its whole lifetime: setText replaces its content rather
  // than the object, which is what guests rely on when they keep the Editable handed out by
  // getText() and mutate it directly.
  constexpr std::string_view kViewTextField = "android.widget.TextView:text";
  auto textEditableForView = [&](AndroidObjectInfo* view,
                                 AndroidObjectHandle& out) -> core::Status {
    out = 0;
    if (const auto found = view->instanceFields.find(std::string(kViewTextField));
        found != view->instanceFields.end() && found->second.bits != 0) {
      out = static_cast<AndroidObjectHandle>(found->second.bits);
      return core::Status::ok();
    }
    const auto status = allocateObject("Landroid/text/SpannableStringBuilder;", out);
    if (!status) return status;
    auto* editable = mutableObject(out);
    if (editable == nullptr) return invalid("TextView Editable allocation lost state");
    editable->stringValue = view->textValue;
    // The editable knows its owner so direct mutations flow back into the widget's text.
    editable->relatedHandle = view->handle;
    view->instanceFields[std::string(kViewTextField)] = {DexValueKind::ObjectReference, out};
    return core::Status::ok();
  };
  // setText has to keep the Editable in sync because the widget reads its own editable back
  // (getText) while guests may hold the object that was handed out earlier.
  auto syncTextViewEditable = [&](AndroidObjectInfo* view) -> core::Status {
    if (const auto found = view->instanceFields.find(std::string(kViewTextField));
        found != view->instanceFields.end() && found->second.bits != 0) {
      if (auto* editable = mutableObject(static_cast<AndroidObjectHandle>(found->second.bits));
          editable != nullptr)
        editable->stringValue = view->textValue;
    }
    return core::Status::ok();
  };

  if (textViewReference(reference.classDescriptor) &&
      reference.name == "getText" &&
      (reference.prototypeDescriptor == "()Landroid/text/Editable;" ||
       reference.prototypeDescriptor == "()Ljava/lang/CharSequence;")) {
    if (request.argumentWords.empty())
      return invalid("TextView.getText requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView.getText receiver is invalid");
    AndroidObjectHandle editable = 0;
    auto status = textEditableForView(view, editable);
    if (!status) return status;
    result = {DexValueKind::ObjectReference, editable};
    return core::Status::ok();
  }

  // Text appearance attributes share one per-widget store so setters and getters agree about
  // layout-affecting values (line spacing, letter spacing, text size, typeface).
  const bool textAppearance = textViewReference(reference.classDescriptor) &&
      ((reference.name == "setFallbackLineSpacing" && reference.prototypeDescriptor == "(Z)V") ||
       (reference.name == "isFallbackLineSpacing" && reference.prototypeDescriptor == "()Z") ||
       (reference.name == "setLineSpacing" && reference.prototypeDescriptor == "(FF)V") ||
       ((reference.name == "getLineSpacingExtra" ||
         reference.name == "getLineSpacingMultiplier") &&
        reference.prototypeDescriptor == "()F") ||
       (reference.name == "setLetterSpacing" && reference.prototypeDescriptor == "(F)V") ||
       (reference.name == "getLetterSpacing" && reference.prototypeDescriptor == "()F") ||
       (reference.name == "setTypeface" && reference.prototypeDescriptor == "(Landroid/graphics/Typeface;)V") ||
       (reference.name == "getTypeface" && reference.prototypeDescriptor == "()Landroid/graphics/Typeface;") ||
       (reference.name == "setTextSize" &&
        (reference.prototypeDescriptor == "(F)V" || reference.prototypeDescriptor == "(IF)V")) ||
       (reference.name == "getTextSize" && reference.prototypeDescriptor == "()F") ||
       (reference.name == "setGravity" && reference.prototypeDescriptor == "(I)V") ||
       (reference.name == "getGravity" && reference.prototypeDescriptor == "()I"));
  if (textAppearance) {
    if (request.argumentWords.empty())
      return invalid("TextView text-appearance access requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView text-appearance receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status) return status;
    if (!textViewReceiver)
      return invalid("TextView text-appearance receiver is not assignable to TextView: " +
                     view->classDescriptor);
    auto storedField = [&](std::string_view name) -> const DexResult* {
      const auto found = view->instanceFields.find(std::string("android.widget.TextView:") +
                                                   std::string(name));
      return found == view->instanceFields.end() ? nullptr : &found->second;
    };
    if (reference.name == "setFallbackLineSpacing" && request.argumentWords.size() == 2) {
      view->instanceFields["android.widget.TextView:fallbackLineSpacing"] =
          {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "isFallbackLineSpacing") {
      const auto* stored = storedField("fallbackLineSpacing");
      result = {DexValueKind::Int32, stored == nullptr || stored->bits != 0 ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "setLineSpacing" && request.argumentWords.size() == 3) {
      view->instanceFields["android.widget.TextView:lineSpacingExtra"] =
          {DexValueKind::Int32, request.argumentWords[1]};
      view->instanceFields["android.widget.TextView:lineSpacingMultiplier"] =
          {DexValueKind::Int32, request.argumentWords[2]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "getLineSpacingExtra") {
      const auto* stored = storedField("lineSpacingExtra");
      result = {DexValueKind::Int32, stored == nullptr ? 0u : stored->bits};
      return core::Status::ok();
    }
    if (reference.name == "getLineSpacingMultiplier") {
      const auto* stored = storedField("lineSpacingMultiplier");
      result = {DexValueKind::Int32, stored == nullptr ? 0x3f800000u : stored->bits};
      return core::Status::ok();
    }
    if (reference.name == "setLetterSpacing" && request.argumentWords.size() == 2) {
      view->instanceFields["android.widget.TextView:letterSpacing"] =
          {DexValueKind::Int32, request.argumentWords[1]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "getLetterSpacing") {
      const auto* stored = storedField("letterSpacing");
      result = {DexValueKind::Int32, stored == nullptr ? 0u : stored->bits};
      return core::Status::ok();
    }
    if (reference.name == "setTypeface" && request.argumentWords.size() == 2) {
      view->instanceFields["android.widget.TextView:typeface"] =
          {DexValueKind::ObjectReference, request.argumentWords[1]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "getTypeface") {
      const auto* stored = storedField("typeface");
      result = {DexValueKind::ObjectReference, stored == nullptr ? 0u : stored->bits};
      return core::Status::ok();
    }
    if (reference.name == "setTextSize") {
      // setTextSize(unit, size) scales the unit through the display density exactly like
      // TextView does before storing pixels; setTextSize(size) is already in scaled pixels.
      uint32_t pixels = reference.prototypeDescriptor == "(IF)V" ? request.argumentWords[2]
                                                                 : request.argumentWords[1];
      if (reference.prototypeDescriptor == "(IF)V") {
        // TypedValue: 0 = px, 1 = dip, 2 = sp, 3 = pt, 4 = in, 5 = mm.
        const uint32_t unit = request.argumentWords[1];
        const float density = static_cast<float>(config_.profile.densityDpi) / 160.0f;
        float size = std::bit_cast<float>(request.argumentWords[2]);
        switch (unit) {
          case 1u:
          case 2u: size *= density; break;
          case 3u: size *= density * (72.0f / 160.0f); break;
          case 4u: size *= density * 160.0f; break;
          case 5u: size *= density * (160.0f / 25.4f); break;
          default: break;
        }
        pixels = std::bit_cast<uint32_t>(size);
        view->instanceFields["android.widget.TextView:textSizeUnit"] =
            {DexValueKind::Int32, unit};
      }
      view->instanceFields["android.widget.TextView:textSizePx"] =
          {DexValueKind::Int32, pixels};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "getTextSize") {
      const auto* stored = storedField("textSizePx");
      result = {DexValueKind::Int32, stored == nullptr ? 0x41800000u : stored->bits};
      return core::Status::ok();
    }
    if (reference.name == "setGravity" && request.argumentWords.size() == 2) {
      view->instanceFields["android.widget.TextView:gravity"] =
          {DexValueKind::Int32, request.argumentWords[1]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "getGravity") {
      const auto* stored = storedField("gravity");
      // TextView defaults to TOP|START, which is what the platform reports before setGravity.
      result = {DexValueKind::Int32, stored == nullptr ? 0x00800033u : stored->bits};
      return core::Status::ok();
    }
  }

  struct TextFlag {
    std::string_view setter;
    std::string_view getter;
    std::string_view name;
  };
  static constexpr TextFlag kTextFlags[] = {
      {"setHorizontallyScrolling", "getHorizontallyScrolling", "horizontallyScrolling"},
      {"setCursorVisible", "isCursorVisible", "cursorVisible"},
      {"setSelectAllOnFocus", "isSelectAllOnFocus", "selectAllOnFocus"},
      {"setTextIsSelectable", "isTextSelectable", "textIsSelectable"},
  };
  if (textViewReference(reference.classDescriptor)) {
    for (const auto& flag : kTextFlags) {
      const bool setter = reference.name == flag.setter &&
                          reference.prototypeDescriptor == "(Z)V" &&
                          request.argumentWords.size() == 2;
      const bool getter = reference.name == flag.getter &&
                          reference.prototypeDescriptor == "()Z" &&
                          request.argumentWords.size() == 1;
      if (!setter && !getter) continue;
      if (request.argumentWords.empty())
        return invalid("TextView flag access requires a receiver");
      auto *view = mutableObject(request.argumentWords[0]);
      if (view == nullptr) return invalid("TextView flag receiver is invalid");
      bool textViewReceiver = false;
      auto status = isDescriptorAssignableFrom(
          "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
      if (!status) return status;
      if (!textViewReceiver)
        return invalid("TextView flag receiver is not assignable to TextView: " +
                       view->classDescriptor);
      const std::string field = std::string("android.widget.TextView:") + std::string(flag.name);
      if (setter) {
        view->instanceFields[field] = {DexValueKind::Int32, request.argumentWords[1] ? 1u : 0u};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
      }
      const auto found = view->instanceFields.find(field);
      result = {DexValueKind::Int32,
                found == view->instanceFields.end() ? 0u : (found->second.bits != 0 ? 1u : 0u)};
      return core::Status::ok();
    }
  }
  if (textViewReference(reference.classDescriptor) &&
      (reference.name == "setImeOptions" || reference.name == "getImeOptions" ||
       reference.name == "setImeActionLabel" || reference.name == "getImeActionId" ||
       reference.name == "setHintTextColor" || reference.name == "getHintTextColor" ||
       reference.name == "setLinkTextColor" || reference.name == "getLinkTextColor") &&
      (reference.prototypeDescriptor == "(I)V" || reference.prototypeDescriptor == "()I")) {
    if (request.argumentWords.empty())
      return invalid("TextView ime/color access requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView ime/color receiver is invalid");
    const std::string field = std::string("android.widget.TextView:") + reference.name.substr(3);
    if (reference.prototypeDescriptor == "(I)V") {
      if (request.argumentWords.size() != 2)
        return invalid("TextView ime/color setter requires the value");
      view->instanceFields[field] = {DexValueKind::Int32, request.argumentWords[1]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    const auto found = view->instanceFields.find(field);
    result = {DexValueKind::Int32, found == view->instanceFields.end() ? 0u : found->second.bits};
    return core::Status::ok();
  }

  if (textViewReference(reference.classDescriptor) &&
      reference.name == "getLayout" &&
      reference.prototypeDescriptor == "()Landroid/text/Layout;" &&
      request.argumentWords.size() == 1) {
    if (request.argumentWords.empty())
      return invalid("TextView.getLayout requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView.getLayout receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status) return status;
    if (!textViewReceiver)
      return invalid("TextView.getLayout receiver is not assignable to TextView: " +
                     view->classDescriptor);
    // One Layout per widget, refreshed from the widget's current text: editors ask for it
    // repeatedly while typing and expect positions to reflect what they last set.
    constexpr std::string_view kLayoutField = "android.widget.TextView:layout";
    AndroidObjectHandle layoutHandle = 0;
    if (const auto found = view->instanceFields.find(std::string(kLayoutField));
        found != view->instanceFields.end() && found->second.bits != 0) {
      layoutHandle = static_cast<AndroidObjectHandle>(found->second.bits);
    } else {
      status = allocateObject("Landroid/text/Layout;", layoutHandle);
      if (!status) return status;
      view->instanceFields[std::string(kLayoutField)] =
          {DexValueKind::ObjectReference, layoutHandle};
    }
    auto *layout = mutableObject(layoutHandle);
    if (layout == nullptr) return invalid("TextView Layout became invalid");
    layout->stringValue = view->textValue;
    layout->relatedHandle = request.argumentWords[0];
    if (const auto textSize = view->instanceFields.find("android.widget.TextView:textSizePx");
        textSize != view->instanceFields.end())
      layout->instanceFields["android.text.Layout:textSizePx"] = textSize->second;
    const auto width = view->instanceFields.find("android.view.View:measuredWidth");
    layout->instanceFields["android.text.Layout:width"] =
        {DexValueKind::Int32, width == view->instanceFields.end() ? 0u : width->second.bits};
    result = {DexValueKind::ObjectReference, layoutHandle};
    return core::Status::ok();
  }

  if (textViewReference(reference.classDescriptor) &&
      (reference.name == "getFilters" || reference.name == "setFilters") &&
      (reference.prototypeDescriptor == "()[Landroid/text/InputFilter;" ||
       reference.prototypeDescriptor == "([Landroid/text/InputFilter;)V")) {
    if (request.argumentWords.empty())
      return invalid("TextView filter access requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView filter receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status) return status;
    if (!textViewReceiver)
      return invalid("TextView filter receiver is not assignable to TextView: " +
                     view->classDescriptor);
    constexpr std::string_view kFiltersField = "android.widget.TextView:filters";
    constexpr std::string_view kInputFilterArray = "[Landroid/text/InputFilter;";
    if (reference.name == "setFilters") {
      if (request.argumentWords.size() != 2)
        return invalid("TextView.setFilters requires the filter array");
      // TextView copies the array it is given (mFilters = Arrays.copyOf(...)), so later
      // mutation of the caller's array must not change the widget's filters.
      const auto* source = object(request.argumentWords[1]);
      if (source == nullptr || source->kind != AndroidObjectKind::ObjectArray)
        return invalid("TextView.setFilters requires an InputFilter[]");
      AndroidObjectHandle copy = 0;
      status = allocateObject(std::string(kInputFilterArray), copy);
      if (!status) return status;
      auto* target = mutableObject(copy);
      if (target == nullptr) return invalid("TextView.setFilters lost array state");
      target->kind = AndroidObjectKind::ObjectArray;
      target->arrayDescriptor = std::string(kInputFilterArray);
      target->arrayElements = source->arrayElements;
      view->instanceFields[std::string(kFiltersField)] = {DexValueKind::ObjectReference, copy};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    // The platform never reports null: an unfiltered TextView answers with an empty array, so
    // callers iterate the result instead of null-checking it.
    AndroidObjectHandle filters = 0;
    if (const auto found = view->instanceFields.find(std::string(kFiltersField));
        found != view->instanceFields.end() && found->second.bits != 0) {
      filters = static_cast<AndroidObjectHandle>(found->second.bits);
    } else {
      status = allocateObject(std::string(kInputFilterArray), filters);
      if (!status) return status;
      auto* empty = mutableObject(filters);
      if (empty == nullptr) return invalid("TextView.getFilters lost array state");
      empty->kind = AndroidObjectKind::ObjectArray;
      empty->arrayDescriptor = std::string(kInputFilterArray);
      view->instanceFields[std::string(kFiltersField)] = {DexValueKind::ObjectReference, filters};
    }
    result = {DexValueKind::ObjectReference, filters};
    return core::Status::ok();
  }

  if (textViewReference(reference.classDescriptor) &&
      (reference.name == "setCustomSelectionActionModeCallback" ||
       reference.name == "getCustomSelectionActionModeCallback") &&
      (reference.prototypeDescriptor == "(Landroid/view/ActionMode$Callback;)V" ||
       reference.prototypeDescriptor == "()Landroid/view/ActionMode$Callback;")) {
    if (request.argumentWords.empty())
      return invalid("TextView selection action-mode callback access requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView selection callback receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status) return status;
    if (!textViewReceiver)
      return invalid("TextView selection callback receiver is not assignable to TextView: " +
                     view->classDescriptor);
    constexpr std::string_view kCallbackField =
        "android.widget.TextView:customSelectionActionModeCallback";
    if (reference.name == "setCustomSelectionActionModeCallback") {
      if (request.argumentWords.size() != 2)
        return invalid("TextView.setCustomSelectionActionModeCallback requires the callback");
      if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
        return invalid("TextView selection callback handle is invalid");
      view->instanceFields[std::string(kCallbackField)] =
          {DexValueKind::ObjectReference, request.argumentWords[1]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    const auto found = view->instanceFields.find(std::string(kCallbackField));
    result = {DexValueKind::ObjectReference, found == view->instanceFields.end() ? 0u : found->second.bits};
    return core::Status::ok();
  }

  if (textViewReference(reference.classDescriptor) &&
      (reference.name == "getInputType" || reference.name == "setInputType" ||
       reference.name == "getRawInputType" || reference.name == "setRawInputType") &&
      (reference.prototypeDescriptor == "()I" || reference.prototypeDescriptor == "(I)V")) {
    if (request.argumentWords.empty())
      return invalid("TextView input-type access requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView input-type receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status) return status;
    if (!textViewReceiver)
      return invalid("TextView input-type receiver is not assignable to TextView: " +
                     view->classDescriptor);
    const bool raw = reference.name == "getRawInputType" || reference.name == "setRawInputType";
    const std::string field = raw ? "android.widget.TextView:rawInputType"
                                  : "android.widget.TextView:inputType";
    if (reference.name == "setInputType" || reference.name == "setRawInputType") {
      if (request.argumentWords.size() != 2)
        return invalid("TextView input-type setter requires the type argument");
      view->instanceFields[field] = {DexValueKind::Int32, request.argumentWords[1]};
      // Android keeps the typed value and the raw value in sync unless a subclass overrides
      // the raw setter, which is exactly what the AppCompat wrappers observe.
      if (!raw) view->instanceFields["android.widget.TextView:rawInputType"] =
          {DexValueKind::Int32, request.argumentWords[1]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    const auto found = view->instanceFields.find(field);
    result = {DexValueKind::Int32, found == view->instanceFields.end() ? 0u : found->second.bits};
    return core::Status::ok();
  }

  if (textViewReference(reference.classDescriptor) &&
      (reference.name == "getKeyListener" || reference.name == "setKeyListener") &&
      (reference.prototypeDescriptor == "()Landroid/text/method/KeyListener;" ||
       reference.prototypeDescriptor == "(Landroid/text/method/KeyListener;)V")) {
    if (request.argumentWords.empty())
      return invalid("TextView key-listener access requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView key-listener receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status) return status;
    if (!textViewReceiver)
      return invalid("TextView key-listener receiver is not assignable to TextView: " +
                     view->classDescriptor);
    if (reference.name == "setKeyListener") {
      if (request.argumentWords.size() != 2)
        return invalid("TextView.setKeyListener requires the listener argument");
      if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
        return invalid("TextView.setKeyListener received an invalid listener handle");
      view->keyListenerHandle = request.argumentWords[1];
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    result = {DexValueKind::ObjectReference, view->keyListenerHandle};
    return core::Status::ok();
  }

  if (textViewReference(reference.classDescriptor) &&
      (reference.name == "getPaint" || reference.name == "setPaintFlags" ||
       reference.name == "getPaintFlags")) {
    if (request.argumentWords.empty())
      return invalid("TextView paint access requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView paint receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status) return status;
    if (!textViewReceiver)
      return invalid("TextView paint receiver is not assignable to TextView: " +
                     view->classDescriptor);
    // Every TextView owns one TextPaint instance that carries text appearance flags, so the
    // accessors have to observe the same object the widget mutates. TextView.getPaint()
    // returns android.text.TextPaint, a Paint subclass, and guests cast it accordingly.
    constexpr std::string_view kViewPaintField = "android.widget.TextView:paint";
    AndroidObjectHandle paintHandle = 0;
    if (const auto found = view->instanceFields.find(std::string(kViewPaintField));
        found != view->instanceFields.end() && found->second.bits != 0) {
      paintHandle = static_cast<AndroidObjectHandle>(found->second.bits);
    } else {
      status = allocateObject("Landroid/text/TextPaint;", paintHandle);
      if (!status) return status;
      view->instanceFields[std::string(kViewPaintField)] =
          {DexValueKind::ObjectReference, paintHandle};
      auto *paint = mutableObject(paintHandle);
      if (paint == nullptr) return invalid("TextView TextPaint allocation lost state");
      paint->instanceFields["android.graphics.Paint:flags"] = {DexValueKind::Int32, 0u};
      paint->instanceFields["android.graphics.Paint:color"] = {DexValueKind::Int32, 0xff000000u};
      paint->instanceFields["android.graphics.Paint:alpha"] = {DexValueKind::Int32, 255u};
      // The widget's paint starts from the view's text size so painters that read
      // getTextSize() see the same value the layout pass measures with.
      if (const auto textSize = view->instanceFields.find("android.widget.TextView:textSizePx");
          textSize != view->instanceFields.end())
        paint->instanceFields["android.graphics.Paint:textSize"] = textSize->second;
    }
    if (reference.name == "getPaint" &&
        (reference.prototypeDescriptor == "()Landroid/text/TextPaint;" ||
         reference.prototypeDescriptor == "()Landroid/graphics/Paint;")) {
      result = {DexValueKind::ObjectReference, paintHandle};
      return core::Status::ok();
    }
    auto *paint = mutableObject(paintHandle);
    if (paint == nullptr) return invalid("TextView Paint became invalid");
    if (reference.name == "setPaintFlags" &&
        reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
      paint->instanceFields["android.graphics.Paint:flags"] = {DexValueKind::Int32,
                                                               request.argumentWords[1]};
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "getPaintFlags" &&
        reference.prototypeDescriptor == "()I" && request.argumentWords.size() == 1) {
      const auto found = paint->instanceFields.find("android.graphics.Paint:flags");
      result = {DexValueKind::Int32, found == paint->instanceFields.end() ? 0u : found->second.bits};
      return core::Status::ok();
    }
  }

  if (textViewReference(reference.classDescriptor) &&
      (reference.name == "setEditableFactory" || reference.name == "getEditableFactory") &&
      (reference.prototypeDescriptor == "(Landroid/text/Editable$Factory;)V" ||
       reference.prototypeDescriptor == "()Landroid/text/Editable$Factory;")) {
    if (request.argumentWords.empty())
      return invalid("TextView editable-factory access requires a receiver");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr) return invalid("TextView editable-factory receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status) return status;
    if (!textViewReceiver)
      return invalid("TextView editable-factory receiver is not assignable to TextView: " +
                     view->classDescriptor);
    if (reference.name == "setEditableFactory") {
      if (request.argumentWords.size() != 2)
        return invalid("TextView.setEditableFactory requires the factory argument");
      if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
        return invalid("TextView.setEditableFactory received an invalid factory handle");
      // The factory is retained exactly like the platform does; Mosaic creates editables
      // through the same class the default factory produces until a guest factory needs to
      // participate in the text pipeline.
      view->editableFactoryHandle = request.argumentWords[1];
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    result = {DexValueKind::ObjectReference, view->editableFactoryHandle};
    return core::Status::ok();
  }

  if (textViewReference(reference.classDescriptor) &&
      (reference.name == "addTextChangedListener" ||
       reference.name == "removeTextChangedListener") &&
      reference.prototypeDescriptor == "(Landroid/text/TextWatcher;)V") {
    if (request.argumentWords.size() != 2)
      return invalid("TextView text-watcher registration requires receiver and watcher");
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr)
      return invalid("TextView text-watcher receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status) return status;
    if (!textViewReceiver)
      return invalid("TextView text-watcher receiver is not assignable to TextView: " +
                     view->classDescriptor);
    if (request.argumentWords[1] != 0 && object(request.argumentWords[1]) == nullptr)
      return invalid("TextView text-watcher handle is invalid");
    if (reference.name == "addTextChangedListener") {
      // TextView accepts duplicate registrations, and AndroidX helpers rely on being able
      // to remove exactly the instance they added.
      view->textWatchers.push_back(request.argumentWords[1]);
    } else {
      std::erase(view->textWatchers, request.argumentWords[1]);
    }
    result.kind = DexValueKind::Void;
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Landroid/widget/TextView;" &&
      reference.name == "setText" && reference.prototypeDescriptor == "(I)V") {
    if (request.argumentWords.size() != 2) {
      return invalid("TextView.setText(int) requires receiver and resource ID");
    }
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr)
      return invalid("TextView.setText(int) receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status)
      return status;
    if (!textViewReceiver)
      return invalid(
          "TextView.setText(int) receiver is not assignable to TextView: " +
          view->classDescriptor);
    std::string text;
    status = resolveAndroidFrameworkString(request.argumentWords[1], text);
    if (!status) {
      const auto decoded = decodeAndroidResourceID(request.argumentWords[1]);
      if (decoded.package == 0x7fu) {
        return unsupported(
            "TextView.setText app resource requires resources.arsc resolution");
      }
      return status;
    }
    view->textValue = std::move(text);
    auto syncStatus = syncTextViewEditable(view);
    if (!syncStatus) return syncStatus;
    result.kind = DexValueKind::Void;
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Landroid/widget/TextView;" &&
      reference.name == "setText" &&
      reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)V") {
    if (request.argumentWords.size() != 2) {
      return invalid("TextView.setText requires receiver and CharSequence");
    }
    auto *view = mutableObject(request.argumentWords[0]);
    if (view == nullptr)
      return invalid("TextView.setText receiver is invalid");
    bool textViewReceiver = false;
    auto status = isDescriptorAssignableFrom(
        "Landroid/widget/TextView;", view->classDescriptor, textViewReceiver);
    if (!status)
      return status;
    if (!textViewReceiver)
      return invalid(
          "TextView.setText receiver is not assignable to TextView: " +
          view->classDescriptor);
    if (request.argumentWords[1] == 0) {
      view->textValue.clear();
    } else {
      const auto *text = object(request.argumentWords[1]);
      if (text == nullptr || text->kind != AndroidObjectKind::String) {
        return unsupported(
            "TextView.setText currently supports String CharSequence values");
      }
      view->textValue = text->stringValue;
    }
    auto syncStatus = syncTextViewEditable(view);
    if (!syncStatus) return syncStatus;
    result.kind = DexValueKind::Void;
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Landroid/app/Activity;" &&
      reference.name == "setContentView" &&
      reference.prototypeDescriptor == "(I)V") {
    if (request.argumentWords.size() != 2 || request.argumentWords[0] == 0 ||
        request.argumentWords[1] == 0) {
      return invalid("Activity.setContentView(int) requires Activity and "
                     "layout resource ID");
    }
    const auto *activity = object(request.argumentWords[0]);
    if (activity == nullptr || activity->kind != AndroidObjectKind::Activity) {
      return invalid(
          "Activity.setContentView(int) receiver is not an Activity");
    }
    AndroidObjectHandle root = 0;
    auto status = inflateLayoutResource(request.argumentWords[1],
                                        request.argumentWords[0], root);
    if (!status)
      return status;
    contentViewHandle_ = root;
    result.kind = DexValueKind::Void;
    return core::Status::ok();
  }

  if (reference.name == "findViewById" &&
      reference.prototypeDescriptor == "(I)Landroid/view/View;" &&
      request.argumentWords.size() == 2 && request.argumentWords[0] != 0) {
    const auto *receiver = object(request.argumentWords[0]);
    if (receiver == nullptr)
      return invalid("findViewById receiver is invalid");
    AndroidObjectHandle searchRoot = request.argumentWords[0];
    if (receiver->kind == AndroidObjectKind::Activity)
      searchRoot = contentViewHandle_;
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
    const auto *activity = object(request.argumentWords[0]);
    const auto *view = object(request.argumentWords[1]);
    if (activity == nullptr || activity->kind != AndroidObjectKind::Activity ||
        view == nullptr || !isViewKind(view->kind)) {
      return invalid(
          "Activity.setContentView received incompatible object handles");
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
    if (!status)
      return status;
    auto *resolverObject = mutableObject(resolver);
    if (resolverObject == nullptr)
      return invalid("ContentResolver allocation lost object handle");
    resolverObject->contextHandle = request.argumentWords[0];
    result.kind = DexValueKind::ObjectReference;
    result.bits = resolver;
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Landroid/provider/Settings$Secure;" &&
      reference.name == "getString" &&
      reference.prototypeDescriptor ==
          "(Landroid/content/ContentResolver;Ljava/lang/String;)Ljava/lang/"
          "String;") {
    if (request.argumentWords.size() != 2) {
      return invalid(
          "Settings.Secure.getString requires ContentResolver and name");
    }
    const auto *resolver = object(request.argumentWords[0]);
    const auto *name = object(request.argumentWords[1]);
    if (resolver == nullptr ||
        resolver->kind != AndroidObjectKind::ContentResolver ||
        name == nullptr || name->kind != AndroidObjectKind::String) {
      return invalid("Settings.Secure.getString arguments are invalid");
    }
    if (name->stringValue != "android_id") {
      return unsupported("Settings.Secure key is not implemented: " +
                         name->stringValue);
    }
    AndroidObjectHandle value = 0;
    auto status = internString(config_.profile.androidId, value);
    if (!status)
      return status;
    result.kind = DexValueKind::ObjectReference;
    result.bits = value;
    return core::Status::ok();
  }

  if (reference.name == "getApplicationContext" &&
      reference.prototypeDescriptor == "()Landroid/content/Context;" &&
      !request.argumentWords.empty() && request.argumentWords[0] != 0) {
    auto status = initializeApplication();
    if (!status)
      return status;
    result.kind = DexValueKind::ObjectReference;
    result.bits = applicationHandle_;
    return core::Status::ok();
  }

  // invoke-interface carries the interface owner in the DEX method reference,
  // while framework semantics are generally implemented on the concrete
  // receiver. Re-dispatch once using the runtime descriptor so CharSequence,
  // List, Map, Drawable.Callback and similar framework interfaces share their
  // concrete APIs.
  if (request.kind == DexInvokeKind::Interface &&
      !request.argumentWords.empty()) {
    const auto *receiver = object(request.argumentWords[0]);
    if (receiver != nullptr && !receiver->classDescriptor.empty() &&
        receiver->classDescriptor != reference.classDescriptor) {
      DexMethodReference concreteReference = reference;
      concreteReference.classDescriptor = receiver->classDescriptor;
      return dispatchFramework(concreteReference, request, result);
    }
  }

  const bool objectFallback =
      !request.argumentWords.empty() &&
      ((reference.name == "hashCode" &&
        reference.prototypeDescriptor == "()I") ||
       (reference.name == "equals" &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)Z") ||
       (reference.name == "getClass" &&
        reference.prototypeDescriptor == "()Ljava/lang/Class;") ||
       (reference.name == "toString" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;"));
  if (objectFallback && object(request.argumentWords[0]) != nullptr) {
    DexMethodReference objectReference = reference;
    objectReference.classDescriptor = "Ljava/lang/Object;";
    bool handled = false;
    auto status =
        dispatchJavaCoreSemantics(objectReference, request, result, handled);
    if (!status || handled)
      return status;
  }

  {
    bool handled = false;
    auto status = dispatchFrameworkPropertyBag(reference, request, result, handled);
    if (!status || handled) return status;
  }

  return unsupported(
      std::string("Android framework method is not implemented yet: ") +
      methodIdentity(reference));
}

} // namespace mosaic::android
