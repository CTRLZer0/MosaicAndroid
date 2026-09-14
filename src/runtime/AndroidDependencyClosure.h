#pragma once

#include <filesystem>

#include <mosaic/core/Status.h>

namespace mosaic::android {
struct AndroidLaunchDescriptor;
core::Status reconcileDependencyClosure(const std::filesystem::path& apkPath,
                                        AndroidLaunchDescriptor& launch);
}
