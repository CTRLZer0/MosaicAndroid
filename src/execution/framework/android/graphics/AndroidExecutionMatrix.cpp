#include "../../../core/AndroidExecutionInternal.h"

#include <array>
#include <bit>
#include <cmath>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kMatrix = "Landroid/graphics/Matrix;";
using Mat = std::array<float, 9>;
Mat identity() { return {1,0,0, 0,1,0, 0,0,1}; }
Mat load(const AndroidObjectInfo& object) {
    Mat out = identity();
    for (uint32_t i = 0; i < out.size(); ++i) {
        if (auto found = object.indexedValues.find(i); found != object.indexedValues.end())
            out[i] = std::bit_cast<float>(static_cast<uint32_t>(found->second.bits));
    }
    return out;
}
void store(AndroidObjectInfo& object, const Mat& value) {
    object.indexedValues.clear();
    for (uint32_t i = 0; i < value.size(); ++i)
        object.indexedValues[i] = {DexValueKind::Int32, std::bit_cast<uint32_t>(value[i])};
}
Mat multiply(const Mat& a, const Mat& b) {
    Mat out{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 3; ++k)
                out[r*3+c] += a[r*3+k] * b[k*3+c];
    return out;
}
Mat translate(float x, float y) { auto m=identity(); m[2]=x; m[5]=y; return m; }
Mat scale(float x, float y) { auto m=identity(); m[0]=x; m[4]=y; return m; }
Mat rotate(float degrees) {
    const float radians = degrees * static_cast<float>(3.14159265358979323846 / 180.0);
    const float c = std::cos(radians), s = std::sin(radians);
    return {c,-s,0, s,c,0, 0,0,1};
}
float wordFloat(DexRegister word) { return std::bit_cast<float>(word); }
Mat aroundPivot(Mat operation, float px, float py) {
    return multiply(multiply(translate(px, py), operation), translate(-px, -py));
}
}

core::Status AndroidExecutionContext::dispatchAndroidMatrixSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kMatrix || request.argumentWords.empty()) return core::Status::ok();
    auto* matrix = mutableObject(request.argumentWords[0]);
    if (matrix == nullptr || matrix->classDescriptor != kMatrix) return invalid("Matrix receiver is invalid");
    handled = true;
    if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
        store(*matrix, identity()); result.kind = DexValueKind::Void; return core::Status::ok();
    }
    if ((reference.name == "<init>" || reference.name == "set") &&
        reference.prototypeDescriptor == "(Landroid/graphics/Matrix;)V" && request.argumentWords.size() == 2) {
        const auto* source = object(request.argumentWords[1]);
        if (source == nullptr || source->classDescriptor != kMatrix) return invalid("Matrix copy source is invalid");
        store(*matrix, load(*source)); result.kind = DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name == "reset" && reference.prototypeDescriptor == "()V") {
        store(*matrix, identity()); result.kind = DexValueKind::Void; return core::Status::ok();
    }
    // setRectToRect maps one rectangle onto another. Material's FloatingActionButton uses it to
    // scale its icon inside the button, so the transform has to be a real one: uniform scale for
    // CENTER/START/END and independent axis scaling for FILL.
    if (reference.name == "setRectToRect" &&
        reference.prototypeDescriptor ==
            "(Landroid/graphics/RectF;Landroid/graphics/RectF;Landroid/graphics/Matrix$ScaleToFit;)Z" &&
        request.argumentWords.size() == 4) {
        auto readRect = [&](size_t word) -> bool {
            const auto* rect = object(request.argumentWords[word]);
            if (rect == nullptr) return false;
            for (const std::string_view key : {"Landroid/graphics/RectF;->left:F", "Landroid/graphics/RectF;->top:F",
                                               "Landroid/graphics/RectF;->right:F", "Landroid/graphics/RectF;->bottom:F"}) {
                if (!rect->instanceFields.contains(std::string(key))) return false;
            }
            return true;
        };
        if (!readRect(1) || !readRect(2))
            return invalid("Matrix.setRectToRect requires non-empty RectF bounds");
        auto rectValue = [&](size_t word, std::string_view key) {
            return std::bit_cast<float>(static_cast<uint32_t>(
                object(request.argumentWords[word])->instanceFields.at(std::string(key)).bits));
        };
        const float sourceLeft = rectValue(1, "Landroid/graphics/RectF;->left:F");
        const float sourceTop = rectValue(1, "Landroid/graphics/RectF;->top:F");
        const float sourceRight = rectValue(1, "Landroid/graphics/RectF;->right:F");
        const float sourceBottom = rectValue(1, "Landroid/graphics/RectF;->bottom:F");
        const float destinationLeft = rectValue(2, "Landroid/graphics/RectF;->left:F");
        const float destinationTop = rectValue(2, "Landroid/graphics/RectF;->top:F");
        const float destinationWidth = rectValue(2, "Landroid/graphics/RectF;->right:F") - destinationLeft;
        const float destinationHeight = rectValue(2, "Landroid/graphics/RectF;->bottom:F") - destinationTop;
        const float sourceWidth = sourceRight - sourceLeft;
        const float sourceHeight = sourceBottom - sourceTop;
        const auto* fitMode = object(request.argumentWords[3]);
        // ScaleToFit ordinals: FILL=0, START=1, CENTER=2, END=3.
        const int32_t mode = fitMode == nullptr ? 2 : fitMode->intValue;
        float scaleX = sourceWidth == 0.0f ? 1.0f : destinationWidth / sourceWidth;
        float scaleY = sourceHeight == 0.0f ? 1.0f : destinationHeight / sourceHeight;
        if (mode != 0) {
            const float uniform = std::min(scaleX, scaleY);
            scaleX = uniform;
            scaleY = uniform;
        }
        float offsetX = destinationLeft;
        float offsetY = destinationTop;
        const float scaledWidth = sourceWidth * scaleX;
        const float scaledHeight = sourceHeight * scaleY;
        if (mode == 2) {
            offsetX += (destinationWidth - scaledWidth) / 2.0f;
            offsetY += (destinationHeight - scaledHeight) / 2.0f;
        } else if (mode == 3) {
            offsetX += destinationWidth - scaledWidth;
            offsetY += destinationHeight - scaledHeight;
        }
        Mat transform = multiply(translate(offsetX, offsetY), scale(scaleX, scaleY));
        transform = multiply(transform, translate(-sourceLeft, -sourceTop));
        store(*matrix, transform);
        result = {DexValueKind::Int32, 1u};
        return core::Status::ok();
    }

    if (reference.name == "isIdentity" && reference.prototypeDescriptor == "()Z") {
        const auto m = load(*matrix), i = identity();
        bool same = true; for (size_t n=0;n<m.size();++n) same &= std::fabs(m[n]-i[n]) < 1e-6f;
        result = {DexValueKind::Int32, same ? 1u : 0u}; return core::Status::ok();
    }
    auto setOperation = [&](Mat op) { store(*matrix, op); result.kind=DexValueKind::Void; return core::Status::ok(); };
    if (reference.name == "setTranslate" && reference.prototypeDescriptor == "(FF)V" && request.argumentWords.size()==3)
        return setOperation(translate(wordFloat(request.argumentWords[1]), wordFloat(request.argumentWords[2])));
    if (reference.name == "setScale" && reference.prototypeDescriptor == "(FF)V" && request.argumentWords.size()==3)
        return setOperation(scale(wordFloat(request.argumentWords[1]), wordFloat(request.argumentWords[2])));
    if (reference.name == "setScale" && reference.prototypeDescriptor == "(FFFF)V" && request.argumentWords.size()==5)
        return setOperation(aroundPivot(scale(wordFloat(request.argumentWords[1]),wordFloat(request.argumentWords[2])), wordFloat(request.argumentWords[3]),wordFloat(request.argumentWords[4])));
    if (reference.name == "setRotate" && reference.prototypeDescriptor == "(F)V" && request.argumentWords.size()==2)
        return setOperation(rotate(wordFloat(request.argumentWords[1])));
    if (reference.name == "setRotate" && reference.prototypeDescriptor == "(FFF)V" && request.argumentWords.size()==4)
        return setOperation(aroundPivot(rotate(wordFloat(request.argumentWords[1])), wordFloat(request.argumentWords[2]),wordFloat(request.argumentWords[3])));

    auto concat = [&](Mat op, bool pre) {
        const Mat current=load(*matrix); store(*matrix, pre ? multiply(current,op) : multiply(op,current));
        result={DexValueKind::Int32,1}; return core::Status::ok();
    };
    const bool pre = reference.name.starts_with("pre");
    const bool post = reference.name.starts_with("post");
    if ((pre||post) && reference.name.ends_with("Translate") && reference.prototypeDescriptor == "(FF)Z" && request.argumentWords.size()==3)
        return concat(translate(wordFloat(request.argumentWords[1]),wordFloat(request.argumentWords[2])), pre);
    if ((pre||post) && reference.name.ends_with("Scale") && reference.prototypeDescriptor == "(FF)Z" && request.argumentWords.size()==3)
        return concat(scale(wordFloat(request.argumentWords[1]),wordFloat(request.argumentWords[2])), pre);
    if ((pre||post) && reference.name.ends_with("Scale") && reference.prototypeDescriptor == "(FFFF)Z" && request.argumentWords.size()==5)
        return concat(aroundPivot(scale(wordFloat(request.argumentWords[1]),wordFloat(request.argumentWords[2])),wordFloat(request.argumentWords[3]),wordFloat(request.argumentWords[4])), pre);
    if ((pre||post) && reference.name.ends_with("Rotate") && reference.prototypeDescriptor == "(F)Z" && request.argumentWords.size()==2)
        return concat(rotate(wordFloat(request.argumentWords[1])), pre);
    if ((pre||post) && reference.name.ends_with("Rotate") && reference.prototypeDescriptor == "(FFF)Z" && request.argumentWords.size()==4)
        return concat(aroundPivot(rotate(wordFloat(request.argumentWords[1])),wordFloat(request.argumentWords[2]),wordFloat(request.argumentWords[3])), pre);
    if ((reference.name == "preConcat" || reference.name == "postConcat") &&
        reference.prototypeDescriptor == "(Landroid/graphics/Matrix;)Z" && request.argumentWords.size()==2) {
        const auto* other=object(request.argumentWords[1]); if(other==nullptr||other->classDescriptor!=kMatrix) return invalid("Matrix concat source is invalid");
        return concat(load(*other), reference.name=="preConcat");
    }
    handled=false; return core::Status::ok();
}

}  // namespace mosaic::android
