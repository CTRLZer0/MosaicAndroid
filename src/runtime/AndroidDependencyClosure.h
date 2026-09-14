#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>

#include <mosaic/core/Status.h>

namespace mosaic::android {
struct AndroidLaunchDescriptor;
core::Status reconcileDependencyClosure(
    const std::filesystem::path& apkPath,
    AndroidLaunchDescriptor& launch,
    std::unordered_map<std::string, std::string>& dexClassProviders);
}
