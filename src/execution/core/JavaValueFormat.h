/*
 * MosaicAndroid — java.lang textual number conversions.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * java.lang.Float.toString/Double.toString print the shortest decimal representation
 * that still round-trips to the same value (the "Ryū/ Grisu" contract AOSP implements
 * with FloatingDecimal). std::to_chars produces those same shortest digits; this header
 * only has to lay them out the way Java does: a fractional digit is always present, and
 * values outside 1e-3..1e7 switch to computerized scientific notation with an uppercase
 * exponent that never carries a '+' sign or leading zeros.
 */
#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace mosaic::android::java_format {

namespace detail {

struct FloatingLayout {
    bool negative = false;
    bool special = false;
    std::string digits;
    // value == 0.digits * 10^exponent, matching java.lang.FloatingDecimal's layout.
    int exponent = 0;
};

inline FloatingLayout decomposeFloating(std::string_view text) {
    FloatingLayout layout;
    size_t index = 0;
    if (index < text.size() && (text[index] == '-' || text[index] == '+')) {
        layout.negative = text[index] == '-';
        ++index;
    }
    std::string mantissa;
    int fractionDigits = 0;
    int scientificExponent = 0;
    bool afterPoint = false;
    bool explicitExponent = false;
    for (; index < text.size(); ++index) {
        const char ch = text[index];
        if (ch == '.') {
            afterPoint = true;
            continue;
        }
        if (ch == 'e' || ch == 'E') {
            explicitExponent = true;
            ++index;
            bool exponentNegative = false;
            if (index < text.size() && (text[index] == '-' || text[index] == '+')) {
                exponentNegative = text[index] == '-';
                ++index;
            }
            int exponent = 0;
            for (; index < text.size() && text[index] >= '0' && text[index] <= '9'; ++index)
                exponent = exponent * 10 + (text[index] - '0');
            scientificExponent = exponentNegative ? -exponent : exponent;
            break;
        }
        if (ch < '0' || ch > '9') continue;
        mantissa.push_back(ch);
        if (afterPoint) ++fractionDigits;
    }
    if (mantissa.empty()) {
        layout.special = true;
        return layout;
    }
    int integerDigits = static_cast<int>(mantissa.size()) - fractionDigits;
    if (explicitExponent) {
        // A mantissa produced by std::to_chars in scientific form always keeps exactly one
        // digit before the point, so the decimal exponent is the printed one plus one.
        integerDigits = 1;
        layout.exponent = scientificExponent + integerDigits;
    } else {
        layout.exponent = integerDigits;
    }
    size_t firstSignificant = mantissa.find_first_not_of('0');
    if (firstSignificant == std::string::npos) {
        layout.digits = "0";
        layout.exponent = 1;
        return layout;
    }
    layout.exponent -= static_cast<int>(firstSignificant);
    layout.digits = mantissa.substr(firstSignificant);
    while (layout.digits.size() > 1 && layout.digits.back() == '0') layout.digits.pop_back();
    return layout;
}

inline std::string renderJavaFloating(const FloatingLayout& layout) {
    if (layout.special) return "invalid";
    std::string out;
    if (layout.negative) out.push_back('-');
    if (layout.digits == "0") {
        out += "0.0";
        return out;
    }
    // Java keeps decimal form while the value's leading digit sits in the 1e-3..1e6 decade.
    const int leadingDecade = layout.exponent - 1;
    if (leadingDecade >= -3 && leadingDecade < 7) {
        if (layout.exponent <= 0) {
            out += "0.";
            out.append(static_cast<size_t>(-layout.exponent), '0');
            out += layout.digits;
        } else if (static_cast<size_t>(layout.exponent) >= layout.digits.size()) {
            out += layout.digits;
            out.append(static_cast<size_t>(layout.exponent) - layout.digits.size(), '0');
            out += ".0";
        } else {
            out.append(layout.digits, 0, static_cast<size_t>(layout.exponent));
            out.push_back('.');
            out.append(layout.digits, static_cast<size_t>(layout.exponent),
                       std::string::npos);
        }
        return out;
    }
    out.push_back(layout.digits[0]);
    out.push_back('.');
    if (layout.digits.size() > 1) out.append(layout.digits, 1, std::string::npos);
    else out.push_back('0');
    out.push_back('E');
    out += std::to_string(leadingDecade);
    return out;
}

inline std::string shortestFloatingText(double value) {
    char buffer[64];
    const auto converted = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (converted.ec != std::errc{}) return "0.0";
    return std::string(buffer, converted.ptr);
}

}  // namespace detail

inline std::string javaFloatString(float value) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return std::signbit(value) ? "-Infinity" : "Infinity";
    return detail::renderJavaFloating(detail::decomposeFloating(detail::shortestFloatingText(value)));
}

inline std::string javaDoubleString(double value) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return std::signbit(value) ? "-Infinity" : "Infinity";
    return detail::renderJavaFloating(detail::decomposeFloating(detail::shortestFloatingText(value)));
}

}  // namespace mosaic::android::java_format
