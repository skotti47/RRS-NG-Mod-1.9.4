#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string_view>
#include <string>
#include <vector>
#include <vsg/all.h>
#include <vsg/utils/FindDynamicObjects.h>

namespace ngvsnow {
inline constexpr const char* stateKey="RRSNG.VehicleSnowState";
inline constexpr const char* optionKey="RRSNG.VehicleSnowPresets";
inline constexpr float winterEntryCoverage=0.28f;
// Visual weather accumulation, not vehicle-temperature or traction data.
// Remains after the snow stops, resets when the season leaves winter.
inline float advanceCoverage(float current,float snowfall,float elapsedSeconds){
    if(!std::isfinite(current))current=winterEntryCoverage;
    if(!std::isfinite(snowfall)||!std::isfinite(elapsedSeconds))return std::clamp(current,0.f,1.f);
    current=std::clamp(current,0.f,1.f);
    const auto dose=0.012f*std::clamp(snowfall,0.f,1.f)*std::clamp(elapsedSeconds,0.f,0.25f);
    return 1.f-(1.f-current)*std::exp(-dose);
}
inline vsg::ref_ptr<vsg::vec4Value> makeState(){
    auto s=vsg::vec4Value::create(vsg::vec4(0,0,1,0));
    s->properties.dataVariance=vsg::DYNAMIC_DATA;
    return s;
}
// XYZ = world up transformed to view space. W = signed coverage (negative Low,
// positive High); add a magnitude offset of 2 in cab view. The TEM15
// may show its measured exterior deck from cab view, all other profiles stay
// off in that mode. Outside winter it is off; no material scan.
inline void update(vsg::vec4Value& state,bool cabin,bool winter,float coverage,bool high,const vsg::dmat4& view){
    const auto up=view*vsg::dvec4(0,0,1,0);
    const auto amount=winter?std::clamp(coverage,0.0f,1.0f):0.0f;
    const auto encoded=amount+(cabin?2.f:0.f);
    const auto value=amount>0.001f?vsg::vec4(float(up.x),float(up.y),float(up.z),high?encoded:-encoded):vsg::vec4(0,0,1,0);
    if(state.value()!=value){state.set(value);state.dirty();}
}
inline std::string geometryProfile(std::string path){
    std::replace(path.begin(),path.end(),'\\','/');
    std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});
    auto slash=path.find_last_of('/');
    auto file=path.substr(slash==std::string::npos?0:slash+1);
    auto starts=[&](const char* q){return file.rfind(q,0)==0;};
    if(file=="vl60k-1737.gltf")return "z|4.12|4.25";
    if(file=="vl60pk-1543.gltf")return "y|3.83|4.05";
    if(file=="tem15-010.gltf"||file=="tem15-011.gltf")return "y|3.85|4.05";
    if(file=="tep70.gltf")return "y|4.10|4.32";
    if(file=="chs2t.gltf")return "y|4.0|4.30";
    if(starts("pass_")||starts("61-4492_"))return "y|3.95|4.15";
    if(starts("cistern_")||starts("fr_hopper-"))return "y|3.10|3.45";
    if(starts("gondola_"))return "y|2.70|3.05";
    return {};
}
inline bool noseFrost(const std::string& p){return p=="z|4.12|4.25"||p=="y|3.83|4.05"||p=="y|3.85|4.05";}
inline bool patchVertex(std::string& code,const std::string& profile){
    auto main=code.find("void main()");
    auto point=code.find("eyePos = (mv * vertex).xyz;",main);
    if(profile.empty()||main==std::string::npos||point==std::string::npos||code.find("layout(location = 8) out")!=std::string::npos)return false;
    std::string geometry="ngVehicleLocal = vsg_Vertex;\n    ";
    std::string varyings="layout(location = 8) out vec3 ngVehicleLocal;\n";
    if(noseFrost(profile)){
        if(code.find("layout(location = 9) out")!=std::string::npos)return false;
        varyings+="layout(location = 9) out float ngVehicleEndNormal;\n";
        geometry+=profile=="z|4.12|4.25"?"ngVehicleEndNormal=vsg_Normal.y;\n    ":"ngVehicleEndNormal=vsg_Normal.z;\n    ";
    }
    code.insert(point,geometry);
    code.insert(main,varyings);
    return true;
}
inline bool debugEnabled(){const auto* raw=std::getenv("RRS_NG_SNOW_DEBUG");return raw&&std::string_view(raw)=="1";}
inline bool patchFragment(std::string& code,const std::string& profile,bool pbr){
    auto main=code.find("void main()");
    if(main==std::string::npos||code.find("layout(location = 8) in")!=std::string::npos)return false;
    // Reuse and preserve the original emission calculation: a shared emissive
    // atlas can be black on the whole roof, yet lit on number plates and lamps.
    const bool tem15=profile=="y|3.85|4.05";
    if(tem15){
        // TEM15 roof/deck/nose materials have no emissive texture. Keep the
        // original GLSL emission blocks in place and opt out their mapped
        // variants entirely, including the actual buffer lights.
        auto point=code.find(pbr?"diffuseColor = baseColor.rgb *":"vec4 ambientColor = diffuseColor *",main);
        if(point==std::string::npos)return false;
        code.insert(point,pbr?
            "#ifndef VSG_EMISSIVE_MAP\n    float ngSnowCoverage;\n    baseColor = ngVehicleSurface(baseColor,vec3(0.),ngSnowCoverage);\n    metallic=mix(metallic,0.,ngSnowCoverage);\n    perceptualRoughness=mix(perceptualRoughness,.88,ngSnowCoverage);\n    ambientOcclusion=mix(ambientOcclusion,1.,ngSnowCoverage*.85);\n#endif\n    ":
            "#ifndef VSG_EMISSIVE_MAP\n    float ngSnowCoverage;\n    diffuseColor = ngVehicleSurface(diffuseColor,vec3(0.),ngSnowCoverage);\n#endif\n    ");
        if(pbr){
            // Subdue the metal tread normal-map relief only where accumulated
            // snow fills it; dry metal and the emissive materials stay intact.
            const std::string getNormal="vec3 n = getNormal();";
            const auto normal=code.find(getNormal,main);
            if(normal==std::string::npos)return false;
            code.insert(normal+getNormal.size(),"\n#ifndef VSG_EMISSIVE_MAP\n    if(ngSnowCoverage>0.001) n=normalize(mix(n,normalize(normalDir),ngSnowCoverage*.80));\n#endif\n    ");
        }
    }else if(pbr){
        auto point=code.find("diffuseColor = baseColor.rgb *",main);
        auto declaration=code.find("vec3 emissive = texture(emissiveMap",main);
        if(point==std::string::npos||declaration==std::string::npos||declaration<=point)return false;
        auto from=code.rfind("#ifdef VSG_EMISSIVE_MAP",declaration);
        auto to=code.find("#endif",declaration);
        if(from==std::string::npos||from<=point||to==std::string::npos)return false;
        to+=6;
        auto existing=code.substr(from,to-from);
        code.erase(from,to-from);
        std::string apply="\n    float ngSnowCoverage;\n    baseColor = ngVehicleSurface(baseColor,emissive,ngSnowCoverage);\n    ";
        if(profile=="z|4.12|4.25"||profile=="y|3.85|4.05"||profile=="y|4.10|4.32"||profile=="y|3.83|4.05")apply+="metallic = mix(metallic,0.0,ngSnowCoverage);\n    perceptualRoughness = mix(perceptualRoughness,0.88,ngSnowCoverage);\n    ";
        code.insert(point,existing+apply);
    }else{
        const std::string ambient="vec4 ambientColor = diffuseColor * material.ambientColor * material.ambientColor.a;";
        auto from=code.find(ambient,main);
        auto sampled=code.find("emissiveColor *= texture(emissiveMap",main);
        if(from==std::string::npos||sampled==std::string::npos||sampled<=from)return false;
        auto to=code.find("#endif",sampled);
        if(to==std::string::npos)return false;
        code.insert(to+6,"\n    float ngSnowCoverage;\n    diffuseColor = ngVehicleSurface(diffuseColor,emissiveColor.rgb,ngSnowCoverage);\n    "+ambient);
        code.erase(from,ambient.size());
    }
    auto divider=profile.find('|',2);
    if(divider==std::string::npos)return false;
    std::string s="layout(location = 8) in vec3 ngVehicleLocal;\n";
    if(noseFrost(profile)){
        if(code.find("layout(location = 9) in")!=std::string::npos)return false;
        s+="layout(location = 9) in float ngVehicleEndNormal;\n";
    }
    s+=
                  "layout(set=MATERIAL_DESCRIPTOR_SET,binding=18) uniform NgVehicleSnow {vec4 state;} ngVehicle;\n"
                  "float ngSnowHash2(vec2 cell){vec3 p=fract(vec3(cell.xyx)*.1031);p+=dot(p,p.yzx+33.33);return fract((p.x+p.y)*p.z);}\n"
                  "float ngSnowSoftNoise(vec2 p){vec2 c=floor(p),f=fract(p);f=f*f*(3.-2.*f);"
                  "return mix(mix(ngSnowHash2(c),ngSnowHash2(c+vec2(1.,0.)),f.x),"
                  "mix(ngSnowHash2(c+vec2(0.,1.)),ngSnowHash2(c+vec2(1.,1.)),f.x),f.y);}\n"
                  "vec4 ngVehicleSurface(vec4 b,vec3 emissive,out float appliedCoverage){\n"
                  "    appliedCoverage=0.0;\n"
                  "    float encodedAmount=abs(ngVehicle.state.w);\n"
                  "    bool deckOnly=encodedAmount>1.5;\n"
                  "    float amount=deckOnly?encodedAmount-2.:encodedAmount;\n"
                  "    if(amount<0.001 || !gl_FrontFacing || b.a<0.995) return b;\n"
                  ;
    if(!tem15)s+="    if(deckOnly) return b;\n";
    // VL60k's verified Roof mesh spans local Z 4.14..4.60, its emissive
    // atlas duplicates albedo even on the roof. Do not treat that atlas as
    // a lamp mask on this one profile. Height, surface normal, opaque alpha
    // still exclude cab windows, lamps and vertical body; emission itself is unchanged.
    if(profile!="z|4.12|4.25")s+="    if(max(max(emissive.r,emissive.g),emissive.b)>0.015) return b;\n";
    s+="    float upper=smoothstep("+profile.substr(2,divider-2)+","+profile.substr(divider+1)+",ngVehicleLocal."+profile.substr(0,1)+");\n";
    s+="    float upward=dot(normalize(normalDir),ngVehicle.state.xyz);\n"
       "    float cover=amount*upper*smoothstep(0.52,0.90,upward);\n";
    if(profile=="z|4.12|4.25"||profile=="y|3.83|4.05"){
        // Both models have actual rounded buffer-light housings. Their upward
        // shells sit behind the front lens plane; the lenses must stay unpainted.
        // Old VL60k has 90-degree node transforms (raw Y longitudinal, raw Z up
        // within these meshes), while VL60pk uses standard glTF axes.
        const bool flattened=profile=="y|3.83|4.05";
        s+=flattened?"    float noseEnd=abs(ngVehicleLocal.z), noseHeight=ngVehicleLocal.y;\n":
                     "    float noseEnd=abs(ngVehicleLocal.y), noseHeight=ngVehicleLocal.z;\n";
        // Center nose headlight is separated from the roof at |x| <= 0.25.
        s+="    cover*=1.-(1.-smoothstep(.23,.36,abs(ngVehicleLocal.x)))*smoothstep(8.53,8.70,noseEnd);\n";
        s+=flattened?"    float bufferTop=smoothstep(2.46,2.54,noseHeight)*(1.-smoothstep(2.61,2.66,noseHeight));\n":
                     "    float bufferTop=smoothstep(.05,.13,noseHeight)*(1.-smoothstep(.21,.27,noseHeight));\n";
        s+=R"glsl(
    float bufferDepth=smoothstep(9.73,9.79,noseEnd)*(1.-smoothstep(9.89,9.921,noseEnd));
    float shoulders=bufferTop*bufferDepth*smoothstep(.49,.85,upward);
    cover=max(cover,amount*.79*shoulders);
)glsl";
    }else if(profile=="y|3.85|4.05"){
        // TEM15-010/011: verified exterior vertex windows. Cab fittings share the
        // GLTF, so the end/side/height bounds are all required, not just normal.
        s+=R"glsl(
    vec3 loc=ngVehicleLocal;
    float x=abs(loc.x), z=abs(loc.z);
    float ends=smoothstep(6.70,7.14,z);
    float side=smoothstep(.95,1.08,x);
    // The full outside walkway is at Y=1.75, along the sides OR at either end.
    float mainDeck=smoothstep(1.714,1.738,loc.y)*(1.-smoothstep(1.762,1.796,loc.y))*max(side,ends);
    // Three narrow stair tread groups from the actual body_floor mesh:
    // Y=1.28 each end/outer corners, Y=1.35 central end, Y=1.26 access sides.
    float corner=smoothstep(.88,.96,x)*(1.-smoothstep(1.05,1.15,x))*smoothstep(7.43,7.57,z)*(1.-smoothstep(7.78,7.89,z));
    corner*=smoothstep(1.25,1.27,loc.y)*(1.-smoothstep(1.29,1.31,loc.y));
    float centre=(1.-smoothstep(.28,.43,x))*smoothstep(7.57,7.69,z)*(1.-smoothstep(7.85,7.98,z));
    centre*=smoothstep(1.31,1.34,loc.y)*(1.-smoothstep(1.365,1.393,loc.y));
    float access=smoothstep(.86,.95,x)*(1.-smoothstep(1.01,1.11,x))*smoothstep(2.48,2.63,z)*(1.-smoothstep(2.67,2.83,z));
    access*=smoothstep(1.235,1.253,loc.y)*(1.-smoothstep(1.270,1.293,loc.y));
    // The exposed end tread groups at Y=.45,.87,1.49 are distinct from
    // the underframe. The model's interior floor is Y=2.024 (excluded).
    float stairDepth=smoothstep(7.36,7.45,z)*(1.-smoothstep(7.94,8.02,z));
    float stairSide=smoothstep(.87,.94,x)*(1.-smoothstep(1.43,1.55,x));
    float lowStair=max(smoothstep(.42,.44,loc.y)*(1.-smoothstep(.46,.48,loc.y)),
        max(smoothstep(.84,.86,loc.y)*(1.-smoothstep(.89,.91,loc.y)),
            smoothstep(1.46,1.48,loc.y)*(1.-smoothstep(1.50,1.52,loc.y))));
    lowStair*=stairDepth*stairSide*.72;
    float deck=max(mainDeck,max(lowStair,max(corner,max(centre,access))))*smoothstep(.66,.88,upward);
    float nose=smoothstep(7.10,7.36,abs(loc.z))*smoothstep(.72,1.12,abs(loc.x))*
        smoothstep(2.40,2.60,loc.y)*(1.-smoothstep(3.66,3.85,loc.y))*smoothstep(.63,.91,upward);
    float deckCover=(1.-pow(max(0.,1.-amount),1.35))*.99*deck;
    cover=deckOnly?deckCover:max(max(cover,deckCover),amount*.88*nose);
    // Known hood/engine region retains less snow. This is a fixed optical
    // approximation, not a claim about whether this particular diesel is running.
    float hood=smoothstep(2.45,3.05,abs(loc.z))*(1.-smoothstep(6.25,6.85,abs(loc.z)))*
        (1.-smoothstep(.50,1.02,abs(loc.x)))*smoothstep(3.35,3.70,loc.y);
    cover*=1.-.39*hood;
)glsl";
    }else if(profile=="y|4.10|4.32"){
        s+=R"glsl(
    vec3 loc=ngVehicleLocal;
    float shoulder=smoothstep(8.60,9.20,abs(loc.z))*smoothstep(.68,1.03,abs(loc.x))*
        smoothstep(2.65,2.92,loc.y)*(1.-smoothstep(3.83,4.05,loc.y))*smoothstep(.65,.94,upward);
    cover=max(cover,amount*.79*shoulder);
    float engineRoof=(1.-smoothstep(3.5,5.9,abs(loc.z)))*(1.-smoothstep(.52,1.24,abs(loc.x)))*upper;
    cover*=1.-.25*engineRoof;
)glsl";
    }
    if(noseFrost(profile)){
        // Low-opacity patches only in measured opaque lower body bands. A
        // raw longitudinal normal rejects sides and a view-up band rejects
        // upward ledges (already covered separately) and bottom faces.
        s+="    float panel=0.;\n";
        if(profile=="z|4.12|4.25") s+=R"glsl(
    panel=smoothstep(.40,.58,abs(ngVehicleLocal.x))*smoothstep(9.40,9.58,noseEnd)*
          (1.-smoothstep(10.02,10.30,noseEnd))*smoothstep(.32,.54,noseHeight)*
          (1.-smoothstep(1.13,1.38,noseHeight));
)glsl";
        else if(profile=="y|3.83|4.05") s+=R"glsl(
    panel=smoothstep(.65,.80,abs(ngVehicleLocal.x))*smoothstep(9.55,9.68,noseEnd)*
          (1.-smoothstep(9.90,9.95,noseEnd))*smoothstep(2.61,2.69,noseHeight)*
          (1.-smoothstep(2.82,2.89,noseHeight));
)glsl";
        else s+=R"glsl(
    panel=smoothstep(.55,.75,abs(ngVehicleLocal.x))*smoothstep(7.0,7.19,abs(ngVehicleLocal.z))*
          (1.-smoothstep(7.77,7.96,abs(ngVehicleLocal.z)))*smoothstep(1.80,1.89,ngVehicleLocal.y)*
          (1.-smoothstep(2.10,2.22,ngVehicleLocal.y));
)glsl";
        s+=R"glsl(
    panel*=smoothstep(.60,.88,abs(ngVehicleEndNormal))*(1.-smoothstep(.18,.48,abs(upward)));
    if(!deckOnly&&panel>.001){
        // Fixed in local metres rather than moving with view. Sparse patches,
        // never a white plate across the whole painted nose.
        vec2 face=vec2(ngVehicleLocal.x,ngVehicleLocal.PANEL_HEIGHT);
        float broad=ngSnowSoftNoise(face*vec2(8.5,12.5));
        if(ngVehicle.state.w>0.0){
            float detail=ngSnowSoftNoise(face*vec2(21.3,28.7)+vec2(4.17,8.36));
            broad=mix(broad,detail,.20);
        }
        // Restore contrast in interpolated noise, without introducing seams.
        broad=clamp(.5+(broad-.5)*1.25,0.,1.);
        float packedSnow=smoothstep(.53,.86,amount);
        float flakes=smoothstep(mix(.62,.43,packedSnow),mix(.91,.79,packedSnow),broad);
        cover=max(cover,amount*panel*flakes*mix(.24,.91,packedSnow));
    }
)glsl";
    }
    s+=R"glsl(
    if(cover<0.001) return b;
    vec3 snow=mix(vec3(.81,.86,.91),vec3(.90,.93,.96),smoothstep(.48,.84,amount));
    if(ngVehicle.state.w>0.0){
        vec2 surface=vec2(ngVehicleLocal.x+ngVehicleLocal.ROOF_HEIGHT*.29,ngVehicleLocal.ROOF_LENGTH+ngVehicleLocal.ROOF_HEIGHT*.61);
        float grain=ngSnowSoftNoise(surface*23.4);
        cover*=mix(.90,1.0,smoothstep(.12,.85,grain));
        snow*=mix(.98,1.02,grain);
    }
    appliedCoverage=min(0.94,cover)*smoothstep(.995,.999,b.a);
    b.rgb=mix(b.rgb,snow,appliedCoverage);
    return b;
}
)glsl";
    // Old VL60k raw glTF axes are rotated relative to the other stock models.
    const bool olderAxes=profile=="z|4.12|4.25";
    auto axis=[&](const std::string& token,char component){
        size_t pos=0;while((pos=s.find(token,pos))!=std::string::npos){s.replace(pos,token.size(),1,component);++pos;}
    };
    axis("PANEL_HEIGHT",olderAxes?'z':'y');
    axis("ROOF_HEIGHT",olderAxes?'z':'y');
    axis("ROOF_LENGTH",olderAxes?'y':'z');
    // Diagnostic only, opt-in for one launch. Existing alpha discard executes
    // first; the original production shader is not edited when debug is off.
    if(debugEnabled()){
        const std::string depth="gl_FragDepth = gl_FragCoord.z;";
        auto spot=code.find(depth,main);
        if(spot!=std::string::npos){
            std::string overlay="\n    float ngDebugCover;\n    ngVehicleSurface(";
            overlay+=pbr?"baseColor":"diffuseColor";
            overlay+=R"glsl(,vec3(0.),ngDebugCover);
    float ngDebugUp=clamp(dot(normalize(normalDir),ngVehicle.state.xyz),0.,1.);
    outColor=vec4(clamp(mod(abs(ngVehicle.state.w),2.),0.,1.),ngDebugUp,ngDebugCover,1.);
    return;
)glsl";
            code.insert(spot+depth.size(),overlay);
        }
    }
    code.insert(main,s);
    return true;
}
inline vsg::ref_ptr<vsg::ShaderStage> patchedStage(const vsg::ShaderStage& source,const std::string& code){
    auto stage=vsg::ShaderStage::create(source.stage,source.entryPointName,code,source.module->hints);
    stage->specializationConstants=source.specializationConstants;
    return stage;
}
// VSG's cached GLTF reader clones dynamic objects per model so animation is
// independent. The weather uniform is intentionally shared by every exterior.
class FindVehicleDynamics : public vsg::Inherit<vsg::FindDynamicObjects,FindVehicleDynamics> {
public:
    using States=std::vector<vsg::ref_ptr<const vsg::Data>>;
    const States shared;
    explicit FindVehicleDynamics(States values):shared(std::move(values)){}
    using vsg::FindDynamicObjects::apply;
    void apply(const vsg::Data& d)override{
        const auto match=[&d](const auto& state){return state.get()==&d;};
        if(std::none_of(shared.begin(),shared.end(),match))vsg::FindDynamicObjects::apply(d);
    }
};
inline void protectUniforms(vsg::Options& options,FindVehicleDynamics::States extras){
    FindVehicleDynamics::States combined;
    if(auto* inherited=dynamic_cast<const FindVehicleDynamics*>(options.findDynamicObjects.get()))combined=inherited->shared;
    for(auto& d:extras)if(d&&std::find(combined.begin(),combined.end(),d)==combined.end())combined.push_back(d);
    if(!combined.empty())options.findDynamicObjects=FindVehicleDynamics::create(std::move(combined));
}
inline vsg::ref_ptr<vsg::Options> profileOptions(const vsg::Options& base,
    vsg::ref_ptr<vsg::vec4Value> state,const std::string& profile){
    auto o=vsg::Options::create(base);
    protectUniforms(*o,{state});
    bool changed=false;
    for(const std::string key:{"pbr","phong"}){
        auto it=base.shaderSets.find(key);
        if(it==base.shaderSets.end()||!it->second)continue;
        auto src=it->second;
        auto stages=src->stages;
        int vertex=-1,fragment=-1;
        for(size_t i=0;i<stages.size();++i){
            if(stages[i]->stage==VK_SHADER_STAGE_VERTEX_BIT)vertex=int(i);
            if(stages[i]->stage==VK_SHADER_STAGE_FRAGMENT_BIT)fragment=int(i);
        }
        if(vertex<0||fragment<0)continue;
        auto v=stages[vertex]->module->source, f=stages[fragment]->module->source;
        if(!patchVertex(v,profile)||!patchFragment(f,profile,key=="pbr"))continue;
        stages[vertex]=patchedStage(*stages[vertex],v);
        stages[fragment]=patchedStage(*stages[fragment],f);
        auto sh=vsg::ShaderSet::create(stages,src->defaultShaderHints);
        sh->attributeBindings=src->attributeBindings;
        sh->descriptorBindings=src->descriptorBindings;
        sh->pushConstantRanges=src->pushConstantRanges;
        sh->definesArrayStates=src->definesArrayStates;
        sh->optionalDefines=src->optionalDefines;
        sh->defaultGraphicsPipelineStates=src->defaultGraphicsPipelineStates;
        sh->customDescriptorSetBindings=src->customDescriptorSetBindings;
        sh->geometryHints=src->geometryHints;
        sh->addDescriptorBinding("ngVehicleSnow","",1,18,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,state);
        o->shaderSets[key]=sh;
        changed=true;
    }
    return changed?o:vsg::ref_ptr<vsg::Options>();
}
inline void install(vsg::Options& base,vsg::ref_ptr<vsg::vec4Value> state){
    // Prepare each profile once, sharing the same small uniform across all stock.
    auto presets=vsg::Group::create();
    for(const std::string profile:{"z|4.12|4.25","y|3.83|4.05","y|3.85|4.05","y|4.10|4.32","y|4.0|4.30","y|3.95|4.15","y|3.10|3.45","y|2.70|3.05"}){
        // No cache metadata on 'base' yet, so copying options cannot create a reference cycle.
        if(auto preset=profileOptions(base,state,profile))presets->setObject(profile,preset);
    }
    base.setObject(stateKey,state);
    base.setObject(optionKey,presets);
}
inline vsg::ref_ptr<vsg::Options> optionsFor(vsg::ref_ptr<vsg::Options> base,const std::string& model){
    if(!base)return base;
    auto profile=geometryProfile(model);
    if(profile.empty())return base;
    auto* presets=base->getObject<vsg::Group>(optionKey);
    if(presets)if(auto* options=presets->getObject<vsg::Options>(profile))return vsg::ref_ptr<vsg::Options>(options);
    return base;
}
}

