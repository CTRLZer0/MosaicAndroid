#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/runtime/AndroidPlatformBackend.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <filesystem>

namespace mosaic::android {
using namespace execution_detail;
namespace {
namespace fs = std::filesystem;
constexpr std::string_view kFile = "Ljava/io/File;";

std::string normalizedGuestPath(std::string_view value) {
    if (value.empty()) return {};
    fs::path path(value);
    return path.lexically_normal().generic_string();
}

std::string joinGuestPath(std::string_view parent, std::string_view child) {
    if (parent.empty()) return normalizedGuestPath(child);
    if (child.empty()) return normalizedGuestPath(parent);
    fs::path path(parent);
    path /= fs::path(child);
    return path.lexically_normal().generic_string();
}
}

core::Status AndroidExecutionContext::dispatchJavaIoSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kFile) return core::Status::ok();
    handled = true;

    auto stringValue = [&](AndroidObjectHandle handle, std::string& out) -> core::Status {
        const auto* value = object(handle);
        if (value == nullptr || value->kind != AndroidObjectKind::String)
            return invalid("java.io.File requires String path arguments");
        out = value->stringValue;
        return core::Status::ok();
    };
    auto allocateFile = [&](std::string path, AndroidObjectHandle& out) -> core::Status {
        auto status = allocateObject(kFile, out);
        if (!status) return status;
        auto* file = mutableObject(out);
        if (file == nullptr) return invalid("java.io.File allocation lost state");
        file->stringValue = normalizedGuestPath(path);
        return core::Status::ok();
    };
    auto guestAbsolute = [&](const AndroidObjectInfo& file) -> std::string {
        if (file.stringValue.empty()) return "/";
        fs::path path(file.stringValue);
        if (path.is_absolute()) return path.lexically_normal().generic_string();
        return (fs::path("/") / path).lexically_normal().generic_string();
    };
    auto resolve = [&](const AndroidObjectInfo& file, process::SandboxAccess access,
                       std::string& host) -> core::Status {
        if (backend_ == nullptr)
            return core::Status::error(core::StatusCode::InternalError,
                                       "java.io.File has no Android platform backend");
        return backend_->resolvePath(guestAbsolute(file), access, host);
    };

    if (reference.name == "<init>" && !request.argumentWords.empty()) {
        auto* file = mutableObject(request.argumentWords[0]);
        if (file == nullptr) return invalid("java.io.File constructor receiver is invalid");
        if (reference.prototypeDescriptor == "(Ljava/lang/String;)V" &&
            request.argumentWords.size() == 2) {
            std::string path;
            auto status = stringValue(request.argumentWords[1], path);
            if (!status) return status;
            file->stringValue = normalizedGuestPath(path);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;)V" &&
            request.argumentWords.size() == 3) {
            std::string parent, child;
            auto status = stringValue(request.argumentWords[1], parent); if (!status) return status;
            status = stringValue(request.argumentWords[2], child); if (!status) return status;
            file->stringValue = joinGuestPath(parent, child);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        if (reference.prototypeDescriptor == "(Ljava/io/File;Ljava/lang/String;)V" &&
            request.argumentWords.size() == 3) {
            const auto* parent = object(request.argumentWords[1]);
            if (parent == nullptr || parent->classDescriptor != kFile)
                return invalid("java.io.File(File,String) parent is invalid");
            std::string child;
            auto status = stringValue(request.argumentWords[2], child); if (!status) return status;
            file->stringValue = joinGuestPath(parent->stringValue, child);
            result.kind = DexValueKind::Void;
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if (request.argumentWords.empty()) return invalid("java.io.File receiver is missing");
    const auto* file = object(request.argumentWords[0]);
    if (file == nullptr || file->classDescriptor != kFile)
        return invalid("java.io.File receiver is invalid");

    if ((reference.name == "getPath" || reference.name == "toString" ||
         reference.name == "getAbsolutePath") &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
        const std::string value = reference.name == "getAbsolutePath" ? guestAbsolute(*file) : file->stringValue;
        AndroidObjectHandle text = 0;
        auto status = internString(value, text); if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.name == "getName" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        AndroidObjectHandle text = 0;
        auto status = internString(fs::path(file->stringValue).filename().generic_string(), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.name == "getParent" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        const std::string parent = fs::path(file->stringValue).parent_path().generic_string();
        if (parent.empty()) { result = {DexValueKind::ObjectReference, 0}; return core::Status::ok(); }
        AndroidObjectHandle text = 0; auto status = internString(parent, text); if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.name == "getParentFile" && reference.prototypeDescriptor == "()Ljava/io/File;") {
        const std::string parent = fs::path(file->stringValue).parent_path().generic_string();
        if (parent.empty()) { result = {DexValueKind::ObjectReference, 0}; return core::Status::ok(); }
        AndroidObjectHandle parentFile = 0; auto status = allocateFile(parent, parentFile); if (!status) return status;
        result = {DexValueKind::ObjectReference, parentFile};
        return core::Status::ok();
    }
    if ((reference.name == "exists" || reference.name == "isFile" ||
         reference.name == "isDirectory" || reference.name == "canRead" ||
         reference.name == "canWrite") && reference.prototypeDescriptor == "()Z") {
        std::string host;
        const auto access = reference.name == "canWrite" ? process::SandboxAccess::Write
                                                          : process::SandboxAccess::Metadata;
        auto status = resolve(*file, access, host);
        if (!status) {
            result = {DexValueKind::Int32, 0};
            return core::Status::ok();
        }
        std::error_code ec;
        bool value = false;
        if (reference.name == "exists" || reference.name == "canRead" || reference.name == "canWrite")
            value = fs::exists(host, ec) && !ec;
        else if (reference.name == "isFile") value = fs::is_regular_file(host, ec) && !ec;
        else value = fs::is_directory(host, ec) && !ec;
        result = {DexValueKind::Int32, value ? 1u : 0u};
        return core::Status::ok();
    }
    if ((reference.name == "mkdir" || reference.name == "mkdirs") &&
        reference.prototypeDescriptor == "()Z") {
        std::string host;
        auto status = resolve(*file, process::SandboxAccess::Create, host);
        if (!status) { result = {DexValueKind::Int32, 0}; return core::Status::ok(); }
        std::error_code ec;
        const bool created = reference.name == "mkdir" ? fs::create_directory(host, ec)
                                                       : fs::create_directories(host, ec);
        result = {DexValueKind::Int32, (!ec && (created || fs::is_directory(host))) ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "length" && reference.prototypeDescriptor == "()J") {
        std::string host; auto status = resolve(*file, process::SandboxAccess::Metadata, host);
        uint64_t length = 0;
        if (status) { std::error_code ec; if (fs::is_regular_file(host, ec) && !ec) length = fs::file_size(host, ec); }
        result = {DexValueKind::Wide64, length};
        return core::Status::ok();
    }
    if (reference.name == "listFiles" && reference.prototypeDescriptor == "()[Ljava/io/File;") {
        AndroidObjectHandle array = 0;
        auto status = allocateObject("[Ljava/io/File;", array); if (!status) return status;
        auto* values = mutableObject(array);
        if (values == nullptr) return invalid("java.io.File[] allocation lost state");
        values->kind = AndroidObjectKind::ObjectArray;
        values->arrayDescriptor = "[Ljava/io/File;";
        std::string host;
        status = resolve(*file, process::SandboxAccess::Metadata, host);
        if (status) {
            std::error_code ec;
            if (fs::is_directory(host, ec) && !ec) {
                for (fs::directory_iterator it(host, ec), end; !ec && it != end; it.increment(ec)) {
                    AndroidObjectHandle child = 0;
                    status = allocateFile(joinGuestPath(file->stringValue, it->path().filename().generic_string()), child);
                    if (!status) return status;
                    values = mutableObject(array);
                    if (values == nullptr) return invalid("java.io.File[] became invalid");
                    values->arrayElements.push_back({DexValueKind::ObjectReference, child});
                }
            }
        }
        result = {DexValueKind::ObjectReference, array};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
