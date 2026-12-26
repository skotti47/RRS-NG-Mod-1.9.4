#pragma once
#include <algorithm>
#include <cmath>

namespace ngsignalscatter {
inline float smooth(float a,float b,float x){
    const float t=std::clamp((x-a)/(b-a),0.f,1.f);return t*t*(3.f-2.f*t);
}
// Weather is authoritative in synchronized sessions. The decorative haze flag
// is deliberately absent: clear air and slight precipitation make no beam.
inline float weatherMedium(int weather,bool winter,float amount,float thunder){
    if(weather==13)return 1.f;
    float m=0.f;
    if(winter)m=smooth(.58f,.94f,amount);
    else m=smooth(.64f,.96f,amount)*smooth(.34f,.85f,thunder);
    return m>=.035f?m:0.f;
}
// The visible smoke sample must overlap the lens itself, not just exist beside a train.
// Sparks are not smoke. Short local effects only, never a global environmental beam.
inline float smokeOverlap(double distance,float radius,float age,float life,bool spark){
    if(spark||life<=0.f||age<0.f||age>=life||distance<0.||radius<=0.f)return 0.f;
    const float t=1.f-age/life;
    const float overlap=1.f-smooth(.10f,radius+.20f,float(distance));
    return t*t*overlap;
}
inline float localSmokeMedium(float sum){const float m=std::clamp(sum*.60f,0.f,.85f);return m>=.10f?m:0.f;}
}
