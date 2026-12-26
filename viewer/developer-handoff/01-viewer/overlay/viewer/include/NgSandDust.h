#pragma once
#include "NgSandDustModel.h"
#include <vsg/all.h>
#include <algorithm>
#include <array>
#include <vector>

// No stock source enabled. A future adapter must pass measured positive flow
// and actual nozzle/rail geometry for locomotive only, never for a wagon.
class NgSandDust {
public:
    struct Nozzle {
        uint64_t id=0; // stable vehicle+nozzle identity
        ngsand::FlowEvidence evidence;
        vsg::dvec3 position{},velocity{};
        double railZ=0.;
    };
private:
    static constexpr int Max=96;
    struct Particle {
        vsg::dvec3 p{},v{};
        float age=0.f,life=.5f,radius=.02f;
        double railZ=0.;
    };
    struct Carry {uint64_t id=0;float fraction=0;bool used=false;};
    std::array<Carry,24> carry{};
    std::vector<Particle> pool;
    vsg::ref_ptr<vsg::Switch> visible;
    vsg::ref_ptr<vsg::MatrixTransform> anchor;
    vsg::ref_ptr<vsg::vec4Array> data;
    vsg::ref_ptr<vsg::Draw> draw;
    uint32_t rng=0x5cd16f03u;
    int quality=0,capacity=12;
    float range=28.f;
    float random(){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return float(rng>>8)*(1.f/16777216.f);}
    void add(const Nozzle& n){
        if(pool.size()>=size_t(capacity))return;
        Particle p;
        p.railZ=n.railZ;p.p=n.position;
        // Jet starts at verified nozzle and heads toward the rail. No wheel
        // smoke, sparks or ambient emission with an empty hopper.
        p.p.x+=(random()-.5f)*.04;p.p.y+=(random()-.5f)*.04;
        p.v=n.velocity+vsg::dvec3((random()-.5f)*.14,(random()-.5f)*.14,-1.3-random()*.8);
        p.life=.35f+.45f*random();p.radius=.025f+.027f*random();pool.push_back(p);
    }
public:
    explicit NgSandDust(int q):quality(std::clamp(q,0,3)){
        constexpr int limits[4]={12,24,64,96};
        constexpr float ranges[4]={28,42,65,90};
        capacity=limits[quality];range=ranges[quality];pool.reserve(Max);
        visible=vsg::Switch::create();anchor=vsg::MatrixTransform::create();
        vsg::Data::Properties props;props.dataVariance=vsg::DYNAMIC_DATA;
        data=vsg::vec4Array::create(2*Max,vsg::vec4(),props);
        static const std::string vs=R"glsl(#version 450
layout(push_constant) uniform Push {mat4 projection;mat4 modelview;} pc;
layout(set=0,binding=0) uniform Dust {vec4 pos[96];vec4 rgba[96];} u;
layout(location=0) out vec2 uv;
layout(location=1) out vec4 paint;
const vec2 corners[6]=vec2[](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
void main(){int i=gl_InstanceIndex;vec4 p=u.pos[i];vec4 e=pc.modelview*vec4(p.xyz,1);uv=corners[gl_VertexIndex];paint=u.rgba[i];if(e.z>-.03){paint.a=0;gl_Position=vec4(0,0,0,1);return;}gl_Position=pc.projection*vec4(e.xy+uv*p.w,e.z,e.w);}
)glsl";
        static const std::string fs=R"glsl(#version 450
layout(location=0) in vec2 uv;layout(location=1) in vec4 paint;layout(location=0) out vec4 outColor;
void main(){float r=dot(uv,uv);if(r>=1||paint.a<=.001)discard;float a=1.-smoothstep(.03,1.,r);outColor=vec4(paint.rgb,paint.a*a*a);}
)glsl";
        auto stages=vsg::ShaderStages{vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vs),vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",fs)};
        auto layout=vsg::DescriptorSetLayout::create(vsg::DescriptorSetLayoutBindings{{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT,nullptr}});
        auto pipelineLayout=vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{layout},vsg::PushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT,0,128}});
        auto desc=vsg::DescriptorBuffer::create(data,0,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        auto set=vsg::DescriptorSet::create(layout,vsg::Descriptors{desc});
        auto raster=vsg::RasterizationState::create();raster->cullMode=VK_CULL_MODE_NONE;
        auto blend=vsg::ColorBlendState::create();blend->configureAttachments(true);
        auto depth=vsg::DepthStencilState::create();depth->depthWriteEnable=VK_FALSE;depth->depthCompareOp=VK_COMPARE_OP_GREATER_OR_EQUAL;
        auto pipeline=vsg::GraphicsPipeline::create(pipelineLayout,stages,vsg::GraphicsPipelineStates{
            vsg::VertexInputState::create(),vsg::InputAssemblyState::create(),raster,vsg::MultisampleState::create(),blend,depth});
        auto state=vsg::StateGroup::create();state->add(vsg::BindGraphicsPipeline::create(pipeline));state->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,pipelineLayout,0,set));
        draw=vsg::Draw::create(6,0,0,0);state->addChild(draw);
        anchor->addChild(vsg::DepthSorted::create(9,vsg::dsphere(0.,0.,0.,double(range+5)),state));visible->addChild(false,anchor);
    }
    vsg::ref_ptr<vsg::Node> node()const{return visible;}
    size_t count()const{return pool.size();}
    uint32_t drawCount()const{return draw->instanceCount;}
    void clear(){pool.clear();carry={};draw->instanceCount=0;visible->setAllChildren(false);}
    void update(float dt,vsg::dvec3 eye,vsg::dvec3 viewForward,vsg::dvec3 wind,
                float sunAltitude,float wetness,const std::vector<Nozzle>& nozzles,bool connected){
        if(!connected){clear();return;}
        dt=std::clamp(dt,0.f,.1f);
        constexpr float qScale[4]={.25f,.45f,.72f,1.f};
        wetness=std::clamp(wetness,0.f,1.f);
        // Existing real grains settle; no dust is emitted from unknown data.
        for(auto& c:carry)c.used=false;
        for(const auto& n:nozzles){
            float rate=ngsand::emissionRate(n.evidence);
            if(rate<=0.f||n.id==0||!ngweather::finiteFloat(float(n.railZ))||!ngweather::finiteFloat(float(n.position.x))||!ngweather::finiteFloat(float(n.position.y))||!ngweather::finiteFloat(float(n.position.z))||!ngweather::finiteFloat(float(n.velocity.x))||!ngweather::finiteFloat(float(n.velocity.y))||!ngweather::finiteFloat(float(n.velocity.z))||n.position.z<n.railZ||
               n.position.z-n.railZ>.8||vsg::length2(n.position-eye)>range*range)continue;
            auto same=std::find_if(carry.begin(),carry.end(),[&](const Carry& c){return c.id==n.id;});
            if(same==carry.end())same=std::find_if(carry.begin(),carry.end(),[](const Carry& c){return c.id==0;});
            if(same==carry.end()||same->used)continue;
            same->id=n.id;same->used=true;same->fraction+=rate*qScale[quality]*(1.f-.78f*wetness)*dt;
            for(int i=0;i<3&&same->fraction>=1.f;++i){same->fraction-=1.f;add(n);}
        }
        for(auto& c:carry)if(!c.used)c={};
        for(auto& p:pool){
            p.age+=dt;
            p.v.x+=(wind.x-p.v.x)*dt*4.;p.v.y+=(wind.y-p.v.y)*dt*4.;
            p.v.z-=dt*3.;p.p+=p.v*double(dt);
            if(p.p.z<p.railZ){p.p.z=p.railZ+.015;p.v.z=.14*p.v.z*-1.;p.v.x*=.45;p.v.y*=.45;}
        }
        pool.erase(std::remove_if(pool.begin(),pool.end(),[&](const Particle& p){return p.age>=p.life||vsg::length2(p.p-eye)>range*range;}),pool.end());
        if(pool.empty()){draw->instanceCount=0;visible->setAllChildren(false);return;}
        std::sort(pool.begin(),pool.end(),[&](const Particle& a,const Particle& b){return vsg::length2(a.p-eye)>vsg::length2(b.p-eye);});
        anchor->matrix=vsg::translate(eye);
        float light=std::clamp((sunAltitude+5.f)/18.f,.1f,1.f);
        double fl=vsg::length(viewForward);size_t i=0;
        for(const auto& p:pool){
            auto d=p.p-eye;
            float radius=p.radius+p.age*.13f;
            if(fl>1e-6&&vsg::dot(d,viewForward)<fl*(vsg::length(d)*.15-radius*3.))continue;
            float fade=(1.f-p.age/p.life);float opacity=.25f*fade*fade*light;
            data->at(i)=vsg::vec4(float(d.x),float(d.y),float(d.z),radius);
            data->at(Max+i)=vsg::vec4(.63f*light,.55f*light,.39f*light,opacity);++i;
        }
        draw->instanceCount=uint32_t(i);visible->setAllChildren(i>0);if(i)data->dirty();
    }
};
