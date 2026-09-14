#include "../../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kDrawable = "Landroid/graphics/drawable/Drawable;";
constexpr std::string_view kRect = "Landroid/graphics/Rect;";
std::string key(std::string_view name) { return std::string("android.graphics.drawable.Drawable:") + std::string(name); }
int32_t rectField(const AndroidObjectInfo& rect, std::string_view name) {
    const auto found = rect.instanceFields.find(std::string(kRect)+"->"+std::string(name)+":I");
    return found==rect.instanceFields.end()?0:static_cast<int32_t>(found->second.bits);
}
void setRectField(AndroidObjectInfo& rect, std::string_view name, int32_t value) {
    rect.instanceFields[std::string(kRect)+"->"+std::string(name)+":I"]={DexValueKind::Int32,static_cast<uint32_t>(value)};
}
}

core::Status AndroidExecutionContext::dispatchAndroidDrawableCoreSemantics(
    const DexMethodReference& reference,const DexInvokeRequest& request,
    DexResult& result,bool& handled) {
    handled=false;
    if(reference.classDescriptor!=kDrawable||request.argumentWords.empty()) return core::Status::ok();
    auto* drawable=mutableObject(request.argumentWords[0]);
    if(drawable==nullptr) return invalid("Drawable receiver is invalid");
    handled=true;
    if(reference.name=="getState"&&reference.prototypeDescriptor=="()[I"){
        auto found=drawable->instanceFields.find(key("state"));
        AndroidObjectHandle state=found==drawable->instanceFields.end()?0:static_cast<AndroidObjectHandle>(found->second.bits);
        if(state==0){
            auto status=allocateObject("[I",state);if(!status)return status;
            auto* array=mutableObject(state);if(array==nullptr)return invalid("Drawable state array allocation lost state");
            array->kind=AndroidObjectKind::ObjectArray;array->arrayDescriptor="[I";array->arrayElements.clear();
            drawable=mutableObject(request.argumentWords[0]);if(drawable==nullptr)return invalid("Drawable became invalid while creating state");
            drawable->instanceFields[key("state")]={DexValueKind::ObjectReference,state};
        }
        result={DexValueKind::ObjectReference,state};return core::Status::ok();
    }
    if(reference.name=="setState"&&reference.prototypeDescriptor=="([I)Z"&&request.argumentWords.size()==2){
        const auto* array=object(request.argumentWords[1]);if(array==nullptr||array->arrayDescriptor!="[I")return invalid("Drawable.setState requires int[]");
        const auto old=drawable->instanceFields.find(key("state"));const bool changed=old==drawable->instanceFields.end()||old->second.bits!=request.argumentWords[1];
        drawable->instanceFields[key("state")]={DexValueKind::ObjectReference,request.argumentWords[1]};result={DexValueKind::Int32,changed?1u:0u};return core::Status::ok();
    }
    if(reference.name=="getLevel"&&reference.prototypeDescriptor=="()I"){auto f=drawable->instanceFields.find(key("level"));result={DexValueKind::Int32,f==drawable->instanceFields.end()?0u:f->second.bits};return core::Status::ok();}
    if(reference.name=="setLevel"&&reference.prototypeDescriptor=="(I)Z"&&request.argumentWords.size()==2){auto f=drawable->instanceFields.find(key("level"));const uint32_t old=f==drawable->instanceFields.end()?0u:static_cast<uint32_t>(f->second.bits);drawable->instanceFields[key("level")]={DexValueKind::Int32,request.argumentWords[1]};result={DexValueKind::Int32,old!=request.argumentWords[1]?1u:0u};return core::Status::ok();}
    if(reference.name=="isVisible"&&reference.prototypeDescriptor=="()Z"){auto f=drawable->instanceFields.find(key("visible"));result={DexValueKind::Int32,f==drawable->instanceFields.end()?1u:(f->second.bits?1u:0u)};return core::Status::ok();}
    if(reference.name=="setVisible"&&reference.prototypeDescriptor=="(ZZ)Z"&&request.argumentWords.size()==3){auto f=drawable->instanceFields.find(key("visible"));const bool old=f==drawable->instanceFields.end()?true:f->second.bits!=0;const bool now=request.argumentWords[1]!=0;drawable->instanceFields[key("visible")]={DexValueKind::Int32,now?1u:0u};result={DexValueKind::Int32,old!=now?1u:0u};return core::Status::ok();}
    if(reference.name=="setCallback"&&reference.prototypeDescriptor=="(Landroid/graphics/drawable/Drawable$Callback;)V"&&request.argumentWords.size()==2){drawable->callbackHandle=request.argumentWords[1];result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="getCallback"&&reference.prototypeDescriptor=="()Landroid/graphics/drawable/Drawable$Callback;"){result={DexValueKind::ObjectReference,drawable->callbackHandle};return core::Status::ok();}
    if(reference.name=="invalidateSelf"&&reference.prototypeDescriptor=="()V"){drawable->instanceFields[key("invalidated")]={DexValueKind::Int32,1u};result.kind=DexValueKind::Void;return core::Status::ok();}
    if((reference.name=="mutate"&&reference.prototypeDescriptor=="()Landroid/graphics/drawable/Drawable;")||(reference.name=="getCurrent"&&reference.prototypeDescriptor=="()Landroid/graphics/drawable/Drawable;")){result={DexValueKind::ObjectReference,request.argumentWords[0]};return core::Status::ok();}
    if(reference.name=="setBounds"&&reference.prototypeDescriptor=="(IIII)V"&&request.argumentWords.size()==5){drawable->instanceFields[key("left")]={DexValueKind::Int32,request.argumentWords[1]};drawable->instanceFields[key("top")]={DexValueKind::Int32,request.argumentWords[2]};drawable->instanceFields[key("right")]={DexValueKind::Int32,request.argumentWords[3]};drawable->instanceFields[key("bottom")]={DexValueKind::Int32,request.argumentWords[4]};result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="setBounds"&&reference.prototypeDescriptor=="(Landroid/graphics/Rect;)V"&&request.argumentWords.size()==2){const auto* rect=object(request.argumentWords[1]);if(rect==nullptr||rect->classDescriptor!=kRect)return invalid("Drawable.setBounds Rect is invalid");for(auto n:{"left","top","right","bottom"})drawable->instanceFields[key(n)]={DexValueKind::Int32,static_cast<uint32_t>(rectField(*rect,n))};result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="getBounds"&&reference.prototypeDescriptor=="()Landroid/graphics/Rect;"){
        auto f=drawable->instanceFields.find(key("boundsObject"));AndroidObjectHandle rect=f==drawable->instanceFields.end()?0:static_cast<AndroidObjectHandle>(f->second.bits);
        if(rect==0){auto status=allocateObject(kRect,rect);if(!status)return status;drawable=mutableObject(request.argumentWords[0]);if(drawable==nullptr)return invalid("Drawable became invalid while creating bounds");drawable->instanceFields[key("boundsObject")]={DexValueKind::ObjectReference,rect};}
        auto* state=mutableObject(rect);if(state==nullptr)return invalid("Drawable bounds Rect is invalid");for(auto n:{"left","top","right","bottom"}){auto v=drawable->instanceFields.find(key(n));setRectField(*state,n,v==drawable->instanceFields.end()?0:static_cast<int32_t>(v->second.bits));}
        result={DexValueKind::ObjectReference,rect};return core::Status::ok();}
    handled=false;return core::Status::ok();
}

}  // namespace mosaic::android
