#pragma once
#include <cmath>
#include <algorithm>
namespace ngvisual {
// Visual animations only. Position, actual speed, physics, signal states and sound are independent.
inline unsigned band(double dist2,bool focus){if(focus||!std::isfinite(dist2)||dist2<180.*180.)return 0;if(dist2<600.*600.)return 1;if(dist2<1200.*1200.)return 2;return 3;}
inline double period(unsigned b){return b==0?0.:b==1?.05:b==2?.10:.25;}
struct Cadence {
 unsigned last=4;double elapsed=0.;
 bool advance(double dt,unsigned b,double& tickDt){
  elapsed+=std::clamp(dt,0.,.25);const bool changed=b!=last;last=b;
  if(!changed&&elapsed<period(b))return false;
  tickDt=std::min(.25,elapsed);elapsed=0.;return true;
 }
};
}