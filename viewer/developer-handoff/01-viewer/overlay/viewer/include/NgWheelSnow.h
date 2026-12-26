#pragma once
#include <vsg/all.h>
#include <vsg/utils/ComputeBounds.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>
#include "NgSnowOcclusion.h"
#include "Logger.h"

// Visual-only wheel powder. World-space trail, separate from falling snow, sand,
// exhaust and actual physical/traction calculations. No model or game-state mutations.
namespace ngwheelsnow {
struct Axles {
    std::array<double,12> y{};
    size_t count=0;
    bool verified=false;
};
inline Axles fallback(double length){
    Axles p;if(!std::isfinite(length)||length<3.0||length>40.0)return p;
    // Aggregate bogie zones, not invented exact axle coordinates.
    p.y[0]=-length*.28;p.y[1]=length*.28;p.count=2;return p;
}
inline bool wheelName(const std::string& n){
    if(n.rfind("Wheel-",0)!=0||n.size()<7||n.size()>8)return false;
    return std::all_of(n.begin()+6,n.end(),[](char c){return c>='0'&&c<='9';});
}
class AxleFinder : public vsg::ConstVisitor {
    std::vector<const vsg::Transform*> stack;
public:
    Axles result;
    void sample(const vsg::Node& n){
        if(result.count>=result.y.size())return;
        std::string name;n.getValue("name",name);if(name.empty())n.getValue("Name",name);
        if(!wheelName(name))return;
        // Real named wheel geometry bounding centre, in vehicle-local axes, not a ray.
        vsg::ComputeBounds cb;cb.useNodeBounds=false;n.accept(cb);
        if(!cb.bounds.valid())return;
        vsg::dmat4 m;for(auto* t:stack)m=t->transform(m);
        const auto center=m*((cb.bounds.min+cb.bounds.max)*.5);
        if(!ngsnow::finite(center))return;
        for(size_t i=0;i<result.count;++i)if(std::abs(center.y-result.y[i])<.12)return;
        result.y[result.count++]=center.y;
    }
    void apply(const vsg::Node& n)override{sample(n);n.traverse(*this);}
    void apply(const vsg::Group& n)override{sample(n);n.traverse(*this);}
    void apply(const vsg::Transform& n)override{sample(n);stack.push_back(&n);n.traverse(*this);stack.pop_back();}
    void apply(const vsg::MatrixTransform& n)override{apply(static_cast<const vsg::Transform&>(n));}
    void apply(const vsg::PagedLOD& n)override{if(n.children[0].node)n.children[0].node->accept(*this);}
    Axles finish(double length){
        if(result.count<2)return fallback(length);
        std::sort(result.y.begin(),result.y.begin()+result.count);
        if(result.y.front()<-length*.5-.4||result.y[result.count-1]>length*.5+.4||result.y[result.count-1]-result.y.front()<1.0)return fallback(length);
        result.verified=true;return result;
    }
};
inline double speed(vsg::dvec3 v){return ngsnow::finite(v)?std::hypot(v.x,v.y):0.;}
// Snowfall is the current cloud precipitation (not drift or the winter texture).
// A very small residual describes visually loose fresh powder; no measured snow depth.
inline float unit(float x){return std::isfinite(x)?std::clamp(x,0.f,1.f):0.f;}
inline float looseAfter(float loose,float snowfall,float dt){
    const float s=unit(snowfall),old=unit(loose),t=std::clamp(dt,0.f,.1f);
    return unit(old+(s-old)*(1.f-std::exp(-t/(s>old?20.f:75.f))));
}
inline float powderAmount(float snowfall,float loose){
    // Even after cloud precipitation ends, the visibly snow-covered track
    // still has a modest loose surface fraction. Fresh snowfall raises it.
    const float s=unit(snowfall),residual=.18f+.36f*unit(loose);
    return s+(1.f-s)*residual;
}
inline float rate(double mps,float snowCoverage,double length,int quality,float snowfall,float loose){
    if(!std::isfinite(mps)||!std::isfinite(snowCoverage)||mps<.5||snowCoverage<=.1f||length<3.||length>40.)return 0.f;
    float moving=std::sqrt(std::clamp(float((mps-.5)/22.),0.f,1.f));
    const float q[4]={5.0f,8.0f,11.0f,14.0f};
    return q[std::clamp(quality,0,3)]*moving*std::clamp(snowCoverage,0.f,1.f)*std::clamp(float(length/16.),.7f,1.3f)*std::sqrt(powderAmount(snowfall,loose));
}
// The shared map contains only verified terrain, in map-relative metres.
// Unknown cells never invent a ground height; actual rail height remains a lower bound.
inline bool groundAt(const ngsnow::HeightMap* map,vsg::dvec3 p,double& z){
    if(!map||!map->available||!map->hasGround)return false;
    auto d=p-map->origin;int x=int(std::floor((d.x+32.)/2.)),y=int(std::floor((d.y+32.)/2.));
    if(x<0||x>=32||y<0||y>=32)return false;
    float g=map->ground[size_t(y*32+x)];if(!ngsnow::finite(double(g))||g<=-900)return false;
    z=map->origin.z+g;return ngsnow::finite(z);
}
} // namespace ngwheelsnow

class NgWheelSnow {
    static constexpr int Max=192,MaxEmitters=32;
    struct Particle {
        vsg::dvec3 p{},v{};
        float age=0,life=.8f,size=.12f,seed=0,strength=0,powder=0;
        double floor=0,ceiling=0,rail=0;
    };
    struct Emitter {
        size_t idx=0;double length=0;ngwheelsnow::Axles axles{};
        float carry=0;size_t wheel=0;bool tried=false,side=false;
    };
    struct Candidate{size_t i;double dist;};
    vsg::ref_ptr<vsg::Switch> visible;
    vsg::ref_ptr<vsg::MatrixTransform> anchor;
    vsg::ref_ptr<vsg::vec4Array> data;
    vsg::ref_ptr<vsg::Draw> draw;
    std::vector<Particle> particles;
    std::array<Emitter,MaxEmitters> emitters{};
    size_t emitterCount=0,cursor=0;
    int quality=2,capacity=144,limit=24;
    double range=110.;
    uint32_t rng=0x70b6e21u;
    bool on=false;
    const void* ownerIdentity=nullptr;size_t ownerSize=0;
    float scanDelay=0,quietLogDelay=0,visibleLogDelay=0,looseSnow=0;
    vsg::dvec3 lastEye{1e15,1e15,0};
    uint64_t spawned=0,verifiedProfiles=0;
    float random(){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return float(rng>>8)*(1.f/16777216.f);}
    void markOff(){draw->instanceCount=0;if(on){visible->setAllChildren(false);on=false;}}
    template<class V>static bool loaded(const V& v){for(auto& lod:v.animated_nodes)if(lod&&lod->children[0].node)return true;return false;}
    template<class V>ngwheelsnow::Axles profile(const V& v,double length){
        ngwheelsnow::AxleFinder finder;
        // Exclude vehicle world transform; include actual local model shifts and
        // all loaded attachments. Exact Wheel-N naming verified for stock meshes.
        if(v.transform)for(auto& child:v.transform->children)if(child)child->accept(finder);
        return finder.finish(length);
    }
    template<class V>bool spawn(const V& v,Emitter& e,double mps,float coverage,float powder,vsg::dvec3 wind,const ngsnow::HeightMap* ground,float dt){
        if(particles.size()>=size_t(capacity)||e.axles.count==0||mps<=.5||coverage<=.1f||powder<=.005f)return false;
        if(!ngsnow::finite(v.position)||!ngsnow::finite(v.orth)||!ngsnow::finite(v.right)||!ngsnow::finite(v.up)||!ngsnow::finite(v.velocity))return false;
        if(vsg::length2(v.right)<.7||vsg::length2(v.orth)<.7||vsg::length2(v.up)<.7)return false;
        const double y=e.axles.y[e.wheel%e.axles.count];if(e.side)e.wheel=(e.wheel+1)%e.axles.count;
        double side=e.side?1.:-1.;e.side=!e.side;
        // Wheel/rail contact is near the gauge, not at cab/body height.
        auto rail=v.position+v.orth*y+v.right*(side*.76);
        double floor=rail.z,terrain;
        if(ngwheelsnow::groundAt(ground,rail,terrain)){
            // A terrain cap above the measured rail point is a tunnel/cut/
            // geometry conflict; do not generate powder inside that obstacle.
            if(terrain>rail.z+.32)return false;
            floor=std::max(floor,terrain+.015);
        }
        Particle p;
        p.rail=rail.z;p.floor=floor;p.ceiling=rail.z+.72+std::clamp(mps/24.,0.,1.)*.58;
        const double travelSign=vsg::dot(v.velocity,v.orth)>=0?1.:-1.;
        p.p=rail+v.right*(side*(.12+random()*.24))+v.orth*((double(random())-.5)*.42);
        p.p.z=std::max(p.p.z+.12,floor+.10);
        float strength=std::clamp(float(mps/18.),.04f,1.f)*std::clamp(coverage,0.f,1.f)*std::sqrt(powder);
        // Snow leaves the contact patch and subsequently moves in world space.
        // Predominantly horizontal/outward, rapidly settling near the track.
        p.v=v.velocity*.07+v.right*(side*(.70+random()*.75+strength*1.35))-v.orth*(travelSign*(.20+strength*.65))+wind*.18;
        p.v.z=.18+random()*.30+strength*.24;
        p.life=.85f+.50f*random()+strength*.55f;p.size=.19f+.10f*random()+strength*.28f;p.seed=random();p.strength=strength;p.powder=powder;
        p.age=std::min(dt*random(),p.life*.1f);
        if(p.p.z>=p.ceiling-.05)return false;
        particles.push_back(p);spawned++;return true;
    }
public:
    explicit NgWheelSnow(int q):quality(std::clamp(q,0,3)){
        constexpr int limits[4]={42,80,136,Max},emitLimits[4]={12,18,24,32};
        constexpr double ranges[4]={65.,95.,130.,165.};
        capacity=limits[quality];limit=emitLimits[quality];range=ranges[quality];particles.reserve(Max);
        visible=vsg::Switch::create();anchor=vsg::MatrixTransform::create();
        vsg::Data::Properties props;props.dataVariance=vsg::DYNAMIC_DATA;
        // <11 kB UBO even at ultra: two particle vec4 arrays, one metadata,
        // map origin, and the same 32x32 compact verified terrain heights.
        data=vsg::vec4Array::create(2+2*Max+256,vsg::vec4(),props);
        static const std::string vs=R"glsl(#version 450
layout(push_constant) uniform Push {mat4 projection;mat4 modelview;} pc;
layout(set=0,binding=0) uniform Powder {vec4 meta;vec4 groundOrigin;vec4 pos[192];vec4 paint[192];vec4 ground[256];} u;
layout(location=0) out vec2 uv;
layout(location=1) out vec4 paint;
layout(location=2) out vec3 worldPos;
layout(location=3) flat out vec2 floorCeiling;
const vec2 corners[6]=vec2[](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
void main(){
    int i=gl_InstanceIndex;
    vec4 p=u.pos[i],attrs=u.paint[i];uv=corners[gl_VertexIndex];
    vec4 eye=pc.modelview*vec4(p.xyz,1);
    if(eye.z>=-.05||length(eye.xyz)>u.meta.x+4.){paint=vec4(0);worldPos=p.xyz;floorCeiling=attrs.zw;gl_Position=vec4(0,0,0,1);return;}
    // Wide shallow powder cloud, not a vertical plume. The real world
    // position of each billboard corner is needed for ground/ceiling clip.
    vec2 shift=uv*vec2(p.w*1.15,p.w*.60);
    worldPos=p.xyz+transpose(mat3(pc.modelview))*vec3(shift,0);
    floorCeiling=attrs.zw;paint=vec4(vec3(attrs.y),attrs.x);
    gl_Position=pc.projection*vec4(eye.xy+shift,eye.z,eye.w);
}
)glsl";
        static const std::string fs=R"glsl(#version 450
layout(set=0,binding=0) uniform Powder {vec4 meta;vec4 groundOrigin;vec4 pos[192];vec4 paint[192];vec4 ground[256];} u;
layout(location=0) in vec2 uv;layout(location=1) in vec4 paint;
layout(location=2) in vec3 worldPos;layout(location=3) flat in vec2 floorCeiling;
layout(location=0) out vec4 outColor;
void main(){
    float floorZ=floorCeiling.x;
    if(u.meta.y>0.5){
        ivec2 c=ivec2(floor((worldPos.xy-u.groundOrigin.xy+vec2(32.))/2.));
        if(c.x>=0&&c.x<32&&c.y>=0&&c.y<32){int idx=c.y*32+c.x;float g=u.ground[idx/4][idx%4];if(g>-900.)floorZ=max(floorZ,u.groundOrigin.z+g);}
    }
    if(worldPos.z<=floorZ||worldPos.z>=floorCeiling.y||paint.a<.0005)discard;
    float r=length(uv);if(r>=1.)discard;
    float density=(1.-smoothstep(.10,1.,r));
    float lobe=.84+.16*sin(uv.x*10.+uv.y*8.+paint.r*19.);
    float edge=smoothstep(floorZ,floorZ+.055,worldPos.z)*(1.-smoothstep(floorCeiling.y-.08,floorCeiling.y,worldPos.z));
    float alpha=paint.a*density*(.52+.48*density)*lobe*edge;
    if(alpha<.001)discard;
    // Daylight-scaled grey-blue snow, no emission or white self-glowing cloud.
    outColor=vec4(paint.rgb*vec3(.91,.97,1.),alpha);
}
)glsl";
        auto stages=vsg::ShaderStages{vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vs),vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",fs)};
        auto layout=vsg::DescriptorSetLayout::create(vsg::DescriptorSetLayoutBindings{{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}});
        auto pipelineLayout=vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{layout},vsg::PushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT,0,128}});
        auto descriptor=vsg::DescriptorBuffer::create(data,0,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        auto set=vsg::DescriptorSet::create(layout,vsg::Descriptors{descriptor});
        auto raster=vsg::RasterizationState::create();raster->cullMode=VK_CULL_MODE_NONE;
        auto blend=vsg::ColorBlendState::create();blend->configureAttachments(true);
        auto depth=vsg::DepthStencilState::create();depth->depthWriteEnable=VK_FALSE;depth->depthCompareOp=VK_COMPARE_OP_GREATER_OR_EQUAL;
        auto pipeline=vsg::GraphicsPipeline::create(pipelineLayout,stages,vsg::GraphicsPipelineStates{vsg::VertexInputState::create(),vsg::InputAssemblyState::create(),raster,vsg::MultisampleState::create(),blend,depth});
        auto state=vsg::StateGroup::create();state->add(vsg::BindGraphicsPipeline::create(pipeline));state->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,pipelineLayout,0,set));
        draw=vsg::Draw::create(6,0,0,0);state->addChild(draw);
        auto sorted=vsg::DepthSorted::create(9,vsg::dsphere(0.,0.,0.,range+12.),state);
        anchor->addChild(sorted);visible->addChild(false,anchor);
    }
    vsg::ref_ptr<vsg::Node> node()const{return visible;}
    size_t count()const{return particles.size();}
    uint32_t drawCount()const{return draw->instanceCount;}
    uint64_t emitted()const{return spawned;}
    uint64_t profiles()const{return verifiedProfiles;}
    bool wantsPowder(float coverage,float snowfall)const{return coverage>.1f&&(ngwheelsnow::powderAmount(snowfall,looseSnow)>.005f||!particles.empty());}
    void clear(){particles.clear();emitterCount=0;cursor=0;scanDelay=0;ownerIdentity=nullptr;ownerSize=0;markOff();}
    template<class Vehicles,class LengthAt>
    void update(float dt,vsg::dvec3 eye,float sunAltitude,vsg::dvec3 wind,
                const Vehicles& vehicles,LengthAt lengthAt,bool connected,bool winter,float snowCoverage,float snowfall,
                const ngsnow::HeightMap* ground=nullptr,vsg::dvec3 viewForward={}){
        if(!connected||!winter||!(snowCoverage>.1f)){looseSnow=0;clear();return;}
        dt=std::clamp(dt,0.f,.1f);looseSnow=ngwheelsnow::looseAfter(looseSnow,snowfall,dt);
        const float powder=ngwheelsnow::powderAmount(snowfall,looseSnow);
        if(!ngsnow::finite(eye)||(ground&&ground->available&&ground->cameraBelow)||!wantsPowder(snowCoverage,snowfall)){clear();return;}
        if(!ngsnow::finite(wind)||vsg::length2(wind)>225.)wind={};
        if(ownerIdentity!=vehicles.data()||ownerSize!=vehicles.size()){
            clear();ownerIdentity=vehicles.data();ownerSize=vehicles.size();
        }
        dt=std::clamp(dt,0.f,.1f);scanDelay-=dt;quietLogDelay=std::max(0.f,quietLogDelay-dt);visibleLogDelay=std::max(0.f,visibleLogDelay-dt);
        if(scanDelay<=0||vsg::length2(eye-lastEye)>9.){
            scanDelay=.25f;lastEye=eye;
            std::array<Candidate,MaxEmitters> selected{};size_t n=0,nearbyMoving=0;double peakSpeed=0;
            const bool cullBehind=vsg::length2(viewForward)>1e-8;
            if(cullBehind)viewForward=vsg::normalize(viewForward);
            for(size_t i=0;i<vehicles.size();++i){
                const auto& v=vehicles[i];double mps=ngwheelsnow::speed(v.velocity);if(mps<=.5||mps>100||!ngsnow::finite(v.position))continue;
                double len=lengthAt(i);if(!std::isfinite(len)||len<3.||len>40.)continue;
                auto delta=v.position-eye;double dist=vsg::length2(delta);if(dist>range*range)continue;
                if(cullBehind&&vsg::dot(delta,viewForward)<-25.&&dist>30.*30.)continue;
                nearbyMoving++;peakSpeed=std::max(peakSpeed,mps);
                size_t at=0;while(at<n&&selected[at].dist<dist)at++;
                if(at>=size_t(limit))continue;size_t end=std::min(n,size_t(limit)-1);
                for(size_t j=end;j>at;--j)selected[j]=selected[j-1];selected[at]={i,dist};n=std::min(n+1,size_t(limit));
            }
            auto old=emitters;const size_t oldCount=emitterCount;emitterCount=n;int profilesBudget=2;
            for(size_t k=0;k<n;++k){const size_t idx=selected[k].i;const double len=lengthAt(idx);
                Emitter e;e.idx=idx;e.length=len;e.axles=ngwheelsnow::fallback(len);
                for(size_t j=0;j<oldCount;++j)if(old[j].idx==idx){e=old[j];break;}
                if(!e.tried&&profilesBudget>0&&loaded(vehicles[idx])){e.axles=profile(vehicles[idx],len);e.tried=true;profilesBudget--;if(e.axles.verified)verifiedProfiles++;}
                emitters[k]=e;
            }
            if(nearbyMoving>0&&!on&&quietLogDelay<=0){
                size_t exact=0;for(size_t i=0;i<emitterCount;++i)if(emitters[i].axles.verified)exact++;
                LOG_INFO("NG wheel snow: %llu nearby moving vehicles, %llu selected vehicles (%llu measured axle profiles, %llu aggregate zones), max actual speed %.1f km/h, cover %.2f, snowfall %.2f, loose powder %.2f (visual availability)",(unsigned long long)nearbyMoving,(unsigned long long)n,(unsigned long long)exact,(unsigned long long)(n-exact),peakSpeed*3.6,snowCoverage,ngwheelsnow::unit(snowfall),looseSnow);
                quietLogDelay=4.f;
            }
        }
        // Emitter fairness: accumulated rate per vehicle, round-robin bounded
        // spawn quota. No unbounded allocations even for hundreds of wagons.
        for(size_t i=0;i<emitterCount;++i){
            auto& e=emitters[i];double mps=ngwheelsnow::speed(vehicles[e.idx].velocity);
            const float r=ngwheelsnow::rate(mps,snowCoverage,e.length,quality,snowfall,looseSnow);e.carry=powder>.005f&&r>0.f?std::min(2.f,e.carry+r*dt):0.f;
        }
        const unsigned quota=quality==0?4u:quality==1?7u:quality==2?10u:14u;
        unsigned created=0;
        for(size_t k=0;k<emitterCount&&created<quota&&particles.size()<size_t(capacity);++k){
            size_t i=(cursor+k)%emitterCount;auto& e=emitters[i];auto& v=vehicles[e.idx];
            if(e.carry>=1.f){e.carry-=1.f;if(spawn(v,e,ngwheelsnow::speed(v.velocity),snowCoverage,powder,wind,ground,dt))created++;}
        }
        if(emitterCount>0)cursor=(cursor+1)%emitterCount;
        for(auto& p:particles){
            p.age+=dt;p.p+=p.v*double(dt);
            p.v.x+=(wind.x*.25-p.v.x)*dt*1.6;p.v.y+=(wind.y*.25-p.v.y)*dt*1.6;
            p.v.z-=dt*.72; // airborne powder lingers near the rails, then settles
            double g;if(ngwheelsnow::groundAt(ground,p.p,g))p.floor=std::max(p.rail,g+.015);
            if(p.p.z<=p.floor+.015||p.p.z>=p.ceiling||p.floor>=p.ceiling-.04)p.age=p.life;
        }
        particles.erase(std::remove_if(particles.begin(),particles.end(),[&](const Particle& p){return p.age>=p.life||vsg::length2(p.p-eye)>range*range;}),particles.end());
        if(particles.empty()){markOff();return;}
        // Stable far-to-near alpha composition in one instanced draw.
        std::sort(particles.begin(),particles.end(),[&](const Particle& a,const Particle& b){return vsg::length2(a.p-eye)>vsg::length2(b.p-eye);});
        auto origin=ngsnow::anchor(eye);anchor->matrix=vsg::translate(origin);
        const bool mapReady=ground&&ground->available&&ground->hasGround&&ground->matches(origin);
        data->at(0)=vsg::vec4(float(range),mapReady?1.f:0.f,0,0);
        data->at(1)=mapReady?vsg::vec4(float(ground->origin.x-origin.x),float(ground->origin.y-origin.y),float(ground->origin.z-origin.z),0):vsg::vec4();
        if(mapReady)for(size_t i=0;i<256;++i)data->at(2+2*Max+i)=vsg::vec4(ground->ground[4*i],ground->ground[4*i+1],ground->ground[4*i+2],ground->ground[4*i+3]);
        const float day=std::clamp((sunAltitude+7.f)/20.f,0.f,1.f),shade=.12f+.73f*day;
        for(size_t i=0;i<particles.size();++i){auto& p=particles[i];auto d=p.p-origin;float t=p.age/p.life;
            float radius=p.size*(.85f+t*1.35f);
            float alpha=(.11f+.40f*p.strength)*std::sqrt(p.powder)*std::pow(1.f-t,.75f)*std::min(1.f,t*10.f);
            data->at(2+i)=vsg::vec4(float(d.x),float(d.y),float(d.z),radius);
            data->at(2+Max+i)=vsg::vec4(alpha,shade,float(p.floor-origin.z),float(p.ceiling-origin.z));
        }
        draw->instanceCount=uint32_t(particles.size());data->dirty();
        if(!on){on=true;visible->setAllChildren(true);if(visibleLogDelay<=0.f){visibleLogDelay=10.f;LOG_INFO("NG wheel snow visible: emitters %llu particles %llu, verified axle profiles %llu, emitted %llu",(unsigned long long)emitterCount,(unsigned long long)particles.size(),(unsigned long long)verifiedProfiles,(unsigned long long)spawned);}}
    }
};
