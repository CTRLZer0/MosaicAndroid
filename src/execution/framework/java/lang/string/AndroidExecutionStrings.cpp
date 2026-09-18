#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../../core/AndroidExecutionInternal.h"
#include "../../../../core/JavaCaseMap.h"
#include "../../../../core/JavaValueFormat.h"
#include "../../util/regex/JavaRegexEngine.h"

#include <bit>
#include <charconv>
#include <cstring>
#include <limits>

namespace mosaic::android {
using namespace execution_detail;

namespace {

bool decodeUtf8(std::string_view input, std::u16string& out) {
    return decodeUtf16(input, out);
}

std::string encodeUtf8(std::u16string_view input) {
    return encodeUtf16(input);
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
    if (string && request.kind == DexInvokeKind::Static && reference.name == "valueOf") {
        // java.lang.String.valueOf is the conversion the compiler and generated code route
        // every constant conversion through. Provide the whole overload family so guest code
        // observes identical text for primitives, char arrays and arbitrary objects.
        const std::string& prototype = reference.prototypeDescriptor;
        AndroidObjectHandle text = 0;
        auto intern = [&](std::string value) -> core::Status {
            auto status = internString(std::move(value), text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        };
        if (prototype == "(Ljava/lang/Object;)Ljava/lang/String;" && request.argumentWords.size() == 1) {
            const AndroidObjectHandle handle = request.argumentWords[0];
            if (handle == 0) return intern("null");
            const auto* argument = object(handle);
            if (argument == nullptr) return invalid("String.valueOf received an invalid object handle");
            return intern(javaObjectTextValue(*argument, handle));
        }
        if (prototype == "(Z)Ljava/lang/String;" && request.argumentWords.size() == 1)
            return intern(request.argumentWords[0] ? "true" : "false");
        if (prototype == "(I)Ljava/lang/String;" && request.argumentWords.size() == 1)
            return intern(std::to_string(static_cast<int32_t>(request.argumentWords[0])));
        if (prototype == "(J)Ljava/lang/String;" && request.argumentWords.size() == 2) {
            const int64_t value = static_cast<int64_t>(
                static_cast<uint64_t>(request.argumentWords[0]) |
                (static_cast<uint64_t>(request.argumentWords[1]) << 32u));
            return intern(std::to_string(value));
        }
        if (prototype == "(F)Ljava/lang/String;" && request.argumentWords.size() == 1)
            return intern(java_format::javaFloatString(std::bit_cast<float>(request.argumentWords[0])));
        if (prototype == "(D)Ljava/lang/String;" && request.argumentWords.size() == 2) {
            const uint64_t bits = static_cast<uint64_t>(request.argumentWords[0]) |
                                  (static_cast<uint64_t>(request.argumentWords[1]) << 32u);
            return intern(java_format::javaDoubleString(std::bit_cast<double>(bits)));
        }
        if (prototype == "(C)Ljava/lang/String;" && request.argumentWords.size() == 1)
            return intern(encodeUtf8(
                std::u16string(1, static_cast<char16_t>(request.argumentWords[0]))));
        if ((prototype == "([C)Ljava/lang/String;" && request.argumentWords.size() == 1) ||
            (prototype == "([CII)Ljava/lang/String;" && request.argumentWords.size() == 3)) {
            const auto* characters = object(request.argumentWords[0]);
            if (characters == nullptr)
                return invalid("String.valueOf received an invalid char[] handle");
            const size_t length = characters->arrayElements.size();
            size_t begin = 0;
            size_t end = length;
            if (prototype == "([CII)Ljava/lang/String;") {
                begin = request.argumentWords[1];
                end = begin + request.argumentWords[2];
            }
            if (begin > end || end > length)
                return invalid("String.valueOf would throw StringIndexOutOfBoundsException");
            std::u16string converted;
            converted.reserve(end - begin);
            for (size_t index = begin; index < end; ++index)
                converted.push_back(static_cast<char16_t>(characters->arrayElements[index].bits));
            return intern(encodeUtf8(converted));
        }
        return unsupported("java.lang.String.valueOf overload is not implemented yet: " + prototype);
    }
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
        // The complete java.lang.String search family. Both directions share the JDK
        // contracts: indexOf() clamps a negative start to 0, lastIndexOf() clamps a start
        // past the last possible match start and returns the greatest matching start index,
        // and an empty needle matches at the clamped start position.
        const bool lastIndexSearch = reference.name == "lastIndexOf";
        const bool indexSearch = reference.name == "indexOf" || lastIndexSearch;
        if (indexSearch && request.argumentWords.size() >= 2) {
            auto charSearch = [&](uint32_t codePoint, int32_t fromIndex) -> int32_t {
                if (codePoint > 0x10ffffu) return -1;
                auto matchesAt = [&](size_t index) -> bool {
                    if (codePoint <= 0xffffu)
                        return static_cast<uint32_t>(self[index]) == codePoint;
                    const uint32_t offset = codePoint - 0x10000u;
                    return index + 1 < self.size() &&
                           static_cast<uint32_t>(self[index]) == 0xd800u + (offset >> 10u) &&
                           static_cast<uint32_t>(self[index + 1]) == 0xdc00u + (offset & 0x3ffu);
                };
                if (lastIndexSearch) {
                    if (fromIndex < 0) return -1;
                    if (static_cast<size_t>(fromIndex) >= self.size())
                        fromIndex = static_cast<int32_t>(self.size()) - 1;
                    for (int64_t index = fromIndex; index >= 0; --index)
                        if (matchesAt(static_cast<size_t>(index))) return static_cast<int32_t>(index);
                    return -1;
                }
                if (fromIndex < 0) fromIndex = 0;
                for (size_t index = static_cast<size_t>(fromIndex); index < self.size(); ++index)
                    if (matchesAt(index)) return static_cast<int32_t>(index);
                return -1;
            };
            auto substringSearch = [&](std::u16string_view needle, int32_t fromIndex) -> int32_t {
                if (lastIndexSearch) {
                    const int32_t rightIndex =
                        static_cast<int32_t>(self.size()) - static_cast<int32_t>(needle.size());
                    if (fromIndex > rightIndex) fromIndex = rightIndex;
                    if (fromIndex < 0) return -1;
                    if (needle.empty()) return fromIndex;
                    const size_t found = self.rfind(needle, static_cast<size_t>(fromIndex));
                    return found == std::u16string::npos ? -1 : static_cast<int32_t>(found);
                }
                if (fromIndex < 0) fromIndex = 0;
                if (static_cast<size_t>(fromIndex) > self.size())
                    return needle.empty() ? static_cast<int32_t>(self.size()) : -1;
                if (needle.empty()) return fromIndex;
                const size_t found = self.find(needle, static_cast<size_t>(fromIndex));
                return found == std::u16string::npos ? -1 : static_cast<int32_t>(found);
            };
            const bool withStart = reference.prototypeDescriptor == "(II)I" ||
                                   reference.prototypeDescriptor == "(Ljava/lang/String;I)I";
            if (reference.prototypeDescriptor == "(I)I" || reference.prototypeDescriptor == "(II)I") {
                int32_t fromIndex = 0;
                if (withStart) fromIndex = static_cast<int32_t>(request.argumentWords[2]);
                else if (lastIndexSearch) fromIndex = static_cast<int32_t>(self.size()) - 1;
                result = {DexValueKind::Int32,
                          static_cast<uint32_t>(charSearch(request.argumentWords[1], fromIndex))};
                return core::Status::ok();
            }
            if (reference.prototypeDescriptor == "(Ljava/lang/String;)I" ||
                reference.prototypeDescriptor == "(Ljava/lang/String;I)I") {
                std::u16string needle;
                if (!stringArg(request.argumentWords[1], needle))
                    return invalid("String search argument is not a String");
                int32_t fromIndex = 0;
                if (withStart) fromIndex = static_cast<int32_t>(request.argumentWords[2]);
                else if (lastIndexSearch) fromIndex = static_cast<int32_t>(self.size());
                result = {DexValueKind::Int32,
                          static_cast<uint32_t>(substringSearch(needle, fromIndex))};
                return core::Status::ok();
            }
        }
        auto javaWhitespace = [](char16_t ch) noexcept {
            return (ch >= 0x0009 && ch <= 0x000d) || (ch >= 0x001c && ch <= 0x0020) ||
                   ch == 0x1680 || (ch >= 0x2000 && ch <= 0x2006) ||
                   (ch >= 0x2008 && ch <= 0x200a) || ch == 0x2028 || ch == 0x2029 ||
                   ch == 0x205f || ch == 0x3000;
        };
        if ((reference.name == "trim" || reference.name == "strip" ||
             reference.name == "stripLeading" || reference.name == "stripTrailing") &&
            reference.prototypeDescriptor == "()Ljava/lang/String;" &&
            request.argumentWords.size() == 1) {
            size_t begin = 0;
            size_t end = self.size();
            const bool trim = reference.name == "trim";
            const bool leading = reference.name != "stripTrailing";
            const bool trailing = reference.name != "stripLeading";
            auto removable = [&](char16_t ch) { return trim ? ch <= 0x0020 : javaWhitespace(ch); };
            if (leading) while (begin < end && removable(self[begin])) ++begin;
            if (trailing) while (end > begin && removable(self[end - 1])) --end;
            return makeSubstring(begin, end);
        }
        if (reference.name == "isBlank" && reference.prototypeDescriptor == "()Z" &&
            request.argumentWords.size() == 1) {
            const bool blank = std::all_of(self.begin(), self.end(), javaWhitespace);
            result = {DexValueKind::Int32, blank ? 1u : 0u};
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
        // Case conversion: the no-argument overloads use the runtime default locale, and the
        // Locale overloads are accepted for the configured locale. Both share one mapping.
        const bool caseConversion = (reference.name == "toLowerCase" || reference.name == "toUpperCase") &&
            (reference.prototypeDescriptor == "()Ljava/lang/String;" ||
             reference.prototypeDescriptor == "(Ljava/util/Locale;)Ljava/lang/String;");
        if (caseConversion) {
            if (reference.prototypeDescriptor == "(Ljava/util/Locale;)Ljava/lang/String;") {
                if (request.argumentWords.size() != 2)
                    return invalid("String case conversion argument count is invalid");
                const auto* locale = object(request.argumentWords[1]);
                if (locale == nullptr || locale->classDescriptor != "Ljava/util/Locale;")
                    return invalid("String case conversion requires a Locale");
                if ((!locale->stringValue.empty() && locale->stringValue != "en") ||
                    (!locale->textValue.empty() && locale->textValue != "US"))
                    return unsupported(
                        "String locale-sensitive case conversion is not implemented for this Locale");
            }
            const bool lower = reference.name == "toLowerCase";
            std::u16string converted = self;
            for (auto& ch : converted)
                ch = lower ? java_case::toLowerCase(ch) : java_case::toUpperCase(ch);
            AndroidObjectHandle text = 0;
            auto status = internString(encodeUtf8(converted), text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        const bool splitDefault = reference.name == "split" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;)[Ljava/lang/String;" &&
            request.argumentWords.size() == 2;
        const bool splitLimited = reference.name == "split" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;I)[Ljava/lang/String;" &&
            request.argumentWords.size() == 3;
        if (splitDefault || splitLimited) {
            const auto* regex = object(request.argumentWords[1]);
            if (regex == nullptr || regex->kind != AndroidObjectKind::String)
                return invalid("String.split regex is not a String");
            const int32_t limit = splitLimited ? static_cast<int32_t>(request.argumentWords[2]) : 0;
            std::vector<std::string> parts;
            auto status = java_regex::split(receiver->stringValue, regex->stringValue, 0, limit, parts);
            if (!status) return status;
            AndroidObjectHandle arrayHandle = 0;
            status = allocateObject("[Ljava/lang/String;", arrayHandle);
            if (!status) return status;
            auto* array = mutableObject(arrayHandle);
            if (array == nullptr) return invalid("String.split array allocation lost state");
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
                receiver->stringValue += javaObjectTextValue(*value, handle);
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
