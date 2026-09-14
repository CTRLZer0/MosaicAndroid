#include "../../../core/AndroidExecutionInternal.h"

#include <bit>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kPath = "Landroid/graphics/Path;";
enum class Command : uint32_t { Move=1, Line=2, Quad=3, Cubic=4, Close=5, Transform=6 };
void push(AndroidObjectInfo& path, Command command, std::span<const DexRegister> values) {
    path.arrayElements.push_back({DexValueKind::Int32, static_cast<uint32_t>(command)});
    path.arrayElements.push_back({DexValueKind::Int32, static_cast<uint32_t>(values.size())});
    for (const auto value : values) path.arrayElements.push_back({DexValueKind::Int32, value});
}
}

core::Status AndroidExecutionContext::dispatchAndroidPathSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (reference.classDescriptor != kPath || request.argumentWords.empty()) return core::Status::ok();
    auto* path = mutableObject(request.argumentWords[0]);
    if (path == nullptr || path->classDescriptor != kPath) return invalid("Path receiver is invalid");
    handled = true;
    if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
        path->arrayElements.clear(); result.kind=DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name == "<init>" && reference.prototypeDescriptor == "(Landroid/graphics/Path;)V" && request.argumentWords.size()==2) {
        const auto* source=object(request.argumentWords[1]);
        if(source==nullptr||source->classDescriptor!=kPath) return invalid("Path copy source is invalid");
        path->arrayElements=source->arrayElements; result.kind=DexValueKind::Void; return core::Status::ok();
    }
    if ((reference.name=="reset"||reference.name=="rewind") && reference.prototypeDescriptor=="()V") {
        path->arrayElements.clear(); result.kind=DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name=="isEmpty" && reference.prototypeDescriptor=="()Z") {
        result={DexValueKind::Int32,path->arrayElements.empty()?1u:0u}; return core::Status::ok();
    }
    if ((reference.name=="moveTo"||reference.name=="lineTo") && reference.prototypeDescriptor=="(FF)V" && request.argumentWords.size()==3) {
        const DexRegister values[]={request.argumentWords[1],request.argumentWords[2]};
        push(*path, reference.name=="moveTo"?Command::Move:Command::Line, values);
        result.kind=DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name=="quadTo" && reference.prototypeDescriptor=="(FFFF)V" && request.argumentWords.size()==5) {
        push(*path,Command::Quad,request.argumentWords.subspan(1)); result.kind=DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name=="cubicTo" && reference.prototypeDescriptor=="(FFFFFF)V" && request.argumentWords.size()==7) {
        push(*path,Command::Cubic,request.argumentWords.subspan(1)); result.kind=DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name=="close" && reference.prototypeDescriptor=="()V") {
        push(*path,Command::Close,{}); result.kind=DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name=="transform" && reference.prototypeDescriptor=="(Landroid/graphics/Matrix;)V" && request.argumentWords.size()==2) {
        const auto* matrix=object(request.argumentWords[1]); if(matrix==nullptr||matrix->classDescriptor!="Landroid/graphics/Matrix;") return invalid("Path.transform matrix is invalid");
        const DexRegister value[]={request.argumentWords[1]}; push(*path,Command::Transform,value); result.kind=DexValueKind::Void; return core::Status::ok();
    }
    if (reference.name=="set" && reference.prototypeDescriptor=="(Landroid/graphics/Path;)V" && request.argumentWords.size()==2) {
        const auto* source=object(request.argumentWords[1]); if(source==nullptr||source->classDescriptor!=kPath) return invalid("Path.set source is invalid");
        path->arrayElements=source->arrayElements; result.kind=DexValueKind::Void; return core::Status::ok();
    }
    handled=false; return core::Status::ok();
}

}  // namespace mosaic::android
