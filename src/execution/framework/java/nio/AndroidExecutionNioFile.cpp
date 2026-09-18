/*
 * MosaicAndroid — java.nio.file.Path / Files semantics.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Source of truth: AOSP libcore java.nio.file. Path stays a thin lexical wrapper over the
 * guest path (the same identity java.io.File uses), and Files exposes the stat-like
 * operations guests actually rely on, resolved through the sandbox backend so no host path
 * ever escapes into guest state.
 */
#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/runtime/AndroidPlatformBackend.h>

#include "../../../core/AndroidExecutionInternal.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace mosaic::android {
using namespace execution_detail;

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kPath = "Ljava/nio/file/Path;";
constexpr std::string_view kFiles = "Ljava/nio/file/Files;";
constexpr std::string_view kFile = "Ljava/io/File;";
constexpr std::string_view kByteArrayInputStream = "Ljava/io/ByteArrayInputStream;";

/// Files size/character limits keep a malformed call from materializing unbounded data.
constexpr size_t kMaximumReadBytes = 256u * 1024u * 1024u;

}  // namespace

core::Status AndroidExecutionContext::dispatchJavaNioFileSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kPath && reference.classDescriptor != kFiles)
        return core::Status::ok();
    handled = true;

    auto pathText = [&](size_t word, std::string& out) -> core::Status {
        if (request.argumentWords.size() <= word || request.argumentWords[word] == 0)
            return invalid("java.nio.file requires a path argument");
        const auto* value = object(request.argumentWords[word]);
        if (value == nullptr || value->classDescriptor != kPath)
            return invalid("java.nio.file path argument is not a Path");
        out = value->stringValue;
        return core::Status::ok();
    };
    auto allocatePath = [&](std::string value, AndroidObjectHandle& out) -> core::Status {
        auto status = allocateObject(std::string(kPath), out);
        if (!status) return status;
        auto* wrapper = mutableObject(out);
        if (wrapper == nullptr) return invalid("java.nio.file.Path allocation lost state");
        wrapper->stringValue = normalizedGuestPath(value);
        return core::Status::ok();
    };
    auto hostPath = [&](std::string_view guestPath, process::SandboxAccess access,
                        std::string& host) -> core::Status {
        if (backend_ == nullptr)
            return core::Status::error(core::StatusCode::InternalError,
                                       "java.nio.file has no Android platform backend");
        return backend_->resolvePath(guestAbsolutePath(guestPath), access, host);
    };

    if (reference.classDescriptor == kPath) {
        if (request.argumentWords.empty()) return invalid("java.nio.file.Path receiver is missing");
        const auto* path = object(request.argumentWords[0]);
        if (path == nullptr || path->classDescriptor != kPath)
            return invalid("java.nio.file.Path receiver is invalid");
        if ((reference.name == "toString" &&
             reference.prototypeDescriptor == "()Ljava/lang/String;") ||
            (reference.name == "getFileName" &&
             reference.prototypeDescriptor == "()Ljava/nio/file/Path;")) {
            if (reference.name == "toString") {
                AndroidObjectHandle text = 0;
                auto status = internString(path->stringValue, text);
                if (!status) return status;
                result = {DexValueKind::ObjectReference, text};
                return core::Status::ok();
            }
            const fs::path value(path->stringValue);
            AndroidObjectHandle fileName = 0;
            auto status = allocatePath(value.filename().generic_string(), fileName);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, fileName};
            return core::Status::ok();
        }
        if ((reference.name == "getParent" && reference.prototypeDescriptor == "()Ljava/nio/file/Path;") ||
            (reference.name == "getRoot" && reference.prototypeDescriptor == "()Ljava/nio/file/Path;")) {
            const fs::path value(path->stringValue);
            const fs::path part = reference.name == "getRoot" ? value.root_path() : value.parent_path();
            if (part.empty()) {
                result = {DexValueKind::ObjectReference, 0};
                return core::Status::ok();
            }
            AndroidObjectHandle parent = 0;
            auto status = allocatePath(part.generic_string(), parent);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, parent};
            return core::Status::ok();
        }
        if (reference.name == "toFile" && reference.prototypeDescriptor == "()Ljava/io/File;") {
            AndroidObjectHandle file = 0;
            auto status = allocateObject(std::string(kFile), file);
            if (!status) return status;
            auto* wrapper = mutableObject(file);
            if (wrapper == nullptr) return invalid("Path.toFile allocation lost state");
            wrapper->stringValue = path->stringValue;
            result = {DexValueKind::ObjectReference, file};
            return core::Status::ok();
        }
        if ((reference.name == "toAbsolutePath" || reference.name == "normalize") &&
            reference.prototypeDescriptor == "()Ljava/nio/file/Path;") {
            AndroidObjectHandle converted = 0;
            auto status = allocatePath(reference.name == "toAbsolutePath"
                                           ? guestAbsolutePath(path->stringValue)
                                           : normalizedGuestPath(path->stringValue),
                                       converted);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, converted};
            return core::Status::ok();
        }
        if (reference.name == "resolve" &&
            (reference.prototypeDescriptor == "(Ljava/nio/file/Path;)Ljava/nio/file/Path;" ||
             reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/nio/file/Path;") &&
            request.argumentWords.size() == 2) {
            std::string other;
            if (reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/nio/file/Path;") {
                const auto* text = object(request.argumentWords[1]);
                if (text == nullptr || text->kind != AndroidObjectKind::String)
                    return invalid("Path.resolve(String) requires a String");
                other = text->stringValue;
            } else {
                auto status = pathText(1, other);
                if (!status) return status;
            }
            fs::path combined(other);
            if (combined.is_absolute()) {
                AndroidObjectHandle resolved = 0;
                auto status = allocatePath(other, resolved);
                if (!status) return status;
                result = {DexValueKind::ObjectReference, resolved};
                return core::Status::ok();
            }
            AndroidObjectHandle resolved = 0;
            auto status = allocatePath(joinGuestPath(path->stringValue, other), resolved);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, resolved};
            return core::Status::ok();
        }
        if (reference.name == "isAbsolute" && reference.prototypeDescriptor == "()Z") {
            result = {DexValueKind::Int32, fs::path(path->stringValue).is_absolute() ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "equals" &&
            reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            bool equal = false;
            if (request.argumentWords[1] != 0) {
                const auto* other = object(request.argumentWords[1]);
                equal = other != nullptr && other->classDescriptor == kPath &&
                        other->stringValue == path->stringValue;
            }
            result = {DexValueKind::Int32, equal ? 1u : 0u};
            return core::Status::ok();
        }
        if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
            uint32_t hash = 0;
            for (const char ch : path->stringValue) hash = hash * 31u + static_cast<uint8_t>(ch);
            result = {DexValueKind::Int32, hash};
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    // ---- java.nio.file.Files -----------------------------------------------------------
    const bool statCall = (reference.name == "exists" || reference.name == "notExists" ||
                           reference.name == "isReadable" || reference.name == "isWritable" ||
                           reference.name == "isExecutable" || reference.name == "isDirectory" ||
                           reference.name == "isRegularFile" || reference.name == "size" ||
                           reference.name == "isSymbolicLink" || reference.name == "isHidden");
    if (statCall &&
        (reference.prototypeDescriptor == "(Ljava/nio/file/Path;)Z" ||
         reference.prototypeDescriptor == "(Ljava/nio/file/Path;[Ljava/nio/file/LinkOption;)Z" ||
         reference.prototypeDescriptor == "(Ljava/nio/file/Path;)J" ||
         reference.prototypeDescriptor == "(Ljava/nio/file/Path;[Ljava/nio/file/LinkOption;)J")) {
        std::string guestPath;
        auto status = pathText(0, guestPath);
        if (!status) return status;
        const bool writes = reference.name == "isWritable";
        const auto access = writes ? process::SandboxAccess::Write : process::SandboxAccess::Metadata;
        std::string host;
        status = hostPath(guestPath, access, host);
        if (!status) {
            // A path outside the sandbox behaves like a missing file for the predicate forms.
            if (reference.prototypeDescriptor.ends_with(")Z")) {
                result = {DexValueKind::Int32, reference.name == "notExists" ? 1u : 0u};
                return core::Status::ok();
            }
            return status;
        }
        std::error_code ec;
        if (reference.name == "size") {
            const bool regular = fs::is_regular_file(host, ec) && !ec;
            result = {DexValueKind::Wide64, regular ? fs::file_size(host, ec) : 0u};
            return core::Status::ok();
        }
        bool answer = false;
        if (reference.name == "exists") answer = fs::exists(host, ec) && !ec;
        else if (reference.name == "notExists") answer = !(fs::exists(host, ec) && !ec);
        else if (reference.name == "isReadable" || reference.name == "isWritable" ||
                 reference.name == "isExecutable")
            answer = fs::exists(host, ec) && !ec;
        else if (reference.name == "isDirectory") answer = fs::is_directory(host, ec) && !ec;
        else if (reference.name == "isRegularFile") answer = fs::is_regular_file(host, ec) && !ec;
        else if (reference.name == "isSymbolicLink") answer = fs::is_symlink(host, ec) && !ec;
        else if (reference.name == "isHidden") answer = fs::path(host).filename().string().starts_with('.');
        result = {DexValueKind::Int32, answer ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "readAllBytes" &&
        reference.prototypeDescriptor == "(Ljava/nio/file/Path;)[B" &&
        request.argumentWords.size() == 1) {
        std::string guestPath;
        auto status = pathText(0, guestPath);
        if (!status) return status;
        std::string host;
        status = hostPath(guestPath, process::SandboxAccess::Read, host);
        if (!status) return status;
        std::ifstream input(host, std::ios::binary);
        if (!input.is_open())
            return core::Status::error(core::StatusCode::NotFound,
                                       "Files.readAllBytes cannot open " + guestPath);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)),
                                   std::istreambuf_iterator<char>());
        if (bytes.size() > kMaximumReadBytes)
            return unsupported("Files.readAllBytes exceeds the runtime read limit");
        AndroidObjectHandle array = 0;
        status = allocateObject("[B", array);
        if (!status) return status;
        auto* materialized = mutableObject(array);
        if (materialized == nullptr) return invalid("Files.readAllBytes lost array state");
        materialized->kind = AndroidObjectKind::ObjectArray;
        materialized->arrayDescriptor = "[B";
        for (const uint8_t byte : bytes)
            materialized->arrayElements.push_back({DexValueKind::Int32, byte});
        result = {DexValueKind::ObjectReference, array};
        return core::Status::ok();
    }
    if ((reference.name == "readString" &&
         (reference.prototypeDescriptor == "(Ljava/nio/file/Path;)Ljava/lang/String;" ||
          reference.prototypeDescriptor ==
              "(Ljava/nio/file/Path;Ljava/nio/charset/Charset;)Ljava/lang/String;")) ||
        reference.name == "newInputStream") {
        std::string guestPath;
        auto status = pathText(0, guestPath);
        if (!status) return status;
        std::string host;
        status = hostPath(guestPath, process::SandboxAccess::Read, host);
        if (!status) return status;
        std::ifstream input(host, std::ios::binary);
        if (!input.is_open())
            return core::Status::error(core::StatusCode::NotFound,
                                       "Files cannot open " + guestPath);
        std::string content((std::istreambuf_iterator<char>(input)),
                            std::istreambuf_iterator<char>());
        if (content.size() > kMaximumReadBytes)
            return unsupported("Files read exceeds the runtime read limit");
        if (reference.name == "readString") {
            AndroidObjectHandle text = 0;
            status = internString(std::move(content), text);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, text};
            return core::Status::ok();
        }
        AndroidObjectHandle stream = 0;
        status = allocateObject(std::string(kByteArrayInputStream), stream);
        if (!status) return status;
        auto* materialized = mutableObject(stream);
        if (materialized == nullptr) return invalid("Files.newInputStream lost stream state");
        materialized->bytePayload.assign(content.begin(), content.end());
        result = {DexValueKind::ObjectReference, stream};
        return core::Status::ok();
    }
    if (reference.name == "writeString" &&
        (reference.prototypeDescriptor ==
             "(Ljava/nio/file/Path;Ljava/lang/CharSequence;[Ljava/nio/file/OpenOption;)Ljava/nio/file/Path;" ||
         reference.prototypeDescriptor == "(Ljava/nio/file/Path;Ljava/lang/CharSequence;)Ljava/nio/file/Path;") &&
        request.argumentWords.size() >= 2) {
        std::string guestPath;
        auto status = pathText(0, guestPath);
        if (!status) return status;
        std::u16string text;
        if (request.argumentWords[1] != 0) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr)
                return invalid("Files.writeString requires a CharSequence");
            decodeUtf16(source->stringValue, text);
        }
        std::string host;
        status = hostPath(guestPath, process::SandboxAccess::Write, host);
        if (!status) return status;
        std::ofstream output(host, std::ios::binary | std::ios::trunc);
        if (!output.is_open())
            return core::Status::error(core::StatusCode::NotFound,
                                       "Files.writeString cannot open " + guestPath);
        const std::string bytes = encodeUtf16(text);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.close();
        AndroidObjectHandle written = 0;
        status = allocatePath(guestPath, written);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, written};
        return core::Status::ok();
    }
    if (reference.name == "delete" &&
        (reference.prototypeDescriptor == "(Ljava/nio/file/Path;)V" ||
         reference.prototypeDescriptor == "(Ljava/nio/file/Path;[Ljava/nio/file/OpenOption;)V") &&
        request.argumentWords.size() >= 1) {
        std::string guestPath;
        auto status = pathText(0, guestPath);
        if (!status) return status;
        std::string host;
        status = hostPath(guestPath, process::SandboxAccess::Write, host);
        if (!status) return status;
        std::error_code ec;
        fs::remove(host, ec);
        if (ec)
            return core::Status::error(core::StatusCode::NotFound,
                                       "Files.delete failed for " + guestPath);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "createDirectories" &&
        (reference.prototypeDescriptor == "(Ljava/nio/file/Path;[Ljava/nio/file/attribute/FileAttribute;)Ljava/nio/file/Path;" ||
         reference.prototypeDescriptor == "(Ljava/nio/file/Path;)Ljava/nio/file/Path;") &&
        request.argumentWords.size() >= 1) {
        std::string guestPath;
        auto status = pathText(0, guestPath);
        if (!status) return status;
        std::string host;
        status = hostPath(guestPath, process::SandboxAccess::Create, host);
        if (!status) return status;
        std::error_code ec;
        fs::create_directories(host, ec);
        if (ec && !fs::is_directory(host, ec))
            return core::Status::error(core::StatusCode::NotFound,
                                       "Files.createDirectories failed for " + guestPath);
        AndroidObjectHandle created = 0;
        status = allocatePath(guestPath, created);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, created};
        return core::Status::ok();
    }

    return unsupported("java.nio.file method is not implemented yet: " + reference.name +
                       reference.prototypeDescriptor);
}

}  // namespace mosaic::android
