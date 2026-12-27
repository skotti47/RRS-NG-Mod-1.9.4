#pragma once
// Real planar mirrors, one bounded off-screen reflection per visible mirror.
// Physically reflected camera and off-axis projection. No screen grab or invented scene.
#include <vsg/all.h>
#include "VehicleExterior.h"
#include "NgMirrorProfiles.h"
#include "NgNyProfile.h"
#include "NgMirrorMask.h"
#include "NgPipelineSafety.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <string>
#include <vector>
#include <functional>
#include <unordered_map>
namespace ngmirror {
struct Quality {uint32_t width,height;double farDistance,seconds;int count;};
inline Quality quality(int q){switch(q){case 1:return {128,192,90,.125,2};case 2:return {256,384,180,.067,2};case 3:return {384,576,350,.04,2};default:return {0,0,0,0,0};}}
inline std::string pathKey(std::string p){p=ngny::profilePath(p);std::replace(p.begin(),p.end(),'\\','/');for(auto& c:p)c=char(std::tolower(static_cast<unsigned char>(c)));if(p.empty()||p.front()!='/')p.insert(p.begin(),'/');return p;}
inline bool suffix(const std::string& p,const std::string& s){return p.size()>=s.size()&&p.compare(p.size()-s.size(),s.size(),s)==0;}
inline vsg::dvec3 toVehicle(vsg::dvec3 p){return {p.x,-p.z,p.y};}
inline bool valid(vsg::dvec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
struct PlaneCamera {vsg::dvec3 eye{},center{},right{},up{},normal{};vsg::dmat4 proj{};double loX=0,hiX=0,loY=0,hiY=0,distance=0;};
inline bool planeCamera(const std::vector<vsg::dvec3>& points,vsg::dvec3 normal,vsg::dvec3 eye,double farDist,PlaneCamera& out,double maxDistance=8.0){
    if(points.size()<3||!valid(normal)||!valid(eye)||vsg::length(normal)<.9)return false;
    auto n=vsg::normalize(normal);vsg::dvec3 center{};for(auto p:points){if(!valid(p))return false;center+=p;}center=center/double(points.size());
    const double d=vsg::dot(eye-center,n);if(d<.035||d>maxDistance||farDist<=d+.1)return false;
    auto u=vsg::dvec3(0,0,1)-n*vsg::dot(vsg::dvec3(0,0,1),n);if(vsg::length(u)<.1)return false;u=vsg::normalize(u);
    auto r=vsg::normalize(vsg::cross(n,u));u=vsg::normalize(vsg::cross(r,n));
    const auto reflectedEye=eye-n*(2*d);
    double l=1e9,rr=-1e9,b=1e9,t=-1e9;for(auto p:points){auto local=p-center;auto x=vsg::dot(local,r),y=vsg::dot(local,u);l=std::min(l,x);rr=std::max(rr,x);b=std::min(b,y);t=std::max(t,y);}
    if(rr-l<.025||t-b<.025||rr-l>1.5||t-b>1.5)return false;
    auto dist=center-reflectedEye;const auto cx=vsg::dot(dist,r),cy=vsg::dot(dist,u);const double near=d+.12;const double k=near/d;
    out.eye=reflectedEye;out.center=center;out.normal=n;out.right=r;out.up=u;out.loX=l;out.hiX=rr;out.loY=b;out.hiY=t;out.distance=d;
    // Curved railway mirrors provide a broader rear view than the low-poly flat plate.
    // Keep the measured center ray, widen the reflected cone, and clip the mirror housing itself.
    const double mx=(l+rr)*.5,my=(b+t)*.5,wx=(rr-l)*1.75,wy=(t-b)*1.75;
    out.proj=vsg::perspective((mx-wx+cx)*k,(mx+wx+cx)*k,(my-wy+cy)*k,(my+wy+cy)*k,near,farDist);return true;
}
class MatrixProjection:public vsg::Inherit<vsg::ProjectionMatrix,MatrixProjection>{public:vsg::dmat4 matrix;vsg::dmat4 transform()const override{return matrix;}};
class Effect {
    static constexpr int MaxVertices=64;
    struct Slot {
        vsg::ref_ptr<vsg::Switch> pass=vsg::Switch::create(), panel=vsg::Switch::create();
        vsg::ref_ptr<vsg::LookAt> look=vsg::LookAt::create();
        vsg::ref_ptr<MatrixProjection> proj=MatrixProjection::create();
        vsg::ref_ptr<vsg::MatrixTransform> anchor=vsg::MatrixTransform::create();
        vsg::ref_ptr<vsg::vec3Array> positions;
        vsg::ref_ptr<vsg::vec2Array> uv;
        vsg::ref_ptr<vsg::VertexIndexDraw> draw; vsg::ref_ptr<vsg::View> reflection; vsg::ref_ptr<vsg::vec4Value> frost;
        const MirrorProfile* last=nullptr;const VehicleExterior* vehicle=nullptr;
        double lastTime=-1e6; vsg::dvec3 lastEye{}; bool initialized=false, glassBlocked=false, focused=false;
    };
    std::array<Slot,2> mirrorSlots{};
    Quality q; int level; double frameMean=1./60.,lastFrame=-1.,lastPass=-1e6; std::unordered_map<const VehicleExterior*,float> ice;
    unsigned passesRendered=0,frames=0,blockedFrames=0,iceFrames=0,gazeSkipped=0,idleSkipped=0; const VehicleExterior* motionVehicle=nullptr;bool moving=false;
    vsg::ref_ptr<vsg::Group> passes=vsg::Group::create(),panels=vsg::Group::create();
    static vsg::ref_ptr<vsg::Image> image(VkFormat format,VkExtent2D extent,VkImageUsageFlags use){auto i=vsg::Image::create();i->imageType=VK_IMAGE_TYPE_2D;i->format=format;i->extent={extent.width,extent.height,1};i->mipLevels=1;i->arrayLayers=1;i->samples=VK_SAMPLE_COUNT_1_BIT;i->tiling=VK_IMAGE_TILING_OPTIMAL;i->usage=use;return i;}
    static vsg::ref_ptr<vsg::RenderPass> renderPass(vsg::Device* d,VkFormat color,VkFormat depth){
        auto c=vsg::defaultColorAttachment(color);c.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;c.finalLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;c.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        auto z=vsg::defaultDepthAttachment(depth);z.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;z.finalLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;z.storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        vsg::SubpassDescription sub;sub.colorAttachments={{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,0}};sub.depthStencilAttachments={{1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,0}};
        vsg::SubpassDependency a{};a.srcSubpass=VK_SUBPASS_EXTERNAL;a.dstSubpass=0;a.srcStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;a.dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;a.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;a.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;a.dependencyFlags=0;
        vsg::SubpassDependency b{};b.srcSubpass=0;b.dstSubpass=VK_SUBPASS_EXTERNAL;b.srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;b.dstStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;b.dependencyFlags=0;
        return vsg::RenderPass::create(d,vsg::RenderPass::Attachments{c,z},vsg::RenderPass::Subpasses{sub},vsg::RenderPass::Dependencies{a,b});
    }
    void createSlot(Slot& s,vsg::Device* d,const vsg::ref_ptr<vsg::Node>& scene){
        const VkExtent2D extent{q.width,q.height};constexpr VkFormat color=VK_FORMAT_R8G8B8A8_SRGB,depth=VK_FORMAT_D32_SFLOAT;
        auto colorView=vsg::createImageView(d,image(color,extent,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT),VK_IMAGE_ASPECT_COLOR_BIT);
        auto depthView=vsg::createImageView(d,image(depth,extent,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT),VK_IMAGE_ASPECT_DEPTH_BIT);
        auto rp=renderPass(d,color,depth);
        auto fb=vsg::Framebuffer::create(rp,vsg::ImageViews{colorView,depthView},q.width,q.height,1);
        auto viewport=vsg::ViewportState::create();viewport->set(0,0,q.width,q.height);
        auto camera=vsg::Camera::create(s.proj,s.look,viewport);s.proj->matrix=vsg::perspective(vsg::radians(65.0),double(q.width)/q.height,.1,q.farDistance);
        auto view=vsg::View::create(camera,scene,vsg::RECORD_ALL);ngpipeline::configure(*view);view->LODScale=level==1?4.5:level==2?3.0:2.0;s.reflection=view;view->mask=reflectionMask;view->viewDependentState->maxShadowDistance=0.0;view->viewDependentState->shadowSettingsOverride[{}]={};
        auto rg=vsg::RenderGraph::create();rg->framebuffer=fb;rg->renderPass=rp;rg->renderArea={{0,0},extent};rg->viewportState=viewport;rg->setClearValues({{.06f,.07f,.09f,1.f}},{0.0f,0});rg->addChild(view);
        s.pass->addChild(true,rg);passes->addChild(s.pass);
        const std::string vert=R"glsl(#version 450
layout(push_constant) uniform PushConstants {mat4 projection;mat4 modelview;} pc;
layout(location=0) in vec3 pos;layout(location=1) in vec2 uv;
layout(location=0) out vec2 texcoord;
void main(){texcoord=uv;gl_Position=pc.projection*pc.modelview*vec4(pos,1);}
)glsl";
        const std::string frag=R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D reflected;
layout(set=0,binding=1) uniform Frost {vec4 v;} ice;
layout(location=0) in vec2 texcoord;layout(location=0) out vec4 color;
float hash(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}
float grain(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);}
vec3 iceColor(vec2 uv){float n=grain(uv*18.)*.56+grain(uv*67.)*.31+hash(floor(uv*180.))*.13;return mix(vec3(.17,.22,.26),vec3(.45,.51,.56),n)*ice.v.y;}
void main(){vec3 c=texture(reflected,clamp(texcoord,vec2(.002),vec2(.998))).rgb;float f=smoothstep(.15,.80,ice.v.x);color=vec4(mix(c*.87,iceColor(texcoord),f),1.);}
)glsl";
        auto setLayout=vsg::DescriptorSetLayout::create(vsg::DescriptorSetLayoutBindings{{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},{1,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}});
        auto layout=vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{setLayout},vsg::PushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT,0,128}});
        auto sampler=vsg::Sampler::create();sampler->addressModeU=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;sampler->addressModeV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;sampler->minFilter=VK_FILTER_LINEAR;sampler->magFilter=VK_FILTER_LINEAR;
        auto info=vsg::ImageInfo::create(sampler,colorView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);auto di=vsg::DescriptorImage::create(info,0,0);
        vsg::Data::Properties fp;fp.dataVariance=vsg::DYNAMIC_DATA;s.frost=vsg::vec4Value::create(vsg::vec4(0.f,1.f,0.f,0.f));s.frost->properties.dataVariance=vsg::DYNAMIC_DATA; auto lighting=vsg::DescriptorBuffer::create(s.frost,1,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);auto set=vsg::DescriptorSet::create(setLayout,vsg::Descriptors{di,lighting});
        auto input=vsg::VertexInputState::create(vsg::VertexInputState::Bindings{{0,sizeof(vsg::vec3),VK_VERTEX_INPUT_RATE_VERTEX},{1,sizeof(vsg::vec2),VK_VERTEX_INPUT_RATE_VERTEX}},vsg::VertexInputState::Attributes{{0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{1,1,VK_FORMAT_R32G32_SFLOAT,0}});
        auto raster=vsg::RasterizationState::create();raster->cullMode=VK_CULL_MODE_NONE;
        auto depthState=vsg::DepthStencilState::create();depthState->depthWriteEnable=VK_TRUE;
        auto pipe=vsg::GraphicsPipeline::create(layout,vsg::ShaderStages{vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vert),vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",frag)},vsg::GraphicsPipelineStates{input,vsg::InputAssemblyState::create(),raster,vsg::MultisampleState::create(),vsg::ColorBlendState::create(),depthState});
        vsg::Data::Properties props;props.dataVariance=vsg::DYNAMIC_DATA;
        s.positions=vsg::vec3Array::create(MaxVertices,props);s.uv=vsg::vec2Array::create(MaxVertices,props);
        auto indices=vsg::ushortArray::create((MaxVertices-2)*3);for(uint16_t i=1;i<MaxVertices-1;++i){indices->at((i-1)*3)=0;indices->at((i-1)*3+1)=i;indices->at((i-1)*3+2)=i+1;}
        s.draw=vsg::VertexIndexDraw::create();s.draw->assignArrays(vsg::DataList{s.positions,s.uv});s.draw->assignIndices(indices);s.draw->indexCount=0;s.draw->instanceCount=1;
        auto state=vsg::StateGroup::create();state->add(vsg::BindGraphicsPipeline::create(pipe));state->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,set));state->addChild(s.draw);s.anchor->addChild(state);s.panel->addChild(vsg::Mask(0x2),s.anchor);
        const std::string iceFrag=R"glsl(#version 450
layout(set=0,binding=0) uniform Frost {vec4 v;} ice;
layout(location=0) in vec2 texcoord;layout(location=0) out vec4 color;
float hash(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}
float grain(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);}
void main(){float n=grain(texcoord*18.)*.56+grain(texcoord*67.)*.31+hash(floor(texcoord*180.))*.13;
vec3 c=mix(vec3(.15,.20,.24),vec3(.48,.54,.59),n*mix(.5,1.,ice.v.x));color=vec4(c*ice.v.y,1.);}
)glsl";
        auto iceSetLayout=vsg::DescriptorSetLayout::create(vsg::DescriptorSetLayoutBindings{{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}});
        auto iceLayout=vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{iceSetLayout},vsg::PushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT,0,128}});
        auto iceSet=vsg::DescriptorSet::create(iceSetLayout,vsg::Descriptors{vsg::DescriptorBuffer::create(s.frost,0,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)});
        auto icePipe=vsg::GraphicsPipeline::create(iceLayout,vsg::ShaderStages{vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vert),vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",iceFrag)},vsg::GraphicsPipelineStates{input,vsg::InputAssemblyState::create(),raster,vsg::MultisampleState::create(),vsg::ColorBlendState::create(),depthState});
        auto iceState=vsg::StateGroup::create();iceState->add(vsg::BindGraphicsPipeline::create(icePipe));iceState->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,iceLayout,0,iceSet));iceState->addChild(s.draw);
        // Both styles share geometry/transform; independent Switch children are compiled at startup.
        s.anchor->children.clear();auto style=vsg::Switch::create();style->addChild(true,state);style->addChild(true,iceState);s.anchor->addChild(style);
        panels->addChild(s.panel);
    }
public:
    Effect(int level,vsg::Device* device,const vsg::ref_ptr<vsg::Node>& scene):q(quality(level)),level(level){for(int i=0;i<q.count;i++)createSlot(mirrorSlots[i],device,scene);}
    vsg::ref_ptr<vsg::Group> prePasses() const{return passes;}
    vsg::ref_ptr<vsg::Group> surfaces()const{return panels;}
    void deactivate(){for(int i=0;i<q.count;i++){mirrorSlots[i].pass->setAllChildren(false);mirrorSlots[i].panel->setAllChildren(false);}}
    // Ownership or viewed vehicle changed: discard the old reflection image
    // before showing another cab. Keep only the small ice history, not render work.
    void resetOwner(){
        deactivate();
        for(int i=0;i<q.count;i++){
            auto& s=mirrorSlots[i];s.initialized=false;s.last=nullptr;s.vehicle=nullptr;
            s.glassBlocked=false;s.focused=false;s.lastTime=-1e6;
        }
        motionVehicle=nullptr;moving=false;lastFrame=-1.;lastPass=-1e6;
    }
    struct Stats {unsigned passes,frames,blocked,iced,gazeSkipped,idleSkipped;double fps;};
    Stats takeStats(){Stats s{passesRendered,frames,blockedFrames,iceFrames,gazeSkipped,idleSkipped,1./std::max(.001,frameMean)};passesRendered=frames=blockedFrames=iceFrames=gazeSkipped=idleSkipped=0;return s;}
    int update(const VehicleExterior* vehicle,bool cabin,const vsg::dvec3& eye,const vsg::dmat4& mainVP,double time,
        uint32_t width,uint32_t height,float snow,float shelter,float ambient,float solar,double fpsTarget,
        const std::function<float(vsg::dvec3,vsg::dvec3)>& glassOpacity){
        ++frames;
        const double dt=lastFrame>=0.?std::clamp(time-lastFrame,0.0,0.25):0.;lastFrame=time;
        if(dt>0.)frameMean+=(dt-frameMean)*(1.-std::exp(-dt/0.8));
        float frost=0.f;
        if(motionVehicle!=vehicle){moving=false;motionVehicle=vehicle;}
        if(vehicle){const double speed2=vsg::length2(vehicle->velocity);moving=speed2>(moving?.0036:.0144);}else moving=false;
        if(vehicle){
            auto& coating=ice[vehicle];
            // Independent, persistent external mirror coating. Heavy snow accumulates,
            // clear winter retains ice, warm seasons melt it; no reflection pass required.
            const float deposition=.025f*std::pow(std::clamp(snow,0.f,1.f),2.4f)*std::clamp(shelter,0.f,1.f);
            const float melt=snow<0.f?.065f:.00045f+float(vsg::length(vehicle->velocity))*.000015f;
            coating=std::clamp(coating+float(dt)*(deposition-melt),0.f,1.f);frost=coating;
        }
        const float day=std::clamp((solar+6.f)/11.f,0.f,1.f);
        const float light=std::clamp(day*(.35f+.65f*std::sqrt(std::clamp(ambient,0.f,1.f)))+(1.f-day)*.32f*std::sqrt(std::clamp(ambient,0.f,1.f)),0.f,1.f);
        struct Candidate {const MirrorProfile* spec;std::vector<vsg::dvec3> vertices;PlaneCamera cam;double priority,pixels,gazeDistance;bool blocked,icy;};
        std::vector<Candidate> found;
        if(vehicle&&(cabin||frost>.15f)&&valid(eye)){
            for(const auto& spec:mirrorProfiles()){
                if((cabin&&spec.cab!=int(vehicle->current_cabine_idx))||spec.points.size()<3||spec.points.size()>MaxVertices)continue;
                bool present=false;for(auto& node:vehicle->animated_nodes)if(node&&!node->children.empty()&&node->children[0].node&&suffix(pathKey(node->filename.string()),spec.model)){present=true;break;}if(!present)continue;
                std::vector<vsg::dvec3> world;for(auto p:spec.points)world.push_back(vehicle->transform->matrix*toVehicle(p));
                auto n=toVehicle(spec.normal);n=vehicle->right*n.x+vehicle->orth*n.y+vehicle->up*n.z;
                PlaneCamera c;if(!planeCamera(world,n,eye,q.farDistance,c,cabin?8.:45.))continue;
                double loX=1e9,hiX=-1e9,loY=1e9,hiY=-1e9;
                for(auto p:world){auto clip=mainVP*vsg::dvec4(p.x,p.y,p.z,1.);if(clip.w<=.02)continue;double x=clip.x/clip.w,y=clip.y/clip.w;loX=std::min(loX,x);hiX=std::max(hiX,x);loY=std::min(loY,y);hiY=std::max(hiY,y);}
                if(loX>1.||hiX< -1.||loY>1.||hiY< -1.)continue;
                double px=(std::min(hiX,1.)-std::max(loX,-1.))*width*.5,py=(std::min(hiY,1.)-std::max(loY,-1.))*height*.5;
                if(px<3.||py<3.)continue;
                // The user explicitly wants only the mirror being looked at to update.
                // The central ellipse is in normalized camera coordinates; use distance
                // to the visible polygon bounds, so larger mirrors are easy to focus.
                const double dx=std::max({loX,-hiX,0.}),dy=std::max({loY,-hiY,0.});
                const double gaze=std::hypot(dx/.48,dy/.52);
                bool blocked=false;
                if(cabin&&glassOpacity){
                    // Conservative: every sample across the real mirror must be behind solid snow.
                    blocked=glassOpacity(eye,c.center)>.94f;
                    for(auto p:world){if(!blocked)break;blocked=glassOpacity(eye,c.center+(p-c.center)*.87)>.94f;}
                }
                bool icy=!cabin||frost>=.82f;
                found.push_back({&spec,std::move(world),c,-px*py,px*py,gaze,blocked,icy});
            }
        }
        std::sort(found.begin(),found.end(),[](auto& a,auto& b){return a.priority<b.priority;});if(found.size()>size_t(q.count))found.resize(q.count);
        // Retain texture ownership when turning the camera; never display another mirror's cached image.
        std::array<int,2> assigned{-1,-1};std::array<bool,2> used{false,false};
        for(int i=0;i<q.count;i++)for(size_t j=0;j<found.size();j++)if(!used[j]&&mirrorSlots[i].last==found[j].spec&&mirrorSlots[i].vehicle==vehicle){assigned[i]=int(j);used[j]=true;break;}
        for(int i=0;i<q.count;i++)if(assigned[i]<0)for(size_t j=0;j<found.size();j++)if(!used[j]){assigned[i]=int(j);used[j]=true;break;}
        double pressure=std::clamp(frameMean*std::clamp(fpsTarget,20.,60.),1.,4.);
        double best=-1.;int selected=-1,active=0;
        for(int i=0;i<q.count;i++){
            auto& s=mirrorSlots[i];s.pass->setAllChildren(false);s.panel->setAllChildren(false);
            if(assigned[i]<0){s.focused=false;continue;}
            auto& c=found[assigned[i]];auto& m=c.cam;
            if(s.last!=c.spec||s.vehicle!=vehicle){s.initialized=false;s.last=c.spec;s.vehicle=vehicle;s.lastTime=-1e6;s.glassBlocked=false;s.focused=false;}
            if(c.blocked){++blockedFrames;s.glassBlocked=true;s.initialized=false;continue;}
            s.anchor->matrix=vsg::translate(m.center);
            // Do not upload unchanged vertex/UV or gradual ice/light uniforms every frame.
            bool posChanged=false,uvChanged=false;
            uint32_t count=uint32_t((c.vertices.size()-2)*3);bool shapeChanged=s.draw->indexCount!=count;
            for(size_t j=0;j<c.vertices.size();++j){auto p=c.vertices[j]-m.center;auto pos=vsg::vec3(p+m.normal*.004);
                auto uv=vsg::vec2(float((vsg::dot(p,m.right)-m.loX)/(m.hiX-m.loX)),float((m.hiY-vsg::dot(p,m.up))/(m.hiY-m.loY)));
                if(shapeChanged||vsg::length2(pos-s.positions->at(j))>1.e-10f){s.positions->at(j)=pos;posChanged=true;}
                if(shapeChanged||vsg::length2(uv-s.uv->at(j))>1.e-10f){s.uv->at(j)=uv;uvChanged=true;}
            }
            if(posChanged)s.positions->dirty();if(uvChanged)s.uv->dirty();s.draw->indexCount=count;
            auto value=vsg::vec4(std::round(frost*100.f)*.01f,std::round(light*100.f)*.01f,0.f,0.f);if(s.frost->value()!=value){s.frost->set(value);s.frost->dirty();}
            auto* style=dynamic_cast<vsg::Switch*>(s.anchor->children[0].get());
            if(c.icy){style->setAllChildren(false);style->children[1].mask=0x2;s.panel->children[0].mask=0x2;s.initialized=false;++iceFrames;continue;}
            style->setAllChildren(false);style->children[0].mask=0x2;
            if(s.initialized)s.panel->children[0].mask=0x2;
            if(s.glassBlocked){s.initialized=false;s.glassBlocked=false;}
            s.focused=c.gazeDistance<(s.focused?1.22:1.0);
            if(s.initialized&&!moving){++idleSkipped;continue;}
            if(s.initialized&&!s.focused){++gazeSkipped;continue;}
            ++active;
            // First visible frame always gets a texture, even outside the focus region.
            const double areaFactor=std::clamp(6000./std::max(1.,c.pixels),1.,2.8);
            double interval=q.seconds*pressure*pressure*areaFactor;

            interval=std::clamp(interval,q.seconds,1.0);
            s.reflection->LODScale=(level==1?4.5:level==2?3.:2.)*std::sqrt(pressure)*std::sqrt(areaFactor);
            const double urgency=s.initialized?(time-s.lastTime)/interval:1e6;
            if(urgency>=1.&&urgency>best){best=urgency;selected=i;}
        }
        // Never submit two full scene passes in a single frame, even when both mirrors come into view.
        if(selected>=0&&(time-lastPass>=std::max(.018,frameMean*.75)||!mirrorSlots[selected].initialized)){
            auto& s=mirrorSlots[selected];const auto& m=found[assigned[selected]].cam;
            s.look->eye=m.eye;s.look->center=m.eye+m.normal;s.look->up=m.up;s.proj->matrix=m.proj;s.lastTime=time;s.lastEye=m.eye;s.initialized=true;
            s.pass->setAllChildren(true);s.panel->children[0].mask=0x2;lastPass=time;++passesRendered;
        }
        return active;
    }
};
} // namespace ngmirror