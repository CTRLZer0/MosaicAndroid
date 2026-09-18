/* MosaicAndroid execution: java.lang and core java.util semantics. */
#include "../../core/AndroidExecutionInternal.h"
#include "../../core/JavaValueFormat.h"
#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/package/ApkPackage.h>

#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <random>
#include <sstream>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::boxedBoolean(bool value,
                                                   AndroidObjectHandle &out) {
  auto &cached = value ? trueBooleanHandle_ : falseBooleanHandle_;
  if (cached == 0) {
    auto status = allocateObject("Ljava/lang/Boolean;", cached);
    if (!status)
      return status;
    auto *boxed = mutableObject(cached);
    if (boxed == nullptr)
      return invalid("Boolean singleton allocation lost object handle");
    boxed->kind = AndroidObjectKind::Boolean;
    boxed->intValue = value ? 1 : 0;
  }
  out = cached;
  return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchJavaCoreSemantics(
    const DexMethodReference &reference, const DexInvokeRequest &request,
    DexResult &result, bool &handled) {
  handled = false;
  const auto &descriptor = reference.classDescriptor;
  if (!(descriptor == "Ljava/lang/Thread;" ||
        descriptor == "Ljava/util/Random;" ||
        descriptor == "Ljava/lang/Object;" ||
        descriptor == "Ljava/lang/Class;" ||
        descriptor == "Ljava/lang/ClassLoader;" ||
        descriptor == "Ljava/lang/Enum;" ||
        descriptor == "Ljava/lang/ref/WeakReference;" ||
        descriptor == "Ljava/lang/ref/Reference;" ||
        descriptor == "Ljava/lang/Boolean;" ||
        descriptor == "Ljava/lang/Runtime;" ||
        descriptor == "Ljava/lang/Integer;" ||
        descriptor == "Ljava/lang/Long;" ||
        descriptor == "Ljava/lang/Float;" ||
        descriptor == "Ljava/lang/Double;" ||
        descriptor == "Ljava/lang/reflect/Method;" ||
        descriptor == "Ljava/lang/reflect/Modifier;" ||
        descriptor == "Ljava/util/UUID;"))
    return core::Status::ok();
  handled = true;

  if (reference.classDescriptor == "Ljava/lang/reflect/Modifier;") {
    if (request.argumentWords.size() != 1)
      return unsupported(
          "java.lang.reflect.Modifier method has unsupported signature: " +
          reference.name);
    const uint32_t modifiers = request.argumentWords[0];
    uint32_t mask = 0;
    if (reference.name == "isPublic" && reference.prototypeDescriptor == "(I)Z")
      mask = 0x0001u;
    else if (reference.name == "isPrivate" &&
             reference.prototypeDescriptor == "(I)Z")
      mask = 0x0002u;
    else if (reference.name == "isProtected" &&
             reference.prototypeDescriptor == "(I)Z")
      mask = 0x0004u;
    else if (reference.name == "isStatic" &&
             reference.prototypeDescriptor == "(I)Z")
      mask = 0x0008u;
    else if (reference.name == "isFinal" &&
             reference.prototypeDescriptor == "(I)Z")
      mask = 0x0010u;
    else if (reference.name == "isInterface" &&
             reference.prototypeDescriptor == "(I)Z")
      mask = 0x0200u;
    else if (reference.name == "isAbstract" &&
             reference.prototypeDescriptor == "(I)Z")
      mask = 0x0400u;
    else
      return unsupported(
          "java.lang.reflect.Modifier method is not implemented yet: " +
          reference.name);
    result = {DexValueKind::Int32, (modifiers & mask) != 0 ? 1u : 0u};
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Ljava/util/UUID;") {
    constexpr std::string_view kMsb = "java.util.UUID:msb";
    constexpr std::string_view kLsb = "java.util.UUID:lsb";
    auto readBits = [&](const AndroidObjectInfo &uuid,
                        std::string_view key) -> uint64_t {
      const auto found = uuid.instanceFields.find(std::string(key));
      return found == uuid.instanceFields.end() ? 0u : found->second.bits;
    };
    if (reference.name == "randomUUID" &&
        reference.prototypeDescriptor == "()Ljava/util/UUID;" &&
        request.argumentWords.empty()) {
      static std::mt19937_64 generator{std::random_device{}()};
      uint64_t msb = generator(), lsb = generator();
      msb = (msb & 0xffffffffffff0fffull) | 0x0000000000004000ull;
      lsb = (lsb & 0x3fffffffffffffffull) | 0x8000000000000000ull;
      AndroidObjectHandle handle = 0;
      auto status = allocateObject("Ljava/util/UUID;", handle);
      if (!status)
        return status;
      auto *uuid = mutableObject(handle);
      if (uuid == nullptr)
        return invalid("UUID allocation lost state");
      uuid->instanceFields[std::string(kMsb)] = {DexValueKind::Wide64, msb};
      uuid->instanceFields[std::string(kLsb)] = {DexValueKind::Wide64, lsb};
      result = {DexValueKind::ObjectReference, handle};
      return core::Status::ok();
    }
    if (!request.argumentWords.empty()) {
      const auto *uuid = object(request.argumentWords[0]);
      if (uuid == nullptr)
        return invalid("UUID receiver is invalid");
      const uint64_t msb = readBits(*uuid, kMsb), lsb = readBits(*uuid, kLsb);
      if (reference.name == "getMostSignificantBits" &&
          reference.prototypeDescriptor == "()J") {
        result = {DexValueKind::Wide64, msb};
        return core::Status::ok();
      }
      if (reference.name == "getLeastSignificantBits" &&
          reference.prototypeDescriptor == "()J") {
        result = {DexValueKind::Wide64, lsb};
        return core::Status::ok();
      }
      if (reference.name == "hashCode" &&
          reference.prototypeDescriptor == "()I") {
        const uint64_t mixed = msb ^ lsb;
        result = {DexValueKind::Int32,
                  static_cast<uint32_t>(mixed ^ (mixed >> 32u))};
        return core::Status::ok();
      }
      if (reference.name == "equals" &&
          reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
          request.argumentWords.size() == 2) {
        const auto *other = object(request.argumentWords[1]);
        const bool equal =
            other != nullptr && other->classDescriptor == "Ljava/util/UUID;" &&
            readBits(*other, kMsb) == msb && readBits(*other, kLsb) == lsb;
        result = {DexValueKind::Int32, equal ? 1u : 0u};
        return core::Status::ok();
      }
      if (reference.name == "toString" &&
          reference.prototypeDescriptor == "()Ljava/lang/String;") {
        std::ostringstream stream;
        stream << std::hex << std::setfill('0') << std::setw(8)
               << static_cast<uint32_t>(msb >> 32u) << '-' << std::setw(4)
               << static_cast<uint16_t>(msb >> 16u) << '-' << std::setw(4)
               << static_cast<uint16_t>(msb) << '-' << std::setw(4)
               << static_cast<uint16_t>(lsb >> 48u) << '-' << std::setw(12)
               << (lsb & 0x0000ffffffffffffull);
        AndroidObjectHandle text = 0;
        auto status = internString(stream.str(), text);
        if (!status)
          return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
      }
    }
    return unsupported("java.util.UUID method is not implemented yet: " +
                       reference.name);
  }

  if (reference.classDescriptor == "Ljava/lang/ClassLoader;") {
    auto descriptorForBinaryName = [](std::string_view name) -> std::string {
      if (name.empty())
        return {};
      if (name.front() == '[') {
        std::string descriptor(name);
        std::replace(descriptor.begin(), descriptor.end(), '.', '/');
        return descriptor;
      }
      if (name.size() == 1 &&
          std::string_view("VZBSCIJFD").find(name.front()) !=
              std::string_view::npos)
        return std::string(name);
      std::string descriptor;
      descriptor.reserve(name.size() + 2);
      descriptor.push_back('L');
      for (const char ch : name)
        descriptor.push_back(ch == '.' ? '/' : ch);
      descriptor.push_back(';');
      return descriptor;
    };
    if (reference.name == "getSystemClassLoader" &&
        reference.prototypeDescriptor == "()Ljava/lang/ClassLoader;" &&
        request.argumentWords.empty()) {
      auto found = systemServiceHandles_.find("__mosaic_context_class_loader");
      if (found == systemServiceHandles_.end()) {
        AndroidObjectHandle loader = 0;
        auto status = allocateObject("Ljava/lang/ClassLoader;", loader);
        if (!status)
          return status;
        found = systemServiceHandles_
                    .emplace("__mosaic_context_class_loader", loader)
                    .first;
      }
      result = {DexValueKind::ObjectReference, found->second};
      return core::Status::ok();
    }
    if (reference.name == "loadClass" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/String;)Ljava/lang/Class;" &&
        request.argumentWords.size() == 2) {
      if (object(request.argumentWords[0]) == nullptr)
        return invalid("ClassLoader.loadClass receiver is invalid");
      const auto *name = object(request.argumentWords[1]);
      if (name == nullptr || name->kind != AndroidObjectKind::String)
        return invalid("ClassLoader.loadClass requires a String class name");
      const std::string descriptor = descriptorForBinaryName(name->stringValue);
      if (descriptor.empty())
        return invalid("ClassLoader.loadClass class name is empty");
      AndroidObjectHandle klass = 0;
      auto status = classObjectForDescriptor(descriptor, klass);
      if (!status)
        return status;
      result = {DexValueKind::ObjectReference, klass};
      return core::Status::ok();
    }
    return unsupported("java.lang.ClassLoader method is not implemented yet: " +
                       reference.name);
  }

  if (reference.classDescriptor == "Ljava/lang/Long;") {
    auto readLong = [&](size_t word) -> uint64_t {
      return static_cast<uint64_t>(request.argumentWords[word]) |
             (static_cast<uint64_t>(request.argumentWords[word + 1]) << 32u);
    };
    auto reverseBits64 = [](uint64_t value) noexcept {
      value = ((value & 0x5555555555555555ull) << 1u) |
              ((value >> 1u) & 0x5555555555555555ull);
      value = ((value & 0x3333333333333333ull) << 2u) |
              ((value >> 2u) & 0x3333333333333333ull);
      value = ((value & 0x0f0f0f0f0f0f0f0full) << 4u) |
              ((value >> 4u) & 0x0f0f0f0f0f0f0f0full);
      value = ((value & 0x00ff00ff00ff00ffull) << 8u) |
              ((value >> 8u) & 0x00ff00ff00ff00ffull);
      value = ((value & 0x0000ffff0000ffffull) << 16u) |
              ((value >> 16u) & 0x0000ffff0000ffffull);
      return (value << 32u) | (value >> 32u);
    };
    if (reference.prototypeDescriptor == "(J)I" &&
        request.argumentWords.size() == 2) {
      const uint64_t value = readLong(0);
      uint32_t answer = 0;
      if (reference.name == "bitCount")
        answer = static_cast<uint32_t>(std::popcount(value));
      else if (reference.name == "numberOfLeadingZeros")
        answer = static_cast<uint32_t>(std::countl_zero(value));
      else if (reference.name == "numberOfTrailingZeros")
        answer = static_cast<uint32_t>(std::countr_zero(value));
      else if (reference.name == "signum")
        answer = value == 0
                     ? 0u
                     : (static_cast<int64_t>(value) < 0 ? 0xffffffffu : 1u);
      else
        return unsupported(
            "java.lang.Long int helper is not implemented yet: " +
            reference.name);
      result = {DexValueKind::Int32, answer};
      return core::Status::ok();
    }
    if (reference.prototypeDescriptor == "(J)J" &&
        request.argumentWords.size() == 2) {
      const uint64_t value = readLong(0);
      uint64_t answer = 0;
      if (reference.name == "highestOneBit")
        answer = value == 0 ? 0u : (1ull << (63u - std::countl_zero(value)));
      else if (reference.name == "lowestOneBit")
        answer = value & (~value + 1ull);
      else if (reference.name == "reverse")
        answer = reverseBits64(value);
      else if (reference.name == "reverseBytes")
        answer = ((value & 0x00000000000000ffull) << 56u) |
                 ((value & 0x000000000000ff00ull) << 40u) |
                 ((value & 0x0000000000ff0000ull) << 24u) |
                 ((value & 0x00000000ff000000ull) << 8u) |
                 ((value & 0x000000ff00000000ull) >> 8u) |
                 ((value & 0x0000ff0000000000ull) >> 24u) |
                 ((value & 0x00ff000000000000ull) >> 40u) |
                 ((value & 0xff00000000000000ull) >> 56u);
      else
        return unsupported(
            "java.lang.Long long helper is not implemented yet: " +
            reference.name);
      result = {DexValueKind::Wide64, answer};
      return core::Status::ok();
    }
    if (reference.prototypeDescriptor == "(JI)J" &&
        request.argumentWords.size() == 3) {
      const uint64_t value = readLong(0);
      const int32_t distance = static_cast<int32_t>(request.argumentWords[2]);
      uint64_t answer = 0;
      if (reference.name == "rotateLeft")
        answer = std::rotl(value, distance);
      else if (reference.name == "rotateRight")
        answer = std::rotr(value, distance);
      else
        return unsupported(
            "java.lang.Long rotation helper is not implemented yet: " +
            reference.name);
      result = {DexValueKind::Wide64, answer};
      return core::Status::ok();
    }
    if (reference.name == "compare" &&
        reference.prototypeDescriptor == "(JJ)I" &&
        request.argumentWords.size() == 4) {
      const int64_t lhs = static_cast<int64_t>(readLong(0));
      const int64_t rhs = static_cast<int64_t>(readLong(2));
      result = {DexValueKind::Int32,
                lhs < rhs ? 0xffffffffu : (lhs > rhs ? 1u : 0u)};
      return core::Status::ok();
    }
  }

  if (reference.classDescriptor == "Ljava/lang/Integer;" &&
      request.kind == DexInvokeKind::Static && !request.argumentWords.empty()) {
    auto reverseBits32 = [](uint32_t value) noexcept {
      value = ((value & 0x55555555u) << 1u) | ((value >> 1u) & 0x55555555u);
      value = ((value & 0x33333333u) << 2u) | ((value >> 2u) & 0x33333333u);
      value = ((value & 0x0f0f0f0fu) << 4u) | ((value >> 4u) & 0x0f0f0f0fu);
      value = ((value & 0x00ff00ffu) << 8u) | ((value >> 8u) & 0x00ff00ffu);
      return (value << 16u) | (value >> 16u);
    };
    const uint32_t value = request.argumentWords[0];
    if (reference.prototypeDescriptor == "(I)I" &&
        request.argumentWords.size() == 1) {
      uint32_t answer = 0;
      if (reference.name == "bitCount")
        answer = static_cast<uint32_t>(std::popcount(value));
      else if (reference.name == "numberOfLeadingZeros")
        answer = static_cast<uint32_t>(std::countl_zero(value));
      else if (reference.name == "numberOfTrailingZeros")
        answer = static_cast<uint32_t>(std::countr_zero(value));
      else if (reference.name == "highestOneBit")
        answer = value == 0 ? 0u : (1u << (31u - std::countl_zero(value)));
      else if (reference.name == "lowestOneBit")
        answer = value & (~value + 1u);
      else if (reference.name == "reverse")
        answer = reverseBits32(value);
      else if (reference.name == "reverseBytes")
        answer = ((value & 0x000000ffu) << 24u) |
                 ((value & 0x0000ff00u) << 8u) | ((value & 0x00ff0000u) >> 8u) |
                 ((value & 0xff000000u) >> 24u);
      else if (reference.name == "signum")
        answer = value == 0
                     ? 0u
                     : (static_cast<int32_t>(value) < 0 ? 0xffffffffu : 1u);
      else
        return unsupported("java.lang.Integer helper is not implemented yet: " +
                           reference.name);
      result = {DexValueKind::Int32, answer};
      return core::Status::ok();
    }
    if (reference.prototypeDescriptor == "(II)I" &&
        request.argumentWords.size() == 2) {
      const int32_t distance = static_cast<int32_t>(request.argumentWords[1]);
      if (reference.name == "rotateLeft")
        result = {DexValueKind::Int32, std::rotl(value, distance)};
      else if (reference.name == "rotateRight")
        result = {DexValueKind::Int32, std::rotr(value, distance)};
      else if (reference.name == "compare") {
        const int32_t lhs = static_cast<int32_t>(value),
                      rhs = static_cast<int32_t>(request.argumentWords[1]);
        result = {DexValueKind::Int32,
                  lhs < rhs ? 0xffffffffu : (lhs > rhs ? 1u : 0u)};
      } else
        return unsupported(
            "java.lang.Integer binary helper is not implemented yet: " +
            reference.name);
      return core::Status::ok();
    }
  }

  if (reference.classDescriptor == "Ljava/lang/Float;") {
    auto decodeFloat = [](uint32_t bits) noexcept {
      return std::bit_cast<float>(bits);
    };
    auto encodeFloat = [](float value) noexcept {
      return std::bit_cast<uint32_t>(value);
    };
    auto canonicalBits = [&](float value) noexcept {
      return std::isnan(value) ? 0x7fc00000u : encodeFloat(value);
    };
    auto boxFloat = [&](uint32_t bits, AndroidObjectHandle &out) -> core::Status {
      auto status = allocateObject("Ljava/lang/Float;", out);
      if (!status) return status;
      auto *boxed = mutableObject(out);
      if (boxed == nullptr) return invalid("Float allocation lost object handle");
      boxed->intValue = static_cast<int32_t>(bits);
      return core::Status::ok();
    };
    auto compareFloat = [&](float lhs, float rhs) noexcept -> int32_t {
      if (lhs < rhs) return -1;
      if (lhs > rhs) return 1;
      const uint32_t lhsBits = canonicalBits(lhs);
      const uint32_t rhsBits = canonicalBits(rhs);
      if (lhsBits == rhsBits) return 0;
      return static_cast<int32_t>(lhsBits) < static_cast<int32_t>(rhsBits) ? -1 : 1;
    };
    auto formatFloat = [&](float value) {
      // java.lang.Float.toString prints the shortest round-tripping decimal form, not a
      // fixed-width conversion; share the same layout with String.valueOf(float).
      return java_format::javaFloatString(value);
    };
    auto parseFloatString = [&](AndroidObjectHandle handle, float &out) -> core::Status {
      const auto *text = object(handle);
      if (text == nullptr || text->kind != AndroidObjectKind::String)
        return invalid("Float parser requires a String");
      const std::string &input = text->stringValue;
      if (input == "NaN") { out = std::numeric_limits<float>::quiet_NaN(); return core::Status::ok(); }
      if (input == "Infinity" || input == "+Infinity") {
        out = std::numeric_limits<float>::infinity(); return core::Status::ok();
      }
      if (input == "-Infinity") {
        out = -std::numeric_limits<float>::infinity(); return core::Status::ok();
      }
      char *end = nullptr;
      out = std::strtof(input.c_str(), &end);
      if (end == input.c_str()) return invalid("Float parser received an invalid String");
      while (end != nullptr && *end != '\0' && std::isspace(static_cast<unsigned char>(*end))) ++end;
      if (end == nullptr || *end != '\0') return invalid("Float parser received trailing characters");
      return core::Status::ok();
    };

    if (request.kind == DexInvokeKind::Static) {
      if (reference.name == "valueOf" && reference.prototypeDescriptor == "(F)Ljava/lang/Float;" &&
          request.argumentWords.size() == 1) {
        AndroidObjectHandle boxed = 0;
        auto status = boxFloat(request.argumentWords[0], boxed);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, boxed};
        return core::Status::ok();
      }
      if ((reference.name == "parseFloat" && reference.prototypeDescriptor == "(Ljava/lang/String;)F") ||
          (reference.name == "valueOf" && reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/Float;")) {
        if (request.argumentWords.size() != 1) return invalid("Float parser argument count is invalid");
        float value = 0.0f;
        auto status = parseFloatString(request.argumentWords[0], value);
        if (!status) return status;
        const uint32_t bits = encodeFloat(value);
        if (reference.name == "parseFloat") {
          result = {DexValueKind::Int32, bits};
        } else {
          AndroidObjectHandle boxed = 0;
          status = boxFloat(bits, boxed);
          if (!status) return status;
          result = {DexValueKind::ObjectReference, boxed};
        }
        return core::Status::ok();
      }
      if (reference.name == "toString" && reference.prototypeDescriptor == "(F)Ljava/lang/String;" &&
          request.argumentWords.size() == 1) {
        AndroidObjectHandle text = 0;
        auto status = internString(formatFloat(decodeFloat(request.argumentWords[0])), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
      }
      if ((reference.name == "isNaN" || reference.name == "isInfinite" || reference.name == "isFinite") &&
          reference.prototypeDescriptor == "(F)Z" && request.argumentWords.size() == 1) {
        const float value = decodeFloat(request.argumentWords[0]);
        const bool answer = reference.name == "isNaN" ? std::isnan(value)
            : (reference.name == "isInfinite" ? std::isinf(value) : std::isfinite(value));
        result = {DexValueKind::Int32, answer ? 1u : 0u};
        return core::Status::ok();
      }
      if ((reference.name == "floatToIntBits" || reference.name == "floatToRawIntBits") &&
          reference.prototypeDescriptor == "(F)I" && request.argumentWords.size() == 1) {
        const float value = decodeFloat(request.argumentWords[0]);
        result = {DexValueKind::Int32,
                  reference.name == "floatToIntBits" ? canonicalBits(value) : request.argumentWords[0]};
        return core::Status::ok();
      }
      if (reference.name == "intBitsToFloat" && reference.prototypeDescriptor == "(I)F" &&
          request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, request.argumentWords[0]};
        return core::Status::ok();
      }
      if (reference.name == "compare" && reference.prototypeDescriptor == "(FF)I" &&
          request.argumentWords.size() == 2) {
        result = {DexValueKind::Int32, static_cast<uint32_t>(compareFloat(
            decodeFloat(request.argumentWords[0]), decodeFloat(request.argumentWords[1])))};
        return core::Status::ok();
      }
      if (reference.name == "hashCode" && reference.prototypeDescriptor == "(F)I" &&
          request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32, canonicalBits(decodeFloat(request.argumentWords[0]))};
        return core::Status::ok();
      }
      if ((reference.name == "sum" || reference.name == "max" || reference.name == "min") &&
          reference.prototypeDescriptor == "(FF)F" && request.argumentWords.size() == 2) {
        const float lhs = decodeFloat(request.argumentWords[0]);
        const float rhs = decodeFloat(request.argumentWords[1]);
        const float value = reference.name == "sum" ? lhs + rhs
            : (reference.name == "max" ? std::fmax(lhs, rhs) : std::fmin(lhs, rhs));
        result = {DexValueKind::Int32, encodeFloat(value)};
        return core::Status::ok();
      }
      handled = false;
      return core::Status::ok();
    }

    if (request.argumentWords.empty()) return invalid("Float receiver is missing");
    auto *boxed = mutableObject(request.argumentWords[0]);
    if (boxed == nullptr || boxed->classDescriptor != "Ljava/lang/Float;")
      return invalid("Float receiver is invalid");
    if (reference.name == "<init>" && reference.prototypeDescriptor == "(F)V" &&
        request.argumentWords.size() == 2) {
      boxed->intValue = static_cast<int32_t>(request.argumentWords[1]);
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    const float value = decodeFloat(static_cast<uint32_t>(boxed->intValue));
    if (reference.name == "floatValue" && reference.prototypeDescriptor == "()F") {
      result = {DexValueKind::Int32, encodeFloat(value)};
      return core::Status::ok();
    }
    if (reference.name == "doubleValue" && reference.prototypeDescriptor == "()D") {
      const double widened = static_cast<double>(value);
      result = {DexValueKind::Wide64, std::bit_cast<uint64_t>(widened)};
      return core::Status::ok();
    }
    if (reference.name == "intValue" && reference.prototypeDescriptor == "()I") {
      result = {DexValueKind::Int32, static_cast<uint32_t>(static_cast<int32_t>(value))};
      return core::Status::ok();
    }
    if (reference.name == "longValue" && reference.prototypeDescriptor == "()J") {
      result = {DexValueKind::Wide64, static_cast<uint64_t>(static_cast<int64_t>(value))};
      return core::Status::ok();
    }
    if ((reference.name == "byteValue" && reference.prototypeDescriptor == "()B") ||
        (reference.name == "shortValue" && reference.prototypeDescriptor == "()S")) {
      const int32_t narrowed = reference.name == "byteValue"
          ? static_cast<int8_t>(value) : static_cast<int16_t>(value);
      result = {DexValueKind::Int32, static_cast<uint32_t>(narrowed)};
      return core::Status::ok();
    }
    if (reference.name == "isNaN" && reference.prototypeDescriptor == "()Z") {
      result = {DexValueKind::Int32, std::isnan(value) ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "isInfinite" && reference.prototypeDescriptor == "()Z") {
      result = {DexValueKind::Int32, std::isinf(value) ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
      result = {DexValueKind::Int32, canonicalBits(value)};
      return core::Status::ok();
    }
    if (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
      const auto *other = object(request.argumentWords[1]);
      const bool equal = other != nullptr && other->classDescriptor == "Ljava/lang/Float;" &&
          canonicalBits(value) == canonicalBits(decodeFloat(static_cast<uint32_t>(other->intValue)));
      result = {DexValueKind::Int32, equal ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "compareTo" && reference.prototypeDescriptor == "(Ljava/lang/Float;)I" &&
        request.argumentWords.size() == 2) {
      const auto *other = object(request.argumentWords[1]);
      if (other == nullptr || other->classDescriptor != "Ljava/lang/Float;")
        return invalid("Float.compareTo requires Float");
      result = {DexValueKind::Int32, static_cast<uint32_t>(compareFloat(
          value, decodeFloat(static_cast<uint32_t>(other->intValue))))};
      return core::Status::ok();
    }
    if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
      AndroidObjectHandle text = 0;
      auto status = internString(formatFloat(value), text);
      if (!status) return status;
      result = {DexValueKind::ObjectReference, text};
      return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Ljava/lang/Double;" &&
      reference.name == "isNaN" && reference.prototypeDescriptor == "(D)Z" &&
      request.argumentWords.size() == 2) {
    const uint64_t raw =
        static_cast<uint64_t>(request.argumentWords[0]) |
        (static_cast<uint64_t>(request.argumentWords[1]) << 32u);
    double value = 0.0;
    std::memcpy(&value, &raw, sizeof(value));
    result = {DexValueKind::Int32, std::isnan(value) ? 1u : 0u};
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Ljava/lang/Runtime;" &&
      reference.name == "getRuntime" &&
      reference.prototypeDescriptor == "()Ljava/lang/Runtime;" &&
      request.argumentWords.empty()) {
    if (runtimeHandle_ == 0) {
      auto status = allocateObject("Ljava/lang/Runtime;", runtimeHandle_);
      if (!status)
        return status;
    }
    result = {DexValueKind::ObjectReference, runtimeHandle_};
    return core::Status::ok();
  }
  if (reference.classDescriptor == "Ljava/lang/Runtime;" &&
      reference.name == "availableProcessors" &&
      reference.prototypeDescriptor == "()I" &&
      request.argumentWords.size() == 1) {
    result = {DexValueKind::Int32, config_.profile.availableProcessors};
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Ljava/lang/Thread;" &&
      reference.name == "currentThread" &&
      reference.prototypeDescriptor == "()Ljava/lang/Thread;") {
    auto status = ensureMainRuntimeThread();
    if (!status)
      return status;
    result.kind = DexValueKind::ObjectReference;
    result.bits = mainThreadHandle_;
    return core::Status::ok();
  }
  if (reference.classDescriptor == "Ljava/lang/Thread;" &&
      !request.argumentWords.empty()) {
    const auto *thread = object(request.argumentWords[0]);
    if (thread == nullptr)
      return invalid("java.lang.Thread receiver is invalid");
    if (reference.name == "getName" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      AndroidObjectHandle name = 0;
      auto status = internString(
          thread->stringValue.empty() ? "Thread" : thread->stringValue, name);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = name;
      return core::Status::ok();
    }
    if (reference.name == "getId" && reference.prototypeDescriptor == "()J") {
      result.kind = DexValueKind::Wide64;
      result.bits = thread->longValue;
      return core::Status::ok();
    }
    if (reference.name == "isAlive" && reference.prototypeDescriptor == "()Z") {
      result.kind = DexValueKind::Int32;
      result.bits = 1;
      return core::Status::ok();
    }
  }

  if (reference.classDescriptor == "Ljava/util/Random;" &&
      !request.argumentWords.empty()) {
    auto *random = mutableObject(request.argumentWords[0]);
    if (random == nullptr)
      return invalid("java.util.Random receiver is invalid");
    constexpr uint64_t kMultiplier = 0x5deece66dULL;
    constexpr uint64_t kAddend = 0xbULL;
    constexpr uint64_t kMask = (1ULL << 48u) - 1u;
    auto nextBits = [&](uint32_t bits) -> uint32_t {
      random->longValue = (random->longValue * kMultiplier + kAddend) & kMask;
      return static_cast<uint32_t>(random->longValue >> (48u - bits));
    };
    if (reference.name == "setSeed" &&
        reference.prototypeDescriptor == "(J)V" &&
        request.argumentWords.size() == 3) {
      const uint64_t seed =
          static_cast<uint64_t>(request.argumentWords[1]) |
          (static_cast<uint64_t>(request.argumentWords[2]) << 32u);
      random->longValue = (seed ^ kMultiplier) & kMask;
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "nextInt" && reference.prototypeDescriptor == "()I") {
      result.kind = DexValueKind::Int32;
      result.bits = nextBits(32);
      return core::Status::ok();
    }
    if (reference.name == "nextInt" &&
        reference.prototypeDescriptor == "(I)I" &&
        request.argumentWords.size() == 2) {
      const int32_t bound = static_cast<int32_t>(request.argumentWords[1]);
      if (bound <= 0)
        return invalid("java.util.Random.nextInt bound must be positive");
      int32_t value = 0;
      const int32_t mask = bound - 1;
      if ((bound & mask) == 0)
        value = static_cast<int32_t>(
            (static_cast<int64_t>(bound) * nextBits(31)) >> 31u);
      else {
        int32_t bits = 0;
        do {
          bits = static_cast<int32_t>(nextBits(31));
          value = bits % bound;
        } while (bits - value + mask < 0);
      }
      result.kind = DexValueKind::Int32;
      result.bits = static_cast<uint32_t>(value);
      return core::Status::ok();
    }
    if (reference.name == "nextLong" &&
        reference.prototypeDescriptor == "()J") {
      result.kind = DexValueKind::Wide64;
      result.bits = (static_cast<uint64_t>(nextBits(32)) << 32u) | nextBits(32);
      return core::Status::ok();
    }
    if (reference.name == "nextBoolean" &&
        reference.prototypeDescriptor == "()Z") {
      result.kind = DexValueKind::Int32;
      result.bits = nextBits(1);
      return core::Status::ok();
    }
    if (reference.name == "nextFloat" &&
        reference.prototypeDescriptor == "()F") {
      const float value =
          static_cast<float>(nextBits(24)) / static_cast<float>(1u << 24u);
      uint32_t raw = 0;
      std::memcpy(&raw, &value, sizeof(raw));
      result.kind = DexValueKind::Int32;
      result.bits = raw;
      return core::Status::ok();
    }
    if (reference.name == "nextDouble" &&
        reference.prototypeDescriptor == "()D") {
      const double value =
          (static_cast<uint64_t>(nextBits(26)) * 134217728.0 + nextBits(27)) /
          9007199254740992.0;
      uint64_t raw = 0;
      std::memcpy(&raw, &value, sizeof(raw));
      result.kind = DexValueKind::Wide64;
      result.bits = raw;
      return core::Status::ok();
    }
  }

  if (reference.classDescriptor == "Ljava/lang/Object;" &&
      !request.argumentWords.empty()) {
    const auto *receiver = object(request.argumentWords[0]);
    if (receiver == nullptr)
      return invalid("java.lang.Object receiver is invalid");
    if (reference.name == "getClass" &&
        reference.prototypeDescriptor == "()Ljava/lang/Class;") {
      AndroidObjectHandle klass = 0;
      auto status = classObjectForDescriptor(receiver->classDescriptor, klass);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = klass;
      return core::Status::ok();
    }
    if (reference.name == "equals" &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
      result.kind = DexValueKind::Int32;
      result.bits =
          request.argumentWords[0] == request.argumentWords[1] ? 1u : 0u;
      return core::Status::ok();
    }
    if (reference.name == "hashCode" &&
        reference.prototypeDescriptor == "()I") {
      result.kind = DexValueKind::Int32;
      result.bits = request.argumentWords[0];
      return core::Status::ok();
    }
    if (reference.name == "clone" &&
        reference.prototypeDescriptor == "()Ljava/lang/Object;") {
      AndroidObjectHandle cloneHandle = 0;
      auto status = allocateObject(receiver->classDescriptor, cloneHandle);
      if (!status)
        return status;
      auto *clone = mutableObject(cloneHandle);
      if (clone == nullptr)
        return invalid("java.lang.Object clone allocation lost object handle");
      const AndroidObjectHandle preservedHandle = clone->handle;
      *clone = *receiver;
      clone->handle = preservedHandle;
      result = {DexValueKind::ObjectReference, cloneHandle};
      return core::Status::ok();
    }
    if (reference.name == "toString" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      std::string value = binaryClassName(receiver->classDescriptor) + "@" +
                          std::to_string(request.argumentWords[0]);
      AndroidObjectHandle text = 0;
      auto status = internString(std::move(value), text);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = text;
      return core::Status::ok();
    }
  }

  if (reference.classDescriptor == "Ljava/lang/Class;" &&
      request.kind == DexInvokeKind::Static && reference.name == "forName" &&
      (reference.prototypeDescriptor ==
           "(Ljava/lang/String;)Ljava/lang/Class;" ||
       reference.prototypeDescriptor ==
           "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;")) {
    const size_t expectedWords =
        reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/Class;" ? 1u : 3u;
    if (request.argumentWords.size() != expectedWords)
      return invalid("Class.forName has invalid argument count");
    const auto *name = object(request.argumentWords[0]);
    if (name == nullptr || name->kind != AndroidObjectKind::String)
      return invalid("Class.forName requires a String class name");
    auto descriptorForBinaryName = [](std::string_view binaryName) -> std::string {
      if (binaryName.empty()) return {};
      if (binaryName.front() == '[') {
        std::string descriptor(binaryName);
        std::replace(descriptor.begin(), descriptor.end(), '.', '/');
        return descriptor;
      }
      std::string descriptor;
      descriptor.reserve(binaryName.size() + 2);
      descriptor.push_back('L');
      for (const char ch : binaryName)
        descriptor.push_back(ch == '.' ? '/' : ch);
      descriptor.push_back(';');
      return descriptor;
    };
    const std::string descriptor = descriptorForBinaryName(name->stringValue);
    if (descriptor.empty()) return invalid("Class.forName class name is empty");
    if (expectedWords == 3u && request.argumentWords[2] != 0) {
      const auto *loader = object(request.argumentWords[2]);
      if (loader == nullptr || loader->classDescriptor != "Ljava/lang/ClassLoader;")
        return invalid("Class.forName ClassLoader argument is invalid");
    }
    if (expectedWords == 1u || request.argumentWords[1] != 0) {
      auto status = ensureClassInitialized(descriptor);
      if (!status) return status;
    }
    AndroidObjectHandle klass = 0;
    auto status = classObjectForDescriptor(descriptor, klass);
    if (!status) return status;
    result = {DexValueKind::ObjectReference, klass};
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Ljava/lang/Class;" &&
      !request.argumentWords.empty()) {
    const auto *klass = object(request.argumentWords[0]);
    if (klass == nullptr || klass->kind != AndroidObjectKind::Class)
      return invalid("java.lang.Class receiver is invalid");
    if (reference.name == "getName" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      AndroidObjectHandle text = 0;
      auto status = internString(binaryClassName(klass->stringValue), text);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = text;
      return core::Status::ok();
    }
    if (reference.name == "isPrimitive" &&
        reference.prototypeDescriptor == "()Z") {
      const bool primitive = klass->stringValue.size() == 1u &&
          std::string_view("VZBSCIJFD").find(klass->stringValue.front()) !=
              std::string_view::npos;
      result = {DexValueKind::Int32, primitive ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "isArray" &&
        reference.prototypeDescriptor == "()Z") {
      result = {DexValueKind::Int32,
                !klass->stringValue.empty() && klass->stringValue.front() == '[' ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "getComponentType" &&
        reference.prototypeDescriptor == "()Ljava/lang/Class;") {
      if (klass->stringValue.empty() || klass->stringValue.front() != '[') {
        result = {DexValueKind::ObjectReference, 0};
        return core::Status::ok();
      }
      AndroidObjectHandle component = 0;
      auto status = classObjectForDescriptor(
          std::string_view(klass->stringValue).substr(1), component);
      if (!status) return status;
      result = {DexValueKind::ObjectReference, component};
      return core::Status::ok();
    }
    if (reference.name == "getResourceAsStream" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/io/InputStream;" &&
        request.argumentWords.size() == 2) {
      // Android's PathClassLoader resolves classpath resources as raw APK members: an
      // absolute name (leading '/') addresses the archive root, a relative name is
      // resolved against the receiver class package. A missing member is not an error,
      // java.lang.Class returns null exactly like the platform.
      const auto *name = object(request.argumentWords[1]);
      if (name == nullptr || name->kind != AndroidObjectKind::String)
        return invalid("Class.getResourceAsStream requires a String resource name");
      std::string entry = name->stringValue;
      if (entry.empty()) return invalid("Class.getResourceAsStream resource name is empty");
      if (entry.front() != '/') {
        const std::string descriptor = klass->stringValue;
        const size_t slash = descriptor.rfind('/');
        const std::string package =
            slash == std::string::npos ? std::string()
                                       : descriptor.substr(1, slash);
        entry = package.empty() ? entry : package + "/" + entry;
      } else {
        entry.erase(entry.begin());
      }
      std::vector<uint8_t> bytes;
      constexpr size_t kMaximumResourceBytes = 64u * 1024u * 1024u;
      const auto status = readApkEntry(config_.apkPath, entry, kMaximumResourceBytes, bytes);
      if (!status) {
        if (status.code == core::StatusCode::NotFound) {
          result = {DexValueKind::ObjectReference, 0};
          return core::Status::ok();
        }
        return status;
      }
      AndroidObjectHandle stream = 0;
      auto allocateStatus = allocateObject("Ljava/io/ByteArrayInputStream;", stream);
      if (!allocateStatus) return allocateStatus;
      auto *materialized = mutableObject(stream);
      if (materialized == nullptr)
        return invalid("Class.getResourceAsStream lost stream state");
      materialized->bytePayload = std::move(bytes);
      result = {DexValueKind::ObjectReference, stream};
      return core::Status::ok();
    }
    if (reference.name == "getClassLoader" &&
        reference.prototypeDescriptor == "()Ljava/lang/ClassLoader;") {
      if (klass->stringValue.size() == 1u) {
        result = {DexValueKind::ObjectReference, 0};
        return core::Status::ok();
      }
      auto found = systemServiceHandles_.find("__mosaic_context_class_loader");
      if (found == systemServiceHandles_.end()) {
        AndroidObjectHandle loader = 0;
        auto status = allocateObject("Ljava/lang/ClassLoader;", loader);
        if (!status) return status;
        found = systemServiceHandles_.emplace("__mosaic_context_class_loader", loader).first;
      }
      result = {DexValueKind::ObjectReference, found->second};
      return core::Status::ok();
    }
    auto isAnonymousDescriptor = [](std::string_view descriptor) {
      for (size_t pos = descriptor.find('$'); pos != std::string_view::npos;
           pos = descriptor.find('$', pos + 1)) {
        if (pos + 1 < descriptor.size() && descriptor[pos + 1] >= '0' &&
            descriptor[pos + 1] <= '9')
          return true;
      }
      return false;
    };
    auto canonicalName = [&](std::string_view descriptor,
                             std::string &out) -> bool {
      out.clear();
      size_t dimensions = 0;
      while (dimensions < descriptor.size() && descriptor[dimensions] == '[')
        ++dimensions;
      auto component = descriptor.substr(dimensions);
      if (component.size() >= 2 && component.front() == 'L' &&
          component.back() == ';') {
        if (isAnonymousDescriptor(component))
          return false;
        out.assign(component.substr(1, component.size() - 2));
        std::replace(out.begin(), out.end(), '/', '.');
        std::replace(out.begin(), out.end(), '$', '.');
      } else if (component.size() == 1) {
        switch (component.front()) {
        case 'Z':
          out = "boolean";
          break;
        case 'B':
          out = "byte";
          break;
        case 'S':
          out = "short";
          break;
        case 'C':
          out = "char";
          break;
        case 'I':
          out = "int";
          break;
        case 'J':
          out = "long";
          break;
        case 'F':
          out = "float";
          break;
        case 'D':
          out = "double";
          break;
        case 'V':
          out = "void";
          break;
        default:
          return false;
        }
      } else {
        return false;
      }
      for (size_t i = 0; i < dimensions; ++i)
        out += "[]";
      return true;
    };
    if (reference.name == "getCanonicalName" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      std::string value;
      if (!canonicalName(klass->stringValue, value)) {
        result.kind = DexValueKind::ObjectReference;
        result.bits = 0;
        return core::Status::ok();
      }
      AndroidObjectHandle text = 0;
      auto status = internString(std::move(value), text);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = text;
      return core::Status::ok();
    }
    if (reference.name == "getSimpleName" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      std::string descriptor = klass->stringValue;
      size_t dimensions = 0;
      while (dimensions < descriptor.size() && descriptor[dimensions] == '[')
        ++dimensions;
      std::string_view component(descriptor.data() + dimensions,
                                 descriptor.size() - dimensions);
      std::string value;
      if (component.size() >= 2 && component.front() == 'L' &&
          component.back() == ';') {
        auto body = component.substr(1, component.size() - 2);
        const size_t slash = body.rfind('/');
        if (slash != std::string_view::npos)
          body.remove_prefix(slash + 1);
        const size_t dollar = body.rfind('$');
        if (dollar != std::string_view::npos)
          body.remove_prefix(dollar + 1);
        if (!body.empty() && body.front() >= '0' && body.front() <= '9')
          body = {};
        value.assign(body);
      } else {
        canonicalName(component, value);
      }
      for (size_t i = 0; i < dimensions; ++i)
        value += "[]";
      AndroidObjectHandle text = 0;
      auto status = internString(std::move(value), text);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = text;
      return core::Status::ok();
    }
    if (reference.name == "getDeclaredMethods" &&
        reference.prototypeDescriptor == "()[Ljava/lang/reflect/Method;") {
      std::vector<DexMethodDefinition> methods;
      const LoadedDex *owner = nullptr;
      DexClassDefinition definition;
      auto status = findAppClass(klass->stringValue, owner, definition);
      if (status) {
        status = enumerateDexDefinedMethods(owner->bytes, klass->stringValue,
                                            methods);
        if (!status)
          return status;
      } else if (status.code != core::StatusCode::NotFound) {
        return status;
      }

      size_t visibleCount = 0;
      for (const auto &method : methods)
        if (method.name != "<init>" && method.name != "<clinit>")
          ++visibleCount;

      AndroidObjectHandle array = 0;
      status = allocateObject("[Ljava/lang/reflect/Method;", array);
      if (!status)
        return status;
      auto *arrayInfo = mutableObject(array);
      if (arrayInfo == nullptr)
        return invalid("Class.getDeclaredMethods array allocation lost state");
      arrayInfo->kind = AndroidObjectKind::ObjectArray;
      arrayInfo->arrayDescriptor = "[Ljava/lang/reflect/Method;";
      arrayInfo->arrayElements.reserve(visibleCount);

      AndroidObjectHandle declaringClass = request.argumentWords[0];
      for (const auto &method : methods) {
        if (method.name == "<init>" || method.name == "<clinit>")
          continue;
        AndroidObjectHandle reflected = 0;
        status = allocateObject("Ljava/lang/reflect/Method;", reflected);
        if (!status)
          return status;
        auto *methodInfo = mutableObject(reflected);
        if (methodInfo == nullptr)
          return invalid("reflect.Method allocation lost state");
        methodInfo->kind = AndroidObjectKind::ReflectMethod;
        methodInfo->stringValue = method.name;
        methodInfo->textValue = method.prototypeDescriptor;
        methodInfo->intValue = static_cast<int32_t>(method.accessFlags);
        methodInfo->longValue = method.methodIndex;
        methodInfo->relatedHandle = declaringClass;
        arrayInfo->arrayElements.push_back(
            DexResult{DexValueKind::ObjectReference, reflected});
      }
      result.kind = DexValueKind::ObjectReference;
      result.bits = array;
      return core::Status::ok();
    }
    if (reference.name == "getInterfaces" &&
        reference.prototypeDescriptor == "()[Ljava/lang/Class;") {
      std::vector<std::string> interfaces;
      const LoadedDex *owner = nullptr;
      DexClassDefinition definition;
      auto status = findAppClass(klass->stringValue, owner, definition);
      if (status)
        interfaces = definition.interfaceDescriptors;
      else if (status.code != core::StatusCode::NotFound)
        return status;

      AndroidObjectHandle array = 0;
      status = allocateObject("[Ljava/lang/Class;", array);
      if (!status)
        return status;
      auto *arrayInfo = mutableObject(array);
      if (arrayInfo == nullptr)
        return invalid("Class.getInterfaces array allocation lost state");
      arrayInfo->kind = AndroidObjectKind::ObjectArray;
      arrayInfo->arrayDescriptor = "[Ljava/lang/Class;";
      arrayInfo->arrayElements.reserve(interfaces.size());
      for (const auto &interfaceDescriptor : interfaces) {
        AndroidObjectHandle interfaceClass = 0;
        status = classObjectForDescriptor(interfaceDescriptor, interfaceClass);
        if (!status)
          return status;
        arrayInfo->arrayElements.push_back(
            DexResult{DexValueKind::ObjectReference, interfaceClass});
      }
      result.kind = DexValueKind::ObjectReference;
      result.bits = array;
      return core::Status::ok();
    }
    if (reference.name == "getSuperclass" &&
        reference.prototypeDescriptor == "()Ljava/lang/Class;") {
      if (klass->stringValue == "Ljava/lang/Object;") {
        result.kind = DexValueKind::ObjectReference;
        result.bits = 0;
        return core::Status::ok();
      }
      std::string superclass;
      if (!klass->stringValue.empty() && klass->stringValue.front() == '[') {
        superclass = "Ljava/lang/Object;";
      } else {
        const LoadedDex *owner = nullptr;
        DexClassDefinition definition;
        auto status = findAppClass(klass->stringValue, owner, definition);
        if (status)
          superclass = definition.superclassDescriptor;
        else if (status.code == core::StatusCode::NotFound)
          superclass = "Ljava/lang/Object;";
        else
          return status;
      }
      AndroidObjectHandle parent = 0;
      if (!superclass.empty()) {
        auto status = classObjectForDescriptor(superclass, parent);
        if (!status)
          return status;
      }
      result.kind = DexValueKind::ObjectReference;
      result.bits = parent;
      return core::Status::ok();
    }
    if (reference.name == "getModifiers" &&
        reference.prototypeDescriptor == "()I") {
      uint32_t modifiers =
          0x0001u; // framework classes exposed here are public by default
      const LoadedDex *owner = nullptr;
      DexClassDefinition definition;
      auto status = findAppClass(klass->stringValue, owner, definition);
      if (status)
        modifiers = definition.accessFlags;
      else if (status.code != core::StatusCode::NotFound)
        return status;
      result = {DexValueKind::Int32, modifiers};
      return core::Status::ok();
    }
    if (reference.name == "isMemberClass" &&
        reference.prototypeDescriptor == "()Z") {
      const auto dollar = klass->stringValue.find('$');
      const bool member = dollar != std::string::npos &&
                          !isAnonymousDescriptor(klass->stringValue);
      result = {DexValueKind::Int32, member ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "isInterface" &&
        reference.prototypeDescriptor == "()Z") {
      bool value = false;
      const LoadedDex *owner = nullptr;
      DexClassDefinition definition;
      auto status = findAppClass(klass->stringValue, owner, definition);
      if (status)
        value = (definition.accessFlags & 0x0200u) != 0;
      else if (status.code != core::StatusCode::NotFound)
        return status;
      result.kind = DexValueKind::Int32;
      result.bits = value ? 1u : 0u;
      return core::Status::ok();
    }
    if (reference.name == "isAnonymousClass" &&
        reference.prototypeDescriptor == "()Z") {
      result.kind = DexValueKind::Int32;
      result.bits = isAnonymousDescriptor(klass->stringValue) ? 1u : 0u;
      return core::Status::ok();
    }
    if (reference.name == "isInstance" &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
      if (request.argumentWords[1] == 0) {
        result = {DexValueKind::Int32, 0};
        return core::Status::ok();
      }
      const auto *candidate = object(request.argumentWords[1]);
      if (candidate == nullptr)
        return invalid("Class.isInstance candidate handle is invalid");
      bool assignable = false;
      auto status = isDescriptorAssignableFrom(
          klass->stringValue, candidate->classDescriptor, assignable);
      if (!status)
        return status;
      result = {DexValueKind::Int32, assignable ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "isAssignableFrom" &&
        reference.prototypeDescriptor == "(Ljava/lang/Class;)Z" &&
        request.argumentWords.size() == 2) {
      const auto *source = object(request.argumentWords[1]);
      if (source == nullptr || source->kind != AndroidObjectKind::Class)
        return invalid("Class.isAssignableFrom requires a Class argument");
      bool assignable = false;
      auto status = isDescriptorAssignableFrom(klass->stringValue,
                                               source->stringValue, assignable);
      if (!status)
        return status;
      result.kind = DexValueKind::Int32;
      result.bits = assignable ? 1u : 0u;
      return core::Status::ok();
    }
    if (reference.name == "asSubclass" &&
        reference.prototypeDescriptor == "(Ljava/lang/Class;)Ljava/lang/Class;" &&
        request.argumentWords.size() == 2) {
      const auto *target = object(request.argumentWords[1]);
      if (target == nullptr || target->kind != AndroidObjectKind::Class)
        return invalid("Class.asSubclass requires a Class argument");
      bool assignable = false;
      auto status = isDescriptorAssignableFrom(target->stringValue,
                                               klass->stringValue, assignable);
      if (!status) return status;
      if (!assignable)
        return raiseJavaException("Ljava/lang/ClassCastException;",
                                  binaryClassName(klass->stringValue) +
                                      " is not a subclass of " +
                                      binaryClassName(target->stringValue));
      result = {DexValueKind::ObjectReference, request.argumentWords[0]};
      return core::Status::ok();
    }
    if (reference.name == "toString" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      AndroidObjectHandle text = 0;
      auto status =
          internString("class " + binaryClassName(klass->stringValue), text);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = text;
      return core::Status::ok();
    }
  }

  if (reference.classDescriptor == "Ljava/lang/Enum;" &&
      !request.argumentWords.empty()) {
    auto *value = mutableObject(request.argumentWords[0]);
    if (value == nullptr)
      return invalid("java.lang.Enum receiver is invalid");
    if (reference.name == "name" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      AndroidObjectHandle name = 0;
      auto status = internString(value->stringValue, name);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = name;
      return core::Status::ok();
    }
    if (reference.name == "ordinal" && reference.prototypeDescriptor == "()I") {
      result.kind = DexValueKind::Int32;
      result.bits = static_cast<uint32_t>(value->intValue);
      return core::Status::ok();
    }
    if (reference.name == "toString" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      AndroidObjectHandle name = 0;
      auto status = internString(value->stringValue, name);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = name;
      return core::Status::ok();
    }
    if (reference.name == "compareTo" &&
        reference.prototypeDescriptor == "(Ljava/lang/Enum;)I" &&
        request.argumentWords.size() == 2) {
      const auto *other = object(request.argumentWords[1]);
      if (other == nullptr)
        return invalid("java.lang.Enum.compareTo requires non-null peer");
      result.kind = DexValueKind::Int32;
      result.bits = static_cast<uint32_t>(value->intValue - other->intValue);
      return core::Status::ok();
    }
    if (reference.name == "equals" &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
      result.kind = DexValueKind::Int32;
      result.bits =
          request.argumentWords[0] == request.argumentWords[1] ? 1u : 0u;
      return core::Status::ok();
    }
    if (reference.name == "hashCode" &&
        reference.prototypeDescriptor == "()I") {
      result.kind = DexValueKind::Int32;
      result.bits = request.argumentWords[0];
      return core::Status::ok();
    }
  }

  if ((reference.classDescriptor == "Ljava/lang/ref/WeakReference;" ||
       reference.classDescriptor == "Ljava/lang/ref/Reference;") &&
      !request.argumentWords.empty()) {
    auto *referenceObject = mutableObject(request.argumentWords[0]);
    if (referenceObject == nullptr)
      return invalid("java.lang.ref.Reference receiver is invalid");
    if (reference.name == "get" &&
        reference.prototypeDescriptor == "()Ljava/lang/Object;") {
      result.kind = DexValueKind::ObjectReference;
      result.bits = referenceObject->relatedHandle;
      return core::Status::ok();
    }
    if (reference.name == "clear" && reference.prototypeDescriptor == "()V") {
      referenceObject->relatedHandle = 0;
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (reference.name == "refersTo" &&
        reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
      result.kind = DexValueKind::Int32;
      result.bits =
          referenceObject->relatedHandle == request.argumentWords[1] ? 1u : 0u;
      return core::Status::ok();
    }
  }

  if (reference.classDescriptor == "Ljava/lang/reflect/Method;" &&
      !request.argumentWords.empty()) {
    auto *reflected = mutableObject(request.argumentWords[0]);
    if (reflected == nullptr ||
        reflected->kind != AndroidObjectKind::ReflectMethod)
      return invalid("java.lang.reflect.Method receiver is invalid");
    if (reference.name == "getName" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
      AndroidObjectHandle text = 0;
      auto status = internString(reflected->stringValue, text);
      if (!status)
        return status;
      result.kind = DexValueKind::ObjectReference;
      result.bits = text;
      return core::Status::ok();
    }
    if (reference.name == "getDeclaringClass" &&
        reference.prototypeDescriptor == "()Ljava/lang/Class;") {
      result.kind = DexValueKind::ObjectReference;
      result.bits = reflected->relatedHandle;
      return core::Status::ok();
    }
    if (reference.name == "getModifiers" &&
        reference.prototypeDescriptor == "()I") {
      result.kind = DexValueKind::Int32;
      result.bits = static_cast<uint32_t>(reflected->intValue);
      return core::Status::ok();
    }
    if ((reference.name == "getAnnotation" ||
         reference.name == "isAnnotationPresent") &&
        ((reference.name == "getAnnotation" &&
          reference.prototypeDescriptor ==
              "(Ljava/lang/Class;)Ljava/lang/annotation/Annotation;") ||
         (reference.name == "isAnnotationPresent" &&
          reference.prototypeDescriptor == "(Ljava/lang/Class;)Z")) &&
        request.argumentWords.size() == 2) {
      const auto *requestedClass = object(request.argumentWords[1]);
      const auto *declaringClass = object(reflected->relatedHandle);
      if (requestedClass == nullptr ||
          requestedClass->kind != AndroidObjectKind::Class ||
          declaringClass == nullptr ||
          declaringClass->kind != AndroidObjectKind::Class)
        return invalid("Method annotation query requires valid Class objects");

      const LoadedDex *owner = nullptr;
      DexClassDefinition definition;
      auto status =
          findAppClass(declaringClass->stringValue, owner, definition);
      if (!status) {
        if (status.code == core::StatusCode::NotFound) {
          result.kind = reference.name == "isAnnotationPresent"
                            ? DexValueKind::Int32
                            : DexValueKind::ObjectReference;
          result.bits = 0;
          return core::Status::ok();
        }
        return status;
      }

      DexAnnotation annotation;
      status = findDexMethodAnnotation(
          owner->bytes, static_cast<uint32_t>(reflected->longValue),
          requestedClass->stringValue, annotation);
      if (!status) {
        if (status.code == core::StatusCode::NotFound) {
          result.kind = reference.name == "isAnnotationPresent"
                            ? DexValueKind::Int32
                            : DexValueKind::ObjectReference;
          result.bits = 0;
          return core::Status::ok();
        }
        return status;
      }
      if (reference.name == "isAnnotationPresent") {
        result.kind = DexValueKind::Int32;
        result.bits = 1;
        return core::Status::ok();
      }

      AndroidObjectHandle annotationHandle = 0;
      status = allocateObject(annotation.typeDescriptor, annotationHandle);
      if (!status)
        return status;
      auto *annotationObject = mutableObject(annotationHandle);
      if (annotationObject == nullptr)
        return invalid("annotation proxy allocation lost state");
      annotationObject->kind = AndroidObjectKind::Annotation;
      annotationObject->relatedHandle = request.argumentWords[0];

      for (const auto &element : annotation.elements) {
        DexResult value;
        switch (element.value.kind) {
        case DexAnnotationValueKind::Boolean:
        case DexAnnotationValueKind::Byte:
        case DexAnnotationValueKind::Short:
        case DexAnnotationValueKind::Char:
        case DexAnnotationValueKind::Int:
        case DexAnnotationValueKind::Float:
          value = {DexValueKind::Int32,
                   static_cast<uint32_t>(element.value.bits)};
          break;
        case DexAnnotationValueKind::Long:
        case DexAnnotationValueKind::Double:
          value = {DexValueKind::Wide64, element.value.bits};
          break;
        case DexAnnotationValueKind::NullReference:
          value = {DexValueKind::ObjectReference, 0};
          break;
        case DexAnnotationValueKind::StringIndex: {
          AndroidObjectHandle text = 0;
          status = cachedStringObject(
              *owner, static_cast<uint32_t>(element.value.bits), text);
          if (!status)
            return status;
          value = {DexValueKind::ObjectReference, text};
          break;
        }
        case DexAnnotationValueKind::TypeIndex: {
          std::string descriptor;
          status = cachedTypeDescriptor(
              *owner, static_cast<uint32_t>(element.value.bits), descriptor);
          if (!status)
            return status;
          AndroidObjectHandle klass = 0;
          status = classObjectForDescriptor(descriptor, klass);
          if (!status)
            return status;
          value = {DexValueKind::ObjectReference, klass};
          break;
        }
        case DexAnnotationValueKind::EnumFieldIndex: {
          status = readStaticField(
              *owner, static_cast<uint32_t>(element.value.bits), value);
          if (!status)
            return status;
          break;
        }
        case DexAnnotationValueKind::FieldIndex:
        case DexAnnotationValueKind::MethodIndex:
          return unsupported("reflect annotation field/method literal is not "
                             "materialized yet");
        }
        annotationObject->bundleValues[element.name] = value;
      }
      result.kind = DexValueKind::ObjectReference;
      result.bits = annotationHandle;
      return core::Status::ok();
    }
  }

  if (reference.classDescriptor == "Ljava/lang/Boolean;") {
    auto parseBooleanString = [&](AndroidObjectHandle handle,
                                  bool &out) -> core::Status {
      out = false;
      if (handle == 0)
        return core::Status::ok();
      const auto *text = object(handle);
      if (text == nullptr || text->kind != AndroidObjectKind::String)
        return invalid(
            "Boolean string helper requires java.lang.String or null");
      if (text->stringValue.size() != 4)
        return core::Status::ok();
      static constexpr std::string_view kTrue = "true";
      out = true;
      for (size_t index = 0; index < kTrue.size(); ++index) {
        char ch = text->stringValue[index];
        if (ch >= 'A' && ch <= 'Z')
          ch = static_cast<char>(ch - 'A' + 'a');
        if (ch != kTrue[index]) {
          out = false;
          break;
        }
      }
      return core::Status::ok();
    };
    if (request.kind == DexInvokeKind::Static) {
      if (reference.name == "valueOf" &&
          reference.prototypeDescriptor == "(Z)Ljava/lang/Boolean;" &&
          request.argumentWords.size() == 1) {
        AndroidObjectHandle cached = 0;
        auto status = boxedBoolean(request.argumentWords[0] != 0, cached);
        if (!status)
          return status;
        result = {DexValueKind::ObjectReference, cached};
        return core::Status::ok();
      }
      if ((reference.name == "parseBoolean" &&
           reference.prototypeDescriptor == "(Ljava/lang/String;)Z") ||
          (reference.name == "valueOf" &&
           reference.prototypeDescriptor ==
               "(Ljava/lang/String;)Ljava/lang/Boolean;")) {
        if (request.argumentWords.size() != 1)
          return invalid("Boolean string helper requires one argument");
        bool value = false;
        auto status = parseBooleanString(request.argumentWords[0], value);
        if (!status)
          return status;
        if (reference.name == "parseBoolean") {
          result = {DexValueKind::Int32, value ? 1u : 0u};
        } else {
          AndroidObjectHandle boxed = 0;
          status = boxedBoolean(value, boxed);
          if (!status)
            return status;
          result = {DexValueKind::ObjectReference, boxed};
        }
        return core::Status::ok();
      }
      if (reference.name == "toString" &&
          reference.prototypeDescriptor == "(Z)Ljava/lang/String;" &&
          request.argumentWords.size() == 1) {
        AndroidObjectHandle text = 0;
        auto status = internString(
            request.argumentWords[0] != 0 ? "true" : "false", text);
        if (!status)
          return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
      }
      if (reference.name == "hashCode" &&
          reference.prototypeDescriptor == "(Z)I" &&
          request.argumentWords.size() == 1) {
        result = {DexValueKind::Int32,
                  request.argumentWords[0] != 0 ? 1231u : 1237u};
        return core::Status::ok();
      }
      if (reference.name == "compare" &&
          reference.prototypeDescriptor == "(ZZ)I" &&
          request.argumentWords.size() == 2) {
        const bool lhs = request.argumentWords[0] != 0,
                   rhs = request.argumentWords[1] != 0;
        result = {DexValueKind::Int32,
                  lhs == rhs ? 0u : (lhs ? 1u : 0xffffffffu)};
        return core::Status::ok();
      }
      if ((reference.name == "logicalAnd" || reference.name == "logicalOr" ||
           reference.name == "logicalXor") &&
          reference.prototypeDescriptor == "(ZZ)Z" &&
          request.argumentWords.size() == 2) {
        const bool lhs = request.argumentWords[0] != 0,
                   rhs = request.argumentWords[1] != 0;
        const bool value = reference.name == "logicalAnd"  ? lhs && rhs
                           : reference.name == "logicalOr" ? lhs || rhs
                                                           : lhs != rhs;
        result = {DexValueKind::Int32, value ? 1u : 0u};
        return core::Status::ok();
      }
      handled = false;
      return core::Status::ok();
    }
    if (reference.name == "<init>" && reference.prototypeDescriptor == "(Z)V" &&
        request.argumentWords.size() == 2) {
      auto *boxed = mutableObject(request.argumentWords[0]);
      if (boxed == nullptr)
        return invalid("Boolean constructor receiver is invalid");
      boxed->kind = AndroidObjectKind::Boolean;
      boxed->intValue = request.argumentWords[1] != 0 ? 1 : 0;
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (!request.argumentWords.empty()) {
      const auto *boxed = object(request.argumentWords[0]);
      if (boxed == nullptr || boxed->kind != AndroidObjectKind::Boolean)
        return invalid("java.lang.Boolean receiver is invalid for " +
                       reference.name + reference.prototypeDescriptor);
      if (reference.name == "booleanValue" &&
          reference.prototypeDescriptor == "()Z") {
        result = {DexValueKind::Int32, boxed->intValue != 0 ? 1u : 0u};
        return core::Status::ok();
      }
      if (reference.name == "equals" &&
          reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
          request.argumentWords.size() == 2) {
        const auto *other = object(request.argumentWords[1]);
        result = {DexValueKind::Int32,
                  other != nullptr &&
                          other->kind == AndroidObjectKind::Boolean &&
                          other->intValue == boxed->intValue
                      ? 1u
                      : 0u};
        return core::Status::ok();
      }
      if (reference.name == "hashCode" &&
          reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, boxed->intValue != 0 ? 1231u : 1237u};
        return core::Status::ok();
      }
      if (reference.name == "toString" &&
          reference.prototypeDescriptor == "()Ljava/lang/String;") {
        AndroidObjectHandle text = 0;
        auto status =
            internString(boxed->intValue != 0 ? "true" : "false", text);
        if (!status)
          return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
      }
      if (reference.name == "compareTo" &&
          reference.prototypeDescriptor == "(Ljava/lang/Boolean;)I" &&
          request.argumentWords.size() == 2) {
        const auto *other = object(request.argumentWords[1]);
        if (other == nullptr || other->kind != AndroidObjectKind::Boolean)
          return invalid("Boolean.compareTo requires Boolean");
        const bool lhs = boxed->intValue != 0, rhs = other->intValue != 0;
        result = {DexValueKind::Int32,
                  lhs == rhs ? 0u : (lhs ? 1u : 0xffffffffu)};
        return core::Status::ok();
      }
    }
    handled = false;
    return core::Status::ok();
  }

  if (reference.classDescriptor == "Ljava/lang/Integer;") {
    auto boxInteger = [&](int32_t value, AndroidObjectHandle &out) -> core::Status {
      auto status = allocateObject("Ljava/lang/Integer;", out);
      if (!status) return status;
      auto *boxed = mutableObject(out);
      if (boxed == nullptr) return invalid("Integer allocation lost object handle");
      boxed->kind = AndroidObjectKind::Integer;
      boxed->intValue = value;
      return core::Status::ok();
    };
    auto parseInteger = [&](AndroidObjectHandle handle, int32_t radix,
                            int32_t &out) -> core::Status {
      if (radix < 2 || radix > 36)
        return invalid("Integer radix is outside Java range 2..36");
      const auto *text = object(handle);
      if (text == nullptr || text->kind != AndroidObjectKind::String)
        return invalid("Integer parser requires a String");
      const std::string &input = text->stringValue;
      if (input.empty()) return invalid("Integer parser received an empty String");
      size_t cursor = 0;
      bool negative = false;
      if (input[cursor] == '+' || input[cursor] == '-') {
        negative = input[cursor] == '-';
        if (++cursor == input.size()) return invalid("Integer parser received only a sign");
      }
      uint64_t magnitude = 0;
      const char *first = input.data() + cursor;
      const char *last = input.data() + input.size();
      const auto parsed = std::from_chars(first, last, magnitude, radix);
      if (parsed.ec != std::errc{} || parsed.ptr != last)
        return invalid("Integer parser received an invalid digit sequence");
      const uint64_t limit = negative ? 0x80000000ull : 0x7fffffffull;
      if (magnitude > limit) return invalid("Integer parser overflow");
      out = negative ? (magnitude == 0x80000000ull ? INT32_MIN
                                                   : -static_cast<int32_t>(magnitude))
                     : static_cast<int32_t>(magnitude);
      return core::Status::ok();
    };

    if (request.kind == DexInvokeKind::Static) {
      int32_t parsedValue = 0;
      const bool parse10 = reference.name == "parseInt" &&
          reference.prototypeDescriptor == "(Ljava/lang/String;)I" &&
          request.argumentWords.size() == 1;
      const bool parseRadix = reference.name == "parseInt" &&
          reference.prototypeDescriptor == "(Ljava/lang/String;I)I" &&
          request.argumentWords.size() == 2;
      const bool valueString = reference.name == "valueOf" &&
          reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/Integer;" &&
          request.argumentWords.size() == 1;
      const bool valueStringRadix = reference.name == "valueOf" &&
          reference.prototypeDescriptor == "(Ljava/lang/String;I)Ljava/lang/Integer;" &&
          request.argumentWords.size() == 2;
      if (parse10 || parseRadix || valueString || valueStringRadix) {
        const int32_t radix = (parseRadix || valueStringRadix)
            ? static_cast<int32_t>(request.argumentWords[1]) : 10;
        auto status = parseInteger(request.argumentWords[0], radix, parsedValue);
        if (!status) return status;
        if (parse10 || parseRadix) {
          result = {DexValueKind::Int32, static_cast<uint32_t>(parsedValue)};
          return core::Status::ok();
        }
        AndroidObjectHandle boxed = 0;
        status = boxInteger(parsedValue, boxed);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, boxed};
        return core::Status::ok();
      }
      if (reference.name == "valueOf" &&
          reference.prototypeDescriptor == "(I)Ljava/lang/Integer;" &&
          request.argumentWords.size() == 1) {
        AndroidObjectHandle boxed = 0;
        auto status = boxInteger(static_cast<int32_t>(request.argumentWords[0]), boxed);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, boxed};
        return core::Status::ok();
      }
      if (reference.name == "toString" &&
          (reference.prototypeDescriptor == "(I)Ljava/lang/String;" ||
           reference.prototypeDescriptor == "(II)Ljava/lang/String;")) {
        const size_t expected = reference.prototypeDescriptor == "(I)Ljava/lang/String;" ? 1u : 2u;
        if (request.argumentWords.size() != expected)
          return invalid("Integer.toString received the wrong argument count");
        int32_t radix = expected == 1u ? 10 : static_cast<int32_t>(request.argumentWords[1]);
        if (radix < 2 || radix > 36) radix = 10;
        char buffer[40]{};
        const int32_t value = static_cast<int32_t>(request.argumentWords[0]);
        const auto converted = std::to_chars(std::begin(buffer), std::end(buffer), value, radix);
        if (converted.ec != std::errc{}) return invalid("Integer.toString conversion failed");
        AndroidObjectHandle text = 0;
        auto status = internString(std::string(buffer, converted.ptr), text);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, text};
        return core::Status::ok();
      }
      handled = false;
      return core::Status::ok();
    }

    if (request.argumentWords.empty()) return invalid("Integer receiver is missing");
    auto *boxed = mutableObject(request.argumentWords[0]);
    if (boxed == nullptr) return invalid("Integer receiver is invalid");
    if (reference.name == "<init>" && reference.prototypeDescriptor == "(I)V" &&
        request.argumentWords.size() == 2) {
      boxed->kind = AndroidObjectKind::Integer;
      boxed->intValue = static_cast<int32_t>(request.argumentWords[1]);
      result.kind = DexValueKind::Void;
      return core::Status::ok();
    }
    if (boxed->kind != AndroidObjectKind::Integer)
      return invalid("Integer receiver is invalid for " + reference.name + reference.prototypeDescriptor);
    if (reference.name == "intValue" && reference.prototypeDescriptor == "()I") {
      result = {DexValueKind::Int32, static_cast<uint32_t>(boxed->intValue)};
      return core::Status::ok();
    }
    if (reference.name == "longValue" && reference.prototypeDescriptor == "()J") {
      result = {DexValueKind::Wide64, static_cast<uint64_t>(static_cast<int64_t>(boxed->intValue))};
      return core::Status::ok();
    }
    if ((reference.name == "byteValue" && reference.prototypeDescriptor == "()B") ||
        (reference.name == "shortValue" && reference.prototypeDescriptor == "()S")) {
      const int32_t value = reference.name == "byteValue"
          ? static_cast<int8_t>(boxed->intValue) : static_cast<int16_t>(boxed->intValue);
      result = {DexValueKind::Int32, static_cast<uint32_t>(value)};
      return core::Status::ok();
    }
    if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
      result = {DexValueKind::Int32, static_cast<uint32_t>(boxed->intValue)};
      return core::Status::ok();
    }
    if (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
        request.argumentWords.size() == 2) {
      const auto *other = object(request.argumentWords[1]);
      result = {DexValueKind::Int32,
                other != nullptr && other->kind == AndroidObjectKind::Integer &&
                        other->intValue == boxed->intValue ? 1u : 0u};
      return core::Status::ok();
    }
    if (reference.name == "compareTo" &&
        reference.prototypeDescriptor == "(Ljava/lang/Integer;)I" &&
        request.argumentWords.size() == 2) {
      const auto *other = object(request.argumentWords[1]);
      if (other == nullptr || other->kind != AndroidObjectKind::Integer)
        return invalid("Integer.compareTo requires Integer");
      result = {DexValueKind::Int32, boxed->intValue < other->intValue ? 0xffffffffu
                                   : (boxed->intValue > other->intValue ? 1u : 0u)};
      return core::Status::ok();
    }
    if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
      AndroidObjectHandle text = 0;
      auto status = internString(std::to_string(boxed->intValue), text);
      if (!status) return status;
      result = {DexValueKind::ObjectReference, text};
      return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
  }

  handled = false;
  return core::Status::ok();
}

} // namespace mosaic::android
