/*
 * Mosaic — DEX class/method metadata resolver implementation.
 * Copyright (C) 2026 seregonwar and Mosaic contributors.
 * SPDX-License-Identifier: AGPL-3.0-only
 *
 * Module: parses fixed DEX metadata tables and encoded class_data with strict
 *         bounds/ULEB128 checks, exposing only the definitions needed by the
 *         Android semantic runtime.
 * AOSP references: platform/art/libdexfile/dex/dex_file.* and dex_file_types.h.
 * Changelog:
 * - 2026-08-31: resolve arbitrary method_idx identities through the shared metadata parser.
 * - 2026-08-31: constrain variable metadata to the DEX data section and validate cumulative indexes.
 * - 2026-08-31: initial class/prototype/method and multidex resolution.
 */
#include <mosaicandroid/dex/DexMetadata.h>
#include "DexMetadataInternal.h"

#include <mosaicandroid/package/ApkPackage.h>
#include <mosaicandroid/dex/DexFile.h>

#include <limits>
#include <string>
#include <utility>

namespace mosaic::android {
using namespace dex_metadata_detail;

core::Status makeDexTypeDescriptor(std::string_view javaName,
                                   std::string& out) {
    out.clear();
    if (javaName.empty()) return invalid("Android class name is empty");
    if (javaName.find('\0') != std::string_view::npos) {
        return invalid("Android class name contains NUL");
    }

    const auto primitive = [](char value) noexcept {
        constexpr std::string_view primitives = "VZBSCIJFD";
        return primitives.find(value) != std::string_view::npos;
    };
    if (javaName.size() == 1 && primitive(javaName.front())) {
        out.assign(javaName);
        return core::Status::ok();
    }
    if (javaName.front() == '[') {
        if (javaName.size() < 2) return invalid("DEX array descriptor is incomplete");
        out.assign(javaName);
        return core::Status::ok();
    }
    if (javaName.front() == 'L') {
        if (javaName.size() < 3 || javaName.back() != ';') {
            return invalid("DEX object descriptor is malformed");
        }
        out.assign(javaName);
        return core::Status::ok();
    }
    if (javaName.front() == '.' || javaName.front() == '/' ||
        javaName.back() == '.' || javaName.back() == '/' ||
        javaName.find(';') != std::string_view::npos ||
        javaName.find('[') != std::string_view::npos) {
        return invalid("Android binary class name is malformed");
    }

    out.reserve(javaName.size() + 2);
    out.push_back('L');
    char previous = 0;
    for (char character : javaName) {
        if ((character == '.' || character == '/') &&
            (previous == '.' || previous == '/')) {
            out.clear();
            return invalid("Android binary class name contains an empty segment");
        }
        out.push_back(character == '.' ? '/' : character);
        previous = character;
    }
    out.push_back(';');
    return core::Status::ok();
}

core::Status resolveDexMethodReference(std::span<const uint8_t> dex,
                                       uint32_t methodIndex,
                                       DexMethodReference& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    return methodReferenceValidated(dex, methodIndex, out);
}

core::Status resolveDexFieldReference(std::span<const uint8_t> dex,
                                      uint32_t fieldIndex,
                                      DexFieldReference& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    return fieldReferenceValidated(dex, fieldIndex, out);
}

core::Status findDexClassDefinition(std::span<const uint8_t> dex,
                                    std::string_view classDescriptor,
                                    DexClassDefinition& out) {
    out = {};
    DexFileInfo info;
    auto status = inspectDex(dex, info);
    if (!status) return status;
    if (classDescriptor.empty()) return invalid("DEX class descriptor lookup is empty");
    return classDefinitionValidated(dex, classDescriptor, out);
}

core::Status findDexDefinedMethodFromApk(const std::filesystem::path& apkPath,
                                         const std::vector<std::string>& dexEntries,
                                         std::string_view classDescriptor,
                                         std::string_view methodName,
                                         std::string_view prototypeDescriptor,
                                         DexApkMethodDefinition& out) {
    out = {};
    if (dexEntries.empty()) return invalid("multidex lookup received no DEX entries");

    for (const auto& entry : dexEntries) {
        std::vector<uint8_t> dex;
        auto status = readApkEntry(apkPath, entry, kMaximumDexBytes, dex);
        if (!status) return status;

        DexMethodDefinition method;
        status = findDexDefinedMethod(dex, classDescriptor, methodName,
                                      prototypeDescriptor, method);
        if (status) {
            out.dexEntryName = entry;
            out.method = std::move(method);
            return core::Status::ok();
        }
        if (status.code != core::StatusCode::NotFound) return status;
    }
    return notFound("method was not found in any APK DEX member");
}

}  // namespace mosaic::android
