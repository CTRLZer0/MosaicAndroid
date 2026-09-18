/*
 * MosaicAndroid — java.lang.Character semantics.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Source of truth: AOSP libcore java.lang.Character + ICU. Mosaic keeps deterministic
 * classification: the ASCII and Latin-1 ranges follow Unicode exactly, while codepoints
 * outside them answer conservatively until MosaicToolchain can generate the full Unicode
 * category tables as runtime data.
 */
#include <mosaicandroid/execution/AndroidExecution.h>

#include "../../../../core/AndroidExecutionInternal.h"
#include "../../../../core/JavaCaseMap.h"
#include "../../../../core/JavaValueFormat.h"

#include <string>

namespace mosaic::android {
using namespace execution_detail;

namespace {

constexpr std::string_view kCharacter = "Ljava/lang/Character;";
// AOSP caches Character.valueOf results in CharacterCache for 0..127.
constexpr uint16_t kCacheLimit = 128;

bool latin1Letter(uint16_t value) noexcept {
    return (value >= 0x00c0u && value <= 0x00d6u) || (value >= 0x00d8u && value <= 0x00f6u) ||
           (value >= 0x00f8u && value <= 0x00ffu);
}

bool javaIsDigit(uint32_t codePoint) noexcept {
    return codePoint >= '0' && codePoint <= '9';
}

bool javaIsLetter(uint32_t codePoint) noexcept {
    if (codePoint < 0x80u)
        return (codePoint >= 'A' && codePoint <= 'Z') || (codePoint >= 'a' && codePoint <= 'z');
    return latin1Letter(static_cast<uint16_t>(codePoint));
}

bool javaIsWhitespace(uint32_t codePoint) noexcept {
    // Character.isWhitespace deliberately excludes the non-breaking spaces that
    // Character.isSpaceChar covers.
    return (codePoint >= 0x0009u && codePoint <= 0x000du) || codePoint == 0x001cu ||
           codePoint == 0x001du || codePoint == 0x001eu || codePoint == 0x001fu ||
           codePoint == 0x0020u;
}

bool javaIsSpaceChar(uint32_t codePoint) noexcept {
    return codePoint == 0x0020u || codePoint == 0x00a0u || codePoint == 0x1680u ||
           (codePoint >= 0x2000u && codePoint <= 0x200au) || codePoint == 0x2028u ||
           codePoint == 0x2029u || codePoint == 0x202fu || codePoint == 0x205fu ||
           codePoint == 0x3000u;
}

bool javaIsUpperCase(uint32_t codePoint) noexcept {
    if (codePoint < 0x80u) return codePoint >= 'A' && codePoint <= 'Z';
    return (codePoint >= 0x00c0u && codePoint <= 0x00d6u) ||
           (codePoint >= 0x00d8u && codePoint <= 0x00deu);
}

bool javaIsLowerCase(uint32_t codePoint) noexcept {
    if (codePoint < 0x80u) return codePoint >= 'a' && codePoint <= 'z';
    return codePoint >= 0x00dfu && codePoint <= 0x00f6u
               ? true
               : (codePoint >= 0x00f8u && codePoint <= 0x00ffu);
}

char16_t javaToUpperCase(char16_t value) noexcept {
    return java_case::toUpperCase(value);
}

char16_t javaToLowerCase(char16_t value) noexcept {
    return java_case::toLowerCase(value);
}

int32_t javaNumericValue(uint32_t codePoint) noexcept {
    if (codePoint >= '0' && codePoint <= '9') return static_cast<int32_t>(codePoint - '0');
    if (codePoint >= 'A' && codePoint <= 'Z') return static_cast<int32_t>(codePoint - 'A' + 10);
    if (codePoint >= 'a' && codePoint <= 'z') return static_cast<int32_t>(codePoint - 'a' + 10);
    return -1;
}

int32_t javaDigitValue(uint32_t codePoint, uint32_t radix) noexcept {
    if (radix < 2u || radix > 36u) return -1;
    const int32_t numeric = javaNumericValue(codePoint);
    return numeric >= 0 && static_cast<uint32_t>(numeric) < radix ? numeric : -1;
}

}  // namespace

core::Status AndroidExecutionContext::dispatchJavaCharacterSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kCharacter) return core::Status::ok();
    handled = true;

    auto boxCharacter = [&](uint32_t value, AndroidObjectHandle& out) -> core::Status {
        // AOSP interns 0..127 in CharacterCache; mirroring that keeps identity comparisons
        // on cached characters behaving like the platform.
        if (value < kCacheLimit) {
            auto& cached = characterCache_[value];
            if (cached == 0) {
                auto status = allocateObject(std::string(kCharacter), cached);
                if (!status) return status;
                auto* boxed = mutableObject(cached);
                if (boxed == nullptr) return invalid("Character cache allocation lost object handle");
                boxed->intValue = static_cast<int32_t>(value);
            }
            out = cached;
            return core::Status::ok();
        }
        AndroidObjectHandle candidate = 0;
        auto status = allocateObject(std::string(kCharacter), candidate);
        if (!status) return status;
        auto* boxed = mutableObject(candidate);
        if (boxed == nullptr) return invalid("Character allocation lost object handle");
        boxed->intValue = static_cast<int32_t>(value);
        out = candidate;
        return core::Status::ok();
    };

    if (request.kind == DexInvokeKind::Static) {
        const std::string& prototype = reference.prototypeDescriptor;
        if (reference.name == "valueOf" && prototype == "(C)Ljava/lang/Character;" &&
            request.argumentWords.size() == 1) {
            AndroidObjectHandle boxed = 0;
            auto status = boxCharacter(request.argumentWords[0] & 0xffffu, boxed);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, boxed};
            return core::Status::ok();
        }
        if (reference.name == "toString" && prototype == "(C)Ljava/lang/String;" &&
            request.argumentWords.size() == 1) {
            AndroidObjectHandle text = 0;
            auto status =
                internString(encodeUtf16Unit(static_cast<char16_t>(request.argumentWords[0])), text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        if (reference.name == "toUpperCase" && prototype == "(C)C" &&
            request.argumentWords.size() == 1) {
            result = {DexValueKind::Int32, javaToUpperCase(static_cast<char16_t>(request.argumentWords[0]))};
            return core::Status::ok();
        }
        if (reference.name == "toLowerCase" && prototype == "(C)C" &&
            request.argumentWords.size() == 1) {
            result = {DexValueKind::Int32, javaToLowerCase(static_cast<char16_t>(request.argumentWords[0]))};
            return core::Status::ok();
        }
        if (reference.name == "compare" && prototype == "(CC)I" &&
            request.argumentWords.size() == 2) {
            result = {DexValueKind::Int32,
                      static_cast<uint32_t>(static_cast<int32_t>(request.argumentWords[0]) -
                                            static_cast<int32_t>(request.argumentWords[1]))};
            return core::Status::ok();
        }
        if (reference.name == "getNumericValue" &&
            (prototype == "(C)I" || prototype == "(I)I") && request.argumentWords.size() == 1) {
            result = {DexValueKind::Int32,
                      static_cast<uint32_t>(javaNumericValue(prototype == "(C)I"
                                                                 ? request.argumentWords[0] & 0xffffu
                                                                 : request.argumentWords[0]))};
            return core::Status::ok();
        }
        if (reference.name == "digit" && prototype == "(CI)I" &&
            request.argumentWords.size() == 2) {
            result = {DexValueKind::Int32,
                      static_cast<uint32_t>(
                          javaDigitValue(request.argumentWords[0] & 0xffffu,
                                         request.argumentWords[1]))};
            return core::Status::ok();
        }
        if (reference.name == "forDigit" && prototype == "(II)C" &&
            request.argumentWords.size() == 2) {
            const int32_t digit = static_cast<int32_t>(request.argumentWords[0]);
            const uint32_t radix = request.argumentWords[1];
            char16_t answer = 0;
            if (radix >= 2u && radix <= 36u && digit >= 0 &&
                static_cast<uint32_t>(digit) < radix) {
                answer = static_cast<char16_t>(digit < 10 ? u'0' + digit : u'a' + (digit - 10));
            }
            result = {DexValueKind::Int32, answer};
            return core::Status::ok();
        }
        const bool singleCodePointPredicate =
            (prototype == "(C)Z" && request.argumentWords.size() == 1) ||
            (prototype == "(I)Z" && request.argumentWords.size() == 1);
        if (singleCodePointPredicate) {
            const uint32_t argument = request.argumentWords[0];
            const uint32_t codePoint = prototype == "(C)Z" ? (argument & 0xffffu) : argument;
            bool answer = false;
            if (reference.name == "isDigit") answer = javaIsDigit(codePoint);
            else if (reference.name == "isLetter") answer = javaIsLetter(codePoint);
            else if (reference.name == "isLetterOrDigit")
                answer = javaIsLetter(codePoint) || javaIsDigit(codePoint);
            else if (reference.name == "isWhitespace") answer = javaIsWhitespace(codePoint);
            else if (reference.name == "isSpaceChar") answer = javaIsSpaceChar(codePoint);
            else if (reference.name == "isUpperCase") answer = javaIsUpperCase(codePoint);
            else if (reference.name == "isLowerCase") answer = javaIsLowerCase(codePoint);
            else if (reference.name == "isAlphabetic") answer = javaIsLetter(codePoint);
            else if (reference.name == "isDefined") answer = codePoint <= 0xffffu;
            else if (reference.name == "isBmpCodePoint") answer = codePoint <= 0xffffu;
            else if (reference.name == "isValidCodePoint") answer = codePoint <= 0x10ffffu;
            else if (reference.name == "isSupplementaryCodePoint") answer = codePoint > 0xffffu;
            else if (reference.name == "isSurrogate")
                answer = codePoint >= 0xd800u && codePoint <= 0xdfffu;
            else if (reference.name == "isHighSurrogate")
                answer = codePoint >= 0xd800u && codePoint <= 0xdbffu;
            else if (reference.name == "isLowSurrogate")
                answer = codePoint >= 0xdc00u && codePoint <= 0xdfffu;
            else
                return unsupported("java.lang.Character predicate is not implemented yet: " +
                                   reference.name);
            result = {DexValueKind::Int32, answer ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "charCount" && prototype == "(I)I" &&
            request.argumentWords.size() == 1) {
            result = {DexValueKind::Int32,
                      request.argumentWords[0] > 0xffffu ? 2u : 1u};
            return core::Status::ok();
        }
        if (reference.name == "toCodePoint" && prototype == "(CC)I" &&
            request.argumentWords.size() == 2) {
            const uint32_t high = request.argumentWords[0] & 0xffffu;
            const uint32_t low = request.argumentWords[1] & 0xffffu;
            if (!(high >= 0xd800u && high <= 0xdbffu && low >= 0xdc00u && low <= 0xdfffu))
                return invalid("Character.toCodePoint received a non-surrogate pair");
            result = {DexValueKind::Int32,
                      0x10000u + ((high - 0xd800u) << 10u) + (low - 0xdc00u)};
            return core::Status::ok();
        }
        return unsupported("java.lang.Character static is not implemented yet: " +
                           reference.name + prototype);
    }

    if (request.argumentWords.empty()) return invalid("java.lang.Character receiver is missing");
    const auto* receiver = object(request.argumentWords[0]);
    if (receiver == nullptr || receiver->classDescriptor != kCharacter)
        return invalid("java.lang.Character receiver is invalid");
    const uint16_t value = static_cast<uint16_t>(receiver->intValue);
    const std::string& prototype = reference.prototypeDescriptor;
    if (reference.name == "charValue" && prototype == "()C") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(value)};
        return core::Status::ok();
    }
    if (reference.name == "hashCode" && prototype == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(value)};
        return core::Status::ok();
    }
    if (reference.name == "toString" && prototype == "()Ljava/lang/String;") {
        AndroidObjectHandle text = 0;
        auto status = internString(encodeUtf16Unit(static_cast<char16_t>(value)), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.name == "equals" && prototype == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
        bool equal = false;
        if (request.argumentWords[1] != 0) {
            const auto* other = object(request.argumentWords[1]);
            equal = other != nullptr && other->classDescriptor == kCharacter &&
                    static_cast<uint16_t>(other->intValue) == value;
        }
        result = {DexValueKind::Int32, equal ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "compareTo" && prototype == "(Ljava/lang/Character;)I" &&
        request.argumentWords.size() == 2) {
        const auto* other = object(request.argumentWords[1]);
        if (other == nullptr || other->classDescriptor != kCharacter)
            return invalid("Character.compareTo requires a Character");
        result = {DexValueKind::Int32,
                  static_cast<uint32_t>(static_cast<int32_t>(value) -
                                        static_cast<int32_t>(static_cast<uint16_t>(other->intValue)))};
        return core::Status::ok();
    }
    return unsupported("java.lang.Character instance method is not implemented yet: " +
                       reference.name + prototype);
}

}  // namespace mosaic::android
