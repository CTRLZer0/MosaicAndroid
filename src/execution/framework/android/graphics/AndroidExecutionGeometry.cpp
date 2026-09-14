#include <mosaicandroid/execution/AndroidExecution.h>
#include "../../../core/AndroidExecutionInternal.h"

#include <bit>

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kRect = "Landroid/graphics/Rect;";
constexpr std::string_view kRectF = "Landroid/graphics/RectF;";
constexpr std::string_view kPointF = "Landroid/graphics/PointF;";
std::string field(std::string_view name) {
    return std::string(kRect) + "->" + std::string(name) + ":I";
}
int32_t getField(const AndroidObjectInfo& object, std::string_view name) {
    const auto it = object.instanceFields.find(field(name));
    return it == object.instanceFields.end() ? 0 : static_cast<int32_t>(it->second.bits);
}
void setField(AndroidObjectInfo& object, std::string_view name, int32_t value) {
    object.instanceFields[field(name)] = {DexValueKind::Int32, static_cast<uint32_t>(value)};
}
std::string floatField(std::string_view name) {
    return std::string(kRectF) + "->" + std::string(name) + ":F";
}
float getFloat(const AndroidObjectInfo& object, std::string_view name) {
    const auto it = object.instanceFields.find(floatField(name));
    return it == object.instanceFields.end() ? 0.0f : std::bit_cast<float>(static_cast<uint32_t>(it->second.bits));
}
void setFloat(AndroidObjectInfo& object, std::string_view name, float value) {
    object.instanceFields[floatField(name)] = {DexValueKind::Int32, std::bit_cast<uint32_t>(value)};
}
float wordFloat(DexRegister word) { return std::bit_cast<float>(word); }
}

core::Status AndroidExecutionContext::dispatchAndroidGraphicsSemantics(
    const DexMethodReference& reference, const DexInvokeRequest& request,
    DexResult& result, bool& handled) {
    handled = false;
    if (request.argumentWords.empty()) return core::Status::ok();
    if (reference.classDescriptor == kPointF) {
        auto* point = mutableObject(request.argumentWords[0]);
        if (point == nullptr || point->classDescriptor != kPointF) return invalid("android.graphics.PointF receiver is invalid");
        handled = true;
        auto pointKey = [](std::string_view name) { return std::string(kPointF) + "->" + std::string(name) + ":F"; };
        auto getPoint = [&](std::string_view name) -> float {
            const auto found = point->instanceFields.find(pointKey(name));
            return found == point->instanceFields.end() ? 0.0f : std::bit_cast<float>(static_cast<uint32_t>(found->second.bits));
        };
        auto setPoint = [&](std::string_view name, float value) {
            point->instanceFields[pointKey(name)] = {DexValueKind::Int32, std::bit_cast<uint32_t>(value)};
        };
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
            setPoint("x",0.0f); setPoint("y",0.0f); result.kind=DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "<init>" || reference.name == "set") && reference.prototypeDescriptor == "(FF)V" && request.argumentWords.size()==3) {
            setPoint("x",wordFloat(request.argumentWords[1])); setPoint("y",wordFloat(request.argumentWords[2])); result.kind=DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "<init>" || reference.name == "set") && reference.prototypeDescriptor == "(Landroid/graphics/PointF;)V" && request.argumentWords.size()==2) {
            const auto* other=object(request.argumentWords[1]); if(other==nullptr||other->classDescriptor!=kPointF) return invalid("PointF copy source is invalid");
            const auto xit=other->instanceFields.find(pointKey("x")); const auto yit=other->instanceFields.find(pointKey("y"));
            setPoint("x", xit==other->instanceFields.end()?0.0f:std::bit_cast<float>(static_cast<uint32_t>(xit->second.bits)));
            setPoint("y", yit==other->instanceFields.end()?0.0f:std::bit_cast<float>(static_cast<uint32_t>(yit->second.bits)));
            result.kind=DexValueKind::Void; return core::Status::ok();
        }
        if (reference.name == "offset" && reference.prototypeDescriptor == "(FF)V" && request.argumentWords.size()==3) {
            setPoint("x",getPoint("x")+wordFloat(request.argumentWords[1])); setPoint("y",getPoint("y")+wordFloat(request.argumentWords[2])); result.kind=DexValueKind::Void; return core::Status::ok();
        }
        if (reference.name == "length" && reference.prototypeDescriptor == "()F") {
            const float value=std::hypot(getPoint("x"),getPoint("y")); result={DexValueKind::Int32,std::bit_cast<uint32_t>(value)}; return core::Status::ok();
        }
        handled=false; return core::Status::ok();
    }
    if (reference.classDescriptor == kRectF) {
        auto* rect = mutableObject(request.argumentWords[0]);
        if (rect == nullptr || rect->classDescriptor != kRectF) return invalid("android.graphics.RectF receiver is invalid");
        handled = true;
        if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
            for (auto name : {"left", "top", "right", "bottom"}) setFloat(*rect, name, 0.0f);
            result.kind = DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "<init>" || reference.name == "set") &&
            reference.prototypeDescriptor == "(FFFF)V" && request.argumentWords.size() == 5) {
            setFloat(*rect,"left",wordFloat(request.argumentWords[1]));
            setFloat(*rect,"top",wordFloat(request.argumentWords[2]));
            setFloat(*rect,"right",wordFloat(request.argumentWords[3]));
            setFloat(*rect,"bottom",wordFloat(request.argumentWords[4]));
            result.kind=DexValueKind::Void; return core::Status::ok();
        }
        if ((reference.name == "<init>" || reference.name == "set") &&
            reference.prototypeDescriptor == "(Landroid/graphics/RectF;)V" && request.argumentWords.size() == 2) {
            const auto* other=object(request.argumentWords[1]); if(other==nullptr||other->classDescriptor!=kRectF) return invalid("RectF copy source is invalid");
            for(auto name:{"left","top","right","bottom"}) setFloat(*rect,name,getFloat(*other,name));
            result.kind=DexValueKind::Void; return core::Status::ok();
        }
        if (reference.name == "<init>" && reference.prototypeDescriptor == "(Landroid/graphics/Rect;)V" && request.argumentWords.size()==2) {
            const auto* other=object(request.argumentWords[1]); if(other==nullptr||other->classDescriptor!=kRect) return invalid("RectF(Rect) source is invalid");
            for(auto name:{"left","top","right","bottom"}) setFloat(*rect,name,static_cast<float>(getField(*other,name)));
            result.kind=DexValueKind::Void; return core::Status::ok();
        }
        if (reference.name=="width" && reference.prototypeDescriptor=="()F") { result={DexValueKind::Int32,std::bit_cast<uint32_t>(getFloat(*rect,"right")-getFloat(*rect,"left"))}; return core::Status::ok(); }
        if (reference.name=="height" && reference.prototypeDescriptor=="()F") { result={DexValueKind::Int32,std::bit_cast<uint32_t>(getFloat(*rect,"bottom")-getFloat(*rect,"top"))}; return core::Status::ok(); }
        if (reference.name=="centerX" && reference.prototypeDescriptor=="()F") { result={DexValueKind::Int32,std::bit_cast<uint32_t>((getFloat(*rect,"left")+getFloat(*rect,"right"))*0.5f)}; return core::Status::ok(); }
        if (reference.name=="centerY" && reference.prototypeDescriptor=="()F") { result={DexValueKind::Int32,std::bit_cast<uint32_t>((getFloat(*rect,"top")+getFloat(*rect,"bottom"))*0.5f)}; return core::Status::ok(); }
        if (reference.name=="isEmpty" && reference.prototypeDescriptor=="()Z") { const bool e=getFloat(*rect,"left")>=getFloat(*rect,"right")||getFloat(*rect,"top")>=getFloat(*rect,"bottom"); result={DexValueKind::Int32,e?1u:0u}; return core::Status::ok(); }
        if ((reference.name=="inset"||reference.name=="offset") && reference.prototypeDescriptor=="(FF)V" && request.argumentWords.size()==3) {
            const float dx=wordFloat(request.argumentWords[1]),dy=wordFloat(request.argumentWords[2]);
            if(reference.name=="inset") { setFloat(*rect,"left",getFloat(*rect,"left")+dx); setFloat(*rect,"right",getFloat(*rect,"right")-dx); setFloat(*rect,"top",getFloat(*rect,"top")+dy); setFloat(*rect,"bottom",getFloat(*rect,"bottom")-dy); }
            else { for(auto name:{"left","right"}) setFloat(*rect,name,getFloat(*rect,name)+dx); for(auto name:{"top","bottom"}) setFloat(*rect,name,getFloat(*rect,name)+dy); }
            result.kind=DexValueKind::Void; return core::Status::ok();
        }
        if (reference.name=="contains" && reference.prototypeDescriptor=="(FF)Z" && request.argumentWords.size()==3) {
            const float x=wordFloat(request.argumentWords[1]),y=wordFloat(request.argumentWords[2]); const bool c=x>=getFloat(*rect,"left")&&x<getFloat(*rect,"right")&&y>=getFloat(*rect,"top")&&y<getFloat(*rect,"bottom"); result={DexValueKind::Int32,c?1u:0u}; return core::Status::ok();
        }
        handled=false; return core::Status::ok();
    }
    if (reference.classDescriptor != kRect) return core::Status::ok();
    handled = true;
    auto* rect = mutableObject(request.argumentWords[0]);
    if (rect == nullptr) return invalid("android.graphics.Rect receiver is invalid");

    if (reference.name == "<init>" && reference.prototypeDescriptor == "()V") {
        for (auto name : {"left", "top", "right", "bottom"}) setField(*rect, name, 0);
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "<init>" || reference.name == "set") &&
        reference.prototypeDescriptor == "(IIII)V" && request.argumentWords.size() == 5) {
        setField(*rect, "left", static_cast<int32_t>(request.argumentWords[1]));
        setField(*rect, "top", static_cast<int32_t>(request.argumentWords[2]));
        setField(*rect, "right", static_cast<int32_t>(request.argumentWords[3]));
        setField(*rect, "bottom", static_cast<int32_t>(request.argumentWords[4]));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if ((reference.name == "<init>" || reference.name == "set") &&
        reference.prototypeDescriptor == "(Landroid/graphics/Rect;)V" && request.argumentWords.size() == 2) {
        const auto* other = object(request.argumentWords[1]);
        if (other == nullptr || other->classDescriptor != kRect)
            return invalid("Rect copy source is invalid");
        for (auto name : {"left", "top", "right", "bottom"}) setField(*rect, name, getField(*other, name));
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.name == "width" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(getField(*rect, "right") - getField(*rect, "left"))};
        return core::Status::ok();
    }
    if (reference.name == "height" && reference.prototypeDescriptor == "()I") {
        result = {DexValueKind::Int32, static_cast<uint32_t>(getField(*rect, "bottom") - getField(*rect, "top"))};
        return core::Status::ok();
    }
    if (reference.name == "isEmpty" && reference.prototypeDescriptor == "()Z") {
        const bool empty = getField(*rect, "left") >= getField(*rect, "right") ||
                           getField(*rect, "top") >= getField(*rect, "bottom");
        result = {DexValueKind::Int32, empty ? 1u : 0u};
        return core::Status::ok();
    }
    handled = false;
    return core::Status::ok();
}

}  // namespace mosaic::android
