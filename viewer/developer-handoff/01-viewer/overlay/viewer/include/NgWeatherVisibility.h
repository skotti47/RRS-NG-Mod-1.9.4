#pragma once
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <vsg/maths/vec3.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cctype>
#include <string>
#include <vector>

// Static scenery only. Unknown/moving/large assets remain in the original route graph.
namespace ngvisibility {
inline bool finite(double x) {
    std::uint64_t bits=0;static_assert(sizeof(x)==sizeof(bits));
    std::memcpy(&bits,&x,sizeof(bits));
    return (bits & UINT64_C(0x7ff0000000000000))!=UINT64_C(0x7ff0000000000000);
}
inline bool finite(const vsg::dvec3& p){return finite(p.x)&&finite(p.y)&&finite(p.z);}
inline double step(double a,double b,double x){const auto t=std::clamp((x-a)/(b-a),0.0,1.0);return t*t*(3-2*t);}
inline double target(double configured,bool winter,int preset,double snow,int quality,double fogStrength=1.0)
{
    if(!finite(configured)||configured<=0.0)return 0.0;
    if(preset==13){
        // 98% extinction at ~200 m; preserve conservatively more scenery.
        constexpr double fogLimit[]={280.,320.,380.,450.};
        return std::min(configured,fogLimit[std::clamp(quality,0,3)]/std::max(.01,std::clamp(fogStrength,0.,1.)));
    }
    if(!winter||!finite(snow)||snow<=0.001)return configured;
    snow=std::clamp(snow,0.0,1.0);quality=std::clamp(quality,0,3);
    // Exact density from the current winter scattering shader. Limit only the
    // scenery already behind ~98% fog; add a conservative margin and floor.
    const double windy=(preset==4||preset>=10)?1.0:0.0;
    const double blizzard=windy*step(.35,.95,snow);
    const double density=.00025+(.0036-.00025)*snow*snow+.0235*blizzard;
    const double veilStart=8.0-4.0*blizzard;
    constexpr double floorByQuality[]={250.,300.,360.,450.};
    constexpr double marginByQuality[]={80.,120.,160.,220.};
    const double opaqueDistance=veilStart+3.912023005428146/density;
    return std::min(configured,std::max(floorByQuality[quality],opaqueDistance+marginByQuality[quality]));
}
inline double approach(double old,double goal,double dt)
{
    if(!finite(old)||old<=0.0)return goal;
    if(!finite(dt)||dt<=0.0)return old;
    // Never reveal the whole route at once when weather clears. On a large route
    // this causes a wave of new PagedLOD requests, uploads and driver shader jobs.
    const double t=std::min(dt,.25);
    return goal>old?std::min(goal,old+t*650.):std::max(goal,old-t*700.);
}
inline bool optionalPath(std::string path)
{
    std::replace(path.begin(),path.end(),'\\','/');
    std::transform(path.begin(),path.end(),path.begin(),[](unsigned char c){return char(std::tolower(c));});
    // Check the actual model name and immediate model directory, not arbitrary
    // names in the installation path (e.g. "signal-test", "design" or username).
    const auto slash=path.find_last_of('/');
    const auto name=path.substr(slash==std::string::npos?0:slash+1);
    std::string parent;
    if(slash!=std::string::npos){const auto previous=path.find_last_of('/',slash-1);parent=path.substr(previous==std::string::npos?0:previous+1,slash-(previous==std::string::npos?0:previous+1));}
    if(parent=="rm_signals"||parent=="signals"||parent=="signal")return false;
    const auto unicodeName=QString::fromUtf8(name.c_str()).toLower();
    if(unicodeName.contains(QString::fromUtf8(u8"светофор"))||unicodeName.contains(QString::fromUtf8(u8"семафор"))||unicodeName.contains(QString::fromUtf8(u8"сигнал")))return false;
    return name.size()>5&&name.substr(name.size()-5)==".gltf"&&
       name.find("signal")==std::string::npos&&name.find("svetofor")==std::string::npos&&
       name.find("semafor")==std::string::npos&&name.find("alsn")==std::string::npos&&
       name.find("sign")==std::string::npos&&name.find("semaphore")==std::string::npos&&name.find("swetofor")==std::string::npos;
}
inline bool numbers(const QJsonArray& a,int count)
{
    if(a.size()!=count)return false;
    for(const auto& v:a)if(!v.isDouble()||!finite(v.toDouble()))return false;
    return true;
}
inline double tripleLength(const QJsonArray& a){return std::hypot(a[0].toDouble(),a[1].toDouble(),a[2].toDouble());}
inline double staticRadius(const std::string& path)
{
    if(!optionalPath(path))return -1.;
    QFile f(QString::fromUtf8(path.c_str()));
    if(!f.open(QIODevice::ReadOnly)||f.size()>4000000)return -1.;
    QJsonParseError err;
    const auto doc=QJsonDocument::fromJson(f.readAll(),&err);
    if(err.error!=QJsonParseError::NoError||!doc.isObject())return -1.;
    const auto root=doc.object();
    const auto meshes=root.value("meshes").toArray(),acc=root.value("accessors").toArray(),nodes=root.value("nodes").toArray();
    if(meshes.empty()||nodes.empty()||!root.value("animations").toArray().empty()||
       !root.value("skins").toArray().empty())return -1.;
    // Instanced/custom model extensions may move vertices away from accessor bounds.
    for(const auto& e:root.value("extensionsUsed").toArray()){
        const auto n=e.toString();
        if(n.contains("instanc",Qt::CaseInsensitive)||n.contains("gpu",Qt::CaseInsensitive))return -1.;
    }
    std::vector<double> meshR(size_t(meshes.size()),0.0);
    for(qsizetype i=0;i<meshes.size();++i){
        const auto prims=meshes[i].toObject().value("primitives").toArray();
        if(prims.empty())return -1.;
        for(const auto& prim:prims){
            const auto o=prim.toObject();
            if(!o.value("targets").toArray().empty())return -1.;
            const int pos=o.value("attributes").toObject().value("POSITION").toInt(-1);
            if(pos<0||pos>=acc.size())return -1.;
            const auto a=acc[pos].toObject();
            const auto mn=a.value("min").toArray(),mx=a.value("max").toArray();
            if(!numbers(mn,3)||!numbers(mx,3))return -1.;
            double radius2=0.;
            for(int j=0;j<3;++j){
                const double lo=mn[j].toDouble(),hi=mx[j].toDouble();
                if(lo>hi)return -1.;
                const double r=std::max(std::abs(lo),std::abs(hi));
                if(r>100000.)return -1.;
                radius2+=r*r;
            }
            meshR[size_t(i)]=std::max(meshR[size_t(i)],std::sqrt(radius2));
        }
    }
    // Propagate sphere about local origin through each node. Exact conservative
    // translation + upper bound for scale. Rotation preserves Euclidean radius.
    std::vector<double> memo(size_t(nodes.size()),-2.);
    std::vector<bool> visiting(size_t(nodes.size()),false);
    auto visit=[&](auto&& self,int idx,int depth)->double{
        if(idx<0||idx>=nodes.size()||depth>64||visiting[size_t(idx)])return -1.;
        if(memo[size_t(idx)]!=-2.)return memo[size_t(idx)];
        visiting[size_t(idx)]=true;
        const auto n=nodes[idx].toObject();
        if(n.contains("skin")||!n.value("extensions").toObject().empty())return memo[size_t(idx)]=-1.;
        double r=0.;
        if(n.contains("mesh")){
            const int m=n.value("mesh").toInt(-1);
            if(m<0||m>=int(meshR.size()))return memo[size_t(idx)]=-1.;
            r=meshR[size_t(m)];
        }
        for(const auto& child:n.value("children").toArray()){
            const double b=self(self,child.toInt(-1),depth+1);
            if(b<0.)return memo[size_t(idx)]=-1.;
            r=std::max(r,b);
        }
        double t=0.,scale=1.;
        if(n.contains("matrix")){
            const auto m=n.value("matrix").toArray();
            if(!numbers(m,16)||m[3].toDouble()!=0.||m[7].toDouble()!=0.||
                m[11].toDouble()!=0.||m[15].toDouble()!=1.)return memo[size_t(idx)]=-1.;
            t=std::hypot(m[12].toDouble(),m[13].toDouble(),m[14].toDouble());
            double sum=0.;
            for(int col=0;col<3;++col)for(int row=0;row<3;++row){const double a=m[col*4+row].toDouble();sum+=a*a;}
            scale=std::sqrt(sum);
        }else{
            if(n.contains("translation")){
                const auto a=n.value("translation").toArray();
                if(!numbers(a,3))return memo[size_t(idx)]=-1.;
                t=tripleLength(a);
            }
            if(n.contains("scale")){
                const auto a=n.value("scale").toArray();
                if(!numbers(a,3))return memo[size_t(idx)]=-1.;
                scale=std::max({std::abs(a[0].toDouble()),std::abs(a[1].toDouble()),std::abs(a[2].toDouble())});
            }
            if(n.contains("rotation")){
                const auto a=n.value("rotation").toArray();
                if(!numbers(a,4))return memo[size_t(idx)]=-1.;
                double sum=0.;for(const auto& b:a){const double v=b.toDouble();sum+=v*v;}
                if(std::abs(sum-1.)>0.005)return memo[size_t(idx)]=-1.;
                scale*=1.005; // tolerance for exported rounded quaternions
            }
        }
        visiting[size_t(idx)]=false;
        const double result=t+scale*r;
        return memo[size_t(idx)]=finite(result)?result:-1.;
    };
    double r=*std::max_element(meshR.begin(),meshR.end());
    for(int i=0;i<nodes.size();++i){
        const double a=visit(visit,i,0);
        if(a<0.)return -1.;
        r=std::max(r,a);
    }
    // Keep huge terrain / unfamiliar geometry in the original graph. Pad
    // actual bounds to account for exporter rounding/metadata error.
    return finite(r)&&r>0.&&r<=240. ? r*1.04+4.0 : -1.;
}
}
