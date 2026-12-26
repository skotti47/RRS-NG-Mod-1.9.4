
#pragma once
#include <algorithm>
#include <array>
#include <vector>
#include <cmath>
namespace nghud {
// Indices are native timetable indices, never guessed from clock or location.
// Previous / target / next visible station, with explicit empty endpoint slots.
inline std::array<int,3> stationWindow(const std::vector<int>& visible,int current){
    std::array<int,3> out{-1,-1,-1};
    if(visible.empty())return out;
    auto it=std::lower_bound(visible.begin(),visible.end(),current);
    if(it!=visible.begin())out[0]=*(it-1);
    if(it!=visible.end()){
        out[1]=*it;
        if(it+1!=visible.end())out[2]=*(it+1);
    }
    return out;
}
// Stable wire/UI preset IDs, sorted for presentation only.
inline constexpr std::array<int,14> weatherOrder{0,1,2,3,13,5,8,6,7,9,10,11,4,12};
inline float profileHeight(float displayHeight){return std::clamp(displayHeight*.145f,130.f,175.f);}
}
