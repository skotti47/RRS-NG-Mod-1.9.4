// Adapted to the subsequent approved no-synthetic-pitch policy; original archived test is unchanged.
#include "NgCabMotionMath.h"
#include <cassert>
#include <iostream>
using namespace ngcab;
int main(){for(auto type:{"vl60k","vl60pk","chs2t","ep1m","tep70","tem15","ra3-head","ra3-middle","cisterns","dvuxetagki","imr_pass_rzd"}){
 auto p=profile(type);Dynamics dyn;Input i;i.dt=1./120.;i.physicsDt=i.dt;i.speed=20.;i.travel=i.speed*i.dt;Output o;double x=0,roll=0;
 for(int n=0;n<1200;n++){o=dyn.step(i,p);assert(o.z==0&&o.pitch==0);x=std::max(x,std::abs(o.x));roll=std::max(roll,std::abs(o.roll));}assert(x>0.0001&&x<.004);assert(roll<.0015);
 Dynamics control=dyn;i.switches=1;o=dyn.step(i,p);i.switches=0;double hit=0,hitRoll=0;control.step(i,p);for(int n=0;n<160;n++){o=dyn.step(i,p);auto b=control.step(i,p);assert(o.z==0&&o.pitch==0);hit=std::max(hit,std::abs(o.x-b.x));hitRoll=std::max(hitRoll,std::abs(o.roll-b.roll));}assert(hit>x&&hit<.022);assert(hitRoll<.015);assert(std::abs(o.x-control.step(i,p).x)<.001);
 i.lambda=.8;for(int n=0;n<480;n++)o=dyn.step(i,p);assert(o.roll<-.0025);i.lambda=-.8;for(int n=0;n<480;n++)o=dyn.step(i,p);assert(o.roll>.0025);
 i.lambda=0;i.longitudinal=-.75;i.neighbor=.32;for(int n=0;n<480;n++)o=dyn.step(i,p);assert(o.pitch==0&&o.z==0&&o.y>0);
 i.speed=0;i.travel=0;i.longitudinal=i.neighbor=0;for(int n=0;n<480;n++)o=dyn.step(i,p);assert(std::abs(o.roll)<.0001&&o.z==0&&std::abs(o.y)<.0001);std::cout<<type<<" straight lateral "<<x*1000<<" mm; switch "<<hit*1000<<" mm; vertical 0 mm\n";}
 assert(crossing({-1,0,0},{1,0,0},{0,0,0},{1,0,0}));assert(!crossing({-1,4,0},{1,4,0},{0,0,0},{1,0,0}));std::cout<<"PASS 11 profiles, straight, switch, curves, braking and stop\n";}