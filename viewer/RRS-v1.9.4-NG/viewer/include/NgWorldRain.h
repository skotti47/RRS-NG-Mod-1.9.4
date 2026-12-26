#pragma once
#include <vsg/all.h>
#include <algorithm>
#include <cmath>
#include <array>
#include <cstdint>
#include "NgRainLights.h"
#include "Logger.h"
#include "NgSnowOcclusion.h"
#include "NgWind.h"
#include "NgLeafSources.h"

// Outdoor precipitation: a spatial lattice of actual world-space rain streaks,
// drawn in one instanced, depth-tested pass. No CPU particle updates or per-model
// material processing. Every lattice cell uses a stable seed from world coordinates.
class NgWorldRain {
    vsg::ref_ptr<vsg::Switch> enabled;
    vsg::ref_ptr<vsg::MatrixTransform> anchor;
    vsg::ref_ptr<vsg::vec4Array> data;
    vsg::ref_ptr<vsg::Draw> particleDraw;
    bool on=false, denseSnowBudget=false;
    int quality=2; bool leavesLayer=false;
    vsg::dmat4 previousView;
    bool hadView=false;
    int lastPointCount=-1,lastSpotCount=-1;
    float glassLighting=0.5f;
    ngrainlight::Set glassSources{};
    ngsnow::VehicleBlockers snowVehicles;
public:
    explicit NgWorldRain(int q,bool leaves=false):quality(std::clamp(q,0,3)),leavesLayer(leaves){
        enabled=vsg::Switch::create();
        anchor=vsg::MatrixTransform::create();
        vsg::Data::Properties props;props.dataVariance=vsg::DYNAMIC_DATA;
        data=vsg::vec4Array::create(49+256+32+256+4,vsg::vec4(0,0,0,0),props);
        static const std::string vs=R"glsl(#version 450
layout(push_constant) uniform Push { mat4 projection; mat4 modelview; } pc;
layout(set=0,binding=0) uniform RainData {vec4 timing; vec4 grid; vec4 viewport; vec4 lightState; vec4 source[24]; vec4 motion; vec4 snowMeta; vec4 snowHeights[256]; vec4 snowBoxes[32]; vec4 groundHeights[256]; vec4 snowWind; vec4 cameraLocal; vec4 leafMeta; vec4 leafSource[16]; vec4 leafHeight[4];} r;
layout(location=0) out vec2 uv;
layout(location=1) out float opacity;
layout(location=2) out vec3 tint;
layout(location=3) flat out int particleMode;
layout(location=4) flat out vec2 snowSeed;
layout(location=5) out vec3 particleWorld;
const vec2 corners[6]=vec2[](vec2(0,-1),vec2(1,-1),vec2(1,1),vec2(0,-1),vec2(1,1),vec2(0,1));
float rand01(uint x){
    x^=x>>16; x*=0x7feb352du; x^=x>>15; x*=0x846ca68bu; x^=x>>16;
    return float(x&0x00ffffffu)/16777216.0;
}
void main(){
    const int NX=15;
    int n=int(r.viewport.z);
    int which=gl_InstanceIndex % n;
    int cell=gl_InstanceIndex/n;
    ivec2 xy=ivec2(cell % NX,cell/NX)-ivec2(NX/2);
    int mode=int(r.lightState.z+0.5);particleMode=mode;
    // Keep dense storm detail where it is visible: a near world-space
    // lattice shares the same total particle budget with the far lattice.
    // Three nested, world-seeded lattices. The small, vertically stratified
    // foreground volume supplies rain/snow on the short rays toward the ground.
    // The total per-cell budget is bounded; Low retains exactly 8/10.
    int closeCount=max(1,n/3),midCount=max(1,n/4);
    bool closeLattice=mode!=2&&which<closeCount;
    bool midLattice=mode!=2&&which>=closeCount&&which<closeCount+midCount;
    bool nearLattice=closeLattice||midLattice;
    float rainHeavy=mode==0?smoothstep(.30,.95,r.timing.y):0.0;
    float cellSize=closeLattice?1.0:midLattice?2.0:4.0;
    ivec2 offsetCell=ivec2(floor(r.cameraLocal.xy/cellSize));
    xy+=offsetCell;
    vec2 gridCentre=(vec2(offsetCell)+.5)*cellSize;
    ivec2 globalCell=ivec2(r.grid.xy)*(closeLattice?4:midLattice?2:1)+xy;
    uint seed=uint(globalCell.x)*747796405u^uint(globalCell.y)*2891336453u^uint(which)*277803737u;
    if(mode==2){
        vec3 absoluteSource=r.leafSource[cell].xyz+vec3(r.grid.xy*4.0,r.grid.z);
        ivec3 quant=ivec3(floor(absoluteSource*8.0));
        seed=uint(quant.x)*747796405u^uint(quant.y)*2891336453u^uint(quant.z)*31219373u^uint(which)*277803737u;
    }
    float h0=rand01(seed+11u),h1=rand01(seed+29u),h2=rand01(seed+51u);
    float h3=rand01(seed+71u),h4=rand01(seed+97u),h5=rand01(seed+131u);
    // Launch from real 4-m cells around the eye, but keep the world seed stable
    // as the camera travels. Vertical phase based on global altitude, not camera.
    snowSeed=vec2(h0,h4);
    float denseSnow=mode==1?smoothstep(.42,.95,r.timing.y):0.0;
    float blizzard=mode==1?smoothstep(0.6,1.2,r.grid.w)*denseSnow:0.0;
    float fall=mode==0?mix(6.0,10.5,h2):mode==1?mix(0.7,2.4,h2):mix(0.6,1.8,h2);
    float verticalSpan=closeLattice?12.0:midLattice?24.0:36.0;
    // Preserve the world phase while shifting the vertical window downward
    // for exterior viewpoints high above verified terrain.
    float down=closeLattice?6.0:midLattice?8.0:12.0;
    if(r.cameraLocal.w<0.5){
        float depth=r.snowMeta.w;

        down=clamp(max(closeLattice?7.0:midLattice?12.0:20.0,depth+2.0),closeLattice?6.0:midLattice?8.0:12.0,closeLattice?10.0:midLattice?18.0:28.0);
    }
    if(closeLattice)fall=mode==0?8.5:mix(1.05,1.8,blizzard);
    float seedPhase=closeLattice?(float(which)+mix(.12,.88,h3))/float(closeCount):h3;
    float phase=fract(seedPhase-(r.timing.x*fall+r.grid.z-down)/verticalSpan);
    float height=phase*verticalSpan-down;
    vec2 slope=mode==0?vec2(0.13,0.060)*r.grid.w:vec2(0.26,0.11)*r.grid.w;
    vec2 flutter=mode==0?vec2(0):vec2(sin(r.timing.x*1.6+h0*20.0),cos(r.timing.x*1.2+h1*40.0))*mix(.08,.30,h4);
    vec2 lateral=vec2(xy)*cellSize+vec2(h0,h1)*cellSize;
    if(mode==1){
        // Advection uses the shared world-space horizontal wind and its integral.
        // Gravity is still encoded exclusively by the decreasing vertical phase.
        // Shared folded displacement must remain unscaled; individual flutter varies.
        flutter*=mix(1.0,2.0,blizzard);
        float halfGrid=closeLattice?7.5:midLattice?15.0:30.0;
        lateral=gridCentre+mod(lateral-gridCentre+r.snowWind.zw+flutter+vec2(halfGrid),2.0*halfGrid)-vec2(halfGrid);
    } else lateral-=slope*height-flutter;
    vec3 drop=vec3(lateral,height);
    if(mode==2){
        // Emit only from a real measured deciduous canopy. A bounded airborne
        // trip then follows actual horizontal wind; never spawn in open sky.
        vec4 crown=r.leafSource[cell];
        // Real canopy-to-base height: tall forest leaves fall down to the
        // tracks, not vanish after a fixed 4-7 s high in the treetop.
        float rise=clamp(r.leafHeight[cell/4][cell%4],1.9,34.2);
        float fallSpeed=mix(.85,1.65,h4);
        float life=rise/fallSpeed;
        phase=fract(h3+r.timing.x/life);
        float age=phase*life,angle=h0*6.2831853;
        vec2 radial=vec2(cos(angle),sin(angle))*sqrt(h1)*crown.w;
        vec2 drift=r.leafMeta.yz*age*.45;
        float driftLen=length(drift);if(driftLen>18.0)drift*=18.0/driftLen;
        drop=crown.xyz+vec3(radial+drift+flutter,-age*fallSpeed);
    }
    particleWorld=drop;
    float len=mode==0?mix(mix(.14,.30,h2),mix(.18,.40,h2),rainHeavy):mode==1?mix(mix(.018,.069,h2),mix(.034,.115,h2),denseSnow):mix(.035,.090,h2);
    // Apparent displacement during a short visual exposure follows the
    // flake velocity relative to a moving cab. Forward travel naturally
    // produces radial snow streaks, longer close to the glass.
    float shutter=mode==1?mix(.012,.032,blizzard):mode==0?mix(.007,.012,rainHeavy):0.0;
    vec3 tail=drop+vec3(-slope*len,len)+r.motion.xyz*shutter;
    if(mode==2){
        float spin=r.timing.x*mix(1.0,2.4,h2)+h0*6.2831853;
        tail=drop+normalize(vec3(cos(spin),sin(spin),.35+.5*sin(spin*.77)))*len;
    }
    if(mode==1){
        vec2 flutterVelocity=vec2(1.6*cos(r.timing.x*1.6+h0*20.0),-1.2*sin(r.timing.x*1.2+h1*40.0))*mix(.08,.30,h4)*mix(1.0,2.0,blizzard);
        vec2 airVelocity=r.snowWind.xy+flutterVelocity;
        // Tail points opposite the relative horizontal motion. The actual world
        // particle always falls, and its tail remains above it before ground clipping.
        tail=drop+vec3((r.motion.xy-airVelocity)*shutter,len+clamp(r.motion.z*shutter,-len*.75,len*.75));
    }
    vec4 eye=pc.modelview*vec4(drop,1.0), eyeTail=pc.modelview*vec4(tail,1.0);
    vec4 p0=pc.projection*eye, p1=pc.projection*eyeTail;
    float dist=length(eye.xyz);
    // Shelter clips individual particles in their actual world cells below.
    // Do not suppress a whole 7-12 m sphere of open air around a cab at a station.
    float near=mode==2?1.0:r.cameraLocal.w<0.5?.65:mix(mode==0?3.2:4.5,2.1,r.timing.z);
    float visible=smoothstep(near,near+(mode==2?1.4:r.cameraLocal.w<0.5?1.45:mode==0?mix(2.6,1.8,rainHeavy):mix(2.4,1.8,denseSnow)),dist)*(1.0-smoothstep(mode==2?33.0:31.0,mode==2?47.0:43.0,dist));
    visible*=smoothstep(0.015,0.08,phase)*(1.0-smoothstep(0.92,0.985,phase));
    if(mode!=2){
        float edge=max(abs(lateral.x-r.cameraLocal.x),abs(lateral.y-r.cameraLocal.y));
        visible*=1.0-smoothstep(closeLattice?5.8:midLattice?11.0:27.0,closeLattice?7.5:midLattice?15.0:30.0,edge);
    }
    float activation=1.0-smoothstep(r.timing.y-.025,r.timing.y+.025,h5);
    if(p0.w<=0.05||p1.w<=0.05||visible*activation<0.001){
        opacity=0; tint=vec3(0);uv=vec2(0);gl_Position=vec4(0,0,0,1);return;
    }
    float obstruction=1.0;
    { // All outdoor particles use the same verified local collision proxies.
        // Both endpoints outside the same enlarged clip plane cannot make a visible particle.
        if((p0.x < -1.1*p0.w && p1.x < -1.1*p1.w)||(p0.x > 1.1*p0.w && p1.x > 1.1*p1.w)||
           (p0.y < -1.1*p0.w && p1.y < -1.1*p1.w)||(p0.y > 1.1*p0.w && p1.y > 1.1*p1.w)){
            opacity=0; tint=vec3(0);uv=vec2(0);gl_Position=vec4(0,0,0,1);return;
        }
        // Exact conservative upper envelope of real terrain triangles.
        if(r.snowMeta.z>0.5){
            ivec2 c=ivec2(floor((drop.xy+vec2(32.0))/2.0));
            if(c.x>=0&&c.x<32&&c.y>=0&&c.y<32){
                int idx=c.y*32+c.x;float floorZ=r.groundHeights[idx/4][idx%4];
                if(floorZ>-900.0&&drop.z<=floorZ&&tail.z<=floorZ&&all(equal(c,ivec2(floor((tail.xy+vec2(32.0))/2.0))))){opacity=0;tint=vec3(0);uv=vec2(0);gl_Position=vec4(0,0,0,1);return;}
            }
        }
        // Only a handful of nearest, measured, interior vehicle boxes.
        // Screen depth continues to handle all other surfaces/geometry.
        for(int i=0;i<int(r.snowMeta.y)&&i<8&&obstruction>0.001;++i){
            vec3 delta=drop-r.snowBoxes[i*4].xyz;
            vec4 right=r.snowBoxes[i*4+1],forward=r.snowBoxes[i*4+2],up=r.snowBoxes[i*4+3];
            if(abs(dot(delta,right.xyz))<right.w&&abs(dot(delta,forward.xyz))<forward.w&&
                dot(delta,up.xyz)<up.w&&dot(delta,up.xyz)>-up.w-0.8){
                vec3 endDelta=tail-r.snowBoxes[i*4].xyz;
                if(abs(dot(endDelta,right.xyz))<right.w&&abs(dot(endDelta,forward.xyz))<forward.w&&dot(endDelta,up.xyz)<up.w&&dot(endDelta,up.xyz)>-up.w-.8){obstruction=0.0;break;}
            }
        }
        if(obstruction<0.001){
            opacity=0; tint=vec3(0);uv=vec2(0);gl_Position=vec4(0,0,0,1);return;
        }
    }
    visible*=obstruction;
    // No self-luminous white particles. Diffuse daylight only gives a faint
    // grey trace; actual nearby RRS point/spot lights brighten the water.
    vec3 incoming=vec3(0);
    int lights=mode==2?min(int(r.viewport.w),4):int(r.viewport.w); // bounded nearby light budget for sparse leaves
    for(int i=0;i<lights && i<8;++i){
        vec4 lc=r.source[3*i],lp=r.source[3*i+1],ld=r.source[3*i+2];
        vec3 delta=eye.xyz-lp.xyz;
        float dist2=max(dot(delta,delta),0.25);
        float cone=1.0;
        if(ld.w>=-1.5){
            float angle=dot(ld.xyz,delta*inversesqrt(dist2));
            cone=smoothstep(ld.w,max(lp.w,ld.w+0.0001),angle);
        }
        // Tiny droplets scatter nearby lamp/headlight illumination with
        // actual intensity and cone. No fabricated lamp illumination.
        incoming+=lc.rgb*(lc.a*cone/dist2);
    }
    float lum=dot(incoming,vec3(.2126,.7152,.0722));
    float glow=1.0-exp(-min(lum*0.4,12.0));
    vec3 litColor=incoming/max(max(incoming.r,incoming.g),max(incoming.b,0.001));
    float heavy=smoothstep(0.35,0.95,r.timing.y);
    float daylight=0.045+0.065*heavy+r.timing.w*(0.25+0.12*heavy)+0.12*r.lightState.x;
    float flash=r.lightState.y;
    opacity=visible*step(h5,r.timing.y)*mix(0.24,0.48,h4)*min(1.0,daylight+0.90*glow+flash*0.42);
    tint=mix(vec3(0.21,0.25,0.29),vec3(0.59,0.62,0.65),r.timing.w);
    tint=mix(tint,vec3(0.72,0.75,0.78)*litColor,glow);
    tint=mix(tint,vec3(0.82,0.85,0.91),flash*0.5);
    if(mode==0){
        // Brightness derives from sky, real lamp scattering or a lightning flash.
        // A storm in darkness must remain dark without light; stronger daylight
        // contrast and coverage reveal the fine, non-emissive grey water streaks.
        float sky=clamp(r.timing.w*(.70+.30*rainHeavy)+.09*r.lightState.x,0.0,1.0);
        float light=clamp(.035+sky+.90*glow+flash*.52,0.0,1.0);
        opacity=visible*activation*mix(mix(.26,.46,h4),mix(.36,.60,h4),rainHeavy)*light;
        tint=mix(vec3(.16,.19,.23),vec3(.58,.62,.65),r.timing.w);
        tint=mix(tint,vec3(.76,.80,.85)*litColor,glow);
        tint=mix(tint,vec3(.78,.83,.88),flash*.5);
    }
    if(mode==1){tint=mix(vec3(.18,.23,.30),vec3(.83,.87,.91),r.timing.w);tint=mix(tint,vec3(.94,.95,.97)*litColor,glow);opacity=visible*activation*mix(.26+.10*denseSnow,.65+.12*denseSnow,h4)*min(1.0,.08+r.timing.w*(.64+.26*denseSnow)+glow*.85);}
    if(mode==2){
        // Leaves are diffuse matter, not orange self-luminous dots. Preserve
        // daylight albedo/shape/density; unlit night is almost black. Real
        // lamps or the actual lightning pulse may illuminate the albedo.
        vec3 albedo=mix(vec3(.38,.16,.035),vec3(.78,.48,.12),h2);
        float sky=mix(.025,1.0,r.timing.w);
        vec3 local=litColor*glow*.74+vec3(.86,.91,1.0)*flash*.55;
        tint=albedo*(vec3(sky)+(1.0-sky)*clamp(local,vec3(0),vec3(1)));
        opacity=visible*activation*mix(.6,.9,h4);
    }
    vec2 c=corners[gl_VertexIndex];uv=vec2(c.x,c.y);
    // Screen-pixel width prevents excessive thickness near the cab and
    // keeps distant rain readable. Length and occlusion are genuine 3D.
    if(p0.w<=0.05||p1.w<=0.05||opacity<=0.001){
        opacity=0; gl_Position=vec4(0,0,0,1); return;
    }
    vec2 dp=(p1.xy/p1.w-p0.xy/p0.w)*r.viewport.xy;
    vec2 normal=length(dp)>0.001?normalize(vec2(-dp.y,dp.x)):vec2(1,0);
    // The projected width now scales with genuine eye-space distance and the
    // actual camera FOV. A modest subpixel floor keeps the finest far drops
    // readable without making them the same width as close droplets.
    float focalPixels=abs(pc.projection[1][1])*r.viewport.y*.5;
    float metresToPixels=focalPixels/max(-eye.z,1.0);
    float rainHalf=clamp(mix(mix(.0020,.0045,h4),mix(.0028,.0055,h4),rainHeavy)*metresToPixels,mix(.42,.55,rainHeavy),mix(1.45,1.75,rainHeavy));
    float snowHalf=clamp(mix(.0045,.022,h4)*metresToPixels,mix(.42,.58,denseSnow),4.3);
    float leafHalf=clamp(mix(.014,.036,h4)*metresToPixels,.42,6.0);
    float halfWidth=mode==0?rainHalf:mode==1?snowHalf:leafHalf;
    if(mode==0)opacity*=mix(mix(.78,.92,rainHeavy),1.0,smoothstep(.35,1.4,rainHalf));
    if(mode==1)opacity*=mix(mix(.65,.86,denseSnow),1.0,smoothstep(.4,2.0,snowHalf));
    particleWorld=mix(drop,tail,c.x)+transpose(mat3(pc.modelview))*vec3(c.y*normal*halfWidth/max(metresToPixels,.01),0.0);
    vec4 p=mix(p0,p1,c.x);
    p.xy += c.y*normal*halfWidth*2.0/r.viewport.xy*p.w;
    gl_Position=p;
}
)glsl";
        static const std::string fs=R"glsl(#version 450
layout(location=0) in vec2 uv;
layout(location=1) in float opacity;
layout(location=2) in vec3 tint;
layout(location=3) flat in int particleMode;
layout(location=4) flat in vec2 snowSeed;
layout(location=5) in vec3 particleWorld;
layout(set=0,binding=0) uniform RainData {vec4 timing; vec4 grid; vec4 viewport; vec4 lightState; vec4 source[24]; vec4 motion; vec4 snowMeta; vec4 snowHeights[256]; vec4 snowBoxes[32]; vec4 groundHeights[256]; vec4 snowWind; vec4 cameraLocal; vec4 leafMeta; vec4 leafSource[16]; vec4 leafHeight[4];} r;
layout(location=0) out vec4 outColor;
void main(){
    float thin=exp(-uv.y*uv.y*(particleMode==0?2.4:3.5))*(1.0-smoothstep(0.70,1.0,abs(uv.y)));
    float fade=smoothstep(0.0,0.15,uv.x)*(1.0-smoothstep(0.78,1.0,uv.x));
    float a=thin*fade*opacity; float roofVisibility=1.0;
    { // All precipitation uses the same conservative local height/vehicle map.
        // Clip the actual interpolated particle position per fragment,
        // including alpha-blended terrain that does not write scene depth.
        if(r.snowMeta.z>0.5){
            ivec2 c=ivec2(floor((particleWorld.xy+vec2(32.0))/2.0));
            if(c.x>=0&&c.x<32&&c.y>=0&&c.y<32){
                int idx=c.y*32+c.x;float floorZ=r.groundHeights[idx/4][idx%4];
                if(floorZ>-900.0&&particleWorld.z<=floorZ)discard;
            }
        }
        for(int i=0;i<int(r.snowMeta.y)&&i<8;++i){
            vec3 delta=particleWorld-r.snowBoxes[i*4].xyz;
            vec4 right=r.snowBoxes[i*4+1],forward=r.snowBoxes[i*4+2],up=r.snowBoxes[i*4+3];
            if(abs(dot(delta,right.xyz))<right.w&&abs(dot(delta,forward.xyz))<forward.w&&
                dot(delta,up.xyz)<up.w&&dot(delta,up.xyz)>-up.w-0.8)discard;
        }
        if(r.snowMeta.x>0.5){
            ivec2 c=ivec2(floor((particleWorld.xy+vec2(32.0))/2.0));
            if(c.x>=0&&c.x<32&&c.y>=0&&c.y<32){
                int idx=c.y*32+c.x;float roofZ=r.snowHeights[idx/4][idx%4];float below=roofZ-particleWorld.z;
                                float terrainZ=r.groundHeights[idx/4][idx%4];
                bool shelter=r.snowMeta.z>0.5&&terrainZ>-900.0&&roofZ-terrainZ>2.2;
                // Two-dimensional roof support: a narrow portal/wire along
                // one axis cannot blank an entire ground column.
                bool alongX=false,alongY=false;
                if(shelter){
                    if(c.x>0){int k=idx-1;float z=r.snowHeights[k/4][k%4];alongX=alongX||(z>-900.0&&abs(z-roofZ)<1.1);}
                    if(c.x<31){int k=idx+1;float z=r.snowHeights[k/4][k%4];alongX=alongX||(z>-900.0&&abs(z-roofZ)<1.1);}
                    if(c.y>0){int k=idx-32;float z=r.snowHeights[k/4][k%4];alongY=alongY||(z>-900.0&&abs(z-roofZ)<1.1);}
                    if(c.y<31){int k=idx+32;float z=r.snowHeights[k/4][k%4];alongY=alongY||(z>-900.0&&abs(z-roofZ)<1.1);}
                }
                if(shelter&&alongX&&alongY&&below>=-.015&&below<6.0){
                    float open=smoothstep(particleMode==1?4.0:4.5,6.0,max(0.0,below));
                    if(open<.001)discard;roofVisibility=open;
                }
            }
        }
    }
    if(particleMode==1){
        // A soft granular flake with a faint directional motion trail, not
        // a solid geometric oval. Each flake varies its silhouette and centre.
        float y=uv.y + .12*sin(uv.x*8.0+snowSeed.x*6.283185);
        float centre=mix(.28,.50,snowSeed.x);
        vec2 d=vec2((uv.x-centre)*mix(3.2,5.0,snowSeed.y),y*1.55);
        float core=exp(-dot(d,d)*1.35);
        float tip=smoothstep(.02,.17,uv.x)*(1.0-smoothstep(.48,1.0,uv.x));
        float w=exp(-abs(y)*4.0);
        float trail=w*tip*(.24+.20*snowSeed.y);
        float edge=(1.0-smoothstep(.65,1.0,abs(uv.y)))*smoothstep(0.0,.07,uv.x)*(1.0-smoothstep(.90,1.0,uv.x));
        a=min(1.0,core*.95+trail)*edge*opacity;
    }else if(particleMode==2){
        vec2 p=vec2((uv.x-.5)*2.0,uv.y);
        float mask=1.0-smoothstep(.75,1.0,abs(p.x)+abs(p.y)*.65);
        mask*=.8+.2*sin(p.y*12.0);a=mask*opacity;
    }
    a*=roofVisibility; if(a<0.0015)discard;
    outColor=vec4(tint,a);
}
)glsl";
        auto stages=vsg::ShaderStages{vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vs),
                                     vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",fs)};
        auto setLayout=vsg::DescriptorSetLayout::create(vsg::DescriptorSetLayoutBindings{{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}});
        auto pipelineLayout=vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{setLayout},vsg::PushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT,0,128}});
        auto descriptor=vsg::DescriptorBuffer::create(data,0,0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        auto set=vsg::DescriptorSet::create(setLayout,vsg::Descriptors{descriptor});
        auto raster=vsg::RasterizationState::create();raster->cullMode=VK_CULL_MODE_NONE;
        auto blend=vsg::ColorBlendState::create();blend->configureAttachments(true);
        auto depth=vsg::DepthStencilState::create();depth->depthWriteEnable=VK_FALSE;depth->depthCompareOp=VK_COMPARE_OP_GREATER_OR_EQUAL;
        auto pipeline=vsg::GraphicsPipeline::create(pipelineLayout,stages,vsg::GraphicsPipelineStates{
            vsg::VertexInputState::create(),vsg::InputAssemblyState::create(),raster,vsg::MultisampleState::create(),blend,depth});
        auto state=vsg::StateGroup::create();state->add(vsg::BindGraphicsPipeline::create(pipeline));state->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS,pipelineLayout,0,set));
        const std::array<uint32_t,4> count=leaves?std::array<uint32_t,4>{0,8,14,20}:std::array<uint32_t,4>{8,20,48,60};
        particleDraw=vsg::Draw::create(6,leaves?0:225*count[quality],0,0);state->addChild(particleDraw);
        // Outdoor precipitation renders after route glTF BLEND surfaces (10), before custom cab coating (12).
        auto depthSorted=vsg::DepthSorted::create(11,vsg::dsphere(0,0,0,70),state);
        anchor->addChild(depthSorted);
        enabled->addChild(false,anchor);
        data->at(2)=vsg::vec4(1920,1080,float(count[quality]),0);
    }
    vsg::ref_ptr<vsg::Node> node()const {return enabled;}
    float glassLightScale()const{return glassLighting;}
    const ngrainlight::Set& glassLightSources()const{return glassSources;}
    const vsg::dmat4& glassLightView()const{return previousView;}
    template<class Vehicles> void prepareSnowVehicles(const Vehicles& vehicles,vsg::dvec3 eye,bool snow){snowVehicles.update(vehicles,eye,quality,snow);}
    size_t snowVehicleBoxCount()const{return snowVehicles.count();}
    void update(vsg::dvec3 eye,float elapsed,float amount,float exposure,float wind,float altitude,float sunIntensity,float flash,
                uint32_t width,uint32_t height,const vsg::vec4Array* actualLights,const vsg::dmat4& currentView,int particleMode=0,vsg::dvec3 cabVelocity=vsg::dvec3{},const ngsnow::HeightMap* snowMap=nullptr,const ngwind::Sample* snowWind=nullptr,bool insideCab=false,const NgWorldRain* sharedBlockers=nullptr,const ngleaf::Sources* leafSources=nullptr){
        // lightData is the renderer's completed previous frame, in its eye space.
        const vsg::dmat4 oldToNew=hadView?currentView*vsg::inverse(previousView):vsg::dmat4{};
        previousView=currentView;hadView=true;
        const float day=std::clamp((altitude+7.0f)/20.0f,0.0f,1.0f);
        const float direct=std::clamp(sunIntensity/5.0f,0.0f,1.0f);
        const bool cameraUnderSnow=snowMap&&snowMap->matches(ngsnow::anchor(eye))&&snowMap->cameraBelow;
        if(leavesLayer){float dusk=std::clamp(altitude/6.0f,0.f,1.f);amount*=dusk*dusk*(3.f-2.f*dusk);if(!leafSources||leafSources->count==0)amount=0.f;}
        bool wet=amount>0.001f&&width>0&&height>0&&!cameraUnderSnow;
        if(wet!=on){on=wet;enabled->setAllChildren(on);}
        if(leavesLayer&&!on)return;
        const auto lights=ngrainlight::compact(actualLights,oldToNew,leavesLayer?(quality==0?2:4):(quality==0?4:8));
        glassSources=lights;
        glassLighting=std::clamp(0.07f+day*0.48f+direct*0.23f+0.53f*ngrainlight::localAt(lights,vsg::vec3(0,0,-1.2f))+flash*0.30f,0.06f,1.0f);
        if(!on)return;
        if(!leavesLayer&&(lights.points!=lastPointCount||lights.spots!=lastSpotCount)){
            LOG_INFO("NG rain illumination: %d active point, %d active spot lights",lights.points,lights.spots);lastPointCount=lights.points;lastSpotCount=lights.spots;
        }
        for(int i=0;i<lights.count;++i){
            data->at(4+3*i)=lights.sources[i].color;
            data->at(5+3*i)=lights.sources[i].position;
            data->at(6+3*i)=lights.sources[i].direction;
        }
        data->at(3)=vsg::vec4(direct,flash,float(std::clamp(particleMode,0,2)),0);
        const double speed=vsg::length(cabVelocity);
        if(!std::isfinite(speed)||speed>100.0)cabVelocity=vsg::dvec3{};
        data->at(28)=vsg::vec4(float(cabVelocity.x),float(cabVelocity.y),float(cabVelocity.z),0);
        float gx=float(std::floor(eye.x/4.0)),gy=float(std::floor(eye.y/4.0));
        double z=std::floor(eye.z/4.0)*4.0;
        const vsg::dvec3 origin(double(gx)*4.0,double(gy)*4.0,z);
        anchor->matrix=vsg::translate(origin);
        const bool snowMode=!leavesLayer&&particleMode==1;
        const auto flow=snowMode?(snowWind?*snowWind:ngwind::sample(elapsed,wind,amount)):ngwind::Sample{};
        data->at(574)=vsg::vec4(flow.vx,flow.vy,flow.dx,flow.dy);
        const bool useGrid=snowMap&&snowMap->matches(origin)&&snowMap->hasRoof;
        const bool useGround=snowMap&&snowMap->matches(origin)&&snowMap->hasGround;
        const auto& vehicleBlockers=sharedBlockers?sharedBlockers->snowVehicles:snowVehicles;
        const size_t numBoxes=vehicleBlockers.count();
        float eyeDepth=float(eye.z-origin.z);
        if(useGround){
            int x=int(std::floor((eye.x-origin.x+32.)/2.)),y=int(std::floor((eye.y-origin.y+32.)/2.));
            if(x>=0&&x<32&&y>=0&&y<32){float floorZ=snowMap->ground[size_t(y*32+x)];if(floorZ>-900.f&&std::isfinite(floorZ))eyeDepth=std::max(eyeDepth,float(eye.z-origin.z)-floorZ);}
        }
        data->at(29)=vsg::vec4(useGrid?1.0f:0.0f,float(numBoxes),useGround?1.0f:0.0f,eyeDepth);
        if(useGround)for(size_t i=0;i<256;++i)data->at(318+i)=vsg::vec4(snowMap->ground[4*i],snowMap->ground[4*i+1],snowMap->ground[4*i+2],snowMap->ground[4*i+3]);
        if(useGrid){
            for(size_t i=0;i<256;++i)data->at(30+i)=vsg::vec4(snowMap->heights[4*i],snowMap->heights[4*i+1],snowMap->heights[4*i+2],snowMap->heights[4*i+3]);
        }
        for(size_t i=0;i<numBoxes;++i){
            const auto& b=vehicleBlockers.box(i);const auto c=b.center-origin;
            auto pack=[](vsg::dvec3 v,double w){return vsg::vec4(float(v.x),float(v.y),float(v.z),float(w));};
            data->at(286+4*i)=pack(c,0);
            data->at(287+4*i)=pack(b.right,b.half.x);
            data->at(288+4*i)=pack(b.forward,b.half.y);
            data->at(289+4*i)=pack(b.up,b.half.z);
        }
        data->at(0)=vsg::vec4(elapsed,std::clamp(amount,0.0f,1.0f),std::clamp(exposure,0.0f,1.0f),day);
        data->at(1)=vsg::vec4(gx,gy,float(z),wind);
        auto localEye=eye-origin;data->at(575)=vsg::vec4(float(localEye.x),float(localEye.y),float(localEye.z),insideCab?1.f:0.f);
        const std::array<uint32_t,4> rainCount{8,16,36,48},snowCount{10,22,54,78},blizzardCount{10,34,104,144},leafCount{0,8,14,20};
        // Heavy calm snow is still heavy. Wind controls motion rather than flake count.
        // Hysteresis prevents repeatedly rebuilding the draw count at intensity boundaries.
        if(!snowMode)denseSnowBudget=false;
        else if(amount>=.75f)denseSnowBudget=true;
        else if(amount<.65f)denseSnowBudget=false;
        const bool strongSnow=snowMode&&denseSnowBudget;
        const uint32_t count=leavesLayer?leafCount[quality]:(particleMode==1?(strongSnow?blizzardCount[quality]:snowCount[quality]):rainCount[quality]);
        if(leavesLayer){
            const auto leafWind=snowWind?*snowWind:ngwind::sample(elapsed,wind,amount);
            const size_t sources=leafSources?std::min(leafSources->count,ngleaf::Sources::Max):0;
            data->at(576)=vsg::vec4(float(sources),leafWind.vx,leafWind.vy,0.f);
            for(size_t i=0;i<sources;++i){const auto& source=leafSources->source[i];auto p=source.centre-origin;data->at(577+i)=vsg::vec4(float(p.x),float(p.y),float(p.z),source.radius);
                data->at(593+i/4)[i%4]=source.height;
            }
            particleDraw->instanceCount=uint32_t(sources)*count;
        }else particleDraw->instanceCount=225*count;
        auto viewport=data->at(2);viewport.x=float(width);viewport.y=float(height);viewport.z=float(count);viewport.w=float(lights.count);data->at(2)=viewport;
        data->dirty();
    }
};
