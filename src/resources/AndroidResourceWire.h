/*
 * Mosaic — shared Android binary resource wire helpers.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * AOSP source of truth: frameworks/base/libs/androidfw/ResourceTypes.{h,cpp}.
 */
#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <mosaic/core/Status.h>

namespace mosaic::android::resource_wire {

inline uint16_t read16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) |
           (static_cast<uint16_t>(p[1]) << 8u);
}

inline uint32_t read32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

inline bool rangeWithin(size_t offset, size_t length, size_t total) noexcept {
    return offset <= total && length <= total - offset;
}

inline core::Status invalid(std::string message) {
    return core::Status::error(core::StatusCode::InvalidFormat, std::move(message));
}

inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7ffu) {
        out.push_back(static_cast<char>(0xc0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
    } else if (cp <= 0xffffu) {
        out.push_back(static_cast<char>(0xe0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
    } else {
        out.push_back(static_cast<char>(0xf0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
    }
}

class StringPool {
public:
    core::Status parse(std::span<const uint8_t> document, size_t chunkOffset) {
        reset();
        if (!rangeWithin(chunkOffset, 28, document.size())) {
            return invalid("Android resource string-pool header is truncated");
        }
        const uint8_t* chunk = document.data() + chunkOffset;
        if (read16(chunk) != 0x0001u) {
            return invalid("Android resource chunk is not a string pool");
        }
        const uint16_t headerSize = read16(chunk + 2);
        const uint32_t chunkSize = read32(chunk + 4);
        if (headerSize < 28 || chunkSize < headerSize ||
            !rangeWithin(chunkOffset, chunkSize, document.size())) {
            return invalid("Android resource string-pool bounds are invalid");
        }
        const uint32_t stringCount = read32(chunk + 8);
        const uint32_t styleCount = read32(chunk + 12);
        if (stringCount > 1'048'576u || styleCount > 1'048'576u) {
            return core::Status::error(core::StatusCode::ResourceExhausted,
                                       "Android resource string pool exceeds safety limit");
        }
        flags_ = read32(chunk + 16);
        stringsStart_ = read32(chunk + 20);
        const uint32_t stylesStart = read32(chunk + 24);
        const uint64_t indexBytes = static_cast<uint64_t>(stringCount + styleCount) * 4ull;
        if (indexBytes > std::numeric_limits<size_t>::max() ||
            indexBytes > chunkSize - headerSize ||
            stringsStart_ < headerSize + indexBytes || stringsStart_ > chunkSize) {
            return invalid("Android resource string-pool indexes are invalid");
        }
        stringsEnd_ = stylesStart == 0 ? chunkSize : stylesStart;
        if (stringsEnd_ < stringsStart_ || stringsEnd_ > chunkSize) {
            return invalid("Android resource string-pool data bounds are invalid");
        }
        chunk_ = document.subspan(chunkOffset, chunkSize);
        offsets_.reserve(stringCount);
        for (uint32_t index = 0; index < stringCount; ++index) {
            const uint32_t offset = read32(chunk + headerSize + static_cast<size_t>(index) * 4u);
            if (offset >= stringsEnd_ - stringsStart_) {
                reset();
                return invalid("Android resource string offset is outside pool");
            }
            offsets_.push_back(offset);
        }
        return core::Status::ok();
    }

    std::optional<std::string> get(uint32_t index) const {
        if (index >= offsets_.size()) return std::nullopt;
        const size_t start = static_cast<size_t>(stringsStart_) + offsets_[index];
        if (start >= stringsEnd_) return std::nullopt;
        return (flags_ & 0x00000100u) != 0 ? decodeUtf8(start) : decodeUtf16(start);
    }

    size_t size() const noexcept { return offsets_.size(); }

private:
    static std::optional<std::pair<uint32_t, size_t>> utf8Length(
        std::span<const uint8_t> bytes, size_t offset) {
        if (!rangeWithin(offset, 1, bytes.size())) return std::nullopt;
        const uint8_t first = bytes[offset];
        if ((first & 0x80u) == 0) return {{first, 1}};
        if (!rangeWithin(offset, 2, bytes.size())) return std::nullopt;
        return {{(static_cast<uint32_t>(first & 0x7fu) << 8u) | bytes[offset + 1], 2}};
    }

    static std::optional<std::pair<uint32_t, size_t>> utf16Length(
        std::span<const uint8_t> bytes, size_t offset) {
        if (!rangeWithin(offset, 2, bytes.size())) return std::nullopt;
        const uint16_t first = read16(bytes.data() + offset);
        if ((first & 0x8000u) == 0) return {{first, 2}};
        if (!rangeWithin(offset, 4, bytes.size())) return std::nullopt;
        return {{(static_cast<uint32_t>(first & 0x7fffu) << 16u) |
                 read16(bytes.data() + offset + 2), 4}};
    }

    std::optional<std::string> decodeUtf8(size_t start) const {
        const auto chars = utf8Length(chunk_, start);
        if (!chars) return std::nullopt;
        size_t cursor = start + chars->second;
        const auto bytes = utf8Length(chunk_, cursor);
        if (!bytes) return std::nullopt;
        cursor += bytes->second;
        if (!rangeWithin(cursor, static_cast<size_t>(bytes->first) + 1u, stringsEnd_) ||
            chunk_[cursor + bytes->first] != 0) {
            return std::nullopt;
        }
        return std::string(reinterpret_cast<const char*>(chunk_.data() + cursor), bytes->first);
    }

    std::optional<std::string> decodeUtf16(size_t start) const {
        const auto length = utf16Length(chunk_, start);
        if (!length) return std::nullopt;
        size_t cursor = start + length->second;
        const uint64_t byteLength = static_cast<uint64_t>(length->first) * 2ull;
        if (byteLength > std::numeric_limits<size_t>::max() ||
            !rangeWithin(cursor, static_cast<size_t>(byteLength) + 2u, stringsEnd_)) {
            return std::nullopt;
        }
        std::string result;
        result.reserve(length->first);
        for (uint32_t index = 0; index < length->first; ++index) {
            uint32_t cp = read16(chunk_.data() + cursor + static_cast<size_t>(index) * 2u);
            if (cp >= 0xd800u && cp <= 0xdbffu) {
                if (++index >= length->first) return std::nullopt;
                const uint32_t low = read16(chunk_.data() + cursor + static_cast<size_t>(index) * 2u);
                if (low < 0xdc00u || low > 0xdfffu) return std::nullopt;
                cp = 0x10000u + ((cp - 0xd800u) << 10u) + (low - 0xdc00u);
            } else if (cp >= 0xdc00u && cp <= 0xdfffu) {
                return std::nullopt;
            }
            appendUtf8(result, cp);
        }
        if (read16(chunk_.data() + cursor + static_cast<size_t>(length->first) * 2u) != 0) {
            return std::nullopt;
        }
        return result;
    }

    void reset() noexcept {
        chunk_ = {};
        offsets_.clear();
        flags_ = stringsStart_ = stringsEnd_ = 0;
    }

    std::span<const uint8_t> chunk_{};
    std::vector<uint32_t> offsets_;
    uint32_t flags_ = 0;
    uint32_t stringsStart_ = 0;
    uint32_t stringsEnd_ = 0;
};

}  // namespace mosaic::android::resource_wire
