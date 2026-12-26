#pragma once
#include "NgCabMotionMath.h"
namespace ngcab {
struct Pose { vsg::dvec3 position{}, forward{0,1,0}, right{1,0,0}, up{0,0,1}; };
// Visual head/body stabilization. No change to physical coordinates, velocity,
// topology, exterior cameras, or manual mouse look. Limit lag on actual grades.
struct PoseFilter {
 bool ready=false; Pose previous{},output{}; double vz=0.,yaw=0.,yawRate=0.,pitch=0.,roll=0.; vsg::dvec3 planarVelocity{}; bool planarReady=false;
 double rawZRate=0.,filteredZRate=0.,rawAngleRate=0.,filteredAngleRate=0.;
 void reset(){*this=PoseFilter{};}
 static double angle(vsg::dvec3 a,vsg::dvec3 b){return std::acos(std::clamp(vsg::dot(a,b),-1.,1.));}
 Pose step(Pose raw,double dt,bool valid){
  if(!valid||!finite(dt)||dt<=0||dt>.25||!finite(raw.position)||!finite(raw.forward)||!finite(raw.up)||vsg::length2(raw.forward)<.5||vsg::length2(raw.up)<.5){reset();return raw;}
  raw.forward=vsg::normalize(raw.forward);raw.right=vsg::normalize(vsg::cross(raw.forward,raw.up));raw.up=vsg::normalize(vsg::cross(raw.right,raw.forward));
  const double ry=std::atan2(raw.forward.x,raw.forward.y),rp=std::asin(std::clamp(raw.forward.z,-1.,1.)); const vsg::dvec3 r0(std::cos(ry),-std::sin(ry),0.); const auto u0=vsg::normalize(vsg::cross(r0,raw.forward)); const double rr=std::atan2(vsg::dot(raw.right,u0),vsg::dot(raw.right,r0)); if(!ready||vsg::length2(raw.position-previous.position)>100.||angle(raw.forward,previous.forward)>1.0){ready=true;previous=output=raw;vz=0;yaw=ry;yawRate=0.;planarVelocity={};planarReady=false;pitch=rp;roll=rr;return output;}
  Pose old=output;const double rawVz=(raw.position.z-previous.position.z)/dt;
  vz=approach(vz,std::clamp(rawVz,-3.,3.),dt,.24);
  output.position=raw.position;output.position.z=std::clamp(approach(old.position.z+vz*dt,raw.position.z,dt,.20),raw.position.z-.08,raw.position.z+.08);
  // Filter lateral position only; never delay forward travel. Estimate movement
  // from visual pose deltas, and reject discontinuities without a new sway.
  auto planarDelta=raw.position-previous.position;planarDelta.z=0.;
  auto measured=planarDelta/dt;
  if(!planarReady){planarVelocity=measured;planarReady=true;}
  else planarVelocity+=(measured-planarVelocity)*(-std::expm1(-dt/.22));
  const auto predicted=old.position+planarVelocity*dt;
  const double side=vsg::dot(predicted-raw.position,r0);
  const double lateral=std::clamp(side*std::exp(-dt/.19),-.065,.065);
  output.position+=r0*lateral;
  // Decouple yaw, actual track inclination, and cant. A change of heading must
  // not create a pitch impulse through vector interpolation on a curved track.
  const double yerr=std::remainder(ry-yaw,6.283185307179586);
  // Exact critically damped response: derivative is continuous when a new track
  // segment changes tangent. No hard angular-lag clamp that snaps the camera.
  const double omega=8.;
  const double decay=std::exp(-omega*dt);
  const double error=-yerr;
  const double c=yawRate+omega*error;
  yaw+=yerr+(error+c*dt)*decay;
  yawRate=(yawRate-omega*c*dt)*decay;
  pitch=rp-std::clamp((rp-pitch)*std::exp(-dt/.40),-.01396,.01396);
  const double rerr=std::remainder(rr-roll,6.283185307179586);
  roll+=rerr-std::clamp(rerr*std::exp(-dt/.24),-.02094,.02094);
  const vsg::dvec3 f0(std::sin(yaw),std::cos(yaw),0.),right0(std::cos(yaw),-std::sin(yaw),0.);
  output.forward=f0*std::cos(pitch)+vsg::dvec3(0,0,std::sin(pitch));
  const auto up0=vsg::normalize(vsg::cross(right0,output.forward));
  output.right=right0*std::cos(roll)+up0*std::sin(roll);
  output.up=vsg::normalize(vsg::cross(output.right,output.forward));
  rawZRate=std::abs(rawVz);filteredZRate=std::abs(output.position.z-old.position.z)/dt;
  rawAngleRate=std::max(angle(raw.forward,previous.forward),angle(raw.up,previous.up))/dt;
  filteredAngleRate=std::max(angle(output.forward,old.forward),angle(output.up,old.up))/dt;
  previous=raw;return output;
 }
};
inline vsg::dvec3 relative(const Pose& raw,const Pose& smooth,vsg::dvec3 x){return smooth.right*vsg::dot(x,raw.right)+smooth.forward*vsg::dot(x,raw.forward)+smooth.up*vsg::dot(x,raw.up);}
}