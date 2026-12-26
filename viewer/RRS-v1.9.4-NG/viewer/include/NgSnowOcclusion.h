#pragma once
#include <vsg/all.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

// Local visual collision proxies. No particle physics, no server or persistence.
// The static map stores verified vertical intersections in 2-metre cells; the
// moving boxes are built from real loaded vehicle geometry, not a train class name.
namespace ngsnow {
constexpr int gridSide=32, gridCells=gridSide*gridSide;
constexpr float noRoof=-1000.0f;
constexpr size_t maxBoxes=8;
inline bool finite(double x){std::uint64_t b=0;std::memcpy(&b,&x,sizeof b);return (b&UINT64_C(0x7ff0000000000000))!=UINT64_C(0x7ff0000000000000);}
inline bool finite(vsg::dvec3 p){return finite(p.x)&&finite(p.y)&&finite(p.z);}
inline vsg::dvec3 anchor(vsg::dvec3 eye){return {std::floor(eye.x/4.)*4.,std::floor(eye.y/4.)*4.,std::floor(eye.z/4.)*4.};}
struct HeightMap {
    vsg::dvec3 origin{};
    bool available=false,hasRoof=false,hasGround=false,cameraBelow=false;
    size_t terrainCells=0;
    std::array<float,gridCells> heights,ground;
    HeightMap(){heights.fill(noRoof);ground.fill(noRoof);}
    bool matches(vsg::dvec3 p)const{return available&&origin==p;}
};
struct Box {
    vsg::dvec3 center,right,forward,up; // world centre and unit axes
    vsg::dvec3 half;                    // conservative inner body extents
};
inline bool inside(const Box& b,vsg::dvec3 point){
    auto d=point-b.center;
    return std::abs(vsg::dot(d,b.right))<=b.half.x&&
        std::abs(vsg::dot(d,b.forward))<=b.half.y&&
        std::abs(vsg::dot(d,b.up))<=b.half.z;
}
class VehicleBlockers {
    using Clock=std::chrono::steady_clock;
    struct LocalBox{vsg::dvec3 center,half;};
    struct Cache {
        const vsg::Node* body=nullptr;
        std::array<LocalBox,3> boxes{};
        size_t count=0;
        Clock::time_point seen{};
    };
    std::map<const void*,Cache> cache_;
    std::array<Box,maxBoxes> boxes_{};
    size_t count_=0;
    Clock::time_point lastBuilt_{},lastNear_{};
    vsg::dvec3 lastEye_{};
    const void* lastBase_=nullptr;
    size_t lastSize_=0;
    std::vector<size_t> nearest_;
    template<class V> static bool hasCab(const V& v){for(const auto& p:v.driver_pos)if(p.z>1.3)return true;return false;}
    template<class Children> static double localTop(const Children& children,double x,double y,double low,double high){
        auto ray=vsg::LineSegmentIntersector::create(vsg::dvec3(x,y,high),vsg::dvec3(x,y,low));
        for(auto& child:children)if(child)child->accept(*ray);
        double z=-1000.;
        for(auto& hit:ray->intersections)if(hit&&finite(hit->worldIntersection.z))
            z=std::max(z,hit->worldIntersection.z);
        return z;
    }
    template<class V> Cache build(const V& v,const vsg::Node* body,Clock::time_point now,int quality){
        Cache out;out.body=body;out.seen=now;
        if(!v.transform||!body)return out; const bool cab=hasCab(v);
        vsg::ComputeBounds bounds;bounds.useNodeBounds=false;
        for(auto& child:v.transform->children)if(child)child->accept(bounds);
        const auto b=bounds.bounds;
        if(!b.valid()||!finite(b.min)||!finite(b.max))return out;
        const double width=b.max.x-b.min.x,length=b.max.y-b.min.y,height=b.max.z-b.min.z;
        if(width<1.5||width>5.0||length<3.0||length>40.0||height<1.5||height>10.)return out;
        // Don't enclose open wagons. The existing actual driver positions identify
        // working cabs; non-cab stock is handled only by ordinary depth testing.

        const double cx=(b.min.x+b.max.x)*.5;
        const double zFloor=std::max(b.min.z+.45,0.65);
        const double y0=b.min.y+.15,y1=b.max.y-.15;
        if(y1<=y0)return out;
        const int slices=quality==0?2:3;
        for(int i=0;i<slices;++i){
            const double a=y0+(y1-y0)*i/slices, end=y0+(y1-y0)*(i+1)/slices,cy=(a+end)*.5;
            // Two actual roof hits off the centreline; take the lower hit to
            // avoid using pantograph/antenna top as if it were the solid roof.
            double roof=std::min(localTop(v.transform->children,cx-width*.23,cy,b.min.z-.2,b.max.z+.3),
                                 localTop(v.transform->children,cx+width*.23,cy,b.min.z-.2,b.max.z+.3));
            roof-=.07;
            if(roof<zFloor+.6||roof>b.max.z)continue;
            if(!cab&&roof<b.min.z+height*.68)continue; // open wagon floor is not a roof
            const double hx=width*.49,hy=(end-a)*.50,hz=(roof-zFloor)*.5;
            out.boxes[out.count++]={{cx,cy,zFloor+hz},{hx,hy,hz}};
        }
        return out;
    }
public:
    void clear(){count_=0;cache_.clear();nearest_.clear();lastBuilt_={};lastNear_={};lastBase_=nullptr;lastSize_=0;}
    size_t count()const{return count_;}
    const Box& box(size_t i)const{return boxes_[i];}
    template<class Vehicles> void update(const Vehicles& vehicles,vsg::dvec3 eye,int quality,bool snow,Clock::time_point now=Clock::now()){
        count_=0;
        if(!snow||!finite(eye)){if(!cache_.empty())clear();return;}
        const auto period=quality==0?std::chrono::milliseconds(250):std::chrono::milliseconds(125);
        const bool changed=lastBase_!=vehicles.data()||lastSize_!=vehicles.size();
        if(changed){cache_.clear();nearest_.clear();lastBuilt_={};}
        if(changed||lastNear_==Clock::time_point{}||now-lastNear_>=period||vsg::length2(eye-lastEye_)>36.){
            lastNear_=now;lastEye_=eye;lastBase_=vehicles.data();lastSize_=vehicles.size();
            std::vector<std::pair<double,size_t>> near;
            for(size_t i=0;i<vehicles.size();++i){
                const auto& v=vehicles[i];
                if(!v.cullnode||!v.transform||!finite(v.position))continue;
                const double d=vsg::length(v.position-eye),len=v.cullnode->bound.radius;
                if(finite(len)&&len>0.0&&d<=len+(quality==0?16.:40.))near.push_back({d,i});
            }
            std::sort(near.begin(),near.end(),[](const auto& a,const auto& b){return a.first<b.first;});
            nearest_.clear();
            for(size_t i=0;i<near.size()&&i<12;++i)nearest_.push_back(near[i].second);
            for(auto it=cache_.begin();it!=cache_.end();){
                if(now-it->second.seen>std::chrono::seconds(8)||cache_.size()>128)it=cache_.erase(it);else++it;
            }
        }
        const size_t wanted=quality==0?4:maxBoxes;
        bool built=false;
        for(auto index:nearest_){
            if(count_>=wanted||index>=vehicles.size())break;
            const auto& v=vehicles[index];
            const vsg::Node* body=nullptr;
            for(const auto& lod:v.animated_nodes)if(lod&&lod->children[0].node){body=lod->children[0].node.get();break;}
            if(!body)continue;
            auto it=cache_.find(&v);
            if(it==cache_.end()||it->second.body!=body){
                const auto wait=quality==0?std::chrono::milliseconds(500):std::chrono::milliseconds(250);
                if(built||(lastBuilt_!=Clock::time_point{}&&now-lastBuilt_<wait))continue;
                it=cache_.insert_or_assign(&v,build(v,body,now,quality)).first;
                lastBuilt_=now;built=true;
            }
            it->second.seen=now;
            for(size_t i=0;i<it->second.count&&count_<wanted;++i){
                const auto& l=it->second.boxes[i];
                auto& box=boxes_[count_++];
                const auto& m=v.transform->matrix;
                const vsg::dvec3 ax(m[0][0],m[0][1],m[0][2]),ay(m[1][0],m[1][1],m[1][2]),az(m[2][0],m[2][1],m[2][2]);
                const double sx=vsg::length(ax),sy=vsg::length(ay),sz=vsg::length(az);
                if(!finite(sx)||!finite(sy)||!finite(sz)||sx<.1||sy<.1||sz<.1){--count_;continue;}
                box.center=m*l.center; box.right=ax/sx;box.forward=ay/sy;box.up=az/sz;
                box.half={l.half.x*sx,l.half.y*sy,l.half.z*sz};
            }
        }

    }
};
}
