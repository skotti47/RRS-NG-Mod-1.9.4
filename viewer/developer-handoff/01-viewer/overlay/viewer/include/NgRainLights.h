#pragma once
#include <vsg/all.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

// Compact real VSG light records from the main view, not decorative lamp names.
// The VSG renderer assembles eye-space lightData once; reuse the previous
// completed frame, transform into the current eye space, keep up to 8 nearby
// emitting lights. No world scan, no per-particle CPU light computation.
namespace ngrainlight {
struct Source {vsg::vec4 color{},position{},direction{};float score=0;};
struct Set {std::array<Source,8> sources{};int count=0;int points=0,spots=0;};
inline bool finite(float f){uint32_t bits;std::memcpy(&bits,&f,4);return (bits&0x7f800000u)!=0x7f800000u;}
inline bool finite(vsg::vec4 v){return finite(v.x)&&finite(v.y)&&finite(v.z)&&finite(v.w);}
inline int count(float a,int max){return finite(a)&&a>=0&&a<=max?int(a):0;}
inline Set compact(const vsg::vec4Array* data,const vsg::dmat4& oldToNew,int maxSources){
    Set s;if(!data||data->size()<1)return s;
    maxSources=std::clamp(maxSources,1,8);
    auto n=data->at(0);int a=count(n.x,128),d=count(n.y,128),p=count(n.z,128),sp=count(n.w,128);
    size_t i=1+size_t(a),len=data->size();
    auto skipShadows=[&]()->bool{
        if(i>=len)return false;int maps=count(data->at(i).x,128);size_t skip=1+size_t(maps)*8;
        if(skip>len-i)return false;i+=skip;return true;
    };
    for(int k=0;k<d;++k){if(i+2>=len)return {};i+=2;if(!skipShadows())return {};}
    auto add=[&](vsg::vec4 color,vsg::vec4 pos,vsg::vec4 dir,bool spot){
        if(!finite(color)||!finite(pos)||!finite(dir)||color.w<=0.0001f)return;
        auto transformed=oldToNew*vsg::dvec3(pos.x,pos.y,pos.z);
        double dist2=vsg::length2(transformed);if(!(dist2<160.0*160.0))return;
        vsg::dvec3 v(dir.x,dir.y,dir.z);
        if(spot){
            auto v4=oldToNew*vsg::dvec4(v.x,v.y,v.z,0);
            v=vsg::dvec3(v4.x,v4.y,v4.z);
            double len=vsg::length(v);if(!(len>1e-10))return;
            v/=len;
        }
        // Rank by power near the rain volume. Keep long-beam projector lights.
        float intensity=std::clamp(color.w,0.0f,1000000.0f);
        float score=intensity/(1.0f+float(dist2)*0.07f);
        Source source{vsg::vec4(std::clamp(color.x,0.f,1.f),std::clamp(color.y,0.f,1.f),std::clamp(color.z,0.f,1.f),intensity),
                      vsg::vec4(float(transformed.x),float(transformed.y),float(transformed.z),spot?std::clamp(pos.w,-1.f,1.f):1.f),
                      vsg::vec4(float(v.x),float(v.y),float(v.z),spot?std::clamp(dir.w,-1.f,1.f):-2.f),score};
        int j=s.count;while(j>0&&s.sources[j-1].score<score)--j;
        if(j>=maxSources)return;
        int next=std::min(s.count+1,maxSources);
        for(int k=next-1;k>j;--k)s.sources[k]=s.sources[k-1];
        s.sources[j]=source;s.count=next;
    };
    for(int k=0;k<p;++k){if(i+1>=len)break;auto c=data->at(i++),pos=data->at(i++);add(c,pos,vsg::vec4(0,0,0,-2),false);}
    for(int k=0;k<sp;++k){
        if(i+3>=len)break;auto c=data->at(i++),pos=data->at(i++),dir=data->at(i++);
        if(!skipShadows())break;
        add(c,pos,dir,true);
    }
    for(int k=0;k<s.count;++k)if(s.sources[k].direction.w<-1.5f)s.points++;else s.spots++;
    return s;
}
inline float localAt(const Set& lights,vsg::vec3 at){
    float flux=0;
    for(int k=0;k<lights.count;++k){
        auto l=lights.sources[k];vsg::vec3 delta(at.x-l.position.x,at.y-l.position.y,at.z-l.position.z);
        float dist2=std::max(vsg::length2(delta),0.25f),cone=1;
        if(l.direction.w>=-1.5f){
            vsg::vec3 dir(l.direction.x,l.direction.y,l.direction.z);
            float dot=vsg::dot(dir,delta/std::sqrt(dist2));
            float t=std::clamp((dot-l.direction.w)/std::max(l.position.w-l.direction.w,0.0001f),0.f,1.f);
            cone=t*t*(3-2*t);
        }
        flux+=l.color.w*cone/dist2*(l.color.x*.2126f+l.color.y*.7152f+l.color.z*.0722f);
    }
    return 1-std::exp(-std::clamp(flux*0.40f,0.0f,12.0f));
}
}
