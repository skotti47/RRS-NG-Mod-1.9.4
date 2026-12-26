#pragma once
#include "NgSeasons.h"
#include "NgWeatherVisibility.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <string>
namespace ngpuddle {
// Visual, local accumulation over time. Not a hydrology simulation; no terrain
// edits, water mesh, physics, or additional render pass.
inline float advance(float old,float rain,float dt,bool winter){
    if(winter)return 0.f;
    if(!ngvisibility::finite(old))old=0.f;
    if(!ngvisibility::finite(rain)||!ngvisibility::finite(dt)||dt<=0.f)return std::clamp(old,0.f,1.f);
    rain=std::clamp(rain,0.f,1.f);old=std::clamp(old,0.f,1.f);dt=std::min(dt,.25f);
    const float fill=.073f*rain*rain,drain=.0022f*(1.f-.8f*rain);
    return std::clamp(old+(fill*(1.f-old)-drain*old)*dt,0.f,1.f);
}
inline std::string basename(std::string path){path=ngseason::lower(std::move(path));const auto slash=path.find_last_of('/');return path.substr(slash==std::string::npos?0:slash+1);}
inline bool isSurfaceName(const std::string& path){
    const auto full=ngseason::lower(path),n=basename(full);
    if(n.size()<5||n.compare(n.size()-5,5,".gltf")!=0)return false;
    constexpr const char* forbidden[]={"track","rail","tbb","ballast","nasip","trava","grass","roof","naves","canopy","bridge","signal","svetofor","zab","fence","stair","stairs","depo","vokzal"};
    for(auto q:forbidden)if(n.find(q)!=std::string::npos||full.find(std::string("/")+q+"/")!=std::string::npos)return false;
    const auto starts=[&](const char* q){return n.rfind(q,0)==0;};
    return starts("asfalt")||starts("road_")||starts("road.")||starts("zemlya")||starts("ground")||starts("terrain")||starts("rrs_landscape")||starts("rrs_dem")||starts("platform")||starts("hplatform")||n.find("_platform")!=std::string::npos;
}
inline bool isSurfaceTexture(std::string path){
    auto n=basename(std::move(path));
    const auto starts=[&](const char* q){return n.rfind(q,0)==0;};
    constexpr const char* deny[]={"zab","fence","roof","naves","grass","trava","ballast","rails","tbb","rust","rzaviy","track"};
    for(auto q:deny)if(n.find(q)!=std::string::npos)return false;
    return n=="asfalt.ktx2"||n=="road.ktx2"||n=="zemlya.ktx2"||starts("platform")||starts("ground_")||starts("dirt_")||starts("asphalt_");
}
inline bool eligible(const std::string& model){
    if(!isSurfaceName(model))return false;
    QFile f(QString::fromUtf8(model.c_str()));if(!f.open(QIODevice::ReadOnly)||f.size()>4000000)return false;
    QJsonParseError err;auto doc=QJsonDocument::fromJson(f.readAll(),&err);if(err.error!=QJsonParseError::NoError||!doc.isObject())return false;
    const auto root=doc.object();
    if(!root.value("animations").toArray().empty()||!root.value("skins").toArray().empty())return false;
    for(const auto e:root.value("extensionsUsed").toArray())if(e.toString().contains("instanc",Qt::CaseInsensitive))return false;
    const auto meshes=root.value("meshes").toArray(),materials=root.value("materials").toArray(),textures=root.value("textures").toArray(),images=root.value("images").toArray();
    bool used=false;
    for(const auto mesh:meshes)for(const auto primitive:mesh.toObject().value("primitives").toArray()){
        const auto p=primitive.toObject();if(!p.value("targets").toArray().empty()||p.value("mode").toInt(4)!=4)return false;
        int mi=p.value("material").toInt(-1);if(mi<0||mi>=materials.size())return false;
        auto m=materials[mi].toObject();if(m.contains("emissiveTexture")||m.value("extensions").toObject().contains("KHR_materials_unlit"))return false;
        for(const auto e:m.value("emissiveFactor").toArray())if(e.toDouble()>0.)return false;
        const auto pbr=m.value("pbrMetallicRoughness").toObject(),tex=pbr.value("baseColorTexture").toObject();
        const auto factor=pbr.value("baseColorFactor").toArray();if(factor.size()==4&&factor[3].toDouble()<.99)return false;
        int ti=tex.value("index").toInt(-1);if(ti<0||ti>=textures.size())return false;
        const auto t=textures[ti].toObject();const auto basis=t.value("extensions").toObject().value("KHR_texture_basisu").toObject();
        int ii=basis.value("source").toInt(t.value("source").toInt(-1));if(ii<0||ii>=images.size())return false;
        if(!isSurfaceTexture(images[ii].toObject().value("uri").toString().toStdString()))return false;
        used=true;
    }
    return used;
}
inline const std::string& materialCode(){static const std::string code=R"glsl(
layout(location=10) in vec3 ngPuddleLocal;
float ngPuddleHash(vec2 p){vec3 q=fract(vec3(p.xyx)*.1031);q+=dot(q,q.yzx+33.33);return fract((q.x+q.y)*q.z);}
float ngPuddleNoise(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(ngPuddleHash(i),ngPuddleHash(i+vec2(1,0)),f.x),mix(ngPuddleHash(i+vec2(0,1)),ngPuddleHash(i+vec2(1,1)),f.x),f.y);}
float ngAccumulatedPuddle(float alpha){
    float wet=clamp(ngSeason.up.w,0.,1.);
    if(int(ngSeason.state.x+.5)==4||wet<.10||alpha<.965)return 0.;
    float flatness=smoothstep(.91,.995,max(0.,dot(normalize(normalDir),ngSeason.up.xyz)));
    float range=1.-smoothstep(70.,170.,length(eyePos));
    if(flatness*range<.002)return 0.;
    // Stable model-local metric coordinates, not screen pixels or atlas UV.
    // Projection supports both exported XY- and XZ-ground conventions.
    vec2 p=vec2(ngPuddleLocal.x+.618*ngPuddleLocal.z,ngPuddleLocal.y+.382*ngPuddleLocal.z)*.62;
    float n=ngPuddleNoise(p);
    if(ngSeason.state.w>=2.)n=.76*n+.24*ngPuddleNoise(p*2.7+vec2(7.1,13.2));
    float edge=smoothstep(.74-wet*.23,.87-wet*.17,n);
    return edge*flatness*range*smoothstep(.10,.82,wet)*smoothstep(.965,.999,alpha);
}
)glsl";return code;}
inline bool patchVertex(std::string& code){
    const auto main=code.find("void main()");const auto point=code.find("eyePos = (mv * vertex).xyz;",main);
    if(main==std::string::npos||point==std::string::npos||code.find("layout(location = 10) out")!=std::string::npos||code.find("ngPuddleLocal")!=std::string::npos)return false;
    code.insert(point,"ngPuddleLocal = vsg_Vertex;\n    ");code.insert(main,"layout(location=10) out vec3 ngPuddleLocal;\n");return true;
}
inline bool patchFragment(std::string& code,bool pbr,bool alreadySeasonal){
    const auto main=code.find("void main()");if(main==std::string::npos||code.find("ngAccumulatedPuddle")!=std::string::npos)return false;
    const bool uniformPresent=code.find("uniform NgSeason")!=std::string::npos;
    if(uniformPresent!=alreadySeasonal)return false;
    const auto point=code.find(pbr?"diffuseColor = baseColor.rgb *":"vec3 nd = getNormal();",main);
    if(point==std::string::npos)return false;
    const char* patch=pbr?
        "float ngWater=ngAccumulatedPuddle(baseColor.a);\n    baseColor.rgb*=mix(1.,.58,ngWater);\n    perceptualRoughness=mix(perceptualRoughness,.16,ngWater);\n    metallic=mix(metallic,0.,ngWater);\n    ":
        "float ngWater=ngAccumulatedPuddle(diffuseColor.a);\n    float ngWetShade=mix(1.,.58,ngWater);\n    diffuseColor.rgb*=ngWetShade; ambientColor.rgb*=ngWetShade;\n    specularColor.rgb=mix(specularColor.rgb,vec3(.055),ngWater); shininess=mix(shininess,42.,ngWater);\n    ";
    code.insert(point,patch);
    std::string defs;if(!uniformPresent)defs="layout(set=MATERIAL_DESCRIPTOR_SET,binding=16) uniform NgSeason {vec4 state;vec4 up;} ngSeason;\n";
    defs+=materialCode();code.insert(main,defs);return true;
}
inline vsg::ref_ptr<vsg::Options> puddleOptions(vsg::ref_ptr<vsg::Options> base,bool alreadySeasonal,vsg::ref_ptr<vsg::vec4Array> state){
    if(!base||!state)return {};
    auto o=vsg::Options::create(*base);
    for(const auto& key:{std::string("pbr"),std::string("phong")}){
        auto it=base->shaderSets.find(key);if(it==base->shaderSets.end()||!it->second)return {};
        auto src=it->second;auto sh=vsg::ShaderSet::create(src->stages,src->defaultShaderHints);
        sh->attributeBindings=src->attributeBindings;sh->descriptorBindings=src->descriptorBindings;
        sh->pushConstantRanges=src->pushConstantRanges;sh->definesArrayStates=src->definesArrayStates;
        sh->optionalDefines=src->optionalDefines;sh->defaultGraphicsPipelineStates=src->defaultGraphicsPipelineStates;
        sh->customDescriptorSetBindings=src->customDescriptorSetBindings;sh->geometryHints=src->geometryHints;
        bool v=false,f=false;
        for(auto& stage:sh->stages){if(!stage||!stage->module)continue;auto code=stage->module->source;
            if(stage->stage==VK_SHADER_STAGE_VERTEX_BIT)v=patchVertex(code);
            else if(stage->stage==VK_SHADER_STAGE_FRAGMENT_BIT)f=patchFragment(code,key=="pbr",alreadySeasonal);
            else continue;
            if((stage->stage==VK_SHADER_STAGE_VERTEX_BIT&&!v)||(stage->stage==VK_SHADER_STAGE_FRAGMENT_BIT&&!f))return {};
            auto copy=vsg::ShaderStage::create(stage->stage,stage->entryPointName,code,stage->module->hints);copy->specializationConstants=stage->specializationConstants;stage=copy;
        }
        if(!v||!f)return {};
        if(!alreadySeasonal)sh->addDescriptorBinding("ngSeason","",1,16,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,state);
        o->shaderSets[key]=sh;
    }
    return o;
}
}