
#pragma once
#include "Route.h"
#include "Logger.h"
#include <QDataStream>
#include <QFile>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QIODevice>
#include <vsg/app/Viewer.h>
#include <vsg/nodes/CullGroup.h>
#include <vsg/nodes/Switch.h>
#include <vsg/nodes/StateGroup.h>
#include <vsg/core/Visitor.h>
#include <vsg/io/read.h>
#include <vsg/utils/ComputeBounds.h>
#include <map>
#include <memory>
#include <limits>
#include <array>
#include <vector>
#include <chrono>
#include <cmath>
#include <algorithm>
namespace ngturnout {
constexpr int stages=25;
struct State { QString name; qint8 fwd=0,bwd=0; std::array<QString,4> ports; };
inline bool readState(QByteArray data,State& val,bool full) {
    QDataStream ds(&data,QIODevice::ReadOnly);
    ds>>val.name;
    if(full) for(auto& port:val.ports){bool present=false;ds>>present;if(present){qint8 orient=0;ds>>orient>>port;if((orient!=1&&orient!=-1)||port.isEmpty())return false;}}
    ds>>val.fwd>>val.bwd;
    return ds.status()==QDataStream::Ok&&ds.atEnd()&&!val.name.isEmpty()&&std::abs(int(val.fwd))<=4&&std::abs(int(val.bwd))<=4;
}
using Ends=std::array<vsg::dvec3,2>;
inline bool readTrajectoryEnds(QByteArray& bytes,QString& name,Ends& ends){
    QDataStream ds(&bytes,QIODevice::ReadOnly);double len=0.;bool busy=false,inRoute=false;quint32 count=0;
    ds>>name>>len>>busy>>inRoute>>count;
    if(ds.status()!=QDataStream::Ok||!count||count>100000||name.isEmpty())return false;
    for(quint32 i=0;i<count;i++){
        QByteArray segment;ds>>segment;if(ds.status()!=QDataStream::Ok)return false;
        if(i==0||i==count-1){QDataStream ts(&segment,QIODevice::ReadOnly);double a,b,c,d,e,f;ts>>a>>b>>c>>d>>e>>f;
            if(ts.status()!=QDataStream::Ok||!std::isfinite(a)||!std::isfinite(b)||!std::isfinite(c)||!std::isfinite(d)||!std::isfinite(e)||!std::isfinite(f))return false;
            if(i==0)ends[0]=vsg::dvec3(a,b,c);if(i==count-1)ends[1]=vsg::dvec3(d,e,f);
        }
    }
    return ds.atEnd();
}
inline bool readSnapshot(QByteArray& data,std::map<QString,State>& result,std::map<QString,Ends>& endpoints) {
    if(data.size()>64*1024*1024)return false;
    QDataStream ds(&data,QIODevice::ReadOnly);QString route;ds>>route;
    auto skip=[&](){quint32 n=0;ds>>n;if(n>200000)return false;for(quint32 i=0;i<n;++i){QByteArray entry;ds>>entry;if(ds.status()!=QDataStream::Ok)return false;}return true;};
    if(!skip())return false;
    quint32 trajectories=0;ds>>trajectories;if(trajectories>200000)return false;
    for(quint32 i=0;i<trajectories;i++){QByteArray entry;ds>>entry;if(ds.status()!=QDataStream::Ok)return false;QString name;Ends ends;if(readTrajectoryEnds(entry,name,ends))endpoints.emplace(name,ends);}

    quint32 n=0;ds>>n;if(n>200000)return false;
    std::map<QString,State> candidate;
    for(quint32 i=0;i<n;++i){QByteArray blob;ds>>blob;State s;if(ds.status()!=QDataStream::Ok||!readState(blob,s,true)||!candidate.emplace(s.name,s).second)return false;}
    if(ds.status()!=QDataStream::Ok||!ds.atEnd())return false;
    result=std::move(candidate);return true;
}
inline int phaseFor(qint8 state){return state<0?stages-1:0;}
class Visuals {
    struct Part {
        std::vector<QString> blades;
        std::array<vsg::ref_ptr<vsg::Node>,stages> states;
        std::vector<vsg::ref_ptr<vsg::Node>> distinct;
    };
    struct Family {
        QString base;
        std::map<int,Part> parts;
        vsg::ref_ptr<vsg::Node> staticNode;
        vsg::dsphere bound;
        bool failed=false,ready=false,shareMaterial=false;
        double lastNear=-1.0;
        unsigned materialReused=0,materialsTotal=0;
        vsg::ref_ptr<vsg::Group> buildGraph;
    };
    struct Binding {
        QString name,plus,minus;
        std::array<double,3> pos{},rot{};
        int part=0;
        bool forward=true,verified=false,registered=false,anchorKnown=false,urgent=false;
        vsg::dvec3 anchor;
        double phase=0.;
        int target=0,display=0;
        vsg::ref_ptr<vsg::Switch> gate;
    };
    struct Placement {
        Family* family=nullptr;
        std::map<int,Binding*> matches;
        vsg::dvec3 position;
        vsg::ref_ptr<vsg::Options> options;
        vsg::ref_ptr<vsg::Switch> outer;
        vsg::ref_ptr<vsg::Node> animated;
        bool wanted=false;
    };
    struct Retired {double until;vsg::ref_ptr<vsg::Node> node;};
    QString route;
    std::map<std::string,Family> families;
    std::map<std::string,std::vector<Binding>> bindings;
    std::multimap<QString,Binding*> byName;
    std::vector<Binding*> active;
    bool snapshotReady=false;
    std::vector<Placement> placements;
    std::vector<Retired> retired;
    double streamTime=0.,nextScan=0.,nextLoad=0.;
    Family* queuedFamily=nullptr;
    vsg::ref_ptr<vsg::Options> queuedOptions;
    size_t loadedFamilies=0;
    static constexpr double prefetch=650.,retain=900.,waitEvict=25.;
    static bool vector3(QJsonValue v,std::array<double,3>& out){
        auto a=v.toArray();if(a.size()!=3)return false;
        for(int i=0;i<3;i++){if(!a[i].isDouble())return false;out[i]=a[i].toDouble();if(!std::isfinite(out[i]))return false;}
        return true;
    }
    static bool pathValid(const QString& s){return s.startsWith("ng_turnouts/")&&!s.contains("..")&&!s.contains('\\')&&s.endsWith(".gltf")&&s.count('/')==1;}
    struct MaterialGroups : public vsg::Visitor {
        std::vector<vsg::StateGroup*> groups;
        void apply(vsg::Node& node) override { node.traverse(*this); }
        void apply(vsg::StateGroup& group) override {
            if(!group.stateCommands.empty())groups.push_back(&group);
            group.traverse(*this);
        }
    };
    static bool reuseMaterial(vsg::Node& source,vsg::Node& target){
        MaterialGroups a,b;source.accept(a);target.accept(b);
        if(a.groups.empty()||a.groups.size()!=b.groups.size())return false;
        for(size_t i=0;i<a.groups.size();++i){
            auto& x=a.groups[i]->stateCommands;auto& y=b.groups[i]->stateCommands;
            if(x.size()!=y.size())return false;
            for(size_t j=0;j<x.size();++j)if(!x[j]||!y[j]||typeid(*x[j])!=typeid(*y[j]))return false;
        }
        // Generator explicitly verifies one identical authored material across phases.
        // Geometry stays in separate draw nodes; only immutable material bindings are shared.
        for(size_t i=0;i<a.groups.size();++i)b.groups[i]->stateCommands=a.groups[i]->stateCommands;
        return true;
    }
    void resetFamily(Family& family){
        family.ready=false;family.staticNode={};family.buildGraph={};family.materialReused=family.materialsTotal=0;
        for(auto& entry:family.parts){entry.second.distinct.clear();entry.second.states.fill({});}
    }
    // A single mesh read and compile per budgeted step. Keep the original route
    // model visible until the complete family is ready; never block route load.
    void loadStep(Family& family,vsg::ref_ptr<vsg::Options> opt,vsg::ref_ptr<vsg::Viewer> viewer){
        if(family.failed||family.ready||!viewer||!viewer->compileManager)return;
        try{
            if(!family.buildGraph)family.buildGraph=vsg::Group::create();
            auto loadOne=[&](const QString& name,bool blade){
                auto node=vsg::read_cast<vsg::Node>((route+"/"+name).toStdString(),opt);
                if(!node)throw std::runtime_error("missing turnout phase");
                if(blade){if(family.shareMaterial&&family.staticNode&&reuseMaterial(*family.staticNode,*node))++family.materialReused;++family.materialsTotal;}
                auto compile=viewer->compileManager->compile(node);if(!compile)throw std::runtime_error("turnout phase compile failed");
                updateViewer(*viewer,compile);
                family.buildGraph->addChild(node);return node;
            };
            if(!family.staticNode){family.staticNode=loadOne(family.base,false);return;}
            for(auto& entry:family.parts){
                auto& part=entry.second;if(part.distinct.size()>=part.blades.size())continue;
                part.distinct.push_back(loadOne(part.blades[part.distinct.size()],true));
                if(part.distinct.size()==part.blades.size())for(int i=0;i<stages;i++){const auto k=static_cast<size_t>(std::lround(double(i)*(part.distinct.size()-1)/(stages-1)));part.states[i]=part.distinct[k];}
                return;
            }
            auto bb=vsg::visit<vsg::ComputeBounds>(family.buildGraph).bounds;if(!bb)throw std::runtime_error("turnout bounds missing");
            const auto center=(bb.min+bb.max)*.5;family.bound=vsg::dsphere(center,vsg::length(bb.max-bb.min)*.5+.2);
            family.buildGraph={};family.ready=true;++loadedFamilies;
            if(family.shareMaterial)LOG_INFO("NG turnout material sharing: %u/%u phases reuse base bindings (%llu parts)",family.materialReused,family.materialsTotal,(unsigned long long)family.parts.size());
            LOG_INFO("NG turnout stream ready: %s (%llu resident families)",family.base.toStdString().c_str(),(unsigned long long)loadedFamilies);
        }catch(const std::exception& e){family.failed=true;resetFamily(family);LOG_WARN("NG turnout assets rejected: %s",e.what());}
    }
    static void setDisplay(Binding& b,int stage){if(stage==b.display)return;b.display=stage;if(b.gate)b.gate->setSingleChildOn(static_cast<size_t>(stage));}
    void attach(Placement& p){
        auto& fam=*p.family;if(p.animated||!fam.ready||!snapshotReady)return;
        for(const auto& item:p.matches)if(!item.second->verified)return;
        auto group=vsg::CullGroup::create(fam.bound);group->addChild(fam.staticNode);
        for(auto& entry:fam.parts){
            auto found=p.matches.find(entry.first);auto& part=entry.second;
            if(found==p.matches.end()){group->addChild(part.states[0]);continue;}
            auto* b=found->second;b->gate=vsg::Switch::create();
            for(int i=0;i<stages;i++)b->gate->addChild(i==b->display,part.states[i]);
            group->addChild(b->gate);b->urgent=false;
        }
        p.animated=group;p.outer->children[1].node=group;p.outer->setSingleChildOn(1);
    }
    void detach(Placement& p){
        if(!p.animated)return;
        p.outer->setSingleChildOn(0);retired.push_back({streamTime+5.,p.animated});
        p.outer->children[1].node=vsg::Group::create();p.animated={};
        for(auto& item:p.matches){auto& b=*item.second;b.gate={};b.phase=b.target;b.display=b.target;}
    }
    void stream(double dt,const vsg::dvec3& eye,vsg::ref_ptr<vsg::Viewer> viewer){
        if(!snapshotReady)return;
        streamTime+=std::clamp(dt,0.,.20);
        if(!std::isfinite(eye.x)||!std::isfinite(eye.y)||!std::isfinite(eye.z))return;
        if(streamTime>=nextScan){
            nextScan=streamTime+.20;queuedFamily=nullptr;queuedOptions={};double best=std::numeric_limits<double>::infinity();
            for(auto& p:placements){
                const auto d=p.position-eye;double d2=vsg::dot(d,d);bool anchored=false,urgent=false;
                for(auto& item:p.matches){const auto& b=*item.second;urgent=urgent||b.urgent;if(!b.anchorKnown)continue;const auto a=b.anchor-eye;auto a2=vsg::dot(a,a);if(!anchored||a2<d2)d2=a2;anchored=true;}

                p.wanted=d2<=prefetch*prefetch||(p.wanted&&d2<=retain*retain);
                if(!p.wanted){detach(p);continue;}
                p.family->lastNear=streamTime;
                if(p.family->ready){attach(p);continue;}
                const double priority=urgent?d2-100000000.:d2;
                if(!p.family->failed&&priority<best){best=priority;queuedFamily=p.family;queuedOptions=p.options;}
            }
            // Evict only after every placement of a family has left the buffer.
            // Detached scene nodes survive additional frames before references drop.
            for(auto& item:families){auto& f=item.second;if((f.ready||f.buildGraph)&&f.lastNear>=0.&&streamTime-f.lastNear>waitEvict){
                if(f.ready&&loadedFamilies)--loadedFamilies;
                resetFamily(f);f.lastNear=-1.;
            }}
            retired.erase(std::remove_if(retired.begin(),retired.end(),[&](const Retired& r){return r.until<=streamTime;}),retired.end());
        }
        if(queuedFamily&&streamTime>=nextLoad){nextLoad=streamTime+.055;loadStep(*queuedFamily,queuedOptions,viewer);}
    }
public:
    explicit Visuals(const std::string& path,bool allowComposite=true):route(QString::fromUtf8(path.c_str())){
        QFile file(route+"/ng_turnouts.json");if(!file.open(QIODevice::ReadOnly)||file.size()>2*1024*1024)return;
        auto obj=QJsonDocument::fromJson(file.readAll()).object();if(obj.value("version").toInt()!=1)return;
        const auto fam=obj.value("families").toObject();unsigned skippedComposite=0;
        for(auto it=fam.begin();it!=fam.end();++it){
            Family f;auto a=it.value().toObject();f.shareMaterial=a.value("shareMaterial").toBool(false);f.base=a.value("base").toString();if(!pathValid(f.base))continue;
            auto readPart=[&](int id,QJsonArray blades){
                if(id<0||id>=64||f.parts.count(id)||(blades.size()!=stages&&blades.size()!=13))return false;
                Part part;for(const auto& v:blades){auto path=v.toString();if(!pathValid(path))return false;part.blades.push_back(path);}f.parts.emplace(id,std::move(part));return true;
            };
            bool valid=true;auto parts=a.value("parts").toArray();
            if(!parts.isEmpty()&&!allowComposite){++skippedComposite;continue;}
            if(parts.isEmpty())valid=readPart(0,a.value("blades").toArray());
            else {if(parts.size()>32)continue;for(const auto& v:parts){auto p=v.toObject();if(!p.value("id").isDouble()||!readPart(p.value("id").toInt(-1),p.value("blades").toArray())){valid=false;break;}}}
            if(valid&&!f.parts.empty())families.emplace(it.key().toStdString(),std::move(f));
        }
        if(skippedComposite)LOG_INFO("NG composite turnouts: %u families retain original static scenery (memory profile)",skippedComposite);
        for(const auto& item:obj.value("bindings").toArray()){
            auto a=item.toObject();auto label=a.value("label").toString().toStdString();if(!families.count(label))continue;
            Binding b;b.name=a.value("name").toString();b.plus=a.value("plus").toString();b.minus=a.value("minus").toString();const auto dir=a.value("direction").toString();
            if(b.name.isEmpty()||b.plus.isEmpty()||b.minus.isEmpty()||b.plus==b.minus||(dir!="fwd"&&dir!="bwd")||!vector3(a.value("position"),b.pos)||!vector3(a.value("rotation"),b.rot))continue;
            b.part=a.value("part").toInt(0);if(!families.at(label).parts.count(b.part))continue;
            b.forward=dir=="fwd";bindings[label].push_back(std::move(b));
        }
    }
    bool hasBindings()const{return !byName.empty();}
    vsg::ref_ptr<vsg::Node> instance(const std::string& label,const RouteObjectTransform& t,vsg::ref_ptr<vsg::Options> opt,vsg::ref_ptr<vsg::Node> fallback){
        auto it=bindings.find(label);if(it==bindings.end()||!fallback)return {};
        std::map<int,Binding*> matches;
        for(auto& candidate:it->second){
            bool match=true;for(int i=0;i<3;i++)match=match&&std::abs(t.translation[i]-candidate.pos[i])<.025&&std::abs(t.rotation_deg[i]-candidate.rot[i])<.01;
            if(match){if(candidate.registered||!matches.emplace(candidate.part,&candidate).second)return {};}
        }
        if(matches.empty())return {};
        auto outer=vsg::Switch::create();outer->addChild(true,fallback);outer->addChild(false,vsg::Group::create());
        Placement p;p.family=&families.at(label);p.matches=std::move(matches);p.position=vsg::dvec3(t.translation);p.options=opt;p.outer=outer;
        for(auto& item:p.matches){item.second->registered=true;byName.emplace(item.second->name,item.second);}
        placements.push_back(std::move(p));return outer;
    }
    void disconnect(){snapshotReady=false;active.clear();for(auto& it:byName)it.second->verified=false;}
    void snapshot(QByteArray& bytes){
        std::map<QString,State> data;std::map<QString,Ends> ends;if(!readSnapshot(bytes,data,ends)){LOG_WARN("NG turnout snapshot rejected");return;}
        active.clear();size_t ok=0;
        for(auto& it:byName){auto& b=*it.second;b.verified=false;auto s=data.find(it.first);
            if(s==data.end())continue;const int k=b.forward?0:2;
            if(s->second.ports[k]!=b.plus||s->second.ports[k+1]!=b.minus)continue;
            const auto state=b.forward?s->second.fwd:s->second.bwd;if(!state)continue;
            b.verified=true;b.anchorKnown=false;b.urgent=false;
            auto p=ends.find(b.plus),m=ends.find(b.minus);
            if(p!=ends.end()&&m!=ends.end()){double best=1.0;for(auto& x:p->second)for(auto& y:m->second){auto d=x-y;auto d2=vsg::dot(d,d);if(d2<best){best=d2;b.anchor=(x+y)*.5;b.anchorKnown=true;}}}
            b.target=phaseFor(state);b.phase=b.target;setDisplay(b,b.target);++ok;
        }
        snapshotReady=true;LOG_INFO("NG turnout snapshot: %llu/%llu blades synchronized, signed state authoritative",(unsigned long long)ok,(unsigned long long)byName.size());
    }
    void event(QByteArray& bytes){
        if(!snapshotReady)return;State s;if(!readState(bytes,s,false))return;
        auto range=byName.equal_range(s.name);
        for(auto it=range.first;it!=range.second;++it){auto& b=*it->second;if(!b.verified)continue;const auto state=b.forward?s.fwd:s.bwd;if(!state)continue;const int p=phaseFor(state);if(b.target==p)continue;
            b.target=p;if(!b.gate){b.phase=p;b.display=p;b.urgent=true;continue;}if(std::find(active.begin(),active.end(),&b)==active.end())active.push_back(&b);
            LOG_INFO("NG turnout event: %s %s state=%d target=%d",s.name.toStdString().c_str(),b.forward?"fwd":"bwd",int(state),p);
        }
    }
    void tick(double dt,const vsg::dvec3& eye,vsg::ref_ptr<vsg::Viewer> viewer){
        stream(dt,eye,viewer);
        if(active.empty())return;
        const double step=std::clamp(dt,0.,.1)*(stages-1)/.70;
        for(size_t i=0;i<active.size();){
            auto& b=*active[i];if(!b.gate){b.phase=b.target;b.display=b.target;active[i]=active.back();active.pop_back();continue;}if(b.phase<b.target)b.phase=std::min(double(b.target),b.phase+step);else b.phase=std::max(double(b.target),b.phase-step);
            setDisplay(b,std::clamp(int(std::lround(b.phase)),0,stages-1));
            if(b.phase==b.target){LOG_INFO("NG turnout settled: %s %s phase=%d",b.name.toStdString().c_str(),b.forward?"fwd":"bwd",b.target);active[i]=active.back();active.pop_back();}
            else ++i;
        }
    }
};
}
