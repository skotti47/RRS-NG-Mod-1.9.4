#pragma once
#include "NgDieselExhaustModel.h"
#include "NgSignalScatterPolicy.h"
#include "Logger.h"
#include <vsg/all.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

// Single bounded, instanced, transparent world-space batch for verified diesel
// exhaust outlets. Does not read controls, alter simulation or invent faults.
class NgDieselExhaust {
    static constexpr int Max=192;
    struct Particle {
        vsg::dvec3 p{},v{};
        float age=0,life=1,size=.08f,kind=0,seed=0;
    };
    struct Emitter {
        ngdiesel::Profile profile{};
        ngdiesel::State state{};
        ngdiesel::Response response{};
        float distance=0;
        int observedFlags=-1;float logCooldown=0.f;
    };
    vsg::ref_ptr<vsg::Switch> visible;
    vsg::ref_ptr<vsg::MatrixTransform> anchor;
    vsg::ref_ptr<vsg::vec4Array> data;
    vsg::ref_ptr<vsg::Draw> draw;
    std::vector<Particle> particles;
    std::vector<Emitter> emitters;
    uint32_t rng=0x5fa9c17u;
    int quality=2,capacity=144;
    bool on=false;
    const void* ownerIdentity=nullptr;
    float range=150.f;
    uint64_t confirmedStarts=0,confirmedLoadRises=0;
    float random(){
        rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;
        return float(rng>>8)*(1.f/16777216.f);
    }
    void add(const vsg::dmat4& transform,vsg::dvec3 vehicleVelocity,const ngdiesel::Outlet& outlet,bool spark,float dt,bool warmGlow=false,bool loadEmber=false){
        if(particles.size()>=std::size_t(capacity))return;
        Particle p;
        const double radial=sqrt(double(random()))*outlet.radius*(warmGlow?.12:.8);
        const double angle=double(random())*6.28318530718;
        p.p=transform*vsg::dvec3(outlet.x+std::cos(angle)*radial,outlet.y+std::sin(angle)*radial,outlet.z+.035f);
        p.v=vehicleVelocity+vsg::dvec3((random()-.5f)*(spark?2.3f:.4f),(random()-.5f)*(spark?2.3f:.4f),spark?3.5f+random()*2.9f:1.55f+random()*1.25f);
        p.kind=spark?1.f:0.f;p.seed=random();p.life=spark?.25f+.42f*random():1.75f+1.65f*random();
        p.size=spark?.012f+.012f*random():.115f+.105f*random();
        if(loadEmber){p.kind=3.f;p.size=.018f+.015f*random();p.life=.25f+.25f*random();}
        if(warmGlow){p.kind=2.f;p.v=vehicleVelocity+vsg::dvec3(0.,0.,.40);p.life=.12f+.06f*random();p.size=.040f+.020f*random();}
        p.age=std::min(dt*random(),p.life*.1f);
        particles.push_back(p);
    }
public:
    explicit NgDieselExhaust(int q):quality(std::clamp(q,0,3)){
        constexpr int limits[4]={48,96,144,Max};
        constexpr float ranges[4]={65,110,150,185};
        capacity=limits[quality];range=ranges[quality];particles.reserve(Max);
        visible=vsg::Switch::create();anchor=vsg::MatrixTransform::create();
        vsg::Data::Properties props;props.dataVariance=vsg::DYNAMIC_DATA;
        data=vsg::vec4Array::create(1+3*Max,vsg::vec4(),props);
        static const std::string vs=R"glsl(#version 450
layout(push_constant) uniform Push {mat4 projection;mat4 modelview;} pc;
layout(set=0,binding=0) uniform ExhaustData {vec4 meta;vec4 position[192];vec4 color[192];vec4 extra[192];} u;
layout(location=0) out vec2 uv;
layout(location=1) out vec4 paint;
layout(location=2) flat out float seed;
layout(location=3) flat out int spark;
const vec2 corners[6]=vec2[](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
void main(){
    int i=gl_InstanceIndex;vec4 p=u.position[i];vec4 col=u.color[i];
    vec4 eye=pc.modelview*vec4(p.xyz,1);
    uv=corners[gl_VertexIndex];spark=col.w<0.0?(u.extra[i].w<0.0?2:1):0;paint=vec4(col.xyz,abs(col.w));seed=u.extra[i].w;
    vec2 shift=uv*p.w;
    if(spark==1){
        vec2 vel=(pc.modelview*vec4(u.extra[i].xyz,0)).xy;
        float len=max(length(vel),.01);vec2 axis=vel/len;vec2 side=vec2(-axis.y,axis.x);
        shift=side*uv.x*p.w+axis*uv.y*clamp(len*.012,p.w*1.6,p.w*6.0);
    }
    if(eye.z>=-.05||length(eye.xyz)>u.meta.x+12){paint.a=0;gl_Position=vec4(0,0,0,1);return;}
    gl_Position=pc.projection*vec4(eye.xy+shift,eye.z,eye.w);
}
)glsl";
        static const std::string fs=R"glsl(#version 450
layout(location=0) in vec2 uv;layout(location=1) in vec4 paint;
layout(location=2) flat in float seed;layout(location=3) flat in int spark;
layout(location=0) out vec4 outColor;
void main(){
    float r=length(uv);
    if(r>=1.0||paint.a<=.0001)discard;
    float fade=1.0-smoothstep(.10,1.0,r);
    if(spark==2){
        // Brief compact warm outlet glow, no flame geometry or light source.
        float hot=exp(-r*r*5.0);outColor=vec4(mix(vec3(.94,.27,.025),vec3(1.,.80,.34),hot),paint.a*fade);
    }else if(spark==1){
        // Warm incandescent particle, not an actual light source.
        float whiteHot=exp(-r*r*5.5);
        outColor=vec4(mix(paint.rgb,vec3(1,.83,.44),whiteHot*.65),paint.a*fade);
    }else{
        // Soft irregular puffs with bounded optical density. Fade to zero
        // at every edge; no square particles, dark/black smoke or flame.
        float swirl=.81+.12*sin(uv.x*13.0+uv.y*8.0+seed*31.0)+.07*sin(uv.y*18.-uv.x*5.0+seed*13.);
        float a=paint.a*fade*fade*clamp(swirl,.55,1.);
        outColor=vec4(paint.rgb,a);
    }
}
)glsl";
        auto stages=vsg::ShaderStages{vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vs),vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",fs)};
        auto layout=vsg::DescriptorSetLayout::create(vsg::DescriptorSetLayoutBindings{{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT,nullptr}});
        auto pipelineLayout=vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{layout},vsg::PushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT,0,128}});
        auto descriptor=vsg::DescriptorBuffer::create(data,0,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        auto set=vsg::DescriptorSet::create(layout,vsg::Descriptors{descriptor});
        auto raster=vsg::RasterizationState::create();raster->cullMode=VK_CULL_MODE_NONE;
        auto blend=vsg::ColorBlendState::create();blend->configureAttachments(true);
        auto depth=vsg::DepthStencilState::create();depth->depthWriteEnable=VK_FALSE;depth->depthCompareOp=VK_COMPARE_OP_GREATER_OR_EQUAL;
        auto pipeline=vsg::GraphicsPipeline::create(pipelineLayout,stages,vsg::GraphicsPipelineStates{
            vsg::VertexInputState::create(),vsg::InputAssemblyState::create(),raster,vsg::MultisampleState::create(),blend,depth});
        auto state=vsg::StateGroup::create();state->add(vsg::BindGraphicsPipeline::create(pipeline));state->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,pipelineLayout,0,set));
        draw=vsg::Draw::create(6,0,0,0);state->addChild(draw);
        // Same transparent world bin as precipitation, before cab glass (10).
        auto depthSorted=vsg::DepthSorted::create(9,vsg::dsphere(0.0,0.0,0.0,double(range+20)),state);
        anchor->addChild(depthSorted);visible->addChild(false,anchor);
    }
    vsg::ref_ptr<vsg::Node> node()const{return visible;}
    bool hasSignalSmoke()const{
        for(const auto& p:particles)if(p.kind<.5f&&p.age<p.life)return true;return false;
    }
    float smokeAtSignal(vsg::dvec3 lens)const{
        float sum=0.f;
        for(const auto& p:particles){
            if(p.kind>.5f)continue;
            const float radius=p.size+p.age*.28f;
            const double d2=vsg::length2(p.p-lens);
            if(d2>double(radius+.20f)*double(radius+.20f))continue;
            sum+=ngsignalscatter::smokeOverlap(std::sqrt(d2),radius,p.age,p.life,false);
            if(sum>=1.5f)break;
        }
        return ngsignalscatter::localSmokeMedium(sum);
    }
    size_t count()const{return particles.size();} uint32_t drawCount()const{return draw->instanceCount;}
    uint64_t starts()const{return confirmedStarts;}
    uint64_t loadRises()const{return confirmedLoadRises;}
    void clear(){
        emitters.clear();particles.clear();ownerIdentity=nullptr;draw->instanceCount=0;
        if(on){on=false;visible->setAllChildren(false);}
    }
    // Accessors modelAt(index) -> Profile, analogAt(index) -> const vector<float>*.
    // Vehicles exposes real position/velocity/transform; owner identity allows a reset
    // on replacement. Call with connected=false on TCP disconnect.
    template<class Vehicles,class ModelAt,class AnalogAt>
    void update(float dt,vsg::dvec3 eye,float sunAltitude,vsg::dvec3 wind,
                const Vehicles& vehicles,ModelAt modelAt,AnalogAt analogAt,bool connected,vsg::dvec3 viewForward={}){
        if(!connected){clear();return;}
        dt=std::clamp(dt,0.f,.15f);
        if(vehicles.size()!=emitters.size()||ownerIdentity!=vehicles.data()){
            clear();emitters.resize(vehicles.size());ownerIdentity=vehicles.data();
            for(size_t i=0;i<vehicles.size();++i)emitters[i].profile=modelAt(i);
        }
        // CPU only O(number of genuine diesel units + budgeted particles).
        // Keep observed state for far units too, so no false startup on approach.
        std::array<std::pair<float,size_t>,6> closest;
        int n=0;const int limit[4]={1,2,4,6};const int maxEmit=limit[quality];
        for(size_t i=0;i<emitters.size();++i){
            auto& e=emitters[i];if(e.profile.model==ngdiesel::Model::None)continue;
            const auto* analog=analogAt(i);
            const auto observed=analog?ngdiesel::sample(e.profile,*analog):ngdiesel::Sample{};
            // One line per observed state change, never per frame/raw float.
            float rawStarter=0,rawIdle=0,handle=0,oil=0,aux=0;
            if(analog){
                ngdiesel::read(*analog,362,rawStarter);
                ngdiesel::read(*analog,316,rawIdle);
                if(e.profile.model==ngdiesel::Model::Tem15){
                    ngdiesel::read(*analog,62,handle);
                    ngdiesel::read(*analog,45,oil);
                    ngdiesel::read(*analog,53,aux);
                }
            }
            const int flags=(observed.valid?1:0)|(observed.starter?2:0)|(observed.running?4:0)|
                (handle>.5f?8:0)|(oil>.2f?16:0)|(aux>.15f?32:0);
            e.logCooldown=std::max(0.f,e.logCooldown-dt);
            if(flags!=e.observedFlags&&e.logCooldown<=0.f){
                e.observedFlags=flags;e.logCooldown=.25f;
                LOG_INFO("NG diesel %s observation vehicle %llu: valid=%d starter=%d running=%d raw362=%.3f raw316=%.3f TEM_handle62=%.3f oil45=%.3f aux53=%.3f sun=%.2f",e.profile.model==ngdiesel::Model::Tem15?"TEM15":"TEP70",(unsigned long long)i,int(observed.valid),int(observed.starter),int(observed.running),rawStarter,rawIdle,handle,oil,aux,sunAltitude);
            }
            e.response=e.state.step(observed,dt,sunAltitude);
            if(e.response.confirmedStart){++confirmedStarts;LOG_INFO("NG diesel %s: confirmed starter 362 -> engine 316..%d on vehicle %llu",e.profile.model==ngdiesel::Model::Tem15?"TEM15":"TEP70",316+e.profile.maxNotch,(unsigned long long)i);}
            if(e.response.highLoadEmber){LOG_INFO("NG diesel %s: confirmed high-load transition ember vehicle %llu, notch %.3f load %.3f glow %d",e.profile.model==ngdiesel::Model::Tem15?"TEM15":"TEP70",(unsigned long long)i,observed.notch,observed.load,int(e.response.hotGlow));}
            if(e.response.loadRise){++confirmedLoadRises;LOG_INFO("NG diesel %s: transient actual generator load on vehicle %llu",e.profile.model==ngdiesel::Model::Tem15?"TEM15":"TEP70",(unsigned long long)i);}
            if(e.response.sparkRate<=0&&e.response.smokeRate<=0&&!e.response.highLoadEmber)continue;
            float dist=float(vsg::length(vehicles[i].position-eye));
            e.distance=dist;if(dist>range)continue;
            int k=n;while(k>0&&closest[k-1].first>dist)--k;
            if(k>=maxEmit)continue;
            int next=std::min(n+1,maxEmit);
            for(int j=next-1;j>k;--j)closest[j]=closest[j-1];
            closest[k]={dist,i};n=next;
        }
        for(int k=0;k<n;++k){
            const auto i=closest[k].second;auto& e=emitters[i];const auto& vehicle=vehicles[i];
            const float scale[4]={.36f,.60f,.85f,1.f};
            const float distanceScale=1.f-0.65f*std::clamp(e.distance/range,0.f,1.f);
            if(e.response.highLoadEmber){
                const int count=(quality>=2&&e.distance<45.f)?2:1;
                for(int j=0;j<count;++j){auto& o=e.profile.outlets[e.state.nextOutlet++%unsigned(e.profile.count)];add(vehicle.transform->matrix,vehicle.velocity,o,true,dt,false,true);}
                if(e.response.hotGlow&&quality>0&&e.distance<45.f){auto& o=e.profile.outlets[e.state.nextOutlet++%unsigned(e.profile.count)];add(vehicle.transform->matrix,vehicle.velocity,o,true,dt,true);}
            }
            e.state.smokeCarry+=e.response.smokeRate*scale[quality]*distanceScale*dt;
            e.state.sparkCarry+=(e.response.startupBurst+e.response.sparkRate*dt)*scale[quality]*distanceScale;
            for(int j=0;j<12&&e.state.smokeCarry>=1.f;++j){e.state.smokeCarry-=1.f;auto& o=e.profile.outlets[e.state.nextOutlet++%unsigned(e.profile.count)];add(vehicle.transform->matrix,vehicle.velocity,o,false,dt);}
            for(int j=0;j<16&&e.state.sparkCarry>=1.f;++j){e.state.sparkCarry-=1.f;auto& o=e.profile.outlets[e.state.nextOutlet++%unsigned(e.profile.count)];add(vehicle.transform->matrix,vehicle.velocity,o,true,dt);}
            e.state.smokeCarry=std::min(e.state.smokeCarry,1.f);
            e.state.sparkCarry=std::min(e.state.sparkCarry,1.f);
        }
        for(auto& p:particles){
            p.age+=dt;
            if(p.kind>1.5f&&p.kind<2.5f){/* glow follows actual exhaust motion for its tiny lifetime */}
            else if(p.kind>0.5f){p.v.z-=7.4*dt;p.v.x+=(wind.x-p.v.x)*dt*1.2;p.v.y+=(wind.y-p.v.y)*dt*1.2;}
            else {
                p.v.x+=(wind.x-p.v.x)*dt*1.35;p.v.y+=(wind.y-p.v.y)*dt*1.35;
                p.v.z+=(.70-p.v.z)*dt*1.0;
                p.v.x+=std::sin(p.age*2.7+p.seed*14.0)*dt*.42;
                p.v.y+=std::cos(p.age*2.2+p.seed*13.0)*dt*.42;
            }
            p.p+=p.v*double(dt);
        }
        particles.erase(std::remove_if(particles.begin(),particles.end(),[&](const Particle& p){return p.age>=p.life||vsg::length2(p.p-eye)>double(range+30)*double(range+30);}),particles.end());
        const bool active=!particles.empty();
        if(!active){draw->instanceCount=0;if(on){on=false;visible->setAllChildren(false);}return;}
        // One batch sorted back-to-front, no per-particle scene node.
        std::sort(particles.begin(),particles.end(),[&](const Particle&a,const Particle&b){return vsg::length2(a.p-eye)>vsg::length2(b.p-eye);});
        const float day=std::clamp((sunAltitude+7.f)/20.f,0.f,1.f);
        anchor->matrix=vsg::translate(eye);
        data->at(0)=vsg::vec4(range,day,0,0);
        const double forwardLen=vsg::length(viewForward);size_t i=0;
        for(const auto& p:particles){auto delta=p.p-eye;
            float t=std::clamp(p.age/p.life,0.f,1.f),fade=(1.f-t);
            float radius=p.kind>.5f?p.size:p.size+p.age*.28f;
            if(forwardLen>1e-6&&vsg::dot(delta,viewForward)<forwardLen*(vsg::length(delta)*.15-radius*3.0))continue;
            float opacity;
            if(p.kind>.5f){opacity=-.86f*fade;if(p.kind>2.5f)opacity*=1.f-.34f*day;if(p.kind>1.5f&&p.kind<2.5f)opacity=-.88f*fade;}
            else{opacity=.25f*fade*fade*std::clamp(.24f+day*.76f,0.f,1.f);}
            vsg::vec4 col=p.kind>.5f?vsg::vec4(1.f,.39f,.075f,opacity):
                vsg::vec4(.28f+.24f*day,.30f+.24f*day,.32f+.24f*day,opacity);
            data->at(1+i)=vsg::vec4(float(delta.x),float(delta.y),float(delta.z),radius);
            data->at(1+Max+i)=col;
            data->at(1+2*Max+i)=vsg::vec4(float(p.v.x),float(p.v.y),float(p.v.z),(p.kind>1.5f&&p.kind<2.5f)?-std::max(.001f,p.seed):p.seed);++i;
        }
        if(i>0)data->dirty();draw->instanceCount=uint32_t(i);
        if((i>0)!=on){on=(i>0);visible->setAllChildren(on);}
    }
};
