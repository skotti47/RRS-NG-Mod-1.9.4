#pragma once
#include <vsg/maths/vec3.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cctype>
#include <string>
namespace ngcab {
inline bool finite(double x){std::uint64_t raw=0;std::memcpy(&raw,&x,sizeof(raw));return (raw&UINT64_C(0x7ff0000000000000))!=UINT64_C(0x7ff0000000000000);}
inline bool finite(const vsg::dvec3& x){return finite(x.x)&&finite(x.y)&&finite(x.z);}
inline bool knownSeparateInterior(std::string path){
    std::replace(path.begin(),path.end(),'\\','/');
    std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});
    constexpr const char* known[]={"chs2t/chs2t-cabview.gltf","ep1m/ep1m-cabview.gltf","tep70/tep70-cabview.gltf","vl60k-1737/vl60k-cabview.gltf","vl60pk-1543/vl60pk-cabview.gltf","ra3/ra3-cab.gltf"};
    for(auto suffix:known){std::string q(suffix);if(path==q||(path.size()>q.size()&&path[path.size()-q.size()-1]=='/'&&path.compare(path.size()-q.size(),q.size(),q)==0))return true;}
    return false;
}
inline bool visible(bool was,bool force,const vsg::dvec3& eye,const vsg::dvec3& center,double vehicleLength,bool weak=true){
    if(force||!finite(eye)||!finite(center)||!finite(vehicleLength)||vehicleLength<=0.)return true;
    // The stock vehicle CullNode radius is the whole simulator vehicle length.
    // Add that full value conservatively, rather than assuming a centered model.
    const auto threshold=(weak?(was?40.:30.):(was?85.:60.))+vehicleLength;
    const auto d=eye-center;
    return vsg::dot(d,d)<=threshold*threshold;
}
}