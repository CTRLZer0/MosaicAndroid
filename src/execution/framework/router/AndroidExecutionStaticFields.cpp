#include <mosaicandroid/execution/AndroidExecution.h>

namespace mosaic::android {

core::Status AndroidExecutionContext::readFrameworkStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
#if defined(MOSAIC_ANDROID_HAS_GENERATED_FRAMEWORK)
    auto status = readGeneratedAndroidStaticField(reference, out, handled);
    if (!status || handled) return status;
#else
    auto status = core::Status::ok();
#endif
    status = readJavaStaticField(reference, out, handled);
    if (!status || handled) return status;
    status = readAndroidBuildStaticField(reference, out, handled);
    if (!status || handled) return status;
    status = readAndroidOsStaticField(reference, out, handled);
    if (!status || handled) return status;
    status = readAndroidGraphicsStaticField(reference, out, handled);
    if (!status || handled) return status;
    status = readAndroidUriStaticField(reference, out, handled);
    if (!status || handled) return status;
    status = readAndroidIntentStaticField(reference, out, handled);
    if (!status || handled) return status;
    status = readAndroidAccessibilityStaticField(reference, out, handled);
    if (!status || handled) return status;
    status = readAndroidTextStaticField(reference, out, handled);
    if (!status || handled) return status;
    return readAndroidViewStaticField(reference, out, handled);
}

}  // namespace mosaic::android
