#pragma once
#include <vsg/all.h>
#include <string>
namespace ngsignal {
inline constexpr const char* atmosphereKey="RRSNG.SignalAtmosphereOptions";
// Shared shader variants, using existing weather uniform and eye-space distance.
// Do not modify lens state, shape, colour, base textures or cabin instruments.
inline vsg::ref_ptr<vsg::ShaderSet> signalShader(const vsg::ShaderSet& src,bool pbr){
    auto stages=src.stages;bool patched=false;
    for(auto& stage:stages){
        if(!stage||!stage->module||stage->stage!=VK_SHADER_STAGE_FRAGMENT_BIT)continue;
        auto code=stage->module->source;
        const std::string marker=pbr?"    color += emissive;":"    outColor.rgb = (color * ambientOcclusion) + emissiveColor.rgb;";
        const auto pos=code.find(marker);
        const auto weatherStart=code.find("// Work on reflected light only: emissive signals/instruments keep their original colour.");
        if(pos==std::string::npos||weatherStart==std::string::npos||weatherStart>=pos||code.find("float ngDistance=length(eyePos);")==std::string::npos)return {};
        const std::string effect=R"glsl(
    float ngDistance=length(eyePos);
    // Only the authored signal model: direct light is attenuated by the same
    // atmospheric factors as environment scattering, independent of quality.
    float ngSignalDensity=int(floor(ngEnvironment.value.y+.001))==13?.020:0.;
    float ngSignalAmount=clamp(abs(ngEnvironment.value.z),0.,1.);
    if(ngEnvironment.value.z<-.001){
        float ngSignalPreset=floor(ngEnvironment.value.y+.001);
        float ngSignalWindy=max(1.-step(.1,abs(ngSignalPreset-4.)),step(9.5,ngSignalPreset));
        float ngSignalBlizzard=ngSignalWindy*smoothstep(.35,.95,ngSignalAmount);
        ngSignalDensity+=.00025+.00335*ngSignalAmount*ngSignalAmount+.0235*ngSignalBlizzard;
    }else if(ngEnvironment.value.z>.001){
        ngSignalDensity+=.0018*ngSignalAmount*ngSignalAmount;
    }
    // Keep near lenses readable, even in a blizzard; no change in dry clear air.
    float ngSignalTransmission=max(.015,exp(-max(0.,ngDistance-3.)*ngSignalDensity));
    float ngSignalDay=0.;if(numAmbientLights>0)ngSignalDay=clamp(lightData.values[1].a*2.8,0.,1.);
    float ngSignalHaze=mod(floor(ngEnvironment.value.x),2.);
    float ngBodyTransmission=ngSignalTransmission*(1.-.24*ngSignalHaze*smoothstep(95.,1700.,ngDistance));
    vec3 ngSignalFog=mix(vec3(.006,.009,.014),vec3(.55,.60,.64),smoothstep(.0,.85,ngSignalDay));
    color=mix(ngSignalFog,max(color,vec3(0)),ngBodyTransmission);
)glsl";
        // Signal metal, housing and lenses need distance attenuation, not the full
        // generic road/weather material rain noise, glints and colour correction.
        code.replace(weatherStart,pos+marker.size()-weatherStart,effect+(pbr?"    color += emissive * ngSignalTransmission;":"    outColor.rgb = (color * ambientOcclusion) + emissiveColor.rgb * ngSignalTransmission;"));
        auto copy=vsg::ShaderStage::create(stage->stage,stage->entryPointName,code,stage->module->hints);
        copy->specializationConstants=stage->specializationConstants;stage=copy;patched=true;
    }
    if(!patched)return {};
    auto sh=vsg::ShaderSet::create(stages,src.defaultShaderHints);
    sh->attributeBindings=src.attributeBindings;sh->descriptorBindings=src.descriptorBindings;
    sh->pushConstantRanges=src.pushConstantRanges;sh->definesArrayStates=src.definesArrayStates;
    sh->optionalDefines=src.optionalDefines;sh->defaultGraphicsPipelineStates=src.defaultGraphicsPipelineStates;
    sh->customDescriptorSetBindings=src.customDescriptorSetBindings;sh->geometryHints=src.geometryHints;return sh;
}
inline bool installAtmosphere(vsg::Options& base){
    if(base.getObject<vsg::Options>(atmosphereKey))return true;
    auto scoped=vsg::Options::create(base);bool changed=false;
    for(const std::string key:{"pbr","phong"}){
        auto it=base.shaderSets.find(key);if(it==base.shaderSets.end()||!it->second)continue;
        auto shader=signalShader(*it->second,key=="pbr");if(!shader)continue;
        scoped->shaderSets[key]=shader;changed=true;
    }
    if(!changed)return false;base.setObject(atmosphereKey,scoped);return true;
}
inline vsg::ref_ptr<vsg::Options> atmosphereOptions(vsg::ref_ptr<vsg::Options> base){
    if(base)if(auto* scoped=base->getObject<vsg::Options>(atmosphereKey))return vsg::ref_ptr<vsg::Options>(scoped);
    return base;
}
}
