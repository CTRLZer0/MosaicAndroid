#pragma once

#include <mosaic/core/Status.h>

#include <string>
#include <string_view>

namespace mosaic::android::java_regex {

core::Status replaceAll(std::string_view input,
                        std::string_view pattern,
                        std::string_view replacement,
                        std::string& out);

}  // namespace mosaic::android::java_regex
