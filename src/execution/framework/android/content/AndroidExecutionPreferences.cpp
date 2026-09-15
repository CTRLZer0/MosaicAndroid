#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/runtime/AndroidPlatformBackend.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace mosaic::android {
using namespace execution_detail;
namespace fs = std::filesystem;
namespace {

std::string xmlEscape(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            case '\n': out += "&#10;"; break;
            case '\r': out += "&#13;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string xmlUnescape(std::string value) {
    const std::pair<std::string_view, std::string_view> entities[] = {
        {"&#10;", "\n"}, {"&#13;", "\r"}, {"&quot;", "\""},
        {"&apos;", "'"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"},
    };
    for (const auto& [encoded, decoded] : entities) {
        size_t pos = 0;
        while ((pos = value.find(encoded, pos)) != std::string::npos) {
            value.replace(pos, encoded.size(), decoded);
            pos += decoded.size();
        }
    }
    return value;
}

std::string attribute(std::string_view line, std::string_view name) {
    const std::string key = std::string(name) + "=\"";
    const size_t begin = line.find(key);
    if (begin == std::string_view::npos) return {};
    const size_t valueBegin = begin + key.size();
    const size_t end = line.find('"', valueBegin);
    if (end == std::string_view::npos) return {};
    return xmlUnescape(std::string(line.substr(valueBegin, end - valueBegin)));
}

bool safePreferenceName(std::string_view name) {
    return !name.empty() && name.size() <= 255 && name.find('/') == std::string_view::npos &&
           name.find('\\') == std::string_view::npos && name.find('\0') == std::string_view::npos;
}

}  // namespace

core::Status AndroidExecutionContext::dispatchAndroidContentSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;

    if (reference.classDescriptor == "Landroid/content/Context;" &&
        reference.name == "getClassLoader" &&
        reference.prototypeDescriptor == "()Ljava/lang/ClassLoader;" &&
        request.argumentWords.size() == 1) {
        if (request.argumentWords[0] == 0 || object(request.argumentWords[0]) == nullptr)
            return invalid("Context.getClassLoader receiver is invalid");
        constexpr std::string_view kClassLoaderKey = "__mosaic_context_class_loader";
        auto found = systemServiceHandles_.find(std::string(kClassLoaderKey));
        if (found == systemServiceHandles_.end()) {
            AndroidObjectHandle loader = 0;
            auto status = allocateObject("Ljava/lang/ClassLoader;", loader);
            if (!status) return status;
            found = systemServiceHandles_.emplace(std::string(kClassLoaderKey), loader).first;
        }
        result = {DexValueKind::ObjectReference, found->second};
        handled = true;
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/content/Context;" &&
        reference.name == "getSystemService" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;)Ljava/lang/Object;" &&
        request.argumentWords.size() == 2) {
        const auto* name = object(request.argumentWords[1]);
        if (request.argumentWords[0] == 0 || name == nullptr || name->kind != AndroidObjectKind::String)
            return invalid("Context.getSystemService arguments are invalid");
        handled = true;
        std::string_view descriptor;
        if (name->stringValue == "activity") descriptor = "Landroid/app/ActivityManager;";
        else if (name->stringValue == "accessibility")
            descriptor = "Landroid/view/accessibility/AccessibilityManager;";
        else
            return unsupported("Context.getSystemService is not implemented for service: " + name->stringValue);
        auto found = systemServiceHandles_.find(name->stringValue);
        if (found == systemServiceHandles_.end()) {
            AndroidObjectHandle service = 0;
            auto status = allocateObject(descriptor, service);
            if (!status) return status;
            found = systemServiceHandles_.emplace(name->stringValue, service).first;
        }
        result = {DexValueKind::ObjectReference, found->second};
        return core::Status::ok();
    }

    if (reference.classDescriptor == "Landroid/content/Context;" &&
        reference.name == "getSharedPreferences" &&
        reference.prototypeDescriptor == "(Ljava/lang/String;I)Landroid/content/SharedPreferences;" &&
        request.argumentWords.size() == 3) {
        const auto* nameObject = object(request.argumentWords[1]);
        if (request.argumentWords[0] == 0 || nameObject == nullptr ||
            nameObject->kind != AndroidObjectKind::String)
            return invalid("Context.getSharedPreferences arguments are invalid");
        if (!safePreferenceName(nameObject->stringValue))
            return invalid("Context.getSharedPreferences name is unsafe");
        if (config_.packageName.empty() || backend_ == nullptr)
            return invalid("Context.getSharedPreferences has no package/backend identity");
        handled = true;

        if (auto found = sharedPreferencesHandles_.find(nameObject->stringValue);
            found != sharedPreferencesHandles_.end()) {
            result = {DexValueKind::ObjectReference, found->second};
            return core::Status::ok();
        }

        std::string hostPath;
        const std::string guestPath = "/data/user/0/" + config_.packageName +
            "/shared_prefs/" + nameObject->stringValue + ".xml";
        auto status = backend_->resolvePath(guestPath, process::SandboxAccess::Create, hostPath);
        if (!status) return status;
        AndroidObjectHandle preferences = 0;
        status = allocateObject("Landroid/app/SharedPreferencesImpl;", preferences);
        if (!status) return status;
        auto* prefs = mutableObject(preferences);
        if (prefs == nullptr) return invalid("SharedPreferences allocation lost object state");
        prefs->stringValue = hostPath;

        std::ifstream input(hostPath);
        std::string line;
        while (std::getline(input, line)) {
            const std::string key = attribute(line, "name");
            if (key.empty()) continue;
            if (line.find("<string ") != std::string::npos) {
                const size_t open = line.find('>');
                const size_t close = line.rfind("</string>");
                if (open == std::string::npos || close == std::string::npos || close < open) continue;
                AndroidObjectHandle text = 0;
                status = internString(xmlUnescape(line.substr(open + 1, close - open - 1)), text);
                if (!status) return status;
                prefs->bundleValues[key] = {DexValueKind::ObjectReference, text};
                prefs->preferenceTypes[key] = "string";
            } else if (line.find("<boolean ") != std::string::npos) {
                prefs->bundleValues[key] = {DexValueKind::Int32, attribute(line, "value") == "true" ? 1u : 0u};
                prefs->preferenceTypes[key] = "boolean";
            } else if (line.find("<int ") != std::string::npos) {
                prefs->bundleValues[key] = {DexValueKind::Int32,
                    static_cast<uint32_t>(std::stol(attribute(line, "value")))};
                prefs->preferenceTypes[key] = "int";
            } else if (line.find("<long ") != std::string::npos) {
                prefs->bundleValues[key] = {DexValueKind::Wide64,
                    static_cast<uint64_t>(std::stoll(attribute(line, "value")))};
                prefs->preferenceTypes[key] = "long";
            } else if (line.find("<float ") != std::string::npos) {
                const float value = std::stof(attribute(line, "value"));
                uint32_t bits = 0; std::memcpy(&bits, &value, sizeof(bits));
                prefs->bundleValues[key] = {DexValueKind::Int32, bits};
                prefs->preferenceTypes[key] = "float";
            }
        }
        sharedPreferencesHandles_[nameObject->stringValue] = preferences;
        result = {DexValueKind::ObjectReference, preferences};
        return core::Status::ok();
    }

    const bool preferencesCall = reference.classDescriptor == "Landroid/content/SharedPreferences;" ||
                                 reference.classDescriptor == "Landroid/app/SharedPreferencesImpl;";
    if (preferencesCall && !request.argumentWords.empty()) {
        auto* prefs = mutableObject(request.argumentWords[0]);
        if (prefs == nullptr) return invalid("SharedPreferences receiver is invalid");
        handled = true;
        auto keyFor = [&](AndroidObjectHandle handle, std::string& key) -> core::Status {
            const auto* objectInfo = object(handle);
            if (objectInfo == nullptr || objectInfo->kind != AndroidObjectKind::String)
                return invalid("SharedPreferences key is not a String");
            key = objectInfo->stringValue;
            return core::Status::ok();
        };
        if (reference.name == "contains" && reference.prototypeDescriptor == "(Ljava/lang/String;)Z" &&
            request.argumentWords.size() == 2) {
            std::string key; auto status = keyFor(request.argumentWords[1], key); if (!status) return status;
            result = {DexValueKind::Int32, prefs->bundleValues.contains(key) ? 1u : 0u}; return core::Status::ok();
        }
        if (reference.name == "getString" &&
            reference.prototypeDescriptor == "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;" &&
            request.argumentWords.size() == 3) {
            std::string key; auto status = keyFor(request.argumentWords[1], key); if (!status) return status;
            result.kind = DexValueKind::ObjectReference; result.bits = request.argumentWords[2];
            if (auto found = prefs->bundleValues.find(key); found != prefs->bundleValues.end() &&
                prefs->preferenceTypes[key] == "string") result = found->second;
            return core::Status::ok();
        }
        if ((reference.name == "getBoolean" || reference.name == "getInt" || reference.name == "getFloat") &&
            request.argumentWords.size() == 3) {
            std::string key; auto status = keyFor(request.argumentWords[1], key); if (!status) return status;
            const std::string expected = reference.name == "getBoolean" ? "boolean" :
                                         (reference.name == "getFloat" ? "float" : "int");
            result = {DexValueKind::Int32, request.argumentWords[2]};
            if (auto found = prefs->bundleValues.find(key); found != prefs->bundleValues.end() &&
                prefs->preferenceTypes[key] == expected) result = found->second;
            return core::Status::ok();
        }
        if (reference.name == "getLong" && request.argumentWords.size() == 4) {
            std::string key; auto status = keyFor(request.argumentWords[1], key); if (!status) return status;
            result = {DexValueKind::Wide64, static_cast<uint64_t>(request.argumentWords[2]) |
                (static_cast<uint64_t>(request.argumentWords[3]) << 32u)};
            if (auto found = prefs->bundleValues.find(key); found != prefs->bundleValues.end() &&
                prefs->preferenceTypes[key] == "long") result = found->second;
            return core::Status::ok();
        }
        if (reference.name == "edit" &&
            reference.prototypeDescriptor == "()Landroid/content/SharedPreferences$Editor;") {
            AndroidObjectHandle editor = 0; auto status = allocateObject("Landroid/app/SharedPreferencesImpl$EditorImpl;", editor);
            if (!status) return status;
            auto* state = mutableObject(editor); if (state == nullptr) return invalid("SharedPreferences.Editor allocation failed");
            state->relatedHandle = request.argumentWords[0];
            result = {DexValueKind::ObjectReference, editor}; return core::Status::ok();
        }
        handled = false;
    }

    const bool editorCall = reference.classDescriptor == "Landroid/content/SharedPreferences$Editor;" ||
                            reference.classDescriptor == "Landroid/app/SharedPreferencesImpl$EditorImpl;";
    if (editorCall && !request.argumentWords.empty()) {
        auto* editor = mutableObject(request.argumentWords[0]);
        if (editor == nullptr || editor->relatedHandle == 0) return invalid("SharedPreferences.Editor receiver is invalid");
        auto* prefs = mutableObject(editor->relatedHandle);
        if (prefs == nullptr) return invalid("SharedPreferences.Editor lost backing preferences");
        handled = true;
        auto keyFor = [&](AndroidObjectHandle handle, std::string& key) -> core::Status {
            const auto* objectInfo = object(handle);
            if (objectInfo == nullptr || objectInfo->kind != AndroidObjectKind::String)
                return invalid("SharedPreferences.Editor key is not a String");
            key = objectInfo->stringValue; return core::Status::ok();
        };
        auto stage = [&](std::string type, DexResult value) -> core::Status {
            if (request.argumentWords.size() < 3) return invalid("SharedPreferences.Editor put call is truncated");
            std::string key; auto status = keyFor(request.argumentWords[1], key); if (!status) return status;
            editor->removedPreferenceKeys.erase(key); editor->bundleValues[key] = value;
            editor->preferenceTypes[key] = std::move(type); result = {DexValueKind::ObjectReference, request.argumentWords[0]};
            return core::Status::ok();
        };
        if (reference.name == "putString" && request.argumentWords.size() == 3) {
            std::string key; auto status = keyFor(request.argumentWords[1], key); if (!status) return status;
            if (request.argumentWords[2] == 0) { editor->bundleValues.erase(key); editor->preferenceTypes.erase(key); editor->removedPreferenceKeys.insert(key); }
            else { const auto* value = object(request.argumentWords[2]); if (value == nullptr || value->kind != AndroidObjectKind::String) return invalid("Editor.putString value is invalid"); editor->bundleValues[key] = {DexValueKind::ObjectReference, request.argumentWords[2]}; editor->preferenceTypes[key] = "string"; editor->removedPreferenceKeys.erase(key); }
            result = {DexValueKind::ObjectReference, request.argumentWords[0]}; return core::Status::ok();
        }
        if (reference.name == "putBoolean" && request.argumentWords.size() == 3) return stage("boolean", {DexValueKind::Int32, request.argumentWords[2] ? 1u : 0u});
        if (reference.name == "putInt" && request.argumentWords.size() == 3) return stage("int", {DexValueKind::Int32, request.argumentWords[2]});
        if (reference.name == "putFloat" && request.argumentWords.size() == 3) return stage("float", {DexValueKind::Int32, request.argumentWords[2]});
        if (reference.name == "putLong" && request.argumentWords.size() == 4) return stage("long", {DexValueKind::Wide64, static_cast<uint64_t>(request.argumentWords[2]) | (static_cast<uint64_t>(request.argumentWords[3]) << 32u)});
        if (reference.name == "remove" && request.argumentWords.size() == 2) { std::string key; auto status=keyFor(request.argumentWords[1],key); if(!status)return status; editor->bundleValues.erase(key); editor->preferenceTypes.erase(key); editor->removedPreferenceKeys.insert(key); result={DexValueKind::ObjectReference,request.argumentWords[0]}; return core::Status::ok(); }
        if (reference.name == "clear" && reference.prototypeDescriptor == "()Landroid/content/SharedPreferences$Editor;") { editor->clearPreferences=true; result={DexValueKind::ObjectReference,request.argumentWords[0]}; return core::Status::ok(); }
        if ((reference.name == "apply" && reference.prototypeDescriptor == "()V") ||
            (reference.name == "commit" && reference.prototypeDescriptor == "()Z")) {
            if (editor->clearPreferences) { prefs->bundleValues.clear(); prefs->preferenceTypes.clear(); }
            for (const auto& key : editor->removedPreferenceKeys) { prefs->bundleValues.erase(key); prefs->preferenceTypes.erase(key); }
            for (const auto& [key,value] : editor->bundleValues) { prefs->bundleValues[key]=value; prefs->preferenceTypes[key]=editor->preferenceTypes[key]; }
            const fs::path path(prefs->stringValue); const fs::path temp=path.string()+".tmp";
            std::ofstream output(temp, std::ios::trunc); if (!output) return core::Status::error(core::StatusCode::InternalError,"SharedPreferences could not open temporary XML");
            output << "<?xml version=\"1.0\" encoding=\"utf-8\" standalone=\"yes\" ?>\n<map>\n";
            for (const auto& [key,value] : prefs->bundleValues) {
                const std::string type=prefs->preferenceTypes[key]; const std::string escaped=xmlEscape(key);
                if (type=="string") { const auto* text=object(static_cast<AndroidObjectHandle>(value.bits)); output << "  <string name=\""<<escaped<<"\">"<<xmlEscape(text?text->stringValue:std::string{})<<"</string>\n"; }
                else if (type=="boolean") output << "  <boolean name=\""<<escaped<<"\" value=\""<<(value.bits?"true":"false")<<"\" />\n";
                else if (type=="int") output << "  <int name=\""<<escaped<<"\" value=\""<<static_cast<int32_t>(value.bits)<<"\" />\n";
                else if (type=="long") output << "  <long name=\""<<escaped<<"\" value=\""<<static_cast<int64_t>(value.bits)<<"\" />\n";
                else if (type=="float") { uint32_t raw=static_cast<uint32_t>(value.bits); float f=0; std::memcpy(&f,&raw,sizeof(f)); output << "  <float name=\""<<escaped<<"\" value=\""<<std::setprecision(9)<<f<<"\" />\n"; }
            }
            output << "</map>\n"; output.close();
            std::error_code ec; fs::rename(temp,path,ec); if(ec){ fs::remove(path,ec); ec.clear(); fs::rename(temp,path,ec); }
            if(ec) return core::Status::error(core::StatusCode::InternalError,"SharedPreferences atomic XML replace failed: "+ec.message());
            editor->bundleValues.clear(); editor->preferenceTypes.clear(); editor->removedPreferenceKeys.clear(); editor->clearPreferences=false;
            result.kind = reference.name=="commit" ? DexValueKind::Int32 : DexValueKind::Void; result.bits = reference.name=="commit" ? 1u : 0u; return core::Status::ok();
        }
        handled = false;
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
