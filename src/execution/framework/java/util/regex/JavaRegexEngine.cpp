#include "JavaRegexEngine.h"

#include <algorithm>
#include <limits>
#include <regex>

namespace mosaic::android::java_regex {
namespace {
constexpr int32_t kCaseInsensitive = 0x02;
constexpr int32_t kComments = 0x04;
constexpr int32_t kMultiline = 0x08;
constexpr int32_t kLiteral = 0x10;
constexpr int32_t kDotall = 0x20;
constexpr int32_t kSupportedFlags = kCaseInsensitive | kComments | kMultiline |
                                    kLiteral | kDotall | 0x40 | 0x100;

bool isMeta(char ch) {
  return std::string_view("\\.^$|?*+()[]{}").find(ch) != std::string_view::npos;
}

std::string escapeLiteral(std::string_view text) {
  std::string out;
  out.reserve(text.size() * 2);
  for (char ch : text) {
    if (isMeta(ch))
      out.push_back('\\');
    out.push_back(ch);
  }
  return out;
}

core::Status
normalizePattern(std::string_view source, int32_t flags,
                 std::string &normalized,
                 std::regex_constants::syntax_option_type &options,
                 std::vector<std::string> *groupNames = nullptr) {
  if ((flags & ~kSupportedFlags) != 0)
    return core::Status::error(
        core::StatusCode::Unsupported,
        "Java regex uses Pattern flags unsupported by Mosaic");
  bool caseInsensitive = (flags & kCaseInsensitive) != 0;
  bool multiline = (flags & kMultiline) != 0;
  bool dotall = (flags & kDotall) != 0;
  bool comments = (flags & kComments) != 0;
  if ((flags & kLiteral) != 0) {
    normalized = escapeLiteral(source);
  } else {
    normalized.assign(source);
    for (const auto [token, bit] :
         {std::pair{"(?i)", 1}, {"(?m)", 2}, {"(?s)", 3}, {"(?x)", 4}}) {
      for (size_t pos = normalized.find(token); pos != std::string::npos;
           pos = normalized.find(token)) {
        normalized.erase(pos, 4);
        if (bit == 1)
          caseInsensitive = true;
        else if (bit == 2)
          multiline = true;
        else if (bit == 3)
          dotall = true;
        else
          comments = true;
      }
    }
    // Java named groups are rewritten to plain capturing groups; the names stay in the
    // pattern's name->index map so Matcher.group(String) keeps working.
    for (size_t pos = normalized.find("(?<"); pos != std::string::npos;
         pos = normalized.find("(?<", pos)) {
      if (pos + 3 < normalized.size() &&
          (normalized[pos + 3] == '=' || normalized[pos + 3] == '!')) {
        normalized.insert(pos + 3, 1, '?');  // mark lookbehind for the diagnostic below
        break;
      }
      const size_t close = normalized.find('>', pos + 3);
      if (close == std::string::npos) {
        return core::Status::error(
            core::StatusCode::Unsupported,
            "Java regex named group is malformed: " + normalized.substr(pos, 24));
      }
      if (groupNames != nullptr)
        groupNames->push_back(normalized.substr(pos + 3, close - pos - 3));
      normalized.erase(pos, close - pos + 1);
      normalized.insert(pos, "(");
    }
    // Construct scan: escapes and character classes decide whether a token is really the
    // unsupported form, so an escaped plus followed by a quantifier (\++ = one or more literal
    // '+') is not mistaken for a possessive quantifier.
    bool inClass = false;
    for (size_t i = 0; i < normalized.size(); ++i) {
      const char ch = normalized[i];
      if (ch == '\\') {
        ++i;
        continue;
      }
      if (ch == '[') {
        inClass = true;
        continue;
      }
      if (ch == ']') {
        inClass = false;
        continue;
      }
      if (inClass) continue;
      if ((ch == '?' || ch == '*') && i + 1 < normalized.size() &&
          normalized[i + 1] == '<') {
        const char kind = i + 2 < normalized.size() ? normalized[i + 2] : '\0';
        if (kind == '=' || kind == '!') {
          return core::Status::error(
              core::StatusCode::Unsupported,
              "Java regex uses a lookbehind not supported by the Mosaic regex backend: ..." +
                  normalized.substr(i > 16 ? i - 16 : 0, 48) + "...");
        }
      }
      if (ch == '(' && i + 2 < normalized.size() && normalized[i + 1] == '?' &&
          normalized[i + 2] == '>') {
        return core::Status::error(
            core::StatusCode::Unsupported,
            "Java regex uses an atomic group not supported by the Mosaic regex backend: ..." +
                normalized.substr(i, 48) + "...");
      }
      if (ch == '\\' && i + 1 < normalized.size() &&
          (normalized[i + 1] == 'p' || normalized[i + 1] == 'P')) {
        if (i + 2 < normalized.size() && normalized[i + 2] == '{') {
          return core::Status::error(
              core::StatusCode::Unsupported,
              "Java regex uses a Unicode property class not supported by the Mosaic regex "
              "backend: ..." + normalized.substr(i, 48) + "...");
        }
      }
      if (ch == '+' || ch == '*' || ch == '?') {
        if (i + 1 < normalized.size() && normalized[i + 1] == '+') {
          return core::Status::error(
              core::StatusCode::Unsupported,
              "Java regex uses a possessive quantifier not supported by the Mosaic regex "
              "backend: ..." + normalized.substr(i > 16 ? i - 16 : 0, 48) + "...");
        }
      }
    }
    std::string quoted;
    quoted.reserve(normalized.size());
    for (size_t i = 0; i < normalized.size();) {
      if (i + 1 < normalized.size() && normalized[i] == '\\' &&
          normalized[i + 1] == 'Q') {
        i += 2;
        const size_t end = normalized.find("\\E", i);
        const size_t stop = end == std::string::npos ? normalized.size() : end;
        quoted +=
            escapeLiteral(std::string_view(normalized).substr(i, stop - i));
        i = end == std::string::npos ? stop : stop + 2;
        continue;
      }
      quoted.push_back(normalized[i++]);
    }
    normalized = std::move(quoted);
    if (comments) {
      std::string compact;
      bool escaped = false, inClass = false;
      for (size_t i = 0; i < normalized.size(); ++i) {
        const char ch = normalized[i];
        if (escaped) {
          compact.push_back(ch);
          escaped = false;
          continue;
        }
        if (ch == '\\') {
          compact.push_back(ch);
          escaped = true;
          continue;
        }
        if (ch == '[')
          inClass = true;
        else if (ch == ']')
          inClass = false;
        if (!inClass && ch == '#') {
          while (i + 1 < normalized.size() && normalized[i + 1] != '\n' &&
                 normalized[i + 1] != '\r')
            ++i;
          continue;
        }
        if (!inClass &&
            (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f'))
          continue;
        compact.push_back(ch);
      }
      normalized = std::move(compact);
    }
    if (dotall) {
      std::string expanded;
      bool escaped = false, inClass = false;
      for (char ch : normalized) {
        if (escaped) {
          expanded.push_back(ch);
          escaped = false;
          continue;
        }
        if (ch == '\\') {
          expanded.push_back(ch);
          escaped = true;
          continue;
        }
        if (ch == '[')
          inClass = true;
        else if (ch == ']')
          inClass = false;
        if (ch == '.' && !inClass)
          expanded += "[\\s\\S]";
        else
          expanded.push_back(ch);
      }
      normalized = std::move(expanded);
    }
  }
  options = std::regex_constants::ECMAScript;
  if (caseInsensitive)
    options |= std::regex_constants::icase;
  if (multiline)
    options |= std::regex_constants::multiline;
  return core::Status::ok();
}

core::Status compile(std::string_view pattern, int32_t flags,
                     std::regex &expression) {
  std::string normalized;
  std::regex_constants::syntax_option_type options{};
  auto status = normalizePattern(pattern, flags, normalized, options);
  if (!status)
    return status;
  try {
    expression.assign(normalized, options);
    return core::Status::ok();
  } catch (const std::regex_error &) {
    return core::Status::error(core::StatusCode::InvalidArgument,
                               "Java regex pattern is invalid or unsupported");
  }
}

size_t byteOffsetForUtf16(std::string_view input, int32_t target) noexcept {
  if (target <= 0)
    return 0;
  int32_t units = 0;
  size_t i = 0;
  while (i < input.size() && units < target) {
    const unsigned char lead = static_cast<unsigned char>(input[i]);
    size_t width = 1;
    uint32_t cp = lead;
    if ((lead & 0xe0u) == 0xc0u) {
      width = 2;
      cp = lead & 0x1fu;
    } else if ((lead & 0xf0u) == 0xe0u) {
      width = 3;
      cp = lead & 0x0fu;
    } else if ((lead & 0xf8u) == 0xf0u) {
      width = 4;
      cp = lead & 0x07u;
    }
    if (i + width > input.size())
      width = 1;
    for (size_t j = 1; j < width; ++j)
      cp = (cp << 6u) | (static_cast<unsigned char>(input[i + j]) & 0x3fu);
    const int32_t add = cp > 0xffffu ? 2 : 1;
    if (units + add > target)
      break;
    units += add;
    i += width;
  }
  return i;
}

int32_t utf16Prefix(std::string_view input, size_t bytes) noexcept {
  return utf16Length(input.substr(0, std::min(bytes, input.size())));
}

template <class Match>
void materialize(std::string_view input, size_t baseByte, const Match &match,
                 MatchResult &out) {
  out = {};
  out.matched = true;
  out.groups.resize(match.size());
  out.starts.assign(match.size(), -1);
  out.ends.assign(match.size(), -1);
  for (size_t i = 0; i < match.size(); ++i) {
    if (!match[i].matched)
      continue;
    const size_t startByte = baseByte + static_cast<size_t>(match.position(i));
    const size_t endByte = startByte + static_cast<size_t>(match.length(i));
    out.groups[i] = match.str(i);
    out.starts[i] = utf16Prefix(input, startByte);
    out.ends[i] = utf16Prefix(input, endByte);
  }
}

core::Status perform(std::string_view input, std::string_view pattern,
                     int32_t flags, int32_t fromUtf16, int mode,
                     MatchResult &out) {
  out = {};
  if (fromUtf16 < 0 || fromUtf16 > utf16Length(input))
    return core::Status::error(core::StatusCode::InvalidArgument,
                               "Matcher start index is outside the input");
  std::regex expression;
  auto status = compile(pattern, flags, expression);
  if (!status)
    return status;
  const std::string stable(input);
  std::smatch match;
  bool ok = false;
  size_t base = 0;
  if (mode == 0) {
    ok = std::regex_match(stable, match, expression);
  } else {
    base = byteOffsetForUtf16(stable, fromUtf16);
    const auto first = stable.cbegin() + static_cast<std::ptrdiff_t>(base);
    auto matchFlags = std::regex_constants::match_default;
    if (mode == 1)
      matchFlags |= std::regex_constants::match_continuous;
    ok = std::regex_search(first, stable.cend(), match, expression, matchFlags);
  }
  if (ok)
    materialize(stable, base, match, out);
  return core::Status::ok();
}

core::Status normalizeReplacement(std::string_view replacement,
                                  std::string &out) {
  out.clear();
  for (size_t i = 0; i < replacement.size(); ++i) {
    const char ch = replacement[i];
    if (ch == '\\') {
      if (++i >= replacement.size())
        return core::Status::error(core::StatusCode::InvalidArgument,
                                   "Java regex replacement ends in an escape");
      if (replacement[i] == '$')
        out += "$$";
      else
        out.push_back(replacement[i]);
      continue;
    }
    if (ch == '$') {
      if (i + 1 >= replacement.size() || replacement[i + 1] < '0' ||
          replacement[i + 1] > '9')
        return core::Status::error(
            core::StatusCode::Unsupported,
            "Named or malformed Java replacement groups are unsupported");
      out.push_back('$');
      while (i + 1 < replacement.size() && replacement[i + 1] >= '0' &&
             replacement[i + 1] <= '9')
        out.push_back(replacement[++i]);
      continue;
    }
    out.push_back(ch);
  }
  return core::Status::ok();
}

core::Status replaceImpl(std::string_view input, std::string_view pattern,
                         int32_t flags, std::string_view replacement,
                         bool firstOnly, std::string &out) {
  std::regex expression;
  auto status = compile(pattern, flags, expression);
  if (!status)
    return status;
  std::string format;
  status = normalizeReplacement(replacement, format);
  if (!status)
    return status;
  try {
    auto formatFlags = std::regex_constants::format_default;
    if (firstOnly)
      formatFlags |= std::regex_constants::format_first_only;
    out =
        std::regex_replace(std::string(input), expression, format, formatFlags);
    return core::Status::ok();
  } catch (const std::regex_error &) {
    return core::Status::error(core::StatusCode::InvalidArgument,
                               "Java regex replacement is invalid");
  }
}
} // namespace

int32_t utf16Length(std::string_view input) noexcept {
  int32_t units = 0;
  for (size_t i = 0; i < input.size();) {
    const unsigned char lead = static_cast<unsigned char>(input[i]);
    size_t width = 1;
    if ((lead & 0xe0u) == 0xc0u)
      width = 2;
    else if ((lead & 0xf0u) == 0xe0u)
      width = 3;
    else if ((lead & 0xf8u) == 0xf0u)
      width = 4;
    if (i + width > input.size())
      width = 1;
    units += width == 4 ? 2 : 1;
    i += width;
  }
  return units;
}

core::Status validate(std::string_view pattern, int32_t flags,
                      size_t &groupCount) {
  std::regex expression;
  auto status = compile(pattern, flags, expression);
  if (!status)
    return status;
  groupCount = expression.mark_count();
  return core::Status::ok();
}

core::Status matches(std::string_view input, std::string_view pattern,
                     int32_t flags, MatchResult &out) {
  return perform(input, pattern, flags, 0, 0, out);
}

core::Status lookingAt(std::string_view input, std::string_view pattern,
                       int32_t flags, MatchResult &out) {
  return perform(input, pattern, flags, 0, 1, out);
}

core::Status find(std::string_view input, std::string_view pattern,
                  int32_t flags, int32_t fromUtf16, MatchResult &out) {
  return perform(input, pattern, flags, fromUtf16, 2, out);
}

core::Status replaceAll(std::string_view input, std::string_view pattern,
                        std::string_view replacement, std::string &out) {
  return replaceImpl(input, pattern, 0, replacement, false, out);
}

core::Status replaceAll(std::string_view input, std::string_view pattern,
                        int32_t flags, std::string_view replacement,
                        std::string &out) {
  return replaceImpl(input, pattern, flags, replacement, false, out);
}

core::Status replaceFirst(std::string_view input, std::string_view pattern,
                          int32_t flags, std::string_view replacement,
                          std::string &out) {
  return replaceImpl(input, pattern, flags, replacement, true, out);
}

core::Status split(std::string_view input, std::string_view pattern,
                   int32_t flags, int32_t limit,
                   std::vector<std::string> &out) {
  out.clear();
  std::regex expression;
  auto status = compile(pattern, flags, expression);
  if (!status)
    return status;
  const std::string stable(input);
  size_t cursor = 0;
  auto search = stable.cbegin();
  while (search <= stable.cend() &&
         (limit <= 0 || static_cast<int32_t>(out.size()) < limit - 1)) {
    std::smatch match;
    if (!std::regex_search(search, stable.cend(), match, expression))
      break;
    const size_t base =
        static_cast<size_t>(std::distance(stable.cbegin(), search));
    const size_t start = base + static_cast<size_t>(match.position());
    const size_t end = start + static_cast<size_t>(match.length());
    if (!(start == 0 && end == 0 && cursor == 0))
      out.push_back(stable.substr(cursor, start - cursor));
    cursor = end;
    if (start == end) {
      if (end >= stable.size()) {
        search = stable.cend();
        break;
      }
      size_t advance = 1;
      const unsigned char lead = static_cast<unsigned char>(stable[end]);
      if ((lead & 0xe0u) == 0xc0u)
        advance = 2;
      else if ((lead & 0xf0u) == 0xe0u)
        advance = 3;
      else if ((lead & 0xf8u) == 0xf0u)
        advance = 4;
      search = stable.cbegin() + static_cast<std::ptrdiff_t>(
                                     std::min(end + advance, stable.size()));
    } else {
      search = stable.cbegin() + static_cast<std::ptrdiff_t>(end);
    }
  }
  out.push_back(stable.substr(cursor));
  if (limit == 0)
    while (!out.empty() && out.back().empty())
      out.pop_back();
  return core::Status::ok();
}

std::string quote(std::string_view literal) {
  std::string out = "\\Q";
  size_t cursor = 0;
  while (cursor < literal.size()) {
    const size_t end = literal.find("\\E", cursor);
    if (end == std::string_view::npos) {
      out.append(literal.substr(cursor));
      break;
    }
    out.append(literal.substr(cursor, end - cursor));
    out += "\\E\\\\E\\Q";
    cursor = end + 2;
  }
  out += "\\E";
  return out;
}

std::string quoteReplacement(std::string_view literal) {
  std::string out;
  out.reserve(literal.size() * 2);
  for (char ch : literal) {
    if (ch == '\\' || ch == '$')
      out.push_back('\\');
    out.push_back(ch);
  }
  return out;
}

} // namespace mosaic::android::java_regex
