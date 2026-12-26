#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <vsg/all.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "Logger.h"
#include "NgLeafSources.h"

namespace ngseason {
// 0 = automatic/stock protocol, 1..4 = spring, summer, fall, winter.
inline int fromMonth(int m){return (m>=3&&m<=5)?1:(m>=6&&m<=8)?2:(m>=9&&m<=11)?3:4;}
inline constexpr float initialStructureCoverage=0.64f;
// Winter starts with existing snow; subsequent precipitation adds to that layer.
inline float advanceStructureCoverage(float current,float snowfall,float elapsed){
    snowfall=std::clamp(snowfall,0.0f,1.0f); elapsed=std::clamp(elapsed,0.0f,0.25f);
    return std::clamp(current+(1.0f-current)*(1.0f-std::exp(-0.013f*snowfall*snowfall*elapsed)),0.0f,1.0f);
}
inline const char* name(int v){static const char* n[]={"auto","spring","summer","fall","winter"};return n[std::clamp(v,0,4)];}
inline float buildingNightWeight(double solarAltitudeDeg)
{
    if(!std::isfinite(solarAltitudeDeg))return 0.f;
    float t=static_cast<float>(std::clamp((-2.0-solarAltitudeDeg)/10.0,0.0,1.0));
    return t*t*(3.f-2.f*t);
}
inline float packedSeasonForMaterials(int season,double solarAltitudeDeg)
{
    // All material shaders round with int(x+.5). Keep .25 as the upper
    // bound so existing four seasons and the automatic fallback are exact.
    season=std::clamp(season,0,4);
    return float(season)+(season==4?.25f*buildingNightWeight(solarAltitudeDeg):0.f);
}
enum Kind {None=0,Ground=1,Grass=2,Trees=3,Building=4,Track=5,Conifer=6,Catenary=7,CatenaryWire=8,TrackTbb=9,TrackTbbCards=10,TrackBed=11};
inline std::string lower(std::string path){std::replace(path.begin(),path.end(),'\\','/');std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});return path;}
inline Kind classify(const std::string& path){
    auto s=lower(path);auto slash=s.find_last_of('/');auto n=s.substr(slash==std::string::npos?0:slash+1);
    auto starts=[&](const char* q){return n.rfind(q,0)==0;};
    if(s.find("/rm_signals/")!=std::string::npos||starts("signal")||starts("svetofor")||starts("rm_sig"))return None;
    const bool ks=s.find("/ks/")!=std::string::npos||s.rfind("ks/",0)==0;
    // Legacy polygon contact-wire models live directly under /models/, not /models/ks/.
    if(!ks&&(n=="wire.gltf"||n=="wire.glb"||starts("wire25")||starts("wire50")||starts("wire52")||starts("wire54")||starts("wire56")||starts("wire-500")))return CatenaryWire;
    if(ks){
        if(!(n.size()>=5&&n.compare(n.size()-5,5,".gltf")==0)&&!(n.size()>=4&&n.compare(n.size()-4,4,".glb")==0))return None;
        if(starts("wire")||starts("dprl")||starts("dprr")||starts("dprscb")||
           starts("1dpr")||starts("2dpr")||starts("perehodka"))return CatenaryWire;
        if(starts("op")||starts("1op")||starts("2op")||starts("kp")||starts("ks_tram")||starts("rigel"))return Catenary;
        return None;
    }
    if(starts("1track")||starts("2track")||starts("tsm_track")||starts("tbb_rails")||starts("track_"))return Track;
    if(starts("v_pine")||starts("pine")||starts("spruce")||starts("sosna")||starts("elka")||starts("fir_"))return Conifer;
    if(starts("v_tree")||starts("v_forest")||starts("tree")||starts("birch")||starts("forest")||starts("bereza")||starts("topol")||starts("derevo")||starts("oak")||starts("klen"))return Trees;
    if(starts("grass")||starts("v_grass")||starts("trava")||starts("bush")||starts("kust"))return Grass;
    if(starts("nasip")||starts("1nasip")||starts("2nasip")||starts("tsm_nasip")||(s.find("/tracks/")!=std::string::npos&&n.find("nasip")!=std::string::npos))return TrackBed;
    if(starts("floorl")||starts("floorr")||starts("tsm_nasip")||starts("polel")||starts("poler")||starts("field")||starts("zemlya")||starts("ground")||starts("terrain")||starts("rrs_landscape")||starts("rrs_dem")||starts("nasip")||starts("1nasip")||starts("2nasip")||starts("asfalt")||starts("road_")||s.find("/landscape_gen/")!=std::string::npos)return Ground;
    if(starts("dom_")||starts("rusderevnidachi")||starts("angar")||starts("roof")||starts("zdanie")||starts("building")||starts("platform")||starts("vokzal")||starts("depo"))return Building;
    return None;
}
// Only use atlas-specific masking when every used primitive resolves to the
// verified TBB diffuse atlas. Call once per distinct abs filename at route load.
// Unknown materials / binary GLB / malformed JSON use generic track snow.
inline Kind classifyTrackAtlas(const std::string& model){
    const auto path=QString::fromUtf8(model.c_str());
    if(!path.endsWith(".gltf",Qt::CaseInsensitive))return Track;
    QFile source(path);
    if(!source.open(QIODevice::ReadOnly)||source.size()>4000000)return Track;
    QJsonParseError err;
    auto doc=QJsonDocument::fromJson(source.readAll(),&err);
    if(err.error!=QJsonParseError::NoError||!doc.isObject())return Track;
    const auto root=doc.object();
    const auto meshes=root.value("meshes").toArray(), mats=root.value("materials").toArray(),
        textures=root.value("textures").toArray(), images=root.value("images").toArray();
    bool hasTrackMesh=false;
    for(const auto mesh:meshes)for(const auto primitive:mesh.toObject().value("primitives").toArray()){
        int mat=primitive.toObject().value("material").toInt(-1);
        if(mat<0||mat>=mats.size())return Track;
        auto material=mats[mat].toObject();
        auto tex=material.value("pbrMetallicRoughness").toObject().value("baseColorTexture").toObject();
        if(tex.value("texCoord").toInt(0)!=0||tex.value("extensions").toObject().contains("KHR_texture_transform"))return Track;
        int idx=tex.value("index").toInt(-1);
        if(idx<0||idx>=textures.size())return Track;
        const auto texture=textures[idx].toObject();
        const auto basis=texture.value("extensions").toObject().value("KHR_texture_basisu").toObject();
        int image=basis.value("source").toInt(texture.value("source").toInt(-1));
        if(image<0||image>=images.size())return Track;
        QString name=images[image].toObject().value("uri").toString();
        name.replace(QChar(92),'/'); name=name.section('/',-1).toLower();
        if(name!="tbb_rails.ktx2"&&name!="tbb_rails_1.ktx2")return Track;
        hasTrackMesh=true;
    }
    return hasTrackMesh?TrackTbb:Track;
}
// Some routes label conifer billboards generically as v_treeNN. Bound the
// metadata check and keep mixed/unknown atlases on the normal tree path.
inline Kind classifyTreeAtlas(const std::string& model){
    const auto path=QString::fromUtf8(model.c_str());
    if(!path.endsWith(".gltf",Qt::CaseInsensitive))return Trees;
    QFile source(path);
    if(!source.open(QIODevice::ReadOnly)||source.size()>4000000)return Trees;
    QJsonParseError err;
    auto doc=QJsonDocument::fromJson(source.readAll(),&err);
    if(err.error!=QJsonParseError::NoError||!doc.isObject())return Trees;
    const auto images=doc.object().value("images").toArray();
    if(images.isEmpty())return Trees;
    for(const auto image:images){
        QString name=image.toObject().value("uri").toString();
        name.replace(QChar(92),'/'); name=name.section('/',-1).toLower();
        if(!name.contains("hvoja")&&!name.contains("hvoya")&&!name.contains("conifer")&&
           !name.contains("pine")&&!name.contains("spruce"))return Trees;
    }
    return Conifer;
}
// Deciduous profiles are shared across repeated route placements. Forest strips
// use the measured local card positions instead of throwing away the whole strip.
inline ngleaf::Profiles leafProfiles(const std::string& path){return ngleaf::loadProfiles(path);}
class TreeIndex: public ngleaf::TreeIndex {};
// Route-only seasonal base material modifications; never applied to rolling stock, signals,
// or unknown assets. Snow is resolved before illumination, not emissive post-tint.
inline std::string materialCode(int kind){
    std::string s="#define NG_SEASON_KIND "+std::to_string(kind)+"\n";

    s+=R"glsl(
layout(set=MATERIAL_DESCRIPTOR_SET,binding=16) uniform NgSeason {vec4 state;vec4 up;} ngSeason;
#if NG_SEASON_KIND==4
vec3 ngBuildingAmbientScale(){
    if(int(ngSeason.state.x+.5)!=4)return vec3(1.);
    float night=clamp(fract(ngSeason.state.x)*4.,0.,1.);
    // Adjust sky fill only. Directional, point and spot contributions and
    // authored emissive windows/lamps never go through this multiplier.
    return mix(vec3(1.),vec3(.46,.51,.57),night);
}
#endif
float ngSeasonHash(vec2 p){vec3 q=fract(vec3(p.xyx)*.1031);q+=dot(q,q.yzx+33.33);return fract((q.x+q.y)*q.z);}
float ngSeasonNoise(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(ngSeasonHash(i),ngSeasonHash(i+vec2(1,0)),f.x),mix(ngSeasonHash(i+vec2(0,1)),ngSeasonHash(i+vec2(1,1)),f.x),f.y);}
float ngPuddleMask(){
#if NG_SEASON_KIND == 1
    int season=int(ngSeason.state.x+.5);
    float wet=ngSeason.state.z;
    if(season==1)wet=max(wet,.35);
    if(season==4||wet<.10||ngSeason.state.w<1.)return 0.;
    float flatness=smoothstep(.86,.99,max(0.,dot(normalize(normalDir),ngSeason.up.xyz)));
    if(flatness<.01)return 0.;
    vec2 uv=texCoord[0]*2.7;
    float n=ngSeasonNoise(uv)*.75+.25*ngSeasonNoise(uv*2.7+vec2(11.,9.));
    return smoothstep(.72-wet*.18,.82-wet*.16,n)*flatness*min(1.0,wet*1.35);
#else
    return 0.;
#endif
}
#if NG_SEASON_KIND == 7 || NG_SEASON_KIND == 8
// Wiring often uses alpha-blended ribbons and has no genuine up-facing texels.
// Keep the original alpha, including atlas cutouts, and a narrow side-light base
// only on known wire families. Posts and brackets use upward coverage alone.
vec4 ngCatenarySurface(vec4 b,out float coverage){
    coverage=0.;
    if(int(ngSeason.state.x+.5)!=4||ngSeason.state.y<.001||b.a<.02)return b;
    float upward=clamp(dot(normalize(normalDir),ngSeason.up.xyz),0.,1.);
#if NG_SEASON_KIND == 8
    coverage=ngSeason.up.w*mix(.56,.86,smoothstep(.22,.88,upward));
#else
    coverage=ngSeason.up.w*.82*smoothstep(.58,.90,upward);
#endif
    if(coverage<.001)return b;
    vec3 snowy=vec3(.63,.67,.72);
#if NG_SEASON_KIND == 8
    // Thin non-emissive glaze on the conductor. Directional lighting supplies
    // the sheen; preserve the original alpha silhouette and atlas gaps.
    snowy=mix(vec3(.48,.57,.65),vec3(.71,.77,.82),smoothstep(.15,.88,upward));
#endif
    if(ngSeason.state.w>=2.){
        float grain=ngSeasonNoise(texCoord[0]*61.0);
        snowy*=mix(.96,1.03,grain);
        coverage*=mix(.92,1.,grain);
    }
    b.rgb=mix(b.rgb,snowy,coverage);
    return b;
}
#endif
vec4 ngSeasonSurface(vec4 b){
    int season=int(ngSeason.state.x+0.5);
    if(season<=0)return b;
    float l=dot(b.rgb,vec3(.2126,.7152,.0722));
    float green=smoothstep(.006,.060,b.g-min(b.r,b.b))*smoothstep(.018,.075,b.g);
    float upward=max(0.0,dot(normalize(normalDir),ngSeason.up.xyz));
    // Share cumulative snow from the existing structure accumulator. No added state or IO.
    float trackAccum=clamp((ngSeason.up.w-.64)/.36,0.,1.);
    vec2 uv=texCoord[0];
#if NG_SEASON_KIND==3
    // Green must dominate red AND blue in the source texel; brown wood and
    // most neutral trunks won't be thinned. Existing transparent edges cannot
    // create new shapes because this only scales the original alpha down.
    float foliage=smoothstep(.002,.035,b.g-max(b.r,b.b))*smoothstep(.018,.075,b.g)*smoothstep(.10,.48,b.a);
    float leafMass=1.;
    if((season==1||season==3||season==4)&&foliage>.001){
        vec2 leafUv=vec2(uv.x*16.7+uv.y*8.3,uv.y*20.8-uv.x*5.7);
        leafMass=ngSeasonNoise(leafUv)*.72+.28*ngSeasonNoise(leafUv*2.15+vec2(8.7,3.8));
    }
#endif
    // operate on base albedo, not the shaded colours or emissive channels
#if NG_SEASON_KIND == 1 || NG_SEASON_KIND == 2 || NG_SEASON_KIND == 3 || NG_SEASON_KIND == 6 || NG_SEASON_KIND == 11
    if(season==1){
        // Muted thawed soil and restrained natural green patches, rather
        // than tinting every green source texel the same brown/grey.
        vec3 thaw=mix(vec3(l)*vec3(.92,.89,.82),vec3(l)*vec3(.84,1.00,.72),green*.62);
        b.rgb=mix(b.rgb,thaw,NG_SEASON_KIND==3?.66:NG_SEASON_KIND==6?.18:.62);
        if(NG_SEASON_KIND==2)b.a*=mix(.26,1.0,1.0-green);
#if NG_SEASON_KIND==3
        b.a*=1.-.73*foliage*(1.-smoothstep(.25,.48,leafMass));
#endif
    }else if(season==2){
        b.rgb=mix(b.rgb,mix(vec3(l),b.rgb,1.12),green*.5);
    }else if(season==3){
        vec3 amber=vec3(l)*vec3(1.48,1.04,.43);
        vec3 copper=vec3(l)*vec3(1.67,.70,.26);
        float variant=clamp(b.r/(b.g+.03),0.,1.);
        if(NG_SEASON_KIND!=6)b.rgb=mix(b.rgb,mix(amber,copper,variant*.65),green*.94);
        if(NG_SEASON_KIND==2)b.rgb=mix(b.rgb,vec3(l)*vec3(1.14,.91,.55),.32);
    }else if(season==4){
        b.rgb=mix(b.rgb,vec3(l)*vec3(.86,.91,.97),NG_SEASON_KIND==6?.32:.68);
        if(NG_SEASON_KIND==2)b.a*=.03;
#if NG_SEASON_KIND==3
        b.a*=1.-.91*foliage*(1.-smoothstep(.33,.56,leafMass));
#endif
    }
#endif
    // Wet surfaces darken without emulating costly planar reflections.
#if NG_SEASON_KIND == 1 || NG_SEASON_KIND == 4 || NG_SEASON_KIND == 5 || NG_SEASON_KIND == 9 || NG_SEASON_KIND == 11
    if(season!=4){
        b.rgb*=1.0-max(ngSeason.state.z,season==1?.25:0.)*.18*upward;
        // A cheap shallow-water appearance from stable UV patches and a cool sky tint,
        // not a second render pass or planar reflection.

        // Accumulated puddles are scoped to verified surface materials by NgPuddles.
    }
#endif
    if(season==4){
        float snow=ngSeason.state.y;
#if NG_SEASON_KIND==5 || NG_SEASON_KIND==9 || NG_SEASON_KIND==10
        snow*=smoothstep(.985,.999,b.a);
#if NG_SEASON_KIND==9 || NG_SEASON_KIND==10
        // Stock RRS TBB_Rails atlases share one BLEND material across rail,
        // sleeper, ballast and close-to-horizontal fastening cards. Some RGB
        // texels on those cards are fully opaque; alpha alone is not a mask.
        // Cut the winter tint (never the stock alpha) on the fastening islands.
        // Repeated coordinates still address the same source atlas.
        vec2 atlas=fract(uv);
        float concreteFix=smoothstep(.255,.268,atlas.x)*(1.-smoothstep(.431,.443,atlas.x))*
            smoothstep(.285,.315,atlas.y)*(1.-smoothstep(.735,.757,atlas.y));
        float timberFix=smoothstep(.838,.850,atlas.x)*(1.-smoothstep(.874,.884,atlas.x))*
            smoothstep(.657,.671,atlas.y)*(1.-smoothstep(.688,.702,atlas.y));
        // Both verified 1024x700 TBB atlases have a small upright fastener
        // island surrounded by *opaque* atlas padding. Mip/aniso filtering
        // leaks that padding into the cutout. Isolate the card from the rest
        // of the atlas and use the original silhouette near the viewer.
        vec2 px=atlas*vec2(1024.,700.);
        vec2 fp=fwidth(px);
        float footprint=max(fp.x,fp.y);
        if(px.x>=778.&&px.x<=823.&&px.y>=290.&&px.y<=326.){
            // Exact UV range from stock concrete-track geometry; taper inside
            // the measured transparent gutter, not the rectangular card edge.
            float rect=smoothstep(784.1,785.5,px.x)*(1.-smoothstep(813.1,814.7,px.x))*
                smoothstep(295.3,297.0,px.y)*(1.-smoothstep(319.0,320.2,px.y));
            // Low-resolution texture budgets can start with an already
            // contaminated mip. A conservative two-lobe silhouette is the
            // fallback derived from the two real bolt heads in the atlas.
            float aa=clamp(footprint*.5,.5,1.3);
            float topL=311.8-.19*(px.x-791.3)*(px.x-791.3);
            float topR=318.8-.24*(px.x-806.2)*(px.x-806.2);
            float lobeL=smoothstep(784.6,786.2,px.x)*(1.-smoothstep(796.4,798.0,px.x));
            float lobeR=smoothstep(798.2,800.2,px.x)*(1.-smoothstep(812.2,814.0,px.x));
            float shape=max(lobeL*(1.-smoothstep(topL-aa,topL+aa,px.y)),
                lobeR*(1.-smoothstep(topR-aa,topR+aa,px.y)));
            float cap=max(lobeL*smoothstep(topL-3.1,topL-.7,px.y),
                lobeR*smoothstep(topR-3.1,topR-.7,px.y));
            float silhouette=shape;
#ifdef VSG_DIFFUSE_MAP
            // Source coverage is sampled without cross-island mip bleed;
            // this costs at most two samples only on nearby fastening cards.
            ivec2 texSize=textureSize(diffuseMap,0);
            if(texSize.x>=1024&&texSize.y>=700&&footprint<4.){
                vec4 cutout=textureLod(diffuseMap,uv,0.);
                float above=textureLod(diffuseMap,uv+vec2(0.,(min(319.6,px.y+2.6)-px.y)/700.),0.).a;
                silhouette=smoothstep(.22,.80,cutout.a);
                // Increasing V points upwards on the verified vertical cards.
                // Snow rests on the upper edge of the actual opaque shape.
                cap=(1.-smoothstep(.16,.76,above))*smoothstep(.55,.94,cutout.a)*
                    smoothstep(301.,304.,px.y);
                b.rgb=cutout.rgb;
            }
#endif
            // Never make transparent texels opaque. Far subpixel cards fade
            // rather than becoming visible rectangles as mip levels coarsen.
            float fade=1.-smoothstep(4.,9.,footprint);
            b.a=min(b.a,rect*silhouette*fade);
            float dust=ngSeason.up.w*rect*cap*silhouette*.70*(1.-smoothstep(2.5,5.,footprint));
            b.rgb=mix(b.rgb,vec3(.70,.76,.83),clamp(dust,0.,.70));
            return b;
        }
        // Measured UV islands on both TBB_Rails atlases (1024x700):
        // ballast, concrete sleepers and wooden sleepers. Rails are a
        // different narrow steel island at x204..217; never tint it.
        float ballast=(1.-smoothstep(174.,178.,px.x));
        float grassBallast=smoothstep(454.,459.,px.x)*(1.-smoothstep(626.,632.,px.x))*smoothstep(333.,340.,px.y);
        float concrete=smoothstep(269.,272.,px.x)*(1.-smoothstep(448.,452.,px.x))*
            smoothstep(218.,221.,px.y)*(1.-smoothstep(369.,373.,px.y));
        float timber=smoothstep(860.,865.,px.x)*(1.-smoothstep(1020.,1024.,px.x))*
            smoothstep(425.,429.,px.y)*(1.-smoothstep(584.,589.,px.y));
        float eligible=max(max(ballast,grassBallast),max(concrete,timber))*smoothstep(.34,.84,upward);
        if(eligible>.001){
            float n=ngSeasonNoise(atlas*vec2(48.,37.));
            if(ngSeason.state.w>=1.)n=mix(n,ngSeasonNoise(atlas*vec2(123.,89.)),.24);
            float snowPatch=smoothstep(.72-.72*trackAccum,.87-.77*trackAccum,n);
            float cover=eligible*smoothstep(.01,.19,trackAccum)*mix(trackAccum*.10,.94,snowPatch);
#if NG_SEASON_KIND==9
            cover=max(cover,eligible*.08);
#endif
            float grain=ngSeason.state.w>=1.?ngSeasonNoise(atlas*vec2(277.,193.)):.5;
            vec3 snowy=vec3(.78,.83,.88)*mix(.91,1.04,grain);
            b.rgb=mix(b.rgb,snowy,clamp(cover*smoothstep(.985,.999,b.a),0.,.94));
        }
        // Unverified islands and rail heads retain their original texture.
        return b;
#endif
        if(snow<.002)return b;
#elif NG_SEASON_KIND==1 || NG_SEASON_KIND==4 || NG_SEASON_KIND==11
        // Keep texture fringe/card transparency unmodified on solid scenery.
        snow*=smoothstep(.965,.999,b.a);
#endif
#if NG_SEASON_KIND == 2 || NG_SEASON_KIND == 3 || NG_SEASON_KIND == 4 || NG_SEASON_KIND == 6
        snow=ngSeason.up.w;
#endif
        float slope=smoothstep(.24,.80,upward);
#if NG_SEASON_KIND==11
        float snowPatch=smoothstep(.65-.65*trackAccum,.85-.75*trackAccum,ngSeasonNoise(uv*vec2(34.,29.)));
        float cover=snow*mix(.43,.98,trackAccum)*smoothstep(.12,.78,upward)*mix(.78,1.,snowPatch);
#elif NG_SEASON_KIND==1
        float cover=snow*mix(.68,.97,slope);
#elif NG_SEASON_KIND==2
        float cover=snow*.44*slope;
#elif NG_SEASON_KIND==3 || NG_SEASON_KIND==6
        float cover=snow*.48*slope;
#elif NG_SEASON_KIND==4
        float cover=snow*.85*slope;
#else
        float cover=snow*.17*slope;
#endif
        float grain=0.5;
        if(ngSeason.state.w>=1.)grain=ngSeasonNoise(vec2(uv.x*37.0+uv.y*13.0,uv.y*35.0-uv.x*9.0));
        vec3 white=vec3(.80,.86,.92)*mix(.96,1.04,grain);
        b.rgb=mix(b.rgb,white,clamp(cover,0.,.94));
    }
    return b;
}
)glsl";
    return s;
}
inline vsg::ref_ptr<vsg::Options> seasonalOptions(vsg::ref_ptr<vsg::Options> base,Kind kind,
  vsg::ref_ptr<vsg::vec4Array> state) {
    auto o=vsg::Options::create(*base);
    for(const auto& key:{std::string("pbr"),std::string("phong")}) {
        auto src=base->shaderSets.at(key);
        auto sh=vsg::ShaderSet::create(src->stages,src->defaultShaderHints);
        sh->attributeBindings=src->attributeBindings;sh->descriptorBindings=src->descriptorBindings;
        sh->pushConstantRanges=src->pushConstantRanges;sh->definesArrayStates=src->definesArrayStates;
        sh->optionalDefines=src->optionalDefines;sh->defaultGraphicsPipelineStates=src->defaultGraphicsPipelineStates;
        sh->customDescriptorSetBindings=src->customDescriptorSetBindings;sh->geometryHints=src->geometryHints;
        auto fragment=src->stages.back();auto code=fragment->module->source;
        auto main=code.find("void main()");
        const bool pbr=key=="pbr";
        auto marker=code.find("#ifdef VSG_ALPHA_TEST",main);
        // Insert just before original material alpha test, after diffuse sample/detail.
        if(main==std::string::npos||marker==std::string::npos){LOG_WARN("NG seasonal shader marker not found");continue;}
        if(kind==Catenary||kind==CatenaryWire){
            // Preserve emissive and alpha math; only snow on this material behaves as dielectric.
            marker=code.find(pbr?"diffuseColor = baseColor.rgb *":"vec4 ambientColor = diffuseColor *",main);
            if(marker==std::string::npos){LOG_WARN("NG catenary shader material marker not found");continue;}
            code.insert(marker,pbr?
                "float ngKsCover; baseColor=ngCatenarySurface(baseColor,ngKsCover);\n"
                "metallic=mix(metallic,0.0,ngKsCover);\n"
                "#if NG_SEASON_KIND == 8\nperceptualRoughness=mix(perceptualRoughness,0.42,ngKsCover);\n#else\nperceptualRoughness=mix(perceptualRoughness,0.88,ngKsCover);\n#endif\n    ":
                "float ngKsCover; diffuseColor=ngCatenarySurface(diffuseColor,ngKsCover);\n    ");
            // Legacy Phong uses its real directional/local light specular term,
            // not emission. Only thin wire ice receives a restrained highlight.
            if(!pbr&&kind==CatenaryWire){auto spec=code.find("specularColor *= texture(specularMap",main);auto end=spec==std::string::npos?std::string::npos:code.find("#endif",spec);if(end!=std::string::npos)code.insert(end+6,"\n    specularColor.rgb=mix(specularColor.rgb,vec3(.10,.12,.15),ngKsCover*.65); shininess=mix(shininess,32.0,ngKsCover*.65);\n");}
        }else code.insert(marker,pbr?"baseColor=ngSeasonSurface(baseColor);\n":"diffuseColor=ngSeasonSurface(diffuseColor);\n");
        if(kind==Building){
            const std::string ambient=pbr?
                "(baseColor.rgb * ambient_color.rgb) * (ambient_color.a * ambientOcclusion)":
                "(ambientColor.rgb * lightColor.rgb) * (lightColor.a)";
            const auto ambientAt=code.find(ambient,main);
            if(ambientAt!=std::string::npos)code.insert(ambientAt+ambient.size()," * ngBuildingAmbientScale()");
            else LOG_WARN("NG building night fill marker not found");
        }
        code.insert(main,materialCode(kind));
        auto stage=vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,fragment->entryPointName,code,fragment->module->hints);
        stage->specializationConstants=fragment->specializationConstants;sh->stages.back()=stage;
        sh->addDescriptorBinding("ngSeason","",1,16,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,state);

        o->shaderSets[key]=sh;
    }
    return o;
}
}

namespace ngseason {
// Authored KTX2 families are chosen at route load; remaining seasons can be
// previewed by renderer fallback without copying or editing the original route.
// No arbitrary absolute paths or folder traversal from manifest values.
class TextureFamilies {
    QString root;
    QJsonObject mappings;
    int season;
    bool validRelative(const QString& f)const {
        return !f.isEmpty()&&!QDir::isAbsolutePath(f)&&!f.contains(QChar(92))&&!f.contains(':')&&
            !f.contains(QChar(0))&&!f.split('/').contains("..")&&f.startsWith("textures/",Qt::CaseInsensitive)&&f.endsWith(".ktx2",Qt::CaseInsensitive);
    }
    QString safe(const QString& rel) const {
        if(!validRelative(rel))return {};
#ifdef _WIN32
        QString partial=root;
        for(const auto& part:rel.split('/')){partial+="/"+part;DWORD attr=GetFileAttributesW(reinterpret_cast<LPCWSTR>(partial.utf16()));if(attr==INVALID_FILE_ATTRIBUTES||(attr&FILE_ATTRIBUTE_REPARSE_POINT))return {};}
#endif
        const auto p=QFileInfo(root+"/"+rel).canonicalFilePath();
        if(p.isEmpty()||!p.startsWith(root+"/",Qt::CaseInsensitive)||!QFileInfo(p).isFile())return {};
        return p;
    }
public:
    TextureFamilies(QString route,int id):root(QFileInfo(route).canonicalFilePath()),season(std::clamp(id,1,4)){
        QFile f(root+"/terrain-season-variants.json");
        if(f.open(QIODevice::ReadOnly)&&f.size()<1024*1024){
            auto obj=QJsonDocument::fromJson(f.readAll()).object();
            if(obj.value("version").toInt()==1)mappings=obj.value("textures").toObject();
        }
    }
    bool available()const {
        if(!mappings.isEmpty())return true;
        for(auto dir:{"spring","summer","fall","autumn","winter"})if(QDir(root+"/textures/terrain/"+dir).exists())return true;
        return false;
    }
    vsg::Path resolve(const vsg::Path& filename,const vsg::Options* opt)const {
        // Respect VSG normal file search. The callback never forwards to itself.
        vsg::Path ordinary;
        if(!opt||opt->paths.empty())ordinary=vsg::fileExists(filename)?filename:vsg::Path{};
        else {
            if(opt->checkFilenameHint==vsg::Options::CHECK_ORIGINAL_FILENAME_EXISTS_FIRST&&vsg::fileExists(filename))ordinary=filename;
            if(!ordinary)ordinary=vsg::findFile(filename,opt->paths);
            if(!ordinary&&opt->checkFilenameHint==vsg::Options::CHECK_ORIGINAL_FILENAME_EXISTS_LAST&&vsg::fileExists(filename))ordinary=filename;
        }
        if(!ordinary||root.isEmpty())return ordinary;
        auto path=QFileInfo(QString::fromUtf8(ordinary.string().c_str())).canonicalFilePath();
        if(!path.startsWith(root+"/",Qt::CaseInsensitive))return ordinary;
        QString rel=path.mid(root.size()+1);
        if(!validRelative(rel))return ordinary;
        const QString key=QString::fromLatin1(name(season));
        auto explicitSet=mappings.value(rel).toObject();
        // Windows route paths are case-insensitive, manifests retain their original casing.
        if(explicitSet.isEmpty())for(auto it=mappings.begin();it!=mappings.end();++it)if(it.key().compare(rel,Qt::CaseInsensitive)==0){explicitSet=it.value().toObject();break;}
        auto variant=explicitSet.value(key).toString();if(season==3&&variant.isEmpty())variant=explicitSet.value("autumn").toString();
        QString candidate=safe(variant);
        if(candidate.isEmpty()&&rel.startsWith("textures/terrain/",Qt::CaseInsensitive)){
            QString suffix=rel.mid(QString("textures/terrain/").size());
            auto pieces=suffix.split('/');
            if(pieces.size()>1&&QStringList{"spring","summer","fall","autumn","winter"}.contains(pieces[0].toLower())){pieces.removeFirst();suffix=pieces.join('/');}
            if(!suffix.startsWith("_studio_baked/",Qt::CaseInsensitive)&&!suffix.startsWith("imported/",Qt::CaseInsensitive)){
                candidate=safe("textures/terrain/"+key+"/"+suffix);
                if(candidate.isEmpty()&&season==3)candidate=safe("textures/terrain/autumn/"+suffix);
            }
        }
        if(!candidate.isEmpty()&&candidate.compare(path,Qt::CaseInsensitive)!=0){
            LOG_INFO("NG authored seasonal KTX2: %s -> %s",rel.toUtf8().constData(),candidate.mid(root.size()+1).toUtf8().constData());
            return vsg::Path(candidate.toUtf8().constData());
        }
        return ordinary;
    }
};
}
