/* MosaicAndroid execution: resources, layout inflation and View lookup. */
#include <mosaicandroid/resources/AndroidBinaryXml.h>
#include <mosaicandroid/resources/AndroidResourceTable.h>
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

std::string_view AndroidExecutionContext::contentViewText() const noexcept {
    if (contentViewHandle_ == 0) return {};
    std::vector<AndroidObjectHandle> pending{contentViewHandle_};
    while (!pending.empty()) {
        const AndroidObjectHandle handle = pending.back();
        pending.pop_back();
        const auto* current = object(handle);
        if (current == nullptr) continue;
        if (!current->textValue.empty()) return current->textValue;
        pending.insert(pending.end(), current->children.rbegin(), current->children.rend());
    }
    return {};
}

core::Status AndroidExecutionContext::inflateXmlNode(const AndroidBinaryXmlNode& node,
                                                     AndroidObjectHandle context,
                                                     AndroidObjectHandle& out) {
    out = 0;
    if (node.name == "include") {
        uint32_t layoutResource = 0;
        uint32_t overrideID = 0;
        for (const auto& attribute : node.attributes) {
            if (attribute.name == "layout" && attribute.dataType == 0x01u)
                layoutResource = attribute.data;
            if ((attribute.resourceID == 0x010100d0u || attribute.name == "id") &&
                (attribute.dataType == 0x01u || attribute.dataType == 0x10u ||
                 attribute.dataType == 0x11u))
                overrideID = attribute.data;
        }
        if (layoutResource == 0)
            return invalid("Android <include> element has no layout resource");
        auto status = inflateLayoutResource(layoutResource, context, out);
        if (!status) return status;
        if (overrideID != 0) {
            auto* included = mutableObject(out);
            if (included == nullptr) return invalid("Android included layout root is invalid");
            included->viewID = overrideID;
        }
        return core::Status::ok();
    }
    const std::string descriptor = layoutDescriptor(node.name);
    if (descriptor.empty()) return invalid("Android layout element has no class descriptor");
    auto status = allocateObject(descriptor, out);
    if (!status) return status;
    auto* info = mutableObject(out);
    if (info == nullptr) return core::Status::error(core::StatusCode::InternalError,
                                                    "Android layout allocation lost object handle");
    if (!isViewKind(info->kind)) info->kind = AndroidObjectKind::View;
    info->contextHandle = context;

    // XML inflation constructs application/AndroidX View classes, not merely
    // allocates them. Prefer the standard XML constructor (Context,AttributeSet)
    // and fall back to the common framework-compatible variants. AttributeSet
    // materialization is still pending, so a null AttributeSet is supplied;
    // Android constructors are required to tolerate it.
    const LoadedDex* constructorDex = nullptr;
    DexMethodDefinition constructor;
    struct ConstructorCandidate { std::string_view prototype; uint32_t words; };
    static constexpr ConstructorCandidate kConstructors[] = {
        {"(Landroid/content/Context;Landroid/util/AttributeSet;)V", 3},
        {"(Landroid/content/Context;)V", 2},
        {"(Landroid/content/Context;Landroid/util/AttributeSet;I)V", 4},
        {"(Landroid/content/Context;Landroid/util/AttributeSet;II)V", 5},
    };
    for (const auto& candidate : kConstructors) {
        auto constructorStatus = findAppMethod(descriptor, "<init>", candidate.prototype,
                                               constructorDex, constructor);
        if (!constructorStatus) {
            if (constructorStatus.code == core::StatusCode::NotFound) continue;
            return constructorStatus;
        }
        DexRegister incoming[5] = {out, context, 0, 0, 0};
        DexResult constructorResult;
        constructorStatus = executeDefinedMethodInternal(
            *constructorDex, constructor,
            std::span<const DexRegister>(incoming, candidate.words), 0, constructorResult);
        if (!constructorStatus) return constructorStatus;
        if (constructorResult.kind != DexValueKind::Void)
            return invalid("Android inflated View constructor returned non-void");
        break;
    }
    info = mutableObject(out);
    if (info == nullptr) return invalid("Android inflated View became invalid after construction");
    if (!isViewKind(info->kind)) info->kind = AndroidObjectKind::View;
    if (info->contextHandle == 0) info->contextHandle = context;
    for (const auto& attribute : node.attributes) {
        if (attribute.resourceID == 0x010100d0u || attribute.name == "id") {
            if (attribute.dataType == 0x01u || attribute.dataType == 0x10u ||
                attribute.dataType == 0x11u) info->viewID = attribute.data;
        } else if (attribute.name == "text") {
            if (attribute.dataType == 0x03u) {
                info->textValue = attribute.rawValue;
            } else if (attribute.dataType == 0x01u && resourceTable_ != nullptr) {
                std::string text;
                status = resourceTable_->resolveString(attribute.data, text);
                if (!status) return status;
                info->textValue = std::move(text);
            }
        }
    }
    for (const auto& childNode : node.children) {
        AndroidObjectHandle child = 0;
        status = inflateXmlNode(childNode, context, child);
        if (!status) return status;
        info = mutableObject(out);
        if (info == nullptr) return core::Status::error(core::StatusCode::InternalError,
                                                        "Android layout parent was invalidated");
        info->children.push_back(child);
    }
    return core::Status::ok();
}

core::Status AndroidExecutionContext::inflateLayoutResource(uint32_t resourceID,
                                                            AndroidObjectHandle context,
                                                            AndroidObjectHandle& rootOut) {
    rootOut = 0;
    if (resourceTable_ == nullptr) {
        return core::Status::error(core::StatusCode::NotFound,
                                   "Android application has no resources.arsc");
    }
    std::string member;
    auto status = resourceTable_->resolveFilePath(resourceID, member);
    if (!status) return status;
    std::shared_ptr<AndroidBinaryXmlDocument> document;
    status = AndroidBinaryXmlDocument::loadFromApk(config_.apkPath, member, document);
    if (!status) return status;
    if (document == nullptr || document->root() == nullptr) return invalid("Android layout resource has no root element");
    return inflateXmlNode(*document->root(), context, rootOut);
}

AndroidObjectHandle AndroidExecutionContext::findViewById(AndroidObjectHandle root,
                                                           uint32_t viewID) const noexcept {
    if (root == 0 || viewID == 0) return 0;
    std::vector<AndroidObjectHandle> pending{root};
    while (!pending.empty()) {
        const AndroidObjectHandle handle = pending.back();
        pending.pop_back();
        const auto* current = object(handle);
        if (current == nullptr) continue;
        if (current->viewID == viewID) return handle;
        pending.insert(pending.end(), current->children.rbegin(), current->children.rend());
    }
    return 0;
}

core::Status AndroidExecutionContext::formatStringResource(uint32_t resourceID,
                                                         AndroidObjectHandle arguments,
                                                         std::string& out) const {
    out.clear();
    if (resourceTable_ == nullptr) return invalid("Android resource table is unavailable");
    std::string format;
    auto status = resourceTable_->resolveString(resourceID, format);
    if (!status) return status;
    if (arguments == 0) {
        out = std::move(format);
        return core::Status::ok();
    }
    const auto* array = object(arguments);
    if (array == nullptr || array->kind != AndroidObjectKind::ObjectArray ||
        array->arrayDescriptor != "[Ljava/lang/Object;") {
        return invalid("Resources.getString formatting arguments are not Object[]");
    }

    size_t automaticIndex = 0;
    for (size_t cursor = 0; cursor < format.size();) {
        if (format[cursor] != '%') {
            out.push_back(format[cursor++]);
            continue;
        }
        if (cursor + 1 < format.size() && format[cursor + 1] == '%') {
            out.push_back('%');
            cursor += 2;
            continue;
        }
        ++cursor;
        size_t argumentIndex = automaticIndex;
        size_t number = 0;
        const size_t numberStart = cursor;
        while (cursor < format.size() && format[cursor] >= '0' && format[cursor] <= '9') {
            number = number * 10u + static_cast<size_t>(format[cursor] - '0');
            ++cursor;
        }
        if (cursor < format.size() && cursor > numberStart && format[cursor] == '$') {
            if (number == 0) return invalid("Android string format uses argument index zero");
            argumentIndex = number - 1u;
            ++cursor;
        } else if (cursor == numberStart) {
            ++automaticIndex;
        } else {
            return unsupported("Android string format width/flags are not implemented yet");
        }
        if (cursor >= format.size()) return invalid("Android string format specifier is truncated");
        const char conversion = format[cursor++];
        if (argumentIndex >= array->arrayElements.size())
            return invalid("Android string format argument index exceeds Object[]");
        const DexResult& slot = array->arrayElements[argumentIndex];
        if (slot.kind != DexValueKind::ObjectReference)
            return invalid("Android string format Object[] contains non-reference slot");
        const auto* value = object(static_cast<AndroidObjectHandle>(slot.bits));
        if (conversion == 's') {
            if (value == nullptr) out.append("null");
            else if (value->kind == AndroidObjectKind::String) out.append(value->stringValue);
            else if (value->kind == AndroidObjectKind::Integer) out.append(std::to_string(value->intValue));
            else return unsupported("Android %s formatting needs Object.toString support for this type");
        } else if (conversion == 'd') {
            if (value == nullptr || value->kind != AndroidObjectKind::Integer)
                return invalid("Android %d formatting requires boxed Integer");
            out.append(std::to_string(value->intValue));
        } else {
            return unsupported(std::string("Android string format conversion is not implemented: %") + conversion);
        }
    }
    return core::Status::ok();
}


}  // namespace mosaic::android
