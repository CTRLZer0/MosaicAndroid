/*
 * MosaicAndroid — java.text date formatting.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Source of truth: AOSP libcore java.text.SimpleDateFormat. Editors and loggers render
 * timestamps through this API, and a missing format() aborts the input pipeline, so the
 * pattern language is implemented for the tokens that carry a deterministic meaning.
 *
 * Formatting uses the host timezone and the en-US names below, matching the runtime's
 * default locale; locale-specific ICU variants belong to a locale data provider.
 */
#include <mosaicandroid/execution/AndroidExecution.h>

#include "../../../core/AndroidExecutionInternal.h"

#include <cctype>
#include <cstdio>
#include <ctime>
#include <string>

namespace mosaic::android {
using namespace execution_detail;

namespace {

constexpr std::string_view kSimpleDateFormat = "Ljava/text/SimpleDateFormat;";
constexpr std::string_view kDateFormat = "Ljava/text/DateFormat;";
constexpr std::string_view kDate = "Ljava/util/Date;";

constexpr const char* kShortWeekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
constexpr const char* kLongWeekdays[] = {"Sunday",   "Monday", "Tuesday", "Wednesday",
                                         "Thursday", "Friday", "Saturday"};
constexpr const char* kShortMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
constexpr const char* kLongMonths[] = {"January", "February", "March",     "April",
                                       "May",     "June",     "July",      "August",
                                       "September", "October", "November", "December"};

int64_t dateInstant(const AndroidObjectInfo& value) noexcept {
    return static_cast<int64_t>(value.longValue);
}

/// Applies one pattern token run (a letter repeated count times) to the calendar fields.
void appendToken(std::string& out, char token, size_t count, const std::tm& local,
                 int32_t milliseconds) {
    char buffer[64];
    auto zeroPadded = [&](long value, size_t width) {
        std::snprintf(buffer, sizeof(buffer), "%0*ld", static_cast<int>(width), value);
        out += buffer;
    };
    switch (token) {
        case 'y':
            if (count == 2) zeroPadded((local.tm_year + 1900) % 100, 2);
            else if (count == 4) zeroPadded(local.tm_year + 1900, 4);
            else out += std::to_string(local.tm_year + 1900);
            break;
        case 'M':
            if (count >= 4) out += kLongMonths[local.tm_mon < 12 ? local.tm_mon : 0];
            else if (count == 3) out += kShortMonths[local.tm_mon < 12 ? local.tm_mon : 0];
            else if (count == 2) zeroPadded(local.tm_mon + 1L, 2);
            else out += std::to_string(local.tm_mon + 1);
            break;
        case 'd':
            if (count == 2) zeroPadded(local.tm_mday, 2);
            else out += std::to_string(local.tm_mday);
            break;
        case 'E':
            if (count >= 4) out += kLongWeekdays[local.tm_wday < 7 ? local.tm_wday : 0];
            else out += kShortWeekdays[local.tm_wday < 7 ? local.tm_wday : 0];
            break;
        case 'H':
            if (count == 2) zeroPadded(local.tm_hour, 2);
            else out += std::to_string(local.tm_hour);
            break;
        case 'k':
            zeroPadded(local.tm_hour == 0 ? 24 : local.tm_hour, count == 2 ? 2 : 1);
            break;
        case 'h': {
            const long hour = local.tm_hour % 12 == 0 ? 12 : local.tm_hour % 12;
            if (count == 2) zeroPadded(hour, 2);
            else out += std::to_string(hour);
            break;
        }
        case 'm':
            if (count == 2) zeroPadded(local.tm_min, 2);
            else out += std::to_string(local.tm_min);
            break;
        case 's':
            if (count == 2) zeroPadded(local.tm_sec, 2);
            else out += std::to_string(local.tm_sec);
            break;
        case 'S':
            zeroPadded(milliseconds, count == 0 ? 1 : count);
            break;
        case 'a':
            out += local.tm_hour < 12 ? "AM" : "PM";
            break;
        case 'z':
            out += local.tm_zone == nullptr ? "" : local.tm_zone;
            break;
        case 'Z': {
            long offset = local.tm_gmtoff;
            const char sign = offset < 0 ? '-' : '+';
            offset = offset < 0 ? -offset : offset;
            std::snprintf(buffer, sizeof(buffer), "%c%02ld%02ld", sign, offset / 3600,
                          (offset % 3600) / 60);
            out += buffer;
            break;
        }
        case 'D':
            if (count == 3) zeroPadded(local.tm_yday + 1L, 3);
            else out += std::to_string(local.tm_yday + 1);
            break;
        case 'G':
            out += local.tm_year >= 0 ? "AD" : "BC";
            break;
        default:
            // Unmodelled token: the pattern text is preserved so the gap stays visible.
            out.append(count, token);
            break;
    }
}

std::string formatWithPattern(std::string_view pattern, int64_t millis) {
    const std::time_t seconds = static_cast<std::time_t>(millis / 1000);
    const int32_t milliseconds = static_cast<int32_t>(millis % 1000);
    std::tm local{};
    if (localtime_r(&seconds, &local) == nullptr) return std::to_string(millis);
    std::string out;
    for (size_t index = 0; index < pattern.size();) {
        const char ch = pattern[index];
        if (ch == '\'') {
            ++index;
            if (index < pattern.size() && pattern[index] == '\'') {
                out.push_back('\'');
                ++index;
                continue;
            }
            while (index < pattern.size() && pattern[index] != '\'') out.push_back(pattern[index++]);
            if (index < pattern.size()) ++index;  // closing quote
            continue;
        }
        if (!std::isalpha(static_cast<unsigned char>(ch))) {
            out.push_back(ch);
            ++index;
            continue;
        }
        size_t count = 1;
        while (index + count < pattern.size() && pattern[index + count] == ch) ++count;
        appendToken(out, ch, count, local, milliseconds);
        index += count;
    }
    return out;
}

/// Default patterns for the DateFormat factories, following the en-US ICU styles.
std::string_view dateInstancePattern(int32_t style) {
    switch (style) {
        case 1: return "M/d/yy";
        case 3: return "MMMM d, yyyy";
        case 4: return "EEEE, MMMM d, yyyy";
        case 2: default: return "MMM d, yyyy";
    }
}

std::string_view timeInstancePattern(int32_t style) {
    switch (style) {
        case 1: return "h:mm a";
        case 3: return "h:mm:ss a z";
        case 4: return "h:mm:ss a zzzz";
        case 2: default: return "h:mm:ss a";
    }
}

}  // namespace

core::Status AndroidExecutionContext::dispatchJavaTextSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    const bool simpleDateFormat = reference.classDescriptor == kSimpleDateFormat;
    const bool dateFormat = reference.classDescriptor == kDateFormat;
    if (!simpleDateFormat && !dateFormat) return core::Status::ok();
    handled = true;

    // DateFormat factories produce a SimpleDateFormat configured with the style's pattern.
    if (request.kind == DexInvokeKind::Static && request.argumentWords.size() >= 1 &&
        (reference.name == "getDateInstance" || reference.name == "getTimeInstance" ||
         reference.name == "getDateTimeInstance")) {
        auto* formatter = mutableObject(request.argumentWords[0]);
        if (formatter == nullptr) return invalid("DateFormat factory receiver is invalid");
        int32_t dateStyle = 2;  // MEDIUM
        int32_t timeStyle = 2;
        if (reference.name == "getDateInstance" && request.argumentWords.size() >= 2)
            dateStyle = static_cast<int32_t>(request.argumentWords[1]);
        else if (reference.name == "getTimeInstance" && request.argumentWords.size() >= 2)
            timeStyle = static_cast<int32_t>(request.argumentWords[1]);
        else if (reference.name == "getDateTimeInstance" && request.argumentWords.size() >= 3) {
            dateStyle = static_cast<int32_t>(request.argumentWords[1]);
            timeStyle = static_cast<int32_t>(request.argumentWords[2]);
        }
        if (reference.name == "getDateInstance") {
            formatter->stringValue = std::string(dateInstancePattern(dateStyle));
        } else if (reference.name == "getTimeInstance") {
            formatter->stringValue = std::string(timeInstancePattern(timeStyle));
        } else {
            formatter->stringValue = std::string(dateInstancePattern(dateStyle)) + " " +
                                     std::string(timeInstancePattern(timeStyle));
        }
        result = {DexValueKind::ObjectReference, request.argumentWords[0]};
        return core::Status::ok();
    }

    if (reference.name == "<init>" &&
        (reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/util/Locale;)V" ||
         reference.prototypeDescriptor == "(Ljava/lang/String;)V") &&
        request.argumentWords.size() >= 2) {
        auto* formatter = mutableObject(request.argumentWords[0]);
        if (formatter == nullptr) return invalid("SimpleDateFormat receiver is invalid");
        const auto* pattern = object(request.argumentWords[1]);
        if (pattern == nullptr || pattern->kind != AndroidObjectKind::String)
            return invalid("SimpleDateFormat pattern is not a String");
        formatter->stringValue = pattern->stringValue;
        formatter->relatedHandle =
            request.argumentWords.size() > 2 ? request.argumentWords[2] : defaultLocaleHandle_;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (request.argumentWords.empty())
        return invalid("java.text date formatter receiver is missing");
    auto* formatter = mutableObject(request.argumentWords[0]);
    if (formatter == nullptr) return invalid("java.text date formatter receiver is invalid");

    if (reference.name == "format" &&
        (reference.prototypeDescriptor == "(Ljava/util/Date;)Ljava/lang/String;" ||
         reference.prototypeDescriptor == "(Ljava/lang/Object;)Ljava/lang/String;") &&
        request.argumentWords.size() == 2) {
        const auto* date = object(request.argumentWords[1]);
        if (date == nullptr || date->classDescriptor != kDate)
            return invalid("DateFormat.format requires a java.util.Date");
        AndroidObjectHandle text = 0;
        auto status =
            internString(formatWithPattern(formatter->stringValue, dateInstant(*date)), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.name == "format" && reference.prototypeDescriptor == "(J)Ljava/lang/String;" &&
        request.argumentWords.size() == 3) {
        const int64_t millis =
            static_cast<int64_t>(static_cast<uint64_t>(request.argumentWords[1]) |
                                 (static_cast<uint64_t>(request.argumentWords[2]) << 32u));
        AndroidObjectHandle text = 0;
        auto status = internString(formatWithPattern(formatter->stringValue, millis), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.name == "toPattern" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
        AndroidObjectHandle text = 0;
        auto status = internString(formatter->stringValue, text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if (reference.name == "applyPattern" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)V" &&
        request.argumentWords.size() == 2) {
        const auto* pattern = object(request.argumentWords[1]);
        if (pattern == nullptr || pattern->kind != AndroidObjectKind::String)
            return invalid("SimpleDateFormat.applyPattern requires a String");
        formatter->stringValue = pattern->stringValue;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "setTimeZone" &&
        reference.prototypeDescriptor == "(Ljava/util/TimeZone;)V") {
        // Formatting uses the host timezone; the value is retained so guests that read their
        // configuration back observe what they set.
        formatter->instanceFields["java.text.DateFormat:timeZone"] = {
            DexValueKind::ObjectReference,
            request.argumentWords.size() > 1 ? request.argumentWords[1] : 0u};
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "getTimeZone" &&
        reference.prototypeDescriptor == "()Ljava/util/TimeZone;") {
        const auto found = formatter->instanceFields.find("java.text.DateFormat:timeZone");
        result = {DexValueKind::ObjectReference,
                  found == formatter->instanceFields.end() ? 0u : found->second.bits};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
