#include "../../source-1.9.4/viewer/include/NgVehicleSnow.h"
#include <iostream>
#include <filesystem>
#include <fstream>
#include <sstream>
static std::string read(const std::filesystem::path& p){std::ifstream in(p);std::ostringstream s;s<<in.rdbuf();return s.str();}
int main(int argc,char** argv){
 float cov=ngvsnow::winterEntryCoverage; for(int i=0;i<240;++i)cov=ngvsnow::advanceCoverage(cov,.8f,.25f); if(cov<.57f||cov>.63f||std::abs(ngvsnow::advanceCoverage(cov,0.f,.25f)-cov)>0.000001f)return 11;
 if(argc!=3)return 1;
 auto src=std::filesystem::path(argv[1]);auto out=std::filesystem::path(argv[2]);
 auto base=vsg::Options::create();
 auto vertex=read(src/"standard.vert");
 for(std::string key:{"pbr","phong"}){
  auto frag=read(src/("standard_"+key+".frag"));
  base->shaderSets[key]=vsg::ShaderSet::create(vsg::ShaderStages{
   vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT,"main",vertex),
   vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,"main",frag)});
 }
 auto state=ngvsnow::makeState();ngvsnow::install(*base,state);
 for(const auto& model:{"VL60k-1737.gltf","VL60pk-1543.gltf","tem15-011.gltf","tep70.gltf","chs2t.gltf","Pass_CupAmm4.gltf","cistern_15-1443_1.gltf","gondola_12-132.gltf"}){
  auto o=ngvsnow::optionsFor(base,model);
  if(o==base)return 2;
  for(const std::string key:{"pbr","phong"}){
   auto st=o->shaderSets[key]->stages;
   if(st[0]->module->source.find("ngVehicleLocal")==std::string::npos||st[1]->module->source.find("ngVehicleSurface")==std::string::npos)return 3;
   bool vl60k=std::string(model)=="VL60k-1737.gltf"; bool tem=std::string(model)=="tem15-011.gltf"; bool te=std::string(model)=="tep70.gltf"; bool vlpk=std::string(model)=="VL60pk-1543.gltf"; const std::string pre=tem?"tem-":te?"tep-":vlpk?"vlpk-":"";
   bool patched=st[1]->module->source.find("metallic = mix(metallic,0.0,ngSnowCoverage)")!=std::string::npos || st[1]->module->source.find("metallic=mix(metallic,0.,ngSnowCoverage)")!=std::string::npos;
   if(patched!=((vl60k||vlpk||tem||te) && key=="pbr"))return 9;
   if((st[1]->module->source.find("bufferDepth")!=std::string::npos)!=(vl60k||vlpk))return 13; if(!vl60k&&!vlpk&&!tem&&!te)continue;
   std::ofstream(out/(pre+key+".vert"))<<st[0]->module->source;
   std::ofstream(out/(pre+key+".frag"))<<st[1]->module->source;
  }
 }
 for(const auto& model:{"tep70-cabview.gltf","signal.gltf","ra3-head_salon1.gltf","carrier-external.gltf"})
  if(ngvsnow::optionsFor(base,model)!=base)return 4;
 const vsg::dmat4 eye;
 ngvsnow::update(*state,false,true,0.8f,true,eye); if(state->value().w!=0.8f)return 5;
 ngvsnow::update(*state,false,true,0.8f,false,eye); if(state->value().w!=-0.8f)return 6;
 ngvsnow::update(*state,true,true,0.8f,false,eye); if(std::abs(state->value().w+2.8f)>1e-5f)return 7;
 ngvsnow::update(*state,false,false,0.8f,false,eye); if(state->value().w!=0.0f)return 8;
 if(ngvsnow::optionsFor(base,"tem15-011.gltf")->shaderSets["pbr"]->stages[1]->module->source.find("cover=deckOnly?deckCover")==std::string::npos)return 12;
 std::cout<<"PASS 8 exterior profiles, 4 exclusions, 4 winter/camera/quality states, both real source shader variants\n";
}
