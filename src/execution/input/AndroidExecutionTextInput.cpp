/*
 * MosaicAndroid — semantic text input.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Host keyboards reach the guest through this entry point instead of synthesizing MotionEvents:
 * the focused editable widget owns the input pipeline, and Android's contract for that
 * pipeline is InputFilter -> Editable mutation -> TextWatcher notifications. Mosaic runs all
 * three so editors, syntax highlighters and filters observe typing exactly as they do on
 * device; the cursor is tracked with the same Editable the guest reads back.
 */
#include <mosaicandroid/execution/AndroidExecution.h>

#include "../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <bit>
#include <string>
#include <vector>

namespace mosaic::android {
using namespace execution_detail;

namespace {

constexpr std::string_view kEditable = "Landroid/text/Editable;";
constexpr std::string_view kSpannableStringBuilder = "Landroid/text/SpannableStringBuilder;";
constexpr std::string_view kSelectionField = "android.text.Editable:selection";
constexpr std::string_view kTextViewText = "android.widget.TextView:text";

/// Android key codes used by the host bridge.
constexpr int32_t kKeyDel = 67;
constexpr int32_t kKeyEnter = 66;
constexpr int32_t kKeyTab = 61;
constexpr int32_t kKeyDpadLeft = 21;
constexpr int32_t kKeyDpadRight = 22;
constexpr int32_t kKeyMoveHome = 122;
constexpr int32_t kKeyMoveEnd = 123;

bool isEditableDescriptor(std::string_view descriptor) noexcept {
    return descriptor == kEditable || descriptor == kSpannableStringBuilder;
}

}  // namespace

core::Status AndroidExecutionContext::focusedEditableView(AndroidObjectHandle& out) const {
    out = 0;
    if (contentViewHandle_ == 0) return core::Status::ok();
    // Focus propagates to every ancestor, so the caret owner is the *deepest* focused widget
    // that can accept text; picking an ancestor would send typing into a container.
    struct Entry {
        AndroidObjectHandle handle;
        uint32_t depth;
    };
    std::vector<Entry> pending{{contentViewHandle_, 0}};
    std::vector<AndroidObjectHandle> visited;
    uint32_t bestDepth = 0;
    while (!pending.empty()) {
        const Entry current = pending.back();
        pending.pop_back();
        if (std::find(visited.begin(), visited.end(), current.handle) != visited.end()) continue;
        visited.push_back(current.handle);
        const auto* node = object(current.handle);
        if (node == nullptr) continue;
        const auto focused = node->instanceFields.find("android.view.View:hasFocus");
        const bool hasFocus = focused != node->instanceFields.end() && focused->second.bits != 0;
        if (hasFocus) {
            bool textWidget = false;
            auto status = isDescriptorAssignableFrom("Landroid/widget/TextView;",
                                                     node->classDescriptor, textWidget);
            if (!status) return status;
            if (textWidget && (out == 0 || current.depth >= bestDepth)) {
                out = current.handle;
                bestDepth = current.depth;
            }
        }
        for (const auto child : node->children)
            pending.push_back({child, current.depth + 1});
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchTextWatchers(AndroidObjectHandle viewHandle,
                                                           AndroidObjectHandle editableHandle,
                                                           std::string_view methodName,
                                                           std::u16string& text,
                                                           int32_t start, int32_t before,
                                                           int32_t count) {
    const auto* view = object(viewHandle);
    if (view == nullptr || view->textWatchers.empty()) return core::Status::ok();
    // before/onTextChanged receive the text as a CharSequence; afterTextChanged must receive
    // the widget's Editable itself, because listeners cast that argument and keep mutating it.
    AndroidObjectHandle textHandle = editableHandle;
    if (methodName != "afterTextChanged") {
        auto status = internString(encodeUtf16(text), textHandle);
        if (!status) return status;
    }
    auto status = core::Status::ok();
    const std::vector<AndroidObjectHandle> watchers = view->textWatchers;
    for (const auto watcher : watchers) {
        if (watcher == 0 || object(watcher) == nullptr) continue;
        const char* prototype = nullptr;
        if (methodName == "beforeTextChanged") prototype = "(Ljava/lang/CharSequence;III)V";
        else if (methodName == "onTextChanged") prototype = "(Ljava/lang/CharSequence;III)V";
        else if (methodName == "afterTextChanged") prototype = "(Landroid/text/Editable;)V";
        if (prototype == nullptr) continue;
        const LoadedDex* dex = nullptr;
        DexMethodDefinition method;
        std::string frameworkClass;
        status = resolveVirtualTarget(watcher, methodName, prototype, dex, method, frameworkClass);
        if (!status) {
            // A watcher whose method is not resolvable anywhere (typically an interface default
            // we do not model) must not block typing: report it as an unimplemented call.
            unimplementedFrameworkCalls_.insert(std::string("text-watcher:") + std::string(methodName));
            continue;
        }
        DexResult callback;
        if (dex != nullptr) {
            const DexRegister incoming[] = {watcher, textHandle,
                                            static_cast<uint32_t>(start),
                                            static_cast<uint32_t>(before),
                                            static_cast<uint32_t>(count)};
            const size_t words = methodName == "afterTextChanged" ? 2u : 5u;
            status = executeDefinedMethodInternal(*dex, method,
                                                  std::span<const DexRegister>(incoming, words),
                                                  0, callback);
        } else {
            DexMethodReference proxy;
            proxy.classDescriptor = frameworkClass.empty() ? std::string("Ljava/lang/Object;")
                                                           : frameworkClass;
            proxy.name = std::string(methodName);
            proxy.prototypeDescriptor = prototype;
            const DexRegister incoming[] = {watcher, textHandle,
                                            static_cast<uint32_t>(start),
                                            static_cast<uint32_t>(before),
                                            static_cast<uint32_t>(count)};
            const size_t words = methodName == "afterTextChanged" ? 2u : 5u;
            const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0,
                                                std::span<const DexRegister>(incoming, words)};
            status = dispatchFramework(proxy, proxyRequest, callback);
        }
        if (!status) return status;
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::applyInputFilters(AndroidObjectHandle viewHandle,
                                                        AndroidObjectHandle editableHandle,
                                                        std::u16string& text) {
    const auto* view = object(viewHandle);
    if (view == nullptr) return core::Status::ok();
    const auto filtersField = view->instanceFields.find("android.widget.TextView:filters");
    if (filtersField == view->instanceFields.end() || filtersField->second.bits == 0)
        return core::Status::ok();
    const auto* filters = object(static_cast<AndroidObjectHandle>(filtersField->second.bits));
    if (filters == nullptr) return core::Status::ok();
    const auto* editable = object(editableHandle);
    const uint32_t destinationLength =
        editable == nullptr ? 0u : static_cast<uint32_t>(editable->stringValue.size());
    for (const auto& element : filters->arrayElements) {
        if (element.kind != DexValueKind::ObjectReference || element.bits == 0) continue;
        const auto filterHandle = static_cast<AndroidObjectHandle>(element.bits);
        if (object(filterHandle) == nullptr) continue;
        AndroidObjectHandle sourceHandle = 0;
        auto status = internString(encodeUtf16(text), sourceHandle);
        if (!status) return status;
        const LoadedDex* dex = nullptr;
        DexMethodDefinition method;
        std::string frameworkClass;
        // InputFilter.filter(CharSequence source, int start, int end, Spanned dest, int dstart, int dend)
        constexpr std::string_view kFilterPrototype =
            "(Ljava/lang/CharSequence;IILandroid/text/Spanned;II)Ljava/lang/CharSequence;";
        status = resolveVirtualTarget(filterHandle, "filter", kFilterPrototype, dex, method,
                                      frameworkClass);
        if (!status) {
            unimplementedFrameworkCalls_.insert("input-filter:filter");
            continue;
        }
        DexResult filtered;
        const DexRegister words[] = {filterHandle, sourceHandle, 0u,
                                     static_cast<uint32_t>(text.size()), editableHandle,
                                     static_cast<uint32_t>(destinationLength),
                                     static_cast<uint32_t>(destinationLength)};
        if (dex != nullptr) {
            status = executeDefinedMethodInternal(*dex, method, words, 0, filtered);
        } else {
            DexMethodReference proxy;
            proxy.classDescriptor = frameworkClass.empty() ? std::string("Ljava/lang/Object;")
                                                           : frameworkClass;
            proxy.name = "filter";
            proxy.prototypeDescriptor = std::string(kFilterPrototype);
            const DexInvokeRequest proxyRequest{DexInvokeKind::Virtual, 0, 0, words};
            status = dispatchFramework(proxy, proxyRequest, filtered);
        }
        if (!status) return status;
        if (filtered.kind != DexValueKind::ObjectReference) continue;
        const bool trace = std::getenv("MOSAIC_TEXT_INPUT_TRACE") != nullptr;
        if (filtered.bits == 0) {
            // The filter rejected the input entirely, exactly like returning null from
            // InputFilter.filter on the platform.
            if (trace)
                std::fprintf(stderr, "mosaic input filter: %s rejected the input\n",
                             object(filterHandle) == nullptr
                                 ? "?"
                                 : object(filterHandle)->classDescriptor.c_str());
            text.clear();
            continue;
        }
        const auto* replacement = object(static_cast<AndroidObjectHandle>(filtered.bits));
        if (replacement == nullptr) continue;
        std::u16string converted;
        if (!decodeUtf16(replacement->stringValue, converted)) continue;
        if (trace)
            std::fprintf(stderr, "mosaic input filter: %s -> '%s'\n",
                         object(filterHandle) == nullptr
                             ? "?"
                             : object(filterHandle)->classDescriptor.c_str(),
                         replacement->stringValue.c_str());
        text = std::move(converted);
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::performTextInput(std::string_view utf8, bool& handled) {
    handled = false;
    if (utf8.empty()) return core::Status::ok();
    AndroidObjectHandle viewHandle = 0;
    auto status = focusedEditableView(viewHandle);
    if (!status) return status;
    if (std::getenv("MOSAIC_TEXT_INPUT_TRACE") != nullptr) {
        const auto* focused = object(viewHandle);
        std::fprintf(stderr, "mosaic text input: focused=%u class=%s\n", viewHandle,
                     focused == nullptr ? "(none)" : focused->classDescriptor.c_str());
    }
    if (viewHandle == 0) return core::Status::ok();
    auto* view = mutableObject(viewHandle);
    if (view == nullptr) return core::Status::ok();
    AndroidObjectHandle editableHandle = 0;
    if (const auto found = view->instanceFields.find(std::string(kTextViewText));
        found != view->instanceFields.end() && found->second.bits != 0) {
        editableHandle = static_cast<AndroidObjectHandle>(found->second.bits);
    } else {
        status = allocateObject(std::string(kSpannableStringBuilder), editableHandle);
        if (!status) return status;
        view->instanceFields[std::string(kTextViewText)] =
            {DexValueKind::ObjectReference, editableHandle};
        auto* created = mutableObject(editableHandle);
        if (created == nullptr) return invalid("Text input lost the new Editable");
        created->stringValue = view->textValue;
        created->relatedHandle = viewHandle;
    }
    auto* editable = mutableObject(editableHandle);
    if (editable == nullptr) return invalid("Text input Editable became invalid");
    if (!isEditableDescriptor(editable->classDescriptor)) {
        if (std::getenv("MOSAIC_TEXT_INPUT_TRACE") != nullptr)
            std::fprintf(stderr, "mosaic text input: editable class %s is not text-backed\n",
                         editable->classDescriptor.c_str());
        return core::Status::ok();
    }

    std::u16string typed;
    if (!decodeUtf16(utf8, typed)) return invalid("Text input is not valid UTF-8");
    status = applyInputFilters(viewHandle, editableHandle, typed);
    if (!status) return status;
    if (typed.empty()) {
        handled = true;
        return core::Status::ok();
    }
    std::u16string current;
    decodeUtf16(editable->stringValue, current);
    auto selectionField = editable->instanceFields.find(std::string(kSelectionField));
    size_t cursor = selectionField == editable->instanceFields.end()
                        ? current.size()
                        : std::min<size_t>(selectionField->second.bits, current.size());
    status = dispatchTextWatchers(viewHandle, editableHandle, "beforeTextChanged", current,
                                  static_cast<int32_t>(cursor), 0,
                                  static_cast<int32_t>(typed.size()));
    if (!status) return status;
    current.insert(cursor, typed);
    if (std::getenv("MOSAIC_TEXT_INPUT_TRACE") != nullptr) {
        std::string escaped;
        for (const char ch : encodeUtf16(typed)) {
            if (ch == '\n') escaped += "\\n";
            else if (ch == '\r') escaped += "\\r";
            else escaped.push_back(ch);
        }
        std::fprintf(stderr, "mosaic text input: insert '%s' at %zu -> len %zu\n",
                     escaped.c_str(), cursor, current.size());
    }
    editable->stringValue = encodeUtf16(current);
    editable->instanceFields[std::string(kSelectionField)] =
        {DexValueKind::Int32, static_cast<uint32_t>(cursor + typed.size())};
    if (auto* owner = mutableObject(viewHandle); owner != nullptr) {
        owner->textValue = editable->stringValue;
        owner->instanceFields.erase("android.widget.TextView:layout");
    }
    status = dispatchTextWatchers(viewHandle, editableHandle, "onTextChanged", current,
                                  static_cast<int32_t>(cursor), 0,
                                  static_cast<int32_t>(typed.size()));
    if (!status) return status;
    status = dispatchTextWatchers(viewHandle, editableHandle, "afterTextChanged", current, 0, 0, 0);
    if (!status) return status;
    handled = true;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::performKeyPress(int32_t keyCode, bool& handled) {
    handled = false;
    AndroidObjectHandle viewHandle = 0;
    auto status = focusedEditableView(viewHandle);
    if (!status) return status;
    if (viewHandle == 0) return core::Status::ok();
    auto* view = mutableObject(viewHandle);
    if (view == nullptr) return core::Status::ok();
    const auto textField = view->instanceFields.find(std::string(kTextViewText));
    if (textField == view->instanceFields.end() || textField->second.bits == 0)
        return core::Status::ok();
    const AndroidObjectHandle editableHandle = static_cast<AndroidObjectHandle>(textField->second.bits);
    auto* editable = mutableObject(editableHandle);
    if (editable == nullptr) return core::Status::ok();
    std::u16string current;
    decodeUtf16(editable->stringValue, current);
    auto selectionField = editable->instanceFields.find(std::string(kSelectionField));
    size_t cursor = selectionField == editable->instanceFields.end()
                        ? current.size()
                        : std::min<size_t>(selectionField->second.bits, current.size());
    auto setCursor = [&](size_t position) {
        editable->instanceFields[std::string(kSelectionField)] =
            {DexValueKind::Int32, static_cast<uint32_t>(position)};
    };
    switch (keyCode) {
        case kKeyDpadLeft:
            setCursor(cursor == 0 ? 0 : cursor - 1);
            handled = true;
            return core::Status::ok();
        case kKeyDpadRight:
            setCursor(std::min(cursor + 1, current.size()));
            handled = true;
            return core::Status::ok();
        case kKeyMoveHome:
            setCursor(0);
            handled = true;
            return core::Status::ok();
        case kKeyMoveEnd:
            setCursor(current.size());
            handled = true;
            return core::Status::ok();
        default:
            break;
    }
    if (keyCode == kKeyDel) {
        if (cursor == 0) {
            handled = true;
            return core::Status::ok();
        }
        status = dispatchTextWatchers(viewHandle, editableHandle, "beforeTextChanged", current,
                                      static_cast<int32_t>(cursor) - 1, 1, 0);
        if (!status) return status;
        current.erase(cursor - 1, 1);
        editable->stringValue = encodeUtf16(current);
        setCursor(cursor - 1);
        if (auto* owner = mutableObject(viewHandle); owner != nullptr) {
            owner->textValue = editable->stringValue;
            owner->instanceFields.erase("android.widget.TextView:layout");
        }
        status = dispatchTextWatchers(viewHandle, editableHandle, "onTextChanged", current,
                                      static_cast<int32_t>(cursor) - 1, 1, 0);
        if (!status) return status;
        status = dispatchTextWatchers(viewHandle, editableHandle, "afterTextChanged", current, 0, 0, 0);
        if (!status) return status;
        handled = true;
        return core::Status::ok();
    }
    if (keyCode == kKeyEnter || keyCode == kKeyTab) {
        const std::string payload = keyCode == kKeyEnter ? "\n" : "\t";
        return performTextInput(payload, handled);
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
