#include <mosaicandroid/execution/AndroidExecution.h>

namespace mosaic::android {

core::Status AndroidExecutionContext::readFrameworkStaticField(
    const DexFieldReference& reference, DexResult& out, bool& handled) {
    handled = false;
    auto status = readJavaStaticField(reference, out, handled);
    if (!status || handled) return status;
    status = readAndroidBuildStaticField(reference, out, handled);
    if (!status || handled) return status;
    return readAndroidGraphicsStaticField(reference, out, handled);
}

}  // namespace mosaic::android
