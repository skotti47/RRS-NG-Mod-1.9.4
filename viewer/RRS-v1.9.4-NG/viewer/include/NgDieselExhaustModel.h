#pragma once
#include "NgWeatherAudioMix.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace ngdiesel {
// Exact stock configurations with geometry measured from the installed GLTF
// and KTX2. RRS vehicle coordinates = (GLTF x, -GLTF z, GLTF y).
enum class Model { None, Tem15, Tep70 };
struct Outlet {float x,y,z,radius;};
struct Profile {
    Model model=Model::None;
    int maxNotch=0;
    std::array<Outlet,4> outlets{};
    int count=0;
};
inline Profile profile(std::string dir,std::string file) {
    auto lower=[](std::string& s){for(char& c:s)if(c>='A'&&c<='Z')c=char(c+('a'-'A'));};
    lower(dir);lower(file);
    if(dir=="tem15"&&(file=="tem15-010.xml"||file=="tem15-011.xml"||file=="tem15-010"||file=="tem15-011"))
        return {Model::Tem15,8,{{{.09f,2.36f,4.52f,.22f},{},{},{}}},1};
    if(dir=="tep70"&&(file=="tep70-0132.xml"||file=="tep70-0132"))
        return {Model::Tep70,15,{{{.574f,.413f,5.035f,.17f},{-.574f,.413f,5.035f,.17f},
                                  {.574f,-.554f,5.035f,.17f},{-.574f,-.554f,5.035f,.17f}}},4};
    // RA3 and unverified custom models: no fabricated roof outlet.
    return {};
}
struct Sample {
    bool valid=false,running=false,starter=false,loadValid=false;
    float notch=0.f,load=0.f;
    bool idlePitchValid=false;float idlePitch=0.f;
};
inline bool read(const std::vector<float>& analog,std::size_t id,float& value) {
    if(id>=analog.size()||!ngweather::finiteFloat(analog[id]))return false;
    value=analog[id];return true;
}
inline bool bounded(float v,float lo,float hi){return ngweather::finiteFloat(v)&&v>=lo&&v<=hi;}
inline float soundVolume(const std::vector<float>& analog,std::size_t id,bool& valid){
    float raw=0;valid=read(analog,id,raw)&&std::abs(raw)<900.f;
    if(!valid||!ngweather::criticalSoundActive(raw))return 0.f;
    sound_state_t x;x.soundFromSignal(raw);return x.volume;
}
// Proven mapping from each model's sounds.xml:
// x0.wav = idle, x1..8/15.wav = running engine position; starter.wav = 362.
// For smoke use the actual generator gauge signal, not keyboard/visual controller position.
inline Sample sample(Profile p,const std::vector<float>& analog) {
    Sample s;if(p.model==Model::None)return s;
    bool ok=false;
    s.starter=soundVolume(analog,362,ok)>0.025f;
    if(!ok)return s;
    float sum=0.f,weighted=0.f;
    for(int n=0;n<=p.maxNotch;++n){
        float v=soundVolume(analog,316+std::size_t(n),ok);
        if(!ok)return {};
        if(v>0.015f){sum+=v;weighted+=v*float(n)/float(p.maxNotch);}
    }
        s.valid=true;s.running=sum>0.035f;s.notch=s.running?std::clamp(weighted/sum,0.f,1.f):0.f;
    // The stock models expose actual engine idle sound pitch but not shaft RPM.
    // Live TEM15 start showed raw316 649.432 -> 677.774 (pitch .49 -> .77).
    // Only use the running x0 loop as observed acoustic stabilization evidence;
    // never claim this proxy is calibrated RPM.
    float idleRaw=0.f;
    if(read(analog,316,idleRaw)&&idleRaw>0.f&&idleRaw<900.f&&ngweather::criticalSoundActive(idleRaw)){
        sound_state_t x;x.soundFromSignal(idleRaw);
        if(x.volume>.035f&&bounded(x.pitch,.5f,2.f)){s.idlePitchValid=true;s.idlePitch=x.pitch;}
    }
    if(p.model==Model::Tem15){
        // Cab1_strelka_main_generator_{voltage,current}.xml: 50,51, both
        // normalized 0..1. This is a relative generator load proxy, not kW.
        float v,i;
        s.loadValid=read(analog,50,v)&&read(analog,51,i)&&bounded(v,0.f,1.05f)&&bounded(i,0.f,1.05f);
        if(s.loadValid)s.load=std::clamp(v,0.f,1.f)*std::clamp(i,0.f,1.f);
    }else{
        // Cab1/2_strelka_gen_current.xml: 37/137; zero near .5, positive
        // at >.5. Do not treat reverse/braking current as positive load.
        float a=0,b=0;bool av=read(analog,37,a)&&bounded(a,0.f,1.05f);
        bool bv=read(analog,137,b)&&bounded(b,0.f,1.05f);
        s.loadValid=av||bv;
        if(s.loadValid)s.load=std::max(av?std::clamp((a-.50f)*2.f,0.f,1.f):0.f,
                                      bv?std::clamp((b-.50f)*2.f,0.f,1.f):0.f);
    }
    return s;
}
struct Response {
    bool confirmedStart=false,loadRise=false,highLoadEmber=false,hotGlow=false;
    float sparkRate=0.f,smokeRate=0.f,startupBurst=0.f;
};
struct State {
    bool present=false,running=false,loadKnown=false;
    float starterMemory=0,baseLoad=0,startTime=0,smokeTime=0,cooldown=0;
    float smokeCarry=0,sparkCarry=0;
    bool startActive=false,pitchSeen=false,highArmed=false;
    float stablePitchTime=0,lastPitch=0,highDwell=0,highCooldown=0,glowCooldown=0,startAge=0;
    unsigned nextOutlet=0;
    void reset(){*this=State{};}
    Response step(const Sample& s,float dt,float sunAltitude) {
        Response result;
        dt=std::clamp(dt,0.f,.25f);
        if(!s.valid){reset();return result;}
        if(!present){
            present=true;running=s.running;loadKnown=s.loadValid;baseLoad=s.load;
            if(s.starter&&!s.running)starterMemory=12.f;
            return result; // no effect upon connecting to a running locomotive
        }
        starterMemory=std::max(0.f,starterMemory-dt);
        highCooldown=std::max(0.f,highCooldown-dt);glowCooldown=std::max(0.f,glowCooldown-dt);
        if(s.starter&&!s.running)starterMemory=12.f;
        startTime=std::max(0.f,startTime-dt);if(startActive)startAge+=dt;
        smokeTime=std::max(0.f,smokeTime-dt);
        cooldown=std::max(0.f,cooldown-dt);
        if(!s.running){
            running=false;loadKnown=s.loadValid;baseLoad=s.load;
            startTime=smokeTime=0;smokeCarry=sparkCarry=0;startActive=false;pitchSeen=false;stablePitchTime=0;highArmed=false;highDwell=0;
            return result;
        }
        if(!running&&starterMemory>0.f){
            // Short visual ignition burst only after starter + engine running
            // confirmed by the game. A spinning starter alone emits no sparks.
            startTime=s.idlePitchValid?3.0f:.42f;startActive=true;pitchSeen=s.idlePitchValid;lastPitch=s.idlePitch;stablePitchTime=0;
            startAge=0.f;sparkCarry=0.f; // burst is a one-frame response, not a queued particle
            smokeTime=1.8f;cooldown=2.3f;
            starterMemory=0;result.confirmedStart=true;
        }
        if(s.loadValid){
            if(loadKnown&&running&&cooldown<=0.f&&s.notch>.035f&&s.load>.075f&&s.load-baseLoad>.075f){
                smokeTime=1.9f;cooldown=2.35f;result.loadRise=true;
            }
            baseLoad=loadKnown?baseLoad+(s.load-baseLoad)*std::min(dt*.8f,1.f):s.load;
            loadKnown=true;
        }else loadKnown=false;
        // Stop startup embers as soon as the observed running idle-loop pitch
        // stabilizes for 0.55 s, starter is off, or engine leaves idle.
        // Bound to 3 s even for unsteady/invalid telemetry. With no pitch on
        // actual ignition only short initial burst, no extended guess.
        if(startActive){
            if(s.idlePitchValid){
                if(!pitchSeen){pitchSeen=true;lastPitch=s.idlePitch;stablePitchTime=0;}
                else{
                    if(std::abs(s.idlePitch-lastPitch)<=.021f)stablePitchTime+=dt;
                    else{lastPitch=s.idlePitch;stablePitchTime=0.f;}
                }
            }else if(pitchSeen){startTime=0;}
            if(startTime<=0.f||s.notch>.035f||(pitchSeen&&!s.starter&&stablePitchTime>=.55f)){
                startActive=false;sparkCarry=0;
            }
        }
        // Separate event on real entry into high load; never pulse just
        // because a locomotive has been at high load for a long time.
        const bool high=s.loadValid&&s.notch>=.76f&&s.load>=.72f;
        const bool low=s.loadValid&&(s.notch<.66f||s.load<.60f);
        if(low&&!startActive&&!s.starter){highArmed=true;highDwell=0;}
        else if(!high){highDwell=0;if(!s.loadValid)highArmed=false;}
        if(high&&highArmed&&!startActive&&!s.starter){
            highDwell+=dt;
            if(highDwell>=.8f){
                highArmed=false;highDwell=0;
                if(highCooldown<=0.f){
                    result.highLoadEmber=true;highCooldown=35.f;
                    if(glowCooldown<=0.f&&s.notch>=.90f&&s.load>=.86f&&sunAltitude<2.f){
                        result.hotGlow=true;glowCooldown=90.f;
                    }
                }
            }
        }
        running=true;
        // Grey transient exhaust: no persistent dark smoke or fault/fire
        // illusion without dedicated telemetry. Daytime startup smoke still visible.
        if(smokeTime>0.f)result.smokeRate=3.0f+17.0f*std::clamp(smokeTime/1.9f,0.f,1.f);
        // Very sparse light-grey exhaust under confirmed sustained high engine notch and load.
        // Never inferred merely from throttle; no dark smoke or flame.
        if(s.loadValid&&s.notch>.55f&&s.load>.55f)
            result.smokeRate=std::max(result.smokeRate,1.3f+2.f*std::clamp((s.load-.55f)/.45f,0.f,1.f));
        // Brief incandescent soot particles at night; no continuous flame.
        if(sunAltitude>=2.f)sparkCarry=0.f;
        if(startActive&&startTime>0.f&&sunAltitude<2.f){
            const float night=std::clamp((2.f-sunAltitude)/6.f,.12f,1.f);
            // Dense first puff, then rapidly decaying embers until idle pitch stabilizes.
            result.startupBurst=result.confirmedStart?12.f*night:0.f;
            result.sparkRate=(4.f+26.f*std::exp(-2.2f*startAge))*night;
        }
        return result;
    }
};
}
