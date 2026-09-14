#include "JavaRegexEngine.h"

#include <regex>

namespace mosaic::android::java_regex {
namespace {

bool containsUnsupportedConstruct(std::string_view pattern) {
    return pattern.find("(?=") != std::string_view::npos ||
           pattern.find("(?!") != std::string_view::npos ||
           pattern.find("(?<=") != std::string_view::npos ||
           pattern.find("(?<!") != std::string_view::npos ||
           pattern.find("(?<") != std::string_view::npos ||
           pattern.find("++") != std::string_view::npos ||
           pattern.find("*+") != std::string_view::npos ||
           pattern.find("?+") != std::string_view::npos;
}

}  // namespace

core::Status replaceAll(std::string_view input,
                        std::string_view pattern,
                        std::string_view replacement,
                        std::string& out) {
    out.clear();
    if (containsUnsupportedConstruct(pattern)) {
        return core::Status::error(core::StatusCode::Unsupported,
                                   "Java regex uses a construct not supported by the Mosaic regex backend");
    }

    std::string normalized(pattern);
    bool caseInsensitive = false;
    for (size_t pos = normalized.find("(?i)"); pos != std::string::npos;
         pos = normalized.find("(?i)")) {
        normalized.erase(pos, 4);
        caseInsensitive = true;
    }

    try {
        auto flags = std::regex_constants::ECMAScript;
        if (caseInsensitive) flags |= std::regex_constants::icase;
        const std::regex expression(normalized, flags);
        out = std::regex_replace(std::string(input), expression,
                                 std::string(replacement));
        return core::Status::ok();
    } catch (const std::regex_error&) {
        return core::Status::error(core::StatusCode::InvalidArgument,
                                   "Java regex pattern is invalid or unsupported");
    }
}

}  // namespace mosaic::android::java_regex
