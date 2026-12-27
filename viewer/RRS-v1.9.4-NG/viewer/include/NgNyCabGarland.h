#pragma once
#include "NgNyProfile.h"
#include <atomic>
#include <array>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <map>
#include <vector>
#include <vsg/all.h>
#include <vsg/utils/PropagateDynamicObjects.h>
#include <vsg/utils/ComputeBounds.h>
namespace ngny {
// Modes are purely a local visual preference. Slow cycles avoid rapid flashing.
enum class Mode:int { steady, breath, alternating, wave, slowBlink, off, count };
inline std::atomic<int> requested{int(Mode::steady)}, recording{int(Mode::steady)};
inline std::array<float,4> levels{1,1,1,1};
// Independent surface illumination, not bulb emissivity. Default is a quarter of 1.0.2.
inline std::atomic<int> ambientPercent{25};
inline int ambientBrightness(){return ambientPercent.load(std::memory_order_relaxed);}
inline void setAmbientBrightness(int percent){ambientPercent.store(std::clamp(percent,0,100),std::memory_order_relaxed);}
inline Mode mode(){return Mode(requested.load(std::memory_order_relaxed));}
inline bool enabled(){return mode()!=Mode::off;}
inline void setMode(Mode m){if(int(m)>=0&&int(m)<int(Mode::count))requested.store(int(m),std::memory_order_relaxed);}
inline void setEnabled(bool value){setMode(value?Mode::steady:Mode::off);}
inline Mode cycle(){auto m=Mode((int(mode())+1)%int(Mode::count));setMode(m);return m;}
inline const char* modeName(Mode m){switch(m){case Mode::steady:return "steady";case Mode::breath:return "breath";case Mode::alternating:return "alternating";case Mode::wave:return "wave";case Mode::slowBlink:return "slow blink";default:return "off";}}
inline unsigned phaseOf(const std::string& n){const auto z=n.size();if(z>=3&&n[z-3]=='_'&&n[z-2]=='P'&&n[z-1]>='0'&&n[z-1]<='3')return unsigned(n[z-1]-'0');return 0;}
inline float smooth(float u){u=std::clamp(u,0.f,1.f);return u*u*(3.f-2.f*u);}
inline float level(Mode m,double seconds,unsigned phase){
    constexpr double pi=3.14159265358979323846;
    phase%=4;seconds=std::max(0.,seconds);
    switch(m){
       case Mode::steady:return 1.f;
       case Mode::breath:return .08f+.92f*float(.5+.5*std::cos(seconds*2*pi/4.8));
       case Mode::alternating:{float x=float(std::fmod(seconds,3.2));float a=x<1.3f?1.f:x<1.6f?1-smooth((x-1.3f)/.3f):x<2.9f?0.f:smooth((x-2.9f)/.3f);return phase%2?.06f+.94f*(1-a):.06f+.94f*a;}
       case Mode::wave:{float w=float(.5+.5*std::cos(seconds*2*pi/4.0-double(phase)*pi/2));return .08f+.92f*w*w;}
       case Mode::slowBlink:{float x=float(std::fmod(seconds,3.6));return x<1.65f?1.f:x<1.95f?1-smooth((x-1.65f)/.3f):x<3.3f?0.f:smooth((x-3.3f)/.3f);}
       default:return 0.f;
    }
}
// commit before recordAndSubmit, on the same thread as the existing material animations.
inline void commitFrameAt(double seconds){
    auto m=mode();recording.store(int(m),std::memory_order_relaxed);
    for(unsigned p=0;p<4;++p)levels[p]=level(m,seconds,p);
}
inline void commitFrame(){
    using clock=std::chrono::steady_clock;
    static auto start=clock::now();static Mode previous=Mode::steady;
    const auto now=clock::now();if(previous!=mode()){previous=mode();start=now;}
    commitFrameAt(std::chrono::duration<double>(now-start).count());
}
struct MaterialEntry {vsg::ref_ptr<vsg::PbrMaterialValue> value;vsg::PbrMaterial base;unsigned phase=0;float last=1.f;};
struct Center {vsg::dvec3 local;unsigned phase;};
class Rig final:public vsg::Inherit<vsg::Object,Rig>{
public:
    std::vector<MaterialEntry> materials;
    std::vector<Center> centers;
    void update(){
       for(auto& e:materials){float a=levels[e.phase];if(std::abs(a-e.last)<.005f&&a!=0.f&&a!=1.f)continue;if(a==e.last)continue;e.last=a;
           auto& v=e.value->value();v=e.base;
           // Emission scales smoothly. Halo uses BLEND alpha, bulb mesh also dims
           // base RGB to reveal its static physical holder at low brightness.
           v.emissiveFactor.r*=a;v.emissiveFactor.g*=a;v.emissiveFactor.b*=a;
           v.baseColorFactor.r*=a;v.baseColorFactor.g*=a;v.baseColorFactor.b*=a;
           v.baseColorFactor.a*=a;e.value->dirty();
       }
    }
};
inline constexpr char rigKey[]="ngNyCabGarlandRigV2";
class GarlandGate final:public vsg::Inherit<vsg::Group,GarlandGate>{
public:
    using Inherit::accept;
    unsigned phase=0;
    GarlandGate()=default;
    GarlandGate(const GarlandGate& rhs,const vsg::CopyOp& op={}):Inherit(rhs,op),phase(rhs.phase){}
    vsg::ref_ptr<vsg::Object> clone(const vsg::CopyOp& op={})const override{return GarlandGate::create(*this,op);}
    // OFF skips recording only, never compilation. At zero brightness no
    // luminous geometry drawn, but physical static holders remain present.
    void accept(vsg::RecordTraversal& v)const override{
        if(recording.load(std::memory_order_relaxed)!=int(Mode::off)&&levels[phase]>.001f)v.apply(static_cast<const vsg::Group&>(*this));
    }
protected:~GarlandGate()override=default;
};
inline std::string nodeName(const vsg::Node& node){std::string n;if(!node.getValue("name",n))node.getValue("Name",n);return n;}
class FindPbr final:public vsg::Inherit<vsg::Visitor,FindPbr>{
public:
    std::map<const vsg::Object*,vsg::ref_ptr<vsg::PbrMaterialValue>> values;
    void apply(vsg::Object& o)override{o.traverse(*this);}
    void apply(vsg::DescriptorBuffer& db)override{
        for(auto& b:db.bufferInfoList)if(b)if(auto p=b->data.cast<vsg::PbrMaterialValue>())
            if(!values.count(p.get()))values.emplace(p.get(),p);
    }
};
// Exact same copy-propagation approach as RRS's stock ProcMaterialAnimation.
// Independent material/descriptor branch per phase, stock graph/images/buffers untouched.
inline vsg::ref_ptr<vsg::Node> copyMaterials(vsg::ref_ptr<vsg::Node> node,unsigned phase,Rig& rig){
    FindPbr finder;node->accept(finder);
    if(finder.values.empty())return node;
    auto pdo=vsg::PropagateDynamicObjects::create();vsg::CopyOp op;auto dup=op.duplicate=new vsg::Duplicate;
    for(auto& kv:finder.values){auto p=kv.second;auto data=vsg::PbrMaterialValue::create(p->value());data->properties=p->properties;data->properties.dataVariance=vsg::DYNAMIC_DATA;
        pdo->tag(p.get());dup->insert(p.get(),data);rig.materials.push_back({data,p->value(),phase,1.f});}
    node->traverse(*pdo);for(auto* d:pdo->dynamicObjects)if(!dup->contains(d))dup->insert(d);
    dup->insert(node.get());return op(node);
}
inline vsg::ref_ptr<vsg::Node> installRec(vsg::ref_ptr<vsg::Node> node,std::size_t& count,Rig& rig,const vsg::dmat4& parent={}){
    if(!node||node.cast<GarlandGate>())return node;
    if(garlandName(nodeName(*node))){
        auto phase=phaseOf(nodeName(*node));auto g=GarlandGate::create();g->phase=phase;
        vsg::ComputeBounds bounds;bounds.useNodeBounds=false;node->accept(bounds);
        if(bounds.bounds.valid()){auto mid=(bounds.bounds.min+bounds.bounds.max)*.5;auto p=parent*mid;
            if(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z))rig.centers.push_back({p,phase});}
        g->addChild(copyMaterials(node,phase,rig));++count;return g;
    }
    auto matrix=parent;
    if(auto tr=node.cast<vsg::MatrixTransform>())matrix=parent*tr->matrix;
    if(auto group=node.cast<vsg::Group>()){
        vsg::ref_ptr<vsg::Node> copy;
        for(std::size_t i=0;i<group->children.size();++i){
            auto next=installRec(group->children[i],count,rig,matrix);
            if(next!=group->children[i]){if(!copy)copy=node->clone().cast<vsg::Node>();copy.cast<vsg::Group>()->children[i]=next;}
        }
        return copy?copy:node;
    }
    if(auto cull=node.cast<vsg::CullNode>()){
        auto next=installRec(cull->child,count,rig,matrix);if(next!=cull->child){auto c=cull->clone().cast<vsg::CullNode>();c->child=next;return c;}
    }else if(auto sw=node.cast<vsg::Switch>()){
        vsg::ref_ptr<vsg::Switch> copy;
        for(std::size_t i=0;i<sw->children.size();++i){auto next=installRec(sw->children[i].node,count,rig,matrix);
            if(next!=sw->children[i].node){if(!copy)copy=sw->clone().cast<vsg::Switch>();copy->children[i].node=next;}}
        if(copy)return copy;
    }else if(auto lod=node.cast<vsg::LOD>()){
        vsg::ref_ptr<vsg::LOD> copy;
        for(std::size_t i=0;i<lod->children.size();++i){auto next=installRec(lod->children[i].node,count,rig,matrix);
            if(next!=lod->children[i].node){if(!copy)copy=lod->clone().cast<vsg::LOD>();copy->children[i].node=next;}}
        if(copy)return copy;
    }
    return node;
}
inline vsg::ref_ptr<vsg::Node> install(vsg::ref_ptr<vsg::Node> node,const std::string& actualPath,std::size_t& count){
    count=0;if(!holidayModel(actualPath))return node;
    auto rig=Rig::create();auto next=installRec(node,count,*rig);
    if(count&&next)next->setObject(rigKey,rig);
    return next;
}
// At most 2 warm low-intensity sources in the active cab; never on remote
// vehicles, never in exterior camera. Position derived from actual named mesh
// bounds, not guessed vehicle names. No shadow or per-bulb light.
class LocalLights {
    vsg::ref_ptr<vsg::Switch> root=vsg::Switch::create();
    std::array<vsg::ref_ptr<vsg::PointLight>,2> light;
public:
    LocalLights(){for(auto& l:light){l=vsg::PointLight::create();l->name="NG local festive cab glow";l->color={1.f,.68f,.36f};l->radius=.35;l->intensity=0.f;root->addChild(false,l);}}
    vsg::ref_ptr<vsg::Node> node(){return root;}
    void update(const std::vector<Center>& centers,const vsg::dmat4& transform,const vsg::dvec3& eye,bool active){
        root->setAllChildren(false);const float scale=.45f*float(ambientBrightness())/100.f;
        if(!active||centers.empty()||recording.load()==int(Mode::off)||scale<=0.f)return;
        // Bounded nearest-two selection; no temporary allocation/sort or square root per frame.
        struct Candidate{vsg::dvec3 point{};float intensity=0.f;double dist2=10.;};std::array<Candidate,2> nearby{};
        for(const auto& c:centers){const auto p=transform*c.local;const auto d=p-eye;const double d2=vsg::dot(d,d);
            const float a=levels[c.phase];if(d2>9.0||a<=.01f)continue;const Candidate cur{p,scale*a,d2};
            if(d2<nearby[0].dist2){nearby[1]=nearby[0];nearby[0]=cur;}else if(d2<nearby[1].dist2)nearby[1]=cur;}
        for(size_t i=0;i<light.size();++i)if(nearby[i].intensity>0.f){light[i]->position=nearby[i].point;light[i]->intensity=nearby[i].intensity;root->children[i].mask=vsg::MASK_ALL;}
    }
    void hide(){root->setAllChildren(false);}
};
inline LocalLights& localLights(){static LocalLights lights;return lights;}
}
