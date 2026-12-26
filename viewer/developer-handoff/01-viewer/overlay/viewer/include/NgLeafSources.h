#pragma once
#include <vsg/all.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <string>
#include <vector>

namespace ngleaf {
// Actual GLTF tree cards provide canopy positions and height above their base.
// Profiles are read once per model, shared by every route placement.
struct Profile {vsg::dvec3 centre{};double radius=0,height=0;};
using Profiles=std::shared_ptr<const std::vector<Profile>>;
struct Source {vsg::dvec3 centre{};float radius=0,height=0;};
struct Sources {static constexpr size_t Max=16;std::array<Source,Max> source{};size_t count=0;};
inline constexpr size_t maxProfiles=64;
inline bool finite(double x){uint64_t bits=0;std::memcpy(&bits,&x,sizeof bits);return (bits&UINT64_C(0x7ff0000000000000))!=UINT64_C(0x7ff0000000000000);}
inline bool valid(vsg::dvec3 p){return finite(p.x)&&finite(p.y)&&finite(p.z);}
struct Bounds {
    vsg::dvec3 lo{1e9,1e9,1e9},hi{-1e9,-1e9,-1e9};
    void add(vsg::dvec3 p){for(int k=0;k<3;++k){lo[k]=std::min(lo[k],p[k]);hi[k]=std::max(hi[k],p[k]);}}
    bool good()const{return valid(lo)&&valid(hi)&&lo.x<=hi.x&&lo.y<=hi.y&&lo.z<=hi.z;}
};
inline Profile crown(const Bounds& b,bool thinCard=false){
    if(!b.good())return {};
    const auto e=b.hi-b.lo;
    const double width=thinCard?std::max(e.x,e.z):std::min(e.x,e.z);
    if(e.y<2.5||e.y>45.||width<.3||e.x>16.||e.z>16.)return {};
    const double rise=.76*e.y;
    return {{(b.lo.x+b.hi.x)*.5,-(b.lo.z+b.hi.z)*.5,b.lo.y+rise},std::clamp(width*(thinCard?.30:.36),.2,4.0),rise};
}

// Bounded, local external GLTF buffer reads. This is model metadata/geometry
// work during route load, never texture IO, traversing live scene or per-frame IO.
class Geometry {
    const QJsonArray acc_,views_,buffers_;
    const QString folder_;
    std::vector<QByteArray> data_;size_t readBytes_=0;
public:
    struct View {const uchar* bytes=nullptr;size_t count=0,stride=0;int component=0;};
    Geometry(const QJsonObject& root,const QFileInfo& model):acc_(root.value("accessors").toArray()),
      views_(root.value("bufferViews").toArray()),buffers_(root.value("buffers").toArray()),
      folder_(model.absoluteDir().canonicalPath()),data_(size_t(buffers_.size())){}
    bool view(int index,const char* shape,size_t limit,View& out){
        if(index<0||index>=acc_.size()||folder_.isEmpty()||buffers_.size()>16)return false;
        const auto a=acc_[index].toObject();
        if(a.contains("sparse")||a.value("normalized").toBool()||a.value("type").toString()!=QString::fromLatin1(shape))return false;
        const int component=a.value("componentType").toInt(-1);
        const size_t componentBytes=component==5121?1:component==5123?2:(component==5125||component==5126)?4:0;
        if(!componentBytes)return false;
        const size_t element=componentBytes*(QString::fromLatin1(shape)=="VEC3"?3:1);
        const qint64 count=a.value("count").toInteger(-1);
        const int vi=a.value("bufferView").toInt(-1);
        if(count<=0||size_t(count)>limit||vi<0||vi>=views_.size())return false;
        const auto v=views_[vi].toObject();const int bi=v.value("buffer").toInt(-1);
        if(bi<0||bi>=buffers_.size())return false;
        auto& bytes=data_[size_t(bi)];
        if(bytes.isEmpty()){
            const auto buffer=buffers_[bi].toObject();
            const auto declared=buffer.value("byteLength").toInteger(-1);
            QString uri=buffer.value("uri").toString();uri.replace(QChar(92),'/');
            if(declared<=0||declared>8*1024*1024||uri.isEmpty()||QDir::isAbsolutePath(uri)||uri.contains(':'))return false;
            const auto path=QFileInfo(QDir(folder_).filePath(uri)).canonicalFilePath();
            if(path.isEmpty()||!path.startsWith(folder_+'/',Qt::CaseInsensitive))return false;
            QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()<declared||size_t(f.size())>8*1024*1024-readBytes_)return false;
            bytes=f.readAll();if(bytes.size()<declared)return false;readBytes_+=size_t(bytes.size());
        }
        const qint64 begin=v.value("byteOffset").toInteger(0),part=a.value("byteOffset").toInteger(0);
        const qint64 length=v.value("byteLength").toInteger(-1),stride=v.value("byteStride").toInteger(qint64(element));
        if(begin<0||part<0||length<=0||length>bytes.size()||begin>bytes.size()-length||
           stride<qint64(element)||stride>256||part>length)return false;
        const qint64 needed=(count-1)*stride+qint64(element);
        if(needed>length-part)return false;
        out={reinterpret_cast<const uchar*>(bytes.constData())+begin+part,size_t(count),size_t(stride),component};
        return true;
    }
    static bool position(const View& v,size_t i,vsg::dvec3& p){
        if(i>=v.count||v.component!=5126)return false;
        for(int k=0;k<3;++k){const auto bits=qFromLittleEndian<quint32>(v.bytes+i*v.stride+size_t(k)*4);float f=0;std::memcpy(&f,&bits,4);p[k]=f;}
        return valid(p);
    }
    static size_t index(const View& v,size_t i){
        const auto* p=v.bytes+i*v.stride;
        switch(v.component){case 5121:return *p;case 5123:return qFromLittleEndian<quint16>(p);case 5125:return qFromLittleEndian<quint32>(p);default:return std::numeric_limits<size_t>::max();}
    }
};
inline Profiles loadProfiles(const std::string& model){
    const auto path=QString::fromUtf8(model.c_str());QFile file(path);
    if(!path.endsWith(".gltf",Qt::CaseInsensitive)||!file.open(QIODevice::ReadOnly)||file.size()>4000000)return {};
    QJsonParseError err;auto doc=QJsonDocument::fromJson(file.readAll(),&err);
    if(err.error!=QJsonParseError::NoError||!doc.isObject())return {};
    const auto root=doc.object();const auto nodes=root.value("nodes").toArray(),meshes=root.value("meshes").toArray(),acc=root.value("accessors").toArray();
    if(nodes.size()!=1||meshes.size()!=1||!root.value("animations").toArray().isEmpty()||!root.value("skins").toArray().isEmpty())return {};
    const auto node=nodes[0].toObject();
    if(node.value("mesh").toInt(-1)!=0||node.contains("matrix")||node.contains("translation")||node.contains("rotation")||node.contains("scale")||node.contains("children"))return {};
    const auto primitives=meshes[0].toObject().value("primitives").toArray();
    if(primitives.isEmpty()||primitives.size()>16||root.value("buffers").toArray().size()>16)return {};
    Bounds combined;
    for(const auto primitive:primitives){
        const auto p=primitive.toObject();const int i=p.value("attributes").toObject().value("POSITION").toInt(-1);
        if(p.value("mode").toInt(4)!=4||p.contains("targets")||i<0||i>=acc.size())return {};
        const auto a=acc[i].toObject();const auto lo=a.value("min").toArray(),hi=a.value("max").toArray();
        if(lo.size()!=3||hi.size()!=3)return {};
        vsg::dvec3 l,h;
        for(int k=0;k<3;++k){l[k]=lo[k].toDouble(1e9);h[k]=hi[k].toDouble(-1e9);if(!finite(l[k])||!finite(h[k])||l[k]>h[k])return {};}
        combined.add(l);combined.add(h);
    }
    // Preserve the cheap, verified single-tree path. Forest strips need their
    // individual card components, not a fictional crown at the strip centre.
    if(auto single=crown(combined);single.radius>0)return std::make_shared<const std::vector<Profile>>(std::vector<Profile>{single});
    if(!combined.good()||combined.hi.x-combined.lo.x>512.||combined.hi.z-combined.lo.z>512.)return {};
    Geometry geom(root,QFileInfo(path));std::vector<Profile> candidates;
    for(const auto primitive:primitives){
        const auto p=primitive.toObject();const int pos=p.value("attributes").toObject().value("POSITION").toInt(-1);
        Geometry::View v,idx;
        if(!geom.view(pos,"VEC3",20000,v)||v.component!=5126)return {};
        const bool indexed=p.contains("indices");
        if(indexed&&(!geom.view(p.value("indices").toInt(-1),"SCALAR",60000,idx)||idx.component==5126))return {};
        const size_t count=indexed?idx.count:v.count;
        if(count%3)return {};
        std::vector<size_t> parent(v.count);std::iota(parent.begin(),parent.end(),size_t(0));
        std::vector<unsigned char> used(v.count,0);
        auto find=[&](size_t k){while(parent[k]!=k){parent[k]=parent[parent[k]];k=parent[k];}return k;};
        auto join=[&](size_t a,size_t b){parent[find(a)]=find(b);};
        for(size_t i=0;i<count;i+=3){
            size_t a=indexed?Geometry::index(idx,i):i,b=indexed?Geometry::index(idx,i+1):i+1,c=indexed?Geometry::index(idx,i+2):i+2;
            if(a>=v.count||b>=v.count||c>=v.count)return {};
            used[a]=used[b]=used[c]=1;join(a,b);join(a,c);
        }
        std::map<size_t,Bounds> groups;
        for(size_t i=0;i<v.count;++i)if(used[i]){
            vsg::dvec3 xyz;if(!Geometry::position(v,i,xyz))return {};
            groups[find(i)].add(xyz);if(groups.size()>512)return {};
        }
        for(const auto& item:groups){
            const auto c=crown(item.second,true);if(c.radius<=0)continue;
            // Crossed cards of a single tree have almost identical centre
            // and height. Collapse them while retaining real card location.
            auto same=std::find_if(candidates.begin(),candidates.end(),[&](const Profile& a){
                return std::hypot(a.centre.x-c.centre.x,a.centre.y-c.centre.y)<std::max(.9,std::min(a.radius,c.radius)*.65)&&
                    std::abs(a.height-c.height)<std::max(.6,std::min(a.height,c.height)*.06)&&std::abs(a.centre.z-c.centre.z)<1.2;
            });
            if(same!=candidates.end()){same->centre=(same->centre+c.centre)*.5;same->radius=std::max(same->radius,c.radius);same->height=std::max(same->height,c.height);}
            else{candidates.push_back(c);if(candidates.size()>512)return {};}
        }
    }
    if(candidates.empty())return {};
    // Thin oversized sets evenly along the actual long strip; no dense
    // prefix near the first tree and no made-up midpoint between trees.
    if(candidates.size()>maxProfiles){
        const bool alongX=combined.hi.x-combined.lo.x>combined.hi.z-combined.lo.z;
        std::sort(candidates.begin(),candidates.end(),[&](const Profile& a,const Profile& b){return alongX?a.centre.x<b.centre.x:a.centre.y<b.centre.y;});
        std::vector<Profile> sampled;sampled.reserve(maxProfiles);
        for(size_t i=0;i<maxProfiles;++i)sampled.push_back(candidates[(2*i+1)*candidates.size()/(2*maxProfiles)]);
        candidates=std::move(sampled);
    }
    return std::make_shared<const std::vector<Profile>>(std::move(candidates));
}

class TreeIndex {
    struct Placement {Profiles profiles;vsg::dmat4 world;std::array<double,4> bounds;};
    std::vector<Placement> placements_;
    std::map<std::pair<int,int>,std::vector<uint32_t>> grid_;
    size_t crowns_=0;
    std::array<vsg::dvec3,2> last_{vsg::dvec3(1e15,1e15,0),vsg::dvec3(1e15,1e15,0)};
    std::array<float,2> exposureCache_{};
    Sources leafCache_{};vsg::dvec3 leafEye_{1e15,1e15,0};
    std::vector<uint32_t> near_;
    static int cell(double x){return int(std::floor(x/48.));}
    template<class F> void nearby(vsg::dvec3 eye,double range,F&& visit){
        near_.clear();if(!valid(eye))return;
        for(int x=cell(eye.x-range);x<=cell(eye.x+range);++x)for(int y=cell(eye.y-range);y<=cell(eye.y+range);++y){
            auto it=grid_.find({x,y});if(it!=grid_.end())near_.insert(near_.end(),it->second.begin(),it->second.end());
        }
        std::sort(near_.begin(),near_.end());near_.erase(std::unique(near_.begin(),near_.end()),near_.end());
        for(uint32_t id:near_){
            const auto& p=placements_[id];const auto& b=p.bounds;
            if(eye.x+range<b[0]||eye.x-range>b[2]||eye.y+range<b[1]||eye.y-range>b[3])continue;
            for(const auto& c:*p.profiles){
                const auto centre=p.world*c.centre;
                if(std::abs(centre.x-eye.x)>range+c.radius||std::abs(centre.y-eye.y)>range+c.radius)continue;
                if(!visit(Source{centre,float(c.radius),float(c.height)}))return;
            }
        }
    }
public:
    void add(const Profiles& profiles,const vsg::dmat4& world){
        if(!profiles||profiles->empty()||placements_.size()>=std::numeric_limits<uint32_t>::max())return;
        std::array<double,4> box{1e15,1e15,-1e15,-1e15};
        for(const auto& c:*profiles){
            auto p=world*c.centre;if(!valid(p)||std::abs(p.x)>1e8||std::abs(p.y)>1e8||c.radius<=0||c.radius>4.)return;
            box[0]=std::min(box[0],p.x-c.radius);box[1]=std::min(box[1],p.y-c.radius);box[2]=std::max(box[2],p.x+c.radius);box[3]=std::max(box[3],p.y+c.radius);
        }
        const int x0=cell(box[0]),x1=cell(box[2]),y0=cell(box[1]),y1=cell(box[3]);
        if(int64_t(x1-x0+1)*(y1-y0+1)>256)return;
        const uint32_t id=uint32_t(placements_.size());placements_.push_back({profiles,world,box});crowns_+=profiles->size();
        for(int x=x0;x<=x1;++x)for(int y=y0;y<=y1;++y)grid_[{x,y}].push_back(id);
    }
    size_t placements()const{return placements_.size();}
    size_t crowns()const{return crowns_;}
    const Sources& leafSources(vsg::dvec3 pos){
        if(vsg::length2(pos-leafEye_)<16.)return leafCache_;
        leafEye_=pos;leafCache_.count=0;std::array<double,Sources::Max> distance{};
        nearby(pos,62.,[&](const Source& c){
            const double d=vsg::length2(c.centre-pos);if(d>62.*62.)return true;
            // Duplicate placements/adjacent strip seams must not double emit.
            for(size_t k=0;k<leafCache_.count;++k){const auto& a=leafCache_.source[k];
                if(std::hypot(a.centre.x-c.centre.x,a.centre.y-c.centre.y)<1.2&&std::abs(a.centre.z-c.centre.z)<1.2)return true;
            }
            size_t at=0;while(at<leafCache_.count&&distance[at]<d)++at;
            if(at>=Sources::Max)return true;
            const size_t end=std::min(leafCache_.count,Sources::Max-1);
            for(size_t k=end;k>at;--k){distance[k]=distance[k-1];leafCache_.source[k]=leafCache_.source[k-1];}
            distance[at]=d;leafCache_.source[at]=c;leafCache_.count=std::min(leafCache_.count+1,Sources::Max);
            return true;
        });return leafCache_;
    }
    float exposure(vsg::dvec3 pos,int slot=0){
        slot=std::clamp(slot,0,1);
        if(vsg::length2(pos-last_[slot])<64.)return exposureCache_[slot];
        last_[slot]=pos;auto& value=exposureCache_[slot];value=0;
        nearby(pos,13.,[&](const Source& c){
            const auto d=std::hypot(pos.x-c.centre.x,pos.y-c.centre.y)-c.radius;
            value=std::max(value,float(std::clamp(1.-d/9.,0.,1.)));return value<1.f;
        });return value;
    }
};
}
