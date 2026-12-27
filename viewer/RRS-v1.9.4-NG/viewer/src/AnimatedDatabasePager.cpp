#include "AnimatedDatabasePager.h"

#include "AnimatedPagedLOD.h"
#include "FindCustomAnimationsVisitor.h"
#include "FindModelAnimations.h"
#include "Logger.h"
#include "NgGlassRain.h"
#include "NgMirrorMask.h"
#include "NgNyCabGarland.h"
#include "NgNyAnchors.h"
#include <cstdlib>

#include <vsg/io/ReaderWriter.h>
#include <vsg/io/read.h>
#include <vsg/nodes/Transform.h>
#include <vsg/nodes/CullNode.h>
#include <vsg/nodes/CullGroup.h>
#include <vsg/nodes/Geometry.h>
#include <vsg/nodes/VertexIndexDraw.h>
#include <vsg/threading/atomics.h>
#include <vsg/ui/ApplicationEvent.h>
#include <vsg/utils/ComputeBounds.h>
#include <vsg/utils/SharedObjects.h>
#include <vsg/utils/PropagateDynamicObjects.h>
#include <vsg/vk/MemoryBufferPools.h>

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
AnimatedDatabasePager::~AnimatedDatabasePager()
{
    // Stop workers before derived members and the shared shader cache are destroyed.
    status->set(false);
    for(auto& thread:threads)if(thread.joinable())thread.join();
    threads.clear();
}

void AnimatedDatabasePager::start(uint32_t numReadThreads)
{
    _glassPipelineCache=std::make_shared<ngglass::PipelineCache>();
    LOG_INFO("NG glass shader cache: shared front/side pipelines, independent pane data");
    //LOG_INFO("AnimatedDatabasePager::start(%u)", numReadThreads);

    auto readThread = [](AnimatedDatabasePager& animatedDatabasePager, const std::string& threadName,
                         vsg::ref_ptr<vsg::ActivityStatus> animatedDatabasePager_status,
                         vsg::ref_ptr<vsg::DatabaseQueue> animatedDatabasePager_requestQueue)
    {
        LOG_INFO("Started %s", threadName.c_str());

        //auto local_instrumentation = shareOrDuplicateForThreadSafety(animatedDatabasePager.instrumentation);
        //if (local_instrumentation) local_instrumentation->setThreadName(threadName);

        const bool paceCompile=std::getenv("RRS_NG_PACE_SHADER_COMPILE")!=nullptr;
        auto nextCompile=std::chrono::steady_clock::now();
        while (animatedDatabasePager_status->active())
        {
            const auto timeNs=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            // Do not thrash the allocator with hopeless read/compile retries.
            if(animatedDatabasePager._hardLoadPause.load(std::memory_order_relaxed)||
               timeNs<animatedDatabasePager._cameraPauseUntilNs.load(std::memory_order_relaxed)){
                ++animatedDatabasePager._throttledReads;
                std::this_thread::sleep_for(std::chrono::milliseconds(25));continue;
            }
            // Bound compiled-but-not-yet-merged nodes. Slow rendering or a
            // large station may otherwise pile up many GPU/host resources.
            if(animatedDatabasePager._queuedCompiles.load(std::memory_order_relaxed)>=animatedDatabasePager._compileQueueLimit.load(std::memory_order_relaxed)){
                ++animatedDatabasePager._throttledReads;
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
                continue;
            }
            vsg::ref_ptr<vsg::PagedLOD> plod = animatedDatabasePager_requestQueue->take_when_available(animatedDatabasePager.frameCount.load());
            if (plod)
            {
                //CPU_INSTRUMENTATION_L1_NC(animatedDatabasePager.instrumentation, "AnimatedDatabasePager read", COLOR_PAGER);

                uint64_t frameDelta = animatedDatabasePager.frameCount - plod->frameHighResLastUsed.load();

                if (frameDelta > 1 || !vsg::compare_exchange(plod->requestStatus, vsg::PagedLOD::ReadRequest, vsg::PagedLOD::Reading))
                {
                    ++animatedDatabasePager._expiredReads;
                    // Expected during camera movement, keep aggregate diagnostics
                    // instead of flooding viewer.log at frame rate.
                    LOG_DEBUG("AnimatedDatabasePager: expired read %s",plod->filename.string().c_str());
                    animatedDatabasePager.requestDiscarded(plod);
                    continue;
                }

                ++(plod->loadAttempts);

                vsg::ref_ptr<vsg::Node> node = plod->pending;
                if (!node)
                {
                    vsg::ref_ptr<vsg::Object> loaded = animatedDatabasePager.dedupRead(plod->filename, plod->options);
                    node = loaded.cast<vsg::Node>();

                    if (!node)
                    {
                        LOG_WARN("AnimatedDatabasePager: fail to load model from file: %s", plod->filename.string().c_str());

                        auto error = loaded.cast<vsg::ReadError>();
                        if (error)
                        {
                            LOG_WARN(error->message.c_str());
                        }

                        animatedDatabasePager.discardFailed(plod,false);
                        continue;
                    }

                    // Считаем, что инициализируем все PagedLOD с нулевым угловым размером отсечения
                    if (plod->children[0].minimumScreenHeightRatio <= 0.0)
                    {
                        // При первой загрузке настраиваем ограничивающую сферу для отсечения
                        if (auto cullnode = node.cast<vsg::CullNode>())
                        {
                            // Пробуем использовать готовую сферу из автосоздаваемого CullNode
                            plod->bound = cullnode->bound;
                            node = cullnode->child;
                        }
                        else if (auto cullgroup = node.cast<vsg::CullGroup>())
                        {
                            // Пробуем использовать готовую сферу из автосоздаваемого CullGroup
                            plod->bound = cullgroup->bound;
                            node = vsg::Group::create(cullgroup->children.begin(), cullgroup->children.end());
                        }
                        else if (auto bounds = vsg::visit<vsg::ComputeBounds>(node).bounds)
                        {
                            // Рассчитываем ограничивающую сферу вручную утилитой ComputeBounds
                            const vsg::dvec3 center = (bounds.max + bounds.min) * 0.5;
                            const double radius = vsg::length(bounds.max - bounds.min) * 0.5;
                            plod->bound = vsg::dsphere(center, radius);
                        }
                        else
                        {
                            plod->bound = vsg::dsphere(0.0, 0.0, 0.0, 1.0);
                        }

                        // Вручную задаём ненулевой радиус объектам
                        // с нулевой ограничивающей сферой (например,
                        // модели с источником света, но без меша)
                        if (plod->bound.radius <= 0.0)
                        {
                            plod->bound.radius = 0.5;
                        }
                        else
                        {
                            plod->bound.radius += 0.5;
                        }

                        // Настраиваем угловой размер отсечения
                        plod->children[0].minimumScreenHeightRatio = animatedDatabasePager.cullingScreenHeightRatio;
                    }
                    else
                    {
                        // Если угловой размер отсечения не нулевой,
                        // мы уже загружали модель и настраивали ограничивающую сферу,
                        // просто убираем лишние CullNode
                        if (auto cullnode = node.cast<vsg::CullNode>())
                        {
                            node = cullnode->child;
                        }
                        else if (auto cullgroup = node.cast<vsg::CullGroup>())
                        {
                            node = vsg::Group::create(cullgroup->children.begin(), cullgroup->children.end());
                        }
                    }

                    // Создаём, конфигурируем анимации и подключаем их к сигналам симулятора
                    if (auto aplod = plod.cast<AnimatedPagedLOD>())
                    {
                        try{node=animatedDatabasePager.loadAnimations(aplod,node);}
                        catch(const std::exception& e){
                            LOG_WARN("NG model animation preparation failed: %s (%s)",plod->filename.string().c_str(),e.what());
                            animatedDatabasePager.discardFailed(plod,false);continue;
                        }catch(...){
                            LOG_WARN("NG model animation preparation failed: %s",plod->filename.string().c_str());
                            animatedDatabasePager.discardFailed(plod,false);continue;
                        }
                    }
                }

                if (compare_exchange(plod->requestStatus, vsg::PagedLOD::Reading, vsg::PagedLOD::Compiling))
                {
                    {
                        std::scoped_lock<std::mutex> lock(animatedDatabasePager.pendingPagedLODMutex);
                        plod->pending = node;
                    }

                    try
                    {
                        // compile plod
                        if(paceCompile){
                            std::this_thread::sleep_until(nextCompile);
                            nextCompile=std::chrono::steady_clock::now()+std::chrono::milliseconds(80);
                        }
                        const bool trace=std::getenv("RRS_NG_PAGER_DIAGNOSTICS")!=nullptr;
                        if(trace) LOG_INFO("NG pager compile begin: %s",plod->filename.string().c_str());
                        std::lock_guard compileLock(animatedDatabasePager._compileMutex);
                        if (auto result = animatedDatabasePager.compileManager->compile(node))
                        {
                            animatedDatabasePager.retainPipelines(*node);
                            if(trace) LOG_INFO("NG pager compile end: %s",plod->filename.string().c_str());
                            plod->requestStatus.exchange(vsg::PagedLOD::MergeRequest);

                            // move to the merge queue;
                            const auto queued=animatedDatabasePager._queuedCompiles.fetch_add(1,std::memory_order_relaxed)+1;
                            auto peak=animatedDatabasePager._peakQueuedCompiles.load(std::memory_order_relaxed);
                            while(queued>peak&&!animatedDatabasePager._peakQueuedCompiles.compare_exchange_weak(peak,queued,std::memory_order_relaxed)){}
                            animatedDatabasePager._toMergeQueue->add(plod, result);

                            //LOG_INFO("AnimatedDatabasePager: load and compiled model from file: %s", plod->filename.string().c_str());
                        }
                        else
                        {
                            LOG_WARN("AnimatedDatabasePager: fail to compile model from file: %s", plod->filename.string().c_str());
                            animatedDatabasePager.discardFailed(plod,true);
                        }
                    }
                    catch (const vsg::Exception& e)
                    {
                        animatedDatabasePager.discardFailed(plod,true);
                        LOG_WARN("AnimatedDatabasePager: vsg::Exception (%s) while compiling model from file: %s", e.message.c_str(), plod->filename.string().c_str());
                    }
                    catch (const std::exception& e)
                    {
                        animatedDatabasePager.discardFailed(plod,true);
                        LOG_WARN("AnimatedDatabasePager: std::exception (%s) while compiling model from file: %s", e.what(), plod->filename.string().c_str());
                    }
                    catch (...)
                    {
                        animatedDatabasePager.discardFailed(plod,true);
                        LOG_WARN("AnimatedDatabasePager: exception while compiling model from file: %s", plod->filename.string().c_str());
                    }
                }
                else
                {
                    animatedDatabasePager.requestDiscarded(plod);
                }
            }
            else
            {
                // sleep for a frame.
                std::this_thread::sleep_for(std::chrono::milliseconds(32));
                continue;
            }
        }
        //LOG_INFO("Finished %s", threadName.c_str());
    };

    auto deleteThread = [](const AnimatedDatabasePager& animatedDatabasePager, const std::string& threadName,
                           vsg::ref_ptr<vsg::ActivityStatus> animatedDatabasePager_status,
                           vsg::ref_ptr<vsg::DeleteQueue> animatedDatabasePager_deleteQueue)
    {
        LOG_INFO("Started %s", threadName.c_str());

        const bool paceCompile=std::getenv("RRS_NG_PACE_SHADER_COMPILE")!=nullptr;
        auto nextCompile=std::chrono::steady_clock::now();
        while (animatedDatabasePager_status->active())
        {
            animatedDatabasePager_deleteQueue->wait_then_clear();
        }
        //LOG_INFO("Finished %s", threadName.c_str());
    };

    for (uint32_t i = 0; i < numReadThreads; ++i)
    {
        threads.emplace_back(readThread, std::ref(*this), vsg::make_string("AnimatedDatabasePager read thread ", i), status, _requestQueue);
    }

    threads.emplace_back(deleteThread, std::ref(*this), "AnimatedDatabasePager delete thread", status, deleteQueue);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
vsg::ref_ptr<vsg::Node> AnimatedDatabasePager::loadAnimations(vsg::ref_ptr<AnimatedPagedLOD> aplod,
                                           vsg::ref_ptr<vsg::Node> node)
{
    aplod->animations_map->thread_safe_clear();
    const auto actualFilename=aplod->filename.string();
    const auto profileFilename=ngny::profilePath(actualFilename);
    auto attachFestive=[&](vsg::ref_ptr<vsg::Node> model){
        std::size_t nyGates=0;model=ngny::install(model,actualFilename,nyGates);
        if(nyGates>0){auto* rig=model->getObject<ngny::Rig>(ngny::rigKey);
            if(rig)ngny::readAnchors(actualFilename,*rig);
            LOG_INFO("NG NY cab garlands attached: %s (%llu named gates, %llu dynamic PBR values, %llu light anchors)",actualFilename.c_str(),static_cast<unsigned long long>(nyGates),static_cast<unsigned long long>(rig?rig->materials.size():0),static_cast<unsigned long long>(rig?rig->centers.size():0));}
        return model;
    };
    const bool diagnosticNoGlass=std::getenv("RRS_NG_DYNAMIC_SOAK")&&std::getenv("RRS_NG_DIAG_DISABLE_GLASS");

    if (aplod->animations_dir.empty())
    {
        if(!diagnosticNoGlass&&ngglass::supported(profileFilename)&&!ngglass::legacyGlass(profileFilename)){
            int q=2;if(aplod->options)aplod->options->getValue("ngGlassQuality",q);
            node=ngstockwipers::copyForIndependentInstall(node,profileFilename);
            node=ngglass::install(node,q,profileFilename,_glassPipelineCache.get());
        }
        if(!diagnosticNoGlass&&ngextwipers::family(profileFilename)!=ngextwipers::Family::none){
            node=ngextwipers::copyForIndependentInstall(node,profileFilename);
            ngextwipers::install(node,profileFilename);
        }
        return attachFestive(node);
    }

    {
        // Model's animations
        FindModelAnimationsCreateInfo fma_create_info = {node, aplod->animations_map, aplod->animations_dir};
        auto find_model_animations = FindModelAnimations::create(fma_create_info);
    }

    // Custom animations for model
    auto pdo = vsg::PropagateDynamicObjects::create();

    vsg::CopyOp copyop;
    auto duplicate = copyop.duplicate = new vsg::Duplicate;

    FindCustomAnimationsVisitorCreateInfo fcav_create_info = {pdo, duplicate, aplod->animations_dir, aplod->animations_map};

    FindCustomAnimationsVisitor fcav(fcav_create_info);
    node->accept(fcav);

    int ngMirrors=0;if(aplod->options)aplod->options->getValue("ngMirrorQuality",ngMirrors);
    if(ngMirrors>0)ngmirror::tagMirror(node,*pdo,profileFilename);
    const bool ngGlass=!diagnosticNoGlass&&ngglass::supported(profileFilename);
    if(ngGlass&&ngglass::legacyGlass(profileFilename))ngglass::markBlades(node,*pdo);
    if(ngGlass)ngstockwipers::tag(node,*pdo,profileFilename);
    if(!diagnosticNoGlass)ngextwipers::tag(node,*pdo,profileFilename);
    node->traverse(*pdo);

    // Copy all animated parts of shared model for independent behaviour
    if (!pdo->dynamicObjects.empty())
    {
        for (auto& object : pdo->dynamicObjects)
        {
            if (!duplicate->contains(object))
            {
                duplicate->insert(object);
            }
        }

        duplicate->insert(node);
        node = copyop(node);
        fcav.reconfigure_animations();
    }
    if(ngMirrors>0)ngmirror::wrapMirror(node,profileFilename);
    if(!diagnosticNoGlass)ngextwipers::install(node,profileFilename);
    if(ngGlass){int q=2;if(aplod->options)aplod->options->getValue("ngGlassQuality",q);node=ngglass::install(node,q,profileFilename,_glassPipelineCache.get());
        if(auto* g=node->getObject<ngglass::Rain>(ngglass::objectKey))LOG_INFO("NG window precipitation attached to %s: %llu measured panes, wipers %d",aplod->filename.string().c_str(),(unsigned long long)g->measuredPaneCount(),int(g->wiperAvailable()));}
    trackAnimationResident(aplod);
    return attachFestive(node);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
vsg::ref_ptr<vsg::Object> AnimatedDatabasePager::dedupRead(
    const vsg::Path& filename, vsg::ref_ptr<const vsg::Options> options)
{
    // Different season/shader/texture options never share an in-flight read.
    const auto key = filename.string()+"#"+std::to_string(reinterpret_cast<uintptr_t>(options.get()));

    std::shared_future<vsg::ref_ptr<vsg::Object>> future;
    bool iAmLoader = false;
    std::shared_ptr<std::promise<vsg::ref_ptr<vsg::Object>>> promise;

    {
        std::scoped_lock lock(_readMutex);
        auto it = _pendingReads.find(key);
        if (it != _pendingReads.end())
        {
            future = it->second;
            ++_dedupWaits;
        }
        else
        {
            promise = std::make_shared<std::promise<vsg::ref_ptr<vsg::Object>>>();
            future = promise->get_future().share();
            _pendingReads.emplace(key, future);
            iAmLoader = true;
            ++_actualLoads;
        }
        ++_totalReads;
    }

    if (iAmLoader)
    {
        vsg::ref_ptr<vsg::Object> result;
        try
        {
            result = vsg::read(filename, options);
        }
        catch (...)
        {
            promise->set_exception(std::current_exception());
            std::scoped_lock lock(_readMutex);
            _pendingReads.erase(key);
            return {};
        }
        promise->set_value(result);

        std::scoped_lock lock(_readMutex);
        _pendingReads.erase(key);

        return result;
    }
    else
    {
        LOG_DEBUG("dedupRead: reusing in-flight load for %s", filename.string().c_str());
        try
        {
            return future.get();
        }
        catch (...)
        {
            LOG_WARN("dedupRead: in-flight load failed for %s", filename.string().c_str());
            return {};
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void AnimatedDatabasePager::reportDedupStats() const
{
    LOG_INFO("dedupRead stats: %u total reads, %u actual loads, %u deduplicated waits",
             _totalReads.load(), _actualLoads.load(), _dedupWaits.load());
    LOG_INFO("NG pager stats: %llu failed reads, %llu failed compiles, %llu expired, %llu throttle waits, %llu failed pending releases, peak compiled awaiting merge=%u",
        (unsigned long long)_failedReads.load(),(unsigned long long)_failedCompiles.load(),(unsigned long long)_expiredReads.load(),
        (unsigned long long)_throttledReads.load(),(unsigned long long)_releasedPending.load(),_peakQueuedCompiles.load());
}

void AnimatedDatabasePager::configureMemoryPolicy(const ngmemory::Policy& policy,vsg::Device* device,double configuredDistance)
{
    _memoryPolicy=policy;_memoryDevice=device;_memoryPolicyConfigured=true;
    _configuredScenery=std::max(100.,configuredDistance);if(policy.sceneryLimit>0.)_configuredScenery=std::min(_configuredScenery,policy.sceneryLimit);_sceneryBudget.store(_configuredScenery,std::memory_order_relaxed);
    targetMaxNumPagedLODWithHighResSubgraphs=policy.targetPaged;
    _compileQueueLimit.store(policy.compileQueue);
    LOG_INFO("NG memory policy %s (forced=%d RAM=%llu MiB local heap=%llu MiB integrated=%d) target PagedLOD=%u compile queue=%u",
        ngmemory::name(policy.tier),int(policy.hardware.forced),(unsigned long long)policy.hardware.ramMb,
        (unsigned long long)policy.hardware.localMb,int(policy.hardware.integrated),policy.targetPaged,policy.compileQueue);
}

void AnimatedDatabasePager::noteCamera(const vsg::dvec3& eye){
    if(!std::isfinite(eye.x)||!std::isfinite(eye.y)||!std::isfinite(eye.z))return;
    if(_cameraKnown&&vsg::length2(eye-_lastCamera)>500.*500.){
        const auto end=std::chrono::steady_clock::now()+std::chrono::milliseconds(1200);
        _cameraPauseUntilNs.store(std::chrono::duration_cast<std::chrono::nanoseconds>(end.time_since_epoch()).count(),std::memory_order_relaxed);
        LOG_INFO("NG distant camera jump: wait for old zone eviction before new streaming");
    }
    _cameraKnown=true;_lastCamera=eye;
}
void AnimatedDatabasePager::updateSceneGraph(vsg::ref_ptr<vsg::FrameStamp> stamp,vsg::CompileResult& cr)
{
    // Reset immediately before the stock main-thread merge. In-flight worker
    // additions can overcount briefly, which safely throttles their next load.
    _queuedCompiles.exchange(0,std::memory_order_relaxed);
    const auto now=std::chrono::steady_clock::now();
    const auto nowNs=std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
    const bool jumpPause=nowNs<_cameraPauseUntilNs.load(std::memory_order_relaxed);
    if(_memoryPolicyConfigured&&(_lastHardBudgetCheck.time_since_epoch().count()==0||now-_lastHardBudgetCheck>=std::chrono::milliseconds(500))){
        _lastHardBudgetCheck=now;
        auto device=_memoryDevice.ref_ptr();const auto info=ngmemory::sample(device.get());
        const bool old=_hardLoadPause.load(std::memory_order_relaxed);
        const bool low=(info.gpuKnown&&info.gpuAvailableMb<384)||(info.ramKnown&&info.ramAvailableMb<1024);
        const bool comfortable=(!info.gpuKnown||info.gpuAvailableMb>768)&&(!info.ramKnown||info.ramAvailableMb>1536);
        const bool paused=low||(old&&!comfortable);
        _hardLoadPause.store(paused,std::memory_order_relaxed);
        if(old!=paused)LOG_INFO("NG streaming hard reserve guard %d: GPU remaining %llu MiB; RAM remaining %llu MiB",int(paused),(unsigned long long)info.gpuAvailableMb,(unsigned long long)info.ramAvailableMb);
    }    if(_memoryPolicyConfigured&&(_lastMemoryCheck.time_since_epoch().count()==0||
            now-_lastMemoryCheck>=std::chrono::seconds(2))){
        _lastMemoryCheck=now;
        if(_memoryPolicy.hardware.forced&&pagedLODContainer)LOG_INFO("NG pager resident: active=%u inactive=%u requests=%u",pagedLODContainer->activeList.count,pagedLODContainer->inactiveList.count,numActiveRequests.load());
        auto device=_memoryDevice.ref_ptr();
        const auto info=ngmemory::sample(device.get());
        const bool old=_memoryPressure.pressure;
        const bool pressure=_memoryPressure.update(info,now);
        // Static scenery only: lower its distant budget before VRAM overflows.
        // Never clip tracks, signals or locomotives by this hardware budget.
        const double current=_sceneryBudget.load(std::memory_order_relaxed);
        const double floor=std::min(_configuredScenery,_memoryPolicy.tier==ngmemory::Tier::Weak?350.:_memoryPolicy.tier==ngmemory::Tier::Constrained?550.:800.);
        const bool critical=(info.gpuKnown&&info.gpuAvailableMb<512)||(info.ramKnown&&info.ramAvailableMb<600);
        const double next=pressure?std::max(floor,current-(critical?300.:150.)):std::min(_configuredScenery,current+100.);
        _sceneryBudget.store(next,std::memory_order_relaxed);
        const uint32_t active=pagedLODContainer?pagedLODContainer->activeList.count:0;
        targetMaxNumPagedLODWithHighResSubgraphs=_cacheBudget.update(_memoryPolicy,pressure,active,now);
        _compileQueueLimit.store(ngmemory::pressureQueue(_memoryPolicy,pressure),std::memory_order_relaxed);
        if(_lastPerfLog.time_since_epoch().count()==0||now-_lastPerfLog>=std::chrono::seconds(10)){_lastPerfLog=now;LOG_INFO("NG cache active=%u inactive=%u target=%u GPU headroom=%llu MiB known=%d pinned pipelines=%u reads=%u failed compiles=%llu scenery budget=%.0f m",active,pagedLODContainer?pagedLODContainer->inactiveList.count:0,targetMaxNumPagedLODWithHighResSubgraphs,(unsigned long long)info.gpuAvailableMb,int(info.gpuKnown),_pinnedPipelines.load(),_actualLoads.load(),(unsigned long long)_failedCompiles.load(),next);}
        if(pressure!=old)LOG_INFO("NG pager memory pressure %d (RAM available=%llu MiB GPU budget known=%d remaining=%llu MiB) inactive target=%u queued cap=%u",
            int(pressure),(unsigned long long)info.ramAvailableMb,int(info.gpuKnown),(unsigned long long)info.gpuAvailableMb,
            targetMaxNumPagedLODWithHighResSubgraphs,_compileQueueLimit.load());
    }
    // During a far teleport release inactive old-zone residents before adding
    // new ones. Ordinary camera rotations and local movement keep their reserve.
    if((jumpPause||_hardLoadPause.load(std::memory_order_relaxed))&&pagedLODContainer){
        targetMaxNumPagedLODWithHighResSubgraphs=std::min(targetMaxNumPagedLODWithHighResSubgraphs,pagedLODContainer->activeList.count+32u);
    }
    vsg::DatabasePager::updateSceneGraph(stamp,cr);
    // Stock VSG drops children and pending but knows nothing of our animation
    // map, which itself owns model/material/texture references. Sweep only
    // tracked animated models once per second, after the stock eviction.
    if(_lastAnimationSweep.time_since_epoch().count()==0||now-_lastAnimationSweep>=std::chrono::seconds(1)){
        _lastAnimationSweep=now;releaseEvictedAnimations();
    }
    // VSG already defers freeing evicted nodes. Trim entirely unused memory
    // pools under actual pressure or the explicitly selected weak tier; never every frame.
    if(_memoryPolicyConfigured&&(_lastPoolTrim.time_since_epoch().count()==0||
            now-_lastPoolTrim>=std::chrono::seconds((jumpPause||_hardLoadPause.load(std::memory_order_relaxed))?1:(_memoryPressure.pressure||_memoryPolicy.tier==ngmemory::Tier::Weak)?5:30))){
        _lastPoolTrim=now;
        if(auto device=_memoryDevice.ref_ptr()){
            VkDeviceSize released=0;
            if(auto pool=device->deviceMemoryBufferPools.ref_ptr())released+=pool->releaseUnusedPools();
            if(auto pool=device->stagingMemoryBufferPools.ref_ptr())released+=pool->releaseUnusedPools();
            if(released>0)LOG_INFO("NG pager pressure: released %.1f MiB entirely unused pool memory",double(released)/ngmemory::MiB);
        }
    }
}

void AnimatedDatabasePager::discardFailed(vsg::ref_ptr<vsg::PagedLOD> plod,bool compileFailed)
{
    if(!plod)return;
    if(compileFailed)++_failedCompiles;else ++_failedReads;
    vsg::ref_ptr<vsg::Node> pending;
    {
        std::scoped_lock lock(pendingPagedLODMutex);
        pending=std::move(plod->pending);
        plod->pending={};
    }
    // A failed compile might have allocated GPU resources. Use the same
    // delayed delete queue as VSG's eviction; never destroy active nodes.
    if(pending&&deleteQueue){
        ++_releasedPending;
        std::list<vsg::ref_ptr<vsg::Object>> objects{pending};
        std::list<vsg::ref_ptr<vsg::SharedObjects>> toPrune;
        if(plod->options&&plod->options->sharedObjects)toPrune.push_back(plod->options->sharedObjects);
        deleteQueue->add_prune(objects,toPrune);
    }
    // VSG requestDiscarded deliberately retains pending by default. After
    // actual failure our policy released it, so do not reuse that bad node.
    // Backoff 3-30s at 60 FPS; only actual failure, not normal expired requests.
    const auto attempts=std::min<uint64_t>(4,std::max<uint64_t>(1,plod->loadAttempts.load()));
    const auto frames=std::min<uint64_t>(1800,180ull<<(attempts-1));
    plod->frameNextLoadAttempt.store(frameCount.load()+frames);
    plod->requestCount.exchange(0);
    plod->requestStatus.exchange(vsg::PagedLOD::NoRequest);
    --numActiveRequests;
}

void AnimatedDatabasePager::trackAnimationResident(vsg::ref_ptr<AnimatedPagedLOD> plod)
{
    if(!plod||!plod->animations_map)return;
    {std::lock_guard lock(plod->animations_map->mutex); if(plod->animations_map->animations.empty())return;}
    std::lock_guard lock(_animationResidentsMutex);
    _animationResidents[plod.get()]=plod;
}

void AnimatedDatabasePager::releaseEvictedAnimations()
{
    if(!deleteQueue)return;
    std::list<vsg::ref_ptr<vsg::Object>> released;
    std::list<vsg::ref_ptr<vsg::SharedObjects>> toPrune;
    uint64_t maps=0;
    {
        std::lock_guard residentsLock(_animationResidentsMutex);
        for(auto it=_animationResidents.begin();it!=_animationResidents.end();){
            auto plod=it->second.ref_ptr();
            if(!plod){it=_animationResidents.erase(it);continue;}
            // NoRequest CAS excludes a simultaneous read/animations rebuild.
            // Parent scene graph and stock pager's active geometry are unchanged.
            if(plod->children[0].node){++it;continue;}
            auto expected=vsg::PagedLOD::NoRequest;
            if(!plod->requestStatus.compare_exchange_strong(expected,vsg::PagedLOD::DeleteRequest)){++it;continue;}
            bool pending=false;
            {std::lock_guard lock(pendingPagedLODMutex);pending=bool(plod->pending);}
            if(pending){plod->requestStatus.store(vsg::PagedLOD::NoRequest);++it;continue;}
            {
                std::lock_guard lock(plod->animations_map->mutex);
                auto& animations=plod->animations_map->animations;
                if(!animations.empty()){
                    ++maps;
                    for(auto& entry:animations)released.emplace_back(std::move(entry.second));
                    animations.clear();
                    if(plod->options&&plod->options->sharedObjects&&std::find(toPrune.begin(),toPrune.end(),plod->options->sharedObjects)==toPrune.end())
                        toPrune.push_back(plod->options->sharedObjects);
                }
            }
            it=_animationResidents.erase(it);
            plod->requestStatus.store(vsg::PagedLOD::NoRequest);
        }
    }
    // Retain references through VSG's standard three-frame delayed destruction;
    // do not touch Qt display pointers or destroy active textures synchronously.
    if(!released.empty()){
        _evictedAnimationMaps+=maps;_evictedAnimations+=released.size();
        LOG_INFO("NG pager animation eviction: maps=%llu refs=%llu cumulative maps=%llu refs=%llu",(unsigned long long)maps,(unsigned long long)released.size(),(unsigned long long)_evictedAnimationMaps.load(),(unsigned long long)_evictedAnimations.load());
        deleteQueue->add_prune(released,toPrune);
    }
}
namespace {
struct NgPipelineCollector final:vsg::Visitor {
    std::vector<vsg::ref_ptr<vsg::GraphicsPipeline>> pipelines;
    using vsg::Visitor::apply;
    void apply(vsg::Object& o)override{o.traverse(*this);}
    void apply(vsg::BindGraphicsPipeline& b)override{if(b.pipeline)pipelines.emplace_back(b.pipeline);}
    void apply(vsg::Geometry&)override{}
    void apply(vsg::VertexIndexDraw&)override{}
};
}
void AnimatedDatabasePager::retainPipelines(vsg::Node& node){
    if(std::getenv("RRS_NG_DIAG_DISABLE_PIPELINE_KEEP"))return;
    const size_t limit=_memoryPolicy.tier==ngmemory::Tier::Weak?96:256;
    if(_pinnedPipelines.load(std::memory_order_relaxed)>=limit)return;
    NgPipelineCollector visitor;node.accept(visitor);
    std::lock_guard lock(_pipelineMutex);
    for(auto& p:visitor.pipelines){
        if(_pipelineKeep.size()>=limit)break;
        _pipelineKeep.emplace(p.get(),p);
    }
    _pinnedPipelines.store(uint32_t(_pipelineKeep.size()),std::memory_order_relaxed);
    // Keep shader/pipeline/layout handles only, no descriptors, meshes, or
    // textures. Revisited materials reuse the compiled pipeline even after
    // model eviction. Release the bounded reserve at viewer shutdown.
}