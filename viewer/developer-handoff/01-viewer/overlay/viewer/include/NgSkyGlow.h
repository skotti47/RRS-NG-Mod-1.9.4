#pragma once
#include <vsg/all.h>
#include "NgRainLights.h"
#include <array>
#include <algorithm>
#include <cmath>
// Only renderer-provided point lights and steep downward spot lights; excludes horizontal headlight
// sources and checks fixed world positions over repeated samples. It cannot
// identify a model: unusually dispersed stationary vehicle point lights may
// still qualify, and purely emissive scenery without actual lights never does.
namespace ngskyglow {
inline float smooth(float a,float b,float x){const float t=std::clamp((x-a)/(b-a),0.f,1.f);return t*t*(3.f-2.f*t);}
struct Entry {vsg::dvec3 world{};float strength=0.f;int age=0;float elevated=0.f;};
class State {
    std::array<Entry,128> previous{};
    int previousCount=0;
    vsg::dmat4 lastView{};
    bool haveView=false;
    float sampleClock=.5f,target=0.f,value=0.f;
public:
    float update(const vsg::vec4Array* data,const vsg::dmat4& view,float dt,double altitude,bool allowElevatedSingle=false){
        dt=std::clamp(dt,0.f,.25f);sampleClock+=dt;
        if(altitude>=-5.){target=0.f;previousCount=0;sampleClock=.5f;}
        else if(haveView&&sampleClock>=.4f){
            sampleClock=0.f;
            std::array<Entry,128> now{};int used=0;
            if(data&&data->size()>0){
                const auto n=data->at(0);const int a=ngrainlight::count(n.x,128),d=ngrainlight::count(n.y,128),p=ngrainlight::count(n.z,128),sp=ngrainlight::count(n.w,128);
                size_t i=1+size_t(a),len=data->size();bool valid=i<=len;
                for(int k=0;k<d&&valid;++k){if(i+2>=len){valid=false;break;}i+=2;size_t skip=1+size_t(ngrainlight::count(data->at(i).x,128))*8;if(skip>len-i){valid=false;break;}i+=skip;}
                const auto inv=vsg::inverse(lastView);
                const auto eye=inv*vsg::dvec3(0.,0.,0.);
                auto add=[&](vsg::vec4 c,vsg::vec4 pos){
                    if(used>=int(now.size())||!ngrainlight::finite(c)||!ngrainlight::finite(pos)||c.w<=.001f)return;
                    const double dist2=double(pos.x)*pos.x+double(pos.y)*pos.y+double(pos.z)*pos.z;
                    if(!(dist2>7.*7.&&dist2<280.*280.))return;
                    const auto w=inv*vsg::dvec3(pos.x,pos.y,pos.z);
                    for(int j=0;j<used;++j)if(vsg::length2(now[j].world-w)<8.*8.)return;
                    int age=1;for(int j=0;j<previousCount;++j)if(vsg::length2(previous[j].world-w)<.20*.20){age=std::min(previous[j].age+1,8);break;}
                    float luminance=std::clamp(.2126f*c.x+.7152f*c.y+.0722f*c.z,0.f,1.f);
                    float strength=smooth(.001f,.20f,c.w*luminance)*(1.f-smooth(55.f,280.f,float(std::sqrt(dist2))));
                    const float above=float(w.z-eye.z),dist=float(std::sqrt(dist2));
                    // A very bright mast above the cab, never an ordinary train-height lamp.
                    // This deliberately weak single-source fallback is opt-in for cab only.
                    float elevated=0.f;
                    if(allowElevatedSingle&&above>=6.f&&dist<100.f&&c.w*luminance>=10.f)
                        elevated=.12f*smooth(6.f,10.f,above)*(1.f-smooth(45.f,100.f,dist));
                    now[used++]={w,strength,age,elevated};
                };
                for(int k=0;k<p&&valid;++k){if(i+1>=len){valid=false;break;}const auto c=data->at(i++),pos=data->at(i++);add(c,pos);}
                for(int k=0;k<sp&&valid;++k){
                    if(i+3>=len){valid=false;break;}
                    const auto c=data->at(i++),pos=data->at(i++),dir=data->at(i++);
                    const size_t skip=1+size_t(ngrainlight::count(data->at(i).x,128))*8;
                    if(skip>len-i){valid=false;break;}i+=skip;
                    if(!ngrainlight::finite(dir))continue;
                    const auto w=inv*vsg::dvec4(dir.x,dir.y,dir.z,0);
                    const double directionLength=std::sqrt(w.x*w.x+w.y*w.y+w.z*w.z);
                    // Exclude horizontal and shallow locomotive beams in world space.
                    // Mast lights aimed steeply at the ground can supplement point lights.
                    if(directionLength>1e-8&&w.z/directionLength<-.45)add(c,pos);
                }
                if(!valid)used=0;
            }
            int stable=0;float sum=0.f,weakElevated=0.f;double spread=0.;
            for(int j=0;j<used;++j)if(now[j].age>=3&&now[j].strength>.05f){++stable;sum+=now[j].strength;weakElevated=std::max(weakElevated,now[j].elevated);for(int k=0;k<j;++k)if(now[k].age>=3&&now[k].strength>.05f)spread=std::max(spread,vsg::length2(now[j].world-now[k].world));}
            target=stable>=2&&spread>=30.*30.?std::clamp(sum/5.f,0.f,1.f)*(.50f+.50f*smooth(30.f,70.f,float(std::sqrt(spread)))):0.f;
            if(allowElevatedSingle)target=std::max(target,weakElevated);
            previous=now;previousCount=used;
        }
        lastView=view;haveView=true;
        value+=(target-value)*(1.f-std::exp(-dt/3.f));
        return std::clamp(value,0.f,1.f);
    }
};
}