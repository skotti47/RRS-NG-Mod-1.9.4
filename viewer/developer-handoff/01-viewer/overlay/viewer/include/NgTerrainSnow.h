#pragma once
#include "NgSnowOcclusion.h"
#include <vsg/utils/Intersector.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <vector>

// Terrain collision grid from the actual loaded VSG triangle geometry.
// Conservative upper envelope of triangle/2m-cell intersections. No CPU rays
// per snow particle, no synthetic horizontal ground, no new GPU render pass.
namespace ngsnow {
struct Triangle{vsg::dvec3 a,b,c;};
class TerrainCapture final:public vsg::Inherit<vsg::Intersector,TerrainCapture>{
    using Clock=std::chrono::steady_clock;
    const size_t cap_;
    const Clock::time_point deadline_;
    size_t visited_=0;
    int64_t vertexOffset_=0;
public:
    std::vector<Triangle> triangles;
    bool clipped=false;
    TerrainCapture(size_t cap,Clock::time_point deadline):Inherit(vsg::ref_ptr<vsg::ArrayState>{}),cap_(cap),deadline_(deadline){}
    void pushTransform(const vsg::Transform& t)override{
        auto& l=localToWorldStack();auto& w=worldToLocalStack();
        const auto m=l.empty()?t.transform(vsg::dmat4{}):t.transform(l.back());
        l.push_back(m);w.push_back(vsg::inverse(m));
    }
    void popTransform()override{localToWorldStack().pop_back();worldToLocalStack().pop_back();}
    using vsg::Intersector::apply;
    void apply(const vsg::VertexIndexDraw& d)override{const auto save=vertexOffset_;vertexOffset_=int64_t(d.vertexOffset);vsg::Intersector::apply(d);vertexOffset_=save;}
    void apply(const vsg::DrawIndexed& d)override{const auto save=vertexOffset_;vertexOffset_=int64_t(d.vertexOffset);vsg::Intersector::apply(d);vertexOffset_=save;}
    bool intersects(const vsg::dsphere&)override{return !clipped;}
    bool add(const vsg::vec3Array& v,size_t a,size_t b,size_t c){
        if(clipped)return false;
        if(++visited_>cap_||((visited_&255u)==0&&Clock::now()>deadline_)){clipped=true;return false;}
        if(a>=v.size()||b>=v.size()||c>=v.size())return true;
        const auto& stack=localToWorldStack();
        const auto m=stack.empty()?vsg::dmat4{}:stack.back();
        Triangle t{m*vsg::dvec3(v[a]),m*vsg::dvec3(v[b]),m*vsg::dvec3(v[c])};
        if(finite(t.a)&&finite(t.b)&&finite(t.c))triangles.push_back(t);
        return true;
    }
    bool intersectDraw(uint32_t first,uint32_t count,uint32_t instance,uint32_t instances)override{
        auto& state=*arrayStateStack.back();
        if(clipped||state.topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST||instances>32)return false;
        for(uint32_t i=0;i<instances&&!clipped;++i){
            auto v=state.vertexArray(instance+i);if(!v)continue;
            for(uint32_t a=0;a+2<count;a+=3)if(!add(*v,first+a,first+a+1,first+a+2))break;
        }
        return !triangles.empty();
    }
    bool intersectDrawIndexed(uint32_t first,uint32_t count,uint32_t instance,uint32_t instances)override{
        auto& state=*arrayStateStack.back();
        if(clipped||state.topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST||instances>32)return false;
        for(uint32_t i=0;i<instances&&!clipped;++i){
            auto v=state.vertexArray(instance+i);if(!v)continue;
            auto run=[&](auto indices){
                if(!indices||first>=indices->size())return;
                const size_t end=std::min<size_t>(indices->size(),size_t(first)+size_t(count));
                for(size_t a=first;a+2<end;a+=3){const int64_t i0=int64_t((*indices)[a])+vertexOffset_,i1=int64_t((*indices)[a+1])+vertexOffset_,i2=int64_t((*indices)[a+2])+vertexOffset_;if(i0<0||i1<0||i2<0)continue;if(!add(*v,size_t(i0),size_t(i1),size_t(i2)))break;}
            };
            if(ubyte_indices)run(ubyte_indices);else if(ushort_indices)run(ushort_indices);else if(uint_indices)run(uint_indices);
        }
        return !triangles.empty();
    }
};
// Exact 3D polygon clipping: z interpolates on a triangle plane.
// Returns uppermost actual intersection of triangle with the XY cell rectangle.
inline bool cellTop(const Triangle& t,double x0,double y0,double x1,double y1,double& top){
    std::array<vsg::dvec3,8> a{},b{};
    size_t n=3;a[0]=t.a;a[1]=t.b;a[2]=t.c;
    auto clip=[&](int axis,double edge,bool positive){
        size_t m=0;if(!n)return;
        auto distance=[&](const auto& p){return (positive?1.0:-1.0)*(p[axis]-edge);};
        auto prev=a[n-1];double dp=distance(prev);
        for(size_t i=0;i<n;++i){
            const auto curr=a[i];const double dc=distance(curr);
            if((dp>=0)!=(dc>=0)&&m<b.size()){
                const double u=dp/(dp-dc);b[m++]=prev+(curr-prev)*u;
            }
            if(dc>=0&&m<b.size())b[m++]=curr;
            prev=curr;dp=dc;
        }
        n=m;std::swap(a,b);
    };
    clip(0,x0,true);clip(0,x1,false);clip(1,y0,true);clip(1,y1,false);
    if(n<3)return false;
    double area=0.;for(size_t i=1;i+1<n;++i){auto u=a[i]-a[0],v=a[i+1]-a[0];area+=u.x*v.y-u.y*v.x;}
    if(std::abs(area)<1e-8)return false; // merely touches edge: no area
    top=a[0].z;for(size_t i=1;i<n;++i)top=std::max(top,a[i].z);
    return finite(top);
}
struct TerrainMap{
    vsg::dvec3 origin{};bool ready=false,cameraBelow=false;
    std::array<float,gridCells> values;
    size_t cells=0;
    TerrainMap(){values.fill(noRoof);}
};
class TerrainIndex{
    using Clock=std::chrono::steady_clock;
    struct Placement{vsg::ref_ptr<vsg::MatrixTransform> instance;vsg::ref_ptr<vsg::PagedLOD> model;vsg::dvec3 pos;double radius;};
    struct Cache{std::vector<Triangle> triangles;Clock::time_point lastUsed{};bool partial=false;};
    struct Work{size_t idx,triangle=0;};
    std::vector<Placement> placements_;
    std::map<std::pair<int64_t,int64_t>,std::vector<size_t>> grid_;
    std::vector<size_t> large_;
    std::map<const vsg::PagedLOD*,Cache> cache_;
    size_t cachedTriangles_=0,processedTriangles_=0,partialModels_=0;
    std::vector<Work> queue_;
    size_t work_=0;
    TerrainMap map_;
    Clock::time_point lastTick_{},lastQueue_{};
    std::vector<size_t> pendingIds_,allCandidates_;
    static constexpr int cacheSide=64; static constexpr double cacheHalf=64.;
    std::array<float,cacheSide*cacheSide> heightCache_{};vsg::dvec3 heightOrigin_{};bool heightReady_=false;
    vsg::dvec3 lastEye_{};Clock::time_point lastEyeCheck_{};
    int quality_=-1;
    static int64_t cell(double x){return int64_t(std::floor(x/128.));}
    // Keep an extra 32 m on each side of the visible ground map. Reproject
    // the same absolute world-height cells as the camera moves, not every mesh.
    static constexpr float cacheEmpty=-1.0e20f;
    void rebaseHeight(vsg::dvec3 origin){
        std::array<float,cacheSide*cacheSide> next;next.fill(cacheEmpty);
        if(heightReady_&&std::abs(origin.z-heightOrigin_.z)<80.){
            const int dx=int((origin.x-heightOrigin_.x)/2.),dy=int((origin.y-heightOrigin_.y)/2.);
            if(std::abs(dx)<cacheSide&&std::abs(dy)<cacheSide)
                for(int y=0;y<cacheSide;++y)for(int x=0;x<cacheSide;++x){
                    const int a=x+dx,b=y+dy;if(a>=0&&a<cacheSide&&b>=0&&b<cacheSide)next[size_t(y)*cacheSide+x]=heightCache_[size_t(b)*cacheSide+a];
                }
        }
        heightCache_=next;heightOrigin_=origin;heightReady_=true;
    }
    void project(vsg::dvec3 origin){
        map_.values.fill(noRoof);map_.origin=origin;map_.ready=heightReady_;map_.cells=0;
        if(!heightReady_)return;
        const int dx=int((origin.x-heightOrigin_.x)/2.)+(cacheSide-32)/2,dy=int((origin.y-heightOrigin_.y)/2.)+(cacheSide-32)/2;
        for(int y=0;y<32;++y)for(int x=0;x<32;++x){
            int a=x+dx,b=y+dy;if(a<0||b<0||a>=cacheSide||b>=cacheSide)continue;
            const auto v=heightCache_[size_t(b)*cacheSide+a];
            if(v>cacheEmpty*.5f){map_.values[size_t(y)*32+x]=float(double(v)-origin.z);++map_.cells;}
        }
    }
    void rebuild(Clock::time_point now){
        std::vector<size_t> ids;const auto o=heightOrigin_;
        for(auto x=cell(o.x-cacheHalf-1.);x<=cell(o.x+cacheHalf+1.);++x)for(auto y=cell(o.y-cacheHalf-1.);y<=cell(o.y+cacheHalf+1.);++y){
            auto it=grid_.find({x,y});if(it!=grid_.end())ids.insert(ids.end(),it->second.begin(),it->second.end());
        }
        ids.insert(ids.end(),large_.begin(),large_.end());
        std::sort(ids.begin(),ids.end());ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
        std::vector<std::pair<double,size_t>> candidates;
        for(auto i:ids){const auto& p=placements_[i];const auto d=p.pos-o;
            if(std::abs(d.x)>p.radius+cacheHalf+2.||std::abs(d.y)>p.radius+cacheHalf+2.)continue;
            const double distanceToBound=std::max(0.,std::hypot(d.x,d.y)-p.radius);
            candidates.push_back({distanceToBound,i});
        }
        std::sort(candidates.begin(),candidates.end(),[](auto&a,auto&b){return a.first<b.first;});
        queue_.clear();allCandidates_.clear();for(const auto& item:candidates){queue_.push_back({item.second,0});allCandidates_.push_back(item.second);}
        work_=0;pendingIds_.clear();lastQueue_=now;
    }
    void stamp(const Triangle& source,const vsg::dmat4& m){
        Triangle t{m*source.a,m*source.b,m*source.c};
        if(!finite(t.a)||!finite(t.b)||!finite(t.c))return;
        const auto o=heightOrigin_;
        const double minx=std::min({t.a.x,t.b.x,t.c.x}),maxx=std::max({t.a.x,t.b.x,t.c.x});
        const double miny=std::min({t.a.y,t.b.y,t.c.y}),maxy=std::max({t.a.y,t.b.y,t.c.y});
        if(maxx<o.x-cacheHalf||minx>o.x+cacheHalf||maxy<o.y-cacheHalf||miny>o.y+cacheHalf)return;
        const int x0=std::clamp(int(std::floor((minx-o.x+cacheHalf)/2.)),0,cacheSide-1),x1=std::clamp(int(std::floor((maxx-o.x+cacheHalf)/2.)),0,cacheSide-1);
        const int y0=std::clamp(int(std::floor((miny-o.y+cacheHalf)/2.)),0,cacheSide-1),y1=std::clamp(int(std::floor((maxy-o.y+cacheHalf)/2.)),0,cacheSide-1);
        for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x){
            const double a=o.x-cacheHalf+2.*x,b=o.y-cacheHalf+2.*y;
            double top=0.;if(!cellTop(t,a,b,a+2.,b+2.,top))continue;
            // Small conservative surface margin guards float rounding/cell edges.
            auto& z=heightCache_[size_t(y)*cacheSide+size_t(x)];
            z=std::max(z,float(top+.06));
        }
    }
    void checkCamera(vsg::dvec3 eye,int quality,Clock::time_point now){
        const auto d=eye-map_.origin;
        const int x=int(std::floor((d.x+32.)/2.)),y=int(std::floor((d.y+32.)/2.));
        if(x<0||x>=32||y<0||y>=32||map_.values[size_t(y)*32+size_t(x)]<d.z+.08){
            map_.cameraBelow=false;return; // fast open-air path
        }
        if(lastEyeCheck_!=Clock::time_point{}&&now-lastEyeCheck_<std::chrono::milliseconds(250)&&vsg::length2(eye-lastEye_)<.25)return;
        lastEyeCheck_=now;lastEye_=eye;map_.cameraBelow=false;
        const auto end=Clock::now()+std::chrono::microseconds(quality==0?500:1000);
        int n=0;
        for(const auto idx:allCandidates_){
            const auto& p=placements_[idx];
            if(std::abs(eye.x-p.pos.x)>p.radius||std::abs(eye.y-p.pos.y)>p.radius)continue;
            const auto it=cache_.find(p.model.get());if(it==cache_.end())continue;
            for(const auto& local:it->second.triangles){
                if(n++>=3000||Clock::now()>=end)return;
                const auto& m=p.instance->matrix;
                const auto a=m*local.a,b=m*local.b,c=m*local.c;
                const auto u=b-a,v=c-a,q=eye-a;
                const double det=u.x*v.y-u.y*v.x;
                if(std::abs(det)<1e-9)continue;
                const double s=(q.x*v.y-q.y*v.x)/det,t=(u.x*q.y-u.y*q.x)/det;
                if(s>=-1e-8&&t>=-1e-8&&s+t<=1.+1e-8){
                    const double z=a.z+s*u.z+t*v.z;
                    if(z>eye.z+.12){map_.cameraBelow=true;return;} // actual point under real triangle
                }
            }
        }
    }
    void evict(){
        while(cache_.size()>64||cachedTriangles_>100000){
            auto oldest=std::min_element(cache_.begin(),cache_.end(),[](auto&a,auto&b){return a.second.lastUsed<b.second.lastUsed;});
            if(oldest==cache_.end())break;
            cachedTriangles_-=oldest->second.triangles.size();cache_.erase(oldest);
        }
    }
public:
    void add(vsg::ref_ptr<vsg::MatrixTransform> instance,vsg::ref_ptr<vsg::PagedLOD> model,double radius){
        if(!instance||!model||!finite(radius)||radius<=0.)return;
        const auto p=vsg::dvec3(instance->matrix[3][0],instance->matrix[3][1],instance->matrix[3][2]);if(!finite(p))return;
        radius=std::clamp(radius,2.,50000.);
        const auto id=placements_.size();placements_.push_back({instance,model,p,radius});
        const auto x0=cell(p.x-radius),x1=cell(p.x+radius),y0=cell(p.y-radius),y1=cell(p.y+radius);
        if((x1-x0+1)*(y1-y0+1)>256){large_.push_back(id);return;}
        for(auto x=x0;x<=x1;++x)for(auto y=y0;y<=y1;++y)grid_[{x,y}].push_back(id);
    }
    const TerrainMap& update(vsg::dvec3 eye,int quality,bool snow,Clock::time_point now=Clock::now()){
        if(!snow||!finite(eye)){map_.ready=false;map_.cells=0;map_.cameraBelow=false;lastTick_={};lastEyeCheck_={};return map_;}
        quality=std::clamp(quality,0,3);
        const auto origin=anchor(eye);
        const bool changed=!map_.ready||map_.origin!=origin||quality_!=quality;
        const bool needsGrid=!heightReady_||std::abs(origin.x-heightOrigin_.x)>16.||std::abs(origin.y-heightOrigin_.y)>16.||std::abs(origin.z-heightOrigin_.z)>32.;
        if(needsGrid){rebaseHeight(origin);rebuild(now);}
        quality_=quality;
        if(changed||needsGrid)project(origin);
        const auto period=std::chrono::milliseconds(125);
        if(lastTick_!=Clock::time_point{}&&now-lastTick_<period){checkCamera(eye,quality,now);return map_;}
        lastTick_=now;
        if(work_>=queue_.size()&&!pendingIds_.empty()&&now-lastQueue_>std::chrono::milliseconds(750)){
            queue_.clear();for(auto idx:pendingIds_)queue_.push_back({idx,0});pendingIds_.clear();work_=0;lastQueue_=now;
        }
        const auto deadline=Clock::now()+std::chrono::microseconds(quality==0?1300:quality==1?2200:3500);
        const int triBudget=quality==0?1800:quality==1?3000:6000;
        int n=0,newModels=0;
        while(work_<queue_.size()&&n<triBudget&&Clock::now()<deadline){
            auto& w=queue_[work_];const auto& p=placements_[w.idx];
            auto it=cache_.find(p.model.get());
            if(it==cache_.end()){
                const auto loaded=p.model->children[0].node;
                if(!loaded){pendingIds_.push_back(w.idx);++work_;continue;}
                if(newModels>=(quality==0?1:2))break;
                ++newModels;
                TerrainCapture capture(quality==0?16000:32000,deadline);
                loaded->accept(capture);
                Cache entry;entry.lastUsed=now;entry.partial=capture.clipped;entry.triangles=std::move(capture.triangles);
                if(entry.partial)++partialModels_;
                cachedTriangles_+=entry.triangles.size();cache_[p.model.get()]=std::move(entry);
                it=cache_.find(p.model.get());
            }
            it->second.lastUsed=now;
            const auto& triangles=it->second.triangles;
            if(w.triangle>=triangles.size()){++work_;continue;}
            stamp(triangles[w.triangle++],p.instance->matrix);
            ++n;++processedTriangles_;
        }
        evict();
        if(n>0)project(origin);
        checkCamera(eye,quality,now);return map_;
    }
    size_t placements()const{return placements_.size();}
    size_t processedTriangles()const{return processedTriangles_;}
    size_t partialModels()const{return partialModels_;}
};
}
