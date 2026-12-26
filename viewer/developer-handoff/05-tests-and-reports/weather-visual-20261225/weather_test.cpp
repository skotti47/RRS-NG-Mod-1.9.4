#include <NgWeather.h>
#include <cassert>
#include <cstdio>
int main(){
 float lo=1, hi=0, weakLo=1, weakHi=0;
 for(int k=0;k<20000;k++){
   float t=k*.04f,s=ngweather::intensityAt(9,t),w=ngweather::intensityAt(8,t);
   assert(s>=.83999f && s<=1.00001f);assert(w>=.24799f && w<=.40001f);
   lo=std::min(lo,s);hi=std::max(hi,s);weakLo=std::min(weakLo,w);weakHi=std::max(weakHi,w);
 }
 for(int p=0;p<=13;p++)if(p!=8&&p!=9)assert(ngweather::intensityAt(p,13.7f)==ngweather::preset(p).rain);
 printf("strong shower %.3f..%.3f; weak shower %.3f..%.3f; all other presets preserved\n",lo,hi,weakLo,weakHi);
}

