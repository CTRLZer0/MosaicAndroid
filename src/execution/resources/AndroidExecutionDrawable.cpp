#include <mosaicandroid/execution/AndroidExecution.h>
#include <mosaicandroid/package/ApkPackage.h>
#include <mosaicandroid/resources/AndroidBinaryXml.h>
#include <mosaicandroid/resources/AndroidResourceTable.h>
#include "../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr uint8_t kTypeString = 0x03;
constexpr uint8_t kTypeColorFirst = 0x1c;
constexpr uint8_t kTypeColorLast = 0x1f;

std::string_view drawableDescriptorForRoot(std::string_view root) {
    if (root == "vector") return "Landroid/graphics/drawable/VectorDrawable;";
    if (root == "animated-vector") return "Landroid/graphics/drawable/AnimatedVectorDrawable;";
    if (root == "selector") return "Landroid/graphics/drawable/StateListDrawable;";
    if (root == "shape") return "Landroid/graphics/drawable/GradientDrawable;";
    if (root == "layer-list") return "Landroid/graphics/drawable/LayerDrawable;";
    if (root == "inset") return "Landroid/graphics/drawable/InsetDrawable;";
    if (root == "ripple") return "Landroid/graphics/drawable/RippleDrawable;";
    if (root == "bitmap") return "Landroid/graphics/drawable/BitmapDrawable;";
    return {};
}
}

core::Status AndroidExecutionContext::materializeDrawable(uint32_t resourceID,
                                                          AndroidObjectHandle& out) {
    out = 0;
    if (resourceTable_ == nullptr)
        return core::Status::error(core::StatusCode::NotFound,
                                   "Drawable materialization has no resources.arsc table");
    AndroidResourceValue value;
    auto status = resourceTable_->resolveValue(resourceID, value);
    if (!status) return status;

    std::string descriptor;
    std::string resourcePath;
    std::vector<uint8_t> payload;
    if (value.dataType >= kTypeColorFirst && value.dataType <= kTypeColorLast) {
        descriptor = "Landroid/graphics/drawable/ColorDrawable;";
    } else if (value.dataType == kTypeString) {
        status = resourceTable_->resolveFilePath(resourceID, resourcePath);
        if (!status) return status;
        if (resourcePath.ends_with(".xml")) {
            std::shared_ptr<AndroidBinaryXmlDocument> document;
            status = AndroidBinaryXmlDocument::loadFromApk(config_.apkPath, resourcePath, document);
            if (!status) return status;
            const auto* root = document->root();
            if (root == nullptr)
                return invalid("Drawable binary XML has no root element");
            const auto mapped = drawableDescriptorForRoot(root->name);
            if (mapped.empty()) {
                return unsupported("Drawable XML root '" + root->name + "' is not implemented yet");
            }
            descriptor.assign(mapped);
        } else if (resourcePath.ends_with(".png") || resourcePath.ends_with(".webp") ||
                   resourcePath.ends_with(".jpg") || resourcePath.ends_with(".jpeg") ||
                   resourcePath.ends_with(".gif")) {
            status = readApkEntry(config_.apkPath, resourcePath, 128U * 1024U * 1024U, payload);
            if (!status) return status;
            descriptor = "Landroid/graphics/drawable/BitmapDrawable;";
        } else {
            return unsupported("Drawable file resource format is not implemented yet: " + resourcePath);
        }
    } else {
        return unsupported("Android resource value cannot currently materialize a Drawable");
    }

    status = allocateObject(descriptor, out);
    if (!status) return status;
    auto* drawable = mutableObject(out);
    if (drawable == nullptr) return invalid("Drawable allocation lost runtime state");
    drawable->intValue = static_cast<int32_t>(resourceID);
    drawable->longValue = value.data;
    drawable->stringValue = std::move(resourcePath);
    drawable->bytePayload = std::move(payload);
    return core::Status::ok();
}

}  // namespace mosaic::android
