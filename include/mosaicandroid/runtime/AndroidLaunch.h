/*
 * Mosaic — experimental Android launch descriptor.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * License: GNU Affero General Public License v3.0
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Module: Normalized APK launch metadata consumed by future DEX/ART and native
 *         Android runtime providers without exposing ZIP/AXML details.
 * Changelog:
 * - 2026-09-01: accept pre-inspected APK metadata to avoid duplicate container scans.
 * - 2026-08-31: initial Android launch descriptor.
 */
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include <mosaicandroid/package/ApkPackage.h>
#include <mosaic/core/Status.h>

namespace mosaic::android {

struct AndroidLaunchDescriptor {
    std::filesystem::path apkPath;
    std::string packageName;
    std::string componentName;
    std::string targetActivity;
    std::string applicationClass;
    std::string versionName;
    std::string activityLabel;
    uint64_t versionCode = 0;
    uint32_t minSdk = 0;
    uint32_t targetSdk = 0;
    bool componentIsAlias = false;
    bool componentExported = false;
    uint32_t activityConfigChanges = 0;
    uint32_t themeResource = 0;
    bool hasNativeCode = false;
    ApkAbi nativeAbi = ApkAbi::Unknown;
    std::vector<std::string> dexEntries;
    std::vector<std::string> nativeLibraryEntries;
    /// Split APK installs put DEX and native libraries in sibling files of base.apk. These maps
    /// record the archive that owns each entry so inspection reads from the right member;
    /// an empty map means "everything comes from apkPath".
    std::unordered_map<std::string, std::string> dexEntrySources;
    std::unordered_map<std::string, std::string> nativeLibraryEntrySources;
    /// Every archive of the install, base first.
    std::vector<std::filesystem::path> apkPaths;
};

/// Standard convenience path: inspect the container, then build launch metadata.
core::Status buildAndroidLaunchDescriptor(const std::filesystem::path& apkPath,
                                          AndroidLaunchDescriptor& out);

/// Split-install path: base APK plus the configuration splits that carry DEX, native
/// libraries and assets. Entries from every archive join one descriptor, each remembering its
/// owning file, which is what Android's PackageManager presents to the runtime.
core::Status buildAndroidLaunchDescriptor(const std::filesystem::path& apkPath,
                                          const std::vector<std::filesystem::path>& splitApks,
                                          AndroidLaunchDescriptor& out);

/// Prepared-package path: reuses a previously validated central-directory view
/// rather than rescanning the APK to rediscover DEX/native/asset membership.
core::Status buildAndroidLaunchDescriptor(const std::filesystem::path& apkPath,
                                          const ApkPackageInfo& package,
                                          AndroidLaunchDescriptor& out);

}  // namespace mosaic::android
