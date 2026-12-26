#pragma once
#include <algorithm>
#include <cmath>
namespace ngarc {
struct ContactConditions {
    bool winter=false;
    float ice=0, snow=0, wet=0, crosswind=0, speed=0, acceleration=0, load=0, geometry=0;
};
inline float unit(float x){return std::clamp(x,0.f,1.f);}
inline float smoothRisk(float a,float b,float x){const float t=unit((x-a)/(b-a));return t*t*(3.f-2.f*t);}
inline float motionRisk(const ContactConditions& c){return .28f+.72f*smoothRisk(.5f,25.f,c.speed);}
inline float windRisk(const ContactConditions& c){return smoothRisk(1.0f,6.0f,c.crosswind);}
inline float accelerationRisk(const ContactConditions& c){return smoothRisk(.14f,.85f,c.acceleration);}
inline float iceRisk(const ContactConditions& c){
    // Accumulation is a game-world proxy, not measured contact-wire ice.
    if(!c.winter)return 0.f;
    const float i=smoothRisk(.18f,.90f,c.ice);
    return unit(i*(.43f+.57f*unit(c.snow))*(.50f+.50f*motionRisk(c))+
                .18f*i*windRisk(c)*motionRisk(c));
}
inline float mechanicalRisk(const ContactConditions& c){
    const float motion=motionRisk(c),load=unit(c.load);
    const float geometry=unit(c.geometry),accel=accelerationRisk(c);
    // Wetness only amplifies existing mechanical evidence. Rain in isolation
    // cannot make a visual arc. Actual change in speed is not an invented keypress.
    const float evidence=std::max(geometry,accel*.72f);
    return unit(evidence*motion*(.48f+.52f*load)*(1.f+.25f*unit(c.wet)+.18f*windRisk(c)));
}
inline float candidateRate(const ContactConditions& c){
    // Bounded rate of candidate contact probes, independent of graphics quality.
    return std::clamp(.30f+3.90f*iceRisk(c)+.80f*motionRisk(c)*unit(c.load)
        +.85f*windRisk(c)*motionRisk(c)+1.4f*accelerationRisk(c),.30f,5.8f);
}
inline bool arcEligible(const ContactConditions& c){
    return iceRisk(c)>=.16f||mechanicalRisk(c)>=.24f;
}
inline float geometryRisk(float verticalOffset,float sideFraction){
    // Verified wire-plane hit relative to the shoe: only a contact-margin proxy.
    return std::max(smoothRisk(.065f,.145f,std::abs(verticalOffset)),
                    smoothRisk(.70f,.98f,std::abs(sideFraction)));
}
}
