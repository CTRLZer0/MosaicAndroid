#include "AndroidDependencyClosure.h"

#include <mosaicandroid/runtime/AndroidLaunch.h>

#include <algorithm>
#include <string>
#include <vector>

#if defined(MOSAIC_ANDROID_HAS_DEPENDENCY_ENGINE)
#include <mosaic/dependency/Engine.h>
#endif

namespace mosaic::android {
namespace {

template <typename T>
bool sameSet(std::vector<T> lhs, std::vector<T> rhs) {
    std::sort(lhs.begin(), lhs.end());
    std::sort(rhs.begin(), rhs.end());
    return lhs == rhs;
}

}  // namespace

core::Status reconcileDependencyClosure(
    const std::filesystem::path& apkPath,
    AndroidLaunchDescriptor& launch,
    std::unordered_map<std::string, std::string>& dexClassProviders) {
    dexClassProviders.clear();
#if !defined(MOSAIC_ANDROID_HAS_DEPENDENCY_ENGINE)
    (void)apkPath;
    (void)launch;
    return core::Status::ok();
#else
    namespace md = mosaic::dependency;
    auto engine = md::makeDefaultEngine();
    md::InspectionReport report;
    auto status = engine.inspect({apkPath, true, 100'000}, report);
    if (!status) {
        return core::Status::error(status.code,
            "Android dependency closure inspection failed: " + status.message);
    }
    if (report.backend != "android-apk" || report.images.empty() ||
        report.images.front().target.platform != md::Platform::Android) {
        return core::Status::error(core::StatusCode::InvalidFormat,
            "Dependency Engine did not identify the package as an Android APK");
    }
    if (!report.failures.empty()) {
        return core::Status::error(core::StatusCode::InvalidFormat,
            "Android dependency closure contains invalid image '" +
            report.failures.front().path.string() + "': " +
            report.failures.front().message);
    }

    std::vector<std::string> dexEntries;
    std::vector<std::string> arm64Libraries;
    for (std::size_t index = 1; index < report.images.size(); ++index) {
        const auto& image = report.images[index];
        if (image.target.platform != md::Platform::Android) continue;
        if (image.target.format == md::BinaryFormat::DEX) {
            dexEntries.push_back(image.identity);
            for (const auto& exported : image.exports) {
                const auto [it, inserted] = dexClassProviders.emplace(exported.name, image.identity);
                if (!inserted && it->second != image.identity) {
                    return core::Status::error(core::StatusCode::IntegrityFailure,
                        "Dependency Engine found duplicate DEX class provider for '" +
                        exported.name + "'");
                }
            }
        } else if (image.target.format == md::BinaryFormat::ELF &&
                   image.target.architecture == md::Architecture::Arm64) {
            arm64Libraries.push_back(image.identity);
        }
    }
    if (dexEntries.empty()) {
        return core::Status::error(core::StatusCode::InvalidFormat,
            "Dependency Engine found no DEX image in Android package");
    }
    if (!sameSet(dexEntries, launch.dexEntries)) {
        return core::Status::error(core::StatusCode::InvalidFormat,
            "Dependency Engine DEX closure disagrees with APK package index");
    }
    if (launch.hasNativeCode && !sameSet(arm64Libraries, launch.nativeLibraryEntries)) {
        return core::Status::error(core::StatusCode::InvalidFormat,
            "Dependency Engine native closure disagrees with selected arm64-v8a libraries");
    }

    // Preserve archive ordering from the Dependency Engine. This gives the
    // runtime, diagnostics and future JNI loader one canonical closure order.
    launch.dexEntries = std::move(dexEntries);
    if (launch.hasNativeCode) launch.nativeLibraryEntries = std::move(arm64Libraries);
    return core::Status::ok();
#endif
}

}  // namespace mosaic::android
