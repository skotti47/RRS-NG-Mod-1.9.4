#pragma once
#include "NgCabMotionMath.h"
#include "NgCabPoseFilter.h"
#include "VehiclesHandler.h"
#include "filesystem.h"
#include <QFile>
#include <QDir>
#include <QDomDocument>
#include <QString>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <array>
namespace ngcab {
inline bool safeName(QString s){return !s.isEmpty()&&s.size()<180&&!s.contains('/')&&!s.contains('\\')&&s!="."&&s!=".."&&!s.contains(':');}
inline QDomDocument xml(QString name){
 QDomDocument d;QFile f(name);if(f.open(QIODevice::ReadOnly)){d.setContent(&f);}return d;
}
inline QString field(const QDomElement& n,const char* key){return n.firstChildElement(QString::fromLatin1(key)).text().trimmed();}
struct SwitchPoint {vsg::dvec3 pos,tangent;};
class SwitchIndex {
 std::unordered_map<uint64_t,std::vector<SwitchPoint>> grid;
 static int cell(double v){return int(std::floor(v/32.));}
 static uint64_t key(int x,int y){return (uint64_t(uint32_t(x))<<32)|uint32_t(y);}
 struct Endpoints{vsg::dvec3 first,second,penult,last;bool ok=false;};
 static Endpoints readEndpoints(QString file){
  QFile f(file);Endpoints e;if(!f.open(QIODevice::ReadOnly))return e;vsg::dvec3 prev{};int n=0;
  while(!f.atEnd()){auto a=f.readLine().simplified().split(' ');if(a.size()<3)continue;
   bool b0,b1,b2;vsg::dvec3 p(a[0].toDouble(&b0),a[1].toDouble(&b1),a[2].toDouble(&b2));if(!b0||!b1||!b2||!finite(p))continue;
   if(n==0)e.first=p;else if(n==1)e.second=p;else if(vsg::length2(p-prev)<1e-10)continue;
   e.penult=prev;e.last=p;prev=p;++n;
  }
  e.ok=n>=2&&vsg::length2(e.second-e.first)>.000001&&vsg::length2(e.last-e.penult)>.000001;return e;
 }
public:
 size_t count=0;
 void load(QString route){
  grid.clear();count=0;auto doc=xml(QDir(route).filePath("topology/topology.xml"));auto root=doc.documentElement();
  QHash<QString,Endpoints> files;
  auto ep=[&](QString name)->Endpoints{if(!safeName(name))return {};if(files.contains(name))return files.value(name);auto f=QDir(route).filePath("topology/trajectories/"+name+".traj");auto r=readEndpoints(f);files.insert(name,r);return r;};
  for(auto s=root.firstChildElement("Switch");!s.isNull();s=s.nextSiblingElement("Switch")){
    auto fm=field(s,"fwdMinusTraj"),bm=field(s,"bwdMinusTraj");if(fm.isEmpty()&&bm.isEmpty())continue;
    std::vector<SwitchPoint> pts;
    for(const auto& item:std::array<std::pair<QString,bool>,4>{{{field(s,"fwdPlusTraj"),true},{fm,true},{field(s,"bwdPlusTraj"),false},{bm,false}}}){
      auto e=ep(item.first);if(!e.ok)continue;pts.push_back(item.second?SwitchPoint{e.first,vsg::normalize(e.second-e.first)}:SwitchPoint{e.last,vsg::normalize(e.last-e.penult)});
    }
    // Real turnout: at least three connected endpoints at the same location.
    if(pts.size()<3)continue;size_t best=0;int hits=0;
    for(size_t i=0;i<pts.size();i++){int n=0;for(auto& pt:pts)if(vsg::length2(pt.pos-pts[i].pos)<1.0)++n;if(n>hits){best=i;hits=n;}}
    if(hits<3)continue;auto p=pts[best];grid[key(cell(p.pos.x),cell(p.pos.y))].push_back(p);++count;
  }
 }
 unsigned crossings(vsg::dvec3 a,vsg::dvec3 b)const{
  if(!finite(a)||!finite(b)||vsg::length2(b-a)>144.)return 0;
  unsigned hit=0;for(int x=cell(std::min(a.x,b.x)-1);x<=cell(std::max(a.x,b.x)+1);x++)for(int y=cell(std::min(a.y,b.y)-1);y<=cell(std::max(a.y,b.y)+1);y++){
   auto i=grid.find(key(x,y));if(i==grid.end())continue;for(auto& p:i->second)if(crossing(a,b,p.pos,p.tangent))++hit;
  }return std::min(hit,1u); // duplicate topology references cannot make a double impact
 }
};
struct Mass {double empty=0,payload=0,length=0,knownCoeff=-1;};
class ConsistMass {
 std::unordered_map<std::string,Mass> cache;std::vector<std::pair<std::string,double>> local;
 std::vector<Mass> masses;bool localMatch=false;
 static std::string id(QString dir,QString conf){if(conf.endsWith(".xml",Qt::CaseInsensitive))conf.chop(4);return (dir.toLower()+"/"+conf.toLower()).toStdString();}
 Mass read(const simulator_vehicle_info_t& v,QString root){
  auto dir=v.vehicle_config_dir,conf=v.vehicle_config_file;if(!safeName(dir)||!safeName(conf))return {};
  auto k=id(dir,conf);auto found=cache.find(k);if(found!=cache.end())return found->second;
  if(!conf.endsWith(".xml",Qt::CaseInsensitive))conf+=".xml";auto doc=xml(QDir(root).filePath(dir+"/"+conf));auto section=doc.documentElement().firstChildElement("Vehicle");
  Mass m;bool ok=false;m.empty=field(section,"EmptyMass").toDouble(&ok);if(!ok||!finite(m.empty)||m.empty<1000||m.empty>300000)m.empty=0;
  m.payload=field(section,"PayloadMass").toDouble(&ok);if(!ok||!finite(m.payload)||m.payload<0||m.payload>200000)m.payload=0;
  m.length=v.vehicle_length;cache.emplace(k,m);return m;
 }
public:
 void load(const simulator_vehicles_info_t& info,const std::string& consist,QString vehiclesDir,QString trainsDir){
  masses.clear();local.clear();localMatch=false;
  if(!consist.empty()){auto name=QString::fromStdString(consist);if(safeName(name)){
   auto doc=xml(QDir(trainsDir).filePath(name+".xml"));auto d=doc.documentElement();bool good=true;
   for(auto r=d.firstChildElement("Vehicle");!r.isNull();r=r.nextSiblingElement("Vehicle")){
    auto a=field(r,"ModuleConfigDir"),b=field(r,"ModuleConfig");bool ok;int n=field(r,"Count").toInt(&ok);if(!ok)n=1;
    double payload=field(r,"PayloadCoeff").toDouble(&ok);if(!ok||!finite(payload)||payload<0||payload>1||n<1||n>500||!safeName(a)||!safeName(b)||local.size()+n>1000){good=false;break;}
    for(int i=0;i<n;++i)local.emplace_back(id(a,b),payload);
   }
   localMatch=good&&local.size()==info.vehicles.size()&&!local.empty();if(localMatch)for(size_t i=0;i<local.size();++i)if(local[i].first!=id(info.vehicles[i].vehicle_config_dir,info.vehicles[i].vehicle_config_file)){localMatch=false;break;}
  }}
  masses.reserve(info.vehicles.size());for(size_t i=0;i<info.vehicles.size();i++){auto m=read(info.vehicles[i],vehiclesDir);if(localMatch)m.knownCoeff=local[i].second;masses.push_back(m);}
 }
 bool verified()const{return localMatch;}
 double totalMass()const{double total=0;for(size_t i=0;i<masses.size();++i)total+=mass(i);return total;}
 size_t size()const{return masses.size();}
 double mass(size_t i)const{if(i>=masses.size()||masses[i].empty<=0)return 0;auto m=masses[i];return m.empty+(m.knownCoeff>=0?m.payload*m.knownCoeff:0);}
};
class Effect {
 SwitchIndex switches;ConsistMass masses;bool loaded=false;
 Dynamics dynamics; PoseFilter poseFilter; int lastVehicle=-1,lastCab=-1;vsg::dvec3 oldVel{},oldForward{},oldPosition{},oldBogies[2]{};
 double accum=0,sampleElapsed=0,sampledLong=0,sampledLat=0,sampledCoupling=0,sampledBank=0,oldSpeed=0;unsigned pending=0;bool initialized=false;
public:
 size_t switchCount()const{return switches.count;}
 bool knownLoads()const{return masses.verified();} bool ready()const{return loaded;} double totalMass()const{return masses.totalMass();}
 unsigned lastHits=0;uint64_t hitsTotal=0;double speed=0;
 PoseFilter& ridePose(){return poseFilter;} void reset(){dynamics.reset();poseFilter.reset();lastVehicle=-1;lastCab=-1;initialized=false;accum=0;sampleElapsed=0;pending=0;oldSpeed=0;speed=0;sampledLong=sampledLat=sampledCoupling=sampledBank=0;lastHits=0;}
 void prepare(VehiclesHandler& h,const std::string& route,const std::string& consist){
   if(loaded)return;
   if(route.empty()||h.getVehiclesInfo().vehicles.empty())return;
   const auto& fs=FileSystem::getInstance();
   switches.load(QString::fromStdString(route));
   masses.load(h.getVehiclesInfo(),consist,QString::fromStdString(fs.getVehiclesDir()),QString::fromStdString(fs.getTrainsDir()));
   loaded=true;
 }
 Output update(VehiclesHandler& h,double dt,bool valid,const std::string& route,const std::string& consist){
   if(!valid||!finite(dt)||dt<=0||dt>.25){reset();return {};}
   prepare(h,route,consist);const auto& vs=h.getVehicles();const auto& info=h.getVehiclesInfo().vehicles;int idx=h.getCurrentVehicleIndex();
   if(idx<0||size_t(idx)>=vs.size()||size_t(idx)>=info.size()){reset();return {};}
   const auto& v=vs[idx];auto cab=v.current_cabine_idx;if(cab>=v.driver_dir.size()||!finite(v.position)||!finite(v.velocity)||!finite(v.orth)||!finite(v.right)){reset();return {};}
   auto type=info[idx].vehicle_config_dir.toLower().toStdString();auto p=profile(type);const double angle=v.driver_dir[cab];
   auto f=v.orth*std::cos(angle)-v.right*std::sin(angle),r=v.right*std::cos(angle)+v.orth*std::sin(angle);
   double len=std::clamp(info[idx].vehicle_length,3.,35.);vsg::dvec3 bogies[2]={v.position+v.orth*(len*p.bogieFraction),v.position-v.orth*(len*p.bogieFraction)};
   speed=vsg::dot(v.velocity,f);if(!finite(speed)||std::abs(speed)>90.){reset();return {};}
   if(lastVehicle!=idx||lastCab!=int(cab)||!initialized||vsg::length2(v.position-oldPosition)>400.){
      reset();lastVehicle=idx;lastCab=int(cab);oldVel=v.velocity;oldForward=f;oldPosition=v.position;oldBogies[0]=bogies[0];oldBogies[1]=bogies[1];oldSpeed=speed;initialized=true;return {};
   }
   accum+=dt;sampleElapsed+=dt*std::clamp(double(h.getSpeedFactor()),1.,8.);
   double travel=std::abs(speed)*dt*std::clamp(double(h.getSpeedFactor()),1.,8.);
   lastHits=0;
   if(accum>=.075){
     const double sampleDt=std::max(.03,sampleElapsed);
     sampledLong=(speed-oldSpeed)/sampleDt;
     // Heading trace supplies lateral acceleration even when underlying velocity is interpolated.
     // Blend with actual velocity-vector derivative to avoid treating every network sample as a bump.
     const double turn=vsg::dot(f-oldForward,r)/sampleDt;
     sampledLat=.68*turn*(speed+oldSpeed)*.5+.32*vsg::dot(v.velocity-oldVel,r)/sampleDt;
     sampledBank=r.z;sampledCoupling=0;
     const double my=masses.mass(size_t(idx));for(int j:{v.prev_vehicle,v.next_vehicle}){
       if(j<0||size_t(j)>=vs.size()||vs[j].train_id!=v.train_id||!finite(vs[j].velocity))continue;
       auto delta=vsg::dot(vs[j].velocity-v.velocity,f);double m=masses.mass(size_t(j));
       sampledCoupling+=relativeContribution(delta,(m>0&&my>0)?m/my:.45);
     }
     if(std::abs(speed)>.12){lastHits=switches.crossings(oldBogies[0],bogies[0])+switches.crossings(oldBogies[1],bogies[1]);hitsTotal+=lastHits;pending+=lastHits;}
     oldVel=v.velocity;oldForward=f;oldPosition=v.position;oldSpeed=speed;oldBogies[0]=bogies[0];oldBogies[1]=bogies[1];accum=sampleElapsed=0;
   }
   Input input{dt,dt,speed,sampledLat,sampledCoupling,sampledBank,travel,sampledLong,pending,true};pending=0;
   return dynamics.step(input,p);
 }
};
}
