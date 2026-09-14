#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../../core/AndroidExecutionInternal.h"
#include "../../util/regex/JavaRegexEngine.h"

#include <charconv>
#include <cstring>
#include <limits>

namespace mosaic::android {
using namespace execution_detail;

namespace {

bool decodeUtf8(std::string_view input, std::u16string& out) {
    out.clear();
    for (size_t i = 0; i < input.size();) {
        uint32_t cp = 0;
        const uint8_t lead = static_cast<uint8_t>(input[i]);
        size_t count = 0;
        if (lead < 0x80) { cp = lead; count = 1; }
        else if ((lead & 0xe0u) == 0xc0u) { cp = lead & 0x1fu; count = 2; }
        else if ((lead & 0xf0u) == 0xe0u) { cp = lead & 0x0fu; count = 3; }
        else if ((lead & 0xf8u) == 0xf0u) { cp = lead & 0x07u; count = 4; }
        else return false;
        if (i + count > input.size()) return false;
        for (size_t j = 1; j < count; ++j) {
            const uint8_t ch = static_cast<uint8_t>(input[i + j]);
            if ((ch & 0xc0u) != 0x80u) return false;
            cp = (cp << 6u) | (ch & 0x3fu);
        }
        if ((count == 2 && cp < 0x80u) || (count == 3 && cp < 0x800u) ||
            (count == 4 && cp < 0x10000u) || cp > 0x10ffffu ||
            (cp >= 0xd800u && cp <= 0xdfffu)) return false;
        if (cp <= 0xffffu) out.push_back(static_cast<char16_t>(cp));
        else {
            cp -= 0x10000u;
            out.push_back(static_cast<char16_t>(0xd800u + (cp >> 10u)));
            out.push_back(static_cast<char16_t>(0xdc00u + (cp & 0x3ffu)));
        }
        i += count;
    }
    return true;
}

std::string encodeUtf8(std::u16string_view input) {
    std::string out;
    for (size_t i = 0; i < input.size(); ++i) {
        uint32_t cp = input[i];
        if (cp >= 0xd800u && cp <= 0xdbffu && i + 1 < input.size()) {
            const uint32_t low = input[i + 1];
            if (low >= 0xdc00u && low <= 0xdfffu) {
                cp = 0x10000u + ((cp - 0xd800u) << 10u) + (low - 0xdc00u);
                ++i;
            }
        }
        if (cp < 0x80u) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xc0u | (cp >> 6u)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xe0u | (cp >> 12u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
        } else {
            out.push_back(static_cast<char>(0xf0u | (cp >> 18u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
        }
    }
    return out;
}

bool utf16Value(const AndroidObjectInfo* object, std::u16string& out) {
    return object != nullptr && decodeUtf8(object->stringValue, out);
}

}  // namespace
core::Status AndroidExecutionContext::dispatchJavaStringSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const bool string = reference.classDescriptor == "Ljava/lang/String;";
    const bool builder = reference.classDescriptor == "Ljava/lang/StringBuilder;" ||
                         reference.classDescriptor == "Ljava/lang/StringBuffer;";
    if (!string && !builder) return core::Status::ok();
    handled = true;
    if (request.argumentWords.empty()) return invalid("java.lang string receiver is missing");
    auto* receiver = mutableObject(request.argumentWords[0]);
    if (receiver == nullptr) return invalid("java.lang string receiver is invalid");

    if (string) {
        if (receiver->kind != AndroidObjectKind::String)
            return invalid("java.lang.String receiver has incompatible runtime kind");
        std::u16string self;
        if (!utf16Value(receiver, self)) return invalid("java.lang.String contains invalid UTF-8 backing data");
        if (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            bool equal = false;
            if (request.argumentWords[1] != 0) {
                const auto* other = object(request.argumentWords[1]);
                std::u16string rhs;
                equal = other != nullptr && other->kind == AndroidObjectKind::String &&
                        utf16Value(other, rhs) && self == rhs;
            }
            result = {DexValueKind::Int32, equal ? 1u : 0u}; return core::Status::ok();
        }
        if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
            uint32_t hash = 0;
            for (const char16_t ch : self) hash = hash * 31u + static_cast<uint16_t>(ch);
            result = {DexValueKind::Int32, hash}; return core::Status::ok();
        }
        if (reference.name == "length" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(self.size())}; return core::Status::ok();
        }
        if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
            result = {DexValueKind::Int32, self.empty() ? 1u : 0u}; return core::Status::ok();
        }
        if (reference.name == "charAt" && reference.prototypeDescriptor == "(I)C" && request.argumentWords.size() == 2) {
            const int32_t index = static_cast<int32_t>(request.argumentWords[1]);
            if (index < 0 || static_cast<size_t>(index) >= self.size())
                return invalid("String.charAt would throw StringIndexOutOfBoundsException");
            result = {DexValueKind::Int32, static_cast<uint16_t>(self[static_cast<size_t>(index)])};
            return core::Status::ok();
        }
        auto makeSubstring = [&](size_t begin, size_t end) -> core::Status {
            if (begin > end || end > self.size())
                return invalid("String.substring would throw StringIndexOutOfBoundsException");
            AndroidObjectHandle text = 0;
            auto status = internString(encodeUtf8(std::u16string_view(self).substr(begin, end - begin)), text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text}; return core::Status::ok();
        };
        if (reference.name == "substring" && reference.prototypeDescriptor == "(I)Ljava/lang/String;" &&
            request.argumentWords.size() == 2) {
            const int32_t begin = static_cast<int32_t>(request.argumentWords[1]);
            if (begin < 0) return invalid("String.substring begin index is negative");
            return makeSubstring(static_cast<size_t>(begin), self.size());
        }
        if (reference.name == "substring" && reference.prototypeDescriptor == "(II)Ljava/lang/String;" &&
            request.argumentWords.size() == 3) {
            const int32_t begin = static_cast<int32_t>(request.argumentWords[1]);
            const int32_t end = static_cast<int32_t>(request.argumentWords[2]);
            if (begin < 0 || end < 0) return invalid("String.substring index is negative");
            return makeSubstring(static_cast<size_t>(begin), static_cast<size_t>(end));
        }
        auto stringArg = [&](AndroidObjectHandle handle, std::u16string& value) -> bool {
            const auto* arg = object(handle);
            return arg != nullptr && arg->kind == AndroidObjectKind::String && utf16Value(arg, value);
        };
        if ((reference.name == "startsWith" || reference.name == "endsWith") &&
            reference.prototypeDescriptor == "(Ljava/lang/String;)Z" && request.argumentWords.size() == 2) {
            std::u16string needle;
            if (!stringArg(request.argumentWords[1], needle)) return invalid("String prefix/suffix argument is invalid");
            const bool match = reference.name == "startsWith" ? self.starts_with(needle) : self.ends_with(needle);
            result = {DexValueKind::Int32, match ? 1u : 0u}; return core::Status::ok();
        }
        if (reference.name == "contains" && reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)Z" &&
            request.argumentWords.size() == 2) {
            std::u16string needle;
            if (!stringArg(request.argumentWords[1], needle)) return invalid("String.contains argument is invalid");
            result = {DexValueKind::Int32, self.find(needle) != std::u16string::npos ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "replaceAll" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;" &&
            request.argumentWords.size() == 3) {
            const auto* regex = object(request.argumentWords[1]);
            const auto* replacement = object(request.argumentWords[2]);
            if (regex == nullptr || regex->kind != AndroidObjectKind::String ||
                replacement == nullptr || replacement->kind != AndroidObjectKind::String)
                return invalid("String.replaceAll requires String regex/replacement arguments");
            std::string converted;
            auto status = java_regex::replaceAll(receiver->stringValue, regex->stringValue,
                                                 replacement->stringValue, converted);
            if (!status) return status;
            AndroidObjectHandle text = 0;
            status = internString(std::move(converted), text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        if (reference.name == "replace" &&
            reference.prototypeDescriptor == "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Ljava/lang/String;" &&
            request.argumentWords.size() == 3) {
            std::u16string target;
            std::u16string replacement;
            if (!stringArg(request.argumentWords[1], target) ||
                !stringArg(request.argumentWords[2], replacement))
                return invalid("String.replace requires String-backed CharSequence arguments");
            if (target.empty())
                return unsupported("String.replace with an empty target is not implemented yet");
            std::u16string converted;
            converted.reserve(self.size());
            size_t cursor = 0;
            while (cursor < self.size()) {
                const size_t found = self.find(target, cursor);
                if (found == std::u16string::npos) {
                    converted.append(self, cursor, self.size() - cursor);
                    break;
                }
                converted.append(self, cursor, found - cursor);
                converted.append(replacement);
                cursor = found + target.size();
            }
            AndroidObjectHandle text = 0;
            auto status = internString(encodeUtf8(converted), text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        if ((reference.name == "toLowerCase" || reference.name == "toUpperCase") &&
            reference.prototypeDescriptor == "(Ljava/util/Locale;)Ljava/lang/String;" &&
            request.argumentWords.size() == 2) {
            const auto* locale = object(request.argumentWords[1]);
            if (locale == nullptr || locale->classDescriptor != "Ljava/util/Locale;")
                return invalid("String case conversion requires a Locale");
            if ((!locale->stringValue.empty() && locale->stringValue != "en") ||
                (!locale->textValue.empty() && locale->textValue != "US"))
                return unsupported("String locale-sensitive case conversion is not implemented for this Locale");
            std::u16string converted = self;
            for (auto& ch : converted) {
                if (ch > 0x7fu)
                    return unsupported("String Unicode case mapping requires the future Unicode case-map provider");
                if (reference.name == "toLowerCase" && ch >= u'A' && ch <= u'Z') ch += u'a' - u'A';
                if (reference.name == "toUpperCase" && ch >= u'a' && ch <= u'z') ch -= u'a' - u'A';
            }
            AndroidObjectHandle text = 0;
            auto status = internString(encodeUtf8(converted), text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        if (reference.name == "split" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;I)[Ljava/lang/String;" &&
        request.argumentWords.size() == 3 && !builder) {
        const auto* regex = object(request.argumentWords[1]);
        if (regex == nullptr || regex->kind != AndroidObjectKind::String)
            return invalid("String.split regex is not a String");
        if (regex->stringValue.size() != 1 ||
            std::string_view("\\.^$|?*+()[]{}").find(regex->stringValue[0]) != std::string_view::npos)
            return unsupported("String.split currently requires a single literal delimiter");
        const char delimiter = regex->stringValue[0];
        const int32_t limit = static_cast<int32_t>(request.argumentWords[2]);
        std::vector<std::string> parts;
        size_t start = 0;
        while (start <= receiver->stringValue.size() &&
               (limit <= 0 || static_cast<int32_t>(parts.size()) < limit - 1)) {
            const size_t pos = receiver->stringValue.find(delimiter, start);
            if (pos == std::string::npos) break;
            parts.push_back(receiver->stringValue.substr(start, pos - start));
            start = pos + 1;
        }
        parts.push_back(receiver->stringValue.substr(start));
        if (limit == 0) while (!parts.empty() && parts.back().empty()) parts.pop_back();
        AndroidObjectHandle arrayHandle = 0;
        auto status = allocateObject("[Ljava/lang/String;", arrayHandle);
        if (!status) return status;
        auto* array = mutableObject(arrayHandle);
        array->kind = AndroidObjectKind::ObjectArray;
        array->arrayDescriptor = "[Ljava/lang/String;";
        array->arrayElements.reserve(parts.size());
        for (auto& part : parts) {
            AndroidObjectHandle text = 0;
            status = internString(std::move(part), text);
            if (!status) return status;
            array->arrayElements.push_back({DexValueKind::ObjectReference, text});
        }
        result = {DexValueKind::ObjectReference, arrayHandle};
        return core::Status::ok();
    }

    if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            result = {DexValueKind::ObjectReference, request.argumentWords[0]}; return core::Status::ok();
        }
        handled = false; return core::Status::ok();
    }

    if (reference.name == "<init>") {
        receiver->stringValue.clear();
        if (reference.prototypeDescriptor == "()V" || reference.prototypeDescriptor == "(I)V") {
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.prototypeDescriptor == "(Ljava/lang/String;)V" ||
             reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)V") && request.argumentWords.size() == 2) {
            const auto* initial = object(request.argumentWords[1]);
            if (initial == nullptr || initial->kind != AndroidObjectKind::String)
                return invalid("StringBuilder initial value is not a String-backed CharSequence");
            receiver->stringValue = initial->stringValue;
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        handled = false; return core::Status::ok();
    }

    auto returnSelf = [&]() { result = {DexValueKind::ObjectReference, request.argumentWords[0]}; return core::Status::ok(); };
    if (reference.name == "append" && request.argumentWords.size() >= 2) {
        if (reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/StringBuilder;" ||
            reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/StringBuffer;" ||
            reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)Ljava/lang/StringBuilder;" ||
            reference.prototypeDescriptor == "(Ljava/lang/CharSequence;)Ljava/lang/StringBuffer;") {
            if (request.argumentWords[1] == 0) receiver->stringValue += "null";
            else {
                const auto* text = object(request.argumentWords[1]);
                if (text == nullptr || text->kind != AndroidObjectKind::String)
                    return invalid("StringBuilder.append requires a String-backed CharSequence");
                receiver->stringValue += text->stringValue;
            }
            return returnSelf();
        }
        if (reference.prototypeDescriptor == "(I)Ljava/lang/StringBuilder;" ||
            reference.prototypeDescriptor == "(I)Ljava/lang/StringBuffer;") {
            receiver->stringValue += std::to_string(static_cast<int32_t>(request.argumentWords[1])); return returnSelf();
        }
        if (reference.prototypeDescriptor == "(Z)Ljava/lang/StringBuilder;" ||
            reference.prototypeDescriptor == "(Z)Ljava/lang/StringBuffer;") {
            receiver->stringValue += request.argumentWords[1] ? "true" : "false"; return returnSelf();
        }
        if ((reference.prototypeDescriptor == "(J)Ljava/lang/StringBuilder;" ||
             reference.prototypeDescriptor == "(J)Ljava/lang/StringBuffer;") && request.argumentWords.size() == 3) {
            const uint64_t bits = static_cast<uint64_t>(request.argumentWords[1]) |
                                  (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
            receiver->stringValue += std::to_string(static_cast<int64_t>(bits)); return returnSelf();
        }
        if (reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/StringBuilder;" ||
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/StringBuffer;") {
            const auto handle = request.argumentWords[1];
            if (handle == 0) receiver->stringValue += "null";
            else {
                const auto* value = object(handle);
                if (value == nullptr) return invalid("StringBuilder.append(Object) received an invalid handle");
                if (value->kind == AndroidObjectKind::String) receiver->stringValue += value->stringValue;
                else if (value->kind == AndroidObjectKind::Boolean) receiver->stringValue += value->intValue ? "true" : "false";
                else if (value->kind == AndroidObjectKind::Integer) receiver->stringValue += std::to_string(value->intValue);
                else receiver->stringValue += binaryClassName(value->classDescriptor) + "@" + std::to_string(handle);
            }
            return returnSelf();
        }
    }
    if (reference.name == "length" && reference.prototypeDescriptor == "()I") {
        std::u16string value;
        if (!utf16Value(receiver, value)) return invalid("StringBuilder backing data is invalid UTF-8");
        result = {DexValueKind::Int32, static_cast<uint32_t>(value.size())}; return core::Status::ok();
    }
    if (reference.name == "charAt" && reference.prototypeDescriptor == "(I)C" && request.argumentWords.size() == 2) {
        std::u16string value;
        if (!utf16Value(receiver, value)) return invalid("StringBuilder backing data is invalid UTF-8");
        const int32_t index = static_cast<int32_t>(request.argumentWords[1]);
        if (index < 0 || static_cast<size_t>(index) >= value.size())
            return invalid("StringBuilder.charAt would throw IndexOutOfBoundsException");
        result = {DexValueKind::Int32, static_cast<uint16_t>(value[static_cast<size_t>(index)])};
        return core::Status::ok();
    }
    if (reference.name == "setLength" && reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
        const int32_t length = static_cast<int32_t>(request.argumentWords[1]);
        if (length < 0) return invalid("StringBuilder.setLength would throw StringIndexOutOfBoundsException");
        std::u16string value;
        if (!utf16Value(receiver, value)) return invalid("StringBuilder backing data is invalid UTF-8");
        value.resize(static_cast<size_t>(length), u'\0');
        receiver->stringValue = encodeUtf8(value);
        result.kind = DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        AndroidObjectHandle text = 0; auto status = internString(receiver->stringValue, text); if (!status) return status;
        result = {DexValueKind::ObjectReference, text}; return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
