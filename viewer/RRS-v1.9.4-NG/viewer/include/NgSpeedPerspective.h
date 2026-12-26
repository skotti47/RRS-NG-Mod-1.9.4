#pragma once
#include <vsg/app/ProjectionMatrix.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <chrono>
#include <cstring>

// A restrained optional representation of visual focus, not a medical model.
// Keep the original Perspective::fieldOfViewY as the user's manual camera zoom.
namespace ngfocus
{
inline double smoothstep(double lo, double hi, double x)
{
    const double t=std::clamp((x-lo)/(hi-lo),0.0,1.0);
    return t*t*(3.0-2.0*t);
}
// Release viewer uses -ffinite-math-only: std::isfinite may be optimized out.
inline bool finite(double value)
{
    static_assert(sizeof(double)==sizeof(std::uint64_t),"Expected IEEE-754 binary64");
    std::uint64_t bits=0;
    std::memcpy(&bits,&value,sizeof(bits));
    return (bits & UINT64_C(0x7ff0000000000000))!=UINT64_C(0x7ff0000000000000);
}
inline double target(double kmh, double forwardDot)
{
    if(!finite(kmh)||kmh<0.0||kmh>468.0||!finite(forwardDot))
        return 0.0;
    // Fully restored when inspecting cab equipment or looking out to the side.
    constexpr double side=0.2588190451025207;  // cos(75 deg)
    constexpr double front=0.8191520442889918; // cos(35 deg)
    // Shunting locomotives spend much of their time below 40 km/h.
    const double strength=0.055*smoothstep(8.0,45.0,kmh)+0.095*smoothstep(35.0,120.0,kmh);
    return strength*smoothstep(side,front,forwardDot);
}
inline double smooth(double old, double goal, double dt)
{
    if(!finite(dt)||dt<=0.0) return old;
    // Faster widening on glance away/slowdown; no jump after suspended frame.
    const double tau=(goal>old)?0.9:0.35;
    return old+(goal-old)*(-std::expm1(-std::min(dt,0.25)/tau));
}
inline double renderedFov(double base, double strength)
{
    // Do not further restrict an intentionally narrow manual zoom.
    return base*(1.0-std::clamp(strength,0.0,0.15)*smoothstep(25.0,50.0,base));
}
}

class NgSpeedPerspective final : public vsg::Inherit<vsg::Perspective,NgSpeedPerspective>
{
public:
    using Inherit::Inherit;
    NgSpeedPerspective(const NgSpeedPerspective& other,const vsg::CopyOp& op = {})
        : Inherit(static_cast<const vsg::Perspective&>(other),op), reduction(other.reduction) {}

    vsg::ref_ptr<vsg::Object> clone(const vsg::CopyOp& op = {}) const override
    {
        return NgSpeedPerspective::create(*this,op);
    }
    vsg::dmat4 transform() const override
    {
        return vsg::perspective(vsg::radians(ngfocus::renderedFov(fieldOfViewY,reduction)),
                                aspectRatio,nearDistance,farDistance);
    }

    void reset() { reduction=0.0; }
    void update(double dt, bool active, bool enabled, double kmh, double forwardDot)
    {
        // Exterior views must remain completely untouched.
        if(!active||!enabled){reset();return;}
        reduction=ngfocus::smooth(reduction,ngfocus::target(kmh,forwardDot),dt);
        if(reduction<1e-6) reduction=0.0;
    }
    double getReduction() const { return reduction; }

private:
    double reduction = 0.0;
};
