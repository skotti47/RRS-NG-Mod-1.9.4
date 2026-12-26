#ifndef ANIMATED_DATABASE_PAGER_H
#define ANIMATED_DATABASE_PAGER_H

#include <vsg/io/DatabasePager.h>

#include <atomic>
#include <future>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vsg/state/GraphicsPipeline.h>
#include "NgMemoryPolicy.h"

namespace ngglass { struct PipelineCache; }
struct animations_t;
class AnimatedPagedLOD;

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
class AnimatedDatabasePager : public vsg::Inherit<vsg::DatabasePager, AnimatedDatabasePager>
{
public:
    AnimatedDatabasePager() = default;

    double cullingScreenHeightRatio = 0.005;

    void start(uint32_t numReadThreads = 4) override;
    void updateSceneGraph(vsg::ref_ptr<vsg::FrameStamp> frameStamp,vsg::CompileResult& cr) override;
    void configureMemoryPolicy(const ngmemory::Policy& policy,vsg::Device* device,double configuredDistance);
    double sceneryBudget()const noexcept{return _sceneryBudget.load(std::memory_order_relaxed);}
    void noteCamera(const vsg::dvec3& eye);

    /// Thread-safe read that deduplicates concurrent loads of the same file.
    /// Only one thread loads a given filename; others wait for the result.
    vsg::ref_ptr<vsg::Object> dedupRead(const vsg::Path& filename,
                                        vsg::ref_ptr<const vsg::Options> options);

    void reportDedupStats() const;

protected:
    ~AnimatedDatabasePager() override;

private:

    vsg::ref_ptr<vsg::Node> loadAnimations(vsg::ref_ptr<AnimatedPagedLOD> aplod,
                                           vsg::ref_ptr<vsg::Node> node);

    void discardFailed(vsg::ref_ptr<vsg::PagedLOD> plod,bool compileFailed);
    void trackAnimationResident(vsg::ref_ptr<AnimatedPagedLOD> plod);
    void releaseEvictedAnimations();
    void retainPipelines(vsg::Node& node);
    std::mutex _compileMutex;
    std::shared_ptr<ngglass::PipelineCache> _glassPipelineCache;
    std::mutex _pipelineMutex;
    std::unordered_map<const vsg::GraphicsPipeline*,vsg::ref_ptr<vsg::GraphicsPipeline>> _pipelineKeep;
    std::atomic_uint _pinnedPipelines{0};
    ngmemory::CacheBudget _cacheBudget;
    double _configuredScenery=0.;std::atomic<double> _sceneryBudget{0.};
    std::chrono::steady_clock::time_point _lastPerfLog{};
    std::mutex _animationResidentsMutex;
    std::unordered_map<AnimatedPagedLOD*,vsg::observer_ptr<AnimatedPagedLOD>> _animationResidents;
    std::chrono::steady_clock::time_point _lastAnimationSweep{};
    std::atomic_uint64_t _evictedAnimationMaps{0},_evictedAnimations{0};
    ngmemory::Policy _memoryPolicy{};
    ngmemory::PressureController _memoryPressure;
    bool _memoryPolicyConfigured=false;
    vsg::observer_ptr<vsg::Device> _memoryDevice;
    std::chrono::steady_clock::time_point _lastMemoryCheck{},_lastPoolTrim{};
    std::atomic_uint _compileQueueLimit{24},_queuedCompiles{0},_peakQueuedCompiles{0};
    std::atomic_uint64_t _failedReads{0},_failedCompiles{0},_expiredReads{0},_throttledReads{0},_releasedPending{0};
    std::atomic_int64_t _cameraPauseUntilNs{0};
    std::atomic_bool _hardLoadPause{false};
    std::chrono::steady_clock::time_point _lastHardBudgetCheck{};
    vsg::dvec3 _lastCamera{};bool _cameraKnown=false;
    std::mutex _readMutex;
    std::unordered_map<std::string, std::shared_future<vsg::ref_ptr<vsg::Object>>> _pendingReads;

    std::atomic<uint32_t> _totalReads{0};
    std::atomic<uint32_t> _actualLoads{0};
    std::atomic<uint32_t> _dedupWaits{0};
};

#endif // ANIMATED_DATABASE_PAGER_H
