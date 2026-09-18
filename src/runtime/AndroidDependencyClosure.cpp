#include "AndroidDependencyClosure.h"

#include <mosaicandroid/package/ApkPackage.h>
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
    const std::vector<std::filesystem::path>& splitApks,
    AndroidLaunchDescriptor& launch,
    std::unordered_map<std::string, std::string>& dexClassProviders) {
    dexClassProviders.clear();
#if !defined(MOSAIC_ANDROID_HAS_DEPENDENCY_ENGINE)
    (void)apkPath;
    (void)splitApks;
    (void)launch;
    return core::Status::ok();
#else
    namespace md = mosaic::dependency;
    auto engine = md::makeDefaultEngine();

    // The closure spans every archive of the install: a split contributes native libraries and
    // sometimes DEX, and the runtime has to agree with the whole set, base archive first.
    std::vector<std::filesystem::path> archives{apkPath};
    archives.insert(archives.end(), splitApks.begin(), splitApks.end());

    std::vector<std::string> dexEntries;
    std::vector<std::string> arm64Libraries;
    for (size_t archiveIndex = 0; archiveIndex < archives.size(); ++archiveIndex) {
        md::InspectionReport report;
        auto status = engine.inspect({archives[archiveIndex], true, 100'000}, report);
        const bool engineSawPackage = status && report.backend == "android-apk" &&
            !report.images.empty() &&
            report.images.front().target.platform == md::Platform::Android;
        if (!engineSawPackage) {
            // A configuration split carries native libraries or resources but no manifest and
            // no DEX, so it is not an installable APK. Its libraries still belong to the same
            // closure, and the package inspector already enumerates them.
            ApkPackageInfo splitPackage;
            auto splitStatus = inspectApk(archives[archiveIndex], splitPackage);
            if (!splitStatus) {
                return core::Status::error(splitStatus.code,
                    "Android split closure inspection failed for " +
                        archives[archiveIndex].filename().string() + ": " + splitStatus.message);
            }
            for (const auto& library : splitPackage.nativeLibraries) {
                if (library.abi != ApkAbi::Arm64V8a) continue;
                if (std::find(arm64Libraries.begin(), arm64Libraries.end(), library.path) ==
                    arm64Libraries.end())
                    arm64Libraries.push_back(library.path);
            }
            continue;
        }
        if (!report.failures.empty()) {
            return core::Status::error(core::StatusCode::InvalidFormat,
                "Android dependency closure contains invalid image '" +
                report.failures.front().path.string() + "': " +
                report.failures.front().message);
        }
        for (std::size_t index = 1; index < report.images.size(); ++index) {
            const auto& image = report.images[index];
            if (image.target.platform != md::Platform::Android) continue;
            if (image.target.format == md::BinaryFormat::DEX) {
                if (std::find(dexEntries.begin(), dexEntries.end(), image.identity) !=
                    dexEntries.end())
                    continue;
                dexEntries.push_back(image.identity);
                for (const auto& exported : image.exports) {
                    const auto [it, inserted] =
                        dexClassProviders.emplace(exported.name, image.identity);
                    if (!inserted && it->second != image.identity) {
                        return core::Status::error(core::StatusCode::IntegrityFailure,
                            "Dependency Engine found duplicate DEX class provider for '" +
                            exported.name + "'");
                    }
                }
            } else if (image.target.format == md::BinaryFormat::ELF &&
                       image.target.architecture == md::Architecture::Arm64) {
                if (std::find(arm64Libraries.begin(), arm64Libraries.end(), image.identity) ==
                    arm64Libraries.end())
                    arm64Libraries.push_back(image.identity);
            }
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
