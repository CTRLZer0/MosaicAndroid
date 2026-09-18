#pragma once

#include <mosaic/core/Status.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mosaic::android::java_regex {

struct MatchResult {
  bool matched = false;
  std::vector<std::string> groups;
  std::vector<int32_t> starts;
  std::vector<int32_t> ends;
};

core::Status validate(std::string_view pattern, int32_t flags,
                      size_t &groupCount);
core::Status matches(std::string_view input, std::string_view pattern,
                     int32_t flags, MatchResult &out);
core::Status lookingAt(std::string_view input, std::string_view pattern,
                       int32_t flags, MatchResult &out);
core::Status find(std::string_view input, std::string_view pattern,
                  int32_t flags, int32_t fromUtf16, MatchResult &out);
core::Status replaceAll(std::string_view input, std::string_view pattern,
                        std::string_view replacement, std::string &out);
core::Status replaceAll(std::string_view input, std::string_view pattern,
                        int32_t flags, std::string_view replacement,
                        std::string &out);
core::Status replaceFirst(std::string_view input, std::string_view pattern,
                          int32_t flags, std::string_view replacement,
                          std::string &out);
core::Status split(std::string_view input, std::string_view pattern,
                   int32_t flags, int32_t limit, std::vector<std::string> &out);
std::string quote(std::string_view literal);
std::string quoteReplacement(std::string_view literal);
int32_t utf16Length(std::string_view input) noexcept;

} // namespace mosaic::android::java_regex
