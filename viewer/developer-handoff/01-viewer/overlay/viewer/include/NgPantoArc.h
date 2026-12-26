#pragma once
#include <vsg/all.h>
#include <vsg/utils/ComputeBounds.h>
#include <vsg/utils/LineSegmentIntersector.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "VehicleExterior.h"
#include "Logger.h"
#include "NgArcRisk.h"

// Visual-only RRS NG effect. Never changes the simulator, current, switch or animation.
namespace ngarc {
inline bool endsWith(const std::string& value,const std::string& suffix){return value.size()>=suffix.size()&&value.compare(value.size()-suffix.size(),suffix.size(),suffix)==0;}
constexpr float maxHeight=.415f,contactHeight=maxHeight*.999f;
inline bool finite(double x){std::uint64_t b;std::memcpy(&b,&x,8);return (b&UINT64_C(0x7ff0000000000000))!=UINT64_C(0x7ff0000000000000);}
inline bool finite(vsg::dvec3 p){return finite(p.x)&&finite(p.y)&&finite(p.z);}
inline std::string lower(std::string p){std::replace(p.begin(),p.end(),'\\','/');std::transform(p.begin(),p.end(),p.begin(),[](unsigned char c){return char(std::tolower(c));});return p;}
inline bool wireCandidate(const std::string& path){
    auto p=lower(path);auto slash=p.find_last_of('/');auto n=p.substr(slash==std::string::npos?0:slash+1);
    // Actual route contact-wire families, not DPR feeders, poles, consoles.
    return n.rfind("wire",0)==0&&(endsWith(n,".gltf")||endsWith(n,".glb"));
}
inline bool validHeight(float h,float limit=maxHeight){return finite(h)&&finite(limit)&&limit>.1f&&h>=-0.002f&&h<=limit+.006f;}
inline float advanceWetness(float current,float rain,float dt,bool winter){
    if(winter||!finite(current)||!finite(rain)||!finite(dt))return 0.f;
    float target=std::clamp(rain*1.35f,0.f,1.f);
    float k=1.f-std::exp(-std::clamp(dt,0.f,.25f)/(target>current?5.f:24.f));
    return std::clamp(current+(target-current)*k,0.f,1.f);
}
struct ArcAppearance{float radius,opacity,night;};
inline ArcAppearance appearance(int quality,double dist,float remaining,float sunAltitude,bool rainy){
    if(!finite(dist)||!finite(remaining)||!finite(sunAltitude)||dist<0||dist>=80||remaining<=0)return {0,0,0};
    float night=std::clamp((8.f-sunAltitude)/15.f,0.f,1.f);
    float near=quality==0?.23f:quality==1?.25f:.29f;
    // Maintain a compact perceptible core at distance, instead of invisibly
    // sub-pixel blue alpha. Night glow is larger than daylight.
    float radius=std::clamp(std::max(near,float(dist)*.0042f)+night*.075f,.22f,.43f);
    if(rainy)radius*=.87f;
    float fade=float(std::clamp((80.-dist)/18.,0.,1.));
    float opacity=std::min(1.f,remaining/.085f)*fade*(rainy?.82f:.98f);
    opacity*=.96f+.04f*night;
    return {radius,opacity,night};
}
inline float flashLightIntensity(float night,float opacity){
    // One short non-shadowed point light; no persistent lamp and no extra
    // shadow maps. Night-only soft illumination of nearby steel/snow.
    return 14.f*std::clamp(night,0.f,1.f)*std::clamp(opacity,0.f,1.f);
}
struct Trigger {
    bool initialized=false,armed=false,up=false,smallBurst=false,raiseBurst=false;
    float pending=0,active=0,cooldown=0,time=0;
    uint32_t sequence=0;
    void reset(){*this=Trigger{};}
    static float interval(uint32_t seed,uint32_t seq){
        uint32_t h=seed^(seq*0x9e3779b9u);h^=h>>16;h*=0x7feb352du;h^=h>>15;
        return 25.f+20.f*float(h&65535u)/65535.f;
    }
    bool due(float dt,const ContactConditions& c)const{return initialized&&cooldown<=dt*candidateRate(c);}
    // Current state is real; weather/contact-margin risk is visual only, not a
    // direct simulation of collector-force or actual electrical interruption.
    bool step(float raw,float dt,const ContactConditions& c,bool movingPowered,bool wire,bool freshProbe,uint32_t seed,float limit=maxHeight){
        if(!validHeight(raw,limit)){reset();return false;}
        dt=std::clamp(dt,0.f,.1f);time+=dt;active=std::max(0.f,active-dt);
        pending=std::max(0.f,pending-dt);
        bool contact=raw>=limit*.999f;
        const bool icy=c.winter&&finite(c.ice)&&c.ice>=.2f;
        if(!initialized){initialized=true;up=contact;armed=raw<limit*.995f;cooldown=interval(seed,sequence);return false;}
        if(raw<limit*.995f){armed=true;up=false;pending=0;active=0;}
        if(contact&&!up){if(armed){if(icy)pending=.8f;armed=false;}up=true;}
        if(!contact){active=0;return false;}
        if(movingPowered)cooldown=std::max(0.f,cooldown-dt*candidateRate(c));
        if(!wire)active=0;
        if(pending>0&&icy&&wire&&freshProbe){pending=0;active=.20f;raiseBurst=true;smallBurst=false;cooldown=interval(seed,++sequence);return true;}
        if(movingPowered&&cooldown<=0&&freshProbe){
            // Every attempted candidate consumes its budget, even with no wire.
            // No per-frame retry storm when geometry is absent.
            cooldown=interval(seed,++sequence);
            if(wire&&arcEligible(c)){
                active=c.winter?.16f:.12f;smallBurst=!c.winter;raiseBurst=false;return true;
            }
        }
        return false;
    }
};
struct Shoe {
    std::vector<const vsg::Transform*> path;
    vsg::dbox local;
    bool valid=false;
};
class ShoeFinder : public vsg::ConstVisitor {
public:
    std::array<Shoe,2> shoes;
    std::vector<const vsg::Transform*> stack;
    void check(const vsg::Node& n){
        std::string name;n.getValue("name",name);if(name.empty())n.getValue("Name",name);
        int i=name=="Pant1_main"?0:name=="Pant2_main"?1:-1;
        if(i<0||shoes[i].valid)return;
        vsg::ComputeBounds cb;cb.useNodeBounds=false;n.accept(cb);
        if(!cb.bounds.valid())return;
        shoes[i]={stack,cb.bounds,true};
    }
    void apply(const vsg::Node& n)override {check(n);n.traverse(*this);}
    void apply(const vsg::Group& n)override {check(n);n.traverse(*this);}
    void apply(const vsg::Transform& n)override {check(n);stack.push_back(&n);n.traverse(*this);stack.pop_back();}
    void apply(const vsg::MatrixTransform& n)override {apply(static_cast<const vsg::Transform&>(n));}
    void apply(const vsg::PagedLOD& n)override {if(n.children[0].node)n.children[0].node->accept(*this);}
};
struct ShoeSpan {vsg::dvec3 center,right,forward,up;double halfWidth=0,halfDepth=0;bool valid=false;};
inline ShoeSpan span(const Shoe& shoe,vsg::dvec3 right,vsg::dvec3 forward,vsg::dvec3 up){
    if(!shoe.valid||!finite(right)||!finite(forward)||!finite(up))return {};
    vsg::dmat4 matrix;for(auto* t:shoe.path)matrix=t->transform(matrix);
    double r0=1e30,r1=-1e30,f0=r0,f1=r1,z=-1e30;
    for(int k=0;k<8;++k){
        auto p=matrix*vsg::dvec3(k&1?shoe.local.max.x:shoe.local.min.x,k&2?shoe.local.max.y:shoe.local.min.y,k&4?shoe.local.max.z:shoe.local.min.z);
        if(!finite(p))return {};
        const auto r=vsg::dot(p,right),f=vsg::dot(p,forward),h=vsg::dot(p,up);
        r0=std::min(r0,r);r1=std::max(r1,r);f0=std::min(f0,f);f1=std::max(f1,f);z=std::max(z,h);
    }
    const double rw=(r1-r0)*.5,fw=(f1-f0)*.5;
    if(rw<.12||rw>1.8||fw<.015||fw>1.2)return {};
    return {right*((r0+r1)*.5)+forward*((f0+f1)*.5)+up*z,right,forward,up,rw,fw,true};
}

struct ProbeDiagnostic {
    size_t nearby=0,loaded=0,eligible=0,rays=0;
    bool nearestValid=false;
    double nearestDistance=1e30;
    vsg::dvec3 nearestMin{},nearestMax{};
    std::string nearestModel;
};
class WireIndex {
    struct Placement{vsg::ref_ptr<vsg::MatrixTransform> instance;vsg::ref_ptr<vsg::PagedLOD> model;vsg::dvec3 origin;double radius;};
    struct Bounds{const vsg::Node* child=nullptr;vsg::dbox local;};
    std::vector<Placement> all;std::map<std::pair<int,int>,std::vector<size_t>> grid;std::vector<size_t> wide;
    std::map<const vsg::PagedLOD*,Bounds> bounds;
    static int cell(double x){return int(std::floor(x/32.0));}
    static vsg::dbox worldBox(const vsg::dbox& b,const vsg::dmat4& m){
        vsg::dbox out;if(!b.valid())return out;
        for(int i=0;i<8;i++)out.add(m*vsg::dvec3(i&1?b.max.x:b.min.x,i&2?b.max.y:b.min.y,i&4?b.max.z:b.min.z));return out;
    }
public:
    size_t rays=0;
    ProbeDiagnostic lastProbe;
    void add(vsg::ref_ptr<vsg::MatrixTransform> m,vsg::ref_ptr<vsg::PagedLOD> model,double radius){
        if(!m||!model||!finite(radius)||radius<=0)return;auto p=vsg::dvec3(m->matrix[3][0],m->matrix[3][1],m->matrix[3][2]);if(!finite(p))return;
        radius=std::clamp(radius,4.,5000.);size_t i=all.size();all.push_back({m,model,p,radius});
        int x0=cell(p.x-radius),x1=cell(p.x+radius),y0=cell(p.y-radius),y1=cell(p.y+radius);
        if((x1-x0+1)*(y1-y0+1)>256){wide.push_back(i);return;}
        for(int x=x0;x<=x1;x++)for(int y=y0;y<=y1;y++)grid[{x,y}].push_back(i);
    }
    size_t count()const{return all.size();}
    // Real loaded triangles only; the wire can be a vertical alpha ribbon, so
    // use short cross-shoe horizontal rays, never a guess from model origin.
    bool contact(const ShoeSpan& s,vsg::dvec3& point){
        lastProbe={};
        if(!s.valid)return false;
        std::vector<size_t> ids=wide;
        for(int x=cell(s.center.x-2);x<=cell(s.center.x+2);x++)for(int y=cell(s.center.y-2);y<=cell(s.center.y+2);y++){
            auto it=grid.find({x,y});if(it!=grid.end())ids.insert(ids.end(),it->second.begin(),it->second.end());}
        std::sort(ids.begin(),ids.end());ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
        struct Cand{size_t i;double dist;};std::vector<Cand> cs;
        for(auto i:ids){auto& p=all[i];auto delta=p.origin-s.center;if(std::abs(delta.x)>p.radius+2||std::abs(delta.y)>p.radius+2||std::abs(delta.z)>p.radius+2)continue;
            lastProbe.nearby++;
            auto child=p.model->children[0].node;if(!child)continue;
            lastProbe.loaded++;
            auto& cache=bounds[p.model.get()];if(cache.child!=child.get()){vsg::ComputeBounds cb;cb.useNodeBounds=false;child->accept(cb);cache={child.get(),cb.bounds};}
            auto b=worldBox(cache.local,p.instance->matrix);
            if(b.valid()){
                auto axisDistance=[](double x,double lo,double hi){return std::max({lo-x,x-hi,0.0});};
                double d=std::sqrt(std::pow(axisDistance(s.center.x,b.min.x,b.max.x),2)+std::pow(axisDistance(s.center.y,b.min.y,b.max.y),2)+std::pow(axisDistance(s.center.z,b.min.z,b.max.z),2));
                if(d<lastProbe.nearestDistance){auto path=lower(p.model->filename.string());auto sep=path.find_last_of('/');lastProbe.nearestModel=path.substr(sep==std::string::npos?0:sep+1);lastProbe.nearestValid=true;lastProbe.nearestDistance=d;lastProbe.nearestMin=b.min;lastProbe.nearestMax=b.max;}
            }
            if(!b.valid()||b.min.x>s.center.x+2||b.max.x<s.center.x-2||b.min.y>s.center.y+2||b.max.y<s.center.y-2||b.min.z>s.center.z+.35||b.max.z<s.center.z-.35)continue;
            double dist=std::abs(b.min.z-s.center.z);cs.push_back({i,dist});lastProbe.eligible++;
        }
        std::sort(cs.begin(),cs.end(),[](auto a,auto b){return a.dist<b.dist;});if(cs.size()>6)cs.resize(6);
        // Offsets prioritise the actual top of the measured collector head.
        bool found=false;double best=1e30;
        for(auto c:cs)for(double dz:{0.,.01,-.01,.02,-.02,.03,-.03,.04,-.04,.05,-.05,.06,-.06,.07,-.07,.08,-.08,.09,-.09,.10,-.10,.11,-.11,.12,-.12,.13,-.13,.14,-.14,.15,-.15})for(double along:{0.,.06,-.06}){
            auto center=s.center+s.up*dz+s.forward*along;
            auto a=center-s.right*s.halfWidth,b=center+s.right*s.halfWidth;
            auto ray=vsg::LineSegmentIntersector::create(a,b);all[c.i].instance->accept(*ray);rays++;lastProbe.rays++;
            for(auto& hit:ray->intersections)if(hit&&finite(hit->worldIntersection)){
                const auto d=hit->worldIntersection-s.center;
                const double up=std::abs(vsg::dot(d,s.up)),longitudinal=std::abs(vsg::dot(d,s.forward));
                if(up>.155||longitudinal>s.halfDepth+.1)continue;
                double score=up*10.+longitudinal+std::abs(vsg::dot(d,s.right))*.01;
                if(score<best){point=hit->worldIntersection;best=score;found=true;}
            }
            if(found)return true;
        }
        return found;
    }
};
class ArcEffect {
    struct Visual {
        vsg::ref_ptr<vsg::Switch> sw;
        vsg::ref_ptr<vsg::MatrixTransform> anchor;
        vsg::ref_ptr<vsg::vec4Value> data;
    };
    vsg::ref_ptr<vsg::Group> root=vsg::Group::create();
    vsg::ref_ptr<vsg::Switch> flashGate=vsg::Switch::create();
    vsg::ref_ptr<vsg::PointLight> flashLight=vsg::PointLight::create();
    bool flashOn=false;
    std::array<Visual,2> visual;
    WireIndex wires;
    int quality=0,vehicleIndex=-1;
    vsg::ref_ptr<vsg::Node> bodyChild;
    std::array<Shoe,2> shoes;
    std::array<Trigger,2> trigger;
    std::array<float,2> probeDelay{};
    std::array<bool,2> contactOk{};
    std::array<ProbeDiagnostic,2> diagnostic;
    std::array<vsg::dvec3,2> lastPoint{},lastShoe{};
    bool matched=false;float heightLimit=maxHeight,wetness=0.f;
    bool motionValid=false;float prevSpeed=0.f,acceleration=0.f,diagnosticDelay=0.f;
    void hide(size_t i){visual[i].sw->setAllChildren(false);}
    void reset(){if(flashOn){flashGate->setAllChildren(false);flashOn=false;}for(size_t i=0;i<2;++i){hide(i);trigger[i].reset();probeDelay[i]=0;contactOk[i]=false;diagnostic[i]={};}bodyChild=nullptr;shoes={};matched=false;vehicleIndex=-1;motionValid=false;prevSpeed=acceleration=diagnosticDelay=0.f;}
    bool model(const VehicleExterior& v,const std::vector<float>& analog){
        // Narrow explicit profiles: exact serial, body model, animation names/IDs.
        if(analog.size()<=142||!finite(analog[0]))return false;
        const bool k=std::abs(analog[0]-1737.f)<=.01f,pk=std::abs(analog[0]-1543.f)<=.01f;
        if(!k&&!pk)return false;
        heightLimit=k?.415f:.57f;
        for(auto& lod:v.animated_nodes){
            auto path=lower(lod->filename.string());
            if(!(k?endsWith(path,"/vl60k-1737/vl60k-1737.gltf"):endsWith(path,"/vl60pk-1543/vl60pk-1543.gltf"))||!lod->children[0].node)continue;
            auto* child=lod->children[0].node.get();
            if(bodyChild.get()==child&&matched)return true;
            bool p1=false,p2=false;
            for(auto& [id,a]:lod->animations_map->animations){
                if(id==101&&a&&a->name=="Pant1_action")p1=true;
                if(id==102&&a&&a->name=="Pant2_action")p2=true;
            }
            if(!p1||!p2)return false;
            ShoeFinder find;v.transform->accept(find);
            if(!find.shoes[0].valid||!find.shoes[1].valid)return false;
            shoes=find.shoes;bodyChild=lod->children[0].node;matched=true;LOG_INFO("NG pantograph verified profile %s, height %.3f",k?"VL60k":"VL60pk",heightLimit);return true;
        }
        return false;
    }
    void build(Visual& v){
        v.sw=vsg::Switch::create();v.anchor=vsg::MatrixTransform::create();
        v.data=vsg::vec4Value::create(vsg::vec4(0,0,0,0));v.data->properties.dataVariance=vsg::DYNAMIC_DATA;
        const std::string vs=R"glsl(#version 450
layout(push_constant) uniform Push {mat4 projection;mat4 modelview;} pc;
layout(set=0,binding=0) uniform ArcData {vec4 v;} a;
layout(location=0) out vec2 uv;
const vec2 c[6]=vec2[](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
void main(){uv=c[gl_VertexIndex];vec4 eye=pc.modelview*vec4(0,0,0,1);eye.xy+=uv*a.v.y;gl_Position=pc.projection*eye;}
)glsl";
        const std::string fs=R"glsl(#version 450
layout(set=0,binding=0) uniform ArcData {vec4 v;} a;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
float hash(float n){return fract(sin(n*127.1)*43758.5453);}
void main(){
    float d=length(uv);float detail=step(1.5,a.v.z);float night=clamp(a.v.z-2.0*detail,0.,1.);
    float core=exp(-d*d*12.0);
    float halo=exp(-d*d*5.8)*mix(.19,.34,night);
    // Saturated cool rim provides contrast against a pale daytime sky.
    // The tiny white-hot core remains, but a broader night halo is brighter.
    float rim=exp(-pow((d-.30)*5.5,2.0))*.30;
    float angle=atan(uv.y,uv.x);
    float k=floor((angle+3.141593)*3.8197);float j=hash(k+a.v.w);
    float rays=pow(max(0.,cos(angle*mix(6.,12.,detail)+j*2.7)),18.)*(1.-smoothstep(.20,.82,d))*j*mix(.18,.30,night);
    float alpha=(core*.98+halo+rim+rays)*a.v.x;if(alpha<.005)discard;
    vec3 blue=mix(vec3(.12,.42,1.),vec3(1.,.99,1.),smoothstep(.18,.80,core));
    color=vec4(blue,clamp(alpha,0.,1.));
}
)glsl";
        auto stages=vsg::ShaderStages{vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vs),vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",fs)};
        auto setLayout=vsg::DescriptorSetLayout::create(vsg::DescriptorSetLayoutBindings{{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}});
        auto layout=vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{setLayout},vsg::PushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT,0,128}});
        auto descriptor=vsg::DescriptorBuffer::create(v.data,0,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        auto set=vsg::DescriptorSet::create(setLayout,vsg::Descriptors{descriptor});
        auto raster=vsg::RasterizationState::create();raster->cullMode=VK_CULL_MODE_NONE;
        auto blend=vsg::ColorBlendState::create();blend->configureAttachments(true);
        auto depth=vsg::DepthStencilState::create();depth->depthWriteEnable=VK_FALSE;depth->depthCompareOp=VK_COMPARE_OP_GREATER_OR_EQUAL;
        auto pipeline=vsg::GraphicsPipeline::create(layout,stages,vsg::GraphicsPipelineStates{vsg::VertexInputState::create(),vsg::InputAssemblyState::create(),raster,vsg::MultisampleState::create(),blend,depth});
        auto group=vsg::StateGroup::create();group->add(vsg::BindGraphicsPipeline::create(pipeline));group->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,set));group->addChild(vsg::Draw::create(6,1,0,0));
        auto sorted=vsg::DepthSorted::create(9,vsg::dsphere(0.,0.,0.,2.),group);
        v.anchor->addChild(sorted);v.sw->addChild(false,v.anchor);root->addChild(v.sw);
    }
public:
    explicit ArcEffect(int q):quality(std::clamp(q,0,3)){
        for(auto& v:visual)build(v);
        flashLight->name="NG transient pantograph flash";
        flashLight->color=vsg::vec3(.70f,.84f,1.f);flashLight->radius=.22;
        flashLight->intensity=0.f;
        flashGate->addChild(false,flashLight);root->addChild(flashGate);
    }
    vsg::ref_ptr<vsg::Node> node()const{return root;}
    void addWire(vsg::ref_ptr<vsg::MatrixTransform> m,vsg::ref_ptr<vsg::PagedLOD> model,double radius){wires.add(m,model,radius);}
    size_t wireCount()const{return wires.count();}
    size_t wireRays()const{return wires.rays;}
    void update(int idx,const VehicleExterior* v,const std::vector<float>* analog,vsg::dvec3 eye,float dt,bool winter,float icing,float snowfall,float rain=0.f,float sunAltitude=15.f,vsg::dvec3 wind={}){
        wetness=advanceWetness(wetness,rain,dt,winter);
        if(idx!=vehicleIndex){reset();vehicleIndex=idx;}
        if(!v||!analog||!finite(eye)||vsg::length2(v->position-eye)>6400.||!model(*v,*analog)){reset();return;}
        dt=std::clamp(dt,0.f,.1f);
        const auto& a=*analog;
        // Actual post-GV voltage only for occasional powered flicker; the initial
        // contact arc can precede GV, but always needs actual raised state and wire.
        const bool powered=(finite(a[42])&&a[42]>.1f)||(finite(a[142])&&a[142]>.1f);
        const float speed=finite(v->velocity)?float(vsg::length(v->velocity)):0.f;
        const bool moving=speed>.5f&&speed<90.f;
        // Real speed change and current gauges; no extra simulator commands.
        if(motionValid&&dt>.001f){
            const float delta=std::abs(speed-prevSpeed);
            if(delta<3.f){const float observed=std::clamp(delta/dt,0.f,2.f);acceleration+=(observed-acceleration)*(1.f-std::exp(-dt*3.f));}
            else acceleration=0.f; // teleport/vehicle replacement
        }
        prevSpeed=speed;motionValid=true;
        float load=0.f;
        for(auto id:{44u,45u,144u,145u})if(id<a.size()&&finite(a[id]))load=std::max(load,std::abs(a[id]));
        ContactConditions base;
        base.winter=winter;base.ice=finite(icing)?unit(icing):0.f;base.snow=finite(snowfall)?unit(snowfall):0.f;
        base.wet=wetness;base.speed=speed;base.acceleration=acceleration;base.load=unit(load/.65f);
        base.crosswind=finite(wind)&&finite(v->right)?float(std::abs(vsg::dot(wind,v->right))):0.f;
        diagnosticDelay-=dt;
        if(diagnosticDelay<=0.f){
            diagnosticDelay=8.f;
            const auto one=span(shoes[0],v->right,v->orth,v->up),two=span(shoes[1],v->right,v->orth,v->up);
            LOG_INFO("NG pantograph observed: speed %.2f m/s voltage %.3f/%.3f current proxy %.3f height %.5f/%.5f valid heads %d/%d cooldown %.2f/%.2f",speed,a[42],a[142],base.load,a[101],a[102],int(one.valid),int(two.valid),trigger[0].cooldown,trigger[1].cooldown);
        }
        float bestFlash=0.f;vsg::dvec3 bestPoint{};
        for(size_t i=0;i<2;++i){
            const float h=a[101+i];
            if(!validHeight(h,heightLimit)||h<heightLimit*.999f){contactOk[i]=false;probeDelay[i]=0;}
            bool up=h>=heightLimit*.999f;
            auto s=up?span(shoes[i],v->right,v->orth,v->up):ShoeSpan{};
            probeDelay[i]=std::max(0.f,probeDelay[i]-dt);
            bool shouldProbe=up&&s.valid&&(probeDelay[i]<=0||vsg::length2(s.center-lastShoe[i])>.5)&&
                (trigger[i].armed||trigger[i].pending>0||trigger[i].active>0||(moving&&powered&&trigger[i].due(dt,base)));
            if(shouldProbe){contactOk[i]=wires.contact(s,lastPoint[i]);diagnostic[i]=wires.lastProbe;lastShoe[i]=s.center;probeDelay[i]=.20f;}
            if(!s.valid)contactOk[i]=false;
            if(vsg::length2(s.center-lastShoe[i])>1.0)contactOk[i]=false;
            const float pendingBefore=trigger[i].pending;
            // A new burst always requires a fresh geometric wire probe; cached contact
            // is used only while animating an already-confirmed short burst.
            const bool liveWire=contactOk[i]&&(shouldProbe||trigger[i].active>0);
            auto conditions=base;
            if(shouldProbe&&contactOk[i]){
                const auto hit=lastPoint[i]-s.center;
                conditions.geometry=geometryRisk(float(vsg::dot(hit,s.up)),
                    float(vsg::dot(hit,s.right)/std::max(.1,s.halfWidth)));
            }
            const auto priorSequence=trigger[i].sequence;
            bool fired=trigger[i].step(h,dt,conditions,moving&&powered,liveWire,shouldProbe,uint32_t(idx*2+i+uint32_t(a[0])),heightLimit);
            if(fired){const auto& p=lastPoint[i];LOG_INFO("NG pantograph arc: vehicle %d, pantograph %u, %s, confirmed wire at %.3f %.3f %.3f | speed %.1f m/s load %.2f icing proxy %.2f snow %.2f crosswind %.2f contact-margin %.2f",idx,unsigned(i+1),trigger[i].raiseBurst?"raise":winter?"icing/contact":"contact-risk",p.x,p.y,p.z,speed,base.load,iceRisk(conditions),base.snow,base.crosswind,conditions.geometry);}
            else if(trigger[i].sequence!=priorSequence){
                LOG_INFO("NG pantograph candidate suppressed: vehicle %d, pantograph %u, wire=%d, speed %.1f, load %.2f, ice %.2f, margin %.2f, rays %llu",idx,unsigned(i+1),int(liveWire),speed,base.load,iceRisk(conditions),conditions.geometry,(unsigned long long)diagnostic[i].rays);
            }
            else if(pendingBefore>0&&trigger[i].pending<=0&&up&&!contactOk[i]){
                const auto& d=diagnostic[i];const auto& p=s.center;const auto& q=v->position;
                LOG_INFO("NG pantograph arc skipped: vehicle %d, pantograph %u, no loaded verified wire within shoe tolerance; height %.6f limit %.3f, shoe valid %d at %.3f %.3f %.3f width %.3f, vehicle %.3f %.3f %.3f; nearby %llu loaded %llu eligible %llu rays %llu",idx,unsigned(i+1),h,heightLimit,int(s.valid),p.x,p.y,p.z,s.halfWidth,q.x,q.y,q.z,(unsigned long long)d.nearby,(unsigned long long)d.loaded,(unsigned long long)d.eligible,(unsigned long long)d.rays);
                if(d.nearestValid)LOG_INFO("NG pantograph nearest loaded wire bounds: %s distance %.3f m, min %.3f %.3f %.3f, max %.3f %.3f %.3f",d.nearestModel.c_str(),d.nearestDistance,d.nearestMin.x,d.nearestMin.y,d.nearestMin.z,d.nearestMax.x,d.nearestMax.y,d.nearestMax.z);
            }
            auto& g=visual[i];
            if(trigger[i].active<=0||!contactOk[i]){hide(i);continue;}
            // Follow actual animated head between the bounded wire probes. Never
            // place a flash at a cab/camera position or off an unverified wire.
            auto p=lastPoint[i]+(s.center-lastShoe[i]);
            double dist=vsg::length(p-eye);if(!finite(dist)||dist>80){hide(i);continue;}
            auto look=appearance(quality,dist,trigger[i].active,sunAltitude,trigger[i].smallBurst);
            if(look.opacity<=0.f){hide(i);continue;}
            const float light=flashLightIntensity(look.night,look.opacity);
            if(light>bestFlash){bestFlash=light;bestPoint=p;}
            // Tiny camera-facing lift (12 mm) prevents wire-ribbon self-depth
            // occlusion while preserving the measured contact and normal depth test.
            if(dist>.02)p+=(eye-p)*(.012/dist);
            g.anchor->matrix=vsg::translate(p);g.data->set(vsg::vec4(look.opacity,look.radius,float(quality>0)*2.f+look.night,float(trigger[i].sequence%97)));g.data->dirty();g.sw->setAllChildren(true);
        }
        // Exactly one source even when both pantographs spark. Source position
        // is the real confirmed contact, before the tiny sprite depth offset.
        if(bestFlash>.04f){flashLight->position=bestPoint;flashLight->intensity=bestFlash;}
        const bool show=bestFlash>.04f;
        if(show!=flashOn){flashOn=show;flashGate->setAllChildren(show);}
    }
};
} // namespace ngarc
