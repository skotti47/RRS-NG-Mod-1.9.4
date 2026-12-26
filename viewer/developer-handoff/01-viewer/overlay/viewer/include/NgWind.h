#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ngwind {
// Stable shared weather wind. World axes X/Y, metres per second and metres.
// Cloud precipitation vertical velocity is independent and always downward.
// Use simulation/weather elapsed, not local wall clock, and a stable seed per revision.
struct Sample { float vx=0,vy=0,dx=0,dy=0; };
inline Sample sample(float elapsed,float windFactor,float baseAmount,uint32_t seed=0) {
    constexpr double pi=3.14159265358979323846;
    auto finite=[](float v,float fallback){return std::isfinite(v)?v:fallback;};
    const double t=std::max(0.0,double(finite(elapsed,0.f)));
    const double factor=std::clamp(double(finite(windFactor,.4f)),0.0,1.2);
    const double intensity=std::clamp(double(finite(baseAmount,0.f)),0.0,1.0);
    if(factor<.001||intensity<.001)return {};
    // Hash only the stable revision/preset seed. No local random number or camera heading.
    uint32_t h=seed+0x9e3779b9u;h^=h>>16;h*=0x7feb352du;h^=h>>15;h*=0x846ca68bu;h^=h>>16;
    const double angle=2*pi*double(h&0xffffu)/65536.0;
    const double phase=2*pi*double(h>>16)/65536.0;
    const double gustPhase=phase+1.267;
    // A prevailing direction persists; veering is bounded to +/- 42 degrees
    // and changes only over about five minutes. Short gusts and calmer intervals
    // change strength, not direction by a full rotation.
    constexpr double w=2*pi/300.0,g=2*pi/27.0,veer=.90;
    const double gust=.56+.44*std::cos(g*t+gustPhase);
    const double amp=(.18+factor*4.85)*(.12+.88*std::pow(intensity,1.4));
    const double along=amp*gust,across=along*veer*std::sin(w*t+phase);
    const double c=std::cos(angle),s=std::sin(angle);
    // Exact integration of the same velocity as above. The offset is folded
    // in the common 60-m period of both particle lattices (far 60 / near 30).
    // Only the consumer's modulo wrapping may be applied; no per-flake scale
    // on this folded displacement. This prevents jumps during a long session.
    auto cInt=[&](double k,double p){return (std::sin(k*t+p)-std::sin(p))/k;};
    auto sInt=[&](double k,double p){return (std::cos(p)-std::cos(k*t+p))/k;};
    const double da=amp*(.56*t+.44*cInt(g,gustPhase));
    const double db=amp*veer*(.56*sInt(w,phase)+.22*(sInt(w+g,phase+gustPhase)+sInt(w-g,phase-gustPhase)));
    return {float(along*c-across*s),float(along*s+across*c),
            float(std::fmod(da*c-db*s,60.0)),float(std::fmod(da*s+db*c,60.0))};
}
} // namespace ngwind
