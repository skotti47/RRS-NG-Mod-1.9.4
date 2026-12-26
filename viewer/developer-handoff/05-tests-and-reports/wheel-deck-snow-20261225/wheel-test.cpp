#include "../../source-1.9.4/viewer/include/NgWheelSnow.h"
#include <vsgXchange/all.h>
#include <cassert>
#include <iostream>
Logger& Logger::instance() noexcept { static Logger l;return l; }
Logger::~Logger() noexcept{}
void Logger::log_message(LogLevel,const char*,int,const char*,...) const{}
using namespace ngwheelsnow;
struct Vehicle{
    vsg::dvec3 position{},velocity{},orth{0,1,0},right{1,0,0},up{0,0,1};
    std::vector<vsg::dvec3> driver_pos;
    vsg::ref_ptr<vsg::MatrixTransform> transform=vsg::MatrixTransform::create();
    std::vector<vsg::ref_ptr<vsg::PagedLOD>> animated_nodes;
};
int main(){
    assert(rate(0,1,21,3,1,0)==0&&rate(10,0,21,3,1,0)==0);
    assert(rate(20,1,21,3,1,0)>rate(5,1,21,3,1,0)&&rate(20,1,21,3,1,0)>rate(20,.3f,21,3,1,0));
    assert(rate(20,1,21,3,0,0)>0 && rate(20,1,21,3,1,0)>rate(20,1,21,3,0,0)); auto p=fallback(25);assert(p.count==2&&!p.verified);
    auto opts=vsg::Options::create();opts->add(vsgXchange::all::create());
    for(auto model:std::array<std::pair<const char*,double>,3>{{{"C:/RRS/data/models/VL60k-1737/VL60k-1737.gltf",21.},{"C:/RRS/data/models/FrWag_hopper_1/Fr_hopper-1.gltf",14.5},{"C:/RRS/data/models/IMR_pass_rzd/Pass_CupAmm1.gltf",25.}}}){
        auto n=vsg::read_cast<vsg::Node>(model.first,opts);assert(n);AxleFinder finder;n->accept(finder);auto a=finder.finish(model.second);std::cout<<model.first<<" verified "<<a.verified<<" count "<<a.count<<" y ";for(size_t i=0;i<a.count;++i)std::cout<<a.y[i]<<" ";std::cout<<"\n";assert(a.verified&&a.count>=4);
    }
    ngsnow::HeightMap g;g.available=true;g.hasGround=true;g.origin={0,0,0};g.ground.fill(-.15f);double z=0;assert(groundAt(&g,{0,0,0},z)&&std::abs(z+.15)<1e-5);assert(!groundAt(&g,{100,100,0},z));
    std::vector<Vehicle> cars(18);for(size_t i=0;i<cars.size();++i){cars[i].position={0,double(i)*9.,0};cars[i].velocity={0,15,0};}
    NgWheelSnow effect(3);auto len=[](size_t i){return i?14.5:21.;};
    for(int f=0;f<100;++f)effect.update(.05,{5,40,2},15,{2,0,0},cars,len,true,true,.92f,1.f,&g,{0,1,0});
    auto before=effect.emitted();std::cout<<"particles "<<effect.count()<<" emitted "<<before<<"\n";assert(effect.count()>0&&effect.count()<=192&&effect.drawCount()==effect.count()&&before>40);
    for(auto& v:cars)v.velocity={};for(int f=0;f<50;++f)effect.update(.05,{5,40,2},15,{2,0,0},cars,len,true,true,.92f,1.f,&g,{0,1,0});
    assert(effect.count()==0&&effect.drawCount()==0&&effect.emitted()==before);
    for(auto&v:cars)v.velocity={0,15,0};g.cameraBelow=true;effect.update(.05,{5,40,2},15,{2,0,0},cars,len,true,true,.92f,1.f,&g);assert(effect.drawCount()==0);
    g.cameraBelow=false;effect.update(.05,{5,40,2},15,{2,0,0},cars,len,true,false,.92f,1.f,&g);assert(effect.drawCount()==0);
    for(int f=0;f<100;++f)effect.update(.05,{5,40,2},15,{2,0,0},cars,len,true,true,0.f,1.f,&g);assert(effect.drawCount()==0);
    NgWheelSnow dry(3); for(auto&v:cars)v.velocity={0,15,0}; for(int f=0;f<100;++f)dry.update(.05,{5,40,2},15,{2,0,0},cars,len,true,true,.92f,0.f,&g,{0,1,0}); assert(dry.count()>0&&dry.count()<=192); std::cout<<"clear winter powder "<<dry.count()<<" emitted "<<dry.emitted()<<"\n";
    std::cout<<"PASS wheel powder C++17: actual wheel geometry, gate, all vehicle budget, stationary settle, underground/dry clear\n";
}
