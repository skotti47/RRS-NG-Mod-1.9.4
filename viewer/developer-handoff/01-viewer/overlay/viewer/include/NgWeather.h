#pragma once
#include <algorithm>
#include <cmath>
#include <string>
namespace ngweather {
struct Preset { float rain, thunder; bool fast; int sky; };
// Stable IDs are the wire representation for future authoritative weather state.
// No graphics quality or local settings alter the underlying weather.
inline Preset preset(int i) {
    switch(i) {
        case 0:return {0,0,false,0};
        case 1:return {0,0,false,1};
        case 2:return {0,0,false,2};
        case 3:return {0,0,false,3};
        case 4:return {0.8f,0.6f,true,4};
        case 5:return {0.2f,0,false,3};
        case 6:return {0.5f,0,false,3};
        case 7:return {0.8f,0,false,4};
        case 8:return {0.4f,0,false,3};
        case 9:return {1.0f,0,false,4};
        case 10:return {0.3f,0.3f,true,4};
        case 11:return {0.6f,0.6f,true,4};
        case 12:return {1.0f,1.0f,true,4};
        case 13:return {0.0f,0.0f,false,3}; // Dense fog, local weather only; wire stays 0..12.
        default:return {0,0,false,0};
    }
}
inline float thunderPeriod(float intensity) {return 36.0f-24.0f*std::clamp(intensity,0.0f,1.0f);}
inline int thunderEvent(float elapsed,float intensity) {
    constexpr float first=4.5f; // audible rumble follows the first flash by 1.5 s
    if(intensity<=0.0f||elapsed<first)return -1;
    return int(std::floor((elapsed-first)/thunderPeriod(intensity)));
}
inline float intensityAt(int weather,float elapsed) {
    auto p=preset(weather);
    // Showers vary naturally, not a constant dense screen.
    if(weather==8||weather==9){
        // A strong shower must stay strong throughout the cycle; a moderate
        // lull in its peak must never resemble the weak shower setting.
        const float floor=weather==9?.84f:.62f;
        const float wave=std::sin(elapsed*.095f);
        return p.rain*(floor+(1.f-floor)*wave*wave);
    }
    return p.rain;
}
inline std::string shaderHelpers(int quality) {
    return std::string("#define NG_WEATHER_QUALITY ")+std::to_string(std::clamp(quality,0,3))+"\n"+R"glsl(
float ngRainHash(vec2 q){
    vec3 p=fract(vec3(q.xyx)*0.1031);p+=dot(p,p.yzx+33.33);
    return fract((p.x+p.y)*p.z);
}
float ngRainLayer(vec2 xy,float clock,float amount,float sx,float sy,float fall,float lean){
    vec2 p=vec2(xy.x+xy.y*lean,xy.y-clock*fall)/vec2(sx,sy);
    // Desynchronise vertical positions between columns so no regular horizontal rows appear.
    float column=floor(p.x);
    p.y+=ngRainHash(vec2(column,9.23))*7.0;
    vec2 id=floor(p),f=fract(p);
    float h=ngRainHash(id);
    float h2=ngRainHash(id+vec2(17.23,9.71));
    float enabled=step(h,amount);
    // Fine translucent streaks, no bright round heads or long meteor-like tails.
    float width=0.65/sx;
    float center=0.15+h2*0.70;
    float line=1.0-smoothstep(0.0,width,abs(f.x-center));
    float len=mix(0.10,0.26,h2);
    float fade=smoothstep(0.0,len*0.22,f.y)*(1.0-smoothstep(len*0.60,len,f.y));
    return line*fade*enabled*(0.6+0.4*h2);
}
float ngRainPattern(vec2 xy,float clock,float amount){
#if NG_WEATHER_QUALITY == 0
    return ngRainLayer(xy,clock,amount*0.65,19.0,60.0,530.0,0.025)*0.10;
#elif NG_WEATHER_QUALITY == 1
    return ngRainLayer(xy,clock,amount*0.8,14.0,60.0,650.0,0.035)*0.13;
#else
    float rain=ngRainLayer(xy,clock,amount*0.90,14.0,65.0,670.0,0.04)*0.15;
    rain+=ngRainLayer(xy+vec2(13.0,37.0),clock,amount*0.60,22.0,80.0,940.0,0.06)*0.12;
#if NG_WEATHER_QUALITY == 3
    rain+=ngRainLayer(xy+vec2(41.0,21.0),clock,amount*0.65,10.0,45.0,400.0,0.025)*0.08;
#endif
    return min(rain,0.22);
#endif
}
float ngThunder(float weather){
    // Integer part identifies preset, fractional part stores authoritative thunder intensity.
    return clamp(fract(weather)/0.49,0.0,1.0);
}
float ngFlash(float weather,float clock){
    float str=ngThunder(weather);
    if(str<=0.0||clock<3.0)return 0.0;
    float phase=mod(clock-3.0,36.0-24.0*str);
    // A single short diffuse flash, no continuous strobe.
    return str*(1.0-smoothstep(0.04,0.43,phase));
}
)glsl";
}
}