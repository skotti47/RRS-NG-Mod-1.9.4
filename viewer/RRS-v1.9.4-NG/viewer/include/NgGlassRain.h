#pragma once
// RRS NG glass rain. Original, vehicle-space pane geometry and measured blade sweep.
// Measured stock cabin apertures; VL60k/pk retain verified animated blade sweeps.
// Local lightweight gravity + aerodynamic shear model; not CFD. No patch to simulator signals.
#include <vsg/all.h>
#include <vsg/utils/PropagateDynamicObjects.h>
#include "NgRainLights.h"
#include "NgGlassProfiles.h"
#include "NgStockWipers.h"
#include "NgExternalWipers.h"
#include "NgTepGlassHeat.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <mutex>

namespace ngglass {
constexpr const char* objectKey="RRSNG.glass.rain.v1";
inline std::string normalizedGlassPath(std::string path){
    std::replace(path.begin(),path.end(),'\\','/');
    std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(path.empty()||path.front()!='/')path.insert(path.begin(),'/');
    return path;
}
inline bool suffixMatch(const std::string& path,const std::string& suffix){return path.size()>=suffix.size()&&path.compare(path.size()-suffix.size(),suffix.size(),suffix)==0;}
inline bool legacyGlass(const std::string& path){auto p=normalizedGlassPath(path);return suffixMatch(p,"/vl60k-1737/vl60k-cabview.gltf")||suffixMatch(p,"/vl60pk-1543/vl60pk-cabview.gltf");}
inline bool supported(const std::string& path){if(legacyGlass(path))return true;auto p=normalizedGlassPath(path);for(const auto& entry:measuredGlassProfiles())if(suffixMatch(p,entry.model))return true;return false;}
inline int bladeIndex(const vsg::Object& object) {
    static const std::array<std::string,4> names={"Cab1_Dwornik_L","Cab1_Dwornik_R","Cab2_Dwornik_L","Cab2_Dwornik_R"};
    std::string n;
    if(!object.getValue("name",n))object.getValue("Name",n);
    for(int i=0;i<4;i++)if(n==names[i])return i;
    return -1;
}
struct TagBlades : vsg::Inherit<vsg::Visitor,TagBlades> {
    vsg::PropagateDynamicObjects& pdo;
    explicit TagBlades(vsg::PropagateDynamicObjects& p):pdo(p){}
    void apply(vsg::Object& node) override {
        if(auto* group=dynamic_cast<vsg::Group*>(&node);group&&bladeIndex(*group)>=0)pdo.tag(group);
        node.traverse(*this);
    }
};
inline void markBlades(vsg::ref_ptr<vsg::Node> node,vsg::PropagateDynamicObjects& pdo) {
    TagBlades tag(pdo);node->accept(tag);
}
struct FindBlades : vsg::Inherit<vsg::Visitor,FindBlades> {
    std::array<vsg::ref_ptr<vsg::MatrixTransform>,4> blades{};
    void apply(vsg::Object& object) override {
        if(auto* mt=dynamic_cast<vsg::MatrixTransform*>(&object)){
            int idx=bladeIndex(*mt);
            if(idx>=0)blades[idx]=mt;
        }
        if(auto* group=dynamic_cast<vsg::Group*>(&object)){
            for(auto& child:group->children){
                if(!child)continue;
                int idx=bladeIndex(*child);
                if(idx>=0&&!child.cast<vsg::MatrixTransform>()){
                    // VL60pk Cab1 blades have baked coordinates in identity Group.
                    // Group and ancestors were independently duplicated by paginator.
                    auto transform=vsg::MatrixTransform::create();
                    std::string name;child->getValue("name",name);
                    transform->setValue("name",name);
                    transform->addChild(child);child=transform;blades[idx]=transform;
                }else child->accept(*this);
            }
        }else object.traverse(*this);
    }
};
inline vsg::dvec3 cabPoint(int cab,vsg::dvec3 p) {
    if(cab==1){p.x=-p.x;p.z=-p.z;}
    return p;
}
inline vsg::dvec3 toVehicle(vsg::dvec3 gltf){return {gltf.x,-gltf.z,gltf.y};}
// Actual front-window rubber vertices from VL60k-1737.gltf; interpolate plane behind rim.
// GLTF coordinates: X across cab, Y vertical, Z towards rear on cab1.
inline vsg::dvec3 panePoint(int cab,int side,double X,double Y) {
    const double sign=side==0?-1.0:1.0;
    const double Z=-9.711+0.2518*(Y-2.924)+0.0725*(X-0.081)-0.002;
    return cabPoint(cab,{sign*X,Y,Z});
}
inline double distToSegment(vsg::dvec3 p,vsg::dvec3 a,vsg::dvec3 b){
    // Projected on glass plane: use physical X/Y coordinates.
    const double dx=b.x-a.x,dy=b.y-a.y;
    const double len=dx*dx+dy*dy;
    const double u=len>1e-10?std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/len,0.0,1.0):0.0;
    return std::hypot(p.x-(a.x+u*dx),p.y-(a.y+u*dy));
}
// Side glazing measured from separate connected rubber-frame components in stock GLTF.
// Positive local rear coordinate Z goes from forward (-9.36) to rear (-8.33).
inline vsg::dvec3 sidePanePoint(int cab,int side,double Z,double Y){
    double X=1.443+0.071*(Z+9.367)+0.011*(Y-3.064);
    if(side==0)X-=0.005;
    return cabPoint(cab,{side==0?-X:X,Y,Z});
}
inline float checkedCabSpeed(float value){
    uint32_t bits=0;std::memcpy(&bits,&value,sizeof(bits));
    if((bits&0x7f800000u)==0x7f800000u)return 0.0f;
    return std::clamp(value,-60.0f,60.0f);
}
// Real solar altitude, not a local lamp or the legacy visual rain-light floor.
 // Tunable game precipitation rate (water equivalent), not a direct conversion to
 // millimetres of snow on vertical glass. Separate the airborne ground drift.
inline float glassSnowRateMmH(float normalizedSnow,float explicitRate=-1.0f){
    if(ngrainlight::finite(explicitRate)&&explicitRate>=0.0f)return std::clamp(explicitRate,0.0f,10.0f);
    if(!ngrainlight::finite(normalizedSnow))return 0.0f;
    return 5.0f*std::pow(std::clamp(normalizedSnow,0.0f,1.0f),2.4f);
}
inline float winterDaylightFactor(float solarAltitudeDeg){
    if(!ngrainlight::finite(solarAltitudeDeg))return 0.0f;
    const float t=std::clamp((solarAltitudeDeg+6.0f)/11.0f,0.0f,1.0f);
    return t*t*(3.0f-2.0f*t);
}
 // Diffuse sky irradiance follows the real scene AmbientLight intensity.
 // A bounded perceptual response retains faint snow detail in dark adaptation.
 // Zero ambient and zero lamps still mean zero reflected light.
inline float winterSkyReflection(float actualSkyAmbient){
    if(!ngrainlight::finite(actualSkyAmbient))return 0.0f;
    return std::min(0.15f,0.32f*std::sqrt(std::clamp(actualSkyAmbient,0.0f,1.0f)));
}
inline float winterPaneLight(const ngrainlight::Set* actualSources,const vsg::dmat4& modelView,vsg::dvec3 localPaneCenter){
    if(!actualSources||actualSources->count<=0)return 0.0f;
    const auto p=modelView*localPaneCenter;
    if(!ngrainlight::finite(float(p.x))||!ngrainlight::finite(float(p.y))||!ngrainlight::finite(float(p.z)))return 0.0f;
    const float local=ngrainlight::localAt(*actualSources,vsg::vec3(p));
    return ngrainlight::finite(local)?std::clamp(local,0.0f,1.0f):0.0f;
}
struct Drop {
    float x=0,y=0,rx=0,ry=0,speed=0,opacity=0,trail=0;
    float drag=0,dirx=0,diry=1,elongation=1;
    uint32_t born=0;
};
// Same measured pane polygons used by geometry and the edge-frost pattern.
inline const std::vector<std::array<double,2>>& windowOutline(int kind){
    static const std::vector<std::array<double,2>> front={{0.087,3.670},{1.085,3.670},{1.174,3.638},{1.220,3.565},
        {1.230,3.046},{1.184,2.973},{1.101,2.940},{0.097,2.940}};
    static const std::vector<std::array<double,2>> sideFront={{-9.340,3.065},{-9.315,3.002},{-9.270,2.983},{-9.061,2.983},
        {-9.020,3.015},{-8.978,3.070},{-8.978,3.573},{-9.005,3.630},{-9.043,3.645},{-9.160,3.645},
        {-9.194,3.625},{-9.210,3.599}};
    static const std::vector<std::array<double,2>> sideRear={{-8.805,3.006},{-8.780,2.955},{-8.409,2.955},{-8.365,2.976},
        {-8.346,3.008},{-8.346,3.582},{-8.375,3.641},{-8.409,3.645},{-8.755,3.645},{-8.788,3.622},{-8.805,3.580}};
    return kind==1?sideFront:kind==2?sideRear:front;
}
struct SeasonalLeaf {
    float x=0,y=0,length=0,width=0,rotation=0,opacity=1,adhesion=0,age=0,life=20,hue=0;
    bool detaching=false;
};
struct SnowPatch {
    float x=0,y=0,radius=1,opacity=1,age=0,drag=0;
    uint32_t seed=0;
};
struct FrostSeed {
    float x=0,y=0,nx=0,ny=0,length=0,width=0,threshold=0,phase=0;
};
struct PipelineBundle {
    vsg::ref_ptr<vsg::DescriptorSetLayout> setLayout;
    vsg::ref_ptr<vsg::PipelineLayout> pipelineLayout;
    vsg::ref_ptr<vsg::Sampler> sampler;
    vsg::ref_ptr<vsg::GraphicsPipeline> pipe;
};
// Per-viewer immutable shaders and sampler; every pane retains its own texture,
// descriptor set, lighting uniform, and geometry. No per-locomotive recompiles.
struct PipelineCache {
    std::mutex mutex;
    PipelineBundle front, side;
};
struct Pane {
    static constexpr int H=256;
    int W=384,cab=0,side=0,sideWindow=0; // 0=front, 1=forward side, 2=rear side
    double left=0.080,right=1.248,bottom=2.924,top=3.686;
    std::vector<vsg::dvec3> measuredVertices, measuredStrip;
    std::vector<std::array<double,2>> measuredOutline;
    const std::vector<std::array<double,2>>& paneOutline()const{return measuredOutline.empty()?windowOutline(sideWindow):measuredOutline;}
    bool measured()const{return !measuredVertices.empty();}
    void initializeMeasured(const MeasuredGlassPane& spec,int serial){
        cab=spec.cab;side=spec.side;sideWindow=spec.kind;
        measuredVertices=spec.points;measuredStrip=spec.surfaceStrip;left=bottom=1e9;right=top=-1e9;
        for(const auto& p:measuredVertices){const double u=sideWindow?p.z:p.x;measuredOutline.push_back({u,p.y});left=std::min(left,u);right=std::max(right,u);bottom=std::min(bottom,p.y);top=std::max(top,p.y);}
        const double aspect=(right-left)/std::max(.05,top-bottom);
        W=std::clamp(int(std::lround(256.0*aspect/4.0))*4,96,448);
        rng+=uint32_t(serial*7919+10);seasonRng+=uint32_t(serial*13007+31);
        vsg::Data::Properties props;props.format=VK_FORMAT_R8G8B8A8_UNORM;props.dataVariance=vsg::DYNAMIC_DATA;
        pixels=vsg::ubvec4Array2D::create(W,H,vsg::ubvec4(0,0,0,0),props);
        drops.reserve(sideWindow?400:920);
    }
    static constexpr int WIPE_SCALE=2;
    std::vector<uint32_t> wipeStamp;
    uint32_t tickStamp=1;
    std::vector<Drop> drops;
    uint32_t rng=0x9e3779b9u;
    // Keep seasonal random streams separate so normal rain remains bit-for-bit unchanged.
    uint32_t seasonRng=0x85ebca6bu;
    std::vector<SeasonalLeaf> leaves;
    std::vector<SnowPatch> snowPatches;
    // Persistent deposited snow, independent of graphics quality. Coarse 4x4-texel cells.
    // Allocate only after an actual winter snow impact on a selected locomotive.
    static constexpr int SNOW_CELL=4;
    std::vector<float> snowCoating;
    std::vector<uint8_t> snowPattern,snowAlpha,snowWiped,snowFiltered,snowRows;
    // Side-only visual soft edge, computed on demand from the measured physical pane.
    // These are tiny 4x4-texel grids; no render-to-texture pass or background upload.
    std::vector<uint8_t> snowSideHalo,edgeFogMask;
    float edgeCondensation=0.0f,edgeCold=0.0f;
    float snowMass=0.0f,snowUpdateCarry=0.0f;
    uint32_t snowStepSerial=1;
    std::vector<FrostSeed> frostSeeds;
    float leafCarry=0,snowCarry=0,frost=0;
    float spawnCarry=0,drawCarry=0;
    vsg::ref_ptr<vsg::ubvec4Array2D> pixels;
    vsg::ref_ptr<vsg::MatrixTransform> blade;
    vsg::dmat4 rest;
    // Both transparent passes are compiled up front. Normal rain remains in the
    // stock alpha bin; opaque snow compositing is deliberately after scenery alpha.
    vsg::ref_ptr<vsg::Switch> coatingPass;
    bool lateCoating=false;
    // Winter coating is a reflective material, not a blinking emissive layer.
    // The compact renderer light list may change abruptly as sources enter or
    // leave its bounded selection. Retain the real light, but ramp the pane
    // irradiance rather than turning a whole snow-covered window on/off.
    bool winterLightInitialized=false;
    vsg::vec4 filteredWinterLight{};
    vsg::vec4 stabilizeWinterLight(vsg::vec4 target,float dt){
        if(target.y<.5f){winterLightInitialized=false;return target;}
        if(!winterLightInitialized){filteredWinterLight=target;winterLightInitialized=true;return target;}
        const float k=1.f-std::exp(-std::clamp(dt,0.f,.12f)*3.f);
        auto approach=[&](float a,float b){return a+std::clamp((b-a)*k,-dt*.55f,dt*.35f);};
        filteredWinterLight.x=approach(filteredWinterLight.x,target.x);
        filteredWinterLight.w=approach(filteredWinterLight.w,target.w);
        filteredWinterLight.y=target.y;
        filteredWinterLight.z=target.z;
        return filteredWinterLight;
    }
    void selectCoatingPass(bool denseSnow){
        if(!coatingPass||lateCoating==denseSnow)return;
        coatingPass->setSingleChildOn(denseSnow?1:0);
        lateCoating=denseSnow;
    }
    // Pivot and far end of actual blade assembly. Normal follows measured sloped pane.
    vsg::dvec3 pivot{},tip{},axis{};
    vsg::dvec3 rubberStart{}, rubberEnd{};
    double measuredMaxAngle=0.0;
    bool measuredWiper=false;
    bool externalMeasuredWiper=false;
    vsg::observer_ptr<vsg::MatrixTransform> weakMeasuredBlade;
    vsg::dvec3 externalParentShift{};
    // Only EP1M has both real front wipers on one physical continuous pane.
    // The second binding is weak as well; no retained exterior on unload.
    vsg::observer_ptr<vsg::MatrixTransform> secondMeasuredBlade;
    ngextwipers::Calibration secondCalibration{};
    vsg::dmat4 secondRest{};
    double secondPreviousAngle=0;
    bool secondMeasuredWiper=false;
    vsg::dmat4 secondTransform(double angle)const{
        return vsg::translate(secondCalibration.pivot)*vsg::rotate(angle,vsg::normalize(secondCalibration.axis))*vsg::translate(-secondCalibration.pivot);
    }
    void bindSecondExternalWiper(vsg::ref_ptr<vsg::MatrixTransform> m,const ngextwipers::Calibration& c){
        if(!externalMeasuredWiper||!m)return;
        secondMeasuredBlade=m;secondCalibration=c;secondRest=m->matrix;secondPreviousAngle=0;secondMeasuredWiper=true;
    }
    vsg::ref_ptr<vsg::MatrixTransform> measuredBlade() const {
        return externalMeasuredWiper?weakMeasuredBlade.ref_ptr():blade;
    }
    void parkExternalWiper(){
        if(!externalMeasuredWiper)return;
        if(auto b=weakMeasuredBlade.ref_ptr())b->matrix=rest;
        if(auto b=secondMeasuredBlade.ref_ptr())b->matrix=secondRest;
        secondPreviousAngle=0;
        previousAngle=0;
    }
    void unbindExternalWiper(){
        if(!externalMeasuredWiper)return;
        parkExternalWiper();weakMeasuredBlade={};secondMeasuredBlade={};secondMeasuredWiper=false;
        measuredWiper=false;externalMeasuredWiper=false;measuredMaxAngle=0;externalParentShift={0,0,0};
    }
    void bindExternalWiper(vsg::ref_ptr<vsg::MatrixTransform> m,const ngextwipers::Calibration& c){
        if(!measured()||sideWindow||!m)return;
        unbindExternalWiper();blade={};weakMeasuredBlade=m;rest=m->matrix;pivot=c.pivot;tip=c.rubberEnd;axis=vsg::normalize(c.axis);
        rubberStart=c.rubberStart;rubberEnd=c.rubberEnd;measuredMaxAngle=c.maxAngle;
        externalParentShift=c.parentShift;
        measuredWiper=true;externalMeasuredWiper=true;
    }
    void bindMeasuredWiper(vsg::ref_ptr<vsg::MatrixTransform> m,const ngstockwipers::Calibration& c){
        if(!measured()||sideWindow||!m)return;
        blade=m;rest=blade->matrix;pivot=c.pivot;tip=c.rubberEnd;axis={0,0,1};
        rubberStart=c.rubberStart;rubberEnd=c.rubberEnd;measuredMaxAngle=c.maxAngle;
        measuredWiper=true;
    }
    double previousAngle=0;
    bool uploaded=false;
    float random(){
        rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;
        return float(rng>>8)*(1.0f/16777216.0f);
    }
    float seasonalRandom(){
        seasonRng^=seasonRng<<13;seasonRng^=seasonRng>>17;seasonRng^=seasonRng<<5;
        return float(seasonRng>>8)*(1.0f/16777216.0f);
    }
    static float noise(uint32_t x){
        x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;x^=x>>16;
        return float(x>>8)*(1.0f/16777216.0f);
    }
    bool hasVisible() const {
        return !drops.empty()||!leaves.empty()||!snowPatches.empty()||snowMass>0.005f||frost>0.006f||(sideWindow&&edgeCondensation>0.006f);
    }
    void initialize(int C,int S,vsg::ref_ptr<vsg::MatrixTransform> m,int kind=0) {
        cab=C;side=S;sideWindow=kind;blade=m;
        rng+=uint32_t(cab*101+side*7919+kind*211+10);
        seasonRng+=uint32_t(cab*401+side*13007+kind*557+31);
        if(blade){
            rest=blade->matrix;
            // Actual top attachment and far blade tip from loaded GLTF positions.
            pivot=cabPoint(cab,side==0?vsg::dvec3(-0.644,3.719,-9.527):vsg::dvec3(0.665,3.719,-9.527));
            tip=cabPoint(cab,side==0?vsg::dvec3(-1.178,3.288,-9.554):vsg::dvec3(0.155,3.260,-9.627));
            axis=cabPoint(cab,vsg::normalize(vsg::dvec3(side==0?-0.0725:0.0725,0.2518,-1.0)));
        }
        if(kind==1){W=144;left=-9.379;right=-8.949;bottom=2.956;top=3.672;}
        if(kind==2){W=176;left=-8.836;right=-8.318;bottom=2.928;top=3.672;}
        vsg::Data::Properties props;
        props.format=VK_FORMAT_R8G8B8A8_UNORM;
        props.dataVariance=vsg::DYNAMIC_DATA;
        pixels=vsg::ubvec4Array2D::create(W,H,vsg::ubvec4(0,0,0,0),props);
        drops.reserve(sideWindow?400:920);
    }
    vsg::dmat4 sweepTransform(double angle) const {
        return vsg::translate(pivot)*vsg::rotate(angle,axis)*vsg::translate(-pivot);
    }
    vsg::vec2 texturePoint(vsg::dvec3 p) const {
        if(measuredWiper)return {float((p.x-left)/(right-left)*W),float((top-p.y)/(top-bottom)*H)};
        p=cabPoint(cab,p); // same 180 degree transform also serves as inverse
        return {float((std::abs(p.x)-left)/(right-left)*W),float((top-p.y)/(top-bottom)*H)};
    }
    void markSweep(vsg::dvec3 a,vsg::dvec3 b){
        const int mw=W/WIPE_SCALE,mh=H/WIPE_SCALE;
        if(wipeStamp.empty())wipeStamp.resize(size_t(mw)*mh,0);
        const auto u=texturePoint(a)/float(WIPE_SCALE),v=texturePoint(b)/float(WIPE_SCALE);
        const int steps=std::max(1,int(std::ceil(std::max(std::abs(v.x-u.x),std::abs(v.y-u.y)))));
        for(int i=0;i<=steps;i++){
            const int cx=int(std::lround(u.x+(v.x-u.x)*i/steps));
            const int cy=int(std::lround(u.y+(v.y-u.y)*i/steps));
            for(int y=std::max(0,cy-2);y<=std::min(mh-1,cy+2);y++)
                for(int x=std::max(0,cx-2);x<=std::min(mw-1,cx+2);x++)
                    if((x-cx)*(x-cx)+(y-cy)*(y-cy)<=4){
                        wipeStamp[size_t(y)*mw+x]=tickStamp;
                        if(!snowCoating.empty())clearSnowCell(x*WIPE_SCALE/SNOW_CELL,y*WIPE_SCALE/SNOW_CELL);
                    }
        }
    }
    void wipeMeasured(double angle){
        auto moving=measuredBlade();
        if(!moving||!measuredWiper)return;
        const auto transform=sweepTransform(angle);
        // EP1M named original body groups have a nonidentity GLTF parent
        // translation. Convert world-space motion into local node coordinates.
        moving->matrix=externalMeasuredWiper?vsg::translate(-externalParentShift)*transform*vsg::translate(externalParentShift)*rest:transform*rest;
        const double secondAngle=secondMeasuredWiper&&std::abs(measuredMaxAngle)>1e-8?angle*secondCalibration.maxAngle/measuredMaxAngle:0.;
        auto secondMoving=secondMeasuredWiper?secondMeasuredBlade.ref_ptr():vsg::ref_ptr<vsg::MatrixTransform>{};
        if(secondMoving)secondMoving->matrix=vsg::translate(-secondCalibration.parentShift)*secondTransform(secondAngle)*vsg::translate(secondCalibration.parentShift)*secondRest;
        const double delta=angle-previousAngle;
        if(std::abs(delta)>1e-6){
            const int samples=std::clamp(int(std::ceil(std::abs(delta)/0.02182))+1,2,32);
            std::array<vsg::dvec3,32> a{},b{},a2{},b2{};
            for(int i=0;i<samples;++i){
                const auto tr=sweepTransform(previousAngle+delta*i/(samples-1));
                a[i]=tr*rubberStart;b[i]=tr*rubberEnd;
                // Clear only the exact swept rubber segment, not arm/pivot.
                markSweep(a[i],b[i]);
                if(secondMoving){
                    const auto tr2=secondTransform(secondPreviousAngle+(secondAngle-secondPreviousAngle)*i/(samples-1));
                    a2[i]=tr2*secondCalibration.rubberStart;b2[i]=tr2*secondCalibration.rubberEnd;
                    markSweep(a2[i],b2[i]);
                }
            }
            auto swept=[&](float x,float y,float radius){
                const vsg::dvec3 p{left+(right-left)*x/W,top-(top-bottom)*y/H,0};
                for(int i=0;i<samples;++i)if(distToSegment(p,a[i],b[i])<0.008+0.0015*radius||
                    (secondMoving&&distToSegment(p,a2[i],b2[i])<0.008+0.0015*radius))return true;
                return false;
            };
            drops.erase(std::remove_if(drops.begin(),drops.end(),[&](const Drop& d){return swept(d.x,d.y,d.rx);}),drops.end());
            leaves.erase(std::remove_if(leaves.begin(),leaves.end(),[&](const SeasonalLeaf& l){return swept(l.x,l.y,l.length);}),leaves.end());
            snowPatches.erase(std::remove_if(snowPatches.begin(),snowPatches.end(),[&](const SnowPatch& p){return swept(p.x,p.y,p.radius);}),snowPatches.end());
        }
        previousAngle=angle;secondPreviousAngle=secondAngle;
    }
    void wipe(double angle){
        if(measuredWiper){wipeMeasured(angle);return;}
        if(!blade)return;
        const auto matrix=sweepTransform(angle);
        blade->matrix=matrix*rest;
        const double delta=angle-previousAngle;
        if(std::abs(delta)>1e-6){
            // Subsample large frame-to-frame sweeps: every 3 degrees max; no whole-glass reset.
            const int count=std::max(1,int(std::ceil(std::abs(delta)/(snowCoating.empty()?0.05236:0.02182))));
            std::array<vsg::dvec3,32> ends{};
            const int samples=std::min(count+1,32);
            for(int i=0;i<samples;i++){
                ends[i]=sweepTransform(previousAngle+delta*i/(samples-1))*tip;
                markSweep(pivot,ends[i]);
            }
            drops.erase(std::remove_if(drops.begin(),drops.end(),[&](const Drop& d){
                auto p=panePoint(cab,side,left+(right-left)*d.x/W,top-(top-bottom)*d.y/H);
                for(int i=0;i<samples;i++)if(distToSegment(p,pivot,ends[i])<0.015+0.003*d.rx)return true;
                return false;
            }),drops.end());
            // Real blade removes loose leaves and soft snow only along the same swept sector.
            // Edge ice is a separate approximation and remains bonded.
            auto swept=[&](float x,float y,float radius){
                auto p=panePoint(cab,side,left+(right-left)*x/W,top-(top-bottom)*y/H);
                for(int i=0;i<samples;i++)if(distToSegment(p,pivot,ends[i])<0.015+0.003*radius)return true;
                return false;
            };
            if(!leaves.empty())leaves.erase(std::remove_if(leaves.begin(),leaves.end(),[&](const SeasonalLeaf& l){return swept(l.x,l.y,l.length);}),leaves.end());
            if(!snowPatches.empty())snowPatches.erase(std::remove_if(snowPatches.begin(),snowPatches.end(),[&](const SnowPatch& s){return swept(s.x,s.y,s.radius);}),snowPatches.end());
        }
        previousAngle=angle;
    }
    void spawn(float rain,int quality) {
        Drop d;
        d.x=random()*(W-4)+2;d.y=random()*(H-4)+2;
        const float big=random();
        // Tiny irregular beads, mostly elongated, occasional gravity trail.
        d.rx=quality<2?0.65f+1.3f*big*big:0.56f+1.06f*big*big;
        d.ry=d.rx*(1.28f+1.15f*random());
        d.speed=(0.5f+6.0f*big*big)*rain;
        if(random()<0.15f&&quality>=2){d.speed+=9.0f+16.0f*random();d.ry*=1.25f;d.trail=4.0f+14.0f*random();}
        d.opacity=0.38f+0.30f*random();
        d.drag=0.20f+0.80f*random();d.born=tickStamp;
        drops.push_back(d);
    }
    static void composite(vsg::ubvec4& pixel,float gray,float alpha) {
        alpha=std::clamp(alpha,0.0f,1.0f);
        const float oldA=pixel.a/255.0f;
        const float a=alpha+oldA*(1.0f-alpha);
        if(a<=0.001f)return;
        const float old= pixel.r/255.0f;
        unsigned char r=static_cast<unsigned char>(std::clamp((gray*alpha+old*oldA*(1.0f-alpha))/a,0.0f,1.0f)*255.0f);
        pixel=vsg::ubvec4(r,r,r,static_cast<unsigned char>(a*255));
    }
    static void compositeColor(vsg::ubvec4& pixel,float r,float g,float b,float alpha){
        alpha=std::clamp(alpha,0.0f,1.0f);
        const float oldA=pixel.a/255.0f;
        const float a=alpha+oldA*(1.0f-alpha);
        if(a<=0.001f)return;
        auto channel=[&](float c,unsigned char old){return static_cast<unsigned char>(std::clamp((c*alpha+old/255.0f*oldA*(1.0f-alpha))/a,0.0f,1.0f)*255.0f);};
        // Layering an ice rim on already packed snow must not punch an alpha hole
        // or tint it under the shader's opaque-snow detection threshold (0.86).
        const bool packedSnow=pixel.a>=250&&std::min({pixel.r,pixel.g,pixel.b})>=220;
        const unsigned char resultA=pixel.a==255?255:static_cast<unsigned char>(a*255);
        auto rr=channel(r,pixel.r),gg=channel(g,pixel.g),bb=channel(b,pixel.b);
        if(packedSnow){rr=std::max<unsigned char>(rr,220);gg=std::max<unsigned char>(gg,220);bb=std::max<unsigned char>(bb,220);}
        pixel=vsg::ubvec4(rr,gg,bb,packedSnow?std::max(resultA,pixel.a):resultA);
    }
    void spawnLeaf(float rain,int quality){
        SeasonalLeaf l;
        l.x=4+seasonalRandom()*(W-8);l.y=4+seasonalRandom()*(H-8);
        // A sparse 4–8 cm-class leaf, with orientation/size fixed on the physical pane.
        l.length=6.5f+6.0f*seasonalRandom();
        l.width=l.length*(0.38f+0.23f*seasonalRandom());
        l.rotation=seasonalRandom()*6.2831853f;
        l.adhesion=std::clamp(0.28f+0.47f*seasonalRandom()+0.24f*rain,0.0f,1.0f);
        l.life=12.0f+18.0f*seasonalRandom()+10.0f*rain;
        l.hue=seasonalRandom();
        l.opacity=0.72f+0.22f*seasonalRandom();
        leaves.push_back(l);
    }
    void spawnSnow(float intensity,int quality){
        SnowPatch s;
        s.x=seasonalRandom()*(W-4)+2;s.y=seasonalRandom()*(H-4)+2;
        float big=seasonalRandom();s.radius=0.8f+2.6f*big*big;
        if(quality>=2&&seasonalRandom()<0.12f)s.radius+=1.3f+2.0f*seasonalRandom();
        s.opacity=0.40f+0.36f*seasonalRandom();
        s.drag=0.2f+0.8f*seasonalRandom();s.seed=seasonRng;
        snowPatches.push_back(s);
    }
    int snowWidth() const {return W/SNOW_CELL;}
    static constexpr int snowHeight(){return H/SNOW_CELL;}
    float snowCoverage() const {return snowCoating.empty()?0.0f:std::max(0.0f,snowMass/float(snowCoating.size()));}
    float opaqueSnowFraction() const {
        if(snowAlpha.empty())return 0.0f;
        return float(std::count_if(snowAlpha.begin(),snowAlpha.end(),[](uint8_t a){return a>=245;}))/float(snowAlpha.size());
    }
    void initializeSnowCoating(){
        if(!snowCoating.empty())return;
        const int sw=snowWidth(),sh=snowHeight();
        snowCoating.assign(size_t(sw)*sh,0.0f);
        snowPattern.resize(size_t(sw)*sh);snowAlpha.assign(size_t(sw)*sh,0);snowWiped.assign(size_t(sw)*sh,0);
        const uint32_t seed=uint32_t(cab*6577+side*18287+sideWindow*541+17);
        // Two deterministic spatial scales yield irregular islands, not a tiled fog.
        auto coherent=[&](int x,int y,int scale,uint32_t salt){
            const int ix=x/scale,iy=y/scale;
            const float u=float(x%scale)/scale,v=float(y%scale)/scale;
            const float a=u*u*(3.0f-2.0f*u),b=v*v*(3.0f-2.0f*v);
            auto n=[&](int i,int j){return noise(uint32_t(i)*73856093u^uint32_t(j)*19349663u^seed^salt);};
            return (n(ix,iy)*(1.0f-a)+n(ix+1,iy)*a)*(1.0f-b)+(n(ix,iy+1)*(1.0f-a)+n(ix+1,iy+1)*a)*b;
        };
        for(int y=0;y<sh;y++)for(int x=0;x<sw;x++){
            float macro=0.70f*coherent(x,y,9,0x851u)+0.30f*coherent(x,y,3,0x6a2u);
            const float edge=1.0f-std::clamp(float(std::min({x,y,sw-1-x,sh-1-y}))/7.0f,0.0f,1.0f);
            macro=std::clamp(macro*0.85f+0.15f*edge,0.0f,1.0f);
            snowPattern[size_t(y)*sw+x]=uint8_t(macro*255.0f);
        }
        snowMass=0.0f;snowUpdateCarry=0.0f;
    }
    void clearSnowCell(int x,int y){
        const int sw=snowWidth(),sh=snowHeight();
        if(x<0||x>=sw||y<0||y>=sh||snowCoating.empty())return;
        const size_t i=size_t(y)*sw+x;
        snowMass=std::max(0.0f,snowMass-snowCoating[i]);
        snowCoating[i]=0.0f;snowAlpha[i]=0;snowWiped[i]=255;
    }
    void advanceSnowCoating(float dt,int season,float incomingSnow,float temperature,float speed,float shear,float rateMmH=-1.0f,float driftingSnow=0.0f,float windAlong=0.0f,float windAcross=0.0f){
        const float cloudRate=(season==4)?glassSnowRateMmH(incomingSnow,rateMmH):0.0f;
        const float drift=(season==4&&ngrainlight::finite(driftingSnow))?std::clamp(driftingSnow,0.0f,1.0f):0.0f;
        const float headwind=checkedCabSpeed(speed-windAlong);
        const float crosswind=checkedCabSpeed(windAcross);
        const float windImpact=sideWindow?(side==0?crosswind:-crosswind):headwind;
        const float windward=std::clamp(windImpact/20.0f,0.0f,1.0f);
        const float leeward=std::clamp(-windImpact/20.0f,0.0f,1.0f);
        if(season!=4)incomingSnow=0.0f;
        if(snowCoating.empty()){
            if(cloudRate<=0.001f&&drift<=0.001f)return;
            initializeSnowCoating();
        }
        snowUpdateCarry=std::min(snowUpdateCarry+dt,0.30f);
        // Decouple coating simulation from render FPS: 10Hz, including the inactive cab.
        if(snowUpdateCarry<0.10f)return;
        const float elapsed=snowUpdateCarry;snowUpdateCarry=0.0f;
        if(++snowStepSerial==0)snowStepSerial=1;
        const int sw=snowWidth(),sh=snowHeight();
        const float relativeWind=std::clamp(std::sqrt(headwind*headwind+crosswind*crosswind)/32.0f,0.0f,1.0f);
        const float along=std::clamp(headwind/32.0f,-1.0f,1.0f);
        const float cross=std::clamp(crosswind/20.0f,-1.0f,1.0f);
        const float sticky=std::clamp(0.72f-temperature*0.037f,0.22f,1.0f);
        // Vertical pane capture: stronger impingement on windward glass,
        // weaker on lee side; moving train also entrains some side flakes.
        const float impact=sideWindow?(1.0f+0.20f*std::abs(along)+0.62f*windward-0.42f*leeward):
                                       (1.0f+0.72f*windward-0.40f*leeward+0.12f*std::abs(cross));
        // Measured weather rate calibrates the *game* sticking probability. A
        // light 0.1-0.5 mm/h snowfall leaves isolated specks over a minute;
        // 2-5 mm/h storm progressively packs where the airflow strikes.
                const float heavy=std::clamp((cloudRate-1.5f)/3.5f,0.0f,1.0f);
        const float durationScale=1.0f-0.50f*heavy*heavy*(3.0f-2.0f*heavy);
        const float cloudPacking=std::pow(std::clamp(cloudRate/5.0f,0.0f,1.5f),1.8f)*durationScale;
        // Ground drift is not cloud precipitation and reaches the high cab glass
        // much less efficiently. It requires actual ambient wind, not movement alone.
        const float ambientWind=std::clamp(std::sqrt(windAlong*windAlong+windAcross*windAcross)/15.0f,0.0f,1.0f);
        const float driftPacking=drift*ambientWind*(0.16f*windward+0.035f);
        const float baseDeposit=sticky*(cloudPacking*impact+driftPacking)*(sideWindow?0.020f:0.018f);
        const float ablation=season!=4?0.12f:temperature>0.0f?0.035f+temperature*0.014f:0.00012f+0.00030f*relativeWind*relativeWind;
        float mass=0.0f;
        for(int y=0;y<sh;y++)for(int x=0;x<sw;x++){
            const size_t i=size_t(y)*sw+x;
            const float pattern=snowPattern[i]/255.0f;
            float c=snowCoating[i];
            if(baseDeposit>0.0f&&c<0.999f){
                const float end=float(x)/std::max(1,sw-1);
                const float bias=sideWindow?(end-0.5f)*0.32f*along:(end-0.5f)*0.24f*cross*(side==0?-1.0f:1.0f);
                // Discrete little impacts create fresh white specks just after the blade passes.
                // Their time-integrated expectation is the speed/intensity-dependent deposit rate.
                const float expected=elapsed*baseDeposit*(0.62f+0.90f*pattern+bias);
                const float clump=0.075f+0.055f*noise(uint32_t(i)^0x91E10DA5u);
                const float hit=noise(uint32_t(i)*0x9E3779B9u^snowStepSerial*0x85EBCA6Bu^seasonRng);
                if(hit<std::min(1.0f,expected/clump))c+=clump;
            }
            c=std::clamp(c-elapsed*ablation,0.0f,1.0f);
            snowCoating[i]=c;mass+=c;
            // Small new deposits are immediately visible; adjoining patches merge
            // progressively into an opaque powder layer. No quality-dependent visibility.
            const float start=0.025f+0.20f*(1.0f-pattern);
            const float end=0.64f+0.16f*(1.0f-pattern);
            const float t=std::clamp((c-start)/(end-start),0.0f,1.0f);
            const float coverage=t*t*(3.0f-2.0f*t);
            const float speck=std::min(0.19f,c*1.65f);
            const float alpha=std::clamp(std::max(speck,coverage),0.0f,1.0f);
            snowAlpha[i]=uint8_t(alpha*255.0f+0.5f);
            if(snowAlpha[i]>52)snowWiped[i]=0; // enough fresh snow has packed over the swept trace
        }
        snowMass=mass;
        if(snowMass<0.005f&&cloudRate<0.001f&&drift<0.001f){
            snowCoating.clear();snowPattern.clear();snowAlpha.clear();snowWiped.clear();snowFiltered.clear();snowRows.clear();snowMass=0.0f;
        }
    }
    const std::vector<uint8_t>& sideSoftSnowAlpha(){
        if(!sideWindow)return snowAlpha;
        const int sw=snowWidth(),sh=snowHeight();
        snowSideHalo.resize(snowAlpha.size());
        for(int y=0;y<sh;y++)for(int x=0;x<sw;x++){
            const size_t i=size_t(y)*sw+x;
            const int a=snowAlpha[i];
            if(a>=254){snowSideHalo[i]=uint8_t(a);continue;}
            // Local soft halo on side glass: use the Gaussian-neighbour mean only
            // to ADD translucent snow at the border, never remove a dense deposit.
            int sum=0;
            for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
                int xx=std::clamp(x+dx,0,sw-1),yy=std::clamp(y+dy,0,sh-1);
                int weight=(dx==0?2:1)*(dy==0?2:1);
                sum+=weight*snowAlpha[size_t(yy)*sw+xx];
            }
            const int halo=(sum*3+32)/64; // 75% of weighted 3x3 mean
            snowSideHalo[i]=uint8_t(std::max(a,halo));
        }
        return snowSideHalo;
    }
    void renderSnowCoating(int quality){
        if(snowAlpha.empty()||snowMass<=0.005f)return;
        const int sw=snowWidth(),sh=snowHeight();
        const auto& alphaField=sideSoftSnowAlpha();
        // Gaussian prefilter and separable positive cubic B-spline reconstruction;
        // the physical grid remains unchanged and constant alpha255 remains 255.
        snowFiltered.resize(alphaField.size());
        for(int y=0;y<sh;y++){
            const int ym=std::max(0,y-1),yp=std::min(sh-1,y+1);
            const auto* rm=alphaField.data()+size_t(ym)*sw;
            const auto* rc=alphaField.data()+size_t(y)*sw;
            const auto* rp=alphaField.data()+size_t(yp)*sw;
            for(int x=0;x<sw;x++){
                const int xm=std::max(0,x-1),xp=std::min(sw-1,x+1);
                const int sum=rm[xm]+2*rm[x]+rm[xp]+2*(rc[xm]+2*rc[x]+rc[xp])+rp[xm]+2*rp[x]+rp[xp];
                snowFiltered[size_t(y)*sw+x]=uint8_t((sum+8)/16);
            }
        }
        using CubicWeights=std::array<std::array<int,4>,SNOW_CELL>;
        static const CubicWeights cubic=[](){
            CubicWeights weights{};
            for(int i=0;i<SNOW_CELL;i++){
                const float t=float(i)/SNOW_CELL,u=1.0f-t;
                weights[i][0]=int(256.0f*u*u*u/6.0f+0.5f);
                weights[i][1]=int(256.0f*(4.0f-6.0f*t*t+3.0f*t*t*t)/6.0f+0.5f);
                weights[i][2]=int(256.0f*(1.0f+3.0f*t+3.0f*t*t-3.0f*t*t*t)/6.0f+0.5f);
                weights[i][3]=256-weights[i][0]-weights[i][1]-weights[i][2];
            }
            return weights;
        }();
        snowRows.resize(size_t(W)*sh);
        for(int gy=0;gy<sh;gy++){
            const auto* r=snowFiltered.data()+size_t(gy)*sw;
            auto* out=snowRows.data()+size_t(gy)*W;
            for(int x=0;x<W;x++){
                const int gx=x/SNOW_CELL;
                const auto& w=cubic[x%SNOW_CELL];
                out[x]=uint8_t((r[std::max(0,gx-1)]*w[0]+r[gx]*w[1]+r[std::min(sw-1,gx+1)]*w[2]+r[std::min(sw-1,gx+2)]*w[3]+128)/256);
            }
        }
        // Rounded isolated powder impacts; only the weak lone-cell case uses this
        // small precomputed radial kernel. The bilinear field (including every
        // dense deposit and blade-swept boundary) is otherwise exactly preserved.
        using RoundKernel=std::array<std::array<std::array<int,4>,SNOW_CELL>,SNOW_CELL>;
        static const RoundKernel roundKernel=[](){
            RoundKernel k{};
            for(int fy=0;fy<SNOW_CELL;fy++)for(int fx=0;fx<SNOW_CELL;fx++)
                for(int corner=0;corner<4;corner++){
                    const float dx=float(fx-(corner&1)*SNOW_CELL)/SNOW_CELL;
                    const float dy=float(fy-(corner>>1)*SNOW_CELL)/SNOW_CELL;
                    k[fy][fx][corner]=int(255.0f*std::max(0.0f,1.0f-std::sqrt(dx*dx+dy*dy))+.5f);
                }
            return k;
        }();
        // One small texture only; interpolate the physical occupancy and the same
        // pre-existing slowly varying powder pattern, never hash screen texels.
        for(int y=0;y<H;y++){
            const int gy=y/SNOW_CELL,fy=y%SNOW_CELL;
            const int gy1=std::min(gy+1,sh-1);
            const auto* row0=alphaField.data()+size_t(gy)*sw;
            const auto* row1=alphaField.data()+size_t(gy1)*sw;
            const auto* pat0=snowPattern.data()+size_t(gy)*sw;
            const auto* pat1=snowPattern.data()+size_t(gy1)*sw;
            const auto* b0=snowRows.data()+size_t(std::max(0,gy-1))*W;
            const auto* b1=snowRows.data()+size_t(gy)*W;
            const auto* b2=snowRows.data()+size_t(gy1)*W;
            const auto* b3=snowRows.data()+size_t(std::min(sh-1,gy+2))*W;
            const auto& wy=cubic[fy];
            const auto* wipe0=snowWiped.data()+size_t(gy)*sw;
            const auto* wipe1=snowWiped.data()+size_t(gy1)*sw;
            for(int x=0;x<W;x++){
                const int gx=x/SNOW_CELL,fx=x%SNOW_CELL,gx1=std::min(gx+1,sw-1);
                const int a0=int(row0[gx])*(SNOW_CELL-fx)+int(row0[gx1])*fx;
                const int a1=int(row1[gx])*(SNOW_CELL-fx)+int(row1[gx1])*fx;
                int alpha=(a0*(SNOW_CELL-fy)+a1*fy+SNOW_CELL*SNOW_CELL/2)/(SNOW_CELL*SNOW_CELL);
                if(alpha<=52&&alpha>1&&gx!=gx1&&gy!=gy1){
                    const int corners[4]={row0[gx],row0[gx1],row1[gx],row1[gx1]};
                    int nonzero=0,index=0;
                    for(int i=0;i<4;i++)if(corners[i]){nonzero++;index=i;}
                    if(nonzero==1&&corners[index]<=52)
                        alpha=(corners[index]*roundKernel[fy][fx][index]+127)/255;
                }
                const int smooth=(b0[x]*wy[0]+b1[x]*wy[1]+b2[x]*wy[2]+b3[x]*wy[3]+128)/256;
                // Keep faint discrete new deposits visible rather than converting
                // them to a uniform film. Packed deposits use the smooth field.
                if(smooth>24||alpha>52)alpha=smooth;
                // Real blade clearance: don't bleed surrounding packed snow into
                // physically wiped cells. The mask fades as new snow accumulates.
                if(!sideWindow&&(wipe0[gx]||wipe0[gx1]||wipe1[gx]||wipe1[gx1])){
                    const int w0=int(wipe0[gx])*(SNOW_CELL-fx)+int(wipe0[gx1])*fx;
                    const int w1=int(wipe1[gx])*(SNOW_CELL-fx)+int(wipe1[gx1])*fx;
                    const int protect=(w0*(SNOW_CELL-fy)+w1*fy+SNOW_CELL*SNOW_CELL/2)/(SNOW_CELL*SNOW_CELL);
                    const int physical=(a0*(SNOW_CELL-fy)+a1*fy+SNOW_CELL*SNOW_CELL/2)/(SNOW_CELL*SNOW_CELL);
                    alpha=(alpha*(255-protect)+physical*protect+127)/255;
                }
                if(alpha>=250)alpha=255;
                if(alpha<=1)continue;
                uint8_t white=241;
                { // coherent powder pattern retained even on Low
                    const int p0=int(pat0[gx])*(SNOW_CELL-fx)+int(pat0[gx1])*fx;
                    const int p1=int(pat1[gx])*(SNOW_CELL-fx)+int(pat1[gx1])*fx;
                    const int p=(p0*(SNOW_CELL-fy)+p1*fy+SNOW_CELL*SNOW_CELL/2)/(SNOW_CELL*SNOW_CELL);
                    white=uint8_t(222+(p*30+127)/255);
                }
                auto& pixel=pixels->at(x,y);
                if(pixel.a==0||alpha>=254)pixel=vsg::ubvec4(uint8_t(white-2),white,uint8_t(std::min(255,int(white)+2)),uint8_t(alpha));
                else compositeColor(pixel,(white-2)/255.0f,white/255.0f,std::min(255,int(white)+2)/255.0f,alpha/255.0f);
            }
        }
    }
    void updateEdgeCondensation(float dt,int season,float temperature){
        if(!sideWindow)return;
        // Only a visual condensation approximation: the cabin is assumed heated
        // (nominal 18 C), not a claim to calculate actual humidity or glass temperature.
        // On a dry freezing day this produces a narrow rim, never deposited snow.
        const float deltaT=18.0f-temperature;
        const float target=(season==4)?0.82f*std::clamp((deltaT-10.0f)/24.0f,0.0f,1.0f):0.0f;
        const float coldTarget=(season==4)?std::clamp(-temperature/10.0f,0.0f,1.0f):0.0f;
        const float k=target>edgeCondensation?0.065f:0.14f;
        edgeCondensation+=std::clamp(dt*k,0.0f,1.0f)*(target-edgeCondensation);
        edgeCold+=std::clamp(dt*0.09f,0.0f,1.0f)*(coldTarget-edgeCold);
        if(target==0.0f&&edgeCondensation<0.005f)edgeCondensation=0.0f;
        if(coldTarget==0.0f&&edgeCold<0.005f)edgeCold=0.0f;
    }
    void buildEdgeFogMask(){
        if(!edgeFogMask.empty()||!sideWindow)return;
        const int sw=snowWidth(),sh=snowHeight();
        edgeFogMask.resize(size_t(sw)*sh,0);
        const auto& outline=paneOutline();
        std::vector<vsg::vec2> polygon;polygon.reserve(outline.size());
        for(const auto& v:outline)polygon.emplace_back(float((v[0]-left)/(right-left)*W),float((top-v[1])/(top-bottom)*H));
        const uint32_t seed=uint32_t(cab*6577+side*18287+sideWindow*541+111);
        // Precompute distance to the true sloped/rounded polygon on the coarse grid;
        // the varied band width avoids the appearance of a hard painted border.
        for(int y=0;y<sh;y++)for(int x=0;x<sw;x++){
            const float px=(x+0.5f)*SNOW_CELL,py=(y+0.5f)*SNOW_CELL;
            float best=1e9f;
            for(size_t i=0;i<polygon.size();i++){
                const auto a=polygon[i],b=polygon[(i+1)%polygon.size()];
                const float dx=b.x-a.x,dy=b.y-a.y,len=dx*dx+dy*dy;
                const float t=len>1e-6f?std::clamp(((px-a.x)*dx+(py-a.y)*dy)/len,0.0f,1.0f):0.0f;
                const float xx=px-(a.x+t*dx),yy=py-(a.y+t*dy);
                best=std::min(best,xx*xx+yy*yy);
            }
            // Coherent patches around the edge with small-scale frost irregularity.
            const float macro=noise(uint32_t(x/3)*73856093u^uint32_t(y/3)*19349663u^seed);
            const float micro=noise(uint32_t(x)*73856093u^uint32_t(y)*19349663u^seed^0x851u);
            const float width=9.0f+10.0f*macro+3.0f*micro;
            const float dist=std::sqrt(best);
            const float t=std::clamp(1.0f-dist/width,0.0f,1.0f);
            float mask=t*t*(3.0f-2.0f*t)*(0.70f+0.30f*micro);
            edgeFogMask[size_t(y)*sw+x]=uint8_t(std::clamp(mask,0.0f,1.0f)*255.0f+0.5f);
        }
    }
    void renderEdgeCondensation(int quality){
        if(!sideWindow||edgeCondensation<=0.006f)return;
        buildEdgeFogMask();
        const int sw=snowWidth(),sh=snowHeight();
        const float strength=edgeCondensation*(0.37f+0.15f*edgeCold);
        for(int y=0;y<H;y++){
            const int gy=y/SNOW_CELL,fy=y%SNOW_CELL,gy1=std::min(gy+1,sh-1);
            const auto* row0=edgeFogMask.data()+size_t(gy)*sw;
            const auto* row1=edgeFogMask.data()+size_t(gy1)*sw;
            for(int x=0;x<W;x++){
                const int gx=x/SNOW_CELL,fx=x%SNOW_CELL,gx1=std::min(gx+1,sw-1);
                const int a0=int(row0[gx])*(SNOW_CELL-fx)+int(row0[gx1])*fx;
                const int a1=int(row1[gx])*(SNOW_CELL-fx)+int(row1[gx1])*fx;
                const int mask=(a0*(SNOW_CELL-fy)+a1*fy)/(SNOW_CELL*SNOW_CELL);
                if(mask<=1)continue;
                const float opacity=mask/255.0f*strength;
                const float grain=quality>=1?noise(uint32_t(x)*73856093u^uint32_t(y)*19349663u):0.5f;
                // Diffuse pale fog transitions into a cool, imperfect frost rim.
                // Compositing over a fully opaque snow layer changes only its tint.
                compositeColor(pixels->at(x,y),0.73f+0.08f*grain,0.81f+0.07f*grain,0.87f+0.07f*grain,opacity);
            }
        }
    }
    void advanceSeason(float dt,int season,float rain,float incomingSnow,float temperature,float speed,float shear){
        if(season!=3&&season!=4&&leaves.empty()&&snowPatches.empty()&&frost<=0.0f&&snowCoating.empty()&&edgeCondensation<=0.0f)return;
        updateEdgeCondensation(dt,season,temperature);
        const float wind=std::clamp(std::abs(speed)/32.0f,0.0f,1.0f);
        const float backward=speed>=0?1.0f:-1.0f;
        for(auto& l:leaves){
            l.age+=dt;
            // Impacts adhere for a while, especially on damp glass. A sufficiently
            // strong relative airflow peels them away; use a brief visible slip/fade.
            if(season!=3){l.detaching=true;l.opacity-=dt*0.45f;}
            if(std::abs(speed)>5.0f+20.0f*l.adhesion||l.age>l.life)l.detaching=true;
            if(l.detaching){
                l.x+=backward*(sideWindow?20.0f+46.0f*shear:8.0f+29.0f*shear)*dt;
                l.y+=(5.0f+5.0f*rain)*dt;
                l.rotation+=backward*(1.8f+2.4f*wind)*dt;
                l.opacity-=dt*(0.85f+0.75f*wind);
            }else{
                l.y+=dt*(0.06f+0.25f*rain);
                l.x+=backward*shear*l.adhesion*0.6f*dt;
            }
        }
        leaves.erase(std::remove_if(leaves.begin(),leaves.end(),[&](const SeasonalLeaf& l){return l.opacity<=0||l.x<-20||l.x>W+20||l.y>H+20;}),leaves.end());
        const float cold=std::clamp(-temperature/10.0f,0.0f,1.0f);
        for(auto& s:snowPatches){
            s.age+=dt;
            // Snow stays near where it strikes; some loose flakes slide in the air flow.
            const float vx=(sideWindow?8.0f:2.4f)*shear*s.drag*backward;
            s.x+=vx*dt;s.y+=dt*(0.2f+1.4f*s.drag);
            if(season!=4)s.opacity-=0.5f*dt;
            else if(temperature>0)s.opacity-=dt*(0.14f+temperature*0.025f);
            else s.opacity-=dt*(0.004f+0.022f*wind*s.drag+(s.age>50.0f?0.035f:0.0f));
        }
        snowPatches.erase(std::remove_if(snowPatches.begin(),snowPatches.end(),[&](const SnowPatch& s){return s.opacity<=0||s.x<-7||s.x>W+7||s.y>H+7;}),snowPatches.end());
        // Stylised edge crystallisation, not a thermodynamic/icing model.
        // Cold glass admits a slow thin rim; snow/moisture increases the growth rate.
        if(season==4&&temperature<0.0f){
            const float moisture=std::clamp(std::max(incomingSnow,rain)+((!snowPatches.empty()||snowMass>0.005f)?0.12f:0.0f),0.0f,1.0f);
            // A dry pane in clear freezing weather receives neither snow nor new simulated frost.
            // Existing edge ice stays for a while, rather than magically clearing on transition.
            if(moisture>0.001f){
                const float target=std::clamp(0.08f+0.57f*cold+0.35f*moisture,0.0f,1.0f);
                if(frost<target)frost=std::min(target,frost+dt*cold*(0.002f+0.034f*moisture*moisture));
                else frost=std::max(target,frost-dt*0.005f);
            }else frost=std::max(0.0f,frost-dt*0.0003f);
        } else {
            frost=std::max(0.0f,frost-dt*(season!=4?0.11f:0.018f+std::max(0.0f,temperature)*0.012f));
        }
    }
    void spawnSeason(float dt,int season,float rain,int quality,float incomingSnow,float leafExposure,float area){
        if(season==3){
            constexpr float rates[]={0.10f,0.13f,0.19f,0.23f};
            constexpr int caps[]={2,3,5,7};
            leafCarry+=rates[quality]*area*leafExposure*(0.60f+0.40f*rain)*dt;
            while(leafCarry>=1.0f){
                if(leaves.size()<size_t(std::max(1,int(caps[quality]*area))))spawnLeaf(rain,quality);
                leafCarry-=1.0f;
            }
        }else leafCarry=0;
        // Winter uses the persistent deposited powder grid, not the old round wet-clump sprites.
        snowCarry=0.0f;
    }
    void buildFrostSeeds(){
        if(!frostSeeds.empty())return;
        const auto& outline=paneOutline();
        unsigned ordinal=0;
        for(size_t i=0;i<outline.size();i++){
            const auto& a=outline[i];const auto& b=outline[(i+1)%outline.size()];
            const float ax=float((a[0]-left)/(right-left)*W),ay=float((top-a[1])/(top-bottom)*H);
            const float bx=float((b[0]-left)/(right-left)*W),by=float((top-b[1])/(top-bottom)*H);
            const float dx=bx-ax,dy=by-ay;
            const int count=std::max(1,int(std::ceil(std::sqrt(dx*dx+dy*dy)/11.0f)));
            for(int j=0;j<count;j++){
                uint32_t key=++ordinal*0x9e3779b9u+uint32_t(cab*1229+side*3719+sideWindow*13);
                float t=(float(j)+0.04f+0.92f*noise(key))/count;
                const float cluster=noise(uint32_t(i+1)*0x85ebca6bu+uint32_t(j/3+1)*0x9e3779b9u+uint32_t(cab*113+side*317));
                if(noise(key+91)<0.14f+0.10f*(1-cluster))continue;
                FrostSeed f;f.x=ax+dx*t;f.y=ay+dy*t;
                // The exact inward normal of this polygon edge (polygon handedness varies).
                float nx=-dy,ny=dx;
                if(nx*(W*.5f-f.x)+ny*(H*.5f-f.y)<0){nx=-nx;ny=-ny;}
                float n=std::sqrt(nx*nx+ny*ny);if(n<1e-5f)continue;
                f.nx=nx/n;f.ny=ny/n;
                f.x+=f.nx*.8f;f.y+=f.ny*.8f;
                f.length=(2.0f+18.0f*noise(key+7))*(0.56f+0.90f*cluster);
                f.width=(2.1f+5.2f*noise(key+19))*(0.72f+0.64f*cluster);
                // Edge/corner irregularity and water settling near the lowest rim.
                f.threshold=std::max(0.015f,0.46f*noise(key+23)-0.07f*(f.y/H));
                f.phase=noise(key+39);
                frostSeeds.push_back(f);
            }
        }
    }
    void iceLine(float x,float y,float dx,float dy,float opacity){
        int steps=std::max(1,int(std::ceil(std::max(std::abs(dx),std::abs(dy)))));
        for(int i=0;i<=steps;i++){
            float t=float(i)/steps;
            int px=int(std::lround(x+dx*t)),py=int(std::lround(y+dy*t));
            if(px>=0&&px<W&&py>=0&&py<H)
                compositeColor(pixels->at(px,py),0.79f,0.87f,0.93f,opacity*(0.65f+0.35f*(1-t)));
        }
    }
    void renderFrost(int quality){
        // Frost from wet snow plus a thin side-glass condensation ice rim even in dry cold weather.
        const float rimFrost=std::max(frost,sideWindow?edgeCondensation*edgeCold*0.42f:0.0f);
        if(rimFrost<=0.006f)return;
        buildFrostSeeds(); // Lazy, only for visible winter panes.
        for(size_t i=0;i<frostSeeds.size();i++){
            if(quality==0&&(i%2)!=0)continue;
            const auto& f=frostSeeds[i];
            const float grow=std::clamp((rimFrost-f.threshold)*2.8f,0.0f,1.0f);
            if(grow<0.015f)continue;
            const float len=f.length*grow;
            const float rad=1.0f+f.width*grow;
            const float cx=f.x+f.nx*len*.23f,cy=f.y+f.ny*len*.23f;
            const int x0=std::max(0,int(cx-rad-1)),x1=std::min(W-1,int(cx+rad+1));
            const int y0=std::max(0,int(cy-rad-1)),y1=std::min(H-1,int(cy+rad+1));
            for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
                float xx=(x-cx)/rad,yy=(y-cy)/rad;
                float r2=xx*xx+yy*yy;
                const float grain=noise(uint32_t(x)*73856093u^uint32_t(y)*19349663u^uint32_t(i+1));
                r2+=0.18f*(grain-0.5f);
                if(r2>=1.0f)continue;
                compositeColor(pixels->at(x,y),0.70f+0.1f*grain,0.81f+0.08f*grain,0.89f+0.06f*grain,
                    grow*std::clamp(1.0f-r2,0.0f,1.0f)*(0.09f+0.28f*grain));
            }
            if(len>2.0f&&f.phase>0.15f){
                const float angle=(f.phase-0.5f)*0.60f;
                const float nx=f.nx-f.ny*angle,ny=f.ny+f.nx*angle;
                iceLine(f.x,f.y,nx*len,ny*len,0.22f*grow);
                if(quality>=2&&len>5.0f&&f.phase>0.45f){
                    const float tx=f.x+nx*len*.52f,ty=f.y+ny*len*.52f;
                    iceLine(tx,ty,(nx-ny*.73f)*len*.42f,(ny+nx*.73f)*len*.42f,0.23f*grow);
                    if(f.phase>.75f)iceLine(f.x+nx*len*.32f,f.y+ny*len*.32f,
                        (nx+ny*.67f)*len*.37f,(ny-nx*.67f)*len*.37f,0.20f*grow);
                }
            }
        }
    }
    void renderSnow(){
        for(const auto& s:snowPatches){
            const float radius=s.radius;
            const int x0=std::max(0,int(s.x-radius-1)),x1=std::min(W-1,int(s.x+radius+1));
            const int y0=std::max(0,int(s.y-radius-1)),y1=std::min(H-1,int(s.y+radius+1));
            for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
                const float xx=(x-s.x)/radius,yy=(y-s.y)/radius;
                const float grain=noise(uint32_t(x)*73856093u^uint32_t(y)*19349663u^s.seed);
                const float r2=xx*xx+yy*yy;
                const float mask=std::clamp((1.01f-r2+0.36f*(grain-0.5f))*1.6f,0.0f,1.0f);
                if(mask>0.0f)compositeColor(pixels->at(x,y),0.77f+grain*.14f,0.82f+grain*.12f,0.87f+grain*.1f,mask*s.opacity*.78f);
            }
        }
    }
    void renderLeaves(int quality){
        for(const auto& l:leaves){
            const float ca=std::cos(l.rotation),sa=std::sin(l.rotation);
            const float ex=std::abs(ca)*l.length+std::abs(sa)*l.width+2;
            const float ey=std::abs(sa)*l.length+std::abs(ca)*l.width+2;
            const int x0=std::max(0,int(l.x-ex)),x1=std::min(W-1,int(l.x+ex));
            const int y0=std::max(0,int(l.y-ey)),y1=std::min(H-1,int(l.y+ey));
            for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
                const float dx=x-l.x,dy=y-l.y;
                float u=(ca*dx+sa*dy)/l.length,v=(-sa*dx+ca*dy)/l.width;
                if(std::abs(u)>1.12f)continue;
                // Tapered irregular outline, not circular confetti.
                float shape=std::max(0.0f,1.0f-u*u);
                if(quality>=2){float serration=(u+1.0f)*6.0f;serration-=std::floor(serration);shape*=0.90f+0.10f*std::abs(serration*2.0f-1.0f);}
                const float mask=std::clamp((shape-std::abs(v))*3.8f,0.0f,1.0f);
                if(mask<=0.001f)continue;
                const float shade=0.79f+0.17f*(1.0f-std::abs(v))+(v>0?0.04f:-0.03f);
                float rr=(0.63f+0.23f*l.hue)*shade;
                float gg=(0.27f+0.33f*(1.0f-l.hue))*shade;
                float bb=(0.07f+0.08f*(1.0f-l.hue))*shade;
                if(std::abs(v)<0.12f||(quality>=2&&std::abs(std::abs(v)*0.80f+u*1.25f-std::round(std::abs(v)*0.80f+u*1.25f))<.055f)){
                    rr*=0.73f;gg*=0.68f;bb*=0.60f;
                }
                compositeColor(pixels->at(x,y),rr,gg,bb,mask*l.opacity);
            }
        }
    }
    void render(int quality) {
        std::fill(pixels->begin(),pixels->end(),vsg::ubvec4(0,0,0,0));
        for(const auto& d:drops){
            const float ry=d.ry*d.elongation;
            const float ex=std::abs(d.dirx)*ry+std::abs(d.diry)*d.rx+2;
            const float ey=std::abs(d.diry)*ry+std::abs(d.dirx)*d.rx+2;
            const float tailX=d.x-d.dirx*(d.trail+ry*0.5f),tailY=d.y-d.diry*(d.trail+ry*0.5f);
            const int x0=std::max(0,int(std::min(d.x-ex,tailX-2))),x1=std::min(W-1,int(std::max(d.x+ex,tailX+2)));
            const int y0=std::max(0,int(std::min(d.y-ey,tailY-2))),y1=std::min(H-1,int(std::max(d.y+ey,tailY+2)));
            for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
                const float dx=x-d.x,dy=y-d.y;
                const float along=dx*d.dirx+dy*d.diry;
                const float across=dx*d.diry-dy*d.dirx;
                const float sy=along/ry;
                // Slight tapered/curved bead oriented by gravity plus aerodynamic shear.
                const float sx=(across-0.2f*sy)/(d.rx*(1.0f+0.15f*std::clamp(sy,-1.0f,1.0f)));
                const float r=std::sqrt(sx*sx+sy*sy);
                if(r<1.15f){
                    const float mask=std::clamp((1.15f-r)*2.9f,0.0f,1.0f)*d.opacity;
                    // Transparent center; thin dark/bright rim due to approximate reflection.
                    const float rim=std::clamp((r-0.46f)*1.8f,0.0f,1.0f);
                    // Water remains predominantly clear: only its thin mixed light/dark edge has contrast.
                    const float gray=std::clamp(0.37f-0.24f*sy+0.12f*sx,0.12f,0.70f);
                    composite(pixels->at(x,y),gray,mask*(0.045f+0.44f*rim));
                }
                if(d.trail>0.0f&&along<-ry*0.5f){
                    // Do not resurrect already-wiped portions of a trail whose head stayed outside the sweep.
                    if(!wipeStamp.empty()&&wipeStamp[size_t(y/WIPE_SCALE)*(W/WIPE_SCALE)+x/WIPE_SCALE]>d.born)continue;
                    const float t=(-along-ry*0.5f)/d.trail;
                    if(t>0&&t<1){
                        const float bend=0.45f*std::sin(t*5.7f+d.x*0.067f);
                        const float tw=(0.45f+0.35f*(1-t));
                        const float side=(across-bend)/tw;
                        const float rim=std::clamp((0.99f-std::abs(side))*2.0f,0.0f,1.0f);
                        composite(pixels->at(x,y),side>0?0.58f:0.26f,d.opacity*0.19f*rim*(1-t));
                    }
                }
            }
        }
        // Keep the baseline rain raster/compositing untouched, then paint independent seasonal material.
        if(snowMass>0.005f)renderSnowCoating(quality);
        if(sideWindow&&edgeCondensation>0.006f)renderEdgeCondensation(quality);
        if(frost>0.006f||(sideWindow&&edgeCondensation*edgeCold>0.006f))renderFrost(quality);
        if(!snowPatches.empty())renderSnow();
        if(!leaves.empty())renderLeaves(quality);
        pixels->dirty();uploaded=true;
    }
    void step(float dt,float rain,int quality,double angle,float cabSpeed=0.0f,bool active=true,int season=0,float snow=0.0f,float leafExposure=0.0f,float temperature=0.0f,float snowRateMmH=-1.0f,float driftingSnow=0.0f,float windAlongCabMps=0.0f,float windAcrossCabMps=0.0f) {
        dt=std::clamp(dt,0.0f,0.12f);
        if(++tickStamp==0){tickStamp=1;std::fill(wipeStamp.begin(),wipeStamp.end(),0);for(auto& d:drops)d.born=1;}
        const int cap[]={75,180,650,900};
        const float rate[]={16,35,108,155};
        const float area=sideWindow?float(W)/384.0f*0.82f:1.0f;
        const float speed=checkedCabSpeed(cabSpeed);
        const float wind=std::clamp(std::abs(speed)/32.0f,0.0f,1.0f);
        const float shear=wind*wind*(3.0f-2.0f*wind);
        const float forward=speed>=0?1.0f:-1.0f;
        for(auto& d:drops){
            // Train-relative airflow along side: toward rear when moving cab-first, reversed when backing.
            // Front glass: modest outward spreading from stagnation region, not sideways flying sprites.
            const float vx=sideWindow?forward*shear*(4.0f+36.0f*d.drag):forward*shear*(0.6f+4.0f*d.drag);
            const float vy=d.speed*(sideWindow?1.0f:1.0f+0.22f*shear);
            const float len=std::sqrt(vx*vx+vy*vy);
            d.dirx=len>0.1f?vx/len:0.0f;
            d.diry=len>0.1f?vy/len:1.0f;
            d.elongation=1.0f+(sideWindow?0.48f:0.19f)*shear*d.drag;
            d.x+=vx*dt;d.y+=vy*dt;
            if(rain<0.01f)d.opacity-=dt*0.10f;
        }
        advanceSeason(dt,season,rain,snow,temperature,speed,shear);
        // Remove water and loose debris after advancing their positions, before new impacts.
        if((blade||externalMeasuredWiper)&&std::abs(angle-previousAngle)>1e-6)wipe(angle);
        drops.erase(std::remove_if(drops.begin(),drops.end(),[&](const Drop& d){return d.x<-5||d.x>W+5||d.y>H+4||d.opacity<=0;}),drops.end());
        // After the blade has passed, newly spawned flowing droplets can immediately reappear.
        spawnCarry+=rate[quality]*area*rain*dt;
        while(spawnCarry>=1.0f){
            if(drops.size()<std::size_t(std::max(1,int(cap[quality]*area))))spawn(rain,quality);
            spawnCarry-=1.0f;
        }
        spawnSeason(dt,season,rain,quality,snow,leafExposure,area);
        // After the actual wipe, new snow can begin coating the freshly swept cells.
        advanceSnowCoating(dt,season,snow,temperature,speed,shear,snowRateMmH,driftingSnow,checkedCabSpeed(windAlongCabMps),checkedCabSpeed(windAcrossCabMps));
        // Use the measured 30 mm winter-side expansion for the edge frost as well,
        // keeping the actual opaque frame/depth occlusion and late bin20.
        selectCoatingPass(snowMass>0.005f||(sideWindow&&edgeCondensation>0.006f));
        // Keep both cab particle states current, but never update/upload inactive textures.
        drawCarry=std::min(drawCarry+dt,1.0f);
        if(!active)return;
        const float hz[]={8,12,22,28};
        const float sideHz[]={6,9,12,17};
        const float frameHz=sideWindow?sideHz[quality]:hz[quality];
        if(drawCarry>=1.0f/frameHz&&(hasVisible()||uploaded)){
            drawCarry=0;render(quality);
            if(!hasVisible())uploaded=false;
        }
    }
    // Sample the *uploaded* physical glass texture along the eye-to-mirror ray.
    // Use the same triangle mesh and UV coordinates as the actual glass overlay.
    float opacityAlong(vsg::dvec3 eye,vsg::dvec3 target) const {
        if(!pixels||snowMass<=.005f)return 0.f;
        const auto dir=target-eye;
        const auto& outline=paneOutline();
        const bool strip=measuredStrip.size()>=4&&measuredStrip.size()%2==0;
        const size_t count=strip?measuredStrip.size():outline.size();
        if(count<3)return 0.f;
        auto point=[&](size_t i){return strip?toVehicle(measuredStrip[i]):measured()?toVehicle(measuredVertices[i]):toVehicle(sideWindow?sidePanePoint(cab,side,outline[i][0],outline[i][1]):panePoint(cab,side,outline[i][0],outline[i][1]));};
        auto uv=[&](size_t i){const double x=strip?(sideWindow?measuredStrip[i].z:measuredStrip[i].x):outline[i][0],y=strip?measuredStrip[i].y:outline[i][1];return vsg::dvec2((x-left)/(right-left),(top-y)/(top-bottom));};
        auto test=[&](size_t ia,size_t ib,size_t ic){
            auto a=point(ia),e1=point(ib)-a,e2=point(ic)-a;
            auto h=vsg::cross(dir,e2);double det=vsg::dot(e1,h);
            if(std::abs(det)<1e-10)return 0.f;
            const auto v=eye-a;double u=vsg::dot(v,h)/det;if(u<0.||u>1.)return 0.f;
            auto q=vsg::cross(v,e1);double w=vsg::dot(dir,q)/det;if(w<0.||u+w>1.)return 0.f;
            double t=vsg::dot(e2,q)/det;if(t<=0.||t>=1.)return 0.f;
            auto tc=uv(ia)*(1.-u-w)+uv(ib)*u+uv(ic)*w;
            int x=std::clamp(int(tc.x*W),0,W-1),y=std::clamp(int(tc.y*H),0,H-1);
            // Require a solid neighbourhood, not one opaque speck.
            float result=1.f;
            for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
                const auto c=pixels->at(std::clamp(x+dx,0,W-1),std::clamp(y+dy,0,H-1));
                const float a=(std::min({c.r,c.g,c.b})>=185)?float(c.a)/255.f:0.f;
                result=std::min(result,a);
            }
            return result;
        };
        float a=0.f;
        if(strip){for(size_t i=0;i+3<count;i+=2){a=std::max(a,test(i,i+1,i+2));a=std::max(a,test(i+2,i+1,i+3));}}
        else for(size_t i=1;i+1<count;++i)a=std::max(a,test(0,i,i+1));
        return a;
    }
    vsg::dvec3 glassCenter() const {
        if(measured()){vsg::dvec3 center{};for(const auto& p:measuredVertices)center+=toVehicle(p);return center/double(measuredVertices.size());}
        return toVehicle(sideWindow?sidePanePoint(cab,side,(left+right)*0.5,(top+bottom)*0.5):panePoint(cab,side,0.66,3.31));
    }
    vsg::ref_ptr<vsg::Node> geometry(PipelineBundle& bundle,vsg::ref_ptr<vsg::vec4Value> glassLight) {
        // The polygon follows the rounded rubber outline, not the screen or the cab dashboard.
        // Leave 15mm inside the real inner rim to avoid spill on the body.
        const auto& outline=paneOutline();
        const bool strip=measuredStrip.size()>=4&&measuredStrip.size()%2==0;
        const size_t count=strip?measuredStrip.size():outline.size();
        auto vertices=vsg::vec3Array::create(count);
        auto uvs=vsg::vec2Array::create(count);
        for(size_t i=0;i<count;++i){
            auto p=strip?toVehicle(measuredStrip[i]):measured()?toVehicle(measuredVertices[i]):toVehicle(sideWindow?sidePanePoint(cab,side,outline[i][0],outline[i][1]):panePoint(cab,side,outline[i][0],outline[i][1]));
            vertices->at(i)=vsg::vec3(p);
            const double x=strip?(sideWindow?measuredStrip[i].z:measuredStrip[i].x):outline[i][0],y=strip?measuredStrip[i].y:outline[i][1];
            uvs->at(i)={float((x-left)/(right-left)),float((top-y)/(top-bottom))};
        }
        auto indices=vsg::ushortArray::create(strip?(count/2-1)*6:(count-2)*3);
        if(strip){for(uint16_t i=0;i+3<count;i+=2){auto k=3*i;indices->at(k)=i;indices->at(k+1)=i+1;indices->at(k+2)=i+2;indices->at(k+3)=i+2;indices->at(k+4)=i+1;indices->at(k+5)=i+3;}}
        else for(uint16_t i=1;i<count-1;i++){indices->at((i-1)*3)=0;indices->at((i-1)*3+1)=i;indices->at((i-1)*3+2)=i+1;}
        auto draw=vsg::VertexIndexDraw::create();
        draw->assignArrays(vsg::DataList{vertices,uvs});draw->assignIndices(indices);draw->indexCount=uint32_t(indices->size());draw->instanceCount=1;
        if(!bundle.pipe){
        const std::string vert=std::string("#version 450\n#define NG_OCCLUSION_DEPTH ")+(sideWindow?"0.025":"0.095")+R"glsl(

layout(push_constant) uniform PushConstants { mat4 projection; mat4 modelview; } pc;
layout(location=0) in vec3 position;
layout(location=1) in vec2 uv;
layout(location=0) out vec2 texcoord;
void main(){
    texcoord=uv;
    vec4 eye=pc.modelview*vec4(position,1.0);
    vec4 clip=pc.projection*eye;
    // Keep XY on the actual glass; compare depth slightly outside the pane so the
    // stock opaque blade/arm (which protrudes forward of the unmodelled pane)
    // occludes droplets. This is vertex-only, not a costly screen-space pass.
    vec4 shifted=pc.projection*vec4(eye.xyz+normalize(eye.xyz)*NG_OCCLUSION_DEPTH,eye.w);
    clip.z=shifted.z/shifted.w*clip.w;
    gl_Position=clip;
}
)glsl";
        static const std::string frag=R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D droplets;
layout(set=0,binding=1) uniform GlassLight {vec4 value;} glassLight;
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outColor;
void main(){
    vec4 c=texture(droplets,texcoord);
    float lit=clamp(glassLight.value.x,0.0,1.0);
    // Thick, pale deposited snow is opaque even in dim light; its colour reacts to
    // lighting without becoming transparent. Ordinary raindrops are below the
    // pale/opaque thresholds, so their established alpha is unchanged.
    float paleSnow=smoothstep(0.72,0.86,min(c.r,min(c.g,c.b)))*smoothstep(0.36,0.88,c.a);
    vec3 albedo=c.rgb;
    float daylight=clamp(glassLight.value.z,0.0,1.0);
    float reflected=clamp(glassLight.value.w,0.0,1.0);
    c.rgb=mix(vec3(0.23,0.26,0.28),c.rgb,0.48+lit*0.52);
    // Preserve the established daytime winter/rain appearance, but distinguish
    // actual solar daylight and actual reflected RRS lights instead of taking
    // the legacy rain visibility's 0.06/0.07 floor as a luminous snow material.
    if(glassLight.value.y>0.5){
        vec3 dayRgb=c.rgb*mix(1.0,mix(.22,1.0,smoothstep(.08,.58,lit)),paleSnow);
        // Smooth grey mottling is reflected albedo texture, not transparent
        // holes. Infer the coherent powder pattern encoded in 222..252 raw G.
        float powder=clamp((albedo.g*255.0-222.0)/30.0,0.0,1.0);
        float packed=paleSnow*smoothstep(.86,.99,c.a);
        dayRgb*=mix(1.0,mix(.72,1.0,smoothstep(.16,.76,powder)),packed);
        // No emissive term: reflected irradiance is the real diffuse sky plus lamps.
        // In darkness the snow remains a dim reflective material, never transparent.
        vec3 nightRgb=albedo*reflected;
        c.rgb=mix(nightRgb,dayRgb,daylight);
    }else if(daylight<1.0){
        // Liquid water is not an emissive ring. Preserve daytime appearance but
        // use actual sky and actual local point/spot irradiance in darkness.
        // Its established transparent alpha and physical drops remain untouched.
        c.rgb=mix(albedo*reflected,c.rgb,daylight);
    }
    // Snow/ice physical coverage does not change when a lamp moves or flickers.
    // Keep the established light-dependent water alpha outside winter.
    if(glassLight.value.y<=0.5)c.a*=mix(0.58+0.42*lit,1.0,paleSnow);
    if(c.a<0.002)discard;
    outColor=c;
}
)glsl";
        auto stages=vsg::ShaderStages{vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vert),
                                     vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",frag)};
        bundle.setLayout=vsg::DescriptorSetLayout::create(vsg::DescriptorSetLayoutBindings{{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},{1,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}});
        bundle.pipelineLayout=vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{bundle.setLayout},vsg::PushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT,0,128}});
        bundle.sampler=vsg::Sampler::create();bundle.sampler->addressModeU=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;bundle.sampler->addressModeV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        auto input=vsg::VertexInputState::create(vsg::VertexInputState::Bindings{{0,sizeof(vsg::vec3),VK_VERTEX_INPUT_RATE_VERTEX},{1,sizeof(vsg::vec2),VK_VERTEX_INPUT_RATE_VERTEX}},
          vsg::VertexInputState::Attributes{{0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{1,1,VK_FORMAT_R32G32_SFLOAT,0}});
        auto raster=vsg::RasterizationState::create();raster->cullMode=VK_CULL_MODE_NONE;
        auto blend=vsg::ColorBlendState::create();blend->configureAttachments(true);
        auto depth=vsg::DepthStencilState::create();depth->depthWriteEnable=VK_FALSE;
        bundle.pipe=vsg::GraphicsPipeline::create(bundle.pipelineLayout,stages,vsg::GraphicsPipelineStates{input,vsg::InputAssemblyState::create(),raster,vsg::MultisampleState::create(),blend,depth});
        } // reuse one pipeline for the four front panes, another for all eight side panes
        auto descriptor=vsg::DescriptorImage::create(bundle.sampler,pixels,0,0);
        auto lighting=vsg::DescriptorBuffer::create(glassLight,1,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        auto set=vsg::DescriptorSet::create(bundle.setLayout,vsg::Descriptors{descriptor,lighting});
        auto state=vsg::StateGroup::create();state->add(vsg::BindGraphicsPipeline::create(bundle.pipe));state->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,bundle.pipelineLayout,0,set));state->addChild(draw);
        auto center=glassCenter();
        // Route GLTF uses alpha bin 10 and large transparent models can otherwise sort
        // *after* a nearby glass pane (e.g. wires/trees visually drawn over white snow).
        // Keep ordinary rain in its original pass; pack snow into a later bin. Both
        // switches reference the SAME state, descriptor set and texture. Depth testing
        // against opaque cab furnishings and the measured blade remains in force.
        coatingPass=vsg::Switch::create();
        coatingPass->addChild(true,vsg::DepthSorted::create(12,vsg::dsphere(center,0.88),state));
        // Dense snow reaches the rubber rim. The measured rain polygon has
        // a small deliberate inset; extend only the winter side overlay behind
        // the opaque frame, whose real depth still clips it. No extra draw per pane.
        auto snowState=state;
        if(sideWindow&&!measured()){
            auto expandedVertices=vsg::vec3Array::create(outline.size());
            const double midX=(left+right)*0.5,midY=(top+bottom)*0.5;
            for(size_t i=0;i<outline.size();++i){
                const double x=midX+(outline[i][0]-midX)*(1.0+0.060/(right-left));
                const double y=midY+(outline[i][1]-midY)*(1.0+0.060/(top-bottom));
                expandedVertices->at(i)=vsg::vec3(toVehicle(sidePanePoint(cab,side,x,y)));
            }
            auto snowDraw=vsg::VertexIndexDraw::create();
            snowDraw->assignArrays(vsg::DataList{expandedVertices,uvs});snowDraw->assignIndices(indices);
            snowDraw->indexCount=draw->indexCount;snowDraw->instanceCount=1;
            snowState=vsg::StateGroup::create();snowState->add(vsg::BindGraphicsPipeline::create(bundle.pipe));
            snowState->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,bundle.pipelineLayout,0,set));snowState->addChild(snowDraw);
        }
        coatingPass->addChild(false,vsg::DepthSorted::create(20,vsg::dsphere(center,0.88),snowState));
        return coatingPass;
    }
};
class Rain : public vsg::Inherit<vsg::Object,Rain> {
    std::array<Pane,12> panes{};
    std::vector<Pane> measuredPanes;
    std::vector<vsg::ref_ptr<vsg::vec4Value>> measuredLights;
    bool sharedCab=false;
    bool hasBlades=false;
    ngextwipers::Family externalFamily=ngextwipers::Family::none;
    vsg::observer_ptr<ngextwipers::Rig> externalRig;
    void parkExternal(){
        if(externalFamily==ngextwipers::Family::none)return;
        for(auto& pane:measuredPanes)pane.parkExternalWiper();
        phase={};
    }
    std::array<double,2> phase{};
    ngtepheat::Thermal tepGlassThermal;
    std::array<float,2> smoothedSpeed{};
    vsg::ref_ptr<vsg::Switch> cabVisibility;
    // One small light uniform per physical pane: cabin/side/exterior lamps differ.
    // The inactive cab never uploads these uniforms.
    std::array<vsg::ref_ptr<vsg::vec4Value>,12> paneLights{};
    int visibleCab=-1;
    int quality=2;
    static vsg::observer_ptr<Rain>& selected(){static vsg::observer_ptr<Rain> active;return active;}
    void showCab(int cab){
        if(!cabVisibility||visibleCab==cab)return;
        if(cab<0)cabVisibility->setAllChildren(false);
        else cabVisibility->setSingleChildOn(size_t(sharedCab?0:cab));
        visibleCab=cab;
    }
    void select(){
        auto previous=selected().ref_ptr();
        if(previous.get()!=this){
            if(previous){previous->parkExternal();previous->showCab(-1);}
            selected()=this;
            // force the newly selected cab's texture to catch up on its first active frame
            for(auto& pane:panes)pane.drawCarry=1.0f;for(auto& pane:measuredPanes)pane.drawCarry=1.0f;
        }
    }
public:
    static void deactivateCurrent(){
        auto previous=selected().ref_ptr();
        if(previous){previous->parkExternal();previous->showCab(-1);}
        selected().reset();
    }
    // Read-only counters for fixture / diagnostics. No player telemetry.
    size_t dropCount(int cab) const {
        if(cab<0||cab>1)return 0;
        size_t count=0;if(!measuredPanes.empty()){for(const auto& p:measuredPanes)if(sharedCab||p.cab==cab)count+=p.drops.size();return count;}for(int i=0;i<6;i++)count+=panes[cab*6+i].drops.size();return count;
    }
    struct SeasonCounts {size_t leaves=0,snow=0;float maxFrost=0,meanSnowCoating=0,opaqueSnowFraction=0,maxCondensation=0;};
    SeasonCounts seasonCounts(int cab) const {
        SeasonCounts result;if(cab<0||cab>1)return result;
        if(!measuredPanes.empty()){int count=0;for(const auto& p:measuredPanes)if(sharedCab||p.cab==cab){++count;result.leaves+=p.leaves.size();result.snow+=p.snowPatches.size()+size_t(std::count_if(p.snowAlpha.begin(),p.snowAlpha.end(),[](uint8_t a){return a>5;}));result.maxFrost=std::max(result.maxFrost,p.frost);result.maxCondensation=std::max(result.maxCondensation,p.edgeCondensation);result.meanSnowCoating+=p.snowCoverage();result.opaqueSnowFraction+=p.opaqueSnowFraction();}if(count){result.meanSnowCoating/=count;result.opaqueSnowFraction/=count;}return result;}
        for(int i=0;i<6;i++){
            const Pane& p=panes[cab*6+i];
            result.leaves+=p.leaves.size();result.snow+=p.snowPatches.size()+size_t(std::count_if(p.snowAlpha.begin(),p.snowAlpha.end(),[](uint8_t a){return a>5;}));
            result.maxFrost=std::max(result.maxFrost,p.frost);
            result.maxCondensation=std::max(result.maxCondensation,p.edgeCondensation);
            result.meanSnowCoating+=p.snowCoverage()/6.0f;
            result.opaqueSnowFraction+=p.opaqueSnowFraction()/6.0f;
        }
        return result;
    }
    bool hasVisible(int cab) const {
        if(cab<0||cab>1)return false;
        if(!measuredPanes.empty()){for(const auto& p:measuredPanes)if((sharedCab||p.cab==cab)&&p.hasVisible())return true;return false;}
        for(int i=0;i<6;i++)if(panes[cab*6+i].hasVisible())return true;
        return false;
    }
    float mirrorRayOpacity(int cab,vsg::dvec3 eye,vsg::dvec3 target) const{
        if(cab<0||cab>1||visibleCab!=cab)return 0.f;
        float a=0.f;
        if(!measuredPanes.empty()){for(const auto& p:measuredPanes)if(sharedCab||p.cab==cab)a=std::max(a,p.opacityAlong(eye,target));}
        else for(int i=0;i<6;++i)a=std::max(a,panes[cab*6+i].opacityAlong(eye,target));
        return a;
    }
    // Read-only deterministic fixture/diagnostic access; not telemetry.
    vsg::vec4 lightForPane(int cab,int side,int kind) const{
        if(cab<0||cab>1||side<0||side>1||kind<0||kind>2)return {};
        const auto& light=paneLights[cab*6+side*3+kind];
        return light?light->value():vsg::vec4{};
    }
    bool wiperAvailable()const{return hasBlades;}
    bool independentTemWipers()const{return sharedCab&&hasBlades;}
    bool supportsTepGlassHeat()const{return externalFamily==ngextwipers::Family::tep70;}
    void bindExternalWipers(ngextwipers::Rig* rig){
        if(externalFamily==ngextwipers::Family::none)return;
        auto previous=externalRig.ref_ptr();
        if(previous.get()==rig&&(rig||!hasBlades))return;
        for(auto& pane:measuredPanes)pane.unbindExternalWiper();
        externalRig={};hasBlades=false;phase={};
        if(!rig||rig->type!=externalFamily)return;
        if(!std::all_of(rig->blades.begin(),rig->blades.end(),[](const auto& b){return bool(b);}))return;
        externalRig=rig;
        const auto& c=ngextwipers::calibration(externalFamily);
        for(auto& pane:measuredPanes)if(!pane.sideWindow&&pane.cab>=0&&pane.cab<2&&pane.side>=0&&pane.side<2){
            const int id=pane.cab*2+pane.side;pane.bindExternalWiper(rig->blades[id],c[id]);
            if(externalFamily==ngextwipers::Family::ep1m)pane.bindSecondExternalWiper(rig->blades[id+1],c[id+1]);
        }
        hasBlades=true;
    }
    size_t measuredPaneCount()const{return measuredPanes.size();}
    const Pane* measuredFrontForTest(int cab,int side)const{
        for(const auto& p:measuredPanes)if(p.cab==cab&&p.side==side&&!p.sideWindow)return &p;
        return nullptr;
    }
    bool setupMeasured(vsg::ref_ptr<vsg::Group> wrapper,int requestedQuality,const std::string& path,PipelineCache* cache=nullptr){
        const auto blades=wrapper->children.empty()?ngstockwipers::Blades{}:ngstockwipers::split(wrapper->children.front(),path);
        hasBlades=std::all_of(blades.begin(),blades.end(),[](const auto& b){return bool(b);});
        quality=std::clamp(requestedQuality,0,3);
        auto p=normalizedGlassPath(path);
        sharedCab=p.find("/tem15/")!=std::string::npos;
        externalFamily=ngextwipers::family(path,true);
        cabVisibility=vsg::Switch::create();
        std::array<vsg::ref_ptr<vsg::Group>,2> groups{vsg::Group::create(),vsg::Group::create()};
        PipelineBundle localFront,localSide;
        auto& frontPipe=cache?cache->front:localFront;
        auto& sidePipe=cache?cache->side:localSide;
        int serial=0;
        for(const auto& entry:measuredGlassProfiles()){
            if(!suffixMatch(p,entry.model)||entry.cab<0||entry.cab>1||entry.points.size()<3)continue;
            if(sharedCab&&entry.cab==1&&entry.kind!=0)continue; // shared side panes: one physical state
            auto& pane=measuredPanes.emplace_back();pane.initializeMeasured(entry,++serial);
            if(hasBlades&&entry.kind==0&&entry.side>=0&&entry.side<2){
                const auto id=entry.cab*2+entry.side;
                pane.bindMeasuredWiper(blades[id],ngstockwipers::calibration()[id]);
            }
            auto light=vsg::vec4Value::create(vsg::vec4(.5f,0.f,1.f,0.f));light->properties.dataVariance=vsg::DYNAMIC_DATA;
            measuredLights.push_back(light);
            groups[sharedCab?0:entry.cab]->addChild(pane.geometry(entry.kind?sidePipe:frontPipe,light));
        }
        if(measuredPanes.empty())return false;
        for(auto& group:groups)cabVisibility->addChild(false,group);
        wrapper->addChild(cabVisibility);return true;
    }
    bool setup(vsg::ref_ptr<vsg::Node> node,vsg::ref_ptr<vsg::Group> wrapper,int requestedQuality,PipelineCache* cache=nullptr){
        FindBlades visitor;node->accept(visitor);
        hasBlades=std::all_of(visitor.blades.begin(),visitor.blades.end(),[](const auto& b){return bool(b);});
        quality=std::clamp(requestedQuality,0,3);
        // Switch masks default OFF during rendering, but VSG CompileTraversal and
        // CollectResourceRequirements set overrideMask=MASK_ALL and compile both.
        // This avoids drawing dry, unvisited locomotives and the inactive cab.
        cabVisibility=vsg::Switch::create();
        for(auto& light:paneLights){
            light=vsg::vec4Value::create(vsg::vec4(0.5f,0.0f,1.0f,0.0f));
            light->properties.dataVariance=vsg::DYNAMIC_DATA;
        }
        PipelineBundle localFront,localSide;
        auto& frontPipe=cache?cache->front:localFront;
        auto& sidePipe=cache?cache->side:localSide;
        for(int c=0;c<2;c++){
            auto group=vsg::Group::create();
            for(int s=0;s<2;s++){
                const int base=c*6+s*3;
                panes[base].initialize(c,s,visitor.blades[c*2+s]);
                group->addChild(panes[base].geometry(frontPipe,paneLights[base]));
                for(int w=1;w<=2;w++){
                    panes[base+w].initialize(c,s,{},w);
                    group->addChild(panes[base+w].geometry(sidePipe,paneLights[base+w]));
                }
            }
            cabVisibility->addChild(false,group);
        }
        wrapper->addChild(cabVisibility);
        return true;
    }
    void tick(int cab,float dt,float rain,bool wipers,float cabinSpeedMps=0.0f,const std::vector<float>& exposure={},float sceneLight=0.6f,int season=0,float snow=0.0f,float leafExposure=0.0f,float temperature=0.0f,float solarAltitudeDeg=15.0f,const ngrainlight::Set* actualGlassSources=nullptr,const vsg::dmat4& glassModelView={},float actualSkyAmbient=0.01f,float snowRateMmH=-1.0f,float driftingSnow=0.0f,float windAlongCabMps=0.0f,float windAcrossCabMps=0.0f,float actualWeatherFlash=0.0f,bool temFrontWipers=false,bool temRearWipers=false,std::array<bool,2> tepHeat={}){
        if(cab<0||cab>1)return;
        sceneLight=ngrainlight::finite(sceneLight)?std::clamp(sceneLight,0.06f,1.0f):0.06f;
        const float daylight=winterDaylightFactor(solarAltitudeDeg);
        const float skyReflection=winterSkyReflection(actualSkyAmbient);
        const float flashReflection=ngrainlight::finite(actualWeatherFlash)?0.23f*std::clamp(actualWeatherFlash,0.0f,1.0f):0.0f;
        select();
        if(visibleCab!=cab)for(int i=0;i<6;i++)panes[cab*6+i].drawCarry=1.0f;
        // Move smoothly over ~80 degrees, then return. When switched off, finish and park.
        dt=std::clamp(dt,0.0f,0.12f);
        constexpr double pi=3.14159265358979;
        constexpr double period=2.2;
        // TEM15 independent banks; other models retain active-cab behavior.
        const bool independent=independentTemWipers();
        for(int bank=0;bank<2;++bank){
            const bool enabled=independent?(bank==0?temFrontWipers:temRearWipers):(bank==cab&&wipers);
            if(enabled||phase[bank]>0.0){
                phase[bank]+=dt;
                if(phase[bank]>=period)phase[bank]=enabled?std::fmod(phase[bank],period):0.0;
            }
        }
        const float speed=checkedCabSpeed(cabinSpeedMps);
        rain=std::clamp(rain,0.0f,1.0f);
        season=std::clamp(season,0,4);snow=std::clamp(snow,0.0f,1.0f);leafExposure=std::clamp(leafExposure,0.0f,1.0f);
        temperature=checkedCabSpeed(temperature);
        if(supportsTepGlassHeat())tepGlassThermal.step(tepHeat,dt);
        if(!measuredPanes.empty()){
            for(size_t index=0;index<measuredPanes.size();++index){
                auto& pane=measuredPanes[index];const bool active=sharedCab||pane.cab==cab;
                if(visibleCab!=cab&&active)pane.drawCarry=1.0f;
                const int shelterCab=sharedCab?cab:pane.cab;
                const float shelter=(shelterCab<int(exposure.size())?std::clamp(exposure[shelterCab],0.f,1.f):1.f);
                const float sign=pane.cab==cab?1.f:-1.f;
                const double angle=pane.measuredWiper?pane.measuredMaxAngle*(0.5-0.5*std::cos(2*pi*phase[pane.cab]/period)):0.0;
                const bool heatedFront=supportsTepGlassHeat()&&!pane.sideWindow&&season==4;
                const float paneTemp=heatedFront?tepGlassThermal.glassTemp(pane.cab,temperature):temperature;
                const float melt=heatedFront?tepGlassThermal.meltWater(paneTemp,snow*shelter,pane.snowCoverage()):0.f;
                pane.step(dt,std::max(rain*shelter,melt),quality,angle,speed*sign,active,season,snow*shelter,leafExposure*shelter,paneTemp,glassSnowRateMmH(snow,snowRateMmH)*shelter,driftingSnow*shelter,windAlongCabMps*sign,windAcrossCabMps*sign);
                if(active){auto& light=measuredLights[index];const float winterGlass=(season==4||pane.snowMass>0.005f||pane.frost>0.006f||pane.edgeCondensation>0.006f)?1.0f:0.0f;
                    const float local=daylight<.999f?winterPaneLight(actualGlassSources,glassModelView,pane.glassCenter()):0.f;
                    const float reflection=daylight<.999f?std::min(1.f,skyReflection+local*.56f+(winterGlass<.5f?flashReflection:0.f)):0.f;
                    const auto value=pane.stabilizeWinterLight(vsg::vec4(sceneLight,winterGlass,daylight,reflection),dt);const auto old=light->value();
                    if(std::abs(old.x-value.x)>.015f||old.y!=value.y||std::abs(old.z-value.z)>.005f||std::abs(old.w-value.w)>.005f){light->set(value);light->dirty();}
                }
            }
            showCab(hasVisible(cab)?cab:-1);return;
        }
        // Distinct rain impact for each cab. Under a bridge the covered cabin stops
        // receiving new water but existing drops flow and dry; open cab stays wet.
        for(int c=0;c<2;c++){
            const bool active=(c==cab);
            const float targetSpeed=active?speed:-speed;
            smoothedSpeed[c]+=(targetSpeed-smoothedSpeed[c])*(1.0f-std::exp(-dt/0.55f));
            const float shelter=(c<int(exposure.size())?std::clamp(exposure[c],0.0f,1.0f):1.0f);
            const double angle=-1.42*(0.5-0.5*std::cos(2*pi*phase[c]/period));
            for(int side=0;side<2;side++)for(int kind=0;kind<3;kind++){
                const int index=c*6+side*3+kind;
                auto& pane=panes[index];
                pane.step(dt,rain*shelter,quality,kind?0.0:angle,smoothedSpeed[c],active,season,snow*shelter,leafExposure*shelter,temperature,glassSnowRateMmH(snow,snowRateMmH)*shelter,driftingSnow*shelter,active?windAlongCabMps:-windAlongCabMps,active?windAcrossCabMps:-windAcrossCabMps);
                if(active&&paneLights[index]){
                    // Also shade residual snow/ice correctly during a season switch.
                    const float winterGlass=(season==4||pane.snowMass>0.005f||pane.frost>0.006f||pane.edgeCondensation>0.006f)?1.0f:0.0f;
                    const float local=(daylight<0.999f)?winterPaneLight(actualGlassSources,glassModelView,pane.glassCenter()):0.0f;
                    auto old=paneLights[index]->value();
                    const float reflection=(daylight<0.999f)?std::min(1.0f,skyReflection+local*0.56f+(winterGlass<0.5f?flashReflection:0.0f)):0.0f;
                    const auto value=pane.stabilizeWinterLight(vsg::vec4(sceneLight,winterGlass,daylight,reflection),dt);
                    if(std::abs(old.x-value.x)>0.015f||old.y!=value.y||std::abs(old.z-value.z)>0.005f||std::abs(old.w-value.w)>0.005f){
                        paneLights[index]->set(value);paneLights[index]->dirty();
                    }
                }
            }
        }
        showCab(hasVisible(cab)?cab:-1);
    }
};
inline vsg::ref_ptr<vsg::Node> install(vsg::ref_ptr<vsg::Node> node,int quality,const std::string& path="/vl60k-1737/vl60k-cabview.gltf",PipelineCache* cache=nullptr) {
    auto wrapper=vsg::Group::create();wrapper->addChild(node);
    auto rain=Rain::create();
    std::unique_lock<std::mutex> cacheLock;
    if(cache)cacheLock=std::unique_lock<std::mutex>(cache->mutex);
    if(!(legacyGlass(path)?rain->setup(node,wrapper,quality,cache):rain->setupMeasured(wrapper,quality,path,cache)))return node;
    wrapper->setObject(objectKey,rain);
    return wrapper;
}
}



