#include "../../../core/AndroidExecutionInternal.h"

namespace mosaic::android {
using namespace execution_detail;
namespace {
constexpr std::string_view kRegion = "Landroid/graphics/Region;";
constexpr std::string_view kRect = "Landroid/graphics/Rect;";
std::string key(std::string_view n) { return std::string("android.graphics.Region:") + std::string(n); }
int32_t value(const AndroidObjectInfo& r, std::string_view n) {
    auto it=r.instanceFields.find(key(n)); return it==r.instanceFields.end()?0:static_cast<int32_t>(it->second.bits);
}
void setValue(AndroidObjectInfo& r,std::string_view n,int32_t v){r.instanceFields[key(n)]={DexValueKind::Int32,static_cast<uint32_t>(v)};}
void setBounds(AndroidObjectInfo& r,int32_t l,int32_t t,int32_t rr,int32_t b){setValue(r,"left",l);setValue(r,"top",t);setValue(r,"right",rr);setValue(r,"bottom",b);}
bool empty(const AndroidObjectInfo& r){return value(r,"left")>=value(r,"right")||value(r,"top")>=value(r,"bottom");}
int32_t rectField(const AndroidObjectInfo& r,std::string_view n){const std::string k=std::string(kRect)+"->"+std::string(n)+":I";auto it=r.instanceFields.find(k);return it==r.instanceFields.end()?0:static_cast<int32_t>(it->second.bits);}
void setRectField(AndroidObjectInfo& r,std::string_view n,int32_t v){r.instanceFields[std::string(kRect)+"->"+std::string(n)+":I"]={DexValueKind::Int32,static_cast<uint32_t>(v)};}
}

core::Status AndroidExecutionContext::dispatchAndroidRegionSemantics(
    const DexMethodReference& reference,const DexInvokeRequest& request,
    DexResult& result,bool& handled){
    handled=false;
    if(reference.classDescriptor!=kRegion||request.argumentWords.empty()) return core::Status::ok();
    auto* region=mutableObject(request.argumentWords[0]);
    if(region==nullptr||region->classDescriptor!=kRegion) return invalid("Region receiver is invalid");
    handled=true;
    if(reference.name=="<init>"&&reference.prototypeDescriptor=="()V"){setBounds(*region,0,0,0,0);result.kind=DexValueKind::Void;return core::Status::ok();}
    if((reference.name=="<init>"||reference.name=="set")&&reference.prototypeDescriptor=="(Landroid/graphics/Rect;)Z"&&request.argumentWords.size()==2){
        const auto* rect=object(request.argumentWords[1]); if(rect==nullptr||rect->classDescriptor!=kRect) return invalid("Region Rect source is invalid");
        setBounds(*region,rectField(*rect,"left"),rectField(*rect,"top"),rectField(*rect,"right"),rectField(*rect,"bottom"));
        result={DexValueKind::Int32,empty(*region)?0u:1u}; return core::Status::ok();
    }
    if(reference.name=="set"&&reference.prototypeDescriptor=="(IIII)Z"&&request.argumentWords.size()==5){
        setBounds(*region,static_cast<int32_t>(request.argumentWords[1]),static_cast<int32_t>(request.argumentWords[2]),static_cast<int32_t>(request.argumentWords[3]),static_cast<int32_t>(request.argumentWords[4]));
        result={DexValueKind::Int32,empty(*region)?0u:1u};return core::Status::ok();
    }
    if(reference.name=="setEmpty"&&reference.prototypeDescriptor=="()V"){setBounds(*region,0,0,0,0);result.kind=DexValueKind::Void;return core::Status::ok();}
    if(reference.name=="isEmpty"&&reference.prototypeDescriptor=="()Z"){result={DexValueKind::Int32,empty(*region)?1u:0u};return core::Status::ok();}
    if(reference.name=="contains"&&reference.prototypeDescriptor=="(II)Z"&&request.argumentWords.size()==3){const int32_t x=static_cast<int32_t>(request.argumentWords[1]),y=static_cast<int32_t>(request.argumentWords[2]);const bool c=x>=value(*region,"left")&&x<value(*region,"right")&&y>=value(*region,"top")&&y<value(*region,"bottom");result={DexValueKind::Int32,c?1u:0u};return core::Status::ok();}
    if(reference.name=="getBounds"&&reference.prototypeDescriptor=="()Landroid/graphics/Rect;"){
        AndroidObjectHandle h=0;auto status=allocateObject(kRect,h);if(!status)return status;auto* rect=mutableObject(h);if(rect==nullptr)return invalid("Region.getBounds Rect allocation lost state");for(auto n:{"left","top","right","bottom"})setRectField(*rect,n,value(*region,n));result={DexValueKind::ObjectReference,h};return core::Status::ok();}
    if(reference.name=="getBounds"&&reference.prototypeDescriptor=="(Landroid/graphics/Rect;)Z"&&request.argumentWords.size()==2){auto* rect=mutableObject(request.argumentWords[1]);if(rect==nullptr||rect->classDescriptor!=kRect)return invalid("Region.getBounds target is invalid");for(auto n:{"left","top","right","bottom"})setRectField(*rect,n,value(*region,n));result={DexValueKind::Int32,empty(*region)?0u:1u};return core::Status::ok();}
    if(reference.name=="setPath"&&reference.prototypeDescriptor=="(Landroid/graphics/Path;Landroid/graphics/Region;)Z"&&request.argumentWords.size()==3){
        const auto* path=object(request.argumentWords[1]);const auto* clip=object(request.argumentWords[2]);if(path==nullptr||path->classDescriptor!="Landroid/graphics/Path;"||clip==nullptr||clip->classDescriptor!=kRegion)return invalid("Region.setPath arguments are invalid");
        if(path->arrayElements.empty()){setBounds(*region,0,0,0,0);result={DexValueKind::Int32,0};return core::Status::ok();}
        setBounds(*region,value(*clip,"left"),value(*clip,"top"),value(*clip,"right"),value(*clip,"bottom"));result={DexValueKind::Int32,empty(*region)?0u:1u};return core::Status::ok();}
    handled=false;return core::Status::ok();
}

}  // namespace mosaic::android
