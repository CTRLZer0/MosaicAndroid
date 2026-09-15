#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kUri = "Landroid/net/Uri;";
constexpr std::string_view kBuilder = "Landroid/net/Uri$Builder;";

struct ParsedUri {
    bool hasScheme = false;
    bool hasAuthority = false;
    bool hasQuery = false;
    bool hasFragment = false;
    bool opaque = false;
    std::string scheme;
    std::string authority;
    std::string path;
    std::string query;
    std::string fragment;
    std::string schemeSpecificPart;
};

bool isScheme(std::string_view value) {
    if (value.empty() || !std::isalpha(static_cast<unsigned char>(value.front()))) return false;
    for (const unsigned char ch : value) {
        if (!std::isalnum(ch) && ch != '+' && ch != '-' && ch != '.') return false;
    }
    return true;
}

ParsedUri parseEncoded(std::string_view encoded) {
    ParsedUri out;
    std::string_view main = encoded;
    if (const auto hash = main.find('#'); hash != std::string_view::npos) {
        out.hasFragment = true;
        out.fragment.assign(main.substr(hash + 1));
        main = main.substr(0, hash);
    }

    std::string_view remainder = main;
    const auto colon = main.find(':');
    const auto firstSlashOrQuery = main.find_first_of("/?");
    if (colon != std::string_view::npos &&
        (firstSlashOrQuery == std::string_view::npos || colon < firstSlashOrQuery) &&
        isScheme(main.substr(0, colon))) {
        out.hasScheme = true;
        out.scheme.assign(main.substr(0, colon));
        remainder = main.substr(colon + 1);
        out.schemeSpecificPart.assign(remainder);
        if (!remainder.starts_with('/')) {
            out.opaque = true;
            return out;
        }
    } else {
        out.schemeSpecificPart.assign(main);
    }

    std::string_view hierarchical = remainder;
    if (hierarchical.starts_with("//")) {
        out.hasAuthority = true;
        hierarchical.remove_prefix(2);
        const auto authorityEnd = hierarchical.find_first_of("/?");
        if (authorityEnd == std::string_view::npos) {
            out.authority.assign(hierarchical);
            hierarchical = {};
        } else {
            out.authority.assign(hierarchical.substr(0, authorityEnd));
            hierarchical.remove_prefix(authorityEnd);
        }
    }
    if (const auto query = hierarchical.find('?'); query != std::string_view::npos) {
        out.path.assign(hierarchical.substr(0, query));
        out.hasQuery = true;
        out.query.assign(hierarchical.substr(query + 1));
    } else {
        out.path.assign(hierarchical);
    }
    return out;
}

std::string serializeEncoded(const ParsedUri& value) {
    std::string out;
    if (value.hasScheme) {
        out += value.scheme;
        out.push_back(':');
    }
    if (value.opaque) {
        out += value.schemeSpecificPart;
    } else {
        if (value.hasAuthority) {
            out += "//";
            out += value.authority;
        }
        out += value.path;
        if (value.hasQuery) {
            out.push_back('?');
            out += value.query;
        }
    }
    if (value.hasFragment) {
        out.push_back('#');
        out += value.fragment;
    }
    return out;
}

bool isUnreserved(unsigned char ch) {
    return std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.' || ch == '~';
}

std::string percentEncode(std::string_view value, std::string_view allow = {}) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size());
    for (const unsigned char ch : value) {
        if (isUnreserved(ch) || allow.find(static_cast<char>(ch)) != std::string_view::npos) {
            out.push_back(static_cast<char>(ch));
            continue;
        }
        out.push_back('%');
        out.push_back(kHex[(ch >> 4u) & 0x0fu]);
        out.push_back(kHex[ch & 0x0fu]);
    }
    return out;
}

int hexValue(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

std::string percentDecode(std::string_view value, bool plusAsSpace = false) {
    std::string out;
    out.reserve(value.size());
    for (size_t index = 0; index < value.size(); ++index) {
        const char ch = value[index];
        if (plusAsSpace && ch == '+') {
            out.push_back(' ');
            continue;
        }
        if (ch == '%' && index + 2 < value.size()) {
            const int hi = hexValue(value[index + 1]);
            const int lo = hexValue(value[index + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                index += 2;
                continue;
            }
        }
        out.push_back(ch);
    }
    return out;
}

std::vector<std::string> pathSegments(std::string_view encodedPath) {
    std::vector<std::string> segments;
    size_t start = 0;
    while (start <= encodedPath.size()) {
        const auto slash = encodedPath.find('/', start);
        const auto end = slash == std::string_view::npos ? encodedPath.size() : slash;
        if (end > start) segments.push_back(percentDecode(encodedPath.substr(start, end - start)));
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return segments;
}

struct QueryPair { std::string name; std::string value; };
std::vector<QueryPair> queryPairs(std::string_view encodedQuery) {
    std::vector<QueryPair> pairs;
    size_t start = 0;
    while (start <= encodedQuery.size()) {
        const auto amp = encodedQuery.find('&', start);
        const auto end = amp == std::string_view::npos ? encodedQuery.size() : amp;
        const auto part = encodedQuery.substr(start, end - start);
        const auto equal = part.find('=');
        const auto name = equal == std::string_view::npos ? part : part.substr(0, equal);
        const auto value = equal == std::string_view::npos ? std::string_view{} : part.substr(equal + 1);
        pairs.push_back({percentDecode(name, true), percentDecode(value, true)});
        if (amp == std::string_view::npos) break;
        start = amp + 1;
    }
    return pairs;
}

std::string decodedHost(std::string_view encodedAuthority) {
    std::string_view authority = encodedAuthority;
    if (const auto at = authority.rfind('@'); at != std::string_view::npos)
        authority.remove_prefix(at + 1);
    if (authority.starts_with('[')) {
        const auto end = authority.find(']');
        if (end != std::string_view::npos) return percentDecode(authority.substr(1, end - 1));
    }
    const auto colon = authority.rfind(':');
    if (colon != std::string_view::npos && authority.find(':') == colon)
        authority = authority.substr(0, colon);
    return percentDecode(authority);
}

int32_t parsedPort(std::string_view encodedAuthority) {
    std::string_view authority = encodedAuthority;
    if (const auto at = authority.rfind('@'); at != std::string_view::npos)
        authority.remove_prefix(at + 1);
    std::string_view port;
    if (authority.starts_with('[')) {
        const auto end = authority.find(']');
        if (end == std::string_view::npos || end + 1 >= authority.size() || authority[end + 1] != ':') return -1;
        port = authority.substr(end + 2);
    } else {
        const auto colon = authority.rfind(':');
        if (colon == std::string_view::npos || authority.find(':') != colon) return -1;
        port = authority.substr(colon + 1);
    }
    if (port.empty()) return -1;
    uint32_t value = 0;
    for (const unsigned char ch : port) {
        if (!std::isdigit(ch)) return -1;
        value = value * 10u + static_cast<uint32_t>(ch - '0');
        if (value > 65535u) return -1;
    }
    return static_cast<int32_t>(value);
}

int32_t javaStringHash(std::string_view utf8) {
    uint32_t hash = 0;
    size_t index = 0;
    auto mix = [&](uint16_t unit) { hash = hash * 31u + unit; };
    while (index < utf8.size()) {
        const auto lead = static_cast<unsigned char>(utf8[index++]);
        uint32_t cp = lead;
        unsigned continuation = 0;
        if ((lead & 0xe0u) == 0xc0u) { cp = lead & 0x1fu; continuation = 1; }
        else if ((lead & 0xf0u) == 0xe0u) { cp = lead & 0x0fu; continuation = 2; }
        else if ((lead & 0xf8u) == 0xf0u) { cp = lead & 0x07u; continuation = 3; }
        if (continuation != 0) {
            bool valid = index + continuation <= utf8.size();
            for (unsigned n = 0; valid && n < continuation; ++n) {
                const auto next = static_cast<unsigned char>(utf8[index + n]);
                if ((next & 0xc0u) != 0x80u) { valid = false; break; }
                cp = (cp << 6u) | (next & 0x3fu);
            }
            if (valid) index += continuation;
            else cp = 0xfffdu;
        }
        if (cp <= 0xffffu) mix(static_cast<uint16_t>(cp));
        else {
            cp -= 0x10000u;
            mix(static_cast<uint16_t>(0xd800u + (cp >> 10u)));
            mix(static_cast<uint16_t>(0xdc00u + (cp & 0x3ffu)));
        }
    }
    return static_cast<int32_t>(hash);
}

void normalizeBuilderPath(ParsedUri& value) {
    if (value.hasAuthority && !value.path.empty() && value.path.front() != '/')
        value.path.insert(value.path.begin(), '/');
}
}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidUriSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kUri && reference.classDescriptor != kBuilder)
        return core::Status::ok();

    auto readString = [&](AndroidObjectHandle handle, std::string& out, bool nullable = false) -> core::Status {
        if (handle == 0 && nullable) { out.clear(); return core::Status::ok(); }
        const auto* value = object(handle);
        if (value == nullptr || value->kind != AndroidObjectKind::String)
            return invalid("android.net.Uri requires String arguments");
        out = value->stringValue;
        return core::Status::ok();
    };
    auto allocateUri = [&](std::string encoded, AndroidObjectHandle& out) -> core::Status {
        auto status = allocateObject(kUri, out);
        if (!status) return status;
        auto* uri = mutableObject(out);
        if (uri == nullptr) return invalid("android.net.Uri allocation lost state");
        uri->stringValue = std::move(encoded);
        return core::Status::ok();
    };
    auto returnString = [&](std::string text, bool present = true) -> core::Status {
        result.kind = DexValueKind::ObjectReference;
        if (!present) { result.bits = 0; return core::Status::ok(); }
        AndroidObjectHandle value = 0;
        auto status = internString(std::move(text), value);
        if (!status) return status;
        result.bits = value;
        return core::Status::ok();
    };
    auto requireUri = [&](AndroidObjectHandle handle, const AndroidObjectInfo*& out) -> core::Status {
        out = object(handle);
        if (out == nullptr || out->classDescriptor != kUri)
            return invalid("android.net.Uri receiver is invalid");
        return core::Status::ok();
    };

    if (reference.classDescriptor == kUri) {
        if (reference.name == "parse" && reference.prototypeDescriptor == "(Ljava/lang/String;)Landroid/net/Uri;" &&
            request.argumentWords.size() == 1) {
            std::string encoded;
            auto status = readString(request.argumentWords[0], encoded);
            if (!status) return status;
            AndroidObjectHandle uri = 0;
            status = allocateUri(std::move(encoded), uri);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, uri}; handled = true; return core::Status::ok();
        }
        if ((reference.name == "encode" || reference.name == "decode") &&
            (reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/String;" ||
             reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;")) {
            if (request.argumentWords.empty() || request.argumentWords.size() > 2) return invalid("Uri encode/decode argument count is invalid");
            if (request.argumentWords[0] == 0) {
                result = {DexValueKind::ObjectReference, 0}; handled = true; return core::Status::ok();
            }
            std::string text;
            auto status = readString(request.argumentWords[0], text);
            if (!status) return status;
            if (reference.name == "decode") {
                status = returnString(percentDecode(text));
            } else {
                std::string allow;
                if (request.argumentWords.size() == 2 && request.argumentWords[1] != 0) {
                    status = readString(request.argumentWords[1], allow);
                    if (!status) return status;
                }
                status = returnString(percentEncode(text, allow));
            }
            if (!status) return status;
            handled = true; return core::Status::ok();
        }
        if (reference.name == "fromFile" && reference.prototypeDescriptor == "(Ljava/io/File;)Landroid/net/Uri;" &&
            request.argumentWords.size() == 1) {
            const auto* file = object(request.argumentWords[0]);
            if (file == nullptr || file->classDescriptor != "Ljava/io/File;") return invalid("Uri.fromFile requires java.io.File");
            std::filesystem::path path(file->stringValue);
            std::string guest = path.lexically_normal().generic_string();
            if (guest.empty() || guest.front() != '/') guest.insert(guest.begin(), '/');
            AndroidObjectHandle uri = 0;
            auto status = allocateUri("file://" + percentEncode(guest, "/"), uri);
            if (!status) return status;
            result = {DexValueKind::ObjectReference, uri}; handled = true; return core::Status::ok();
        }
        if (reference.name == "fromParts" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Landroid/net/Uri;" &&
            request.argumentWords.size() == 3) {
            std::string scheme, ssp, fragment;
            auto status = readString(request.argumentWords[0], scheme); if (!status) return status;
            status = readString(request.argumentWords[1], ssp); if (!status) return status;
            const bool hasFragment = request.argumentWords[2] != 0;
            if (hasFragment) { status = readString(request.argumentWords[2], fragment); if (!status) return status; }
            ParsedUri parsed; parsed.hasScheme = true; parsed.scheme = std::move(scheme); parsed.opaque = true;
            parsed.schemeSpecificPart = percentEncode(ssp, "!$&'()*+,;=:@/?");
            parsed.hasFragment = hasFragment; parsed.fragment = percentEncode(fragment, "!$&'()*+,;=:@/?");
            AndroidObjectHandle uri = 0; status = allocateUri(serializeEncoded(parsed), uri); if (!status) return status;
            result = {DexValueKind::ObjectReference, uri}; handled = true; return core::Status::ok();
        }
        if (reference.name == "withAppendedPath" &&
            reference.prototypeDescriptor == "(Landroid/net/Uri;Ljava/lang/String;)Landroid/net/Uri;" &&
            request.argumentWords.size() == 2) {
            const AndroidObjectInfo* base = nullptr;
            auto status = requireUri(request.argumentWords[0], base); if (!status) return status;
            std::string segment; status = readString(request.argumentWords[1], segment); if (!status) return status;
            ParsedUri parsed = parseEncoded(base->stringValue);
            parsed.opaque = false;
            if (parsed.path.empty() || parsed.path.back() != '/') parsed.path.push_back('/');
            parsed.path += percentEncode(segment);
            normalizeBuilderPath(parsed);
            AndroidObjectHandle uri = 0; status = allocateUri(serializeEncoded(parsed), uri); if (!status) return status;
            result = {DexValueKind::ObjectReference, uri}; handled = true; return core::Status::ok();
        }

        if (request.argumentWords.empty()) return core::Status::ok();
        const AndroidObjectInfo* uri = nullptr;
        auto status = requireUri(request.argumentWords[0], uri);
        if (!status) return status;
        const ParsedUri parsed = parseEncoded(uri->stringValue);

        if (reference.name == "toString" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            status = returnString(uri->stringValue); handled = true; return status;
        }
        if (reference.name == "hashCode" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(javaStringHash(uri->stringValue))}; handled = true; return core::Status::ok();
        }
        if (reference.name == "equals" && reference.prototypeDescriptor == "(Ljava/lang/Object;)Z" &&
            request.argumentWords.size() == 2) {
            const auto* other = object(request.argumentWords[1]);
            const bool equal = other != nullptr && other->classDescriptor == kUri && other->stringValue == uri->stringValue;
            result = {DexValueKind::Int32, equal ? 1u : 0u}; handled = true; return core::Status::ok();
        }
        if (reference.name == "getScheme" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            status = returnString(parsed.scheme, parsed.hasScheme); handled = true; return status;
        }
        if (reference.name == "getAuthority" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            status = returnString(percentDecode(parsed.authority), parsed.hasAuthority); handled = true; return status;
        }
        if (reference.name == "getHost" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            status = returnString(decodedHost(parsed.authority), parsed.hasAuthority); handled = true; return status;
        }
        if (reference.name == "getPort" && reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, static_cast<uint32_t>(parsed.hasAuthority ? parsedPort(parsed.authority) : -1)};
            handled = true; return core::Status::ok();
        }
        if (reference.name == "getEncodedPath" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            status = returnString(parsed.path, !parsed.opaque); handled = true; return status;
        }
        if (reference.name == "getPath" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            status = returnString(percentDecode(parsed.path), !parsed.opaque); handled = true; return status;
        }
        if (reference.name == "getLastPathSegment" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            const auto segments = pathSegments(parsed.path);
            status = segments.empty() ? returnString({}, false) : returnString(segments.back());
            handled = true; return status;
        }
        if (reference.name == "getSchemeSpecificPart" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            status = returnString(percentDecode(parsed.schemeSpecificPart)); handled = true; return status;
        }
        if (reference.name == "getQuery" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            status = returnString(percentDecode(parsed.query), parsed.hasQuery); handled = true; return status;
        }
        if (reference.name == "getFragment" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
            status = returnString(percentDecode(parsed.fragment), parsed.hasFragment); handled = true; return status;
        }
        if (reference.name == "getPathSegments" && reference.prototypeDescriptor == "()Ljava/util/List;") {
            AndroidObjectHandle listHandle = 0;
            status = allocateObject("Ljava/util/ArrayList;", listHandle); if (!status) return status;
            for (auto& segment : pathSegments(parsed.path)) {
                AndroidObjectHandle text = 0; status = internString(std::move(segment), text); if (!status) return status;
                auto* list = mutableObject(listHandle); if (list == nullptr) return invalid("Uri path segment list lost state");
                list->objectList.push_back(text);
            }
            result = {DexValueKind::ObjectReference, listHandle}; handled = true; return core::Status::ok();
        }
        if ((reference.name == "getQueryParameter" && reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/String;") ||
            (reference.name == "getQueryParameters" && reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/util/List;")) {
            if (request.argumentWords.size() != 2) return invalid("Uri query parameter method requires key");
            std::string key; status = readString(request.argumentWords[1], key); if (!status) return status;
            const auto pairs = parsed.hasQuery ? queryPairs(parsed.query) : std::vector<QueryPair>{};
            if (reference.name == "getQueryParameter") {
                const auto found = std::find_if(pairs.begin(), pairs.end(), [&](const auto& pair) { return pair.name == key; });
                status = found == pairs.end() ? returnString({}, false) : returnString(found->value);
                handled = true; return status;
            }
            AndroidObjectHandle listHandle = 0; status = allocateObject("Ljava/util/ArrayList;", listHandle); if (!status) return status;
            for (const auto& pair : pairs) {
                if (pair.name != key) continue;
                AndroidObjectHandle text = 0; status = internString(pair.value, text); if (!status) return status;
                auto* list = mutableObject(listHandle); if (list == nullptr) return invalid("Uri query parameter list lost state");
                list->objectList.push_back(text);
            }
            result = {DexValueKind::ObjectReference, listHandle}; handled = true; return core::Status::ok();
        }
        if (reference.name == "getQueryParameterNames" && reference.prototypeDescriptor == "()Ljava/util/Set;") {
            AndroidObjectHandle setHandle = 0; status = allocateObject("Ljava/util/LinkedHashSet;", setHandle); if (!status) return status;
            if (parsed.hasQuery) {
                for (const auto& pair : queryPairs(parsed.query)) {
                    auto* set = mutableObject(setHandle); if (set == nullptr) return invalid("Uri query parameter name set lost state");
                    bool exists = false;
                    for (const auto handle : set->objectList) {
                        const auto* value = object(handle);
                        if (value != nullptr && value->kind == AndroidObjectKind::String && value->stringValue == pair.name) { exists = true; break; }
                    }
                    if (exists) continue;
                    AndroidObjectHandle text = 0; status = internString(pair.name, text); if (!status) return status;
                    set = mutableObject(setHandle); if (set == nullptr) return invalid("Uri query parameter name set lost state");
                    set->objectList.push_back(text);
                }
            }
            result = {DexValueKind::ObjectReference, setHandle}; handled = true; return core::Status::ok();
        }
        if (reference.name == "buildUpon" && reference.prototypeDescriptor == "()Landroid/net/Uri$Builder;") {
            AndroidObjectHandle builder = 0; status = allocateObject(kBuilder, builder); if (!status) return status;
            auto* state = mutableObject(builder); if (state == nullptr) return invalid("Uri.Builder allocation lost state");
            state->stringValue = uri->stringValue;
            result = {DexValueKind::ObjectReference, builder}; handled = true; return core::Status::ok();
        }
        return core::Status::ok();
    }

    if (reference.name == "<init>" && reference.prototypeDescriptor == "()V" && request.argumentWords.size() == 1) {
        auto* builder = mutableObject(request.argumentWords[0]);
        if (builder == nullptr || builder->classDescriptor != kBuilder) return invalid("Uri.Builder constructor receiver is invalid");
        builder->stringValue.clear();
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (request.argumentWords.empty()) return core::Status::ok();
    auto* builder = mutableObject(request.argumentWords[0]);
    if (builder == nullptr || builder->classDescriptor != kBuilder) return invalid("Uri.Builder receiver is invalid");

    if (reference.name == "build" && reference.prototypeDescriptor == "()Landroid/net/Uri;") {
        const std::string encoded = builder->stringValue;
        AndroidObjectHandle uri = 0; auto status = allocateUri(encoded, uri); if (!status) return status;
        result = {DexValueKind::ObjectReference, uri}; handled = true; return core::Status::ok();
    }

    const bool oneString = request.argumentWords.size() == 2 &&
        (reference.prototypeDescriptor == "(Ljava/lang/String;)Landroid/net/Uri$Builder;");
    if (oneString) {
        ParsedUri parsed = parseEncoded(builder->stringValue);
        std::string value;
        const bool hasValue = request.argumentWords[1] != 0;
        auto status = readString(request.argumentWords[1], value, true); if (!status) return status;
        if (reference.name == "scheme") {
            parsed.hasScheme = hasValue; parsed.scheme = std::move(value); parsed.opaque = false;
        } else if (reference.name == "authority") {
            parsed.hasAuthority = hasValue; parsed.authority = hasValue ? percentEncode(value, "@[]:!$&'()*+,;=") : std::string{}; parsed.opaque = false;
            normalizeBuilderPath(parsed);
        } else if (reference.name == "path") {
            parsed.path = hasValue ? percentEncode(value, "/") : std::string{}; parsed.opaque = false; normalizeBuilderPath(parsed);
        } else if (reference.name == "encodedPath") {
            parsed.path = hasValue ? value : std::string{}; parsed.opaque = false; normalizeBuilderPath(parsed);
        } else if (reference.name == "query") {
            parsed.hasQuery = hasValue; parsed.query = hasValue ? percentEncode(value, "=&?/:+,$;") : std::string{}; parsed.opaque = false;
        } else if (reference.name == "fragment") {
            parsed.hasFragment = hasValue; parsed.fragment = hasValue ? percentEncode(value, "!$&'()*+,;=:@/?") : std::string{};
        } else if (reference.name == "appendPath" || reference.name == "appendEncodedPath") {
            if (!hasValue) return invalid("Uri.Builder appendPath requires non-null segment");
            parsed.opaque = false;
            if (parsed.path.empty() || parsed.path.back() != '/') parsed.path.push_back('/');
            std::string segment = reference.name == "appendPath" ? percentEncode(value) : value;
            while (!segment.empty() && segment.front() == '/') segment.erase(segment.begin());
            parsed.path += segment;
            normalizeBuilderPath(parsed);
        } else {
            return core::Status::ok();
        }
        builder = mutableObject(request.argumentWords[0]);
        if (builder == nullptr) return invalid("Uri.Builder lost state during mutation");
        builder->stringValue = serializeEncoded(parsed);
        result = {DexValueKind::ObjectReference, request.argumentWords[0]}; handled = true; return core::Status::ok();
    }

    if (reference.name == "appendQueryParameter" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;)Landroid/net/Uri$Builder;" &&
        request.argumentWords.size() == 3) {
        std::string key, value;
        auto status = readString(request.argumentWords[1], key); if (!status) return status;
        status = readString(request.argumentWords[2], value); if (!status) return status;
        ParsedUri parsed = parseEncoded(builder->stringValue);
        parsed.opaque = false;
        const std::string pair = percentEncode(key) + "=" + percentEncode(value);
        if (parsed.hasQuery && !parsed.query.empty()) parsed.query.push_back('&');
        parsed.hasQuery = true; parsed.query += pair;
        builder = mutableObject(request.argumentWords[0]);
        if (builder == nullptr) return invalid("Uri.Builder lost state during query mutation");
        builder->stringValue = serializeEncoded(parsed);
        result = {DexValueKind::ObjectReference, request.argumentWords[0]}; handled = true; return core::Status::ok();
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::readAndroidUriStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kUri) return core::Status::ok();
    if (reference.name == "EMPTY" && reference.typeDescriptor == kUri) {
        AndroidObjectHandle uri = 0;
        auto status = allocateObject(kUri, uri); if (!status) return status;
        auto* state = mutableObject(uri); if (state == nullptr) return invalid("Uri.EMPTY allocation lost state");
        state->stringValue.clear();
        out = {DexValueKind::ObjectReference, uri}; handled = true; return core::Status::ok();
    }
    if (reference.name == "CREATOR" && reference.typeDescriptor == "Landroid/os/Parcelable$Creator;") {
        AndroidObjectHandle creator = 0;
        auto status = allocateObject("Landroid/os/Parcelable$Creator;", creator); if (!status) return status;
        auto* state = mutableObject(creator); if (state == nullptr) return invalid("Uri.CREATOR allocation lost state");
        state->stringValue.assign(kUri);
        out = {DexValueKind::ObjectReference, creator}; handled = true; return core::Status::ok();
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
