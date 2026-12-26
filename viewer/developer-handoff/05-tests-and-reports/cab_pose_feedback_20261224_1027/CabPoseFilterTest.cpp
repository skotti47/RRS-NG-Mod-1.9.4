#include "NgCabPoseFilter.h"
#include <cassert>
#include <iostream>
using namespace ngcab;
int main(){PoseFilter f;Pose a;auto b=f.step(a,.01,true);assert(b.position.z==0);a.position.z=.06;a.forward=vsg::normalize(vsg::dvec3(0,1,.025));b=f.step(a,.01,true);assert(b.position.z>0&&b.position.z<.02);assert(f.filteredZRate<f.rawZRate*.5);assert(f.filteredAngleRate<f.rawAngleRate*.5);for(int i=0;i<200;++i)b=f.step(a,.01,true);assert(std::abs(b.position.z-.06)<.0001);assert(PoseFilter::angle(b.forward,a.forward)<.001);a.position={10,200,7};b=f.step(a,.01,true);assert(b.position==a.position);std::cout<<"PASS bounded vertical stabilization, orientation and teleport reset\n";}