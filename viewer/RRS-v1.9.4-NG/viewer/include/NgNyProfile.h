#pragma once
#include <algorithm>
#include <cctype>
#include <string>
namespace ngny {
// Geometry-preserving holiday variants only. Never change the actual model URI.
inline std::string canonicalPath(std::string path){
    std::replace(path.begin(),path.end(),'\\','/');
    std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(path.empty()||path.front()!='/')path.insert(path.begin(),'/');
    return path;
}
struct Alias {const char* variant;const char* base;bool garland;};
inline constexpr Alias aliases[]={
 {"/tem15/tem15-011-ny-lights-cab-off.gltf","/tem15/tem15-011.gltf",false},
 {"/tem15/tem15-011-ny-lights.gltf","/tem15/tem15-011.gltf",true},
 {"/tem15/tem15-ny-lights-cab-off.gltf","/tem15/tem15-010.gltf",false},
 {"/tep70/tep70-cabview-ny-lights-cab-off.gltf","/tep70/tep70-cabview.gltf",false},
 {"/ep1m/ep1m-cabview-ny-lights-cab-off.gltf","/ep1m/ep1m-cabview.gltf",false},
 {"/chs2t/chs2t-cabview-ny-lights-cab-off.gltf","/chs2t/chs2t-cabview.gltf",false},
 {"/vl60k-1737/vl60k-cabview-ny-lights-cab-off.gltf","/vl60k-1737/vl60k-cabview.gltf",false},
 {"/vl60pk-1543/vl60pk-cabview-ny-lights-cab-off.gltf","/vl60pk-1543/vl60pk-cabview.gltf",false},
 {"/tem15/tem15-ny-lights.gltf","/tem15/tem15-010.gltf",true},
 {"/tem15/tem15-ny.gltf","/tem15/tem15-010.gltf",false},
 {"/tep70/tep70-0132-ny-lights.gltf","/tep70/tep70.gltf",true},
 {"/tep70/tep70-cabview-ny-lights.gltf","/tep70/tep70-cabview.gltf",true},
 {"/ep1m/ep1m-735-ny-lights.gltf","/ep1m/ep1m-735.gltf",true},
 {"/ep1m/ep1m-cabview-ny-lights.gltf","/ep1m/ep1m-cabview.gltf",true},
 {"/chs2t/chs2t-977-ny-lights.gltf","/chs2t/chs2t.gltf",true},
 {"/chs2t/chs2t-cabview-ny-lights.gltf","/chs2t/chs2t-cabview.gltf",true},
 {"/vl60k-1737-ny-lights/vl60k-1737-ny-lights.gltf","/vl60k-1737/vl60k-1737.gltf",true},
 {"/vl60k-1737/vl60k-cabview-ny-lights.gltf","/vl60k-1737/vl60k-cabview.gltf",true},
 {"/vl60pk-1543/vl60pk-1543-ny-lights.gltf","/vl60pk-1543/vl60pk-1543.gltf",true},
 {"/vl60pk-1543/vl60pk-cabview-ny-lights.gltf","/vl60pk-1543/vl60pk-cabview.gltf",true}
};
inline const Alias* findAlias(const std::string& path){
    const auto full=canonicalPath(path);
    for(const auto& v:aliases){const std::string q=v.variant;if(full.size()>=q.size()&&full.compare(full.size()-q.size(),q.size(),q)==0)return &v;}
    return nullptr;
}
inline std::string profilePath(const std::string& path){
    if(auto a=findAlias(path)){const auto full=canonicalPath(path);return full.substr(0,full.size()-std::string(a->variant).size())+a->base;}
    return path;
}
inline bool holidayModel(const std::string& path){auto a=findAlias(path);return a&&a->garland;}
inline bool garlandName(const std::string& name){
    constexpr char prefix[]="NG_NY_CAB_GARLAND_ON_";
    return name.size()>sizeof(prefix)-1&&name.compare(0,sizeof(prefix)-1,prefix)==0;
}
}