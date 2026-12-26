#pragma once
#include "NgWeatherAudioMix.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ngsand {
// Contract for a future explicitly capable simulator/model producer.
// kg/min = measured SandingSystem::getSandFlow allocated to each REAL nozzle.
// Never derive these values from keyboard, command lamp, pressure or sand.wav.
struct FlowEvidence {
    bool verifiedLocomotive=false,verifiedNozzle=false,actualFlow=false;
    float kilogramsPerMinute=0.f;
    float telemetryAgeSeconds=0.f;
};
inline float emissionRate(const FlowEvidence& e) noexcept {
    if(!e.verifiedLocomotive||!e.verifiedNozzle||!e.actualFlow||
       !ngweather::finiteFloat(e.kilogramsPerMinute)||!ngweather::finiteFloat(e.telemetryAgeSeconds)||
       e.telemetryAgeSeconds<0.f||e.telemetryAgeSeconds>.40f||
       e.kilogramsPerMinute<=0.f||e.kilogramsPerMinute>50.f)return 0.f;
    return std::clamp(e.kilogramsPerMinute*12.f,0.f,12.f);
}
// Stock 1.8: only command sound is sent by SandingSystem, no sand-flow
// or hopper telemetry. There are deliberately no stock signal mappings.
}
