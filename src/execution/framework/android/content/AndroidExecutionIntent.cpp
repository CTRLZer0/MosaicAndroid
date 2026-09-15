#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kIntent = "Landroid/content/Intent;";
constexpr std::string_view kComponent = "Landroid/content/ComponentName;";
constexpr std::string_view kUri = "Landroid/net/Uri;";
constexpr std::string_view kAction = "android.content.Intent:action";
constexpr std::string_view kData = "android.content.Intent:data";
constexpr std::string_view kType = "android.content.Intent:type";
constexpr std::string_view kPackage = "android.content.Intent:package";
constexpr std::string_view kComponentField = "android.content.Intent:component";
constexpr std::string_view kClipData = "android.content.Intent:clipData";
constexpr std::string_view kSourceBounds = "android.content.Intent:sourceBounds";
constexpr std::string_view kSelector = "android.content.Intent:selector";
constexpr std::string_view kIdentifier = "android.content.Intent:identifier";

}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidIntentSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kIntent) return core::Status::ok();

    auto readString = [&](AndroidObjectHandle handle, std::string& out, bool nullable = false) -> core::Status {
        if (handle == 0 && nullable) { out.clear(); return core::Status::ok(); }
        const auto* value = object(handle);
        if (value == nullptr || value->kind != AndroidObjectKind::String)
            return invalid("android.content.Intent requires String arguments");
        out = value->stringValue;
        return core::Status::ok();
    };
    auto internNullable = [&](std::string_view value, bool present, DexResult& out) -> core::Status {
        out.kind = DexValueKind::ObjectReference;
        if (!present) { out.bits = 0; return core::Status::ok(); }
        AndroidObjectHandle string = 0;
        auto status = internString(std::string(value), string);
        if (!status) return status;
        out.bits = string;
        return core::Status::ok();
    };
    auto field = [&](const AndroidObjectInfo& intent, std::string_view key) -> DexResult {
        const auto found = intent.instanceFields.find(std::string(key));
        return found == intent.instanceFields.end() ? DexResult{DexValueKind::ObjectReference, 0} : found->second;
    };
    auto setField = [&](AndroidObjectHandle handle, std::string_view key, DexResult value) -> core::Status {
        auto* intent = mutableObject(handle);
        if (intent == nullptr || intent->classDescriptor != kIntent)
            return invalid("android.content.Intent receiver is invalid");
        if (value.kind == DexValueKind::ObjectReference && value.bits == 0)
            intent->instanceFields.erase(std::string(key));
        else
            intent->instanceFields[std::string(key)] = value;
        return core::Status::ok();
    };
    auto setStringField = [&](AndroidObjectHandle handle, std::string_view key,
                              AndroidObjectHandle stringHandle, bool nullable = true) -> core::Status {
        if (stringHandle == 0 && nullable) return setField(handle, key, {DexValueKind::ObjectReference, 0});
        std::string ignored;
        auto status = readString(stringHandle, ignored, nullable);
        if (!status) return status;
        return setField(handle, key, {DexValueKind::ObjectReference, stringHandle});
    };
    auto allocateIntent = [&](AndroidObjectHandle& out) -> core::Status {
        auto status = allocateObject(kIntent, out);
        if (!status) return status;
        auto* intent = mutableObject(out);
        if (intent == nullptr) return invalid("Intent allocation lost state");
        intent->intValue = 0;
        return core::Status::ok();
    };
    auto makeComponent = [&](std::string packageName, std::string className,
                             AndroidObjectHandle& out) -> core::Status {
        auto status = allocateObject(kComponent, out);
        if (!status) return status;
        auto* component = mutableObject(out);
        if (component == nullptr) return invalid("Intent ComponentName allocation lost state");
        component->stringValue = std::move(packageName);
        component->textValue = std::move(className);
        return core::Status::ok();
    };

    if (reference.name == "<init>" && !request.argumentWords.empty()) {
        const AndroidObjectHandle self = request.argumentWords[0];
        auto* intent = mutableObject(self);
        if (intent == nullptr || intent->classDescriptor != kIntent)
            return invalid("Intent constructor receiver is invalid");
        handled = true;
        if (reference.prototypeDescriptor == "()V") {
            intent->intValue = 0; intent->bundleValues.clear(); intent->objectList.clear(); intent->instanceFields.clear();
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.prototypeDescriptor == "(Ljava/lang/String;)V" && request.argumentWords.size() == 2) {
            auto status = setStringField(self, kAction, request.argumentWords[1]);
            if (!status) return status;
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.prototypeDescriptor == "(Ljava/lang/String;Landroid/net/Uri;)V" && request.argumentWords.size() == 3) {
            auto status = setStringField(self, kAction, request.argumentWords[1]);
            if (!status) return status;
            if (request.argumentWords[2] != 0) {
                const auto* data = object(request.argumentWords[2]);
                if (data == nullptr || data->classDescriptor != kUri) return invalid("Intent(String, Uri) data is invalid");
            }
            status = setField(self, kData, {DexValueKind::ObjectReference, request.argumentWords[2]});
            if (!status) return status;
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.prototypeDescriptor == "(Landroid/content/Context;Ljava/lang/Class;)V" && request.argumentWords.size() == 3) {
            if (request.argumentWords[1] == 0) return invalid("Intent(Context, Class) requires non-null Context");
            const auto* klass = object(request.argumentWords[2]);
            if (klass == nullptr || klass->kind != AndroidObjectKind::Class)
                return invalid("Intent(Context, Class) requires java.lang.Class");
            const std::string className = klass->stringValue;
            AndroidObjectHandle component = 0;
            auto status = makeComponent(config_.packageName, className, component);
            if (!status) return status;
            status = setField(self, kComponentField, {DexValueKind::ObjectReference, component});
            if (!status) return status;
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if (reference.prototypeDescriptor == "(Landroid/content/Intent;)V" && request.argumentWords.size() == 2) {
            const auto* source = object(request.argumentWords[1]);
            if (source == nullptr || source->classDescriptor != kIntent) return invalid("Intent(Intent) source is invalid");
            const auto fields = source->instanceFields;
            const auto extras = source->bundleValues;
            const auto categories = source->objectList;
            const int32_t flags = source->intValue;
            intent = mutableObject(self);
            if (intent == nullptr) return invalid("Intent copy constructor lost receiver");
            intent->instanceFields = fields; intent->bundleValues = extras; intent->objectList = categories; intent->intValue = flags;
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }

    if ((reference.name == "createChooser" &&
         reference.prototypeDescriptor == "(Landroid/content/Intent;Ljava/lang/CharSequence;)Landroid/content/Intent;") &&
        request.argumentWords.size() == 2) {
        const auto* target = object(request.argumentWords[0]);
        if (target == nullptr || target->classDescriptor != kIntent) return invalid("Intent.createChooser target is invalid");
        AndroidObjectHandle chooser = 0; auto status = allocateIntent(chooser); if (!status) return status;
        AndroidObjectHandle action = 0; status = internString("android.intent.action.CHOOSER", action); if (!status) return status;
        status = setField(chooser, kAction, {DexValueKind::ObjectReference, action}); if (!status) return status;
        auto* state = mutableObject(chooser); if (state == nullptr) return invalid("Intent chooser lost state");
        state->bundleValues["android.intent.extra.INTENT"] = {DexValueKind::ObjectReference, request.argumentWords[0]};
        if (request.argumentWords[1] != 0)
            state->bundleValues["android.intent.extra.TITLE"] = {DexValueKind::ObjectReference, request.argumentWords[1]};
        result = {DexValueKind::ObjectReference, chooser}; handled = true; return core::Status::ok();
    }
    if (reference.name == "makeMainActivity" &&
        reference.prototypeDescriptor == "(Landroid/content/ComponentName;)Landroid/content/Intent;" &&
        request.argumentWords.size() == 1) {
        const auto* component = object(request.argumentWords[0]);
        if (component == nullptr || component->classDescriptor != kComponent) return invalid("Intent.makeMainActivity component is invalid");
        AndroidObjectHandle intentHandle = 0; auto status = allocateIntent(intentHandle); if (!status) return status;
        AndroidObjectHandle action = 0; status = internString("android.intent.action.MAIN", action); if (!status) return status;
        status = setField(intentHandle, kAction, {DexValueKind::ObjectReference, action}); if (!status) return status;
        status = setField(intentHandle, kComponentField, {DexValueKind::ObjectReference, request.argumentWords[0]}); if (!status) return status;
        AndroidObjectHandle category = 0; status = internString("android.intent.category.LAUNCHER", category); if (!status) return status;
        auto* state = mutableObject(intentHandle); if (state == nullptr) return invalid("Intent main activity lost state"); state->objectList.push_back(category);
        result = {DexValueKind::ObjectReference, intentHandle}; handled = true; return core::Status::ok();
    }

    if (request.argumentWords.empty()) return core::Status::ok();
    const AndroidObjectHandle self = request.argumentWords[0];
    auto* intent = mutableObject(self);
    if (intent == nullptr || intent->classDescriptor != kIntent) return invalid("Intent receiver is invalid");

    auto fluentObjectSetter = [&](std::string_view name, std::string_view prototype,
                                  std::string_view key, std::string_view requiredClass = {}) -> core::Status {
        if (reference.name != name || reference.prototypeDescriptor != prototype || request.argumentWords.size() != 2)
            return core::Status::ok();
        if (request.argumentWords[1] != 0 && !requiredClass.empty()) {
            const auto* value = object(request.argumentWords[1]);
            if (value == nullptr || value->classDescriptor != requiredClass) return invalid("Intent setter argument type is invalid");
        }
        auto status = setField(self, key, {DexValueKind::ObjectReference, request.argumentWords[1]});
        if (!status) return status;
        result = {DexValueKind::ObjectReference, self}; handled = true; return core::Status::ok();
    };
    auto status = fluentObjectSetter("setData", "(Landroid/net/Uri;)Landroid/content/Intent;", kData, kUri);
    if (!status || handled) return status;
    status = fluentObjectSetter("setComponent", "(Landroid/content/ComponentName;)Landroid/content/Intent;", kComponentField, kComponent);
    if (!status || handled) return status;
    status = fluentObjectSetter("setSelector", "(Landroid/content/Intent;)V", kSelector, kIntent);
    if (!status || handled) { if (handled) result.kind = DexValueKind::Void; return status; }

    auto fluentStringSetter = [&](std::string_view name, std::string_view prototype, std::string_view key) -> core::Status {
        if (reference.name != name || reference.prototypeDescriptor != prototype || request.argumentWords.size() != 2)
            return core::Status::ok();
        auto s = setStringField(self, key, request.argumentWords[1]); if (!s) return s;
        result = {DexValueKind::ObjectReference, self}; handled = true; return core::Status::ok();
    };
    status = fluentStringSetter("setAction", "(Ljava/lang/String;)Landroid/content/Intent;", kAction); if (!status || handled) return status;
    status = fluentStringSetter("setType", "(Ljava/lang/String;)Landroid/content/Intent;", kType); if (!status || handled) return status;
    status = fluentStringSetter("setPackage", "(Ljava/lang/String;)Landroid/content/Intent;", kPackage); if (!status || handled) return status;
    status = fluentStringSetter("setIdentifier", "(Ljava/lang/String;)Landroid/content/Intent;", kIdentifier); if (!status || handled) return status;

    if (reference.name == "setDataAndType" &&
        reference.prototypeDescriptor == "(Landroid/net/Uri;Ljava/lang/String;)Landroid/content/Intent;" && request.argumentWords.size() == 3) {
        if (request.argumentWords[1] != 0) { const auto* data = object(request.argumentWords[1]); if (data == nullptr || data->classDescriptor != kUri) return invalid("Intent.setDataAndType data is invalid"); }
        status = setField(self, kData, {DexValueKind::ObjectReference, request.argumentWords[1]}); if (!status) return status;
        status = setStringField(self, kType, request.argumentWords[2]); if (!status) return status;
        result = {DexValueKind::ObjectReference, self}; handled = true; return core::Status::ok();
    }
    if ((reference.name == "setFlags" || reference.name == "addFlags") && request.argumentWords.size() == 2) {
        if (reference.name == "setFlags") intent->intValue = static_cast<int32_t>(request.argumentWords[1]);
        else intent->intValue |= static_cast<int32_t>(request.argumentWords[1]);
        result = {DexValueKind::ObjectReference, self}; handled = true; return core::Status::ok();
    }
    if (reference.name == "getFlags" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(intent->intValue)}; handled = true; return core::Status::ok();
    }

    auto objectGetter = [&](std::string_view name, std::string_view prototype, std::string_view key) -> bool {
        if (reference.name != name || reference.prototypeDescriptor != prototype) return false;
        result = field(*intent, key); handled = true; return true;
    };
    if (objectGetter("getAction", "()Ljava/lang/String;", kAction) ||
        objectGetter("getData", "()Landroid/net/Uri;", kData) ||
        objectGetter("getType", "()Ljava/lang/String;", kType) ||
        objectGetter("getPackage", "()Ljava/lang/String;", kPackage) ||
        objectGetter("getComponent", "()Landroid/content/ComponentName;", kComponentField) ||
        objectGetter("getClipData", "()Landroid/content/ClipData;", kClipData) ||
        objectGetter("getSourceBounds", "()Landroid/graphics/Rect;", kSourceBounds) ||
        objectGetter("getSelector", "()Landroid/content/Intent;", kSelector) ||
        objectGetter("getIdentifier", "()Ljava/lang/String;", kIdentifier)) return core::Status::ok();

    if (reference.name == "setClipData" && reference.prototypeDescriptor == "(Landroid/content/ClipData;)V" && request.argumentWords.size() == 2) {
        status = setField(self, kClipData, {DexValueKind::ObjectReference, request.argumentWords[1]}); if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "setSourceBounds" && reference.prototypeDescriptor == "(Landroid/graphics/Rect;)V" && request.argumentWords.size() == 2) {
        status = setField(self, kSourceBounds, {DexValueKind::ObjectReference, request.argumentWords[1]}); if (!status) return status;
        result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }

    if (reference.name == "setClassName" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;" && request.argumentWords.size() == 3) {
        std::string packageName, className; status = readString(request.argumentWords[1], packageName); if (!status) return status;
        status = readString(request.argumentWords[2], className); if (!status) return status;
        AndroidObjectHandle component = 0; status = makeComponent(std::move(packageName), std::move(className), component); if (!status) return status;
        status = setField(self, kComponentField, {DexValueKind::ObjectReference, component}); if (!status) return status;
        result = {DexValueKind::ObjectReference, self}; handled = true; return core::Status::ok();
    }

    if ((reference.name == "addCategory" || reference.name == "hasCategory") && request.argumentWords.size() == 2) {
        std::string category; status = readString(request.argumentWords[1], category); if (!status) return status;
        bool exists = false;
        for (const auto handle : intent->objectList) { const auto* value = object(handle); if (value && value->kind == AndroidObjectKind::String && value->stringValue == category) { exists = true; break; } }
        if (reference.name == "hasCategory") { result = {DexValueKind::Int32, exists ? 1u : 0u}; handled = true; return core::Status::ok(); }
        if (!exists) intent->objectList.push_back(request.argumentWords[1]);
        result = {DexValueKind::ObjectReference, self}; handled = true; return core::Status::ok();
    }
    if (reference.name == "getCategories" && reference.prototypeDescriptor == "()Ljava/util/Set;") {
        if (intent->objectList.empty()) { result = {DexValueKind::ObjectReference, 0}; handled = true; return core::Status::ok(); }
        const auto categories = intent->objectList;
        AndroidObjectHandle set = 0; status = allocateObject("Ljava/util/LinkedHashSet;", set); if (!status) return status;
        auto* state = mutableObject(set); if (state == nullptr) return invalid("Intent categories set lost state"); state->objectList = categories;
        result = {DexValueKind::ObjectReference, set}; handled = true; return core::Status::ok();
    }

    if (reference.name == "putExtra" && request.argumentWords.size() >= 3) {
        std::string key; status = readString(request.argumentWords[1], key); if (!status) return status;
        DexResult value;
        constexpr std::string_view prefix = "(Ljava/lang/String;";
        if (!reference.prototypeDescriptor.starts_with(prefix)) return core::Status::ok();
        const std::string_view valueType = std::string_view(reference.prototypeDescriptor).substr(prefix.size());
        if (valueType.starts_with("J)") && request.argumentWords.size() == 4)
            value = {DexValueKind::Wide64, static_cast<uint64_t>(request.argumentWords[2]) | (static_cast<uint64_t>(request.argumentWords[3]) << 32u)};
        else if (!valueType.empty() && (valueType.front() == 'L' || valueType.front() == '['))
            value = {DexValueKind::ObjectReference, request.argumentWords[2]};
        else
            value = {DexValueKind::Int32, request.argumentWords[2]};
        intent = mutableObject(self); if (intent == nullptr) return invalid("Intent putExtra lost receiver"); intent->bundleValues[key] = value;
        result = {DexValueKind::ObjectReference, self}; handled = true; return core::Status::ok();
    }
    if (reference.name == "removeExtra" && reference.prototypeDescriptor == "(Ljava/lang/String;)V" && request.argumentWords.size() == 2) {
        std::string key; status = readString(request.argumentWords[1], key); if (!status) return status;
        intent->bundleValues.erase(key); result.kind = DexValueKind::Void; handled = true; return core::Status::ok();
    }
    if (reference.name == "hasExtra" && reference.prototypeDescriptor == "(Ljava/lang/String;)Z" && request.argumentWords.size() == 2) {
        std::string key; status = readString(request.argumentWords[1], key); if (!status) return status;
        result = {DexValueKind::Int32, intent->bundleValues.contains(key) ? 1u : 0u}; handled = true; return core::Status::ok();
    }
    if ((reference.name == "getIntExtra" || reference.name == "getBooleanExtra") && request.argumentWords.size() == 3) {
        std::string key; status = readString(request.argumentWords[1], key); if (!status) return status;
        result = {DexValueKind::Int32, request.argumentWords[2]};
        if (auto found = intent->bundleValues.find(key); found != intent->bundleValues.end() && found->second.kind == DexValueKind::Int32) result = found->second;
        handled = true; return core::Status::ok();
    }
    if ((reference.name == "getStringExtra" || reference.name == "getCharSequenceExtra" || reference.name == "getParcelableExtra" ||
         reference.name == "getSerializableExtra" || reference.name == "getBundleExtra" || reference.name == "getStringArrayExtra" ||
         reference.name == "getIntArrayExtra" || reference.name == "getParcelableArrayListExtra") && request.argumentWords.size() == 2) {
        std::string key; status = readString(request.argumentWords[1], key); if (!status) return status;
        result = {DexValueKind::ObjectReference, 0};
        if (auto found = intent->bundleValues.find(key); found != intent->bundleValues.end() && found->second.kind == DexValueKind::ObjectReference) result = found->second;
        handled = true; return core::Status::ok();
    }
    if (reference.name == "putParcelableArrayListExtra" && request.argumentWords.size() == 3) {
        std::string key; status = readString(request.argumentWords[1], key); if (!status) return status;
        intent->bundleValues[key] = {DexValueKind::ObjectReference, request.argumentWords[2]};
        result = {DexValueKind::ObjectReference, self}; handled = true; return core::Status::ok();
    }
    if (reference.name == "putExtras" && reference.prototypeDescriptor == "(Landroid/os/Bundle;)Landroid/content/Intent;" && request.argumentWords.size() == 2) {
        const auto* bundle = object(request.argumentWords[1]); if (bundle == nullptr || bundle->kind != AndroidObjectKind::Bundle) return invalid("Intent.putExtras requires Bundle");
        const auto values = bundle->bundleValues; intent = mutableObject(self); if (intent == nullptr) return invalid("Intent.putExtras lost receiver");
        for (const auto& [key, value] : values) intent->bundleValues[key] = value;
        result = {DexValueKind::ObjectReference, self}; handled = true; return core::Status::ok();
    }
    if (reference.name == "getExtras" && reference.prototypeDescriptor == "()Landroid/os/Bundle;") {
        if (intent->bundleValues.empty()) { result = {DexValueKind::ObjectReference, 0}; handled = true; return core::Status::ok(); }
        const auto values = intent->bundleValues;
        AndroidObjectHandle bundle = 0; status = allocateObject("Landroid/os/Bundle;", bundle); if (!status) return status;
        auto* state = mutableObject(bundle); if (state == nullptr) return invalid("Intent extras Bundle lost state"); state->kind = AndroidObjectKind::Bundle; state->bundleValues = values;
        result = {DexValueKind::ObjectReference, bundle}; handled = true; return core::Status::ok();
    }
    if (reference.name == "resolveTypeIfNeeded" && reference.prototypeDescriptor == "(Landroid/content/ContentResolver;)Ljava/lang/String;") {
        result = field(*intent, kType); handled = true; return core::Status::ok();
    }
    if (reference.name == "getScheme" && reference.prototypeDescriptor == "()Ljava/lang/String;") {
        const auto data = field(*intent, kData);
        if (data.bits == 0) { result = {DexValueKind::ObjectReference, 0}; handled = true; return core::Status::ok(); }
        const auto* uri = object(data.bits); if (uri == nullptr || uri->classDescriptor != kUri) return invalid("Intent data Uri is invalid");
        const auto colon = uri->stringValue.find(':');
        if (colon == std::string::npos) { result = {DexValueKind::ObjectReference, 0}; handled = true; return core::Status::ok(); }
        auto schemeStatus = internNullable(std::string_view(uri->stringValue).substr(0, colon), true, result);
        if (!schemeStatus) return schemeStatus;
        handled = true; return core::Status::ok();
    }

    handled = false;
    return core::Status::ok();
}

core::Status AndroidExecutionContext::readAndroidIntentStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kIntent || reference.name != "CREATOR" ||
        reference.typeDescriptor != "Landroid/os/Parcelable$Creator;") return core::Status::ok();
    AndroidObjectHandle creator = 0; auto status = allocateObject("Landroid/os/Parcelable$Creator;", creator); if (!status) return status;
    auto* state = mutableObject(creator); if (state == nullptr) return invalid("Intent.CREATOR allocation lost state"); state->stringValue.assign(kIntent);
    out = {DexValueKind::ObjectReference, creator}; handled = true; return core::Status::ok();
}

}  // namespace mosaic::android
