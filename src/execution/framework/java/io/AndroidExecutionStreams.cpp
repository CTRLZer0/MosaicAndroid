/*
 * MosaicAndroid — java.io stream semantics.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Source of truth: AOSP libcore java.io. Mosaic keeps byte content in AndroidObjectInfo's
 * byte payload and character content in its UTF-16-backed string value, so in-memory and
 * classpath-backed streams share one representation instead of per-class ad-hoc state.
 * Only UTF-8 decoding is provided while the runtime exposes a single default charset.
 */
#include <mosaicandroid/execution/AndroidExecution.h>

#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <string>

namespace mosaic::android {
using namespace execution_detail;

namespace {

constexpr std::string_view kInputStream = "Ljava/io/InputStream;";
constexpr std::string_view kByteArrayInputStream = "Ljava/io/ByteArrayInputStream;";
constexpr std::string_view kOutputStream = "Ljava/io/OutputStream;";
constexpr std::string_view kByteArrayOutputStream = "Ljava/io/ByteArrayOutputStream;";
constexpr std::string_view kReader = "Ljava/io/Reader;";
constexpr std::string_view kInputStreamReader = "Ljava/io/InputStreamReader;";
constexpr std::string_view kStringReader = "Ljava/io/StringReader;";
constexpr std::string_view kWriter = "Ljava/io/Writer;";
constexpr std::string_view kStringWriter = "Ljava/io/StringWriter;";
constexpr std::string_view kStringBuffer = "Ljava/lang/StringBuffer;";

// Returns the UTF-8 view of a charset name, or an empty string when Mosaic has no decoder
// for it yet. Java accepts the historical aliases for the default charset.
bool isUtf8Charset(std::string_view name) noexcept {
    std::string lowered;
    lowered.reserve(name.size());
    for (const char ch : name)
        lowered.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return lowered == "utf-8" || lowered == "utf8" || lowered.empty();
}

bool byteIndexInRange(const AndroidObjectInfo& array, int64_t offset, int64_t length) noexcept {
    return offset >= 0 && length >= 0 &&
           offset + length <= static_cast<int64_t>(array.arrayElements.size());
}

}  // namespace

core::Status AndroidExecutionContext::dispatchJavaStreamSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const std::string& descriptor = reference.classDescriptor;
    const bool inputByte = descriptor == kInputStream || descriptor == kByteArrayInputStream;
    const bool outputByte = descriptor == kOutputStream || descriptor == kByteArrayOutputStream;
    const bool reader = descriptor == kReader || descriptor == kInputStreamReader ||
                        descriptor == kStringReader;
    const bool writer = descriptor == kWriter || descriptor == kStringWriter;
    if (!inputByte && !outputByte && !reader && !writer) return core::Status::ok();
    handled = true;
    if (request.argumentWords.empty()) return invalid("java.io stream receiver is missing");

    auto charsetArgument = [&](size_t word, bool& utf8) -> core::Status {
        utf8 = true;
        if (request.argumentWords.size() <= word) return core::Status::ok();
        const auto* charset = object(request.argumentWords[word]);
        if (charset == nullptr || charset->kind != AndroidObjectKind::String)
            return invalid("java.io charset argument is not a String");
        utf8 = isUtf8Charset(charset->stringValue);
        return core::Status::ok();
    };

    // ---- byte input streams -------------------------------------------------------------
    if (inputByte) {
        auto* stream = mutableObject(request.argumentWords[0]);
        if (stream == nullptr) return invalid("java.io.InputStream receiver is invalid");
        if (reference.name == "<init>") {
            stream->bytePayload.clear();
            stream->longValue = 0;
            if (reference.prototypeDescriptor == "([B)V" && request.argumentWords.size() == 2) {
                const auto* source = object(request.argumentWords[1]);
                if (source == nullptr) return invalid("ByteArrayInputStream buffer is invalid");
                stream->bytePayload.clear();
                for (const auto& element : source->arrayElements)
                    stream->bytePayload.push_back(static_cast<uint8_t>(element.bits));
            } else if (reference.prototypeDescriptor == "([BII)V" &&
                       request.argumentWords.size() == 4) {
                const auto* source = object(request.argumentWords[1]);
                if (source == nullptr) return invalid("ByteArrayInputStream buffer is invalid");
                const int64_t offset = static_cast<int32_t>(request.argumentWords[2]);
                const int64_t length = static_cast<int32_t>(request.argumentWords[3]);
                if (!byteIndexInRange(*source, offset, length))
                    return invalid("ByteArrayInputStream would throw IndexOutOfBoundsException");
                for (int64_t index = 0; index < length; ++index)
                    stream->bytePayload.push_back(
                        static_cast<uint8_t>(source->arrayElements[offset + index].bits));
            } else {
                return unsupported("java.io.InputStream constructor is not implemented yet: " +
                                   reference.prototypeDescriptor);
            }
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        const uint64_t position = stream->longValue;
        const size_t available =
            position >= stream->bytePayload.size()
                ? 0u
                : stream->bytePayload.size() - static_cast<size_t>(position);
        if (reference.name == "available" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(available)};
            return core::Status::ok();
        }
        if (reference.name == "close" && reference.prototypeDescriptor == "()V") {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "markSupported" && reference.prototypeDescriptor == "()Z") {
            result = {DexValueKind::Int32, descriptor == kByteArrayInputStream ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "mark" && reference.prototypeDescriptor == "(I)V") {
            stream->intValue = static_cast<int32_t>(position);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "reset" && reference.prototypeDescriptor == "()V") {
            stream->longValue = static_cast<uint32_t>(stream->intValue);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "skip" && reference.prototypeDescriptor == "(J)J" &&
            request.argumentWords.size() == 3) {
            const uint64_t skipped = std::min<uint64_t>(
                static_cast<uint64_t>(request.argumentWords[1]) |
                    (static_cast<uint64_t>(request.argumentWords[2]) << 32u),
                available);
            stream->longValue = position + skipped;
            result = {DexValueKind::Wide64, skipped};
            return core::Status::ok();
        }
        if (reference.name == "read" && reference.prototypeDescriptor == "()I") {
            if (available == 0) {
                result = {DexValueKind::Int32, 0xffffffffu};
                return core::Status::ok();
            }
            result = {DexValueKind::Int32,
                      static_cast<uint32_t>(stream->bytePayload[static_cast<size_t>(position)])};
            stream->longValue = position + 1;
            return core::Status::ok();
        }
        if (reference.name == "readAllBytes" && reference.prototypeDescriptor == "()[B") {
            AndroidObjectHandle bytes = 0;
            auto status = allocateObject("[B", bytes);
            if (!status) return status;
            auto* array = mutableObject(bytes);
            if (array == nullptr) return invalid("InputStream.readAllBytes lost array state");
            array->kind = AndroidObjectKind::ObjectArray;
            array->arrayDescriptor = "[B";
            for (size_t index = static_cast<size_t>(position); index < stream->bytePayload.size();
                 ++index)
                array->arrayElements.push_back({DexValueKind::Int32, stream->bytePayload[index]});
            stream->longValue = stream->bytePayload.size();
            result = {DexValueKind::ObjectReference, bytes};
            return core::Status::ok();
        }
        const bool readInto = reference.name == "read" &&
                              (reference.prototypeDescriptor == "([B)I" ||
                               reference.prototypeDescriptor == "([BII)I");
        if (readInto) {
            const auto* target = object(request.argumentWords[1]);
            if (target == nullptr)
                return invalid("InputStream.read target buffer is invalid");
            int64_t offset = 0;
            int64_t length = static_cast<int64_t>(target->arrayElements.size());
            if (reference.prototypeDescriptor == "([BII)I") {
                if (request.argumentWords.size() != 4)
                    return invalid("InputStream.read(byte[],int,int) argument count is invalid");
                offset = static_cast<int32_t>(request.argumentWords[2]);
                length = static_cast<int32_t>(request.argumentWords[3]);
            }
            if (!byteIndexInRange(*target, offset, length))
                return invalid("InputStream.read would throw IndexOutOfBoundsException");
            const size_t copied = available == 0
                                      ? 0u
                                      : std::min<size_t>(available, static_cast<size_t>(length));
            auto* mutableTarget = mutableObject(request.argumentWords[1]);
            if (mutableTarget == nullptr) return invalid("InputStream.read target became invalid");
            for (size_t index = 0; index < copied; ++index)
                mutableTarget->arrayElements[static_cast<size_t>(offset) + index] = {
                    DexValueKind::Int32,
                    stream->bytePayload[static_cast<size_t>(position) + index]};
            stream->longValue = position + copied;
            result = {DexValueKind::Int32, copied == 0 ? 0xffffffffu : static_cast<uint32_t>(copied)};
            return core::Status::ok();
        }
        return unsupported("java.io.InputStream method is not implemented yet: " +
                           reference.name + reference.prototypeDescriptor);
    }

    // ---- byte output streams ------------------------------------------------------------
    if (outputByte) {
        auto* stream = mutableObject(request.argumentWords[0]);
        if (stream == nullptr) return invalid("java.io.OutputStream receiver is invalid");
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
            stream->bytePayload.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "flush" && reference.prototypeDescriptor == "()V") {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "close" && reference.prototypeDescriptor == "()V") {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "size" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(stream->bytePayload.size())};
            return core::Status::ok();
        }
        if (reference.name == "reset" && reference.prototypeDescriptor == "()V") {
            stream->bytePayload.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "toByteArray" && reference.prototypeDescriptor == "()[B") {
            AndroidObjectHandle bytes = 0;
            auto status = allocateObject("[B", bytes);
            if (!status) return status;
            auto* array = mutableObject(bytes);
            if (array == nullptr) return invalid("ByteArrayOutputStream.toByteArray lost array state");
            array->kind = AndroidObjectKind::ObjectArray;
            array->arrayDescriptor = "[B";
            for (const uint8_t byte : stream->bytePayload)
                array->arrayElements.push_back({DexValueKind::Int32, byte});
            result = {DexValueKind::ObjectReference, bytes};
            return core::Status::ok();
        }
        if (reference.name == "toString" &&
            (reference.prototypeDescriptor == "()Ljava/lang/String;" ||
             reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/String;")) {
            bool utf8 = true;
            auto status = charsetArgument(1, utf8);
            if (!status) return status;
            if (!utf8)
                return unsupported(
                    "ByteArrayOutputStream.toString requires a charset decoder that is not "
                    "implemented yet");
            AndroidObjectHandle text = 0;
            status = internString(stream->stringValue.empty()
                                      ? std::string(stream->bytePayload.begin(),
                                                    stream->bytePayload.end())
                                      : stream->stringValue,
                                  text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        if (reference.name == "write") {
            if (reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
                stream->bytePayload.push_back(static_cast<uint8_t>(request.argumentWords[1]));
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
            if (reference.prototypeDescriptor == "([B)V" ||
                reference.prototypeDescriptor == "([BII)V") {
                const auto* source = object(request.argumentWords[1]);
                if (source == nullptr) return invalid("OutputStream.write buffer is invalid");
                int64_t offset = 0;
                int64_t length = static_cast<int64_t>(source->arrayElements.size());
                if (reference.prototypeDescriptor == "([BII)V") {
                    if (request.argumentWords.size() != 4)
                        return invalid("OutputStream.write(byte[],int,int) argument count is invalid");
                    offset = static_cast<int32_t>(request.argumentWords[2]);
                    length = static_cast<int32_t>(request.argumentWords[3]);
                }
                if (!byteIndexInRange(*source, offset, length))
                    return invalid("OutputStream.write would throw IndexOutOfBoundsException");
                for (int64_t index = 0; index < length; ++index)
                    stream->bytePayload.push_back(
                        static_cast<uint8_t>(source->arrayElements[offset + index].bits));
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
        }
        return unsupported("java.io.OutputStream method is not implemented yet: " +
                           reference.name + reference.prototypeDescriptor);
    }

    // ---- character readers --------------------------------------------------------------
    if (reader) {
        auto* stream = mutableObject(request.argumentWords[0]);
        if (stream == nullptr) return invalid("java.io.Reader receiver is invalid");
        auto utf16 = [&](std::u16string& out) -> core::Status {
            if (!decodeUtf16(stream->stringValue, out))
                return invalid("java.io.Reader backing text is not valid UTF-8");
            return core::Status::ok();
        };
        if (reference.name == "<init>") {
            stream->stringValue.clear();
            stream->longValue = 0;
            if (descriptor == kStringReader && reference.prototypeDescriptor == "(Ljava/lang/String;)V" &&
                request.argumentWords.size() == 2) {
                const auto* source = object(request.argumentWords[1]);
                if (source == nullptr || source->kind != AndroidObjectKind::String)
                    return invalid("StringReader requires a String source");
                stream->stringValue = source->stringValue;
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
            if (descriptor == kInputStreamReader) {
                if (request.argumentWords.size() < 2)
                    return invalid("InputStreamReader requires an InputStream");
                const auto* source = object(request.argumentWords[1]);
                if (source == nullptr || source->classDescriptor != kByteArrayInputStream)
                    return unsupported(
                        "InputStreamReader requires a Mosaic in-memory byte stream");
                bool utf8 = true;
                auto status = charsetArgument(2, utf8);
                if (!status) return status;
                if (!utf8)
                    return unsupported(
                        "InputStreamReader charset decoding is not implemented yet");
                std::u16string decoded;
                if (!decodeUtf16(std::string(source->bytePayload.begin(),
                                             source->bytePayload.end()),
                                 decoded))
                    return invalid("InputStreamReader source is not valid UTF-8");
                stream->stringValue = encodeUtf16(decoded);
                stream->relatedHandle = request.argumentWords[1];
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
            return unsupported("java.io.Reader constructor is not implemented yet: " +
                               reference.prototypeDescriptor);
        }
        if (reference.name == "close" && reference.prototypeDescriptor == "()V") {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "getEncoding" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle text = 0;
            auto status = internString("UTF8", text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        if (reference.name == "markSupported" && reference.prototypeDescriptor == "()Z") {
            result = {DexValueKind::Int32, descriptor == kStringReader ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "mark" && reference.prototypeDescriptor == "(I)V") {
            stream->intValue = static_cast<int32_t>(stream->longValue);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "reset" && reference.prototypeDescriptor == "()V") {
            stream->longValue = static_cast<uint32_t>(stream->intValue);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        std::u16string content;
        auto status = utf16(content);
        if (!status) return status;
        const size_t position = static_cast<size_t>(
            std::min<uint64_t>(stream->longValue, content.size()));
        if (reference.name == "ready" && reference.prototypeDescriptor == "()Z") {
            result = {DexValueKind::Int32, position < content.size() ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "skip" && reference.prototypeDescriptor == "(J)J" &&
            request.argumentWords.size() == 3) {
            const uint64_t requested =
                static_cast<uint64_t>(request.argumentWords[1]) |
                (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
            const size_t skipped = std::min<size_t>(requested, content.size() - position);
            stream->longValue = position + skipped;
            result = {DexValueKind::Wide64, skipped};
            return core::Status::ok();
        }
        if (reference.name == "read") {
            if (reference.prototypeDescriptor == "()I") {
                if (position >= content.size()) {
                    result = {DexValueKind::Int32, 0xffffffffu};
                    return core::Status::ok();
                }
                result = {DexValueKind::Int32, content[position]};
                stream->longValue = position + 1;
                return core::Status::ok();
            }
            if (reference.prototypeDescriptor == "([C)I" ||
                reference.prototypeDescriptor == "([CII)I") {
                const auto* target = object(request.argumentWords[1]);
                if (target == nullptr) return invalid("Reader.read target buffer is invalid");
                int64_t offset = 0;
                int64_t length = static_cast<int64_t>(target->arrayElements.size());
                if (reference.prototypeDescriptor == "([CII)I") {
                    if (request.argumentWords.size() != 4)
                        return invalid("Reader.read(char[],int,int) argument count is invalid");
                    offset = static_cast<int32_t>(request.argumentWords[2]);
                    length = static_cast<int32_t>(request.argumentWords[3]);
                }
                if (!byteIndexInRange(*target, offset, length))
                    return invalid("Reader.read would throw IndexOutOfBoundsException");
                if (position >= content.size()) {
                    result = {DexValueKind::Int32, 0xffffffffu};
                    return core::Status::ok();
                }
                const size_t copied =
                    std::min<size_t>(content.size() - position, static_cast<size_t>(length));
                auto* mutableTarget = mutableObject(request.argumentWords[1]);
                if (mutableTarget == nullptr) return invalid("Reader.read target became invalid");
                for (size_t index = 0; index < copied; ++index)
                    mutableTarget->arrayElements[static_cast<size_t>(offset) + index] = {
                        DexValueKind::Int32, content[position + index]};
                stream->longValue = position + copied;
                result = {DexValueKind::Int32, static_cast<uint32_t>(copied)};
                return core::Status::ok();
            }
        }
        return unsupported("java.io.Reader method is not implemented yet: " +
                           reference.name + reference.prototypeDescriptor);
    }

    // ---- character writers --------------------------------------------------------------
    if (writer) {
        auto* stream = mutableObject(request.argumentWords[0]);
        if (stream == nullptr) return invalid("java.io.Writer receiver is invalid");
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
            stream->stringValue.clear();
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if ((reference.name == "flush" || reference.name == "close") &&
            reference.prototypeDescriptor == "()V") {
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.name == "getBuffer" && reference.prototypeDescriptor == "()Ljava/lang/StringBuffer;") {
            AndroidObjectHandle buffer = 0;
            auto status = allocateObject(std::string(kStringBuffer), buffer);
            if (!status) return status;
            auto* internal = mutableObject(buffer);
            if (internal == nullptr) return invalid("StringWriter.getBuffer lost buffer state");
            internal->stringValue = stream->stringValue;
            result = {DexValueKind::ObjectReference, buffer};
            return core::Status::ok();
        }
        if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            AndroidObjectHandle text = 0;
            auto status = internString(stream->stringValue, text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        auto appendText = [&](std::u16string_view piece) -> core::Status {
            std::u16string current;
            if (!decodeUtf16(stream->stringValue, current))
                return invalid("java.io.Writer backing text is not valid UTF-8");
            current.append(piece);
            stream->stringValue = encodeUtf16(current);
            return core::Status::ok();
        };
        auto textArgument = [&](size_t word, std::u16string& out, bool& valid) -> core::Status {
            valid = true;
            if (request.argumentWords.size() <= word || request.argumentWords[word] == 0) {
                valid = false;
                return core::Status::ok();
            }
            const auto* value = object(request.argumentWords[word]);
            if (value == nullptr || value->kind != AndroidObjectKind::String) {
                valid = false;
                return core::Status::ok();
            }
            return decodeUtf16(value->stringValue, out) ? core::Status::ok()
                                                        : invalid("Writer argument is not UTF-8");
        };
        if (reference.name == "write") {
            if (reference.prototypeDescriptor == "(I)V" && request.argumentWords.size() == 2) {
                std::u16string piece(1, static_cast<char16_t>(request.argumentWords[1]));
                auto status = appendText(piece);
                if (!status) return status;
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
            if (reference.prototypeDescriptor == "(Ljava/lang/String;)V" ||
                reference.prototypeDescriptor == "(Ljava/lang/String;II)V") {
                std::u16string text;
                bool valid = false;
                auto status = textArgument(1, text, valid);
                if (!status) return status;
                if (!valid) return invalid("Writer.write received a non-String argument");
                if (reference.prototypeDescriptor == "(Ljava/lang/String;II)V") {
                    const int64_t offset = static_cast<int32_t>(request.argumentWords[2]);
                    const int64_t length = static_cast<int32_t>(request.argumentWords[3]);
                    if (offset < 0 || length < 0 ||
                        static_cast<size_t>(offset + length) > text.size())
                        return invalid("Writer.write would throw IndexOutOfBoundsException");
                    text = text.substr(static_cast<size_t>(offset), static_cast<size_t>(length));
                }
                status = appendText(text);
                if (!status) return status;
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
            if (reference.prototypeDescriptor == "([C)V" ||
                reference.prototypeDescriptor == "([CII)V") {
                const auto* source = object(request.argumentWords[1]);
                if (source == nullptr) return invalid("Writer.write buffer is invalid");
                int64_t offset = 0;
                int64_t length = static_cast<int64_t>(source->arrayElements.size());
                if (reference.prototypeDescriptor == "([CII)V") {
                    if (request.argumentWords.size() != 4)
                        return invalid("Writer.write(char[],int,int) argument count is invalid");
                    offset = static_cast<int32_t>(request.argumentWords[2]);
                    length = static_cast<int32_t>(request.argumentWords[3]);
                }
                if (!byteIndexInRange(*source, offset, length))
                    return invalid("Writer.write would throw IndexOutOfBoundsException");
                std::u16string piece;
                piece.reserve(static_cast<size_t>(length));
                for (int64_t index = 0; index < length; ++index)
                    piece.push_back(static_cast<char16_t>(source->arrayElements[offset + index].bits));
                auto status = appendText(piece);
                if (!status) return status;
                result.kind = DexValueKind::Void;
                return core::Status::ok();
            }
        }
        if (reference.name == "append" && request.argumentWords.size() >= 2) {
            std::u16string piece;
            bool valid = false;
            auto status = textArgument(1, piece, valid);
            if (!status) return status;
            if (!valid) piece = u"null";
            if (reference.prototypeDescriptor == "(Ljava/lang/CharSequence;II)Ljava/io/Writer;" ||
                reference.prototypeDescriptor == "(Ljava/lang/CharSequence;II)Ljava/lang/Appendable;") {
                const int64_t start = static_cast<int32_t>(request.argumentWords[2]);
                const int64_t end = static_cast<int32_t>(request.argumentWords[3]);
                if (start < 0 || end < start || static_cast<size_t>(end) > piece.size())
                    return invalid("Writer.append would throw IndexOutOfBoundsException");
                piece = piece.substr(static_cast<size_t>(start),
                                     static_cast<size_t>(end - start));
            }
            status = appendText(piece);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, request.argumentWords[0]};
            return core::Status::ok();
        }
        return unsupported("java.io.Writer method is not implemented yet: " +
                           reference.name + reference.prototypeDescriptor);
    }

    return unsupported("java.io stream semantics reached an unreachable dispatch state");
}

}  // namespace mosaic::android
