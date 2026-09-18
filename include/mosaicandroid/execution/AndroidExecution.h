/*
 * Mosaic — Android interpreted execution context.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Module: package-scoped DEX execution, object handles and semantic framework
 *         dispatch above the register interpreter. APK bytes are loaded once
 *         per execution context and platform behavior remains in Mosaic.
 * AOSP references:
 * - platform/art/runtime/interpreter
 * - platform/art/runtime/class_linker
 * - platform/art/libdexfile/dex
 * - platform/frameworks/base/core/java/android/app/Activity.java
 * - platform/frameworks/base/core/java/android/view/SurfaceView.java
 * - platform/frameworks/base/core/java/android/view/Surface.java
 * Changelog:
 * - 2026-09-01: add weak native-method invocation boundary for ACC_NATIVE DEX
 * methods.
 * - 2026-09-01: expose loaded-DEX class/method lookup for JNI registration.
 * - 2026-08-31: retain production platform backend through Surface/NDK
 * lifetimes.
 * - 2026-08-31: expose retained Surface native-window ownership for JNI/NDK
 * handles.
 * - 2026-08-31: expose one SurfaceView/Holder/Surface materialization
 * operation.
 * - 2026-08-31: bind SurfaceView/SurfaceHolder/Surface to Mosaic
 * AndroidNativeWindow.
 * - 2026-08-31: cache method/type/string lookups after validated DEX load.
 * - 2026-08-31: add string/view semantic object state for basic Activity
 * content.
 * - 2026-08-31: initial recursive app/framework invoke executor.
 */
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <mosaic/core/Status.h>
#include <mosaicandroid/dex/DexInterpreter.h>
#include <mosaicandroid/dex/DexMetadata.h>
#include <mosaicandroid/graphics/AndroidNativeWindow.h>

namespace mosaic::android {

class AndroidPlatformBackend;
class AndroidNativeMethodInvoker;
class AndroidResourceTable;
struct AndroidBinaryXmlNode;

using AndroidObjectHandle = uint32_t;

enum class AndroidObjectKind : uint8_t {
  Generic,
  String,
  Class,
  ReflectMethod,
  Annotation,
  KotlinLazy,
  Boolean,
  Integer,
  ObjectArray,
  ContentResolver,
  Bundle,
  Activity,
  View,
  TextView,
  SurfaceView,
  SurfaceHolder,
  Surface,
  Application,
  WebView,
  ReflectField,
};

struct AndroidRuntimeProfile {
  // Virtual Android platform identity. AOSP Build.VERSION reads these from
  // ro.build.version.* system properties; Mosaic keeps them host-neutral.
  uint32_t sdkInt = 37;
  std::string release = "17";
  std::string androidId = "4d6f736169630001";
  std::string localeLanguage = "en";
  std::string localeCountry = "US";
  std::string buildBrand = "Mosaic";
  std::string buildDevice = "mosaic";
  std::string buildModel = "Mosaic Virtual Device";
  std::string buildProduct = "mosaic";
  std::string buildManufacturer = "CTRLZer0";
  std::string buildHardware = "mosaic";
  std::string buildBoard = "mosaic";
  std::string buildId = "MOSAIC";
  std::string buildType = "userdebug";
  std::string buildTags = "dev-keys";
  std::string buildFingerprint =
      "mosaic/mosaic/mosaic:17/MOSAIC/1:userdebug/dev-keys";
  bool lowRamDevice = false;
  uint32_t availableProcessors = 8;
  uint32_t memoryClassMb = 512;
  uint32_t densityDpi = 320;
  uint32_t screenWidthDp = 0;
  uint32_t screenHeightDp = 0;
  uint32_t smallestScreenWidthDp = 0;
  uint32_t uiMode = 0x11;   // UI_MODE_TYPE_NORMAL | UI_MODE_NIGHT_NO
  uint32_t orientation = 0; // Derived from runtime dimensions when unset.
  float fontScale = 1.0f;
};

struct AndroidExecutionConfig {
  std::filesystem::path apkPath;
  std::string applicationClassDescriptor = "Landroid/app/Application;";
  std::string packageName;
  std::string activityLabel;
  uint32_t activityConfigChanges = 0;
  uint32_t themeResource = 0;
  AndroidRuntimeProfile profile;
  std::vector<std::string> dexEntries;
  std::unordered_map<std::string, std::string> dexClassProviders;
  uint32_t maximumCallDepth = 128;
  uint64_t maximumStepsPerMethod = 1'000'000;
  uint32_t maximumObjects = 65'536;
};

struct AndroidObjectInfo {
  AndroidObjectHandle handle = 0;
  AndroidObjectKind kind = AndroidObjectKind::Generic;
  std::string classDescriptor;
  std::string stringValue;
  std::string textValue;
  // Optional opaque resource payload already materialized by the runtime. Host
  // presenters use this for assets such as BitmapDrawable without reopening the APK.
  std::vector<uint8_t> bytePayload;
  int32_t intValue = 0;
  uint64_t longValue = 0;
  std::string arrayDescriptor;
  std::vector<DexResult> arrayElements;
  std::vector<AndroidObjectHandle> objectList;
  std::unordered_map<AndroidObjectHandle, AndroidObjectHandle> objectMap;
  bool mapAccessOrder = false;
  std::unordered_map<std::string, DexResult> bundleValues;
  std::unordered_map<uint32_t, DexResult> indexedValues;
  std::unordered_map<uint32_t, uint8_t> indexedValueTypes;
  std::unordered_map<std::string, std::string> preferenceTypes;
  std::unordered_set<std::string> removedPreferenceKeys;
  bool clearPreferences = false;
  AndroidObjectHandle iteratorOwner = 0;
  uint32_t iteratorIndex = 0;
  int32_t iteratorLastIndex = -1;
  bool iteratorReverse = false;
  // Listener registrations grouped by callback family. Observer-like framework objects
  // (android.view.ViewTreeObserver and friends) keep one ordered list per callback kind.
  std::unordered_map<std::string, std::vector<AndroidObjectHandle>> listenerGroups;
  uint32_t viewID = 0;
  AndroidObjectHandle contextHandle = 0;
  AndroidObjectHandle clickListenerHandle = 0;
  AndroidObjectHandle longClickListenerHandle = 0;
  AndroidObjectHandle touchListenerHandle = 0;
  AndroidObjectHandle hoverListenerHandle = 0;
  AndroidObjectHandle keyListenerHandle = 0;
  // TextView keeps an ordered list of TextWatcher instances; registration is observable
  // through the guards that re-register or remove themselves.
  std::vector<AndroidObjectHandle> textWatchers;
  AndroidObjectHandle editableFactoryHandle = 0;
  AndroidObjectHandle focusChangeListenerHandle = 0;
  AndroidObjectHandle createContextMenuListenerHandle = 0;
  AndroidObjectHandle receiveContentListenerHandle = 0;
  AndroidObjectHandle receiveContentMimeTypesHandle = 0;
  AndroidObjectHandle factoryHandle = 0;
  AndroidObjectHandle factory2Handle = 0;
  AndroidObjectHandle privateFactoryHandle = 0;
  bool factorySet = false;
  std::vector<AndroidObjectHandle> factory2Chain;
  AndroidObjectHandle callbackHandle = 0;
  std::vector<AndroidObjectHandle> children;
  std::vector<AndroidObjectHandle> lifecycleCallbacks;
  std::vector<AndroidObjectHandle> attachStateListeners;
  std::vector<AndroidObjectHandle> layoutChangeListeners;
  std::vector<AndroidObjectHandle> unhandledKeyListeners;
  AndroidObjectHandle relatedHandle = 0;
  std::unordered_map<std::string, DexResult> instanceFields;
};

struct AndroidActivityWindowBinding {
  AndroidWindowID windowID = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t screenWidth = 0;
  uint32_t screenHeight = 0;
  std::string inputKey;
};

struct AndroidFrameworkDispatchEvidence {
  std::string symbol;
  uint64_t hits = 0;
  bool supported = false;
};

enum class AndroidPointerAction : uint8_t {
  Down = 0,
  Up = 1,
  Move = 2,
  Cancel = 3,
};

class DexIndex;

class AndroidExecutionContext {
public:
  AndroidExecutionContext() = default;

  /// Libraries requested through System.loadLibrary/load, in request order.
  const std::vector<std::string> &requestedNativeLibraries() const {
    return requestedNativeLibrariesOrder_;
  }
  /// Lets the session answer whether a library exists in the installed package (base archive
  /// plus configuration splits) before the linker is asked for it.
  void setNativeLibraryAvailability(std::function<bool(const std::string &)> probe) {
    nativeLibraryAvailable_ = std::move(probe);
  }
  AndroidExecutionContext(const AndroidExecutionContext &) = delete;
  AndroidExecutionContext &operator=(const AndroidExecutionContext &) = delete;

  static core::Status create(AndroidExecutionConfig config,
                             AndroidPlatformBackend *backend,
                             std::shared_ptr<AndroidExecutionContext> &out);
  static core::Status create(AndroidExecutionConfig config,
                             std::shared_ptr<AndroidPlatformBackend> backend,
                             std::shared_ptr<AndroidExecutionContext> &out);

  core::Status allocateObject(std::string_view classDescriptor,
                              AndroidObjectHandle &out);
  core::Status constructObject(AndroidObjectHandle object);
  core::Status initializeApplication();
  AndroidObjectHandle applicationHandle() const noexcept {
    return applicationHandle_;
  }
  const AndroidObjectInfo *object(AndroidObjectHandle handle) const noexcept;

  /// JNI/class-linker consumers reuse the already loaded DEX images instead of
  /// reopening the APK or maintaining a second metadata index.
  core::Status resolveApplicationClass(std::string_view classDescriptor,
                                       DexClassDefinition &out) const;
  core::Status resolveApplicationMethod(std::string_view classDescriptor,
                                        std::string_view name,
                                        std::string_view prototype,
                                        DexMethodDefinition &out) const;

  /// Installs the package-scoped provider for ACC_NATIVE methods. Ownership is
  /// weak by design: the JNI/native runtime may own this execution context and
  /// attaching it here must never form a reference cycle.
  void setNativeMethodInvoker(
      std::shared_ptr<AndroidNativeMethodInvoker> invoker) noexcept {
    nativeMethodInvoker_ = std::move(invoker);
  }

  core::Status bindActivityWindow(AndroidObjectHandle activity,
                                  AndroidActivityWindowBinding binding);
  core::Status materializeSurfaceView(AndroidObjectHandle context,
                                      AndroidObjectHandle &surfaceView,
                                      AndroidObjectHandle &holder,
                                      AndroidObjectHandle &surface);

  AndroidNativeWindow *
  nativeWindowForSurface(AndroidObjectHandle surface) noexcept;
  const AndroidNativeWindow *
  nativeWindowForSurface(AndroidObjectHandle surface) const noexcept;
  std::shared_ptr<AndroidNativeWindow>
  retainNativeWindowForSurface(AndroidObjectHandle surface) const noexcept;

  AndroidObjectHandle contentViewHandle() const noexcept {
    return contentViewHandle_;
  }
  std::string_view contentViewText() const noexcept;

  /// Dispatches the same View.performClick semantics used by guest DEX code.
  /// Host presenters use this boundary rather than owning Android callbacks.
  core::Status performViewClick(AndroidObjectHandle view, bool &outHandled);

  /// Routes one host pointer event through the semantic Android View tree.
  /// Coordinates use Android's top-left content coordinate system.
  /// Semantic host input: typed text and key presses reach the focused editable widget
  /// through InputFilters, Editable mutation and TextWatcher notifications.
  core::Status performTextInput(std::string_view utf8, bool &handled);
  core::Status performKeyPress(int32_t keyCode, bool &handled);

  core::Status performPointerEvent(AndroidPointerAction action, float x, float y,
                                   bool &outHandled);

  /// Returns the framework methods observed at the guest→framework boundary.
  /// The symbol spelling matches MosaicToolchain's DEX dependency model so the
  /// result can be written directly as --trace/--support input.
  std::vector<AndroidFrameworkDispatchEvidence> frameworkDispatchEvidence() const;
  /// Framework accessors answered by the property bag: values Mosaic stores and returns but
  /// whose layout or rendering effect is not modeled yet.
  const std::unordered_set<std::string> &propertyBagFallbacks() const noexcept {
    return propertyBagFallbacks_;
  }
  /// Framework methods answered with an UnsupportedOperationException because Mosaic has no
  /// semantics for them yet: the guest keeps running, the Toolchain keeps the work queue.
  const std::unordered_set<std::string> &unimplementedFrameworkCalls() const noexcept {
    return unimplementedFrameworkCalls_;
  }
  /// XML attributes of inflated widgets that Mosaic does not apply to semantic state yet.
  const std::unordered_set<std::string> &unappliedViewAttributes() const noexcept {
    return unappliedViewAttributes_;
  }

  /// Executes an Android measure/layout traversal for the current content root.
  /// Width and height are guest pixels for the active Android surface.
  core::Status performViewLayoutPass(uint32_t width, uint32_t height);

  /// Materializes visible adapter-backed content (currently
  /// FragmentStateAdapter/ViewPager2) into the semantic Android view tree. Host
  /// presenters call this before snapshot/render.
  core::Status materializeVisibleAdapterContent(bool &outChanged);

  core::Status executeDefinedMethod(std::string_view dexEntryName,
                                    const DexMethodDefinition &method,
                                    std::span<const DexRegister> incomingWords,
                                    DexResult &result);
  core::Status
  executeActivityOnCreate(std::string_view launcherClassDescriptor,
                          const DexApkMethodDefinition &method,
                          AndroidObjectHandle activity,
                          AndroidObjectHandle savedInstanceState = 0);
  /// Executes a no-argument Activity lifecycle callback through normal virtual
  /// dispatch, so FragmentActivity/AppCompatActivity can advance their internal
  /// lifecycle before the host window state changes.
  core::Status executeActivityLifecycleCallback(AndroidObjectHandle activity,
                                                std::string_view callbackName);

  AndroidPlatformBackend *backend() const noexcept { return backend_; }
  bool ownsBackendLifetime() const noexcept { return backendOwner_ != nullptr; }
  size_t loadedDexCount() const noexcept { return dexFiles_.size(); }

private:
  struct LoadedDex {
    std::string entryName;
    std::vector<uint8_t> bytes;
    // Built on first lookup: class/method resolution then reads an index instead of walking
    // the DEX tables on every dispatch.
    mutable std::shared_ptr<DexIndex> index;
    mutable std::unordered_map<uint32_t, DexMethodReference> methodReferences;
    mutable std::unordered_map<uint32_t, DexFieldReference> fieldReferences;
    mutable std::unordered_map<uint32_t, std::string> typeDescriptors;
    mutable std::unordered_map<uint32_t, AndroidObjectHandle> stringObjects;
  };

  class MethodDelegate;

  static core::Status
  createInternal(AndroidExecutionConfig config, AndroidPlatformBackend *backend,
                 std::shared_ptr<AndroidPlatformBackend> owner,
                 std::shared_ptr<AndroidExecutionContext> &out);

  AndroidObjectInfo *mutableObject(AndroidObjectHandle handle) noexcept;
  core::Status ensureClassInitialized(std::string_view classDescriptor);
  core::Status internString(std::string value, AndroidObjectHandle &out);
  core::Status classObjectForDescriptor(std::string_view descriptor,
                                        AndroidObjectHandle &out);
  core::Status boxedBoolean(bool value, AndroidObjectHandle &out);
  core::Status monitorEnter(AndroidObjectHandle object);
  core::Status monitorExit(AndroidObjectHandle object);
  core::Status cachedMethodReference(const LoadedDex &dex, uint32_t methodIndex,
                                     DexMethodReference &out);
  core::Status cachedFieldReference(const LoadedDex &dex, uint32_t fieldIndex,
                                    DexFieldReference &out);
  core::Status readStaticField(const LoadedDex &dex, uint32_t fieldIndex,
                               DexResult &out);
  core::Status readFrameworkStaticField(const DexFieldReference &reference,
                                        DexResult &out, bool &handled);
  core::Status readJavaStaticField(const DexFieldReference &reference,
                                   DexResult &out, bool &handled);
  core::Status readAndroidBuildStaticField(const DexFieldReference &reference,
                                           DexResult &out, bool &handled);
  core::Status readAndroidOsStaticField(const DexFieldReference &reference,
                                        DexResult &out, bool &handled);
  core::Status
  readAndroidGraphicsStaticField(const DexFieldReference &reference,
                                 DexResult &out, bool &handled);
  core::Status readAndroidUriStaticField(const DexFieldReference &reference,
                                         DexResult &out, bool &handled);
  core::Status readAndroidIntentStaticField(const DexFieldReference &reference,
                                            DexResult &out, bool &handled);
  core::Status
  readAndroidAccessibilityStaticField(const DexFieldReference &reference,
                                      DexResult &out, bool &handled);
  core::Status readAndroidTextStaticField(const DexFieldReference &reference,
                                          DexResult &out, bool &handled);
  core::Status readAndroidViewStaticField(const DexFieldReference &reference,
                                          DexResult &out, bool &handled);
  core::Status writeStaticField(const LoadedDex &dex, uint32_t fieldIndex,
                                const DexResult &value);
  core::Status readInstanceField(const LoadedDex &dex, uint32_t fieldIndex,
                                 AndroidObjectHandle object, DexResult &out);
  core::Status writeInstanceField(const LoadedDex &dex, uint32_t fieldIndex,
                                  AndroidObjectHandle object,
                                  const DexResult &value);
  core::Status cachedTypeDescriptor(const LoadedDex &dex, uint32_t typeIndex,
                                    std::string &out);
  core::Status isInstanceOf(const LoadedDex &dex, uint32_t typeIndex,
                            AndroidObjectHandle object, bool &out);
  core::Status isDescriptorAssignableFrom(std::string_view targetDescriptor,
                                          std::string_view sourceDescriptor,
                                          bool &out) const;
  core::Status newArray(const LoadedDex &dex, uint32_t typeIndex,
                        uint32_t length, AndroidObjectHandle &out);
  core::Status arrayLength(AndroidObjectHandle array, uint32_t &out) const;
  core::Status arrayElementKind(AndroidObjectHandle array,
                                DexValueKind &out) const;
  core::Status arrayElementWidth(AndroidObjectHandle array,
                                 uint32_t &out) const;
  core::Status readArrayElement(AndroidObjectHandle array, uint32_t index,
                                DexResult &out) const;
  core::Status writeArrayElement(AndroidObjectHandle array, uint32_t index,
                                 const DexResult &value);
  core::Status cachedStringObject(const LoadedDex &dex, uint32_t stringIndex,
                                  AndroidObjectHandle &out);
  core::Status ensureWindowDecorView(AndroidObjectHandle window,
                                     AndroidObjectHandle &decorOut);
  core::Status ensureSurfaceForView(AndroidObjectHandle surfaceView,
                                    AndroidObjectHandle &surfaceOut);
  core::Status layoutInflaterForContext(AndroidObjectHandle context,
                                        AndroidObjectHandle &out);
  core::Status inflateLayoutResource(uint32_t resourceID,
                                     AndroidObjectHandle context,
                                     AndroidObjectHandle &rootOut);
  core::Status inflateLayoutResourceForParent(uint32_t resourceID,
                                              AndroidObjectHandle context,
                                              AndroidObjectHandle parent,
                                              bool attach,
                                              AndroidObjectHandle &rootOut);
  core::Status inflateXmlNode(const AndroidBinaryXmlNode &node,
                              AndroidObjectHandle context,
                              AndroidObjectHandle &out);
  /// Resolves an inflated XML attribute through the activity theme and the resource table, so
  /// ?attr/... values (dimensions, colors, drawables) resolve like they do on device. Answers
  /// false when the attribute already carries a concrete value.
  bool resolveInflatedAttribute(uint8_t dataType, uint32_t data, uint8_t &outType,
                                uint32_t &outData);
  core::Status attachInflatedChild(AndroidObjectHandle parent,
                                   AndroidObjectHandle child,
                                   const AndroidBinaryXmlNode &childNode);
  core::Status ensureLayoutParamsForParent(AndroidObjectHandle parent,
                                           AndroidObjectHandle child,
                                           AndroidObjectHandle &paramsOut);
  core::Status measureView(AndroidObjectHandle view, uint32_t widthMeasureSpec,
                           uint32_t heightMeasureSpec);
  core::Status measureChildView(AndroidObjectHandle parent,
                                AndroidObjectHandle child,
                                uint32_t parentWidthMeasureSpec,
                                uint32_t parentHeightMeasureSpec,
                                uint32_t widthUsed = 0, uint32_t heightUsed = 0,
                                bool includeMargins = false);
  core::Status layoutView(AndroidObjectHandle view, int32_t left, int32_t top,
                          int32_t right, int32_t bottom);
  core::Status baseMeasureView(AndroidObjectHandle view,
                               uint32_t widthMeasureSpec,
                               uint32_t heightMeasureSpec);
  core::Status baseLayoutView(AndroidObjectHandle view, bool changed,
                              int32_t left, int32_t top, int32_t right,
                              int32_t bottom);
  AndroidObjectHandle findViewById(AndroidObjectHandle root,
                                   uint32_t viewID) const noexcept;
  core::Status formatStringResource(uint32_t resourceID,
                                    AndroidObjectHandle arguments,
                                    std::string &out) const;
  core::Status materializeDrawable(uint32_t resourceID,
                                   AndroidObjectHandle &out);

  core::Status
  executeDefinedMethodInternal(const LoadedDex &dex,
                               const DexMethodDefinition &method,
                               std::span<const DexRegister> incomingWords,
                               uint32_t depth, DexResult &result);
  core::Status dispatchInvoke(const LoadedDex &callerDex,
                              const DexInvokeRequest &request, uint32_t depth,
                              DexResult &result);
  core::Status raiseJavaException(std::string_view classDescriptor,
                                  std::string_view message = {});
  core::Status dispatchFramework(const DexMethodReference &reference,
                                 const DexInvokeRequest &request,
                                 DexResult &result);
  /// Updates a view's visibility field exactly like View.setVisibility does.
  void setViewVisibility(AndroidObjectHandle viewHandle, uint32_t visibility);

  /// Gives focus to a view and propagates it to its ancestors, firing focus listeners.
  core::Status focusView(AndroidObjectHandle viewHandle);
  /// Deepest focused view in the current content tree, or 0 when nothing holds focus.
  core::Status focusedEditableView(AndroidObjectHandle &out) const;
  /// Runs the widget's TextWatcher list for one edit step.
  core::Status dispatchTextWatchers(AndroidObjectHandle viewHandle,
                                    AndroidObjectHandle editableHandle,
                                    std::string_view methodName, std::u16string &text,
                                    int32_t start, int32_t before, int32_t count);
  /// Applies the widget's InputFilter array to incoming text.
  core::Status applyInputFilters(AndroidObjectHandle viewHandle,
                                 AndroidObjectHandle editableHandle, std::u16string &text);
  /// Applies XML attributes of a framework widget to the semantic state the Java accessors
  /// read; attributes Mosaic does not model are recorded for the Toolchain.
  core::Status applyInflatedViewAttributes(AndroidObjectHandle viewHandle,
                                           const AndroidBinaryXmlNode &node);
  /// Last-resort accessor handling for framework widgets: stores single-parameter setters and
  /// answers primitive getters from that store, recording every fallback for the Toolchain.
  core::Status dispatchFrameworkPropertyBag(const DexMethodReference &reference,
                                            const DexInvokeRequest &request,
                                            DexResult &result, bool &handled);
  core::Status dispatchFrameworkObserved(const DexMethodReference &reference,
                                         const DexInvokeRequest &request,
                                         DexResult &result);
  core::Status dispatchConstructorSemantics(const DexMethodReference &reference,
                                            const DexInvokeRequest &request,
                                            DexResult &result, bool &handled);
  core::Status
  dispatchJavaCollectionSemantics(const DexMethodReference &reference,
                                  const DexInvokeRequest &request,
                                  DexResult &result, bool &handled);
  core::Status dispatchJavaSetSemantics(const DexMethodReference &reference,
                                        const DexInvokeRequest &request,
                                        DexResult &result, bool &handled);
  core::Status dispatchJavaDequeSemantics(const DexMethodReference &reference,
                                          const DexInvokeRequest &request,
                                          DexResult &result, bool &handled);
  core::Status
  dispatchJavaIteratorSemantics(const DexMethodReference &reference,
                                const DexInvokeRequest &request,
                                DexResult &result, bool &handled);
  core::Status refreshJavaMapView(AndroidObjectInfo &view);
  core::Status
  dispatchJavaConcurrentSemantics(const DexMethodReference &reference,
                                  const DexInvokeRequest &request,
                                  DexResult &result, bool &handled);
  core::Status dispatchGeneratedAndroidFrameworkSemantics(
      const DexMethodReference &reference, const DexInvokeRequest &request,
      DexResult &result, bool &handled);
  core::Status
  readGeneratedAndroidStaticField(const DexFieldReference &reference,
                                  DexResult &out, bool &handled);
  core::Status
  dispatchAndroidAnimationSemantics(const DexMethodReference &reference,
                                    const DexInvokeRequest &request,
                                    DexResult &result, bool &handled);
  core::Status dispatchAndroidAppSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result, bool &handled);
  core::Status
  dispatchAndroidGraphicsSemantics(const DexMethodReference &reference,
                                   const DexInvokeRequest &request,
                                   DexResult &result, bool &handled);
  core::Status
  dispatchAndroidPaintSemantics(const DexMethodReference &reference,
                                const DexInvokeRequest &request,
                                DexResult &result, bool &handled);
  core::Status
  dispatchAndroidBlendSemantics(const DexMethodReference &reference,
                                const DexInvokeRequest &request,
                                DexResult &result, bool &handled);
  core::Status
  dispatchAndroidMatrixSemantics(const DexMethodReference &reference,
                                 const DexInvokeRequest &request,
                                 DexResult &result, bool &handled);
  core::Status dispatchAndroidPathSemantics(const DexMethodReference &reference,
                                            const DexInvokeRequest &request,
                                            DexResult &result, bool &handled);
  core::Status
  dispatchAndroidRegionSemantics(const DexMethodReference &reference,
                                 const DexInvokeRequest &request,
                                 DexResult &result, bool &handled);
  core::Status
  dispatchAndroidShapeDrawableSemantics(const DexMethodReference &reference,
                                        const DexInvokeRequest &request,
                                        DexResult &result, bool &handled);
  core::Status
  dispatchAndroidDrawableCoreSemantics(const DexMethodReference &reference,
                                       const DexInvokeRequest &request,
                                       DexResult &result, bool &handled);
  core::Status
  dispatchAndroidFragmentSemantics(const DexMethodReference &reference,
                                   const DexInvokeRequest &request,
                                   DexResult &result, bool &handled);
  core::Status dispatchJavaArraySemantics(const DexMethodReference &reference,
                                          const DexInvokeRequest &request,
                                          DexResult &result, bool &handled);
  core::Status
  dispatchJavaReflectionSemantics(const DexMethodReference &reference,
                                  const DexInvokeRequest &request,
                                  DexResult &result, bool &handled);
  core::Status dispatchJavaCoreSemantics(const DexMethodReference &reference,
                                         const DexInvokeRequest &request,
                                         DexResult &result, bool &handled);
  core::Status dispatchJavaRegexSemantics(const DexMethodReference &reference,
                                          const DexInvokeRequest &request,
                                          DexResult &result, bool &handled);
  core::Status dispatchJavaLocaleSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result, bool &handled);
  core::Status dispatchJavaTextSemantics(const DexMethodReference &reference,
                                         const DexInvokeRequest &request,
                                         DexResult &result, bool &handled);
  core::Status dispatchJavaStringSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result, bool &handled);
  core::Status dispatchJavaCharacterSemantics(const DexMethodReference &reference,
                                              const DexInvokeRequest &request,
                                              DexResult &result, bool &handled);
  core::Status dispatchJavaSystemSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result, bool &handled);
  core::Status dispatchJavaIoSemantics(const DexMethodReference &reference,
                                       const DexInvokeRequest &request,
                                       DexResult &result, bool &handled);
  core::Status dispatchJavaStreamSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result, bool &handled);
  core::Status dispatchJavaNioFileSemantics(const DexMethodReference &reference,
                                            const DexInvokeRequest &request,
                                            DexResult &result, bool &handled);
  core::Status dispatchJavaUtilDateSemantics(const DexMethodReference &reference,
                                             const DexInvokeRequest &request,
                                             DexResult &result, bool &handled);
  core::Status dispatchJavaBitSetSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result, bool &handled);
  core::Status
  dispatchJavaThreadLocalSemantics(const DexMethodReference &reference,
                                   const DexInvokeRequest &request,
                                   DexResult &result, bool &handled);
  core::Status dispatchJavaThreadSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request, DexResult &result,
                                           bool &handled);
  core::Status dispatchJavaThreadStateSemantics(const DexMethodReference &reference,
                                                const DexInvokeRequest &request,
                                                DexResult &result, bool &handled);
  /// Invokes Runnable.run() on the guest, whether the target is an application class or a
  /// framework implementation, so a thread body behaves exactly like a direct call.
  core::Status invokeRunnableRun(AndroidObjectHandle runnable);
  core::Status dispatchJavaObjectsSemantics(const DexMethodReference &reference,
                                            const DexInvokeRequest &request, DexResult &result,
                                            bool &handled);
  /// java.lang.Object.equals / hashCode through the guest, which is what java.util.Objects and
  /// every collection delegate to.
  core::Status invokeObjectEquals(AndroidObjectHandle lhs, AndroidObjectHandle rhs, bool &out);
  core::Status invokeObjectHashCode(AndroidObjectHandle value, int32_t &out);
  /// RuntimeInit installs a default uncaught exception handler in every Android process, so an
  /// application that consults it always finds one.
  core::Status ensureDefaultUncaughtExceptionHandler();
  core::Status dispatchJavaUncaughtHandlerSemantics(const DexMethodReference &reference,
                                                    const DexInvokeRequest &request,
                                                    DexResult &result, bool &handled);
  /// Describes the exception that reached the default handler, when one did.
  const std::string &uncaughtGuestException() const { return uncaughtGuestException_; }

  /// Diagnostic stack of interpreted methods under MOSAIC_TRACE_INVOKE, used to name the
  /// handler that answers void for a non-void method.
  std::vector<std::string> invokeTraceStack_;
  /// Recent framework answers while MOSAIC_TRACE_INVOKE is set, so a downstream null can be
  /// traced back to the call that produced it.
  std::vector<std::string> recentFrameworkDispatches_;
  AndroidObjectHandle defaultUncaughtExceptionHandler_ = 0;
  std::unordered_set<std::string> requestedNativeLibraries_;
  std::vector<std::string> requestedNativeLibrariesOrder_;
  std::function<bool(const std::string &)> nativeLibraryAvailable_;
  std::string uncaughtGuestException_;
  core::Status dispatchKotlinSemantics(const DexMethodReference &reference,
                                       const DexInvokeRequest &request,
                                       DexResult &result, bool &handled);
  core::Status dispatchAndroidOsSemantics(const DexMethodReference &reference,
                                          const DexInvokeRequest &request,
                                          DexResult &result, bool &handled);
  core::Status dispatchAndroidBundleSemantics(const DexMethodReference &reference,
                                              const DexInvokeRequest &request,
                                              DexResult &result, bool &handled);
  core::Status dispatchAndroidViewTreeObserverSemantics(
      const DexMethodReference &reference, const DexInvokeRequest &request,
      DexResult &result, bool &handled);
  /// Invokes one ViewTreeObserver callback family on a single observer.
  core::Status dispatchViewTreeObserverCallbacks(AndroidObjectHandle observerHandle,
                                                 std::string_view group,
                                                 std::string_view methodName,
                                                 std::string_view prototype);
  /// Notifies every ViewTreeObserver in the semantic view tree after a layout pass.
  core::Status dispatchViewTreeObserverGlobalLayout();
  core::Status dispatchAndroidUriSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result, bool &handled);
  core::Status
  dispatchAndroidIntentSemantics(const DexMethodReference &reference,
                                 const DexInvokeRequest &request,
                                 DexResult &result, bool &handled);
  core::Status
  dispatchAndroidComponentNameSemantics(const DexMethodReference &reference,
                                        const DexInvokeRequest &request,
                                        DexResult &result, bool &handled);
  core::Status dispatchAndroidTextSemantics(const DexMethodReference &reference,
                                            const DexInvokeRequest &request,
                                            DexResult &result, bool &handled);
  core::Status
  dispatchAndroidTextStyleSemantics(const DexMethodReference &reference,
                                    const DexInvokeRequest &request,
                                    DexResult &result, bool &handled);
  core::Status
  dispatchAndroidTypedValueSemantics(const DexMethodReference &reference,
                                     const DexInvokeRequest &request,
                                     DexResult &result, bool &handled);
  core::Status dispatchAndroidLogSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result, bool &handled);
  core::Status
  dispatchAndroidGravitySemantics(const DexMethodReference &reference,
                                  const DexInvokeRequest &request,
                                  DexResult &result, bool &handled);
  core::Status
  dispatchAndroidSparseArraySemantics(const DexMethodReference &reference,
                                      const DexInvokeRequest &request,
                                      DexResult &result, bool &handled);
  core::Status
  dispatchAndroidStateSetSemantics(const DexMethodReference &reference,
                                   const DexInvokeRequest &request,
                                   DexResult &result, bool &handled);
  core::Status dispatchAndroidXmlSemantics(const DexMethodReference &reference,
                                           const DexInvokeRequest &request,
                                           DexResult &result, bool &handled);
  core::Status materializeXmlResourceParser(uint32_t resourceID,
                                            AndroidObjectHandle &out);
  core::Status materializeXmlAttributeSet(const AndroidBinaryXmlNode &node,
                                          AndroidObjectHandle &out);
  core::Status materializeAnimationInterpolator(uint32_t resourceID,
                                                AndroidObjectHandle &out);
  core::Status materializeAnimatorResource(uint32_t resourceID,
                                           AndroidObjectHandle &out);
  core::Status populateTypedValue(AndroidObjectHandle typedValue,
                                  uint32_t resourceID, bool resolveReferences);
  core::Status
  dispatchAndroidContentSemantics(const DexMethodReference &reference,
                                  const DexInvokeRequest &request,
                                  DexResult &result, bool &handled);
  core::Status
  dispatchAndroidContextStorageSemantics(const DexMethodReference &reference,
                                         const DexInvokeRequest &request,
                                         DexResult &result, bool &handled);
  core::Status
  dispatchAndroidDatabaseSemantics(const DexMethodReference &reference,
                                   const DexInvokeRequest &request,
                                   DexResult &result, bool &handled);
  core::Status
  dispatchAndroidPreferencesSemantics(const DexMethodReference &reference,
                                      const DexInvokeRequest &request,
                                      DexResult &result, bool &handled);
  core::Status
  dispatchAndroidPackageSemantics(const DexMethodReference &reference,
                                  const DexInvokeRequest &request,
                                  DexResult &result, bool &handled);
  core::Status
  dispatchAndroidResourceSemantics(const DexMethodReference &reference,
                                   const DexInvokeRequest &request,
                                   DexResult &result, bool &handled);
  core::Status
  dispatchAndroidColorStateListSemantics(const DexMethodReference &reference,
                                         const DexInvokeRequest &request,
                                         DexResult &result, bool &handled);
  core::Status materializeColorStateList(uint32_t dataType, uint32_t data,
                                         AndroidObjectHandle &out);
  core::Status
  dispatchAndroidTypedArraySemantics(const DexMethodReference &reference,
                                     const DexInvokeRequest &request,
                                     DexResult &result, bool &handled);
  core::Status
  dispatchAndroidWidgetSemantics(const DexMethodReference &reference,
                                 const DexInvokeRequest &request,
                                 DexResult &result, bool &handled);
  core::Status
  dispatchAndroidWebkitSemantics(const DexMethodReference &reference,
                                 const DexInvokeRequest &request,
                                 DexResult &result, bool &handled);
  core::Status
  dispatchAndroidAccessibilitySemantics(const DexMethodReference &reference,
                                        const DexInvokeRequest &request,
                                        DexResult &result, bool &handled);
  core::Status
  dispatchAndroidLayoutParamsSemantics(const DexMethodReference &reference,
                                       const DexInvokeRequest &request,
                                       DexResult &result, bool &handled);
  core::Status
  dispatchAndroidViewConfigurationSemantics(const DexMethodReference &reference,
                                            const DexInvokeRequest &request,
                                            DexResult &result, bool &handled);
  core::Status
  dispatchAndroidViewCoreSemantics(const DexMethodReference &reference,
                                   const DexInvokeRequest &request,
                                   DexResult &result, bool &handled);
  core::Status dispatchAndroidViewSemantics(const DexMethodReference &reference,
                                            const DexInvokeRequest &request,
                                            DexResult &result, bool &handled);
  core::Status
  dispatchAndroidWindowSemantics(const DexMethodReference &reference,
                                 const DexInvokeRequest &request,
                                 DexResult &result, bool &handled);
  core::Status ensureMainRuntimeThread();
  core::Status findAppMethod(std::string_view classDescriptor,
                             std::string_view name, std::string_view prototype,
                             const LoadedDex *&dex,
                             DexMethodDefinition &method) const;
  core::Status findAppClass(std::string_view classDescriptor,
                            const LoadedDex *&dex,
                            DexClassDefinition &definition) const;
  /// Answers whether a descriptor is a View type the runtime can instantiate as a layout
  /// element: either a class defined by the application DEX or a known framework View.
  core::Status isInflatableViewType(std::string_view classDescriptor, bool &out) const;
  /// Invokes java.util.Comparator.compare through normal guest dispatch (DEX or framework).
  core::Status invokeComparatorCompare(AndroidObjectHandle comparator,
                                       AndroidObjectHandle lhs,
                                       AndroidObjectHandle rhs, int32_t &out);
  /// Invokes java.lang.Comparable.compareTo through normal guest dispatch.
  core::Status invokeNaturalCompare(AndroidObjectHandle lhs, AndroidObjectHandle rhs,
                                    int32_t &out);
  core::Status resolveVirtualTarget(AndroidObjectHandle receiver,
                                    std::string_view name,
                                    std::string_view prototype,
                                    const LoadedDex *&dex,
                                    DexMethodDefinition &method,
                                    std::string &frameworkClass) const;
  const LoadedDex *dexByName(std::string_view entryName) const noexcept;

  AndroidExecutionConfig config_;
  std::shared_ptr<AndroidPlatformBackend> backendOwner_;
  AndroidPlatformBackend *backend_ = nullptr;
  std::weak_ptr<AndroidNativeMethodInvoker> nativeMethodInvoker_;
  std::vector<LoadedDex> dexFiles_;
  std::shared_ptr<AndroidResourceTable> resourceTable_;
  std::vector<AndroidObjectInfo> objects_;
  std::unordered_map<std::string, AndroidObjectHandle> internedStrings_;
  std::unordered_map<std::string, AndroidObjectHandle> classObjects_;
  mutable std::unordered_map<std::string, bool> assignabilityCache_;
  std::unordered_map<AndroidObjectHandle, uint32_t> monitorDepth_;
  std::unordered_map<std::string, DexResult> staticFields_;
  std::unordered_set<std::string> initializedClasses_;
  std::unordered_set<std::string> initializingClasses_;
  std::unordered_map<AndroidObjectHandle, AndroidActivityWindowBinding>
      activityWindows_;
  std::unordered_map<AndroidObjectHandle, AndroidObjectHandle>
      layoutInflaterByContext_;
  std::unordered_map<AndroidObjectHandle, std::shared_ptr<AndroidNativeWindow>>
      surfaceWindows_;
  AndroidObjectHandle contentViewHandle_ = 0;
  uint32_t nextGeneratedViewId_ = 1;
  AndroidObjectHandle applicationHandle_ = 0;
  AndroidObjectHandle pendingExceptionHandle_ = 0;
  bool applicationInitialized_ = false;
  bool applicationInitializing_ = false;
  AndroidObjectHandle mainLooperHandle_ = 0;
  // Stable host identities handed to guests through View.getWindowToken() and
  // View.getKeyDispatcherState() while the content view is attached.
  AndroidObjectHandle windowTokenHandle_ = 0;
  AndroidObjectHandle keyDispatcherStateHandle_ = 0;
  AndroidObjectHandle mainThreadHandle_ = 0;
  // Main-thread Handler handed to attached views through View.getHandler().
  AndroidObjectHandle viewHandlerHandle_ = 0;
  AndroidObjectHandle falseBooleanHandle_ = 0;
  AndroidObjectHandle trueBooleanHandle_ = 0;
  // java.lang.Character.valueOf interns 0..127 the way AOSP's CharacterCache does.
  std::array<AndroidObjectHandle, 128> characterCache_{};
  AndroidObjectHandle defaultLocaleHandle_ = 0;
  AndroidObjectHandle localeListHandle_ = 0;
  AndroidObjectHandle resourcesHandle_ = 0;
  AndroidObjectHandle systemResourcesHandle_ = 0;
  AndroidObjectHandle displayMetricsHandle_ = 0;
  AndroidObjectHandle viewConfigurationHandle_ = 0;
  AndroidObjectHandle configurationHandle_ = 0;
  AndroidObjectHandle runtimeHandle_ = 0;
  std::unordered_map<std::string, AndroidObjectHandle> systemServiceHandles_;
  AndroidObjectHandle packageManagerHandle_ = 0;
  AndroidObjectHandle launcherActivityInfoHandle_ = 0;
  std::unordered_map<std::string, AndroidObjectHandle>
      sharedPreferencesHandles_;
  std::unordered_map<std::string, uint64_t> frameworkDispatchHits_;
  std::unordered_set<std::string> observedFrameworkSupport_;
  std::unordered_set<std::string> propertyBagFallbacks_;
  std::unordered_set<std::string> unimplementedFrameworkCalls_;
  std::unordered_set<std::string> unappliedViewAttributes_;
  AndroidObjectHandle activePointerView_ = 0;
  uint64_t pointerDownTimeMillis_ = 0;
  float pointerX_ = 0.0f;
  float pointerY_ = 0.0f;
};

} // namespace mosaic::android
