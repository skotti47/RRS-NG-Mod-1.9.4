#include <NgCabPoseFilter.h>
#include <cassert>
#include <iostream>
#include <fstream>
#include <vector>
#include <sstream>
using namespace ngcab;
int main(int argc,char**argv){
 std::ifstream in(argv[1]);std::string line;std::vector<vsg::dvec3> points;double x,y,z;
 while(std::getline(in,line)){std::istringstream s(line);if(s>>x>>y>>z)points.emplace_back(x,y,z);}
 assert(points.size()>5);
 for(double dir:{1.,-1.}){
 if(dir<0)std::reverse(points.begin(),points.end());PoseFilter f;double dt=1./60.,speed=16.67,offset=0.,oldRate=0.,newRate=0.,oldYaw=0.,newYaw=0.,peakOld=0.,peakNew=0.,maxError=0.;bool first=true;
 for(size_t k=1;k<points.size();++k){auto delta=points[k]-points[k-1];double len=vsg::length(delta);if(len<.01)continue;auto forward=delta/len;
 for(;offset<len;offset+=dt*speed){
 Pose p;p.position=points[k-1]+forward*offset;p.forward=forward;p.right=vsg::normalize(vsg::cross(p.forward,vsg::dvec3(0,0,1)));p.up=vsg::cross(p.right,p.forward);
 double target=std::atan2(forward.x,forward.y);auto smooth=f.step(p,dt,true);double ty=std::atan2(smooth.forward.x,smooth.forward.y);
 if(first){first=false;oldYaw=newYaw=target;continue;}
 double e=std::remainder(target-oldYaw,6.283185307179586),oldDelta=e-std::clamp(e*std::exp(-dt/.15),-.02618,.02618);oldYaw+=oldDelta;
 double a=oldDelta/dt,b=std::remainder(ty-newYaw,6.283185307179586)/dt;newYaw=ty;
 peakOld=std::max(peakOld,std::abs(a-oldRate)/dt);peakNew=std::max(peakNew,std::abs(b-newRate)/dt);oldRate=a;newRate=b;
 maxError=std::max(maxError,std::abs(std::remainder(target-ty,6.283185307179586)));assert(std::abs(smooth.position.z-p.position.z)<=.081);
 }offset-=len;
 }
 std::cout<<"Rostov route direction "<<dir<<" peak yaw acceleration old/new "<<peakOld<<"/"<<peakNew<<" rad/s^2 ; max lag "<<maxError*57.29578<<" deg\n";assert(peakNew<peakOld*.5);
 }
}