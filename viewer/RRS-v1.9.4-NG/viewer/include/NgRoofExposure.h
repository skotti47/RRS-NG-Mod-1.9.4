#pragma once
#include <vsg/nodes/MatrixTransform.h>
#include <vsg/nodes/PagedLOD.h>
#include <vsg/utils/ComputeBounds.h>
#include <vsg/utils/LineSegmentIntersector.h>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <vector>
#include "NgSnowOcclusion.h"
#include "NgTerrainSnow.h"

// No vehicle/sky scene traversal. Insert only static route placements during loadRoute.
// Model filename exclusion is solely for unambiguous non-roof assets; actual geometry decides coverage.
namespace ngroof {
inline bool candidate(std::string path) {
    std::replace(path.begin(),path.end(),'\\','/');
    std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});
    auto slash=path.find_last_of('/'); auto name=path.substr(slash==std::string::npos?0:slash+1);
    auto starts=[&](const char* p){return name.rfind(p,0)==0;};
    if(path.find("/ks/")!=std::string::npos||path.find("/tracks/")!=std::string::npos||
       path.find("/terrain/")!=std::string::npos||path.find("/vegetation/")!=std::string::npos||
       starts("kpm_most")||starts("kpm_opor")||starts("wire")||starts("ks_")||
       starts("opk")||starts("op_")||starts("opor")||starts("1track")||starts("2track")||
       starts("track_")||starts("tsm_track")||starts("nasip")||starts("1nasip")||
       starts("2nasip")||starts("tree")||starts("grass")||starts("bush")||
       starts("derevo")||starts("trava")||starts("svetofor")||starts("signal"))return false;
    return true;
}
inline double norm3(const QJsonArray& a) {
    if(a.size()<3)return 0;
    return std::hypot(a[0].toDouble(),a[1].toDouble(),a[2].toDouble());
}
// Read only glTF header/accessor metadata once per candidate model definition; no vertex/texture IO.
// A conservative radius is invariant under the GLTF Y-up -> VSG Z-up rotation.
// For opaque/oversized/non-GLTF files use a bounded broad-phase fallback.
inline double radiusHint(const std::string& path) {
    constexpr double fallback=512.0;
    QFile file(QString::fromUtf8(path.c_str()));
    if(!file.open(QIODevice::ReadOnly)||file.size()>4000000)return fallback;
    QJsonParseError err; auto doc=QJsonDocument::fromJson(file.readAll(),&err);
    if(err.error!=QJsonParseError::NoError||!doc.isObject())return fallback;
    auto root=doc.object();auto acc=root.value("accessors").toArray(),meshes=root.value("meshes").toArray(),nodes=root.value("nodes").toArray();
    std::vector<double> meshR(size_t(meshes.size()),0.0);
    for(qsizetype i=0;i<meshes.size();++i)for(auto prim:meshes[i].toObject().value("primitives").toArray()){
        int p=prim.toObject().value("attributes").toObject().value("POSITION").toInt(-1);
        if(p<0||p>=acc.size())continue;
        auto obj=acc[p].toObject(); auto a=obj.value("min").toArray(),b=obj.value("max").toArray();
        if(a.size()!=3||b.size()!=3)return fallback;
        double r=0;for(int k=0;k<3;++k){auto m=std::max(std::abs(a[k].toDouble()),std::abs(b[k].toDouble()));r+=m*m;}
        meshR[size_t(i)]=std::max(meshR[size_t(i)],std::sqrt(r));
    }
    if(meshR.empty())return fallback;
    // Child radius propagated through transforms; use absolute max scale / conservative matrix norm.
    std::vector<double> memo(size_t(nodes.size()),-1);std::vector<bool> visiting(size_t(nodes.size()),false);
    auto visit=[&](auto&& self,int idx,int depth)->double{
        if(idx<0||idx>=nodes.size()||depth>64||visiting[size_t(idx)])return fallback;
        if(memo[size_t(idx)]>=0)return memo[size_t(idx)];
        visiting[size_t(idx)]=true;auto n=nodes[idx].toObject();double r=0;
        int mesh=n.value("mesh").toInt(-1);if(mesh>=0&&mesh<int(meshR.size()))r=meshR[size_t(mesh)];
        for(auto c:n.value("children").toArray())r=std::max(r,self(self,c.toInt(-1),depth+1));
        double t=norm3(n.value("translation").toArray()),s=1;
        auto scale=n.value("scale").toArray();if(scale.size()==3)s=std::max({std::abs(scale[0].toDouble()),std::abs(scale[1].toDouble()),std::abs(scale[2].toDouble())});
        auto matrix=n.value("matrix").toArray();if(matrix.size()==16){
            t=std::hypot(matrix[12].toDouble(),matrix[13].toDouble(),matrix[14].toDouble());
            // Frobenius norm is a conservative upper bound on the linear operator norm.
            double q=0;for(int col=0;col<3;++col)for(int row=0;row<3;++row){double v=matrix[col*4+row].toDouble();q+=v*v;}
            s=std::sqrt(q);
        }
        visiting[size_t(idx)]=false;return memo[size_t(idx)]=std::min(50000.0,t+s*r);
    };
    double r=*std::max_element(meshR.begin(),meshR.end());
    for(int i=0;i<nodes.size();++i)r=std::max(r,visit(visit,i,0));
    return std::isfinite(r)&&r>0?std::clamp(r+4.0,8.0,50000.0):fallback;
}
inline bool finite(vsg::dvec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
inline float exposure(unsigned hits) {return hits<3?1.0f:1.0f-float(std::min(hits,5u))*0.2f;}
inline std::array<vsg::dvec3,5> samples(vsg::dvec3 center,vsg::dvec3 right,vsg::dvec3 forward){
    return {center,center+right*0.85+forward*0.55,center-right*0.85+forward*0.55,
                   center+right*0.85-forward*0.55,center-right*0.85-forward*0.55};
}
class Index {
public:
    using Clock=std::chrono::steady_clock;
    struct Cab {vsg::dvec3 center,right,forward;};
    struct Stats {size_t placements=0,rayTests=0,updates=0,bounds=0;};
    const Stats& stats()const {return stats_;}
    void clear(){*this=Index{};}
    void add(vsg::ref_ptr<vsg::MatrixTransform> instance,vsg::ref_ptr<vsg::PagedLOD> model,double radius){
        if(!instance||!model||!std::isfinite(radius))return;
        auto pos=vsg::dvec3(instance->matrix[3][0],instance->matrix[3][1],instance->matrix[3][2]);if(!finite(pos))return;
        radius=std::clamp(radius,8.0,50000.0);
        auto idx=placements_.size();placements_.push_back({instance,model,pos,radius});stats_.placements++;
        const auto x0=cell(pos.x-radius),x1=cell(pos.x+radius),y0=cell(pos.y-radius),y1=cell(pos.y+radius);
        if((x1-x0+1)*(y1-y0+1)>256){large_.push_back(idx);return;}
        for(auto x=x0;x<=x1;++x)for(auto y=y0;y<=y1;++y)grid_[{x,y}].push_back(idx);
    }
    // Called only for current vehicle. No geometry work when dry or unchanged; on stationary cabin,
    // a tiny pointer check at 1 Hz only if a relevant candidate was not loaded at last query.
    const std::vector<float>& update(const void* vehicle,size_t selected,const std::vector<Cab>& cabs,bool raining,Clock::time_point now=Clock::now()){
        if(!vehicle||!raining||cabs.empty()){
            value_.assign(cabs.size(),1.0f);cache_.clear();vehicle_=nullptr;pending_.clear();return value_;
        }
        bool switched=vehicle!=vehicle_||selected!=selected_||cabs.size()!=cache_.size();
        if(switched){vehicle_=vehicle;selected_=selected;cache_.resize(cabs.size());for(auto&c:cache_)c.valid=false;value_.assign(cabs.size(),1.0f);pending_.clear();}
        bool moved=switched;
        for(size_t i=0;i<cabs.size()&&!moved;++i){auto& a=cache_[i];auto& b=cabs[i];
            moved=!a.valid||vsg::length2(a.cab.center-b.center)>=4.0||vsg::length2(a.cab.right-b.right)>0.015;}
        bool loaded=false;
        if(!moved&&!pending_.empty()&&now-lastPendingCheck_>=std::chrono::seconds(1)){
            lastPendingCheck_=now;
            for(auto idx:pending_)if(placements_[idx].model->children[0].node){loaded=true;break;}
        }
        if(!moved&&!loaded)return value_;
        if(!switched&&lastUpdate_!=Clock::time_point{}&&now-lastUpdate_<std::chrono::milliseconds(250))return value_;
        lastUpdate_=now;lastPendingCheck_=now;stats_.updates++;pending_.clear();
        // Both actual cab positions, but only on the current vehicle and when a real change occurs.
        for(size_t i=0;i<cabs.size();++i){value_[i]=query(cabs[i]);cache_[i]={cabs[i],true};}
        std::sort(pending_.begin(),pending_.end());pending_.erase(std::unique(pending_.begin(),pending_.end()),pending_.end());
        return value_;
    }
    // Visual, local collision map for falling snow. No route-wide traversal:
    // use exactly the same broad phase and loaded VSG geometry as cab shelter.
    void addTerrain(vsg::ref_ptr<vsg::MatrixTransform> instance,vsg::ref_ptr<vsg::PagedLOD> model,double radius){terrain_.add(instance,model,radius);}
    size_t terrainPlacements()const noexcept{return terrain_.placements();}
    size_t snowGroundTriangles()const noexcept{return terrain_.processedTriangles();}
    size_t snowGroundPartialModels()const noexcept{return terrain_.partialModels();}
    const ngsnow::HeightMap& snowHeights(vsg::dvec3 eye,int quality,bool snow,Clock::time_point now=Clock::now()){
        const auto& terrain=terrain_.update(eye,quality,snow,now);
        snowMap_.hasGround=terrain.ready&&terrain.cells>0;
        snowMap_.terrainCells=terrain.cells;snowMap_.cameraBelow=terrain.cameraBelow;
        if(snowMap_.hasGround)snowMap_.ground=terrain.values;else snowMap_.ground.fill(ngsnow::noRoof);
        // A verified underground camera cannot see any falling snow; skip roof queries.
        if(snow&&terrain.ready&&terrain.cameraBelow){snowMap_.origin=terrain.origin;snowMap_.available=true;snowMap_.hasRoof=false;snowLastSample_={};return snowMap_;}
        if(!snow||!ngsnow::finite(eye)){
            snowMap_.available=false;snowMap_.hasRoof=false;
            if(!snowCells_.empty())snowCells_.clear();
            snowLastSample_={};
            return snowMap_;
        }
        quality=std::clamp(quality,0,3);
        const auto origin=ngsnow::anchor(eye);
        const int64_t ox=int64_t(std::floor(origin.x/2.0)),oy=int64_t(std::floor(origin.y/2.0)),slab=int64_t(std::floor(origin.z/16.0));
        const int half=quality==0?8:16; // Low cares only about the closest 16m.
        const bool changed=!snowMap_.available||snowMap_.origin!=origin||quality!=snowLastQuality_;
        if(slab!=snowSlab_||quality!=snowLastQuality_){
            snowCells_.clear();snowSlab_=slab;snowLastQuality_=quality;
            snowLastSample_={};
        }
        const bool due=snowLastSample_==Clock::time_point{}||now-snowLastSample_>=std::chrono::milliseconds(125);
        if(!changed&&!due)return snowMap_;
        if(due){
            snowLastSample_=now;
            for(auto it=snowCells_.begin();it!=snowCells_.end();){
                const auto dx=it->first.first-ox,dy=it->first.second-oy;
                if(std::abs(dx)>half+3||std::abs(dy)>half+3)it=snowCells_.erase(it);else++it;
            }
            struct Needed{int64_t x,y;double distance;};
            std::vector<Needed> need;
            for(int y=-half;y<half;++y)for(int x=-half;x<half;++x){
                const auto key=std::make_pair(ox+x,oy+y);
                const auto it=snowCells_.find(key);
                if(it==snowCells_.end()||(!it->second.complete&&now-it->second.checked>=std::chrono::milliseconds(2500))){
                    const double px=2.0*key.first+1.-eye.x,py=2.0*key.second+1.-eye.y;
                    need.push_back({key.first,key.second,px*px+py*py});
                }
            }
            if(!need.empty()){
                std::sort(need.begin(),need.end(),[](auto&a,auto&b){return a.distance<b.distance;});
                // Candidate indices strictly from the same spatial hash (or its existing huge-model list).
                const double range=2.0*half+2.;
                std::vector<size_t> candidates;
                for(auto x=cell(origin.x-range);x<=cell(origin.x+range);++x)
                    for(auto y=cell(origin.y-range);y<=cell(origin.y+range);++y){
                        auto it=grid_.find({x,y});if(it!=grid_.end())candidates.insert(candidates.end(),it->second.begin(),it->second.end());
                    }
                candidates.insert(candidates.end(),large_.begin(),large_.end());
                std::sort(candidates.begin(),candidates.end());candidates.erase(std::unique(candidates.begin(),candidates.end()),candidates.end());
                struct Nearby{size_t idx;vsg::dbox box;};
                std::vector<Nearby> nearby;
                std::vector<size_t> pending;
                const auto tickStart=Clock::now();
                const auto timeBudget=std::chrono::microseconds(quality==0?1000:quality==1?1500:3000);
                int newBounds=0;
                for(auto idx:candidates){
                    const auto& p=placements_[idx];
                    auto delta=p.pos-origin;
                    if(std::abs(delta.x)>range+p.radius||std::abs(delta.y)>range+p.radius||delta.z+p.radius< -20.||delta.z-p.radius>55.)continue;
                    const auto node=p.model->children[0].node;
                    if(!node){pending.push_back(idx);continue;}
                    auto& cache=bounds_[p.model.get()];
                    if(cache.child!=node.get()){
                        // Keep expensive first-time vertex bounds work bounded.
                        if(newBounds>=(quality==0?1:3)||Clock::now()-tickStart>timeBudget){pending.push_back(idx);continue;}
                        ++newBounds;vsg::ComputeBounds cb;cb.useNodeBounds=false;node->accept(cb);cache={node.get(),cb.bounds};stats_.bounds++;
                    }
                    const auto box=worldBox(cache.bounds,p.instance->matrix);
                    if(!box.valid()||box.max.z<origin.z-20.||box.min.z>origin.z+55.||
                        box.max.x<origin.x-range||box.min.x>origin.x+range||
                        box.max.y<origin.y-range||box.min.y>origin.y+range||
                        box.max.x-box.min.x<1.6||box.max.y-box.min.y<1.6)continue;
                    nearby.push_back({idx,box});
                }
                std::sort(nearby.begin(),nearby.end(),[](auto&a,auto&b){return a.box.max.z>b.box.max.z;});
                int rays=quality==0?8:quality==1?16:quality==2?32:48;
                int cells=0;
                for(auto& c:need){
                    if(cells++>=(quality==0?48:quality==1?80:128)||Clock::now()-tickStart>timeBudget)break;
                    const double x=2.0*c.x+1.,y=2.0*c.y+1.;
                    double top=ngsnow::noRoof;
                    bool complete=true; bool exhausted=false; int cellRays=0;
                    for(auto pi:pending){const auto& p=placements_[pi]; if(std::abs(x-p.pos.x)<=p.radius+1.0&&std::abs(y-p.pos.y)<=p.radius+1.0){complete=false;break;}}
                    for(const auto& item:nearby){
                        // Only the interior of a real model bound; never extrapolate across its edge.
                        if(x-.60<item.box.min.x||x+.60>item.box.max.x||y-.60<item.box.min.y||y+.60>item.box.max.y)continue;
                        if(top>ngsnow::noRoof&&item.box.max.z<=top)break;
                        if(rays<2){complete=false;exhausted=true;break;} if(cellRays>=4){complete=false;break;}
                        auto sample=[&](double sx,double sy){
                            --rays;++cellRays;++snowRayTests_;
                            auto ray=vsg::LineSegmentIntersector::create(vsg::dvec3(sx,sy,origin.z+55.),vsg::dvec3(sx,sy,origin.z-20.));
                            placements_[item.idx].instance->accept(*ray);
                            double h=double(ngsnow::noRoof);
                            for(auto& hit:ray->intersections)if(hit&&ngsnow::finite(hit->worldIntersection.z))
                                h=std::max(h,hit->worldIntersection.z);
                            return h;
                        };
                        const double h0=sample(x,y);
                        if(h0<=ngsnow::noRoof)continue;
                        // Require a second point on the real roof. This avoids
                        // turning a narrow beam/edge into an entire snowless cell.
                        const double h1=sample(x+.43,y+.37);
                        if(h1<=ngsnow::noRoof||std::abs(h0-h1)>2.)continue;
                        top=std::max(top,std::min(h0,h1));
                    }
                    // If the budget was exhausted on an uncertain cell, leave
                    // that cell uncached so the next 125ms pass can finish it.
                    if(exhausted&&top<=ngsnow::noRoof)break;
                    snowCells_[{c.x,c.y}]={top,complete,now};
                }
            }
        }
        // Rebase immediately when the particle anchor moves, using existing
        // world-cell samples. New unknown cells stay open rather than fake a roof.
        snowMap_.origin=origin;snowMap_.available=true;
        snowMap_.heights.fill(ngsnow::noRoof);snowMap_.hasRoof=false;
        for(int y=-half;y<half;++y)for(int x=-half;x<half;++x){
            auto it=snowCells_.find({ox+x,oy+y});
            if(it!=snowCells_.end()&&it->second.top>ngsnow::noRoof){
                snowMap_.heights[size_t(y+16)*32+size_t(x+16)]=float(it->second.top-origin.z);snowMap_.hasRoof=true;
            }
        }
        return snowMap_;
    }
    size_t snowRayTests()const noexcept{return snowRayTests_;}
private:
    struct SnowCell{double top=ngsnow::noRoof;bool complete=false;Clock::time_point checked{};};
    std::map<std::pair<int64_t,int64_t>,SnowCell> snowCells_;
    ngsnow::HeightMap snowMap_;
    ngsnow::TerrainIndex terrain_;
    Clock::time_point snowLastSample_{};
    int64_t snowSlab_=std::numeric_limits<int64_t>::min();
    int snowLastQuality_=-1;
    size_t snowRayTests_=0;
    struct P{vsg::ref_ptr<vsg::MatrixTransform> instance;vsg::ref_ptr<vsg::PagedLOD> model;vsg::dvec3 pos;double radius;};
    struct B{const vsg::Node* child=nullptr;vsg::dbox bounds;};
    struct C{Cab cab;bool valid=false;};
    static int64_t cell(double x){return int64_t(std::floor(x/64.0));}
    static vsg::dbox worldBox(const vsg::dbox& b,const vsg::dmat4& m){
        vsg::dbox out;if(!b.valid())return out;
        for(int i=0;i<8;++i)out.add(m*vsg::dvec3(i&1?b.max.x:b.min.x,i&2?b.max.y:b.min.y,i&4?b.max.z:b.min.z));return out;
    }
    float query(const Cab& c){
        if(!finite(c.center)||!finite(c.right)||!finite(c.forward))return 1.0f;
        const auto pts=samples(c.center,c.right,c.forward);
        std::vector<size_t> candidates;
        auto x0=cell(c.center.x-2),x1=cell(c.center.x+2),y0=cell(c.center.y-2),y1=cell(c.center.y+2);
        for(auto x=x0;x<=x1;++x)for(auto y=y0;y<=y1;++y){
            auto it=grid_.find({x,y});if(it!=grid_.end())candidates.insert(candidates.end(),it->second.begin(),it->second.end());}
        candidates.insert(candidates.end(),large_.begin(),large_.end());std::sort(candidates.begin(),candidates.end());candidates.erase(std::unique(candidates.begin(),candidates.end()),candidates.end());
        struct HitCandidate{size_t idx;vsg::dbox box;};
        std::vector<HitCandidate> tests;
        for(auto idx:candidates){
            const auto& p=placements_[idx]; auto d=p.pos-c.center;
            if(std::abs(d.x)>p.radius+2||std::abs(d.y)>p.radius+2||d.z+p.radius<0||d.z-p.radius>50)continue;
            auto child=p.model->children[0].node;if(!child){pending_.push_back(idx);continue;}
            auto& cache=bounds_[p.model.get()];
            if(cache.child!=child.get()){
                vsg::ComputeBounds cb;cb.useNodeBounds=false;child->accept(cb);cache={child.get(),cb.bounds};stats_.bounds++;
            } 
            const auto box=worldBox(cache.bounds,p.instance->matrix);
            if(!box.valid()||box.max.z<c.center.z+0.15||box.min.z>c.center.z+50||
               box.max.x<c.center.x-2||box.min.x>c.center.x+2||box.max.y<c.center.y-2||box.min.y>c.center.y+2||
               box.max.x-box.min.x<0.7||box.max.y-box.min.y<0.7)continue;
            tests.push_back({idx,box});
        }
        // Nearby geometry only. Sort lowest plausible roofs first (road deck below another roof).
        std::sort(tests.begin(),tests.end(),[](auto&a,auto&b){return a.box.min.z<b.box.min.z;});
        unsigned hits=0;
        // Conservative bound: max 16 candidate intersections per sample (80/cab); in normal routes 0–2.
        for(auto pt:pts){ bool blocked=false;unsigned count=0;for(const auto& t:tests){
            if(pt.x<t.box.min.x||pt.x>t.box.max.x||pt.y<t.box.min.y||pt.y>t.box.max.y)continue;
            if(count++>=16)break;
            auto ray=vsg::LineSegmentIntersector::create(pt+vsg::dvec3(0,0,0.12),pt+vsg::dvec3(0,0,50));
            placements_[t.idx].instance->accept(*ray);stats_.rayTests++;
            if(!ray->intersections.empty()){blocked=true;break;}
        }if(blocked)hits++;}
        return exposure(hits);
    }
    std::vector<P> placements_;std::map<std::pair<int64_t,int64_t>,std::vector<size_t>> grid_;std::vector<size_t> large_,pending_;
    std::map<const vsg::PagedLOD*,B> bounds_;
    const void* vehicle_=nullptr;size_t selected_=0;std::vector<C> cache_;std::vector<float> value_;
    Clock::time_point lastUpdate_{},lastPendingCheck_{};Stats stats_;
};
} // namespace ngroof
