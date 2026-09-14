#include "../../../core/AndroidExecutionInternal.h"

#include <algorithm>

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::refreshJavaMapView(AndroidObjectInfo& view) {
    if (view.relatedHandle == 0 ||
        (view.stringValue != "map-values" && view.stringValue != "map-keys"))
        return core::Status::ok();
    const auto* owner = object(view.relatedHandle);
    if (owner == nullptr || !isJavaMapDescriptor(owner->classDescriptor))
        return invalid("java.util.Map view lost backing Map");
    view.objectList.clear();
    view.objectList.reserve(owner->objectMap.size());
    auto append = [&](AndroidObjectHandle key) {
        if (view.stringValue == "map-keys") view.objectList.push_back(key);
        else if (auto found = owner->objectMap.find(key); found != owner->objectMap.end())
            view.objectList.push_back(found->second);
    };
    for (const auto key : owner->objectList)
        if (owner->objectMap.contains(key)) append(key);
    for (const auto& [key, value] : owner->objectMap) {
        (void)value;
        if (std::find(owner->objectList.begin(), owner->objectList.end(), key) == owner->objectList.end())
            append(key);
    }
    return core::Status::ok();
}

}  // namespace mosaic::android
