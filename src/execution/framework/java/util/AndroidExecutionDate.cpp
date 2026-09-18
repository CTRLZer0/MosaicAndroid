/*
 * MosaicAndroid — java.util.Date semantics.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Source of truth: AOSP libcore java.util.Date. A Date is a millisecond instant, so the model
 * keeps exactly that value and derives everything else from it. Editors and formatters build
 * timestamps with Date + java.text, and a missing Date constructor used to abort the edit
 * pipeline, so the instant itself is modelled rather than approximated.
 */
#include <mosaicandroid/execution/AndroidExecution.h>

#include "../../../core/AndroidExecutionInternal.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <string>

namespace mosaic::android {
using namespace execution_detail;

namespace {

constexpr std::string_view kDate = "Ljava/util/Date;";

int64_t currentTimeMillis() {
    return static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::system_clock::now().time_since_epoch())
                                    .count());
}

/// java.util.Date.toString renders in the default timezone as
/// "EEE MMM dd HH:mm:ss zzz yyyy", which is the format guests and logs expect.
std::string javaDateToString(int64_t millis) {
    const std::time_t seconds = static_cast<std::time_t>(millis / 1000);
    const int32_t milliseconds = static_cast<int32_t>(millis % 1000);
    std::tm local{};
    if (localtime_r(&seconds, &local) == nullptr) return std::to_string(millis);
    static constexpr const char* kWeekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%s %s %02d %02d:%02d:%02d %s %d",
                  kWeekdays[local.tm_wday < 7 ? local.tm_wday : 0],
                  kMonths[local.tm_mon < 12 ? local.tm_mon : 0], local.tm_mday, local.tm_hour,
                  local.tm_min, local.tm_sec, local.tm_zone == nullptr ? "" : local.tm_zone,
                  local.tm_year + 1900);
    std::string text(buffer);
    (void)milliseconds;
    return text;
}

int64_t dateMillis(const AndroidObjectInfo& value) noexcept {
    return static_cast<int64_t>(value.longValue);
}

}  // namespace

core::Status AndroidExecutionContext::dispatchJavaUtilDateSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request, DexResult& result,
    bool& handled) {
    handled = false;
    if (reference.classDescriptor != kDate) return core::Status::ok();
    handled = true;

    if (request.kind == DexInvokeKind::Static && reference.name == "from" &&
        reference.prototypeDescriptor == "(Ljava/time/Instant;)Ljava/util/Date;") {
        return unsupported("java.util.Date.from(Instant) needs the java.time model");
    }
    if (reference.name == "<init>" && !request.argumentWords.empty()) {
        auto* date = mutableObject(request.argumentWords[0]);
        if (date == nullptr) return invalid("java.util.Date constructor receiver is invalid");
        int64_t millis = currentTimeMillis();
        if (reference.prototypeDescriptor == "(J)V" && request.argumentWords.size() == 3) {
            millis = static_cast<int64_t>(static_cast<uint64_t>(request.argumentWords[1]) |
                                          (static_cast<uint64_t>(request.argumentWords[2]) << 32u));
        } else if (reference.prototypeDescriptor != "()V") {
            handled = false;
            return core::Status::ok();
        }
        date->longValue = static_cast<uint64_t>(millis);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (request.argumentWords.empty()) return invalid("java.util.Date receiver is missing");
    auto* date = mutableObject(request.argumentWords[0]);
    if (date == nullptr) return invalid("java.util.Date receiver is invalid");

    if (reference.name == "getTime" && reference.prototypeDescriptor == "()J") {
        result = {DexValueKind::Wide64, date->longValue};
        return core::Status::ok();
    }
    if (reference.name == "setTime" && reference.prototypeDescriptor == "(J)V" &&
        request.argumentWords.size() == 3) {
        date->longValue = static_cast<uint64_t>(request.argumentWords[1]) |
                          (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "toString" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
        AndroidObjectHandle text = 0;
        auto status = internString(javaDateToString(dateMillis(*date)), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
    }
    if ((reference.name == "before" || reference.name == "after") &&
        reference.prototypeDescriptor == "(Ljava/util/Date;)Z" &&
        request.argumentWords.size() == 2) {
        const auto* other = object(request.argumentWords[1]);
        if (other == nullptr || other->classDescriptor != kDate)
            return invalid("java.util.Date comparison requires a Date");
        const int64_t lhs = dateMillis(*date);
        const int64_t rhs = dateMillis(*other);
        result = {DexValueKind::Int32,
                  (reference.name == "before" ? lhs < rhs : lhs > rhs) ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "compareTo" &&
        reference.prototypeDescriptor == "(Ljava/util/Date;)I" &&
        request.argumentWords.size() == 2) {
        const auto* other = object(request.argumentWords[1]);
        if (other == nullptr || other->classDescriptor != kDate)
            return invalid("java.util.Date.compareTo requires a Date");
        const int64_t lhs = dateMillis(*date);
        const int64_t rhs = dateMillis(*other);
        const int32_t order = lhs < rhs ? -1 : (lhs > rhs ? 1 : 0);
        result = {DexValueKind::Int32, static_cast<uint32_t>(order)};
        return core::Status::ok();
    }
    if (reference.name == "equals" &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
        bool equal = false;
        if (request.argumentWords[1] != 0) {
            const auto* other = object(request.argumentWords[1]);
            equal = other != nullptr && other->classDescriptor == kDate &&
                    dateMillis(*other) == dateMillis(*date);
        }
        result = {DexValueKind::Int32, equal ? 1u : 0u};
        return core::Status::ok();
    }
    if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
        const uint64_t millis = date->longValue;
        result = {DexValueKind::Int32, static_cast<uint32_t>(millis ^ (millis >> 32u))};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
