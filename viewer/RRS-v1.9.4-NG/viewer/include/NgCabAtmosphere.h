#pragma once
#include "NgCabVisibility.h"
#include <algorithm>
#include <string>
#include <vsg/all.h>

namespace ngcabatm {
inline constexpr const char* optionKey="RRSNG.NearCabAtmosphereOptions";
// The verified separate cab interior files receive a dedicated shader option.
// Restore only reflected lighting from BEFORE the synthetic NG weather effects;
// real Sun/ambient/local point/spot lights, shadows, AO, emissive and alpha are
// computed by the original RRS shader unchanged. At distant exterior viewpoints
// the full exterior atmosphere is still visible over these interior models.
inline bool patchFragment(std::string& code,bool pbr){
    const std::string start="// Work on reflected light only: emissive signals/instruments keep their original colour.";
    const std::string end=pbr?"    color += emissive;":"    outColor.rgb = (color * ambientOcclusion) + emissiveColor.rgb;";
    const auto begin=code.find(start), finish=code.find(end);
    if(begin==std::string::npos||finish==std::string::npos||begin>=finish||
       code.find("float ngDistance=length(eyePos);",begin)==std::string::npos||
       code.find("ngCabOriginalReflected")!=std::string::npos)return false;
    code.insert(finish,
        "    // Verified cab-interior material, not the route or exposed locomotive body.\n"
        "    float ngCabNear=1.0-smoothstep(8.0,16.0,ngDistance);\n"
        "    color=mix(color,ngCabOriginalReflected,ngCabNear);\n");
    code.insert(begin,"vec3 ngCabOriginalReflected=color;\n    ");
    return true;
}
inline vsg::ref_ptr<vsg::ShaderSet> cabinShader(const vsg::ShaderSet& src,bool pbr){
    auto stages=src.stages;
    bool patched=false;
    for(auto& stage:stages){
        if(!stage||!stage->module||stage->stage!=VK_SHADER_STAGE_FRAGMENT_BIT)continue;
        auto code=stage->module->source;
        if(!patchFragment(code,pbr))return {};
        auto copy=vsg::ShaderStage::create(stage->stage,stage->entryPointName,code,stage->module->hints);
        copy->specializationConstants=stage->specializationConstants;
        stage=copy;patched=true;
    }
    if(!patched)return {};
    auto sh=vsg::ShaderSet::create(stages,src.defaultShaderHints);
    sh->attributeBindings=src.attributeBindings;
    sh->descriptorBindings=src.descriptorBindings;
    sh->pushConstantRanges=src.pushConstantRanges;
    sh->definesArrayStates=src.definesArrayStates;
    sh->optionalDefines=src.optionalDefines;
    sh->defaultGraphicsPipelineStates=src.defaultGraphicsPipelineStates;
    sh->customDescriptorSetBindings=src.customDescriptorSetBindings;
    sh->geometryHints=src.geometryHints;
    return sh;
}
inline bool install(vsg::Options& base){
    if(base.getObject<vsg::Options>(optionKey))return true;
    auto scoped=vsg::Options::create(base);
    bool changed=false;
    for(const std::string key:{"pbr","phong"}){
        auto it=base.shaderSets.find(key);
        if(it==base.shaderSets.end()||!it->second)continue;
        auto modified=cabinShader(*it->second,key=="pbr");
        if(!modified)continue;
        scoped->shaderSets[key]=modified;changed=true;
    }
    if(!changed)return false;
    // The base Options dynamic weather-state clone protection is inherited.
    // Creating scoped before caching it avoids a self-reference.
    base.setObject(optionKey,scoped);
    return true;
}
inline vsg::ref_ptr<vsg::Options> optionsFor(vsg::ref_ptr<vsg::Options> base,const std::string& path){
    if(!base||!ngcab::knownSeparateInterior(path))return base;
    if(auto* scoped=base->getObject<vsg::Options>(optionKey))return vsg::ref_ptr<vsg::Options>(scoped);
    return base;
}
}