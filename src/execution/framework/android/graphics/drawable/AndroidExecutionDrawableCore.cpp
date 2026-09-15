#include "../../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kDrawable = "Landroid/graphics/drawable/Drawable;";
constexpr std::string_view kConstantState = "Landroid/graphics/drawable/Drawable$ConstantState;";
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
    if (reference.classDescriptor == kConstantState && !request.argumentWords.empty()) {
        const auto* constant = object(request.argumentWords[0]);
        if (constant == nullptr || constant->classDescriptor != kConstantState)
            return invalid("Drawable.ConstantState receiver is invalid");
        handled = true;
        if (reference.name == "newDrawable" &&
            (reference.prototypeDescriptor == "()Landroid/graphics/drawable/Drawable;" ||
             reference.prototypeDescriptor == "(Landroid/content/res/Resources;)Landroid/graphics/drawable/Drawable;" ||
             reference.prototypeDescriptor == "(Landroid/content/res/Resources;Landroid/content/res/Resources$Theme;)Landroid/graphics/drawable/Drawable;")) {
            const auto* source = object(constant->relatedHandle);
            if (source == nullptr) return invalid("Drawable.ConstantState lost source drawable");
            AndroidObjectHandle copyHandle = 0;
            auto status = allocateObject(source->classDescriptor, copyHandle);
            if (!status) return status;
            auto* copy = mutableObject(copyHandle);
            if (copy == nullptr) return invalid("Drawable.ConstantState copy allocation lost state");
            const AndroidObjectHandle preservedHandle = copy->handle;
            const std::string preservedDescriptor = copy->classDescriptor;
            *copy = *source;
            copy->handle = preservedHandle;
            copy->classDescriptor = preservedDescriptor;
            copy->callbackHandle = 0;
            copy->instanceFields.erase(key("constantState"));
            result = {DexValueKind::ObjectReference, copyHandle};
            return core::Status::ok();
        }
        if (reference.name == "getChangingConfigurations" &&
            reference.prototypeDescriptor == "()I") {
            result = {DexValueKind::Int32, 0u};
            return core::Status::ok();
        }
        if (reference.name == "canApplyTheme" && reference.prototypeDescriptor == "()Z") {
            result = {DexValueKind::Int32, 0u};
            return core::Status::ok();
        }
        handled = false;
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Landroid/graphics/drawable/RippleDrawable;" &&
        reference.name == "<init>" &&
        reference.prototypeDescriptor ==
            "(Landroid/content/res/ColorStateList;Landroid/graphics/drawable/Drawable;Landroid/graphics/drawable/Drawable;)V" &&
        request.argumentWords.size() == 4) {
        auto* ripple = mutableObject(request.argumentWords[0]);
        if (ripple == nullptr) return invalid("RippleDrawable receiver is invalid");
        if (request.argumentWords[1] != 0) {
            const auto* color = object(request.argumentWords[1]);
            if (color == nullptr || color->classDescriptor != "Landroid/content/res/ColorStateList;")
                return invalid("RippleDrawable color is invalid");
        }
        for (size_t index = 2; index < 4; ++index) {
            if (request.argumentWords[index] == 0) continue;
            const auto* child = object(request.argumentWords[index]);
            if (child == nullptr) return invalid("RippleDrawable child Drawable is invalid");
            bool isDrawable = false;
            auto status = isDescriptorAssignableFrom(kDrawable, child->classDescriptor, isDrawable);
            if (!status) return status;
            if (!isDrawable) return invalid("RippleDrawable child is not a Drawable");
        }
        ripple->instanceFields["android.graphics.drawable.RippleDrawable:color"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        ripple->instanceFields["android.graphics.drawable.RippleDrawable:content"] =
            {DexValueKind::ObjectReference, request.argumentWords[2]};
        ripple->instanceFields["android.graphics.drawable.RippleDrawable:mask"] =
            {DexValueKind::ObjectReference, request.argumentWords[3]};
        ripple->objectList.clear();
        if (request.argumentWords[2] != 0) ripple->objectList.push_back(request.argumentWords[2]);
        if (request.argumentWords[3] != 0) ripple->objectList.push_back(request.argumentWords[3]);
        handled = true;
        result.kind = DexValueKind::Void;
        return core::Status::ok();
    }
    if (reference.classDescriptor == "Landroid/graphics/drawable/LayerDrawable;" &&
        reference.name == "<init>" &&
        reference.prototypeDescriptor == "([Landroid/graphics/drawable/Drawable;)V" &&
        request.argumentWords.size() == 2) {
        auto* layer = mutableObject(request.argumentWords[0]);
        const auto* layers = object(request.argumentWords[1]);
        if (layer == nullptr) return invalid("LayerDrawable receiver is invalid");
        if (layers == nullptr || layers->arrayDescriptor != "[Landroid/graphics/drawable/Drawable;")
            return invalid("LayerDrawable constructor requires Drawable[]");
        std::vector<AndroidObjectHandle> children;
        children.reserve(layers->arrayElements.size());
        for (const auto& value : layers->arrayElements) {
            if (value.kind != DexValueKind::ObjectReference)
                return invalid("LayerDrawable array contains a non-object value");
            const auto childHandle = static_cast<AndroidObjectHandle>(value.bits);
            if (childHandle == 0) continue;
            const auto* child = object(childHandle);
            if (child == nullptr) return invalid("LayerDrawable child handle is invalid");
            bool isDrawable = false;
            auto status = isDescriptorAssignableFrom(kDrawable, child->classDescriptor, isDrawable);
            if (!status) return status;
            if (!isDrawable) return invalid("LayerDrawable array contains a non-Drawable child");
            children.push_back(childHandle);
        }
        layer = mutableObject(request.argumentWords[0]);
        layer->objectList = std::move(children);
        layer->instanceFields["android.graphics.drawable.LayerDrawable:layers"] =
            {DexValueKind::ObjectReference, request.argumentWords[1]};
        handled = true; result.kind = DexValueKind::Void; return core::Status::ok();
    }
    if(reference.classDescriptor!=kDrawable||request.argumentWords.empty()) return core::Status::ok();
    auto* drawable=mutableObject(request.argumentWords[0]);
    if(drawable==nullptr) return invalid("Drawable receiver is invalid");
    handled=true;
    if(reference.name=="getConstantState"&&reference.prototypeDescriptor=="()Landroid/graphics/drawable/Drawable$ConstantState;"){
        auto found=drawable->instanceFields.find(key("constantState"));
        AndroidObjectHandle constant=found==drawable->instanceFields.end()?0:static_cast<AndroidObjectHandle>(found->second.bits);
        if(constant==0){
            auto status=allocateObject(kConstantState,constant);if(!status)return status;
            auto* state=mutableObject(constant);if(state==nullptr)return invalid("Drawable.ConstantState allocation lost state");
            state->relatedHandle=request.argumentWords[0];
            state->stringValue=drawable->classDescriptor;
            drawable=mutableObject(request.argumentWords[0]);if(drawable==nullptr)return invalid("Drawable became invalid while creating ConstantState");
            drawable->instanceFields[key("constantState")]={DexValueKind::ObjectReference,constant};
        }
        result={DexValueKind::ObjectReference,constant};return core::Status::ok();
    }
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
    if(reference.name=="getDirtyBounds"&&reference.prototypeDescriptor=="()Landroid/graphics/Rect;"){
        AndroidObjectHandle rect=0;auto f=drawable->instanceFields.find(key("dirtyBoundsObject"));if(f!=drawable->instanceFields.end())rect=static_cast<AndroidObjectHandle>(f->second.bits);
        if(rect==0){auto status=allocateObject(kRect,rect);if(!status)return status;drawable=mutableObject(request.argumentWords[0]);if(drawable==nullptr)return invalid("Drawable became invalid while creating dirty bounds");drawable->instanceFields[key("dirtyBoundsObject")]={DexValueKind::ObjectReference,rect};}
        auto* state=mutableObject(rect);if(state==nullptr)return invalid("Drawable dirty bounds Rect is invalid");for(auto n:{"left","top","right","bottom"}){auto v=drawable->instanceFields.find(key(n));setRectField(*state,n,v==drawable->instanceFields.end()?0:static_cast<int32_t>(v->second.bits));}
        result={DexValueKind::ObjectReference,rect};return core::Status::ok();}
    if(reference.name=="copyBounds"&&reference.prototypeDescriptor=="(Landroid/graphics/Rect;)V"&&request.argumentWords.size()==2){
        auto* rect=mutableObject(request.argumentWords[1]);if(rect==nullptr||rect->classDescriptor!=kRect)return invalid("Drawable.copyBounds requires Rect");
        for(auto n:{"left","top","right","bottom"}){auto v=drawable->instanceFields.find(key(n));setRectField(*rect,n,v==drawable->instanceFields.end()?0:static_cast<int32_t>(v->second.bits));}
        result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="setTintList"&&reference.prototypeDescriptor=="(Landroid/content/res/ColorStateList;)V"&&request.argumentWords.size()==2){
        if(request.argumentWords[1]!=0){const auto* tint=object(request.argumentWords[1]);if(tint==nullptr||tint->classDescriptor!="Landroid/content/res/ColorStateList;")return invalid("Drawable.setTintList requires ColorStateList or null");}
        drawable->instanceFields[key("tintList")]={DexValueKind::ObjectReference,request.argumentWords[1]};result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="setTint"&&reference.prototypeDescriptor=="(I)V"&&request.argumentWords.size()==2){
        AndroidObjectHandle tint=0;auto status=materializeColorStateList(0x1cu,request.argumentWords[1],tint);if(!status)return status;drawable=mutableObject(request.argumentWords[0]);if(drawable==nullptr)return invalid("Drawable became invalid while setting tint");
        drawable->instanceFields[key("tintList")]={DexValueKind::ObjectReference,tint};result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="setTintMode"&&reference.prototypeDescriptor=="(Landroid/graphics/PorterDuff$Mode;)V"&&request.argumentWords.size()==2){
        if(request.argumentWords[1]!=0){const auto* mode=object(request.argumentWords[1]);if(mode==nullptr||mode->classDescriptor!="Landroid/graphics/PorterDuff$Mode;")return invalid("Drawable.setTintMode requires PorterDuff.Mode or null");}
        drawable->instanceFields[key("tintMode")]={DexValueKind::ObjectReference,request.argumentWords[1]};result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="clearColorFilter"&&reference.prototypeDescriptor=="()V"){
        drawable->instanceFields.erase("generated:Landroid/graphics/drawable/Drawable;:colorFilter");
        drawable->instanceFields.erase(key("colorFilterColor"));drawable->instanceFields.erase(key("colorFilterMode"));result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="setColorFilter"&&reference.prototypeDescriptor=="(ILandroid/graphics/PorterDuff$Mode;)V"&&request.argumentWords.size()==3){
        if(request.argumentWords[2]!=0){const auto* mode=object(request.argumentWords[2]);if(mode==nullptr||mode->classDescriptor!="Landroid/graphics/PorterDuff$Mode;")return invalid("Drawable.setColorFilter requires PorterDuff.Mode");}
        drawable->instanceFields[key("colorFilterColor")]={DexValueKind::Int32,request.argumentWords[1]};drawable->instanceFields[key("colorFilterMode")]={DexValueKind::ObjectReference,request.argumentWords[2]};
        drawable->instanceFields.erase("generated:Landroid/graphics/drawable/Drawable;:colorFilter");result.kind=DexValueKind::Void;return core::Status::ok();}
    if((reference.name=="setDither"||reference.name=="setFilterBitmap")&&reference.prototypeDescriptor=="(Z)V"&&request.argumentWords.size()==2){
        drawable->instanceFields[key(reference.name=="setDither"?"dither":"filterBitmap")]={DexValueKind::Int32,request.argumentWords[1]?1u:0u};result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="setChangingConfigurations"&&reference.prototypeDescriptor=="(I)V"&&request.argumentWords.size()==2){drawable->instanceFields[key("changingConfigurations")]={DexValueKind::Int32,request.argumentWords[1]};result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="setHotspot"&&reference.prototypeDescriptor=="(FF)V"&&request.argumentWords.size()==3){drawable->instanceFields[key("hotspotX")]={DexValueKind::Int32,request.argumentWords[1]};drawable->instanceFields[key("hotspotY")]={DexValueKind::Int32,request.argumentWords[2]};result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="setHotspotBounds"&&reference.prototypeDescriptor=="(IIII)V"&&request.argumentWords.size()==5){
        for(size_t i=0;i<4;++i)drawable->instanceFields[key(i==0?"hotspotLeft":i==1?"hotspotTop":i==2?"hotspotRight":"hotspotBottom")]={DexValueKind::Int32,request.argumentWords[i+1]};result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="getHotspotBounds"&&reference.prototypeDescriptor=="(Landroid/graphics/Rect;)V"&&request.argumentWords.size()==2){
        auto* rect=mutableObject(request.argumentWords[1]);if(rect==nullptr||rect->classDescriptor!=kRect)return invalid("Drawable.getHotspotBounds requires Rect");
        const char* keys[]{"hotspotLeft","hotspotTop","hotspotRight","hotspotBottom"};const char* names[]{"left","top","right","bottom"};for(size_t i=0;i<4;++i){auto f=drawable->instanceFields.find(key(keys[i]));setRectField(*rect,names[i],f==drawable->instanceFields.end()?0:static_cast<int32_t>(f->second.bits));}result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="getLayoutDirection"&&reference.prototypeDescriptor=="()I"){auto f=drawable->instanceFields.find(key("layoutDirection"));result={DexValueKind::Int32,f==drawable->instanceFields.end()?0u:f->second.bits};return core::Status::ok();}
    if(reference.name=="setLayoutDirection"&&reference.prototypeDescriptor=="(I)Z"&&request.argumentWords.size()==2){
        if(request.argumentWords[1]>1u)return invalid("Drawable.setLayoutDirection requires LTR or RTL");auto f=drawable->instanceFields.find(key("layoutDirection"));const uint32_t old=f==drawable->instanceFields.end()?0u:static_cast<uint32_t>(f->second.bits);drawable->instanceFields[key("layoutDirection")]={DexValueKind::Int32,request.argumentWords[1]};result={DexValueKind::Int32,old!=request.argumentWords[1]?1u:0u};return core::Status::ok();}
    if(reference.name=="isStateful"&&reference.prototypeDescriptor=="()Z"){
        bool stateful=false;auto f=drawable->instanceFields.find(key("tintList"));if(f!=drawable->instanceFields.end()&&f->second.bits!=0){const auto* tint=object(static_cast<AndroidObjectHandle>(f->second.bits));if(tint!=nullptr){for(auto h:tint->objectList){const auto* spec=object(h);if(spec!=nullptr&&!spec->arrayElements.empty()){stateful=true;break;}}}}
        result={DexValueKind::Int32,stateful?1u:0u};return core::Status::ok();}
    if(reference.name=="jumpToCurrentState"&&reference.prototypeDescriptor=="()V"){result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="getIntrinsicWidth"&&reference.prototypeDescriptor=="()I"){result={DexValueKind::Int32,static_cast<uint32_t>(-1)};return core::Status::ok();}
    if(reference.name=="getIntrinsicHeight"&&reference.prototypeDescriptor=="()I"){result={DexValueKind::Int32,static_cast<uint32_t>(-1)};return core::Status::ok();}
    if(reference.name=="getMinimumWidth"&&reference.prototypeDescriptor=="()I"){result={DexValueKind::Int32,0u};return core::Status::ok();}
    if(reference.name=="getMinimumHeight"&&reference.prototypeDescriptor=="()I"){result={DexValueKind::Int32,0u};return core::Status::ok();}
    if(reference.name=="getPadding"&&reference.prototypeDescriptor=="(Landroid/graphics/Rect;)Z"&&request.argumentWords.size()==2){auto* rect=mutableObject(request.argumentWords[1]);if(rect==nullptr||rect->classDescriptor!=kRect)return invalid("Drawable.getPadding requires Rect");for(auto n:{"left","top","right","bottom"})setRectField(*rect,n,0);result={DexValueKind::Int32,0u};return core::Status::ok();}
    handled=false;return core::Status::ok();
}

}  // namespace mosaic::android
