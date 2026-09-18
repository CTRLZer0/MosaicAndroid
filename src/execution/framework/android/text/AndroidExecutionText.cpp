#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <bit>
#include <cmath>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::readAndroidTextStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    constexpr std::string_view kTruncateAt = "Landroid/text/TextUtils$TruncateAt;";
    if (reference.classDescriptor != kTruncateAt || reference.typeDescriptor != kTruncateAt)
        return core::Status::ok();
    static constexpr std::string_view names[] = {"START", "MIDDLE", "END", "MARQUEE", "END_SMALL"};
    for (uint32_t ordinal = 0; ordinal < std::size(names); ++ordinal) {
        if (reference.name != names[ordinal]) continue;
        AndroidObjectHandle value = 0;
        auto status = allocateObject(std::string(kTruncateAt), value);
        if (!status) return status;
        auto* state = mutableObject(value);
        if (state == nullptr) return invalid("TextUtils.TruncateAt allocation lost state");
        state->stringValue = std::string(names[ordinal]);
        state->intValue = static_cast<int32_t>(ordinal);
        out = {DexValueKind::ObjectReference, value};
        handled = true;
        return core::Status::ok();
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidTextSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const std::string& descriptor = reference.classDescriptor;
    const bool editableFactory = descriptor == "Landroid/text/Editable$Factory;";
    const bool editableText = descriptor == "Landroid/text/SpannableStringBuilder;" ||
                              descriptor == "Landroid/text/Editable;";
    if (descriptor == "Landroid/text/Layout;") {
        // android.text.Layout is the line model editors use for cursor geometry. Mosaic builds
        // one line per newline-separated run and measures with the same ratios the paint and
        // layout passes use, so guest-visible positions stay consistent with produced frames.
        // Wrapping is not modeled yet: lines break only at explicit newlines.
        if (request.argumentWords.empty())
            return invalid("android.text.Layout receiver is missing");
        auto* layout = mutableObject(request.argumentWords[0]);
        if (layout == nullptr) return invalid("android.text.Layout receiver is invalid");
        const std::u16string text = [&]() {
            std::u16string value;
            decodeUtf16(layout->stringValue, value);
            return value;
        }();
        std::vector<size_t> lineStarts{0};
        for (size_t index = 0; index < text.size(); ++index) {
            if (text[index] == u'\n' && index + 1 <= text.size()) lineStarts.push_back(index + 1);
        }
        const uint32_t textSize = [&]() -> uint32_t {
            const auto found = layout->instanceFields.find("android.text.Layout:textSizePx");
            return found == layout->instanceFields.end()
                       ? static_cast<uint32_t>(std::bit_cast<int32_t>(16.0f))
                       : static_cast<uint32_t>(found->second.bits);
        }();
        auto lineStart = [&](size_t line) -> size_t {
            return line < lineStarts.size() ? lineStarts[line] : text.size();
        };
        auto lineEnd = [&](size_t line) -> size_t {
            if (line + 1 < lineStarts.size()) return lineStarts[line + 1] - 1;  // exclude '\n'
            return text.size();
        };
        auto lineCount = [&]() -> uint32_t {
            return static_cast<uint32_t>(lineStarts.size());
        };
        // Float-returning metrics are delivered as their IEEE-754 bit pattern.
        auto roundedBits = [](double value) -> uint32_t {
            return std::bit_cast<uint32_t>(static_cast<float>(std::lround(value)));
        };
        handled = true;
        if (reference.name == "getLineCount" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, lineCount()};
            return core::Status::ok();
        }
        if (reference.name == "getWidth" && reference.prototypeDescriptor == "()I") {
            const auto found = layout->instanceFields.find("android.text.Layout:width");
            result = {DexValueKind::Int32, found == layout->instanceFields.end() ? 0u : found->second.bits};
            return core::Status::ok();
        }
        if (reference.name == "getHeight" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(
                                               std::lround(measureTextLineHeight(textSize) *
                                                           static_cast<float>(lineCount())))};
            return core::Status::ok();
        }
        if ((reference.name == "getText" && reference.prototypeDescriptor == "()Ljava/lang/CharSequence;")) {
            AndroidObjectHandle snapshot = 0;
            auto status = internString(layout->stringValue, snapshot);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, snapshot};
            return core::Status::ok();
        }
        const bool lineIndex = reference.prototypeDescriptor == "(I)I";
        if (lineIndex && (reference.name == "getLineStart" || reference.name == "getLineEnd" ||
                          reference.name == "getLineTop" || reference.name == "getLineBottom" ||
                          reference.name == "getLineBaseline" ||
                          reference.name == "getLineForOffset" ||
                          reference.name == "getLineVisibleEnd" ||
                          reference.name == "getLineAscent" ||
                          reference.name == "getLineDescent" ||
                          reference.name == "getLineLeft" ||
                          reference.name == "getLineRight")) {
            const int32_t argument = static_cast<int32_t>(request.argumentWords[1]);
            const float lineHeight = measureTextLineHeight(textSize);
            if (reference.name == "getLineForOffset") {
                uint32_t line = 0;
                for (uint32_t index = 0; index < lineCount(); ++index) {
                    if (static_cast<size_t>(argument) >= lineStart(index)) line = index;
                }
                if (argument < 0)
                    return invalid("Layout.getLineForOffset offset is negative");
                result = {DexValueKind::Int32, line};
                return core::Status::ok();
            }
            if (argument < 0 || static_cast<uint32_t>(argument) >= lineCount())
                return invalid("Layout line index is out of bounds");
            const uint32_t line = static_cast<uint32_t>(argument);
            if (reference.name == "getLineStart") {
                result = {DexValueKind::Int32, static_cast<uint32_t>(lineStart(line))};
                return core::Status::ok();
            }
            if (reference.name == "getLineEnd" || reference.name == "getLineVisibleEnd") {
                result = {DexValueKind::Int32, static_cast<uint32_t>(lineEnd(line))};
                return core::Status::ok();
            }
            if (reference.name == "getLineTop") {
                result = {DexValueKind::Int32,
                          roundedBits(lineHeight * static_cast<float>(line))};
                return core::Status::ok();
            }
            if (reference.name == "getLineBottom") {
                result = {DexValueKind::Int32,
                          roundedBits(lineHeight * static_cast<float>(line + 1))};
                return core::Status::ok();
            }
            if (reference.name == "getLineBaseline") {
                result = {DexValueKind::Int32,
                          roundedBits(
                              lineHeight * static_cast<float>(line) +
                              static_cast<float>(textSize) * kTextAscentRatio)};
                return core::Status::ok();
            }
            if (reference.name == "getLineAscent") {
                result = {DexValueKind::Int32,
                          roundedBits(-static_cast<float>(textSize) * kTextAscentRatio)};
                return core::Status::ok();
            }
            if (reference.name == "getLineDescent") {
                result = {DexValueKind::Int32,
                          roundedBits(static_cast<float>(textSize) * kTextDescentRatio)};
                return core::Status::ok();
            }
            if (reference.name == "getLineLeft") {
                result = {DexValueKind::Int32, 0u};
                return core::Status::ok();
            }
            // getLineRight: the measured width of that line.
            const float width = measureTextAdvance(textSize, lineEnd(line) - lineStart(line));
            result = {DexValueKind::Int32, std::bit_cast<uint32_t>(width)};
            return core::Status::ok();
        }
        if (reference.name == "getPrimaryHorizontal" &&
            reference.prototypeDescriptor == "(I)F" && request.argumentWords.size() == 2) {
            const uint32_t offset = std::min<uint32_t>(request.argumentWords[1],
                                                       static_cast<uint32_t>(text.size()));
            uint32_t line = 0;
            for (uint32_t index = 0; index < lineCount(); ++index)
                if (offset >= lineStart(index)) line = index;
            const float width =
                measureTextAdvance(textSize, static_cast<size_t>(offset) - lineStart(line));
            result = {DexValueKind::Int32, std::bit_cast<uint32_t>(width)};
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }
    if (!editableFactory && !editableText &&
        descriptor != "Landroid/text/TextUtils;")
        return core::Status::ok();

    if (editableFactory) {
        handled = true;
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "newEditable" &&
            reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)Landroid/text/Editable;" &&
            request.argumentWords.size() == 2) {
            // The platform's default Editable implementation is SpannableStringBuilder, which
            // is what Editable$Factory.newEditable returns; create the same class here with the
            // requested content already in place.
            AndroidObjectHandle editable = 0;
            auto status = allocateObject("Landroid/text/SpannableStringBuilder;", editable);
            if (!status) return status;
            auto* state = mutableObject(editable);
            if (state == nullptr) return invalid("Editable$Factory lost editable state");
            if (request.argumentWords[1] != 0) {
                const auto* source = object(request.argumentWords[1]);
                if (source == nullptr)
                    return invalid("Editable$Factory.newEditable received an invalid CharSequence");
                state->stringValue = source->stringValue;
            }
            result = {DexValueKind::ObjectReference, editable};
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if (editableText && !request.argumentWords.empty()) {
        auto* editable = mutableObject(request.argumentWords[0]);
        if (editable == nullptr) return invalid("android.text.Editable receiver is invalid");
        auto text = [&]() -> std::u16string {
            std::u16string value;
            decodeUtf16(editable->stringValue, value);
            return value;
        };
        auto assign = [&](std::u16string value) {
            editable->stringValue = encodeUtf16(value);
            // An Editable handed out by TextView.getText() keeps its widget's text in sync:
            // the widget renders from its own copy while guests mutate this one.
            if (auto* owner = mutableObject(editable->relatedHandle); owner != nullptr &&
                owner->classDescriptor != "Ljava/lang/String;")
                owner->textValue = editable->stringValue;
            result = {DexValueKind::ObjectReference, request.argumentWords[0]};
        };
        auto charSequenceValue = [&](size_t word, std::u16string& out) -> core::Status {
            out.clear();
            if (request.argumentWords.size() <= word || request.argumentWords[word] == 0)
                return core::Status::ok();
            const auto* source = object(request.argumentWords[word]);
            if (source == nullptr)
                return invalid("Editable text argument handle is invalid");
            if (!decodeUtf16(source->stringValue, out))
                return invalid("Editable text argument is not valid UTF-8");
            return core::Status::ok();
        };
        if (reference.name == "<init>") {
            std::u16string initial;
            auto status = charSequenceValue(1, initial);
            if (!status) return status;
            editable->stringValue = encodeUtf16(initial);
            handled = true;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "length" && reference.prototypeDescriptor == "()I") {
            handled = true;
            result = {DexValueKind::Int32, static_cast<uint32_t>(text().size())};
            return core::Status::ok();
        }
        if (reference.name == "charAt" && reference.prototypeDescriptor == "(I)C" &&
            request.argumentWords.size() == 2) {
            const std::u16string current = text();
            const uint32_t index = request.argumentWords[1];
            if (index >= current.size())
                return invalid("Editable.charAt index is out of bounds");
            handled = true;
            result = {DexValueKind::Int32, current[index]};
            return core::Status::ok();
        }
        if (reference.name == "toString" &&
            reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle copy = 0;
            auto status = internString(editable->stringValue, copy);
            if (!status) return status;
            handled = true;
            result = {DexValueKind::ObjectReference, copy};
            return core::Status::ok();
        }
        if (reference.name == "subSequence" &&
            reference.prototypeDescriptor == "(II)Ljava/lang/CharSequence;" &&
            request.argumentWords.size() == 3) {
            const std::u16string current = text();
            const uint32_t begin = request.argumentWords[1];
            const uint32_t end = request.argumentWords[2];
            if (begin > end || end > current.size())
                return invalid("Editable.subSequence range is out of bounds");
            AndroidObjectHandle slice = 0;
            auto status = internString(encodeUtf16(current.substr(begin, end - begin)), slice);
            if (!status) return status;
            handled = true;
            result = {DexValueKind::ObjectReference, slice};
            return core::Status::ok();
        }
        const bool replaces = reference.name == "replace" &&
                              reference.prototypeDescriptor == "(IILjava/lang/CharSequence;)Landroid/text/Editable;" &&
                              request.argumentWords.size() == 4;
        const bool inserts = reference.name == "insert" &&
                             reference.prototypeDescriptor == "(ILjava/lang/CharSequence;)Landroid/text/Editable;" &&
                             request.argumentWords.size() == 3;
        if (replaces || inserts) {
            std::u16string current = text();
            const uint32_t begin = inserts ? request.argumentWords[1] : request.argumentWords[1];
            const uint32_t end = inserts ? begin : request.argumentWords[2];
            std::u16string replacement;
            auto status = charSequenceValue(inserts ? 2 : 3, replacement);
            if (!status) return status;
            if (begin > end || end > current.size())
                return invalid("Editable replacement range is out of bounds");
            current.replace(begin, end - begin, replacement);
            assign(std::move(current));
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "delete" && reference.prototypeDescriptor == "(II)Landroid/text/Editable;" &&
            request.argumentWords.size() == 3) {
            std::u16string current = text();
            const uint32_t begin = request.argumentWords[1];
            const uint32_t end = request.argumentWords[2];
            if (begin > end || end > current.size())
                return invalid("Editable.delete range is out of bounds");
            current.erase(begin, end - begin);
            assign(std::move(current));
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "append" &&
            (reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)Landroid/text/Editable;" ||
             reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)Ljava/lang/Appendable;") &&
            request.argumentWords.size() == 2) {
            std::u16string current = text();
            std::u16string suffix;
            auto status = charSequenceValue(1, suffix);
            if (!status) return status;
            current += suffix;
            assign(std::move(current));
            handled = true;
            return core::Status::ok();
        }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
            editable->stringValue.clear();
            handled = true;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.name == "setSpan" && reference.prototypeDescriptor == "(Ljava/lang/Object;III)V") ||
            (reference.name == "removeSpan" &&
             reference.prototypeDescriptor == "(Ljava/lang/Object;)V") ||
            (reference.name == "clearSpans" && reference.prototypeDescriptor == "()V")) {
            // Spans are presentation attributes. Mosaic keeps the Editable's text content
            // faithful but does not model the span set yet, so styled runs render as plain
            // text until the span model lands with the presenter work.
            handled = true;
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if (descriptor != "Landroid/text/TextUtils;")
        return core::Status::ok();

    if (reference.name == "isEmpty" &&
        reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)Z" &&
        request.argumentWords.size() == 1) {
        handled = true;
        if (request.argumentWords[0] == 0) {
            result = {DexValueKind::Int32, 1};
            return core::Status::ok();
        }
        const auto* text = object(request.argumentWords[0]);
        if (text == nullptr)
            return invalid("TextUtils.isEmpty received an invalid CharSequence handle");
        if (text->kind != AndroidObjectKind::String)
            return unsupported("TextUtils.isEmpty currently requires a String-backed CharSequence");
        result.kind = DexValueKind::Int32;
        result.bits = text->stringValue.empty() ? 1u : 0u;
        return core::Status::ok();
    }
    if (reference.name == "join" &&
        reference.prototypeDescriptor == "(Ljava/lang/CharSequence;Ljava/lang/Iterable;)Ljava/lang/String;" &&
        request.argumentWords.size() == 2) {
        handled = true;
        std::string separator;
        if (request.argumentWords[0] != 0) {
            const auto* delimiter = object(request.argumentWords[0]);
            if (delimiter == nullptr)
                return invalid("TextUtils.join delimiter handle is invalid");
            separator = delimiter->stringValue;
        }
        const auto* elements = object(request.argumentWords[1]);
        if (elements == nullptr) return invalid("TextUtils.join requires an Iterable");
        std::string joined;
        bool first = true;
        for (const auto element : elements->objectList) {
            if (!first) joined += separator;
            first = false;
            if (element == 0) {
                joined += "null";
                continue;
            }
            const auto* value = object(element);
            if (value == nullptr) return invalid("TextUtils.join element handle is invalid");
            joined += javaObjectTextValue(*value, element);
        }
        AndroidObjectHandle text = 0;
        auto status = internString(std::move(joined), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.name == "join" &&
        reference.prototypeDescriptor == "(Ljava/lang/CharSequence;[Ljava/lang/Object;)Ljava/lang/String;" &&
        request.argumentWords.size() == 2) {
        handled = true;
        std::string separator;
        if (request.argumentWords[0] != 0) {
            const auto* delimiter = object(request.argumentWords[0]);
            if (delimiter == nullptr)
                return invalid("TextUtils.join delimiter handle is invalid");
            separator = delimiter->stringValue;
        }
        const auto* elements = object(request.argumentWords[1]);
        if (elements == nullptr || elements->kind != AndroidObjectKind::ObjectArray)
            return invalid("TextUtils.join requires an Object[]");
        std::string joined;
        for (size_t index = 0; index < elements->arrayElements.size(); ++index) {
            if (index != 0) joined += separator;
            const auto element =
                static_cast<AndroidObjectHandle>(elements->arrayElements[index].bits);
            if (element == 0) {
                joined += "null";
                continue;
            }
            const auto* value = object(element);
            if (value == nullptr) return invalid("TextUtils.join element handle is invalid");
            joined += javaObjectTextValue(*value, element);
        }
        AndroidObjectHandle text = 0;
        auto status = internString(std::move(joined), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
