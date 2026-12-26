#pragma once
#include <algorithm>
#include <array>
#include <cmath>
// Visual approximation of TEP70 warm-air windscreen defrosting, not a
// simulation of the electrical circuit. A temperature state is retained per
// windshield pair. No additional image, pass, resource or off-train update.
namespace ngtepheat {
struct Thermal {
 std::array<float,2> heat{};
 void step(std::array<bool,2> requested,float dt){
  dt=std::clamp(dt,0.f,.12f);
  for(int c=0;c<2;++c){float target=requested[c]?1.f:0.f;
   float tau=requested[c]?22.f:48.f;heat[c]+=(target-heat[c])*(1.f-std::exp(-dt/tau));
   if(!requested[c]&&heat[c]<.001f)heat[c]=0.f;
  }
 }
 float glassTemp(int cab,float ambient) const {
  if(cab<0||cab>1)return ambient;
  // Approximate temperature at the outside surface, not heater-air temperature.
  return ambient+(std::max(5.f,ambient)-ambient)*heat[cab];
 }
 float meltWater(float glassTemp,float incomingSnow,float coating) const{
  if(glassTemp<=0.f)return 0.f;
  // The heated surface remains wet: at positive glass temperature fresh snow becomes liquid.
  return std::clamp(glassTemp*.14f,0.f,.60f)*std::clamp(incomingSnow+(coating>.005f?.25f:0.f),0.f,1.f);
 }
};
}
