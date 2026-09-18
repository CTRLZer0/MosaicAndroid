#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/resources/AndroidBinaryXml.h>
#include <mosaicandroid/resources/AndroidResourceTable.h>
#include "../../../../core/AndroidExecutionInternal.h"

#include <charconv>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kParser = "Landroid/content/res/XmlResourceParser;";
constexpr std::string_view kPullParser = "Lorg/xmlpull/v1/XmlPullParser;";
constexpr std::string_view kAttributeSet = "Landroid/util/AttributeSet;";
constexpr int32_t kStartDocument = 0;
constexpr int32_t kEndDocument = 1;
constexpr int32_t kStartTag = 2;
constexpr int32_t kEndTag = 3;

const AndroidObjectInfo* currentEvent(const AndroidExecutionContext& context, const AndroidObjectInfo& parser) {
    if (parser.iteratorIndex >= parser.objectList.size()) return nullptr;
    return context.object(parser.objectList[parser.iteratorIndex]);
}
const AndroidObjectInfo* currentNode(const AndroidExecutionContext& context, const AndroidObjectInfo& parser) {
    auto* event = currentEvent(context, parser);
    if (event == nullptr || event->relatedHandle == 0) return nullptr;
    return context.object(event->relatedHandle);
}
const AndroidObjectInfo* attributeAt(const AndroidExecutionContext& context,
                                     const AndroidObjectInfo* node, uint32_t index) {
    if (node == nullptr || index >= node->objectList.size()) return nullptr;
    return context.object(node->objectList[index]);
}
}

core::Status AndroidExecutionContext::materializeXmlAttributeSet(
    const AndroidBinaryXmlNode& source, AndroidObjectHandle& out) {
    out = 0;
    AndroidObjectHandle parserHandle = 0;
    auto status = allocateObject(kParser, parserHandle);
    if (!status) return status;
    auto* parser = mutableObject(parserHandle);
    if (parser == nullptr) return invalid("AttributeSet parser allocation lost state");
    parser->iteratorIndex = 0;

    AndroidObjectHandle nodeHandle = 0;
    status = allocateObject("Lmosaic/internal/XmlNode;", nodeHandle);
    if (!status) return status;
    auto* node = mutableObject(nodeHandle);
    if (node == nullptr) return invalid("AttributeSet XML node allocation lost state");
    node->stringValue = source.name;
    for (const auto& sourceAttribute : source.attributes) {
        AndroidObjectHandle attributeHandle = 0;
        status = allocateObject("Lmosaic/internal/XmlAttribute;", attributeHandle);
        if (!status) return status;
        auto* attribute = mutableObject(attributeHandle);
        if (attribute == nullptr) return invalid("AttributeSet XML attribute allocation lost state");
        attribute->stringValue = sourceAttribute.name;
        attribute->textValue = sourceAttribute.rawValue;
        attribute->viewID = sourceAttribute.resourceID;
        attribute->intValue = sourceAttribute.dataType;
        attribute->longValue = sourceAttribute.data;
        node = mutableObject(nodeHandle);
        if (node == nullptr) return invalid("AttributeSet XML node became invalid");
        node->objectList.push_back(attributeHandle);
    }

    AndroidObjectHandle eventHandle = 0;
    status = allocateObject("Lmosaic/internal/XmlEvent;", eventHandle);
    if (!status) return status;
    auto* event = mutableObject(eventHandle);
    if (event == nullptr) return invalid("AttributeSet XML event allocation lost state");
    event->intValue = kStartTag;
    event->longValue = 1;
    event->relatedHandle = nodeHandle;
    parser = mutableObject(parserHandle);
    if (parser == nullptr) return invalid("AttributeSet parser became invalid");
    parser->objectList.push_back(eventHandle);
    out = parserHandle;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::materializeXmlResourceParser(
    uint32_t resourceID, AndroidObjectHandle& out) {
    out = 0;
    if (resourceTable_ == nullptr)
        return core::Status::error(core::StatusCode::NotFound,
                                   "Resources.getXml has no resources table");
    std::string path;
    auto status = resourceTable_->resolveFilePath(resourceID, path);
    if (!status) return status;
    std::shared_ptr<AndroidBinaryXmlDocument> document;
    status = AndroidBinaryXmlDocument::loadFromApk(config_.apkPath, path, document);
    if (!status) return status;
    if (document == nullptr || document->root() == nullptr)
        return invalid("Resources.getXml parsed document has no root element");

    AndroidObjectHandle parserHandle = 0;
    status = allocateObject(kParser, parserHandle);
    if (!status) return status;
    auto* parser = mutableObject(parserHandle);
    if (parser == nullptr) return invalid("XmlResourceParser allocation lost state");
    parser->intValue = static_cast<int32_t>(resourceID);
    parser->textValue = path;
    parser->iteratorIndex = 0;

    auto makeEvent = [&](int32_t type, uint32_t depth, AndroidObjectHandle node,
                         AndroidObjectHandle& eventOut) -> core::Status {
        auto eventStatus = allocateObject("Lmosaic/internal/XmlEvent;", eventOut);
        if (!eventStatus) return eventStatus;
        auto* event = mutableObject(eventOut);
        if (event == nullptr) return invalid("XML event allocation lost state");
        event->intValue = type;
        event->longValue = depth;
        event->relatedHandle = node;
        return core::Status::ok();
    };

    AndroidObjectHandle event = 0;
    status = makeEvent(kStartDocument, 0, 0, event);
    if (!status) return status;
    parser = mutableObject(parserHandle);
    parser->objectList.push_back(event);

    std::function<core::Status(const AndroidBinaryXmlNode&, uint32_t)> emitNode;
    emitNode = [&](const AndroidBinaryXmlNode& source, uint32_t depth) -> core::Status {
        AndroidObjectHandle nodeHandle = 0;
        auto nodeStatus = allocateObject("Lmosaic/internal/XmlNode;", nodeHandle);
        if (!nodeStatus) return nodeStatus;
        auto* node = mutableObject(nodeHandle);
        if (node == nullptr) return invalid("XML node allocation lost state");
        node->stringValue = source.name;
        for (const auto& sourceAttribute : source.attributes) {
            AndroidObjectHandle attributeHandle = 0;
            nodeStatus = allocateObject("Lmosaic/internal/XmlAttribute;", attributeHandle);
            if (!nodeStatus) return nodeStatus;
            auto* attribute = mutableObject(attributeHandle);
            if (attribute == nullptr) return invalid("XML attribute allocation lost state");
            attribute->stringValue = sourceAttribute.name;
            attribute->textValue = sourceAttribute.rawValue;
            attribute->viewID = sourceAttribute.resourceID;
            attribute->intValue = sourceAttribute.dataType;
            attribute->longValue = sourceAttribute.data;
            node = mutableObject(nodeHandle);
            if (node == nullptr) return invalid("XML node became invalid while adding attribute");
            node->objectList.push_back(attributeHandle);
        }
        AndroidObjectHandle startEvent = 0;
        nodeStatus = makeEvent(kStartTag, depth, nodeHandle, startEvent);
        if (!nodeStatus) return nodeStatus;
        parser = mutableObject(parserHandle);
        if (parser == nullptr) return invalid("XmlResourceParser became invalid while adding event");
        parser->objectList.push_back(startEvent);
        for (const auto& child : source.children) {
            nodeStatus = emitNode(child, depth + 1);
            if (!nodeStatus) return nodeStatus;
        }
        AndroidObjectHandle endEvent = 0;
        nodeStatus = makeEvent(kEndTag, depth, nodeHandle, endEvent);
        if (!nodeStatus) return nodeStatus;
        parser = mutableObject(parserHandle);
        if (parser == nullptr) return invalid("XmlResourceParser became invalid while ending node");
        parser->objectList.push_back(endEvent);
        return core::Status::ok();
    };
    status = emitNode(*document->root(), 1);
    if (!status) return status;
    AndroidObjectHandle endDocument = 0;
    status = makeEvent(kEndDocument, 0, 0, endDocument);
    if (!status) return status;
    parser = mutableObject(parserHandle);
    if (parser == nullptr) return invalid("XmlResourceParser became invalid at end document");
    parser->objectList.push_back(endDocument);
    out = parserHandle;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::dispatchAndroidXmlSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor == "Landroid/util/Xml;" &&
        reference.name == "asAttributeSet" &&
        reference.prototypeDescriptor ==
            "(Lorg/xmlpull/v1/XmlPullParser;)Landroid/util/AttributeSet;" &&
        request.argumentWords.size() == 1) {
        const auto* parser = object(request.argumentWords[0]);
        if (parser == nullptr || parser->classDescriptor != kParser)
            return invalid("Xml.asAttributeSet requires an XmlResourceParser");
        result = {DexValueKind::ObjectReference, request.argumentWords[0]};
        handled = true;
        return core::Status::ok();
    }
    const bool parserApi = reference.classDescriptor == kParser ||
                           reference.classDescriptor == kPullParser ||
                           reference.classDescriptor == kAttributeSet;
    if (!parserApi || request.argumentWords.empty()) return core::Status::ok();
    auto* parser = mutableObject(request.argumentWords[0]);
    if (parser == nullptr || parser->classDescriptor != kParser) return core::Status::ok();
    handled = true;
    auto* event = currentEvent(*this, *parser);
    const auto* node = currentNode(*this, *parser);

    if (reference.name == "close" && reference.prototypeDescriptor == "()V") {
        result.kind = DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name == "getEventType" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, event == nullptr ? static_cast<uint32_t>(kEndDocument)
                                                        : static_cast<uint32_t>(event->intValue)};
        return core::Status::ok();
    }
    if (reference.name == "next" && reference.prototypeDescriptor == "()I") {
        if (parser->iteratorIndex + 1 < parser->objectList.size()) ++parser->iteratorIndex;
        event = currentEvent(*this, *parser);
        result = {DexValueKind::Int32, event == nullptr ? static_cast<uint32_t>(kEndDocument)
                                                        : static_cast<uint32_t>(event->intValue)};
        return core::Status::ok();
    }
    if (reference.name == "getDepth" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, event == nullptr ? 0u : static_cast<uint32_t>(event->longValue)};
        return core::Status::ok();
    }
    if (reference.name == "getLineNumber" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, 0}; return core::Status::ok();
    }
    if (reference.name == "getName" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        AndroidObjectHandle value = 0;
        if (node != nullptr) {
            auto status = internString(node->stringValue, value); if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, value}; return core::Status::ok();
    }
    if (reference.name == "isEmptyElementTag" && reference.prototypeDescriptor == "()Z") {
        result = {DexValueKind::Int32, 0}; return core::Status::ok();
    }
    if (reference.name == "getAttributeCount" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, node == nullptr ? 0u : static_cast<uint32_t>(node->objectList.size())};
        return core::Status::ok();
    }
    if (reference.name == "getAttributeNameResource" && reference.prototypeDescriptor == "(I)I") {
        const auto* attribute = attributeAt(*this, node, request.argumentWords[1]);
        result = {DexValueKind::Int32, attribute == nullptr ? 0u : attribute->viewID};
        return core::Status::ok();
    }
    if (reference.name == "getAttributeName" &&
        reference.prototypeDescriptor == "(I)Ljava/lang/String;") {
        const auto* attribute = attributeAt(*this, node, request.argumentWords[1]);
        AndroidObjectHandle value = 0;
        if (attribute != nullptr) {
            auto status = internString(attribute->stringValue, value); if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, value}; return core::Status::ok();
    }
    auto findAttribute = [&](std::string_view name) -> const AndroidObjectInfo* {
        if (node == nullptr) return nullptr;
        for (const auto handle : node->objectList) {
            const auto* attribute = object(handle);
            if (attribute != nullptr && attribute->stringValue == name) return attribute;
        }
        return nullptr;
    };
    if (reference.name == "getAttributeValue" &&
        reference.prototypeDescriptor == "(I)Ljava/lang/String;" && request.argumentWords.size() == 2) {
        const auto* attribute = attributeAt(*this, node, request.argumentWords[1]);
        AndroidObjectHandle value = 0;
        if (attribute != nullptr) {
            std::string text = attribute->textValue;
            if (text.empty()) text = std::to_string(static_cast<uint32_t>(attribute->longValue));
            auto status = internString(std::move(text), value); if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, value}; return core::Status::ok();
    }
    if (reference.name == "getAttributeValue" &&
        reference.prototypeDescriptor ==
            "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;" &&
        request.argumentWords.size() == 3) {
        const auto* name = object(request.argumentWords[2]);
        const auto* attribute = name == nullptr ? nullptr : findAttribute(name->stringValue);
        AndroidObjectHandle value = 0;
        if (attribute != nullptr) {
            std::string text = attribute->textValue;
            if (text.empty()) text = std::to_string(static_cast<uint32_t>(attribute->longValue));
            auto status = internString(std::move(text), value); if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, value}; return core::Status::ok();
    }
    if (reference.name == "getAttributeBooleanValue" &&
        reference.prototypeDescriptor == "(IZ)Z" && request.argumentWords.size() == 3) {
        const auto* attribute = attributeAt(*this, node, request.argumentWords[1]);
        bool value = request.argumentWords[2] != 0;
        if (attribute != nullptr) {
            if (attribute->intValue == 0x12) value = attribute->longValue != 0;
            else if (attribute->textValue == "true") value = true;
            else if (attribute->textValue == "false") value = false;
        }
        result = {DexValueKind::Int32, value ? 1u : 0u}; return core::Status::ok();
    }
    if (reference.name == "getAttributeBooleanValue" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;Z)Z" &&
        request.argumentWords.size() == 4) {
        const auto* name = object(request.argumentWords[2]);
        const auto* attribute = name == nullptr ? nullptr : findAttribute(name->stringValue);
        bool value = request.argumentWords[3] != 0;
        if (attribute != nullptr) {
            if (attribute->intValue == 0x12) value = attribute->longValue != 0;
            else if (attribute->textValue == "true") value = true;
            else if (attribute->textValue == "false") value = false;
        }
        result = {DexValueKind::Int32, value ? 1u : 0u}; return core::Status::ok();
    }
    if (reference.name == "getAttributeIntValue" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;I)I" &&
        request.argumentWords.size() == 4) {
        const auto* name = object(request.argumentWords[2]);
        const auto* attribute = name == nullptr ? nullptr : findAttribute(name->stringValue);
        int32_t value = static_cast<int32_t>(request.argumentWords[3]);
        if (attribute != nullptr) value = static_cast<int32_t>(attribute->longValue);
        result = {DexValueKind::Int32, static_cast<uint32_t>(value)}; return core::Status::ok();
    }
    if (reference.name == "getAttributeResourceValue" &&
        reference.prototypeDescriptor == "(II)I" && request.argumentWords.size() == 3) {
        const auto* attribute = attributeAt(*this, node, request.argumentWords[1]);
        const uint32_t value = attribute != nullptr && attribute->intValue == 0x01
            ? static_cast<uint32_t>(attribute->longValue) : request.argumentWords[2];
        result = {DexValueKind::Int32, value}; return core::Status::ok();
    }
    if (reference.name == "getAttributeResourceValue" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;I)I" &&
        request.argumentWords.size() == 4) {
        const auto* name = object(request.argumentWords[2]);
        const auto* attribute = name == nullptr ? nullptr : findAttribute(name->stringValue);
        const uint32_t value = attribute != nullptr && attribute->intValue == 0x01
            ? static_cast<uint32_t>(attribute->longValue) : request.argumentWords[3];
        result = {DexValueKind::Int32, value}; return core::Status::ok();
    }
    if (reference.name == "getStyleAttribute" && reference.prototypeDescriptor == "()I") {
        const auto* attribute = findAttribute("style");
        result = {DexValueKind::Int32, attribute == nullptr ? 0u : static_cast<uint32_t>(attribute->longValue)};
        return core::Status::ok();
    }
    if (reference.name == "getClassAttribute" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
        const auto* attribute = findAttribute("class");
        AndroidObjectHandle value = 0;
        if (attribute != nullptr) {
            auto status = internString(attribute->textValue, value); if (!status) return status;
        }
        result = {DexValueKind::ObjectReference, value}; return core::Status::ok();
    }
    if (reference.name == "getPositionDescription" &&
        reference.prototypeDescriptor == "()Ljava/lang/String;") {
        AndroidObjectHandle value = 0;
        auto status = internString("binary XML event " + std::to_string(parser->iteratorIndex), value);
        if (!status) return status;
        result = {DexValueKind::ObjectReference, value}; return core::Status::ok();
    }
    if (reference.name == "require" &&
        reference.prototypeDescriptor == "(ILjava/lang/String;Ljava/lang/String;)V" &&
        request.argumentWords.size() == 4) {
        if (event == nullptr || static_cast<uint32_t>(event->intValue) != request.argumentWords[1])
            return invalid("XmlPullParser.require event type mismatch");
        if (request.argumentWords[3] != 0 && node != nullptr) {
            const auto* name = object(request.argumentWords[3]);
            if (name == nullptr || name->stringValue != node->stringValue)
                return invalid("XmlPullParser.require name mismatch");
        }
        result.kind = DexValueKind::Void; return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
