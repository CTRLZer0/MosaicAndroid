/*
 * Mosaic — experimental Android launch descriptor.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * License: GNU Affero General Public License v3.0
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Module: Builds a normalized launch contract from APK container and compiled
 *         manifest metadata, selecting directly executable ARM64 native code.
 * Changelog:
 * - 2026-08-31: initial Android launch descriptor builder.
 */
#include <mosaicandroid/runtime/AndroidLaunch.h>
#include <mosaicandroid/package/AndroidManifest.h>
#include <mosaicandroid/resources/AndroidResourceTable.h>

#include <algorithm>

namespace mosaic::android {

core::Status buildAndroidLaunchDescriptor(const std::filesystem::path& apkPath,
                                          AndroidLaunchDescriptor& out) {
    return buildAndroidLaunchDescriptor(apkPath,
                                        std::vector<std::filesystem::path>{}, out);
}

core::Status buildAndroidLaunchDescriptor(const std::filesystem::path& apkPath,
                                          const std::vector<std::filesystem::path>& splitApks,
                                          AndroidLaunchDescriptor& out) {
    out = {};

    ApkPackageInfo package;
    auto status = inspectApk(apkPath, package);
    if (!status) return status;

    // Split installs contribute DEX, native libraries and assets of their own; the launch
    // identity still comes from the base archive, exactly like Android's PackageManager
    // presents a split application to the runtime.
    std::vector<ApkPackageInfo> splitPackages;
    splitPackages.reserve(splitApks.size());
    for (const auto& split : splitApks) {
        ApkPackageInfo splitPackage;
        status = inspectApk(split, splitPackage);
        if (!status) {
            return core::Status::error(status.code,
                "Android split APK preflight failed for " + split.filename().string() +
                    ": " + status.message);
        }
        splitPackages.push_back(std::move(splitPackage));
    }

    AndroidManifestInfo manifest;
    status = inspectAndroidManifest(apkPath, manifest);
    if (!status) return status;

    if (package.dexFiles.empty()) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "APK contains no DEX payload for the experimental runtime");
    }
    if (manifest.launchActivity.empty()) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "APK has no MAIN/LAUNCHER activity");
    }

    bool hasNativeCode = !package.nativeLibraries.empty();
    bool hasArm64 = std::find(package.nativeAbis.begin(), package.nativeAbis.end(),
                              ApkAbi::Arm64V8a) != package.nativeAbis.end();
    for (const auto& splitPackage : splitPackages) {
        if (!splitPackage.nativeLibraries.empty()) hasNativeCode = true;
        if (std::find(splitPackage.nativeAbis.begin(), splitPackage.nativeAbis.end(),
                      ApkAbi::Arm64V8a) != splitPackage.nativeAbis.end())
            hasArm64 = true;
    }
    if (hasNativeCode && !hasArm64) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "APK native code has no arm64-v8a slice");
    }

    out.apkPath = apkPath;
    out.packageName = manifest.packageName;
    out.componentName = resolveAndroidComponentName(manifest.packageName, manifest.launchActivity);
    out.targetActivity = resolveAndroidComponentName(
        manifest.packageName,
        manifest.launchTargetActivity.empty() ? manifest.launchActivity : manifest.launchTargetActivity);
    out.applicationClass = manifest.applicationClass.empty()
        ? std::string("android.app.Application")
        : resolveAndroidComponentName(manifest.packageName, manifest.applicationClass);
    out.versionName = manifest.versionName;
    out.versionCode = manifest.versionCode;
    out.activityLabel = !manifest.launchActivityLabel.empty()
        ? manifest.launchActivityLabel : manifest.applicationLabel;
    const uint32_t labelResource = manifest.launchActivityLabelResource != 0
        ? manifest.launchActivityLabelResource : manifest.applicationLabelResource;
    if (out.activityLabel.empty() && labelResource != 0) {
        std::shared_ptr<AndroidResourceTable> resources;
        auto resourceStatus = AndroidResourceTable::loadFromApk(apkPath, resources);
        if (!resourceStatus) return resourceStatus;
        resourceStatus = resources->resolveString(labelResource, out.activityLabel);
        if (!resourceStatus) return resourceStatus;
    }
    out.minSdk = manifest.minSdk;
    out.targetSdk = manifest.targetSdk;
    out.componentIsAlias = manifest.launchIsAlias;
    out.componentExported = manifest.launchActivityExported;
    out.activityConfigChanges = manifest.launchActivityConfigChanges;
    out.themeResource = manifest.launchActivityThemeResource != 0
        ? manifest.launchActivityThemeResource : manifest.applicationThemeResource;
    out.hasNativeCode = hasNativeCode;
    out.nativeAbi = hasNativeCode ? ApkAbi::Arm64V8a : ApkAbi::Unknown;
    out.apkPaths.clear();
    out.apkPaths.push_back(apkPath);
    for (const auto& split : splitApks) out.apkPaths.push_back(split);

    auto appendDex = [&](const std::filesystem::path& owner, const std::vector<std::string>& entries) {
        for (const auto& entry : entries) {
            if (std::find(out.dexEntries.begin(), out.dexEntries.end(), entry) != out.dexEntries.end())
                continue;  // base wins when a split republishes the same member name
            out.dexEntries.push_back(entry);
            out.dexEntrySources[entry] = owner.string();
        }
    };
    auto appendLibraries = [&](const std::filesystem::path& owner,
                               const std::vector<ApkNativeLibrary>& libraries) {
        for (const auto& library : libraries) {
            if (library.abi != ApkAbi::Arm64V8a) continue;
            const std::string name = library.path.substr(library.path.find_last_of('/') + 1);
            const bool duplicate = std::any_of(
                out.nativeLibraryEntries.begin(), out.nativeLibraryEntries.end(),
                [&](const std::string& existing) {
                    return existing.substr(existing.find_last_of('/') + 1) == name;
                });
            if (duplicate) continue;
            out.nativeLibraryEntries.push_back(library.path);
            out.nativeLibraryEntrySources[library.path] = owner.string();
        }
    };

    appendDex(apkPath, package.dexFiles);
    appendLibraries(apkPath, package.nativeLibraries);
    for (size_t index = 0; index < splitPackages.size(); ++index) {
        appendDex(splitApks[index], splitPackages[index].dexFiles);
        appendLibraries(splitApks[index], splitPackages[index].nativeLibraries);
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
