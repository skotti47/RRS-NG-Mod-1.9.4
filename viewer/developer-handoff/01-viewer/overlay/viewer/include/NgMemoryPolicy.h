#pragma once
#include <vsg/vk/Device.h>
#include <vsg/vk/PhysicalDevice.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstdint>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#endif
namespace ngmemory {
constexpr uint64_t MiB=1024ull*1024ull;
enum class Tier{Normal,Constrained,Weak};
struct Hardware{
    uint64_t ramMb=0,localMb=0;
    bool integrated=false,forced=false;
};
struct Policy{
    Tier tier=Tier::Normal;
    Hardware hardware{};
    uint32_t targetPaged=4000,compileQueue=12,readThreads=1,operationThreads=0;
    uint32_t textureCap=0;
    double sceneryLimit=0.;
};
inline const char* name(Tier t){return t==Tier::Weak?"weak":t==Tier::Constrained?"constrained":"normal";}
inline Policy choose(Hardware h,uint32_t target,uint32_t readers,uint32_t operations){
    Policy p;p.hardware=h;p.targetPaged=std::max(1u,target);p.readThreads=std::max(1u,readers);p.operationThreads=operations;
    const bool ramWeak=h.ramMb>0&&h.ramMb<=7168;
    const bool gpuWeak=!h.integrated&&h.localMb>0&&h.localMb<=2560;
    const bool ramConstrained=h.ramMb>0&&h.ramMb<=(h.integrated?12288:10240);
    const bool gpuConstrained=!h.integrated&&h.localMb>0&&h.localMb<=4096;
    if(h.forced||ramWeak||gpuWeak)p.tier=Tier::Weak;
    else if(ramConstrained||gpuConstrained)p.tier=Tier::Constrained;
    if(p.tier==Tier::Weak){
        p.targetPaged=std::min(p.targetPaged,300u);p.compileQueue=4;p.readThreads=1;p.operationThreads=std::min(operations,1u);
        p.textureCap=256;p.sceneryLimit=500.;
    }else if(p.tier==Tier::Constrained){
        p.targetPaged=std::min(p.targetPaged,1200u);p.compileQueue=8;p.readThreads=std::min(p.readThreads,2u);p.operationThreads=std::min(operations,1u);
        p.textureCap=1024;p.sceneryLimit=1000.;
    }
    if(p.tier==Tier::Normal&&h.localMb>0&&h.localMb<=8192){p.textureCap=1024;p.sceneryLimit=1200.;p.compileQueue=6;}
    return p;
}
inline uint64_t totalRamMb(){
#ifdef _WIN32
    MEMORYSTATUSEX m{};m.dwLength=sizeof(m);
    if(GlobalMemoryStatusEx(&m))return m.ullTotalPhys/MiB;
#endif
    return 0;
}
inline bool forceWeak(){const auto* v=std::getenv("RRS_NG_FORCE_LOW_MEMORY");return v&&std::string(v)=="1";}
inline Policy detect(vsg::Device* device,uint32_t target,uint32_t readers,uint32_t operations){
    Hardware h;h.ramMb=totalRamMb();h.forced=forceWeak();
    if(device&&device->getPhysicalDevice()){
        auto* physical=device->getPhysicalDevice();const auto& props=physical->getProperties();
        h.integrated=props.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
        VkPhysicalDeviceMemoryProperties mem{};
        vkGetPhysicalDeviceMemoryProperties(*physical,&mem);
        for(uint32_t i=0;i<mem.memoryHeapCount;++i)
            if(mem.memoryHeaps[i].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)h.localMb=std::max(h.localMb,uint64_t(mem.memoryHeaps[i].size/MiB));
    }
    return choose(h,target,readers,operations);
}
struct PressureSample{bool ramKnown=false,gpuKnown=false;uint64_t ramAvailableMb=0,gpuAvailableMb=0;};
inline PressureSample sample(vsg::Device* device){
    PressureSample s;
#ifdef _WIN32
    MEMORYSTATUSEX m{};m.dwLength=sizeof(m);
    if(GlobalMemoryStatusEx(&m)){s.ramKnown=true;s.ramAvailableMb=m.ullAvailPhys/MiB;}
#endif
    // VSG fallback availableMemory without this extension returns whole heap,
    // not remaining budget. Never label that fallback as telemetry.
    if(device&&device->supportsDeviceExtension(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)){
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
        budget.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
        VkPhysicalDeviceMemoryProperties2 props{};
        props.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;props.pNext=&budget;
        vkGetPhysicalDeviceMemoryProperties2(*(device->getPhysicalDevice()),&props);
        uint32_t best=VK_MAX_MEMORY_HEAPS;VkDeviceSize largest=0;
        for(uint32_t i=0;i<props.memoryProperties.memoryHeapCount;++i){
            auto& heap=props.memoryProperties.memoryHeaps[i];
            if((heap.flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)&&heap.size>largest){largest=heap.size;best=i;}
        }
        // Zero budget means the driver did not provide a usable number.
        if(best<VK_MAX_MEMORY_HEAPS&&budget.heapBudget[best]>0){
            s.gpuKnown=true;s.gpuAvailableMb=(budget.heapBudget[best]>budget.heapUsage[best]?budget.heapBudget[best]-budget.heapUsage[best]:0)/MiB;
        }
    }
    return s;
}
struct PressureController{
    using Clock=std::chrono::steady_clock;
    bool pressure=false;
    Clock::time_point comfortableSince{};
    bool update(const PressureSample& s,Clock::time_point now){
        const bool bad=(s.ramKnown&&s.ramAvailableMb<1280)||(s.gpuKnown&&s.gpuAvailableMb<1280);
        const bool comfortable=(s.ramKnown||s.gpuKnown)&&(!s.ramKnown||s.ramAvailableMb>=2048)&&(!s.gpuKnown||s.gpuAvailableMb>=2048);
        if(bad){pressure=true;comfortableSince={};}
        else if(pressure){
            if(!comfortable){comfortableSince={};}
            else if(comfortableSince==Clock::time_point{})comfortableSince=now;
            else if(now-comfortableSince>=std::chrono::seconds(30)){pressure=false;comfortableSince={};}
        }
        return pressure;
    }
};
inline uint32_t pressureTarget(const Policy& p,bool pressure){return pressure?std::min(p.targetPaged,p.tier==Tier::Normal?512u:192u):p.targetPaged;}
inline uint32_t rollingTarget(const Policy& p,bool pressure,uint32_t active){
    const uint32_t reserve=pressure?32u:p.tier==Tier::Weak?80u:p.tier==Tier::Constrained?180u:(p.hardware.localMb>=12288?650u:350u);
    return uint32_t(std::min<uint64_t>(p.targetPaged,uint64_t(active)+reserve));
}
struct CacheBudget {
    using Clock=std::chrono::steady_clock;
    uint32_t target=0,recentPeak=0;Clock::time_point peakAt{};
    uint32_t update(const Policy& p,bool pressure,uint32_t active,Clock::time_point now){
        if(!target||active>=recentPeak){recentPeak=active;peakAt=now;}
        if(now-peakAt>std::chrono::seconds(20)||pressure){
            const uint32_t step=pressure?160u:64u;
            recentPeak=std::max(active,recentPeak>step?recentPeak-step:0u);
        }
        const uint32_t reserve=pressure?(p.tier==Tier::Weak?32u:96u):p.tier==Tier::Weak?96u:p.tier==Tier::Constrained?200u:(p.hardware.localMb>=12288?650u:240u);
        const uint32_t desired=uint32_t(std::min<uint64_t>(p.targetPaged,uint64_t(std::max(active,recentPeak))+reserve));
        if(!target||desired>=target)target=desired;
        else {const uint32_t step=pressure?160u:64u;target=std::max(desired,target>step?target-step:0u);}
        return std::max(1u,target);
    }
};
inline uint32_t pressureQueue(const Policy& p,bool pressure){return pressure?std::min(p.compileQueue,2u):p.compileQueue;}
}
