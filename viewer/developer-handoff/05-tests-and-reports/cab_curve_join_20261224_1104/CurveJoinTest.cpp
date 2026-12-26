#include <NgCabPoseFilter.h>
#include <cassert>
#include <iostream>
using namespace ngcab;
static Pose pose(double a, double x=0, double y=0) {Pose p;p.position={x,y,0};p.forward={std::sin(a),std::cos(a),0};p.right={std::cos(a),-std::sin(a),0};return p;}
int main(){
 for(double dt:{1./30,1./60,1./144})for(double sign:{-1.,1.}){
   PoseFilter f;f.step(pose(0),dt,true);
   const double target=sign*.06;
   double oldYaw=0.,oldRate=0.,newRate=0.,prevYaw=0.,oldAcc=0.,newAcc=0.;
   for(int n=1;n<=(int)(2/dt);n++){
      auto p=f.step(pose(target),dt,true);
      double y=std::atan2(p.forward.x,p.forward.y);double prevOld=oldYaw;double e=std::remainder(target-oldYaw,6.283185307179586);
      oldYaw+=e-std::clamp(e*std::exp(-dt/.15),-.02618,.02618);
      double a=(oldYaw-prevOld)/dt,b=(y-prevYaw)/dt;
      oldAcc=std::max(oldAcc,std::abs(a-oldRate)/dt);newAcc=std::max(newAcc,std::abs(b-newRate)/dt);
      prevYaw=y;oldRate=a;newRate=b;
      assert(std::abs(p.forward.z)<1e-10);
      assert(y*sign>=-1e-8&&y*sign<=std::abs(target)+1e-7);
   }
   assert(newAcc<oldAcc*.22);assert(std::abs(prevYaw-target)<1e-5);
   std::cout<<"FPS "<<1/dt<<" side "<<sign<<" peak angular accel old/new "<<oldAcc<<"/"<<newAcc<<" rad/s^2\n";
   f.reset();f.step(pose(0),dt,true);
   for(int n=1;n<=(int)(2/dt);n++) {double x=n*dt>=.5?.025:0.;auto p=f.step(pose(0,x,n*dt*12),dt,true);assert(std::abs(p.position.y-n*dt*12)<1e-9);assert(std::abs(p.position.x-x)<=.065001);if(n==int(std::ceil(.5/dt)))assert(p.position.x<.012);}
   // Constant real curve, no pitch. At 72km/h R300 yaw lag should stay under 1.1 degrees.
   f.reset();f.step(pose(0),dt,true);
   double angle=0.;for(int n=1;n<=int(5/dt);n++){angle=sign*n*dt*20./300.;auto p=f.step(pose(angle,sign*300*(1-std::cos(angle)),300*std::abs(std::sin(angle))),dt,true);assert(std::abs(p.forward.z)<1e-10);assert(std::abs(std::remainder(angle-std::atan2(p.forward.x,p.forward.y),6.283185307179586))<.020);}
 }
 std::cout<<"PASS step response, lateral joins, tangent motion, both directions, 30/60/144 FPS\n";
}