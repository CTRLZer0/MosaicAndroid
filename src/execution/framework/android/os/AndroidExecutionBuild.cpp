#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;

core::Status AndroidExecutionContext::readAndroidBuildStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    if (reference.classDescriptor == "Landroid/os/Build$VERSION;") {
        if (reference.name == "SDK_INT" && reference.typeDescriptor == "I") {
            handled = true;
            out = {DexValueKind::Int32, config_.profile.sdkInt};
            return core::Status::ok();
        }
        if (reference.name == "RELEASE" && reference.typeDescriptor == "Ljava/lang/String;") {
            handled = true;
            AndroidObjectHandle value = 0;
            auto status = internString(config_.profile.release, value);
            if (!status) return status;
            out = {DexValueKind::ObjectReference, value};
            return core::Status::ok();
        }
        return core::Status::ok();
    }
    if (reference.classDescriptor != "Landroid/os/Build;" ||
        reference.typeDescriptor != "Ljava/lang/String;") {
        return core::Status::ok();
    }

    const std::string* text = nullptr;
    if (reference.name == "BRAND") text = &config_.profile.buildBrand;
    else if (reference.name == "DEVICE") text = &config_.profile.buildDevice;
    else if (reference.name == "MODEL") text = &config_.profile.buildModel;
    else if (reference.name == "PRODUCT") text = &config_.profile.buildProduct;
    else if (reference.name == "MANUFACTURER") text = &config_.profile.buildManufacturer;
    else if (reference.name == "HARDWARE") text = &config_.profile.buildHardware;
    else if (reference.name == "BOARD") text = &config_.profile.buildBoard;
    else if (reference.name == "ID") text = &config_.profile.buildId;
    else if (reference.name == "TYPE") text = &config_.profile.buildType;
    else if (reference.name == "TAGS") text = &config_.profile.buildTags;
    else if (reference.name == "FINGERPRINT") text = &config_.profile.buildFingerprint;
    else return core::Status::ok();

    AndroidObjectHandle value = 0;
    auto status = internString(*text, value);
    if (!status) return status;
    handled = true;
    out = {DexValueKind::ObjectReference, value};
    return core::Status::ok();
}

}  // namespace mosaic::android
