#pragma once
#include "sound-signal.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace ngweather {
// Detect named safety signal from the actual sound configuration, not a keyboard key.
enum class CabSound { Unknown, Quiet, Active };
inline bool criticalSoundName(std::string name) {
    for(char& c:name) {
        if(c>='A'&&c<='Z')c=char(c+('a'-'A'));
        if(c=='\\')c='/';
    }
    const auto slash=name.find_last_of('/');
    if(slash!=std::string::npos)name.erase(0,slash+1);
    for(const char* word:{"epk","svistok","tifon","klub","blok_beep","buzzer","alarm","warning","alsn"})
        if(name.find(word)!=std::string::npos)return true;
    return false;
}
inline bool epkSoundName(std::string name) {
    for(char& c:name)if(c>='A'&&c<='Z')c=char(c+('a'-'A'));
    return name.find("epk")!=std::string::npos;
}
inline bool finiteFloat(float f) {
    uint32_t bits; static_assert(sizeof(bits)==sizeof(f));
    std::memcpy(&bits,&f,sizeof(bits));
    return (bits&0x7f800000u)!=0x7f800000u;
}
inline int criticalSoundCounter(float signal) {
    // All legitimate protocol states here use play count 1–3, pitch 50–200%.
    // Reject malformed analog values before the decoder's repeated subtraction.
    if(!finiteFloat(signal)||signal<=0.0f||signal>=900.0f)return 0;
    sound_state_t decoded;
    decoded.soundFromSignal(signal);
    return decoded.state>0&&decoded.volume>0.0f&&decoded.pitch>=0.5f&&decoded.pitch<=2.0f?int(decoded.state):0;
}
inline bool criticalSoundActive(float signal) { return criticalSoundCounter(signal)>0; }
// RRS Trigger's ON_SOUND and CHANGE_SOUND can remain positive long after a
// one-shot WAV finishes. Only an edge or changed play counter signals a new
// playback for a non-looping source, matching SoundManager::setSoundState.
struct OneShotSignal {
    std::size_t id=0;
    int previous=0;
    bool step(const std::vector<float>& analog) {
        if(id>=analog.size()||!finiteFloat(analog[id]))return false;
        int counter=criticalSoundCounter(analog[id]);
        const bool start=counter>0&&previous!=counter;
        previous=counter;
        return start;
    }
};
inline CabSound signalState(const std::vector<std::size_t>& ids,bool knownEpk,
                             const std::vector<float>& analog) {
    bool allKnown=knownEpk&&!ids.empty();
    for(const auto id:ids) {
        if(id>=analog.size()||!finiteFloat(analog[id])) {allKnown=false;continue;}
        if(criticalSoundActive(analog[id]))return CabSound::Active;
    }
    return allKnown?CabSound::Quiet:CabSound::Unknown;
}
inline CabSound mergeCabSound(CabSound a,CabSound b) {
    if(a==CabSound::Active||b==CabSound::Active)return CabSound::Active;
    if(a==CabSound::Unknown||b==CabSound::Unknown)return CabSound::Unknown;
    return CabSound::Quiet;
}

// Hard gain limits: at maximum weather volume + max precipitation, the rain and
// thunder sources cannot exceed these caps. Ordinary simulator sounds untouched.
inline constexpr float rainCap=0.075f, thunderCap=0.11f;
inline constexpr float unknownRainCap=0.025f, unknownThunderCap=0.04f;
struct WeatherMix {
    float rainGain=0.0f,thunderGain=0.0f,hold=0.0f;
    bool ducked=false;
    void update(float dt,float rain,float thunder,float volume,CabSound critical) {
        dt=std::clamp(dt,0.0f,0.25f);
        rain=std::clamp(rain,0.0f,1.0f);
        thunder=std::clamp(thunder,0.0f,1.0f);
        volume=std::clamp(volume,0.0f,1.0f);
        // Immediate attack, then a short hold to cover the end of one-shot alerts.
        if(critical==CabSound::Active)hold=1.2f;
        else hold=std::max(0.0f,hold-dt);
        ducked=hold>0.0f;
        const bool uncertain=critical==CabSound::Unknown;
        const float r=ducked?0.0f:rain*volume*(uncertain?unknownRainCap:rainCap);
        thunderGain=ducked?0.0f:volume*(uncertain?unknownThunderCap:thunderCap)*thunder;
        // Never allow lowering of any cap to be delayed by fade smoothing.
        rainGain=r<rainGain?r:rainGain+(r-rainGain)*std::min(dt*3.5f,1.0f);
        if(ducked||volume==0.0f)rainGain=thunderGain=0.0f;
    }
};
}
