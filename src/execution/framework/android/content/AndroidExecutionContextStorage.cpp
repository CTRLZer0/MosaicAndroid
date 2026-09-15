#include <mosaicandroid/runtime/AndroidPlatformBackend.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace mosaic::android {
using namespace execution_detail;
namespace fs = std::filesystem;
namespace {
constexpr std::string_view kContext = "Landroid/content/Context;";
constexpr std::string_view kFile = "Ljava/io/File;";

bool safeDirectoryType(std::string_view value) {
    return value.find('/') == std::string_view::npos &&
           value.find('\\') == std::string_view::npos &&
           value != "." && value != ".." &&
           value.find('\0') == std::string_view::npos;
}
}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidContextStorageSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kContext || request.argumentWords.empty())
        return core::Status::ok();
    if (request.argumentWords[0] == 0 || object(request.argumentWords[0]) == nullptr)
        return invalid("Context storage receiver is invalid");
    if (backend_ == nullptr || config_.packageName.empty())
        return core::Status::error(core::StatusCode::InternalError,
                                   "Context storage has no backend/package identity");

    auto ensureDirectory = [&](const std::string& guestPath) -> core::Status {
        std::string hostPath;
        auto status = backend_->resolvePath(guestPath, process::SandboxAccess::Create, hostPath);
        if (!status) return status;
        std::error_code ec;
        fs::create_directories(hostPath, ec);
        if (ec && !fs::is_directory(hostPath))
            return core::Status::error(core::StatusCode::InternalError,
                                       "Context storage could not create directory: " + guestPath);
        return core::Status::ok();
    };
    auto makeFile = [&](std::string guestPath, AndroidObjectHandle& out) -> core::Status {
        auto status = ensureDirectory(guestPath);
        if (!status) return status;
        status = allocateObject(kFile, out);
        if (!status) return status;
        auto* file = mutableObject(out);
        if (file == nullptr) return invalid("Context storage File allocation lost state");
        file->stringValue = fs::path(guestPath).lexically_normal().generic_string();
        return core::Status::ok();
    };
    auto optionalType = [&](AndroidObjectHandle handle, std::string& out) -> core::Status {
        out.clear();
        if (handle == 0) return core::Status::ok();
        const auto* value = object(handle);
        if (value == nullptr || value->kind != AndroidObjectKind::String)
            return invalid("Context external directory type is not String");
        if (!safeDirectoryType(value->stringValue))
            return invalid("Context external directory type is unsafe");
        out = value->stringValue;
        return core::Status::ok();
    };
    auto returnFile = [&](std::string guestPath) -> core::Status {
        AndroidObjectHandle file = 0;
        auto status = makeFile(std::move(guestPath), file);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, file};
        handled = true;
        return core::Status::ok();
    };
    auto returnArray = [&](std::string guestPath) -> core::Status {
        AndroidObjectHandle file = 0;
        auto status = makeFile(std::move(guestPath), file);
        if (!status) return status;
        AndroidObjectHandle array = 0;
        status = allocateObject("[Ljava/io/File;", array);
        if (!status) return status;
        auto* state = mutableObject(array);
        if (state == nullptr) return invalid("Context storage File[] allocation lost state");
        state->kind = AndroidObjectKind::ObjectArray;
        state->arrayDescriptor = "[Ljava/io/File;";
        state->arrayElements.push_back({DexValueKind::ObjectReference, file});
        result = {DexValueKind::ObjectReference, array};
        handled = true;
        return core::Status::ok();
    };

    const std::string internal = "/data/user/0/" + config_.packageName;
    const std::string external = "/storage/emulated/0/Android/data/" + config_.packageName;
    if (reference.name == "getFilesDir" && reference.prototypeDescriptor == "()Ljava/io/File;")
        return returnFile(internal + "/files");
    if (reference.name == "getCacheDir" && reference.prototypeDescriptor == "()Ljava/io/File;")
        return returnFile(internal + "/cache");
    if (reference.name == "getCodeCacheDir" && reference.prototypeDescriptor == "()Ljava/io/File;")
        return returnFile(internal + "/code_cache");
    if (reference.name == "getNoBackupFilesDir" && reference.prototypeDescriptor == "()Ljava/io/File;")
        return returnFile(internal + "/no_backup");

    const bool externalFiles = reference.name == "getExternalFilesDir" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/io/File;" &&
        request.argumentWords.size() == 2;
    const bool externalFilesMany = reference.name == "getExternalFilesDirs" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)[Ljava/io/File;" &&
        request.argumentWords.size() == 2;
    if (externalFiles || externalFilesMany) {
        std::string type;
        auto status = optionalType(request.argumentWords[1], type);
        if (!status) return status;
        std::string path = external + "/files";
        if (!type.empty()) path += "/" + type;
        return externalFilesMany ? returnArray(std::move(path)) : returnFile(std::move(path));
    }
    if (reference.name == "getExternalCacheDir" && reference.prototypeDescriptor == "()Ljava/io/File;")
        return returnFile(external + "/cache");
    if (reference.name == "getExternalCacheDirs" && reference.prototypeDescriptor == "()[Ljava/io/File;")
        return returnArray(external + "/cache");

    return core::Status::ok();
}

}  // namespace mosaic::android
