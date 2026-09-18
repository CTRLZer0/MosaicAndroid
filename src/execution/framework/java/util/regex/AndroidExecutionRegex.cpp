#include "../../../../core/AndroidExecutionInternal.h"
#include "JavaRegexEngine.h"
#include <mosaicandroid/execution/AndroidExecution.h>

#include <algorithm>
#include <limits>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kPattern = "Ljava/util/regex/Pattern;";
constexpr std::string_view kMatcher = "Ljava/util/regex/Matcher;";
constexpr std::string_view kStringArray = "[Ljava/lang/String;";

std::string matcherKey(std::string_view name) {
  return std::string("java.util.regex.Matcher:") + std::string(name);
}

int32_t intField(const AndroidObjectInfo &object, std::string_view name,
                 int32_t fallback = 0) {
  const auto found = object.instanceFields.find(matcherKey(name));
  return found == object.instanceFields.end()
             ? fallback
             : static_cast<int32_t>(found->second.bits);
}

void setIntField(AndroidObjectInfo &object, std::string_view name,
                 int32_t value) {
  object.instanceFields[matcherKey(name)] = {DexValueKind::Int32,
                                             static_cast<uint32_t>(value)};
}

bool stringBacked(const AndroidObjectInfo *object, std::string &out) {
  if (object == nullptr)
    return false;
  if (object->kind == AndroidObjectKind::String ||
      object->classDescriptor == "Ljava/lang/StringBuilder;" ||
      object->classDescriptor == "Ljava/lang/StringBuffer;") {
    out = object->stringValue;
    return true;
  }
  return false;
}
} // namespace

core::Status AndroidExecutionContext::dispatchJavaRegexSemantics(
    const DexMethodReference &reference, const DexInvokeRequest &request,
    DexResult &result, bool &handled) {
  handled = false;
  if (reference.classDescriptor != kPattern &&
      reference.classDescriptor != kMatcher)
    return core::Status::ok();
  handled = true;

  auto makeString = [&](std::string value, DexResult &out) -> core::Status {
    AndroidObjectHandle handle = 0;
    auto status = internString(std::move(value), handle);
    if (!status)
      return status;
    out = {DexValueKind::ObjectReference, handle};
    return core::Status::ok();
  };
  auto makeStringArray = [&](std::vector<std::string> values,
                             DexResult &out) -> core::Status {
    std::vector<AndroidObjectHandle> strings;
    strings.reserve(values.size());
    for (auto &value : values) {
      AndroidObjectHandle handle = 0;
      auto status = internString(std::move(value), handle);
      if (!status)
        return status;
      strings.push_back(handle);
    }
    AndroidObjectHandle arrayHandle = 0;
    auto status = allocateObject(kStringArray, arrayHandle);
    if (!status)
      return status;
    auto *array = mutableObject(arrayHandle);
    if (array == nullptr)
      return invalid("Pattern.split lost String[] allocation");
    array->kind = AndroidObjectKind::ObjectArray;
    array->arrayDescriptor = kStringArray;
    for (const auto handle : strings)
      array->arrayElements.push_back({DexValueKind::ObjectReference, handle});
    out = {DexValueKind::ObjectReference, arrayHandle};
    return core::Status::ok();
  };

  if (reference.classDescriptor == kPattern) {
    const bool compileOne =
        reference.name == "compile" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/String;)Ljava/util/regex/Pattern;" &&
        request.argumentWords.size() == 1;
    const bool compileFlags =
        reference.name == "compile" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/String;I)Ljava/util/regex/Pattern;" &&
        request.argumentWords.size() == 2;
    if (compileOne || compileFlags) {
      const auto *source = object(request.argumentWords[0]);
      if (source == nullptr || source->kind != AndroidObjectKind::String)
        return invalid("Pattern.compile requires a String pattern");
      const int32_t flags =
          compileFlags ? static_cast<int32_t>(request.argumentWords[1]) : 0;
      size_t groups = 0;
      auto status = java_regex::validate(source->stringValue, flags, groups);
      if (!status)
        return status;
      AndroidObjectHandle patternHandle = 0;
      status = allocateObject(kPattern, patternHandle);
      if (!status)
        return status;
      auto *pattern = mutableObject(patternHandle);
      if (pattern == nullptr)
        return invalid("Pattern.compile lost Pattern allocation");
      pattern->stringValue = source->stringValue;
      pattern->intValue = flags;
      pattern->longValue = groups;
      result = {DexValueKind::ObjectReference, patternHandle};
      return core::Status::ok();
    }
    if (reference.name == "matches" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/String;Ljava/lang/CharSequence;)Z" &&
        request.argumentWords.size() == 2) {
      const auto *source = object(request.argumentWords[0]);
      std::string input;
      if (source == nullptr || source->kind != AndroidObjectKind::String ||
          !stringBacked(object(request.argumentWords[1]), input))
        return invalid("Pattern.matches requires String regex and "
                       "String-backed CharSequence");
      java_regex::MatchResult match;
      auto status = java_regex::matches(input, source->stringValue, 0, match);
      if (!status)
        return status;
      result = {DexValueKind::Int32, match.matched ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "quote" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/String;)Ljava/lang/String;" &&
        request.argumentWords.size() == 1) {
      const auto *source = object(request.argumentWords[0]);
      if (source == nullptr || source->kind != AndroidObjectKind::String)
        return invalid("Pattern.quote requires a String");
      return makeString(java_regex::quote(source->stringValue), result);
    }
    if (request.argumentWords.empty()) {
      handled = false;
      return core::Status::ok();
    }
    const auto *pattern = object(request.argumentWords[0]);
    if (pattern == nullptr || pattern->classDescriptor != kPattern)
      return invalid("java.util.regex.Pattern receiver is invalid");
    if ((reference.name == "pattern" || reference.name == "toString") &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      return makeString(pattern->stringValue, result);
    }
    if (reference.name == "flags" && reference.prototypeDescriptor == "()I") {
      result = {DexValueKind::Int32, static_cast<uint32_t>(pattern->intValue)};
      return core::Status::ok();
    }
    if (reference.name == "matcher" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/CharSequence;)Ljava/util/regex/Matcher;" &&
        request.argumentWords.size() == 2) {
      std::string input;
      if (!stringBacked(object(request.argumentWords[1]), input))
        return invalid("Pattern.matcher requires a String-backed CharSequence");
      AndroidObjectHandle matcherHandle = 0;
      auto status = allocateObject(kMatcher, matcherHandle);
      if (!status)
        return status;
      auto *matcher = mutableObject(matcherHandle);
      if (matcher == nullptr)
        return invalid("Pattern.matcher lost Matcher allocation");
      matcher->relatedHandle = request.argumentWords[0];
      matcher->textValue = std::move(input);
      setIntField(*matcher, "searchFrom", 0);
      setIntField(*matcher, "hasMatch", 0);
      result = {DexValueKind::ObjectReference, matcherHandle};
      return core::Status::ok();
    }
    const bool splitNoLimit =
        reference.name == "split" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/CharSequence;)[Ljava/lang/String;" &&
        request.argumentWords.size() == 2;
    const bool splitLimit =
        reference.name == "split" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/CharSequence;I)[Ljava/lang/String;" &&
        request.argumentWords.size() == 3;
    if (splitNoLimit || splitLimit) {
      std::string input;
      if (!stringBacked(object(request.argumentWords[1]), input))
        return invalid("Pattern.split requires a String-backed CharSequence");
      const int32_t limit =
          splitLimit ? static_cast<int32_t>(request.argumentWords[2]) : 0;
      std::vector<std::string> values;
      auto status = java_regex::split(input, pattern->stringValue,
                                      pattern->intValue, limit, values);
      if (!status)
        return status;
      return makeStringArray(std::move(values), result);
    }
    handled = false;
    return core::Status::ok();
  }

  if (reference.name == "quoteReplacement" &&
      reference.prototypeDescriptor ==
          "(Ljava/lang/String;)Ljava/lang/String;" &&
      request.argumentWords.size() == 1) {
    const auto *source = object(request.argumentWords[0]);
    if (source == nullptr || source->kind != AndroidObjectKind::String)
      return invalid("Matcher.quoteReplacement requires a String");
    return makeString(java_regex::quoteReplacement(source->stringValue),
                      result);
  }
  if (request.argumentWords.empty()) {
    handled = false;
    return core::Status::ok();
  }
  const AndroidObjectHandle matcherHandle = request.argumentWords[0];
  auto *matcher = mutableObject(matcherHandle);
  if (matcher == nullptr || matcher->classDescriptor != kMatcher)
    return invalid("java.util.regex.Matcher receiver is invalid");
  const auto *pattern = object(matcher->relatedHandle);
  if (pattern == nullptr || pattern->classDescriptor != kPattern)
    return invalid("Matcher lost its Pattern");
  const std::string patternText = pattern->stringValue;
  const int32_t patternFlags = pattern->intValue;
  const size_t groupCount = static_cast<size_t>(pattern->longValue);

  auto clearMatch = [&]() {
    matcher = mutableObject(matcherHandle);
    if (matcher == nullptr)
      return;
    matcher->objectList.clear();
    setIntField(*matcher, "hasMatch", 0);
    std::erase_if(matcher->instanceFields, [](const auto &entry) {
      return entry.first.starts_with("java.util.regex.Matcher:groupStart:") ||
             entry.first.starts_with("java.util.regex.Matcher:groupEnd:");
    });
  };
  auto recordMatch = [&](const java_regex::MatchResult &match,
                         bool advanceSearch) -> core::Status {
    clearMatch();
    if (!match.matched)
      return core::Status::ok();
    std::vector<AndroidObjectHandle> groupHandles(match.groups.size(), 0);
    for (size_t index = 0; index < match.groups.size(); ++index) {
      if (index >= match.starts.size() || match.starts[index] < 0)
        continue;
      auto status = internString(match.groups[index], groupHandles[index]);
      if (!status)
        return status;
    }
    matcher = mutableObject(matcherHandle);
    if (matcher == nullptr)
      return invalid("Matcher disappeared while recording a match");
    matcher->objectList = std::move(groupHandles);
    setIntField(*matcher, "hasMatch", 1);
    for (size_t index = 0; index < match.starts.size(); ++index) {
      setIntField(*matcher, "groupStart:" + std::to_string(index),
                  match.starts[index]);
      setIntField(*matcher, "groupEnd:" + std::to_string(index),
                  match.ends[index]);
    }
    if (advanceSearch && !match.starts.empty()) {
      int32_t next = match.ends[0];
      if (match.starts[0] == match.ends[0] &&
          next < java_regex::utf16Length(matcher->textValue))
        ++next;
      else if (match.starts[0] == match.ends[0])
        ++next;
      setIntField(*matcher, "searchFrom", next);
    }
    return core::Status::ok();
  };
  auto resetMatcher = [&](std::string *replacementInput) {
    matcher = mutableObject(matcherHandle);
    if (matcher == nullptr)
      return;
    if (replacementInput != nullptr)
      matcher->textValue = std::move(*replacementInput);
    clearMatch();
    matcher = mutableObject(matcherHandle);
    if (matcher != nullptr)
      setIntField(*matcher, "searchFrom", 0);
  };

  if (reference.name == "pattern" &&
      reference.prototypeDescriptor == "()Ljava/util/regex/Pattern;") {
    result = {DexValueKind::ObjectReference, matcher->relatedHandle};
    return core::Status::ok();
  }
  if (reference.name == "groupCount" &&
      reference.prototypeDescriptor == "()I") {
    result = {DexValueKind::Int32, static_cast<uint32_t>(groupCount)};
    return core::Status::ok();
  }
  if (reference.name == "reset" &&
      reference.prototypeDescriptor == "()Ljava/util/regex/Matcher;") {
    resetMatcher(nullptr);
    result = {DexValueKind::ObjectReference, matcherHandle};
    return core::Status::ok();
  }
  if (reference.name == "reset" &&
      reference.prototypeDescriptor ==
          "(Ljava/lang/CharSequence;)Ljava/util/regex/Matcher;" &&
      request.argumentWords.size() == 2) {
    std::string input;
    if (!stringBacked(object(request.argumentWords[1]), input))
      return invalid("Matcher.reset requires a String-backed CharSequence");
    resetMatcher(&input);
    result = {DexValueKind::ObjectReference, matcherHandle};
    return core::Status::ok();
  }
  if (reference.name == "usePattern" &&
      reference.prototypeDescriptor ==
          "(Ljava/util/regex/Pattern;)Ljava/util/regex/Matcher;" &&
      request.argumentWords.size() == 2) {
    const auto *replacement = object(request.argumentWords[1]);
    if (replacement == nullptr || replacement->classDescriptor != kPattern)
      return invalid("Matcher.usePattern requires Pattern");
    matcher->relatedHandle = request.argumentWords[1];
    resetMatcher(nullptr);
    result = {DexValueKind::ObjectReference, matcherHandle};
    return core::Status::ok();
  }

  if ((reference.name == "matches" && reference.prototypeDescriptor == "()Z") ||
      (reference.name == "lookingAt" &&
       reference.prototypeDescriptor == "()Z")) {
    java_regex::MatchResult match;
    auto status = reference.name == "matches"
                      ? java_regex::matches(matcher->textValue, patternText,
                                            patternFlags, match)
                      : java_regex::lookingAt(matcher->textValue, patternText,
                                              patternFlags, match);
    if (!status)
      return status;
    status = recordMatch(match, false);
    if (!status)
      return status;
    result = {DexValueKind::Int32, match.matched ? 1u : 0u};
    return core::Status::ok();
  }
  const bool findNext =
      reference.name == "find" && reference.prototypeDescriptor == "()Z";
  const bool findFrom = reference.name == "find" &&
                        reference.prototypeDescriptor == "(I)Z" &&
                        request.argumentWords.size() == 2;
  if (findNext || findFrom) {
    const int32_t from = findFrom
                             ? static_cast<int32_t>(request.argumentWords[1])
                             : intField(*matcher, "searchFrom", 0);
    if (findFrom)
      resetMatcher(nullptr);
    matcher = mutableObject(matcherHandle);
    java_regex::MatchResult match;
    auto status = java_regex::find(matcher->textValue, patternText,
                                   patternFlags, from, match);
    if (!status)
      return status;
    status = recordMatch(match, true);
    if (!status)
      return status;
    if (!match.matched) {
      matcher = mutableObject(matcherHandle);
      if (matcher != nullptr)
        setIntField(*matcher, "searchFrom",
                    java_regex::utf16Length(matcher->textValue) + 1);
    }
    result = {DexValueKind::Int32, match.matched ? 1u : 0u};
    return core::Status::ok();
  }

  auto requireMatch = [&]() -> core::Status {
    matcher = mutableObject(matcherHandle);
    if (matcher == nullptr || intField(*matcher, "hasMatch", 0) == 0)
      return invalid("Matcher has no current match");
    return core::Status::ok();
  };
  const bool groupNoArg =
      reference.name == "group" &&
      reference.prototypeDescriptor == "()Ljava/lang/String;";
  const bool groupIndexed =
      reference.name == "group" &&
      reference.prototypeDescriptor == "(I)Ljava/lang/String;" &&
      request.argumentWords.size() == 2;
  if (groupNoArg || groupIndexed) {
    auto status = requireMatch();
    if (!status)
      return status;
    const int32_t index =
        groupIndexed ? static_cast<int32_t>(request.argumentWords[1]) : 0;
    if (index < 0 || static_cast<size_t>(index) > groupCount)
      return invalid("Matcher.group index exceeds group count");
    result = {DexValueKind::ObjectReference,
              static_cast<size_t>(index) < matcher->objectList.size()
                  ? matcher->objectList[index]
                  : 0u};
    return core::Status::ok();
  }
  const bool startNoArg =
      reference.name == "start" && reference.prototypeDescriptor == "()I";
  const bool startIndexed = reference.name == "start" &&
                            reference.prototypeDescriptor == "(I)I" &&
                            request.argumentWords.size() == 2;
  const bool endNoArg =
      reference.name == "end" && reference.prototypeDescriptor == "()I";
  const bool endIndexed = reference.name == "end" &&
                          reference.prototypeDescriptor == "(I)I" &&
                          request.argumentWords.size() == 2;
  if (startNoArg || startIndexed || endNoArg || endIndexed) {
    auto status = requireMatch();
    if (!status)
      return status;
    const int32_t index = (startIndexed || endIndexed)
                              ? static_cast<int32_t>(request.argumentWords[1])
                              : 0;
    if (index < 0 || static_cast<size_t>(index) > groupCount)
      return invalid("Matcher boundary index exceeds group count");
    const std::string key =
        std::string(startNoArg || startIndexed ? "groupStart:" : "groupEnd:") +
        std::to_string(index);
    result = {DexValueKind::Int32,
              static_cast<uint32_t>(intField(*matcher, key, -1))};
    return core::Status::ok();
  }

  const bool replaceAll = reference.name == "replaceAll" &&
                          reference.prototypeDescriptor ==
                              "(Ljava/lang/String;)Ljava/lang/String;" &&
                          request.argumentWords.size() == 2;
  const bool replaceFirst = reference.name == "replaceFirst" &&
                            reference.prototypeDescriptor ==
                                "(Ljava/lang/String;)Ljava/lang/String;" &&
                            request.argumentWords.size() == 2;
  if (replaceAll || replaceFirst) {
    const auto *replacement = object(request.argumentWords[1]);
    if (replacement == nullptr ||
        replacement->kind != AndroidObjectKind::String)
      return invalid("Matcher replacement requires a String");
    std::string converted;
    auto status =
        replaceAll
            ? java_regex::replaceAll(matcher->textValue, patternText,
                                     patternFlags, replacement->stringValue,
                                     converted)
            : java_regex::replaceFirst(matcher->textValue, patternText,
                                       patternFlags, replacement->stringValue,
                                       converted);
    if (!status)
      return status;
    return makeString(std::move(converted), result);
  }
  if ((reference.name == "hitEnd" || reference.name == "requireEnd") &&
      reference.prototypeDescriptor == "()Z") {
    result = {DexValueKind::Int32, 0u};
    return core::Status::ok();
  }

  handled = false;
  return core::Status::ok();
}

} // namespace mosaic::android
