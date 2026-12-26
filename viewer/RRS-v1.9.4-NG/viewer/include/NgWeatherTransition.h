#pragma once
#include "NgWeather.h"
#include <algorithm>
#include <cmath>
namespace ngweather {
// Visual transition only: requested server weather remains authoritative.
// A selection is coalesced, then fog/precipitation, clouds and wind converge
// without rebuilding the scene or resetting the active effect every frame.
struct Transition {
    int applied=-1,requested=-1; float stable=0, rain=0,thunder=0,wind=.4f,cloud=0,fog=0;
    static float toward(float a,float b,float step){return a<b?std::min(b,a+step):std::max(b,a-step);}
    static bool windy(int p){return p==4||(p>=10&&p<=12);}
    void update(int request,float desiredRain,float desiredThunder,float desiredWind,float dt){
        dt=std::clamp(dt,0.f,.25f);request=std::clamp(request,0,13);
        desiredRain=std::clamp(desiredRain,0.f,1.f);desiredThunder=std::clamp(desiredThunder,0.f,1.f);
        if(applied<0){applied=requested=request;stable=.6f;rain=desiredRain;thunder=desiredThunder;wind=desiredWind;cloud=float(preset(request).sky);fog=request==13?1.f:0.f;return;}
        if(requested!=request){requested=request;stable=0;}else stable=std::min(stable+dt,1.f);
        const bool switching=stable>=.35f&&applied!=request;
        const bool changeFog=switching&&((applied==13)!=(request==13));
        const bool changeWind=switching&&!changeFog&&(windy(applied)!=windy(request));
        float goalRain=applied==request?desiredRain:preset(applied).rain;
        float goalThunder=applied==request?desiredThunder:preset(applied).thunder;
        float goalFog=applied==13?1.f:0.f;
        if(changeFog){goalRain=0;goalThunder=0;goalFog=0;}
        else if(changeWind){goalRain=std::min(goalRain,.15f);goalThunder=0;}
        if(switching&&(!changeFog|| (rain<=.015f&&fog<=.015f))&&(!changeWind||rain<=.151f)){
            applied=request;goalRain=desiredRain;goalThunder=desiredThunder;goalFog=request==13?1.f:0.f;
        }
        rain=toward(rain,goalRain,dt*(goalRain>rain?.115f:.19f));
        thunder=toward(thunder,goalThunder,dt*.14f);
        fog=toward(fog,goalFog,dt*(goalFog>fog?.13f:.16f));
        wind=toward(wind,applied==request?desiredWind:(preset(applied).fast?1.2f:.4f),dt*.20f);
        cloud=toward(cloud,float(preset(applied).sky),dt*.48f);
    }
};
}