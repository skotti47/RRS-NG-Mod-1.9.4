#pragma once
#include <vsg/maths/vec3.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <string>
namespace ngcab {
// Visual approximation only: coefficients are authored for individual vehicles,
// not verified suspension test measurements and never change simulator physics.
struct Profile {double roll,pitch,sway,heave,impulse,frequency,bogieFraction;};
inline Profile profile(const std::string& model){
    if(model=="vl60k")return {.025,.018,.036,.011,1.0,2.1,.30};
    if(model=="vl60pk")return {.024,.018,.035,.010,.97,2.1,.30};
    if(model=="chs2t")return {.021,.015,.029,.008,.88,2.5,.30};
    if(model=="ep1m")return {.017,.013,.024,.007,.76,2.6,.30};
    if(model=="tep70")return {.020,.015,.029,.009,.87,2.25,.31};
    if(model=="tem15")return {.029,.024,.040,.014,1.12,2.8,.29};
    if(model=="ra3-head"||model=="ra3-middle")return {.018,.013,.026,.008,.80,2.6,.34};
    if(model=="cisterns")return {.022,.019,.034,.011,.95,2.6,.32};
    if(model=="dvuxetagki")return {.027,.015,.034,.010,.85,2.25,.34};
    if(model=="imr_pass_rzd")return {.020,.014,.028,.008,.82,2.35,.34};
    return {.020,.015,.030,.009,.9,2.5,.31};
}
inline bool finite(double x){std::uint64_t b;std::memcpy(&b,&x,8);return (b&UINT64_C(0x7ff0000000000000))!=UINT64_C(0x7ff0000000000000);}
inline bool finite(vsg::dvec3 v){return finite(v.x)&&finite(v.y)&&finite(v.z);}
inline double approach(double a,double b,double dt,double tau){return a+(b-a)*(-std::expm1(-dt/tau));}
inline double smoothstep(double a,double b,double v){double t=std::clamp((v-a)/(b-a),0.,1.);return t*t*(3.-2.*t);}
struct Spring {
 double pos=0,vel=0;
 void advance(double target,double hz,double dt,double damping=.82){
   double w=hz*6.283185307179586;
   for(int n=std::max(1,int(std::ceil(dt*120.)));n>0;--n){double h=dt/n;vel+=(w*w*(target-pos)-2*damping*w*vel)*h;pos+=vel*h;dt-=h;}
 }
};
struct Input {
 double dt=0,physicsDt=0,speed=0,lambda=0,neighbor=0,bank=0,travel=0;
 // lambda=observed signed lateral acceleration from vehicle heading/velocity;
 // neighbor=actual relative motion of the adjacent vehicle(s), bounded.
 double longitudinal=0;
 unsigned switches=0; bool valid=true;
};
struct Output {double x=0,y=0,z=0,roll=0,pitch=0,lat=0,lon=0,coupling=0;};
class Dynamics {
 double lat=0,lon=0,coupling=0,phase=0,prevLon=0;Spring sr,sp,sx,sy,kx,kr; double switchSide=1.,pulseSide=1.,pulseAge=1.,pulseScale=0.;
 Output out{};
public:
 void reset(){*this=Dynamics{};}
 Output step(const Input& i,const Profile& p){
  if(!i.valid||!finite(i.dt)||i.dt<=0||i.dt>.25||!finite(i.speed)||!finite(i.lambda)||!finite(i.longitudinal)||!finite(i.neighbor)||!finite(i.bank)){reset();return out;}
  const double dt=i.dt;if(std::abs(i.speed)>90.){reset();return out;}
  const double active=smoothstep(.08,.75,std::abs(i.speed));
  lat=approach(lat,std::clamp(i.lambda+9.80665*i.bank,-2.4,2.4)*active,dt,.38);
  lon=approach(lon,std::clamp(i.longitudinal,-2.2,2.2),dt,.22);
  coupling=approach(coupling,std::clamp(i.neighbor,-.7,.7),dt,.16);
  const double jerk=std::clamp((lon-prevLon)/dt,-3.,3.);prevLon=lon;
  phase=std::fmod(phase+std::max(0.,std::min(i.travel,4.)),10000.);
  const double rough=active*(.30+.70*smoothstep(1.,23.,std::abs(i.speed)));
  // Small distance-based suspension movement: no artificial vibration at rest.
  const double wave=std::sin(phase*.49+.45*std::sin(phase*.113))+.28*std::sin(phase*1.37+1.1);
  // No synthetic pitch or heave on level tangent track. Only lateral rail-level variation.
  const double force=lon+coupling*.65;
  sr.advance(std::clamp(-lat*p.roll+rough*.00165*wave,-.047,.047),1.25,dt);
  // No synthetic nose dip from speed estimates or coupling; grade comes from track geometry.
  sx.advance(std::clamp(-lat*p.sway+rough*.0045*wave,-.060,.060),1.5,dt);
  sy.advance(std::clamp(-force*.015,-.022,.022),1.35,dt,.95);
  // Switch impacts are short lateral suspension responses, never a vertical pit.
  if(i.switches&&active>.05){
      const double scale=p.impulse*std::clamp(.56+std::abs(i.speed)/24.,.56,1.55)*std::min(2u,i.switches);
      pulseSide=std::abs(lat)>.045?((lat<0)?-1.:1.):switchSide; switchSide=-pulseSide; pulseScale=std::clamp(scale,.0,1.65); pulseAge=0.;
      // Deliberately no instantaneous velocity impulse.
  }
  pulseAge=std::min(1.,pulseAge+dt); const double e=pulseAge<.65?std::pow(std::sin(3.141592653589793*pulseAge/.65),2.):0.; kx.advance(pulseSide*.007*pulseScale*e,2.1,dt,.95);kr.advance(0.,2.1,dt,.95);
  out={std::clamp(.52*sx.pos+kx.pos,-.04,.04),.52*std::clamp(sy.pos,-.06,.06),0.,std::clamp(.46*sr.pos,-.027,.027),0.,lat,lon,coupling};return out;
 }
};
inline double relativeContribution(double delta,double massRatio){
 if(!finite(delta)||!finite(massRatio))return 0;
 const double dead=.008;double d=std::max(0.,std::abs(delta)-dead);
 return std::clamp(std::copysign(d,delta)*std::clamp(massRatio,.12,1.8),-.7,.7);
}
inline bool crossing(vsg::dvec3 a,vsg::dvec3 b,vsg::dvec3 point,vsg::dvec3 tangent){
 if(!finite(a)||!finite(b)||!finite(point)||!finite(tangent))return false;
 const auto d=b-a;const double len2=vsg::length2(d);
 if(len2<.000001||len2>144.||std::abs(vsg::dot(d,tangent))/std::sqrt(len2)<.65)return false;
 const double x=vsg::dot(a-point,tangent),y=vsg::dot(b-point,tangent);
 if(!((x<0&&y>=0)||(x>0&&y<=0)))return false;
 auto cross=a+d*(x/(x-y));auto e=cross-point;
 return e.x*e.x+e.y*e.y<.56*.56&&std::abs(e.z)<.65;
}
}
