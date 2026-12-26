#pragma once
#include <AL/al.h>
#include <AL/alc.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "NgWeather.h"
#include "NgWeatherAudioMix.h"
#include "Logger.h"
class NgWeatherAudio {
    ALuint rainBuffer=0, thunderBuffer=0, rainSource=0, thunderSource=0;
    bool attempted=false, ready=false;
    ngweather::WeatherMix mix;
    bool previousDuck=false;
    float previousElapsed=0.0f;
    int previousEvent=-1, previousWeather=-1;
    static float noise(uint32_t& s) {
        s^=s<<13;s^=s>>17;s^=s<<5;return float(s&0xffffu)/32767.5f-1.0f;
    }
    static std::vector<int16_t> synthRain(){
        constexpr int hz=24000,n=hz*8;
        std::vector<int16_t> pcm(n);uint32_t seed=0x48fb145u;float smooth=0, patter=0,slow=0;
        for(int i=0;i<n;++i){
            float w=noise(seed);smooth+=0.12f*(w-smooth);slow+=0.006f*(w-slow);
            if(noise(seed)>0.994f)patter=0.45f;
            patter*=0.988f;
            float y=(w-smooth)*0.24f+(smooth-slow)*0.52f+w*patter*0.20f;
            float envelope=std::min(1.0f,std::min(float(i)/480.0f,float(n-1-i)/480.0f));
            pcm[i]=int16_t(std::clamp(y*envelope,-0.98f,0.98f)*32767.0f);
        }return pcm;
    }
    static std::vector<int16_t> synthThunder(){
        constexpr int hz=24000,n=hz*6;
        std::vector<int16_t> pcm(n);uint32_t seed=0x93f42ab1u;float low=0,mid=0,sub=0;
        for(int i=0;i<n;++i){
            float t=float(i)/hz,w=noise(seed);low+=0.022f*(w-low);mid+=0.11f*(w-mid);sub+=0.008f*(w-sub);
            float onset=std::min(1.0f,t*8.0f);
            float env=onset*(0.65f*std::exp(-t*0.63f)+0.35f*std::exp(-t*2.7f))*std::min(1.0f,(6.0f-t)*2.0f);
            float rumble=(low*3.1f+sub*6.2f+mid*0.75f)*env;
            float crack=(w-mid)*0.25f*std::exp(-t*10.0f);
            pcm[i]=int16_t(std::clamp(rumble+crack,-0.96f,0.96f)*32767.0f);
        }return pcm;
    }
    bool init(){
        if(attempted)return ready;attempted=true;
        if(!alcGetCurrentContext()){LOG_WARN("NG weather audio unavailable: no OpenAL context");return false;}
        alGetError();alGenBuffers(1,&rainBuffer);alGenBuffers(1,&thunderBuffer);
        alGenSources(1,&rainSource);alGenSources(1,&thunderSource);
        if(alGetError()!=AL_NO_ERROR||!rainSource||!thunderSource)return false;
        auto rain=synthRain(),thunder=synthThunder();
        alBufferData(rainBuffer,AL_FORMAT_MONO16,rain.data(),ALsizei(rain.size()*sizeof(int16_t)),24000);
        alBufferData(thunderBuffer,AL_FORMAT_MONO16,thunder.data(),ALsizei(thunder.size()*sizeof(int16_t)),24000);
        for(ALuint source:{rainSource,thunderSource}){
            alSourcei(source,AL_SOURCE_RELATIVE,AL_TRUE);alSource3f(source,AL_POSITION,0,0,0);
            alSourcef(source,AL_ROLLOFF_FACTOR,0);alSourcef(source,AL_GAIN,0);
        }
        alSourcef(rainSource,AL_MAX_GAIN,ngweather::rainCap);
        alSourcef(thunderSource,AL_MAX_GAIN,ngweather::thunderCap);
        alSourcei(rainSource,AL_BUFFER,rainBuffer);alSourcei(rainSource,AL_LOOPING,AL_TRUE);
        alSourcei(thunderSource,AL_BUFFER,thunderBuffer);alSourcei(thunderSource,AL_LOOPING,AL_FALSE);
        ready=alGetError()==AL_NO_ERROR;
        if(ready)LOG_INFO("NG local rain and thunder audio ready");
        return ready;
    }
public:
    ~NgWeatherAudio(){
        if(!alcGetCurrentContext())return;
        if(rainSource){alSourceStop(rainSource);alDeleteSources(1,&rainSource);}
        if(thunderSource){alSourceStop(thunderSource);alDeleteSources(1,&thunderSource);}
        if(rainBuffer)alDeleteBuffers(1,&rainBuffer);
        if(thunderBuffer)alDeleteBuffers(1,&thunderBuffer);
    }
    bool isDucked() const noexcept {return mix.ducked;}
    void update(int weather,float elapsed,float dt,float rain,float thunderIntensity,float volume=0.7f,
                ngweather::CabSound priority=ngweather::CabSound::Unknown){
        const float strength=std::clamp(thunderIntensity,0.0f,1.0f);
        mix.update(dt,rain,strength,volume,priority);
        if(previousDuck!=mix.ducked) {
            previousDuck=mix.ducked;
            LOG_INFO("NG weather audio: cab signal priority %s",mix.ducked?"active (muted)":"clear");
        }
        if(rain<=0.0f&&!ready)return;
        if(!ready&&volume<=0.0f)return;
        if(!init())return;
        if(weather!=previousWeather||elapsed+0.3f<previousElapsed){
            previousWeather=weather;previousEvent=-1;alSourceStop(thunderSource);
        }
        previousElapsed=elapsed;
        // The native sim signal sources are not touched. Only NG's two sources are adjusted.
        alSourcef(rainSource,AL_GAIN,mix.rainGain);
        alSourcef(thunderSource,AL_GAIN,mix.thunderGain);
        if(mix.ducked||volume<=0.0f)alSourceStop(thunderSource);
        ALint st=0;alGetSourcei(rainSource,AL_SOURCE_STATE,&st);
        if(mix.rainGain>0.004f&&st!=AL_PLAYING){alSourcePlay(rainSource);LOG_INFO("NG rain loop started");}
        if(mix.rainGain<0.003f&&st==AL_PLAYING)alSourceStop(rainSource);
        int ev=ngweather::thunderEvent(elapsed,strength);
        if(ev>=0&&ev!=previousEvent){
            previousEvent=ev;
            // Do not play ancient lightning on a mid-session join, nor queue a strike
            // that happened during a cab warning. A new strike may play next period.
            if(mix.ducked||mix.thunderGain<=0.0f||
               std::fmod(std::max(elapsed-4.5f,0.0f),ngweather::thunderPeriod(strength))>0.8f)return;
            alSourcef(thunderSource,AL_PITCH,0.86f+0.06f*float(ev%4));
            alSourcePlay(thunderSource);
            LOG_INFO("NG thunder audio event %d",ev);
        }
    }
};
