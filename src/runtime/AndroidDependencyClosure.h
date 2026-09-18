#pragma once

#include <filesystem>
#include <string>
#include <vector>
#include <unordered_map>

#include <mosaic/core/Status.h>

namespace mosaic::android {
struct AndroidLaunchDescriptor;
/// Reconciles the Dependency Engine's view of an install with the launch descriptor. Split
/// installs pass every archive so the closure covers the whole application, not just base.apk.
core::Status reconcileDependencyClosure(
    const std::filesystem::path& apkPath,
    const std::vector<std::filesystem::path>& splitApks,
    AndroidLaunchDescriptor& launch,
    std::unordered_map<std::string, std::string>& dexClassProviders);
}
