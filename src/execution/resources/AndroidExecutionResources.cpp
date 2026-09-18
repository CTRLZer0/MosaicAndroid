/* MosaicAndroid execution: resources, layout inflation and View lookup. */
#include <mosaicandroid/resources/AndroidBinaryXml.h>
#include <mosaicandroid/resources/AndroidResourceTable.h>
#include <mosaicandroid/execution/AndroidExecution.h>
#include "../core/AndroidExecutionInternal.h"
#include "AndroidExecutionResourceValue.h"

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
    if (node.name == "include")
        return invalid("Android <include> requires parent-aware XML inflation");
    if (node.name == "merge")
        return invalid("Android <merge> requires parent-aware LayoutInflater inflation");
    // A bare layout tag is resolved the way AOSP resolves it: the first candidate package
    // that actually declares a View wins, so <ViewStub> becomes android.view.ViewStub while
    // <TextView> stays android.widget.TextView.
    const auto candidates = layoutTagCandidates(node.name);
    if (candidates.empty()) return invalid("Android layout element has no class candidate");
    std::string descriptor;
    for (const auto& candidate : candidates) {
        bool inflatable = false;
        auto candidateStatus = isInflatableViewType(candidate, inflatable);
        if (!candidateStatus) return candidateStatus;
        if (!inflatable) continue;
        descriptor = candidate;
        break;
    }
    if (descriptor.empty()) {
        std::string tried;
        for (const auto& candidate : candidates) {
            if (!tried.empty()) tried += ", ";
            tried += candidate;
        }
        return unsupported("Android layout element '" + node.name +
                           "' does not resolve to a View class (tried " + tried + ")");
    }
    auto status = allocateObject(descriptor, out);
    if (!status) return status;
    auto* info = mutableObject(out);
    if (info == nullptr) return core::Status::error(core::StatusCode::InternalError,
                                                    "Android layout allocation lost object handle");
    if (!isViewKind(info->kind)) info->kind = AndroidObjectKind::View;
    info->contextHandle = context;

    // XML inflation constructs application/AndroidX View classes, not merely
    // allocates them. Materialize the current binary-XML node as an AttributeSet
    // so AppCompat/Material constructors can consume their real XML attributes.
    AndroidObjectHandle attributeSet = 0;
    status = materializeXmlAttributeSet(node, attributeSet);
    if (!status) return status;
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
        DexRegister incoming[5] = {out, context, attributeSet, 0, 0};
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
    {
        auto attributeStatus = applyInflatedViewAttributes(out, node);
        if (!attributeStatus) return attributeStatus;
    }
    // A ViewStub is a placeholder: the platform constructs it GONE, and only inflate() makes
    // its content visible. Leaving it VISIBLE would let it swallow touches meant for the
    // fragment content that already occupies the same area.
    if (descriptor == "Landroid/view/ViewStub;") {
        auto* stub = mutableObject(out);
        if (stub == nullptr) return invalid("Android ViewStub became invalid after construction");
        stub->instanceFields["android.view.View:visibility"] = {DexValueKind::Int32, 8u};
        for (const auto& attribute : node.attributes) {
            if (attribute.name == "layout" && attribute.dataType == 0x01u) {
                stub->instanceFields["android.view.ViewStub:layoutResource"] =
                    {DexValueKind::Int32, attribute.data};
            } else if (attribute.name == "inflatedId" && attribute.dataType == 0x01u) {
                stub->instanceFields["android.view.ViewStub:inflatedId"] =
                    {DexValueKind::Int32, attribute.data};
            }
        }
    }
    for (const auto& childNode : node.children) {
        if (childNode.name == "include") {
            uint32_t layoutResource = 0;
            uint32_t overrideID = 0;
            bool includeOverridesLayout = false;
            for (const auto& attribute : childNode.attributes) {
                if (attribute.name == "layout" && attribute.dataType == 0x01u)
                    layoutResource = attribute.data;
                if ((attribute.resourceID == 0x010100d0u || attribute.name == "id") &&
                    (attribute.dataType == 0x01u || attribute.dataType == 0x10u ||
                     attribute.dataType == 0x11u))
                    overrideID = attribute.data;
                if (attribute.resourceID == 0x010100f4u || attribute.resourceID == 0x010100f5u ||
                    attribute.name == "layout_width" || attribute.name == "layout_height")
                    includeOverridesLayout = true;
            }
            if (layoutResource == 0)
                return invalid("Android <include> element has no layout resource");
            if (resourceTable_ == nullptr)
                return invalid("Android <include> requires resources.arsc");
            std::string includedMember;
            status = resourceTable_->resolveFilePath(layoutResource, includedMember);
            if (!status) return status;
            std::shared_ptr<AndroidBinaryXmlDocument> includedDocument;
            status = AndroidBinaryXmlDocument::loadFromApk(
                config_.apkPath, includedMember, includedDocument);
            if (!status) return status;
            if (includedDocument == nullptr || includedDocument->root() == nullptr)
                return invalid("Android included layout has no root element");
            const auto& includedRoot = *includedDocument->root();
            if (includedRoot.name == "merge") {
                for (const auto& mergedChildNode : includedRoot.children) {
                    AndroidObjectHandle mergedChild = 0;
                    status = inflateXmlNode(mergedChildNode, context, mergedChild);
                    if (!status) return status;
                    status = attachInflatedChild(out, mergedChild, mergedChildNode);
                    if (!status) return status;
                }
                continue;
            }
            AndroidObjectHandle included = 0;
            status = inflateXmlNode(includedRoot, context, included);
            if (!status) return status;
            if (overrideID != 0) {
                auto* includedInfo = mutableObject(included);
                if (includedInfo == nullptr) return invalid("Android included root became invalid");
                includedInfo->viewID = overrideID;
            }
            status = attachInflatedChild(out, included, includedRoot);
            if (!status) return status;
            if (includeOverridesLayout) {
                status = attachInflatedChild(out, included, childNode);
                if (!status) return status;
            }
            continue;
        }
        AndroidObjectHandle child = 0;
        status = inflateXmlNode(childNode, context, child);
        if (!status) return status;
        status = attachInflatedChild(out, child, childNode);
        if (!status) return status;
    }
    return core::Status::ok();
}

bool AndroidExecutionContext::resolveInflatedAttribute(uint8_t dataType, uint32_t data,
                                                       uint8_t& outType, uint32_t& outData) {
    AndroidResourceValue resolved;
    // "?attr/..." values arrive as TYPE_ATTRIBUTE and only mean something after a theme
    // lookup: actionBarSize, colorPrimary and every other themed dimension or color otherwise
    // collapses to the attribute id, which is why themed widgets measured as if they were
    // empty and the toolbar rendered as a thin text line.
    if (resourceTable_ == nullptr) return false;
    if (dataType == 0x02u && config_.themeResource != 0u) {
        AndroidResourceValue themed;
        if (!resourceTable_->resolveBagValue(config_.themeResource, data, themed)) return false;
        if (themed.dataType == 0x01u && themed.data != 0u) {
            if (!resourceTable_->resolveValue(themed.data, resolved)) return false;
        } else {
            resolved = themed;
        }
        outType = resolved.dataType;
        outData = resolved.data;
        return true;
    }
    if (dataType == 0x01u && data != 0u) {
        if (!resourceTable_->resolveValue(data, resolved)) return false;
        outType = resolved.dataType;
        outData = resolved.data;
        return true;
    }
    return false;
}

core::Status AndroidExecutionContext::attachInflatedChild(
    AndroidObjectHandle parent, AndroidObjectHandle child,
    const AndroidBinaryXmlNode& childNode) {
    auto* childInfo = mutableObject(child);
    if (childInfo == nullptr || !isViewKind(childInfo->kind))
        return invalid("Android inflated layout child is not a View");

    AndroidObjectHandle layoutParams = 0;
    auto status = ensureLayoutParamsForParent(parent, child, layoutParams);
    if (!status) return status;
    auto* params = mutableObject(layoutParams);
    if (params == nullptr) return invalid("Android inflated LayoutParams normalization lost state");

    auto readParamInt = [&](std::string_view keyName, int32_t fallback) -> int32_t {
        const auto found = params->instanceFields.find(std::string(keyName));
        return found == params->instanceFields.end()
            ? fallback : static_cast<int32_t>(found->second.bits);
    };
    int32_t width = readParamInt("Landroid/view/ViewGroup$LayoutParams;->width:I", -2);
    int32_t height = readParamInt("Landroid/view/ViewGroup$LayoutParams;->height:I", -2);
    int32_t leftMargin = readParamInt("Landroid/view/ViewGroup$MarginLayoutParams;->leftMargin:I", 0);
    int32_t topMargin = readParamInt("Landroid/view/ViewGroup$MarginLayoutParams;->topMargin:I", 0);
    int32_t rightMargin = readParamInt("Landroid/view/ViewGroup$MarginLayoutParams;->rightMargin:I", 0);
    int32_t bottomMargin = readParamInt("Landroid/view/ViewGroup$MarginLayoutParams;->bottomMargin:I", 0);
    int32_t marginStart = readParamInt("Landroid/view/ViewGroup$MarginLayoutParams;->marginStart:I", 0);
    int32_t marginEnd = readParamInt("Landroid/view/ViewGroup$MarginLayoutParams;->marginEnd:I", 0);
    int32_t frameGravity = readParamInt("Landroid/widget/FrameLayout$LayoutParams;->gravity:I", -1);

    auto dimensionValue = [&](const AndroidBinaryXmlAttribute& attribute, int32_t fallback) {
        if (attribute.dataType == 0x05u)
            return resource_detail::dimensionPixelSize(attribute.data, config_.profile);
        if (attribute.dataType == 0x10u || attribute.dataType == 0x11u)
            return static_cast<int32_t>(attribute.data);
        if (attribute.dataType == 0x01u || attribute.dataType == 0x02u) {
            uint8_t resolvedType = 0;
            uint32_t resolvedData = 0;
            if (resolveInflatedAttribute(attribute.dataType, attribute.data, resolvedType, resolvedData)) {
                if (resolvedType == 0x05u)
                    return resource_detail::dimensionPixelSize(resolvedData, config_.profile);
                return static_cast<int32_t>(resolvedData);
            }
        }
        if (attribute.rawValue == "match_parent" || attribute.rawValue == "fill_parent") return -1;
        if (attribute.rawValue == "wrap_content") return -2;
        return fallback;
    };
    auto gravityValue = [](const AndroidBinaryXmlAttribute& attribute, int32_t fallback) {
        if (attribute.dataType == 0x10u || attribute.dataType == 0x11u)
            return static_cast<int32_t>(attribute.data);
        int32_t value = 0;
        std::string_view remaining = attribute.rawValue;
        while (!remaining.empty()) {
            const size_t separator = remaining.find('|');
            const std::string_view token = remaining.substr(0, separator);
            if (token == "top") value |= 0x30;
            else if (token == "bottom") value |= 0x50;
            else if (token == "left") value |= 0x03;
            else if (token == "right") value |= 0x05;
            else if (token == "center_vertical") value |= 0x10;
            else if (token == "center_horizontal") value |= 0x01;
            else if (token == "center") value |= 0x11;
            else if (token == "fill_vertical") value |= 0x70;
            else if (token == "fill_horizontal") value |= 0x07;
            else if (token == "fill") value |= 0x77;
            else if (token == "start") value |= 0x00800003;
            else if (token == "end") value |= 0x00800005;
            if (separator == std::string_view::npos) break;
            remaining.remove_prefix(separator + 1);
        }
        return value == 0 ? fallback : value;
    };

    if (std::getenv("MOSAIC_INFLATE_TRACE") != nullptr) {
        std::fprintf(stderr, "mosaic inflate: %s attrs:", childNode.name.c_str());
        for (const auto& attribute : childNode.attributes)
            std::fprintf(stderr, " [%s=%s type=%u rid=0x%x]", attribute.name.c_str(),
                         attribute.rawValue.c_str(), attribute.dataType, attribute.resourceID);
        std::fprintf(stderr, "\n");
    }
    for (const auto& attribute : childNode.attributes) {
        const auto& name = attribute.name;
        if (attribute.resourceID == 0x010100f4u || name == "layout_width") {
            width = dimensionValue(attribute, width);
        } else if (attribute.resourceID == 0x010100f5u || name == "layout_height") {
            height = dimensionValue(attribute, height);
        } else if (name == "layout_margin") {
            const int32_t value = dimensionValue(attribute, 0);
            leftMargin = topMargin = rightMargin = bottomMargin = value;
        } else if (name == "layout_marginHorizontal") {
            leftMargin = rightMargin = dimensionValue(attribute, leftMargin);
        } else if (name == "layout_marginVertical") {
            topMargin = bottomMargin = dimensionValue(attribute, topMargin);
        } else if (name == "layout_marginLeft") {
            leftMargin = dimensionValue(attribute, leftMargin);
        } else if (name == "layout_marginTop") {
            topMargin = dimensionValue(attribute, topMargin);
        } else if (name == "layout_marginRight") {
            rightMargin = dimensionValue(attribute, rightMargin);
        } else if (name == "layout_marginBottom") {
            bottomMargin = dimensionValue(attribute, bottomMargin);
        } else if (name == "layout_marginStart") {
            marginStart = dimensionValue(attribute, marginStart);
        } else if (name == "layout_marginEnd") {
            marginEnd = dimensionValue(attribute, marginEnd);
        } else if (name == "layout_gravity") {
            frameGravity = gravityValue(attribute, frameGravity);
        }
    }
    params->instanceFields["Landroid/view/ViewGroup$LayoutParams;->width:I"] =
        {DexValueKind::Int32, static_cast<uint32_t>(width)};
    params->instanceFields["Landroid/view/ViewGroup$LayoutParams;->height:I"] =
        {DexValueKind::Int32, static_cast<uint32_t>(height)};
    params->instanceFields["Landroid/view/ViewGroup$MarginLayoutParams;->leftMargin:I"] =
        {DexValueKind::Int32, static_cast<uint32_t>(leftMargin)};
    params->instanceFields["Landroid/view/ViewGroup$MarginLayoutParams;->topMargin:I"] =
        {DexValueKind::Int32, static_cast<uint32_t>(topMargin)};
    params->instanceFields["Landroid/view/ViewGroup$MarginLayoutParams;->rightMargin:I"] =
        {DexValueKind::Int32, static_cast<uint32_t>(rightMargin)};
    params->instanceFields["Landroid/view/ViewGroup$MarginLayoutParams;->bottomMargin:I"] =
        {DexValueKind::Int32, static_cast<uint32_t>(bottomMargin)};
    params->instanceFields["Landroid/view/ViewGroup$MarginLayoutParams;->marginStart:I"] =
        {DexValueKind::Int32, static_cast<uint32_t>(marginStart)};
    params->instanceFields["Landroid/view/ViewGroup$MarginLayoutParams;->marginEnd:I"] =
        {DexValueKind::Int32, static_cast<uint32_t>(marginEnd)};
    if (params->classDescriptor == "Landroid/widget/FrameLayout$LayoutParams;")
        params->instanceFields["Landroid/widget/FrameLayout$LayoutParams;->gravity:I"] =
            {DexValueKind::Int32, static_cast<uint32_t>(frameGravity)};

    if (std::getenv("MOSAIC_INFLATE_TRACE") != nullptr) {
        std::fprintf(stderr, "mosaic attach: %s params=%s gravity=%d w=%d h=%d\n",
                     childNode.name.c_str(), params->classDescriptor.c_str(), frameGravity, width,
                     height);
    }
    auto* parentInfo = mutableObject(parent);
    if (parentInfo == nullptr || !isViewKind(parentInfo->kind))
        return invalid("Android inflated layout parent is invalid");
    if (std::find(parentInfo->children.begin(), parentInfo->children.end(), child) ==
        parentInfo->children.end())
        parentInfo->children.push_back(child);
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

core::Status AndroidExecutionContext::inflateLayoutResourceForParent(
    uint32_t resourceID, AndroidObjectHandle context, AndroidObjectHandle parent,
    bool attach, AndroidObjectHandle& rootOut) {
    rootOut = 0;
    if (resourceTable_ == nullptr)
        return core::Status::error(core::StatusCode::NotFound,
                                   "Android application has no resources.arsc");
    std::string member;
    auto status = resourceTable_->resolveFilePath(resourceID, member);
    if (!status) return status;
    std::shared_ptr<AndroidBinaryXmlDocument> document;
    status = AndroidBinaryXmlDocument::loadFromApk(config_.apkPath, member, document);
    if (!status) return status;
    if (document == nullptr || document->root() == nullptr)
        return invalid("Android layout resource has no root element");
    const auto& rootNode = *document->root();

    if (rootNode.name == "merge") {
        if (parent == 0 || !attach)
            return invalid("Android <merge> requires a non-null root and attachToRoot=true");
        for (const auto& childNode : rootNode.children) {
            AndroidObjectHandle child = 0;
            status = inflateXmlNode(childNode, context, child);
            if (!status) return status;
            status = attachInflatedChild(parent, child, childNode);
            if (!status) return status;
        }
        rootOut = parent;
        return core::Status::ok();
    }

    status = inflateXmlNode(rootNode, context, rootOut);
    if (!status) return status;
    if (attach && parent != 0) {
        status = attachInflatedChild(parent, rootOut, rootNode);
        if (!status) return status;
        rootOut = parent;
    }
    return core::Status::ok();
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



core::Status AndroidExecutionContext::applyInflatedViewAttributes(
    AndroidObjectHandle viewHandle, const AndroidBinaryXmlNode& node) {
    auto* view = mutableObject(viewHandle);
    if (view == nullptr || !isViewKind(view->kind))
        return invalid("Android inflated View attributes target is not a View");
    const std::string descriptor = view->classDescriptor;
    auto assignable = [&](std::string_view target) {
        bool value = false;
        const auto status = isDescriptorAssignableFrom(target, descriptor, value);
        return status && value;
    };
    const bool textView = assignable("Landroid/widget/TextView;");
    const bool linearLayout = assignable("Landroid/widget/LinearLayout;");
    const bool imageView = assignable("Landroid/widget/ImageView;");
    auto setInt = [&](std::string_view key, uint32_t value) {
        view->instanceFields[std::string(key)] = {DexValueKind::Int32, value};
    };
    auto setFloat = [&](std::string_view key, float value) {
        view->instanceFields[std::string(key)] = {DexValueKind::Int32, std::bit_cast<uint32_t>(value)};
    };
    auto setObject = [&](std::string_view key, AndroidObjectHandle handle) {
        view->instanceFields[std::string(key)] = {DexValueKind::ObjectReference, handle};
    };
    auto dimensionValue = [&](const AndroidBinaryXmlAttribute& attribute, int32_t fallback) {
        if (attribute.dataType == 0x05u)
            return resource_detail::dimensionPixelSize(attribute.data, config_.profile);
        if (attribute.dataType == 0x10u || attribute.dataType == 0x11u)
            return static_cast<int32_t>(attribute.data);
        if (attribute.dataType == 0x01u || attribute.dataType == 0x02u) {
            uint8_t resolvedType = 0;
            uint32_t resolvedData = 0;
            if (resolveInflatedAttribute(attribute.dataType, attribute.data, resolvedType, resolvedData)) {
                if (resolvedType == 0x05u)
                    return resource_detail::dimensionPixelSize(resolvedData, config_.profile);
                return static_cast<int32_t>(resolvedData);
            }
        }
        if (attribute.rawValue == "match_parent" || attribute.rawValue == "fill_parent") return -1;
        if (attribute.rawValue == "wrap_content") return -2;
        return fallback;
    };
    auto floatValue = [](const AndroidBinaryXmlAttribute& attribute, float fallback) {
        if (attribute.dataType == 0x04u) return std::bit_cast<float>(attribute.data);
        if (attribute.dataType == 0x05u) return static_cast<float>(attribute.data);
        return fallback;
    };
    auto boolValue = [](const AndroidBinaryXmlAttribute& attribute, bool fallback) {
        if (attribute.dataType == 0x10u || attribute.dataType == 0x11u) return attribute.data != 0;
        if (attribute.rawValue == "true") return true;
        if (attribute.rawValue == "false") return false;
        return fallback;
    };
    auto isColorType = [](uint8_t type) {
        return type == 0x1cu || type == 0x1du || type == 0x1eu || type == 0x1fu || type == 0x12u;
    };
    auto gravityValue = [](const AndroidBinaryXmlAttribute& attribute, int32_t fallback) {
        if (attribute.dataType == 0x10u || attribute.dataType == 0x11u)
            return static_cast<int32_t>(attribute.data);
        int32_t value = 0;
        std::string_view remaining = attribute.rawValue;
        while (!remaining.empty()) {
            const size_t separator = remaining.find('|');
            const std::string_view token = remaining.substr(0, separator);
            if (token == "top") value |= 0x30;
            else if (token == "bottom") value |= 0x50;
            else if (token == "left" || token == "start") value |= 0x03;
            else if (token == "right" || token == "end") value |= 0x05;
            else if (token == "center_vertical") value |= 0x10;
            else if (token == "center_horizontal") value |= 0x01;
            else if (token == "center") value |= 0x11;
            else if (token == "fill_vertical") value |= 0x70;
            else if (token == "fill_horizontal") value |= 0x07;
            else if (token == "fill") value |= 0x77;
            if (separator == std::string_view::npos) break;
            remaining.remove_prefix(separator + 1);
        }
        return value == 0 ? fallback : value;
    };
    auto textStyleValue = [](std::string_view tokens) {
        int32_t style = 0;
        std::string_view remaining = tokens;
        while (!remaining.empty()) {
            const size_t separator = remaining.find('|');
            const std::string_view token = remaining.substr(0, separator);
            if (token == "bold") style |= 1;
            else if (token == "italic") style |= 2;
            if (separator == std::string_view::npos) break;
            remaining.remove_prefix(separator + 1);
        }
        return style;
    };
    auto ellipsizeValue = [](std::string_view token) {
        if (token == "start") return 1u;
        if (token == "middle") return 2u;
        if (token == "end") return 3u;
        if (token == "marquee") return 4u;
        return 0u;
    };

    for (const auto& attribute : node.attributes) {
        const std::string_view name = attribute.name;
        if (name.empty()) continue;
        // View-level geometry and state, stored under the same keys the Java accessors use so
        // XML-configured and programmatically-configured widgets observe identical state.
        if (name == "orientation" && linearLayout) {
            const bool horizontal = attribute.rawValue == "horizontal" ||
                                    (attribute.dataType == 0x10u && attribute.data == 0u);
            setInt("android.widget.LinearLayout:orientation", horizontal ? 0u : 1u);
            continue;
        }
        if (name == "gravity") {
            if (textView) setInt("android.widget.TextView:gravity",
                                 static_cast<uint32_t>(gravityValue(attribute, 0x00800033)));
            else setInt("android.view.View:gravity",
                        static_cast<uint32_t>(gravityValue(attribute, 0)));
            continue;
        }
        if (name == "padding") {
            const int32_t value = dimensionValue(attribute, 0);
            setInt("android.view.View:paddingLeft", static_cast<uint32_t>(value));
            setInt("android.view.View:paddingTop", static_cast<uint32_t>(value));
            setInt("android.view.View:paddingRight", static_cast<uint32_t>(value));
            setInt("android.view.View:paddingBottom", static_cast<uint32_t>(value));
            continue;
        }
        if (name == "paddingLeft" || name == "paddingStart") {
            setInt("android.view.View:paddingLeft", static_cast<uint32_t>(dimensionValue(attribute, 0)));
            continue;
        }
        if (name == "paddingRight" || name == "paddingEnd") {
            setInt("android.view.View:paddingRight", static_cast<uint32_t>(dimensionValue(attribute, 0)));
            continue;
        }
        if (name == "paddingTop") {
            setInt("android.view.View:paddingTop", static_cast<uint32_t>(dimensionValue(attribute, 0)));
            continue;
        }
        if (name == "paddingBottom") {
            setInt("android.view.View:paddingBottom", static_cast<uint32_t>(dimensionValue(attribute, 0)));
            continue;
        }
        if (name == "visibility") {
            int32_t visibility = 0;
            if (attribute.rawValue == "gone") visibility = 8;
            else if (attribute.rawValue == "invisible") visibility = 4;
            else if (attribute.dataType == 0x10u) visibility = static_cast<int32_t>(attribute.data);
            setInt("android.view.View:visibility", static_cast<uint32_t>(visibility));
            view->instanceFields.erase("android.view.View:drawableState");
            continue;
        }
        const std::pair<std::string_view, std::string_view> flags[] = {
            {"enabled", "enabled"}, {"clickable", "clickable"}, {"focusable", "focusable"},
            {"focusableInTouchMode", "focusableInTouchMode"}, {"longClickable", "longClickable"},
            {"selected", "selected"}, {"activated", "activated"}, {"saveEnabled", "saveEnabled"},
            {"fitsSystemWindows", "fitsSystemWindows"}, {"clipToPadding", "clipToPadding"},
        };
        bool flagHandled = false;
        for (const auto& [attributeName, key] : flags) {
            if (name != attributeName) continue;
            setInt(std::string("android.view.View:") + std::string(key),
                   boolValue(attribute, true) ? 1u : 0u);
            view->instanceFields.erase("android.view.View:drawableState");
            flagHandled = true;
            break;
        }
        if (flagHandled) continue;
        const std::pair<std::string_view, std::string_view> floats[] = {
            {"alpha", "alpha"}, {"rotation", "rotation"}, {"rotationX", "rotationX"},
            {"rotationY", "rotationY"}, {"scaleX", "scaleX"}, {"scaleY", "scaleY"},
            {"translationX", "translationX"}, {"translationY", "translationY"},
            {"translationZ", "translationZ"}, {"elevation", "elevation"},
        };
        bool floatHandled = false;
        for (const auto& [attributeName, key] : floats) {
            if (name != attributeName) continue;
            setFloat(std::string("android.view.View:") + std::string(key),
                     floatValue(attribute, key == "scaleX" || key == "scaleY" || key == "alpha" ? 1.0f : 0.0f));
            floatHandled = true;
            break;
        }
        if (floatHandled) continue;
        if (name == "minWidth" || name == "minimumWidth") {
            setInt("android.view.View:minWidth", static_cast<uint32_t>(dimensionValue(attribute, 0)));
            continue;
        }
        if (name == "minHeight" || name == "minimumHeight") {
            setInt("android.view.View:minHeight", static_cast<uint32_t>(dimensionValue(attribute, 0)));
            continue;
        }
        if (name == "contentDescription") {
            AndroidObjectHandle text = 0;
            if (attribute.dataType == 0x03u) {
                auto status = internString(attribute.rawValue, text);
                if (!status) return status;
            } else if (attribute.dataType == 0x01u && resourceTable_ != nullptr) {
                std::string resolved;
                if (resourceTable_->resolveString(attribute.data, resolved)) {
                    auto status = internString(std::move(resolved), text);
                    if (!status) return status;
                }
            }
            setObject("generated:Landroid/view/View;:contentDescription", text);
            continue;
        }
        if (name == "background") {
            // Colors and references (including ?attr/... from the theme) both end up as a
            // drawable on the view, which is what the presenter paints.
            uint8_t resolvedType = 0;
            uint32_t resolvedData = 0;
            const bool themed =
                resolveInflatedAttribute(attribute.dataType, attribute.data, resolvedType, resolvedData);
            const uint8_t dataType = themed ? resolvedType : attribute.dataType;
            const uint32_t data = themed ? resolvedData : attribute.data;
            if (isColorType(dataType)) {
                AndroidObjectHandle drawable = 0;
                auto status = allocateObject("Landroid/graphics/drawable/ColorDrawable;", drawable);
                if (!status) return status;
                auto* color = mutableObject(drawable);
                if (color == nullptr) return invalid("Inflated background lost drawable state");
                color->intValue = static_cast<int32_t>(data);
                color->instanceFields["android.graphics.drawable.Drawable:color"] =
                    {DexValueKind::Int32, data};
                setObject("android.view.View:background", drawable);
            } else if (themed || attribute.dataType == 0x01u) {
                AndroidObjectHandle drawable = 0;
                auto status = materializeDrawable(data, drawable);
                if (!status && status.code == core::StatusCode::NotFound) {
                    unappliedViewAttributes_.insert(std::string("background:") +
                                                    std::to_string(data));
                    continue;
                }
                if (!status) return status;
                setObject("android.view.View:background", drawable);
            }
            continue;
        }
        // AppCompat and Material widgets declare their icon with app:srcCompat or android:src
        // even when they are not ImageViews (FloatingActionButton, MaterialButton), and the
        // presenter renders whichever icon field the widget carries.
        if ((name == "src" && imageView) || name == "srcCompat" || name == "icon") {
            uint8_t resolvedType = 0;
            uint32_t resolvedData = 0;
            const bool themed =
                resolveInflatedAttribute(attribute.dataType, attribute.data, resolvedType, resolvedData);
            AndroidObjectHandle drawable = 0;
            auto status = materializeDrawable(themed ? resolvedData : attribute.data, drawable);
            if (!status && status.code == core::StatusCode::NotFound) {
                unappliedViewAttributes_.insert(std::string("src:") +
                                                std::to_string(attribute.data));
                continue;
            }
            if (!status) return status;
            setObject("generated:Landroid/widget/ImageView;:drawable", drawable);
            continue;
        }
        if (name == "scaleType" && imageView) {
            setInt("android.widget.ImageView:scaleType",
                   static_cast<uint32_t>(attribute.dataType == 0x10u ? attribute.data : 0u));
            continue;
        }
        if (name == "textSize" && textView) {
            const int32_t pixels = dimensionValue(attribute, 16);
            setInt("android.widget.TextView:textSizePx", static_cast<uint32_t>(pixels));
            continue;
        }
        if (name == "textColor" && textView) {
            uint8_t resolvedType = 0;
            uint32_t resolvedData = 0;
            const bool themed =
                resolveInflatedAttribute(attribute.dataType, attribute.data, resolvedType, resolvedData);
            setInt("android.widget.TextView:textColor",
                   themed ? resolvedData
                          : (isColorType(attribute.dataType) ? attribute.data
                                                             : static_cast<uint32_t>(attribute.data)));
            continue;
        }
        if (name == "textColorHint" && textView) {
            setInt("android.widget.TextView:textColorHint", attribute.data);
            continue;
        }
        if (name == "hint" && textView) {
            if (attribute.dataType == 0x03u) {
                AndroidObjectHandle text = 0;
                auto status = internString(attribute.rawValue, text);
                if (!status) return status;
                setObject("android.widget.TextView:hint", text);
            } else if (attribute.dataType == 0x01u && resourceTable_ != nullptr) {
                std::string resolved;
                if (resourceTable_->resolveString(attribute.data, resolved)) {
                    AndroidObjectHandle text = 0;
                    auto status = internString(std::move(resolved), text);
                    if (!status) return status;
                    setObject("android.widget.TextView:hint", text);
                }
            }
            continue;
        }
        if (name == "maxLines" && textView) {
            setInt("android.widget.TextView:maxLines", attribute.data);
            continue;
        }
        if (name == "singleLine" && textView) {
            if (boolValue(attribute, false)) {
                setInt("android.widget.TextView:maxLines", 1u);
                setInt("android.widget.TextView:horizontallyScrolling", 1u);
            }
            continue;
        }
        if (name == "ellipsize" && textView) {
            setInt("android.widget.TextView:ellipsize", ellipsizeValue(attribute.rawValue));
            continue;
        }
        if ((name == "inputType" || name == "rawInputType") && textView) {
            setInt("android.widget.TextView:inputType",
                   static_cast<uint32_t>(attribute.dataType == 0x10u || attribute.dataType == 0x11u
                                             ? attribute.data
                                             : attribute.data));
            setInt("android.widget.TextView:rawInputType", attribute.data);
            continue;
        }
        if (name == "imeOptions" && textView) {
            setInt("android.widget.TextView:imeOptions", attribute.data);
            continue;
        }
        if (name == "textStyle" && textView) {
            setInt("android.widget.TextView:textStyle",
                   static_cast<uint32_t>(textStyleValue(attribute.rawValue)));
            continue;
        }
        if (name == "lineSpacingExtra" && textView) {
            setFloat("android.widget.TextView:lineSpacingExtra",
                     floatValue(attribute, 0.0f));
            continue;
        }
        if (name == "lineSpacingMultiplier" && textView) {
            setFloat("android.widget.TextView:lineSpacingMultiplier",
                     floatValue(attribute, 1.0f));
            continue;
        }
        if (name == "letterSpacing" && textView) {
            setFloat("android.widget.TextView:letterSpacing", floatValue(attribute, 0.0f));
            continue;
        }
        if (name == "text" || name == "id" || name == "layout_width" || name == "layout_height" ||
            name.starts_with("layout_"))
            continue;  // handled by the child attach step or the node loop
        unappliedViewAttributes_.insert(binaryClassName(descriptor) + "#attr:" +
                                        std::string(name));
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
