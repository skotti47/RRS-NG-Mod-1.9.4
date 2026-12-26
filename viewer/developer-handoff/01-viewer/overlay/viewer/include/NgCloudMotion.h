#pragma once
#include <algorithm>
#include <cmath>
namespace ngcloud {
struct Motion {
    double x=0,y=0,vx=0,vy=0;
    bool initialized=false;
    void step(double dt,double tx,double ty) {
        if(!std::isfinite(dt)||!std::isfinite(tx)||!std::isfinite(ty))return;
        dt=std::clamp(dt,0.,.25);
        const double magnitude=std::hypot(tx,ty);
        if(magnitude>.24){tx*=.24/magnitude;ty*=.24/magnitude;}
        if(!initialized){vx=tx;vy=ty;initialized=true;}
        const double a=-std::expm1(-dt/3.5);
        // Features move with the world wind; sampling travels oppositely.
        x-=tx*dt+(vx-tx)*3.5*a;
        y-=ty*dt+(vy-ty)*3.5*a;
        vx+=(tx-vx)*a;vy+=(ty-vy)*a;
    }
};
}
