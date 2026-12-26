#pragma once
#include "NgSignalLens.h"
#include "NgSignalScatterPolicy.h"
#include "TrafficLightsHandler.h"
#include "Logger.h"
#include <vsg/all.h>
#include <algorithm>
#include <cmath>

class NgSignalBeams {
    vsg::ref_ptr<vsg::Switch> visible;
    vsg::ref_ptr<vsg::MatrixTransform> anchor;
    vsg::ref_ptr<vsg::vec4Array> data;
    vsg::ref_ptr<vsg::Draw> draw;
    int quality=0; size_t previousCount=0; bool on=false;
public:
    explicit NgSignalBeams(int q):quality(std::clamp(q,0,3)){
        visible=vsg::Switch::create();anchor=vsg::MatrixTransform::create();
        vsg::Data::Properties props;props.dataVariance=vsg::DYNAMIC_DATA;
        data=vsg::vec4Array::create(1+4*ngsignal::Beams::Max,vsg::vec4(),props);
        static const std::string vs=R"glsl(#version 450
layout(push_constant) uniform Push {mat4 projection;mat4 modelview;} pc;
layout(set=0,binding=0) uniform SignalBeams {vec4 meta;vec4 lens[24];vec4 axis[24];vec4 color[24];vec4 hood[24];} u;
layout(location=0) out vec2 uv;
layout(location=1) flat out vec4 paint;
layout(location=2) flat out int shape;
const vec2 corners[6]=vec2[](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
void main(){
    int i=gl_InstanceIndex/2;shape=gl_InstanceIndex%2;
    vec4 l=u.lens[i],a=u.axis[i],c=u.color[i],g=u.hood[i];
    vec3 p=(pc.modelview*vec4(l.xyz,1.)).xyz;
    vec3 dir=normalize(mat3(pc.modelview)*a.xyz);
    float d=length(p);
    vec3 toEye=-p/max(d,.01);
    float facing=dot(dir,toEye);
    float side=sqrt(max(0.,1.-facing*facing));
    float opacity=c.a*exp(-d*u.meta.y)*(1.-smoothstep(u.meta.z*.77,u.meta.z,d));
    uv=corners[gl_VertexIndex];paint=vec4(c.rgb,0.);
    // Real geometry-derived hood mouth. No geometry/depth trick: both primitives
    // start beyond the actual visor and use the normal opaque scene depth test.
    vec3 mouth=p+dir*(g.x+.055);
    if(p.z>-.06||mouth.z>-.10||d<.3||opacity<.001||g.x<=0.||facing<=0.){gl_Position=vec4(0,0,0,1);return;}
    if(shape==0){
        // A compact aperture-plane glow, not an oversized view-facing sphere.
        // On oblique views its ellipse contracts naturally and fades. Every
        // vertex lies forward of the hood plane, not inside the signal head.
        float radius=l.w*(1.15+.70*g.y);
        float visibility=smoothstep(.48,.92,facing);
        vec3 right=cross(dir,toEye);
        if(dot(right,right)<.001)right=cross(dir,vec3(0.,1.,0.));
        if(dot(right,right)<.001)right=cross(dir,vec3(1.,0.,0.));
        right=normalize(right);
        vec3 up=normalize(cross(right,dir));
        paint.a=opacity*visibility*.33;
        gl_Position=pc.projection*vec4(mouth+radius*(uv.x*right+uv.y*up),1.);
    }else{
        // Short soft aerial scattering along the lit lens axis, from the mouth
        // into the weather, not an illuminated cone extending inside the hood.
        float visibility=smoothstep(.015,.25,facing)*smoothstep(.20,.70,side);
        float len=min(a.w,d*.35+.45);
        if(dir.z>0.)len=min(len,(-mouth.z-.18)/dir.z);
        vec3 perpendicular=cross(dir,toEye);
        float plen=length(perpendicular);
        if(plen<.04||len<=.1){gl_Position=vec4(0,0,0,1);return;}
        perpendicular/=plen;
        float along=(uv.x+1.)*.5;
        vec3 centre=mouth+dir*(along*len);
        float width=l.w*(.76+.74*along)+len*along*.035;
        vec3 eye=centre+perpendicular*uv.y*width;
        paint.a=opacity*visibility*.19;
        gl_Position=pc.projection*vec4(eye,1.);
    }
}
)glsl";
        static const std::string fs=R"glsl(#version 450
layout(location=0) in vec2 uv;
layout(location=1) flat in vec4 paint;
layout(location=2) flat in int shape;
layout(location=0) out vec4 outColor;
void main(){
    float a=0.;
    if(shape==0){
        float r=length(uv); if(r>=1.)discard;
        a=(.40*exp(-r*r*8.0)+.60*exp(-r*r*4.2))*(1.-smoothstep(.20,1.,r));
    }else{
        float t=uv.x*.5+.5, y=abs(uv.y);
        a=exp(-y*y*2.1)*exp(-t*2.2)*smoothstep(0.,.16,t)*(1.-smoothstep(.32,1.,t))*(1.-smoothstep(.18,1.,y));
    }
    a*=paint.a;if(a<.001)discard;
    outColor=vec4(paint.rgb,a);
}
)glsl";
        auto stages=vsg::ShaderStages{vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vs),vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",fs)};
        auto layout=vsg::DescriptorSetLayout::create(vsg::DescriptorSetLayoutBindings{{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT,nullptr}});
        auto pipelineLayout=vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{layout},vsg::PushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT,0,128}});
        auto descriptor=vsg::DescriptorBuffer::create(data,0,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        auto set=vsg::DescriptorSet::create(layout,vsg::Descriptors{descriptor});
        auto raster=vsg::RasterizationState::create();raster->cullMode=VK_CULL_MODE_NONE;
        auto blend=vsg::ColorBlendState::create();blend->configureAttachments(true);
        // Add scattered light, don't darken the underlying environment.
        auto& b=blend->attachments.front();b.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;b.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
        auto depth=vsg::DepthStencilState::create();depth->depthWriteEnable=VK_FALSE;depth->depthCompareOp=VK_COMPARE_OP_GREATER_OR_EQUAL;
        auto pipeline=vsg::GraphicsPipeline::create(pipelineLayout,stages,vsg::GraphicsPipelineStates{vsg::VertexInputState::create(),vsg::InputAssemblyState::create(),raster,vsg::MultisampleState::create(),blend,depth});
        auto state=vsg::StateGroup::create();state->add(vsg::BindGraphicsPipeline::create(pipeline));state->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,pipelineLayout,0,set));
        draw=vsg::Draw::create(6,0,0,0);state->addChild(draw);
        // Render after route alpha surfaces and before cab glass weather.
        anchor->addChild(vsg::DepthSorted::create(11,vsg::dsphere(0,0,0,330),state));
        visible->addChild(false,anchor);
    }
    vsg::ref_ptr<vsg::Node> node()const{return visible;}
    template<class SmokeAt>
    void update(const TrafficLightsHandler* handler,vsg::dvec3 eye,vsg::dvec3 direction,bool connected,int weather,bool winter,float precip,float thunder,float altitude,bool hasSmoke,SmokeAt smokeAt,float fogStrength=1.f){
        const float amount=std::clamp(precip,0.f,1.f);
        const float medium=ngsignalscatter::weatherMedium(weather,winter,amount,thunder)*(weather==13?std::clamp(fogStrength,0.f,1.f):1.f);
        const float night=std::clamp((8.f-altitude)/15.f,0.f,1.f);
        constexpr size_t limits[4]={4,8,16,24};
        constexpr double ranges[4]={125.,170.,225.,285.};
        const double range=ranges[quality]*(1.-.40*medium*std::max(amount,weather==13?.8f:0.f));
        ngsignal::Beams candidates,active;
        std::array<float,ngsignal::Beams::Max> sourceMedium{};
        if(connected&&handler&&(medium>0.f||hasSmoke)&&vsg::length2(direction)>.001)
            candidates=handler->visibleBeams(eye,vsg::normalize(direction),range,hasSmoke&&medium<=0.f?ngsignal::Beams::Max:limits[quality]);
        size_t localCount=0;float maxMedium=medium;
        for(size_t i=0;i<candidates.count&&active.count<limits[quality];++i){
            const auto& b=candidates.items[i];if(b.hoodDepth<=0.f)continue;float local=medium;
            if(local<=0.f&&hasSmoke)local=smokeAt(b.p);
            if(local<=0.f)continue;
            if(medium<=0.f)++localCount;
            sourceMedium[active.count]=local;active.items[active.count++]=b;maxMedium=std::max(maxMedium,local);
        }
        if(active.count!=previousCount){LOG_INFO("NG signal scattering: %llu active lenses, medium %.2f, quality %d, local smoke %llu",(unsigned long long)active.count,medium,quality,(unsigned long long)localCount);previousCount=active.count;}
        if(active.count==0){if(on){on=false;visible->setAllChildren(false);}return;}
        if(!on){on=true;visible->setAllChildren(true);}
        const vsg::dvec3 origin(std::floor(eye.x/32.)*32.,std::floor(eye.y/32.)*32.,std::floor(eye.z/32.)*32.);
        anchor->matrix=vsg::translate(origin);
        const float extinction=weather==13?.020f:(.0014f+.004f*medium+.011f*amount*amount*(winter?1.f:.35f));
        data->at(0)=vsg::vec4(maxMedium,extinction,float(range),0);
        for(size_t i=0;i<active.count;++i){
            const auto& b=active.items[i];auto p=b.p-origin;
            // Smoke intersecting the lens illuminates only a short local region.
            float len=medium>0.f?(1.25f+3.1f*sourceMedium[i])*(1.f-.32f*amount*amount):(.55f+1.1f*sourceMedium[i]);
            if(weather==13)len*=.80f;
            const float strength=sourceMedium[i]*(.19f+.81f*night);
            data->at(1+i)=vsg::vec4(float(p.x),float(p.y),float(p.z),b.radius);
            data->at(1+ngsignal::Beams::Max+i)=vsg::vec4(vsg::vec3(b.dir),len);
            data->at(1+2*ngsignal::Beams::Max+i)=vsg::vec4(b.color,strength);
            data->at(1+3*ngsignal::Beams::Max+i)=vsg::vec4(b.hoodDepth,sourceMedium[i],0,0);
        }
        draw->instanceCount=uint32_t(active.count*2);data->dirty();
    }
};