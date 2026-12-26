#include <QDataStream>
#include <QIODevice>
#include "RouteViewer.h"

#include <algorithm>

#include "AnimatedDatabasePager.h"
#include "CfgReader.h"
#include "Logger.h"
#include "MyGui.h"
#include "NewSkybox.h"
#include "NgWeather.h"
#include "NgWeatherTransition.h"
#include "NgWorldRain.h"
#include "NgSignalBeams.h"
#include "NgSignalAtmosphere.h"
#include "NgWind.h"
#include "NgPantoArc.h"
#include "NgMirror.h"
#include "NgDieselExhaust.h"
#include "NgWheelSnow.h"
#include "NgCabAtmosphere.h"
#include "NgSeasons.h"
#include "NgTurnoutVisuals.h"
#include "NgPuddles.h"
#include "NgVehicleSnow.h"
#include "NgGlassRain.h"
#include "NgRoofExposure.h"
#include "NgWiperKeyHandler.h"
#include "NgHudKeyHandler.h"
#include "NgSpeedPerspective.h"
#include "NgWeatherAudio.h"
#include "NgWeatherClient.h"
#include "Route.h"
#include "RouteLoader.h"
#include "ScreenshotWriter.h"
#include "SessionEvidence.h"
#include <cmath>
// #include "Skybox.h"
#include "StationsHandler.h"
#include "Sun.h"
#include "TrafficLightsHandler.h"
#include "TrainLabelsHandler.h"
#include "UpdateControlToServerHandler.h"
#include "UpdateSoundManagerHandler.h"
#include "UpdateStatisticsHandler.h"
#include "UpdateViewerHandler.h"
#include "VehiclesHandler.h"
#include "WorldCulling.h"
#include "NgWeatherVisibility.h"
#include "NgPipelineSafety.h"
#include "filesystem.h"
#include "graphics/common.h"
#include "sound-manager.h"
#include "tcp-client.h"
#include "graphics/shader_funcs.h"

#include <vsg/app/CloseHandler.h>
#include <vsg/app/Viewer.h>
#include <vsg/app/CommandGraph.h>
#include <vsg/app/RenderGraph.h>
#include <vsg/app/View.h>
#include <vsg/core/Array.h>
#include <vsg/core/ConstVisitor.h>
#include <vsg/io/Options.h>
#include <vsg/io/read.h>
#include <vsg/lighting/AmbientLight.h>
#include <vsg/lighting/DirectionalLight.h>
#include <vsg/lighting/HardShadows.h>
#include <vsg/maths/sphere.h>
#include <vsg/maths/transform.h>
#include <vsg/maths/vec3.h>
#include <vsg/nodes/CullNode.h>
#include <vsg/nodes/PagedLOD.h>
#include <vsg/nodes/RegionOfInterest.h>
#include <vsg/nodes/StateGroup.h>
#include <vsg/state/ColorBlendState.h>
#include <vsg/state/DepthStencilState.h>
#include <vsg/state/GraphicsPipeline.h>
#include <vsg/state/InputAssemblyState.h>
#include <vsg/state/MultisampleState.h>
#include <vsg/state/RasterizationState.h>
#include <vsg/state/ShaderStage.h>
#include <vsg/state/VertexInputState.h>
#include <vsg/state/ViewDependentState.h>
#include <vsg/threading/OperationThreads.h>
#include <vsg/utils/ShaderSet.h>
#include <vsg/utils/SharedObjects.h>
#include <vsg/vk/DeviceFeatures.h>
#include <vsgImGui/RenderImGui.h>
#include <vsgImGui/SendEventsToImGui.h>
#include <vsgXchange/all.h>

#include <QApplication>

#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

#include <AltSoundLocker.h>

#include <iostream>

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
/// Операция подключения скомпилированного подграфа в сцену.
/// Выполняется в фазе update, чтобы не пересекаться с рендером в других потоках.
struct Merge final : public vsg::Inherit<vsg::Operation, Merge>
{
    Merge(vsg::ref_ptr<vsg::Viewer> in_viewer,
          vsg::ref_ptr<vsg::Group> in_root,
          vsg::ref_ptr<vsg::Node> in_subgraph,
          const vsg::CompileResult& in_compile_result) :
        root(in_root),
        subgraph(in_subgraph),
        compile_result(in_compile_result)
    {
        viewer = in_viewer;
    }

    void run() override
    {
        // Превращаем observer_ptr в ref_ptr, чтобы проверить живость viewer'а
        if (vsg::ref_ptr<vsg::Viewer> ref_viewer = viewer;
            ref_viewer && root && subgraph)
        {
            updateViewer(*ref_viewer, compile_result);

            root->addChild(subgraph);
        }
    }

    vsg::observer_ptr<vsg::Viewer> viewer;
    vsg::ref_ptr<vsg::Group> root;
    vsg::ref_ptr<vsg::Node> subgraph;
    vsg::CompileResult compile_result;
};

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
/// Операция удаления подграфа из сцены в фазе update
struct RemoveFromParent final : public vsg::Inherit<vsg::Operation, RemoveFromParent>
{
    RemoveFromParent(vsg::ref_ptr<vsg::Group> in_parent, vsg::ref_ptr<vsg::Node> in_child)
        : parent(in_parent), child(in_child)
    {
    }

    void run() override
    {
        // vsg::Group в этой версии VSG не предоставляет removeChild() — удаляем вручную
        if (parent && child)
        {
            auto& children = parent->children;
            children.erase(std::remove(children.begin(), children.end(), child), children.end());
        }
    }

    vsg::ref_ptr<vsg::Group> parent;
    vsg::ref_ptr<vsg::Node> child;
};

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
RouteViewer::RouteViewer(QObject* parent)
    : QObject(parent)
{
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
RouteViewer::~RouteViewer() = default;

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::checkPhysicalDeviceProperties()
{
    if (vsg::ref_ptr<vsg::Device> vulkan_device = window->getDevice())
    {
        if (const vsg::PhysicalDevice* phys_device = vulkan_device->getPhysicalDevice())
        {
            const VkPhysicalDeviceProperties& propeties = phys_device->getProperties();
            auto device_type_to_string = [](VkPhysicalDeviceType device_type) -> const char* {
                switch (device_type)
                {
                case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:    return "discrete";
                case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:  return "integrated";
                case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:     return "virtual";
                case VK_PHYSICAL_DEVICE_TYPE_CPU:             return "CPU";
                default:                                      return "<other_type>";
                }
            };

            LOG_INFO("Using %s device: %s",
                     device_type_to_string(propeties.deviceType),
                     propeties.deviceName);

            LOG_INFO("MSAA requested: %d; effective framebuffer samples: %u", settings.samples, static_cast<unsigned>(window->framebufferSamples()));
            VkPhysicalDeviceMemoryProperties memory_properties;
            vkGetPhysicalDeviceMemoryProperties(*phys_device, &memory_properties);
            for (std::uint32_t heap_idx = 0; heap_idx < VK_MAX_MEMORY_HEAPS; ++heap_idx)
            {
                const std::uint64_t memory_size = memory_properties.memoryHeaps[heap_idx].size;
                if (memory_size > 0)
                {
                    LOG_INFO("Device's memory[%u] size = %u MB", heap_idx, memory_size / 1024 / 1024);
                }
            }
        }
        else
        {
            LOG_WARN("WARN: No physical device");
        }
    }
    else
    {
        LOG_WARN("WARN: No Vulkan device");
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initialize(int argc, char* argv[])
{
    loadSettings();
    LOG_INFO("Loaded settings from settings.xml");

    configureLogLevel();

    LOG_INFO("Override settings from command line");
    overrideSettingsByCommandLine(argc, argv);

    tcp_client = std::make_unique<TcpClient>(this);
    LOG_INFO("Created TcpClient");

    sound_manager = std::make_unique<SoundManager>();
    ngWeatherAudio = std::make_unique<NgWeatherAudio>();
    ngWeatherClient=std::make_unique<NgWeatherClient>(settings.tcp_config.host_addr,settings.tcp_config.port);
    LOG_INFO("Created SoundManager");

    screenshot_writer = std::make_unique<ScreenshotWriter>("screenshot.jpg");

    traffic_lights_handler = std::make_unique<TrafficLightsHandler>();
    stations_handler = std::make_unique<StationsHandler>(settings);
    train_labels_handler = std::make_unique<TrainLabelsHandler>(settings);
    vehicles_handler = std::make_unique<VehiclesHandler>(settings, sound_manager.get());

    initVsgOptions();
    initWindowTraits();
    initWindow();
    // Detect actual hardware before the first route/model image is read. Environment
    // caps are process-local opt-ins for the NG vsgXchange DLL, never global settings.
    auto memoryDevice=window->getOrCreateDevice();
    ngMemoryPolicy=ngmemory::detect(memoryDevice.get(),settings.targetPagedLODs,settings.read_threads,settings.operation_threads);
    if(!settings.ng_mirror_quality_explicit&&ngMemoryPolicy.tier==ngmemory::Tier::Weak)settings.ng_mirror_quality=0;
    LOG_INFO("NG mirror quality %d",settings.ng_mirror_quality);
    options->setValue("ngMirrorQuality",settings.ng_mirror_quality);
    vehicles_handler->setWeakCabCulling(ngMemoryPolicy.tier==ngmemory::Tier::Weak);
    if(ngMemoryPolicy.textureCap){
        const auto cap=std::to_string(ngMemoryPolicy.textureCap);
        const auto vehicleCap=std::to_string(ngMemoryPolicy.tier==ngmemory::Tier::Weak?512u:ngMemoryPolicy.tier==ngmemory::Tier::Normal?2048u:2048u);
#ifdef _WIN32
        SetEnvironmentVariableW(L"RRS_NG_KTX2_MAX_EDGE",std::to_wstring(ngMemoryPolicy.textureCap).c_str());
        _putenv_s("RRS_NG_KTX2_MAX_EDGE",cap.c_str());
        SetEnvironmentVariableW(L"RRS_NG_KTX2_VEHICLE_MAX_EDGE",std::to_wstring(ngMemoryPolicy.tier==ngmemory::Tier::Weak?512u:ngMemoryPolicy.tier==ngmemory::Tier::Normal?2048u:2048u).c_str());
        _putenv_s("RRS_NG_KTX2_VEHICLE_MAX_EDGE",vehicleCap.c_str());
#else
        setenv("RRS_NG_KTX2_MAX_EDGE",cap.c_str(),1);
        setenv("RRS_NG_KTX2_VEHICLE_MAX_EDGE",vehicleCap.c_str(),1);
#endif
    }
    LOG_INFO("NG memory profile %s: RAM %llu MiB, local GPU %llu MiB, target %u, scenery %.0f m, route texture %u, readers %u",
        ngmemory::name(ngMemoryPolicy.tier),(unsigned long long)ngMemoryPolicy.hardware.ramMb,(unsigned long long)ngMemoryPolicy.hardware.localMb,
        ngMemoryPolicy.targetPaged,ngMemoryPolicy.sceneryLimit,ngMemoryPolicy.textureCap,ngMemoryPolicy.readThreads);
    // Configure the native glTF reader before any model loads. Respect the selected GPU.
    if (auto physical = window->getOrCreatePhysicalDevice())
    {
        const auto& limits = physical->getProperties().limits;
        const bool anisotropic = physical->getFeatures().samplerAnisotropy && settings.ng_texture_filter > 1;
        const float maxAnisotropy = anisotropic ? std::min(static_cast<float>(settings.ng_texture_filter), limits.maxSamplerAnisotropy) : 0.0f;
        options->setValue("maxAnisotropy", maxAnisotropy);
        LOG_INFO("NG glTF texture anisotropy requested %d, effective %.1f", settings.ng_texture_filter, maxAnisotropy > 0.0f ? maxAnisotropy : 1.0f);
    }
    initCamera();
    initScenegraph();
    initLights();
    initView();
    initCommandGraph();
    initViewer();

    checkPhysicalDeviceProperties();

    vehicles_handler->set_camera_pos(&lookAt->eye);

    initTcpClient();

    LOG_INFO("Viewer is initialized succesfully");
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
int RouteViewer::run()
{
    SessionEvidence evidence;
    // Обрабатываем события сетевой подсистемы, дожидаемся загрузки и
    // инициализации все объектов
    constexpr int MAX_WAIT_ITERATIONS = 600; // ~60s at 100ms per iteration
    int wait_count = 0;
    while (!is_ready)
    {
        QApplication::processEvents();

        if (is_connection_abandoned)
        {
            LOG_ERROR("Cannot start rendering — no connection to simulator");
            return 1;
        }

        if (++wait_count >= MAX_WAIT_ITERATIONS)
        {
            LOG_ERROR("Timed out waiting for simulator data");
            return 1;
        }
    }

    using clock = std::chrono::steady_clock;
    using namespace std::chrono;

    auto target_frame_time = microseconds(0);
    if (!settings.vsync && settings.max_fps > 0)
    {
        target_frame_time = duration_cast<microseconds>(duration<double>(1.0 / settings.max_fps));
    }

    auto next_frame_time = clock::now();

    bool renderFailed=false;
    int previousWeather=-1,previousSeason=-1; ngweather::Transition weatherTransition;
    int localSessionSeason=0;
    const bool dynamicSoak=qEnvironmentVariableIntValue("RRS_NG_DYNAMIC_SOAK")==1&&!settings.ng_online_weather;
    const bool targetedSoak=dynamicSoak&&qEnvironmentVariableIntValue("RRS_NG_DIAG_TARGET_TEM15")==1;
    const bool matrixSoak=dynamicSoak&&qEnvironmentVariableIntValue("RRS_NG_TEST_DAYNIGHT_MATRIX")==1;
    int previousVisualBlock=-1,previousVisualVerified=-1;
    const bool mirrorExercise=matrixSoak&&qEnvironmentVariableIntValue("RRS_NG_TEST_MIRROR_EXERCISE")==1;
    double nextMirrorExercise=75.,mirrorExerciseStart=-1000.;int mirrorExerciseCount=0,mirrorExercisePhase=-1,mirrorShotPhase=-1;
    const bool fixedClear=targetedSoak&&qEnvironmentVariableIntValue("RRS_NG_DIAG_FIXED_CLEAR")==1;
    const int fixedPreset=targetedSoak?std::clamp(qEnvironmentVariableIntValue("RRS_NG_DIAG_FIXED_PRESET"),0,13):0;
    const int weatherDelay=targetedSoak?std::clamp(qEnvironmentVariableIntValue("RRS_NG_DIAG_WEATHER_DELAY"),0,120):0;
    const bool localWeatherStress=qEnvironmentVariableIntValue("RRS_NG_WEATHER_STRESS_TEST")==1&&!settings.ng_online_weather&&!dynamicSoak;
    double nextSoakCamera=0.,nextSoakShot=600.,nextSoakFps=30.,previousSoakFps=0.;
    unsigned soakCameraMode=0;uint64_t soakFrames=0;
    auto stressStart=clock::now();int stressStep=-1;bool stressReady=false;
    float mirrorSnow=-1.f,mirrorExposure=1.f;const ngglass::Rain* mirrorGlass=nullptr;
    const VehicleExterior* mirrorOwner=nullptr;
    float snowCover=.92f;
    float structureSnowCover=ngseason::initialStructureCoverage;
    float rollingSnowCover=ngvsnow::winterEntryCoverage;
    int previousSnowBand=-1,previousStructureBand=-1,previousRollingStateBand=-999;
    size_t previousSnowBoxes=std::numeric_limits<size_t>::max(); bool previousSnowRoof=false,previousBelowGround=false; int previousGroundBand=-1;clock::time_point lastGroundLog{};
    bool previousHaze=false;
    int previousVisibilityLimit=-1; size_t previousVisibilityTiles=0;
    auto weatherStart=clock::now();
    auto lastWeatherUpdate=weatherStart;const auto mirrorStart=clock::now();auto lastLogFlush=mirrorStart;
    const bool mirrorDiagnostics=qEnvironmentVariableIsSet("RRS_NG_MIRROR_DIAGNOSTICS");
    Logger::instance().setRuntimeBuffered(true);
    auto lastTurnoutUpdate=clock::now();
    while (viewer->advanceToNextFrame())
    {
        try
        {
            // Ждём до точного времени начала кадра (с коррекцией дрифта)
            if (target_frame_time.count() > 0)
            {
                auto now = clock::now();
                if (now < next_frame_time)
                {
                    std::this_thread::sleep_until(next_frame_time);
                }
                else
                {
                    // Пропустили кадр — сбрасываем таймер, чтобы не копить отставание
                    next_frame_time = now;
                }
            }

            QApplication::processEvents();
            tickReconnect();
            viewer->handleEvents();
            viewer->update();
            if(ngTurnouts&&ngTurnouts->hasBindings()){const auto now=clock::now();if(lookAt)ngTurnouts->tick(std::chrono::duration<double>(now-lastTurnoutUpdate).count(),lookAt->eye,viewer);lastTurnoutUpdate=now;}
            if(vehicles_handler&&lookAt)vehicles_handler->updateWeakCabCulling(lookAt->eye);
            if(evidence.enabled()){
                const bool connected=tcp_client&&tcp_client->isConnected();
                const int control=connected?vehicles_handler->evidenceControl():-1;
                double speedMps=0.0;
                if(control>=0){
                    const auto& velocity=vehicles_handler->getVehicles()[control].velocity;
                    const double speedSquared=velocity.x*velocity.x+velocity.y*velocity.y+velocity.z*velocity.z;
                    if(vehicles_handler->getSpeedFactor()>0)
                        speedMps=speedSquared>=0&&speedSquared<=130.0*130.0?std::sqrt(speedSquared):-1.0;
                }
                const bool rating=evidence.ratingEnabled();
                const bool haveDiagnostics=control>=0&&GUIparams&&GUIparams->is_show_debug_msg;
                const auto driveMode=haveDiagnostics?vehicles_handler->evidenceDrivingMode(control):EvidenceDrivingMode::Unknown;
                evidence.sample(connected,control,vehicles_handler->evidencePositionSequence(),speedMps,
                                rating?vehicles_handler->evidenceTrainName(control):QString(),
                                rating?vehicles_handler->evidenceModel(control):QString(),driveMode);
                if(evidence.takeTimetableSample())evidence.timetable(vehicles_handler->evidenceTimetable(control));
                int epkCab=-1,epkState=-1;
                // Existing diagnostics only; never request debug packets solely for reports.
                if(haveDiagnostics)
                    epkState=vehicles_handler->evidenceEpkState(control,epkCab);
                evidence.epk(epkCab,epkState);
            }

            if (screenshot_writer && screenshot_writer->isScreeenshot())
            {
                screenshot_writer->doScreeenshot(window, options);
            }

            if (GUIparams && ngEnvironment)
            {
                if(ngWeatherClient){
                    if(GUIparams->ngSyncDisconnect){if(!GUIparams->ngOnlineWeather)ngWeatherClient->disconnect();GUIparams->ngSyncDisconnect=false;}
                    ngWeatherClient->tick(settings.route_dir_name);
                    GUIparams->ngSyncConfigured=ngWeatherClient->configured();
                    GUIparams->ngSyncConnected=ngWeatherClient->connected();
                    if(auto state=ngWeatherClient->state()){GUIparams->ng_weather=state->weather;GUIparams->ng_fog=state->haze;GUIparams->ng_season=state->season;}
                }
                if(dynamicSoak&&vehicles_handler&&vehicles_handler->isUpdated()&&lookAt){
                    if(!stressReady){stressReady=true;stressStart=clock::now();LOG_INFO("NG dynamic soak enabled: real moving trains, periodic weather and seasons");}
                    const double t=std::chrono::duration<double>(clock::now()-stressStart).count();
                    constexpr int presets[]={1,3,5,7,12};
                    const int k=(fixedClear||fixedPreset)?0:int(std::max(0.,t-double(weatherDelay))/90.0);const int season=1+(k/(matrixSoak?20:5)+3)%4;const int preset=fixedPreset?fixedPreset:presets[k%5];
                    if(matrixSoak){
                        // Four 7.5-minute light blocks per season, all five weather presets in each.
                        // Only the visual clock changes; native server timetable and physics are untouched.
                        constexpr int months[]={4,7,10,1};
                        constexpr int timeOfDay[4][4]={{360,780,1140,180},{300,780,1200,180},{420,780,1050,180},{480,720,990,180}};
                        const int block=k/5, slot=block%4, target=timeOfDay[season-1][slot];
                        const int previousBlock=std::max(0,block-1), previousSeason=1+(previousBlock/4+3)%4;
                        const int previous=timeOfDay[previousSeason-1][previousBlock%4];
                        double u=std::clamp((t-block*450.)/15.,0.,1.);u=u*u*(3.-2.*u);
                        const int minuteOfDay=(previous+int(std::lround(double((target-previous+1440)%1440)*u)))%1440;
                        GUIparams->use_server_time=false;GUIparams->year=2026;GUIparams->month=months[season-1];GUIparams->day=15;
                        GUIparams->hour=minuteOfDay/60;GUIparams->minute=minuteOfDay%60;GUIparams->sec=0;GUIparams->msec=0;
                        if(previousVisualBlock!=block){previousVisualBlock=block;LOG_INFO("NG matrix visual clock: season=%d block=%d target=%02d:%02d (server physics clock unchanged)",season,slot,target/60,target%60);}
                        if(previousVisualVerified!=block&&t-block*450.>=20.&&sun){previousVisualVerified=block;LOG_INFO("NG matrix visual clock verified: season=%d block=%d sun altitude=%.1f ambient=%.3f",season,slot,sun->altitude_deg,sun->ambient?sun->ambient->intensity:0.f);}
                    }
                    if(stressStep!=k){stressStep=k;GUIparams->ng_weather=preset;GUIparams->ng_season=season;
                        LOG_INFO("NG dynamic soak weather step %d season %d preset %d elapsed %.0f s",k,season,preset,t);}
                    if(mirrorExercise&&upd_viewer_handler&&t>=nextMirrorExercise){
                        const bool preferMoving=mirrorExerciseCount%2==0;
                        if(upd_viewer_handler->ngSoakTakeMirrorOwner(preferMoving)){
                            mirrorExerciseStart=t;mirrorExercisePhase=-1;mirrorShotPhase=-1;++mirrorExerciseCount;
                            nextMirrorExercise=t+(matrixSoak?173.:450.);nextSoakCamera=t+45.;
                        }else nextMirrorExercise=t+10.;
                    }
                    if(upd_viewer_handler&&t>=nextSoakCamera){
                        const int target=targetedSoak?(soakCameraMode%2?22:21):-1;
                        const unsigned mode=targetedSoak?(soakCameraMode%2?0:2):soakCameraMode;
                        const bool found=upd_viewer_handler->ngSoakCycleMovingCamera(mode,target);
                        if(found){++soakCameraMode;nextSoakCamera=t+(targetedSoak?25.:60.);}
                        else {nextSoakCamera=t+10.;LOG_INFO("NG dynamic soak camera: awaiting moving consist");}
                    }
                    if(t>=nextSoakShot&&screenshot_writer){screenshot_writer->setScreenshot();nextSoakShot=t+600.;}
                    ++soakFrames;
                    if(t>=nextSoakFps){LOG_INFO("NG dynamic soak FPS %.1f over %.1f s",double(soakFrames)/std::max(.001,t-previousSoakFps),t-previousSoakFps);soakFrames=0;previousSoakFps=t;nextSoakFps=t+30.;}
                }
                if(localWeatherStress&&vehicles_handler&&vehicles_handler->isUpdated()&&lookAt){
                    if(!stressReady){stressReady=true;stressStart=clock::now();}
                    const double t=std::chrono::duration<double>(clock::now()-stressStart).count();
                    constexpr double times[]={0.,5.,12.,16.,20.,28.,35.,43.,46.,50.,57.,60.,63.,70.,77.,83.,90.,97.};
                    constexpr int presets[]={3,4,5,6,7,12,1,13,0,4,5,7,12,1,4,5,12,1};
                    int k=0;while(k+1<int(sizeof(times)/sizeof(times[0]))&&t>=times[k+1])++k;
                    if(stressStep!=k){stressStep=k;GUIparams->ng_weather=presets[k];GUIparams->ng_season=4;LOG_INFO("NG local weather stress step %d preset %d",k,presets[k]);}
                }
                const auto* authoritative=ngWeatherClient?ngWeatherClient->state():nullptr;
                const int requestWeather=std::clamp(GUIparams->ng_weather,0,13);
                const auto* simDate=vehicles_handler?vehicles_handler->getDateTime():nullptr;
                const int requestedSeason=GUIparams->ng_season>0?std::clamp(GUIparams->ng_season,1,4):ngseason::fromMonth(simDate?simDate->date.month():7);
                const bool localFixed=!GUIparams->ngOnlineWeather&&!GUIparams->ngSyncConfigured&&!dynamicSoak&&!localWeatherStress;
                if(localFixed&&localSessionSeason==0&&(GUIparams->ng_season>0||(simDate&&vehicles_handler&&vehicles_handler->isUpdated()))){
                    localSessionSeason=requestedSeason;
                    LOG_INFO("NG local session season locked: %d",localSessionSeason);
                }
                const int season=localFixed&&localSessionSeason>0?localSessionSeason:requestedSeason;
                GUIparams->ngEffectiveSeason=season;
                if(previousSeason!=season){previousSeason=season;snowCover=.92f;structureSnowCover=ngseason::initialStructureCoverage;rollingSnowCover=ngvsnow::winterEntryCoverage;previousSnowBand=previousStructureBand=-1;LOG_INFO("NG season %s (%d)",ngseason::name(season),season);}
                auto weatherNow=clock::now();
                float weatherDt=std::clamp(std::chrono::duration<float>(weatherNow-lastWeatherUpdate).count(),0.0f,0.25f);
                lastWeatherUpdate=weatherNow;
                const float requestedElapsed=authoritative?ngWeatherClient->elapsed():std::chrono::duration<float>(weatherNow-weatherStart).count(); const float requestedRain=authoritative?float(authoritative->rain)*.1f:ngweather::intensityAt(requestWeather,requestedElapsed); const float requestedThunder=authoritative?float(authoritative->thunder)*.1f:ngweather::preset(requestWeather).thunder; const float requestedWind=authoritative?float(authoritative->wind)*.01f:(ngweather::preset(requestWeather).fast?1.2f:.4f); weatherTransition.update(requestWeather,requestedRain,requestedThunder,requestedWind,weatherDt); const int weather=weatherTransition.applied; if(previousWeather!=weather){previousWeather=weather;weatherStart=weatherNow;LOG_INFO("NG weather applied preset %d, graphics quality %d",weather,settings.ng_weather_quality);}
                float elapsed=authoritative?ngWeatherClient->elapsed():std::chrono::duration<float>(weatherNow-weatherStart).count();
                float rain=weatherTransition.rain;
                float thunder=weatherTransition.thunder;
                const bool winter=season==4;
                const float snow=winter?rain:0.0f;
                const float windFactor=weatherTransition.wind;
                const float basePrecip=weatherTransition.rain;
                const uint32_t windSeed=authoritative?uint32_t(authoritative->seed):uint32_t(weather);
                const auto snowWind=winter?ngwind::sample(elapsed,windFactor,basePrecip,windSeed):ngwind::Sample{};
                const float snowWindSpeed=std::sqrt(snowWind.vx*snowWind.vx+snowWind.vy*snowWind.vy);
                // Drift is wind-blown existing powder, not additional cloud precipitation.
                // No upward particle spawning; this term only affects capture on exposed glass.
                const float driftingSnow=winter?std::clamp((snowWindSpeed-3.0f)/6.0f,0.0f,1.0f)*snowCover:0.0f;
                const float snowRateMmH=ngglass::glassSnowRateMmH(snow);
                if(world_culling&&lookAt){
                    double memoryScenery=ngMemoryPolicy.sceneryLimit;
                    if(!viewer->recordAndSubmitTasks.empty())if(auto pager=viewer->recordAndSubmitTasks.front()->databasePager.cast<AnimatedDatabasePager>())memoryScenery=pager->sceneryBudget();
                    const auto& vis=world_culling->updateWeatherVisibility(lookAt->eye,settings.view_distance,winter,weather,snow,settings.ng_weather_quality,weatherDt,memoryScenery,weatherTransition.fog);
                    // Fixed clip distance for this session. Weather still
                    // transitions visually; scene ownership and projection
                    // remain stable throughout driver pipeline compilation.
                    double drawDistance=vis.configured;
                    if(auto projection=camera->projectionMatrix.cast<vsg::Perspective>())drawDistance=projection->farDistance;
                    GUIparams->ngStaticLimit=float(drawDistance);GUIparams->ngStaticConfigured=float(vis.configured);
                    int rounded=int(std::round(drawDistance/50.0)*50.0);
                    if(rounded!=previousVisibilityLimit||vis.managedTiles!=previousVisibilityTiles){
                        LOG_INFO("NG scenery projection %.0f/%.0f m: %llu/%llu static cull groups, %llu hidden gates; %llu managed and %llu preserved placements, %llu pending reveals",
                            drawDistance,vis.configured,(unsigned long long)vis.enabledTiles,(unsigned long long)vis.managedTiles,(unsigned long long)vis.hiddenTiles,
                            (unsigned long long)vis.managedPlacements,(unsigned long long)vis.preservedPlacements,(unsigned long long)vis.pendingReveals);
                        previousVisibilityLimit=rounded;previousVisibilityTiles=vis.managedTiles;
                    }
                }
                const float amount=rain; puddleCoverage=ngpuddle::advance(puddleCoverage,rain,weatherDt,winter); const int puddleBand=int(puddleCoverage*10.f); if(puddleBand!=previousPuddleBand){previousPuddleBand=puddleBand;LOG_INFO("NG accumulating puddles %.3f rainfall %.2f",puddleCoverage,winter?0.f:rain);}
                if(winter){rain=0.0f;thunder=0.0f;snowCover=std::clamp(snowCover+snow*weatherDt*.0015f,.92f,1.0f);structureSnowCover=ngseason::advanceStructureCoverage(structureSnowCover,snow,weatherDt);rollingSnowCover=ngvsnow::advanceCoverage(rollingSnowCover,snow,weatherDt);
                    const int rb=int(rollingSnowCover*10.0f),sb=int(structureSnowCover*10.0f);
                    if(rb!=previousSnowBand||sb!=previousStructureBand){previousSnowBand=rb;previousStructureBand=sb;LOG_INFO("NG winter coverage rolling %.3f, structures %.3f, snowfall %.2f, cloud %.2f mm/h, wind XY %.2f %.2f m/s, drift %.2f",rollingSnowCover,structureSnowCover,snow,snowRateMmH,snowWind.vx,snowWind.vy,driftingSnow);}
                }
                const float leafTwilight=std::clamp(sun?float(sun->altitude_deg)/6.0f:0.0f,0.f,1.f); const float leafDay=leafTwilight*leafTwilight*(3.f-2.f*leafTwilight); 
                if(ngSeasonState&&lookAt){auto up=lookAt->transform()*vsg::dvec4(0,0,1,0);auto a=vsg::vec4(ngseason::packedSeasonForMaterials(season,sun?sun->altitude_deg:0.0),winter?snowCover:0.0f,rain,float(settings.ng_weather_quality));auto b=vsg::vec4(float(up.x),float(up.y),float(up.z),winter?structureSnowCover:puddleCoverage);if(ngSeasonState->at(0)!=a||ngSeasonState->at(1)!=b){ngSeasonState->at(0)=a;ngSeasonState->at(1)=b;ngSeasonState->dirty();}}
                if(lookAt)if(auto* rollingSnow=options->getObject<vsg::vec4Value>(ngvsnow::stateKey)){
                    const bool cabin=upd_viewer_handler&&upd_viewer_handler->speedFocusInfo().cabin;
                    ngvsnow::update(*rollingSnow,cabin,winter,rollingSnowCover,settings.ng_weather_quality>0,lookAt->transform());
                    if(winter){const int band=int(rollingSnow->value().w*10.0f);if(band!=previousRollingStateBand){previousRollingStateBand=band;LOG_INFO("NG rolling snow uniform %.3f, viewUp %.3f %.3f %.3f, cabin %d",rollingSnow->value().w,rollingSnow->value().x,rollingSnow->value().y,rollingSnow->value().z,int(cabin));}}
                }
                    float flash=0.0f;
                    if(thunder>0.0f&&elapsed>=3.0f){
                        float phase=std::fmod(elapsed-3.0f,ngweather::thunderPeriod(thunder));
                        float u=std::clamp((phase-0.04f)/0.39f,0.f,1.f);
                        flash=thunder*(1.0f-u*u*(3.0f-2.0f*u));
                    }
                GUIparams->ngGlassAvailable=false;GUIparams->ngGlassWiperAvailable=false;GUIparams->ngTemWipersAvailable=false;GUIparams->ngTepHeatAvailable=false;GUIparams->ngTepHeatPowered=false;
                static const ngglass::Rain* lastGlass=nullptr;static int lastGlassCab=-1;static bool glassReported=false;
                static float tepPowerCheck=0.f;static bool tepPowerCached=false;
                float activeExposure=1.0f;
                mirrorSnow=winter?snow:-1.f; mirrorGlass=nullptr;
                if(auto v=vehicles_handler->getCurrentVehicle()){
                    const float vehicleLeafExposure=season==3&&leafDay>0.f&&ngTrees?ngTrees->exposure(v->position,1)*leafDay:0.0f;
                    std::vector<float> exposure;
                    if(ngRoofExposure){
                        std::vector<ngroof::Index::Cab> cabPositions;
                        if(amount>0.001f||vehicleLeafExposure>0.001f||driftingSnow>0.001f){
                            cabPositions.reserve(v->driver_pos.size());
                            for(size_t ci=0;ci<v->driver_pos.size();++ci){
                                auto p=v->driver_pos[ci];auto angle=ci<v->driver_dir.size()?v->driver_dir[ci]:0.;
                                auto f=v->orth*std::cos(angle)-v->right*std::sin(angle);
                                auto r=v->right*std::cos(angle)+v->orth*std::sin(angle);
                                cabPositions.push_back({v->position+v->right*p.x+v->orth*p.y+v->up*p.z+f*0.5,r,f});
                            }
                        }
                        auto before=ngRoofExposure->stats().updates;
                        exposure=ngRoofExposure->update(v,v->current_cabine_idx,cabPositions,amount>0.001f||vehicleLeafExposure>0.001f||driftingSnow>0.001f);
                        if(v->current_cabine_idx<exposure.size())activeExposure=exposure[v->current_cabine_idx];
                        if(ngRoofExposure->stats().updates!=before && activeExposure!=GUIparams->ngRoofExposure)
                            LOG_INFO("NG current cab rain exposure %.2f (0 sheltered, 1 open)",activeExposure);
                    }
                    ngextwipers::Rig* exteriorRig=nullptr;
                    for(auto& lod:v->animated_nodes)if(auto n=lod->children[0].node)
                        if(auto* rig=n->getObject<ngextwipers::Rig>(ngextwipers::objectKey))exteriorRig=rig;
                    for(auto& lod:v->animated_nodes)if(auto n=lod->children[0].node)
                        if(auto* glass=n->getObject<ngglass::Rain>(ngglass::objectKey)){
                            const bool previouslyAvailable=glass->wiperAvailable();glass->bindExternalWipers(exteriorRig);
                            if(!previouslyAvailable&&glass->wiperAvailable())LOG_INFO("NG exterior wipers attached to %s",lod->filename.string().c_str());
                            GUIparams->ngGlassAvailable=true;GUIparams->ngGlassWiperAvailable=glass->wiperAvailable();mirrorGlass=glass;
                            const int cab=int(v->current_cabine_idx);
                            GUIparams->ngTemWipersAvailable=glass->independentTemWipers();GUIparams->ngTemWiperCab=cab;
                            if(lastGlass!=glass){GUIparams->ngTemWipersFront=false;GUIparams->ngTemWipersRear=false;GUIparams->ngTepHeatFront=false;GUIparams->ngTepHeatRear=false;tepPowerCheck=0.f;tepPowerCached=false;}
                            GUIparams->ngTepHeatAvailable=glass->supportsTepGlassHeat();GUIparams->ngTepHeatCab=cab;
                            std::array<bool,2> tepHeat{};
                            if(GUIparams->ngTepHeatAvailable&&season==4&&tcp_client&&tcp_client->isConnected()){
                                const int gi=vehicles_handler->getCurrentVehicleIndex();
                                const auto* analog=gi>=0?vehicles_handler->ngVehicleAnalog(size_t(gi)):nullptr;
                                if(analog){
                                    float native0=0,native1=0;
                                    const bool req0=GUIparams->ngTepHeatFront||(ngdiesel::read(*analog,87,native0)&&ngdiesel::bounded(native0,.5f,1.05f));
                                    const bool req1=GUIparams->ngTepHeatRear||(ngdiesel::read(*analog,187,native1)&&ngdiesel::bounded(native1,.5f,1.05f));
                                    // Only evaluate observed engine power when defrosting is requested.
                                    if(req0||req1){
                                        tepPowerCheck-=weatherDt;
                                        if(tepPowerCheck<=0.f){
                                            const auto engine=ngdiesel::sample(ngdiesel::profile("tep70","tep70-0132"),*analog);
                                            tepPowerCached=engine.valid&&engine.running;tepPowerCheck=.25f;
                                        }
                                        GUIparams->ngTepHeatPowered=tepPowerCached;
                                        tepHeat={req0&&tepPowerCached,req1&&tepPowerCached};
                                    }else{tepPowerCheck=0.f;tepPowerCached=false;}
                                }
                            }
                            const double angle=cab>=0&&size_t(cab)<v->driver_dir.size()?v->driver_dir[size_t(cab)]:(cab==0?0.0:3.141592653589793);
                            const auto cabForward=v->orth*std::cos(angle)-v->right*std::sin(angle);
                            const auto cabRight=v->right*std::cos(angle)+v->orth*std::sin(angle);
                            const vsg::dvec3 worldWind(snowWind.vx,snowWind.vy,0);
                            const float along=float(vsg::dot(worldWind,vsg::dvec3(cabForward)));
                            const float across=float(vsg::dot(worldWind,vsg::dvec3(cabRight)));
                            glass->tick(cab,weatherDt,rain,GUIparams->ngGlassWipers,winter?float(vsg::dot(v->velocity,cabForward)):float(vsg::dot(v->velocity,v->orth)*(cab==0?1.0:-1.0)),exposure,ngWorldRain?ngWorldRain->glassLightScale():0.6f,season,snow,vehicleLeafExposure,winter?(-5.0f-snow*7.0f):10.0f,sun?float(sun->altitude_deg):-90.0f,ngWorldRain?&ngWorldRain->glassLightSources():nullptr,(ngWorldRain?ngWorldRain->glassLightView():(lookAt?lookAt->transform():vsg::dmat4{}))*v->transform->matrix,sun&&sun->ambient?float(sun->ambient->intensity):0.0f,snowRateMmH,driftingSnow,along,across,flash,GUIparams->ngTemWipersFront,GUIparams->ngTemWipersRear,tepHeat);
                            if(lastGlass!=glass||lastGlassCab!=cab){lastGlass=glass;lastGlassCab=cab;glassReported=false;}
                            if(!glassReported&&glass->hasVisible(cab)){const auto x=glass->seasonCounts(cab);LOG_INFO("NG cab precipitation active %s cab %d drops %llu snow cells %llu",lod->filename.string().c_str(),cab,(unsigned long long)glass->dropCount(cab),(unsigned long long)x.snow);glassReported=true;}
                        }
                }else if(ngRoofExposure)ngRoofExposure->update(nullptr,0,{},false);
                mirrorExposure=activeExposure;GUIparams->ngRoofExposure=activeExposure; if(!GUIparams->ngGlassAvailable){ngglass::Rain::deactivateCurrent();lastGlass=nullptr;GUIparams->ngTemWipersFront=false;GUIparams->ngTemWipersRear=false;GUIparams->ngTepHeatFront=false;GUIparams->ngTepHeatRear=false;}
                // Thick clouds block direct sunshine more strongly than diffuse skylight.
                // Keep the solar position/time exactly as transmitted by RRS.
                if(sun){
                    float cover=std::clamp((weatherTransition.cloud-2.f)*.25f,0.f,.25f);
                    float loss=std::clamp(cover+amount*0.54f+thunder*0.19f+(.63f*weatherTransition.fog),0.0f,0.96f);
                    float k=1.0f-std::exp(-weatherDt*0.85f);
                    sun->ngCloudDirect+=(1.0f-loss*0.97f-sun->ngCloudDirect)*k;
                    sun->ngCloudAmbient+=(1.0f-loss*0.52f-sun->ngCloudAmbient)*k;
                }
                // x keeps integer haze flag and fractional local cover; no new material descriptor.
                const bool insideCab=upd_viewer_handler&&upd_viewer_handler->speedFocusInfo().cabin; const float visualExposure=insideCab?activeExposure:1.0f; const float packedHaze=float(season*2)+(GUIparams->ng_fog?1.0f:0.0f)+visualExposure*0.5f;
                                const float fday=std::clamp((sun?float(sun->altitude_deg)+9.f:24.f)/24.f,0.f,1.f);
                const float fogDay=fday*fday*(3.f-2.f*fday);
                // Shader clock is consumed by rain/lightning only; snow uses independent particle clocks.
                // Avoid marking a shared scene-wide material uniform dirty every frame for unused snow time.
                const float materialClock=weather==13?weatherTransition.fog:(rain>0.001f?elapsed:0.0f);
                const vsg::vec4 env(packedHaze,float(weather)+thunder*0.49f,winter?-snow:rain,materialClock);
                const ngsnow::HeightMap* blockers=nullptr;
                const bool connectedForWeather=vehicles_handler&&tcp_client&&tcp_client->isConnected();
                if(ngWorldRain&&lookAt&&window){
                    auto extent=window->extent2D();
                    const auto* lights=view&&view->viewDependentState?view->viewDependentState->lightData.get():nullptr;
                    vsg::dvec3 cabVelocity{};
                    if(upd_viewer_handler&&upd_viewer_handler->speedFocusInfo().cabin)
                        if(auto movingVehicle=vehicles_handler->getCurrentVehicle())cabVelocity=vsg::dvec3(movingVehicle->velocity);
                    const ngleaf::Sources* realLeaves=season==3&&settings.ng_weather_quality>0&&leafDay>0.f&&ngTrees?&ngTrees->leafSources(lookAt->eye):nullptr; const bool daytimeLeaves=realLeaves&&realLeaves->count>0; const size_t leafSources=realLeaves?realLeaves->count:0; if(season==3&&leafSources!=previousLeafSources){previousLeafSources=leafSources;LOG_INFO("NG verified leaf canopy sources %llu",(unsigned long long)leafSources);} const bool activePrecip=amount>.001f;
                    bool wheelPowderNearby=false;
                    if(winter&&connectedForWeather&&ngWheelSnow&&ngWheelSnow->wantsPowder(snowCover,snow)){
                        for(const auto& v:vehicles_handler->getVehicles()){
                            if(vsg::length2(v.position-lookAt->eye)<180.*180.&&ngwheelsnow::speed(vsg::dvec3(v.velocity))>.5){wheelPowderNearby=true;break;}
                        }
                        wheelPowderNearby=wheelPowderNearby||ngWheelSnow->count()>0;
                    }
                    // Share the local terrain data with falling snow; no extra map
                    // work in stationary clear winter or beyond the visible area.
                    const int collisionQuality=(!activePrecip&&!wheelPowderNearby&&daytimeLeaves)?0:settings.ng_weather_quality;
                    blockers=ngRoofExposure?&ngRoofExposure->snowHeights(lookAt->eye,collisionQuality,activePrecip||daytimeLeaves||wheelPowderNearby):nullptr;
                    if(vehicles_handler)ngWorldRain->prepareSnowVehicles(vehicles_handler->getVehicles(),lookAt->eye,(activePrecip||daytimeLeaves)&&!(blockers&&blockers->cameraBelow));
                    if(activePrecip||daytimeLeaves){
                        if(blockers&&ngRoofExposure){const int band=int(blockers->terrainCells/64);const bool below=blockers->cameraBelow;if((below!=previousBelowGround)||(lastGroundLog==clock::time_point{})||((band!=previousGroundBand)&&weatherNow-lastGroundLog>=std::chrono::seconds(2))){lastGroundLog=weatherNow;previousGroundBand=band;previousBelowGround=below;LOG_INFO("NG precipitation ground: %llu/1024 cells, camera below %d, %llu processed triangles, %llu partial models",(unsigned long long)blockers->terrainCells,int(below),(unsigned long long)ngRoofExposure->snowGroundTriangles(),(unsigned long long)ngRoofExposure->snowGroundPartialModels());}}
                        const auto boxes=ngWorldRain->snowVehicleBoxCount();const bool roof=blockers&&blockers->hasRoof;
                        if(boxes!=previousSnowBoxes||roof!=previousSnowRoof){
                            LOG_INFO("NG precipitation obstacles: %llu vehicle volumes, local roofs %d, total sampled rays %llu",(unsigned long long)boxes,int(roof),(unsigned long long)(ngRoofExposure?ngRoofExposure->snowRayTests():0));
                            previousSnowBoxes=boxes;previousSnowRoof=roof;
                        }
                    }else{previousSnowBoxes=std::numeric_limits<size_t>::max();previousSnowRoof=false;previousGroundBand=-1;previousBelowGround=false;}
                    ngWorldRain->update(lookAt->eye,elapsed,amount,visualExposure,windFactor,sun?sun->altitude_deg:15.0f,sun?sun->sun->intensity:0.0f,flash,extent.width,extent.height,lights,lookAt->transform(),winter?1:0,cabVelocity,blockers,&snowWind,insideCab);
                    const auto leafWind=ngwind::sample(elapsed,windFactor,std::max(basePrecip,.15f),windSeed); if(ngWorldLeaves)ngWorldLeaves->update(lookAt->eye,elapsed,daytimeLeaves?(0.48f+amount*.18f):0.f,visualExposure,windFactor,sun?sun->altitude_deg:15.0f,sun?sun->sun->intensity:0.0f,flash,extent.width,extent.height,lights,lookAt->transform(),2,vsg::dvec3{},blockers,&leafWind,insideCab,ngWorldRain.get(),realLeaves);
                }
                if(lookAt&&vehicles_handler){
                    const bool connected=tcp_client&&tcp_client->isConnected();
                    if(ngArc){
                        const int idx=vehicles_handler->getCurrentVehicleIndex();
                        const auto* analog=connected&&idx>=0?vehicles_handler->ngVehicleAnalog(size_t(idx)):nullptr;
                                                const auto arcWind=ngwind::sample(elapsed,weather==0?0.f:windFactor,basePrecip,windSeed);
                        ngArc->update(idx,vehicles_handler->getCurrentVehicle(),analog,lookAt->eye,weatherDt,winter,structureSnowCover,snow,rain,sun?float(sun->altitude_deg):15.0f,vsg::dvec3(arcWind.vx,arcWind.vy,0));
                    }
                    if(ngWheelSnow){
                        const auto powderWind=ngwind::sample(elapsed,weather==0?0.f:windFactor,std::max(basePrecip,.15f),windSeed);
                        ngWheelSnow->update(weatherDt,lookAt->eye,sun?float(sun->altitude_deg):15.0f,vsg::dvec3(powderWind.vx,powderWind.vy,0),vehicles_handler->getVehicles(),
                           [&](size_t i){const auto& a=vehicles_handler->getVehiclesInfo().vehicles;return i<a.size()?double(a[i].vehicle_length):0.;},
                           connected,winter,snowCover,snow,blockers,lookAt->center-lookAt->eye);
                    }
                    if(ngDieselExhaust){
                        const auto wind=ngwind::sample(elapsed,weather==0?0.f:windFactor,std::max(basePrecip,.15f),windSeed);
                        ngDieselExhaust->update(weatherDt,lookAt->eye,sun?float(sun->altitude_deg):15.0f,vsg::dvec3(wind.vx,wind.vy,0),vehicles_handler->getVehicles(),
                            [&](size_t i){const auto& a=vehicles_handler->getVehiclesInfo().vehicles;return i<a.size()?ngdiesel::profile(a[i].vehicle_config_dir.toStdString(),a[i].vehicle_config_file.toStdString()):ngdiesel::Profile{};},
                            [&](size_t i){return vehicles_handler->ngVehicleAnalog(i);},connected,lookAt->center-lookAt->eye);
                    }
                }
                if(ngSignalBeams&&lookAt)ngSignalBeams->update(traffic_lights_handler.get(),lookAt->eye,lookAt->center-lookAt->eye,connectedForWeather&&!(blockers&&blockers->cameraBelow),weather,winter,amount,thunder,sun?float(sun->altitude_deg):15.0f,ngDieselExhaust&&ngDieselExhaust->hasSignalSmoke(),[&](vsg::dvec3 p){return ngDieselExhaust?ngDieselExhaust->smokeAtSignal(p):0.f;},weatherTransition.fog);
                if(ngWeatherAudio) {
                    const auto priority=vehicles_handler&&tcp_client&&tcp_client->isConnected()?vehicles_handler->ngCriticalCabSound():ngweather::CabSound::Unknown;
                    ngWeatherAudio->update(winter?0:weather,elapsed,weatherDt,rain,thunder,GUIparams->ngWeatherVolume*0.01f,priority);
                    GUIparams->ngWeatherAudioDucked=ngWeatherAudio->isDucked();
                }
                                if (ngEnvironment->value()!=env){ngEnvironment->set(env);ngEnvironment->dirty();}
                if(previousHaze!=GUIparams->ng_fog){previousHaze=GUIparams->ng_fog;LOG_INFO("NG haze %d",int(previousHaze));}
                if(skybox){const auto* skyLights=view&&view->viewDependentState?view->viewDependentState->lightData.get():nullptr;const float skyGlow=ngSkyGlow.update(skyLights,lookAt?lookAt->transform():vsg::dmat4{},weatherDt,sun?sun->altitude_deg:15.0,insideCab);const int glowBand=int(skyGlow*10.f);if(glowBand!=previousSkyGlowBand){previousSkyGlowBand=glowBand;LOG_INFO("NG local sky glow %.3f",skyGlow);}skybox->set_environment(weather,GUIparams->ng_fog,elapsed,windFactor,basePrecip,windSeed,skyGlow,weatherTransition.cloud);skybox->update_clouds();}
            }
            if(ngMirrors&&lookAt&&camera&&camera->projectionMatrix&&camera->viewMatrix){
                const auto now=duration<double>(clock::now()-mirrorStart).count();
                // Camera selection is not control ownership. Require the actual
                // per-client controlled vehicle confirmation; never traverse a
                // foreign locomotive's mirrors or submit a reflection for it.
                const int current=vehicles_handler?vehicles_handler->getCurrentVehicleIndex():-1;
                const int confirmed=vehicles_handler&&tcp_client&&tcp_client->isConnected()?vehicles_handler->evidenceControl():-1;
                const auto* v=current>=0&&current==confirmed?vehicles_handler->getCurrentVehicle():nullptr;
                if(v!=mirrorOwner){
                    ngMirrors->resetOwner();mirrorOwner=v;
                    if(mirrorDiagnostics)LOG_INFO("NG mirror owner current=%d confirmed=%d eligible=%d",current,confirmed,int(v!=nullptr));
                }
                int active=0;
                if(v){
                    const bool cabin=upd_viewer_handler&&upd_viewer_handler->speedFocusInfo().cabin;
                    if(mirrorExercise&&cabin&&stressReady){
                        const double t=std::chrono::duration<double>(clock::now()-stressStart).count(),delta=t-mirrorExerciseStart;
                        if(delta>=0.&&delta<32.){
                            const int phase=int(delta/8.);
                            if(phase==1||phase==2){
                                const ngmirror::MirrorProfile* chosen=nullptr;vsg::dvec3 local{};
                                for(const auto& spec:ngmirror::mirrorProfiles()){
                                    if(spec.cab!=int(v->current_cabine_idx))continue;
                                    bool present=false;for(auto& n:v->animated_nodes)if(n&&!n->children.empty()&&n->children[0].node&&ngmirror::suffix(ngmirror::pathKey(n->filename.string()),spec.model)){present=true;break;}
                                    if(!present||spec.points.empty())continue;
                                    vsg::dvec3 centre{};for(auto p:spec.points)centre+=ngmirror::toVehicle(p);centre/=double(spec.points.size());
                                    if((phase==1&&centre.x<0.)||(phase==2&&centre.x>0.)){chosen=&spec;local=centre;break;}
                                }
                                if(chosen){lookAt->center=v->transform->matrix*local;
                                    if(mirrorExercisePhase!=phase){mirrorExercisePhase=phase;LOG_INFO("NG mirror exercise confirmed owner=%d gaze=%s centre x=%.3f speed=%.1f km/h",confirmed,phase==1?"negative-x":"positive-x",local.x,std::sqrt(vsg::length2(v->velocity))*3.6);}
                                    if(mirrorShotPhase!=phase&&delta-phase*8.>=3.&&screenshot_writer){mirrorShotPhase=phase;screenshot_writer->setScreenshot();}
                                }
                            }else if(mirrorExercisePhase!=phase){mirrorExercisePhase=phase;LOG_INFO("NG mirror exercise confirmed owner=%d forward gaze speed=%.1f km/h",confirmed,std::sqrt(vsg::length2(v->velocity))*3.6);}
                        }
                    }
                    const auto vp=camera->projectionMatrix->transform()*camera->viewMatrix->transform();
                    auto extent=window->extent2D();
                    std::function<float(vsg::dvec3,vsg::dvec3)> opacity;
                    if(cabin&&mirrorGlass){
                        const auto inverse=vsg::inverse(v->transform->matrix);
                        opacity=[&](vsg::dvec3 eye,vsg::dvec3 p){return mirrorGlass->mirrorRayOpacity(int(v->current_cabine_idx),inverse*eye,inverse*p);};
                    }
                    active=ngMirrors->update(v,cabin,lookAt->eye,vp,now,extent.width,extent.height,mirrorSnow,mirrorExposure,
                        sun&&sun->ambient?float(sun->ambient->intensity):0.f,sun?float(sun->altitude_deg):-90.f,
                        settings.max_fps>0?std::min(60.,double(settings.max_fps)):60.,opacity);
                }
                static double lastMirrorStats=-1.;if(mirrorDiagnostics&&now-lastMirrorStats>=5.){auto st=ngMirrors->takeStats();lastMirrorStats=now;
                    LOG_INFO("NG mirror budget: %.1f FPS, %u frames, %u reflection passes, %u glass-blocked, %u iced, %u peripheral, %u idle",st.fps,st.frames,st.passes,st.blocked,st.iced,st.gazeSkipped,st.idleSkipped);}
                static int priorMirrorCount=-1;if(mirrorDiagnostics&&active!=priorMirrorCount){priorMirrorCount=active;LOG_INFO("NG mirrors active %d",active);}
            }
            if(lookAt&&!viewer->recordAndSubmitTasks.empty())
                if(auto pager=viewer->recordAndSubmitTasks.front()->databasePager.cast<AnimatedDatabasePager>())
                    pager->noteCamera(lookAt->eye);
            viewer->recordAndSubmit();
            viewer->present();
            auto flushNow=clock::now();if(flushNow-lastLogFlush>=seconds(1)){Logger::instance().flushPending();lastLogFlush=flushNow;}

            // Планируем следующий кадр
            if (target_frame_time.count() > 0)
            {
                next_frame_time += target_frame_time;

                // Защита от спирали отставания
                auto now = clock::now();
                if (next_frame_time < now)
                {
                    next_frame_time = now;
                }
            }
        }
        catch (const vsg::Exception& e)
        {
            renderFailed=true;
            LOG_ERROR("Vulkan error in render loop: %s (VkResult %d)", e.message.c_str(), e.result);
            break;
        }
        catch (const std::exception& e)
        {
            renderFailed=true;
            LOG_ERROR("Exception in render loop: %s", e.what());
            break;
        }
    }

    Logger::instance().setRuntimeBuffered(false);
    evidence.finish(!renderFailed&&!is_connection_abandoned);
    return 0;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::loadSettings()
{
    const FileSystem& fs = FileSystem::getInstance();
    const std::string cfg_path = fs.getConfigDir() + fs.separator() + "settings.xml";

    CfgReader cfg;
    if (cfg.load(cfg_path.c_str()))
    {
        QString section = "Client";
        loadNetworkSettings(cfg, section);

        section = "Viewer";
        loadLoggerSettings(cfg, section);
        loadModelsSettings(cfg, section);
        loadStationsTextSettings(cfg, section);
        loadTrainLabelsTextSettings(cfg, section);
        loadWindowSettings(cfg, section);
        loadHUDSettings(cfg, section);
        loadLightSettings(cfg, section);
        loadCameraSettings(cfg, section);
        loadFreeCameraSettings(cfg, section);
        loadCabineCameraSettings(cfg, section);
        loadExternalCameraSettings(cfg, section);
        loadFollowCameraSettings(cfg, section);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::configureLogLevel() const
{
    if (settings.notify_level == "INFO")
    {
        Logger::instance().level = LOG_LEVEL_INFO;
    }
    else if (settings.notify_level == "WARN")
    {
        Logger::instance().level = LOG_LEVEL_WARN;
    }
    else if (settings.notify_level == "FATAL")
    {
        Logger::instance().level = LOG_LEVEL_FATAL;
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initVsgOptions()
{
    options = create_default_vsg_options();
    options->setValue("ngGlassQuality",settings.ng_weather_quality);

    // Отключаем автоматическое создание узла CullNode в загружаемых моделях
    options->setValue("culling", !settings.disable_culling_node);

    // Отключение нативного загрузчика .gltf в VSG, чтобы использовать assimp
    options->setValue("disable_gltf", settings.disable_native_gltf_loader);

    GUIparams = GUIParams::create();
    GUIparams->ngOnlineWeather=settings.ng_online_weather;
    GUIparams->ng_season=settings.ng_online_weather?0:settings.ng_season;
    vsg::Data::Properties seasonalProps;seasonalProps.dataVariance=vsg::DYNAMIC_DATA;
    ngSeasonState=vsg::vec4Array::create(2,vsg::vec4(0,0,0,0),seasonalProps);ngSeasonState->at(1)=vsg::vec4(0,0,1,0);
    GUIparams->ng_fog=settings.ng_online_weather?false:settings.ng_atmosphere;
    GUIparams->ng_weather=settings.ng_online_weather?0:(settings.ng_weather_preset>=0?settings.ng_weather_preset:(settings.ng_atmosphere?2:0));
    ngEnvironment=vsg::vec4Value::create(vsg::vec4((GUIparams->ng_fog?1.0f:0.0f)+0.5f,float(GUIparams->ng_weather),0,0));
    ngEnvironment->properties.dataVariance=vsg::DYNAMIC_DATA;
    GUIparams->train_profile_backward = settings.train_profile_backward;
    GUIparams->train_profile_forward = settings.train_profile_forward;

    GUIparams->hud_background = ImVec4(settings.hud_background.x, settings.hud_background.y,
                                       settings.hud_background.z, settings.hud_background.w);
    GUIparams->hud_text = ImVec4(settings.hud_text.x, settings.hud_text.y,
                                 settings.hud_text.z, settings.hud_text.w);
    GUIparams->hud_button_off = ImVec4(settings.hud_button_off.x, settings.hud_button_off.y,
                                       settings.hud_button_off.z, settings.hud_button_off.w);
    GUIparams->hud_button_on = ImVec4(settings.hud_button_on.x, settings.hud_button_on.y,
                                      settings.hud_button_on.z, settings.hud_button_on.w);
    GUIparams->hud_button_hovered = ImVec4(settings.hud_button_hovered.x, settings.hud_button_hovered.y,
                                           settings.hud_button_hovered.z, settings.hud_button_hovered.w);
    GUIparams->hud_button_inactive = ImVec4(settings.hud_button_inactive.x, settings.hud_button_inactive.y,
                                            settings.hud_button_inactive.z, settings.hud_button_inactive.w);
    GUIparams->hud_button_inactive_text = ImVec4(settings.hud_button_inactive_text.x, settings.hud_button_inactive_text.y,
                                                 settings.hud_button_inactive_text.z, settings.hud_button_inactive_text.w);

    GUIparams->hud_current_train = ImVec4(settings.hud_current_train.x, settings.hud_current_train.y,
                                          settings.hud_current_train.z, settings.hud_current_train.w);
    GUIparams->hud_controlled_train = ImVec4(settings.hud_controlled_train.x, settings.hud_controlled_train.y,
                                             settings.hud_controlled_train.z, settings.hud_controlled_train.w);
    GUIparams->hud_warning_text = ImVec4(settings.hud_warning_text.x, settings.hud_warning_text.y,
                                         settings.hud_warning_text.z, settings.hud_warning_text.w);
    GUIparams->hud_timetable_delay = ImVec4(settings.hud_timetable_delay.x, settings.hud_timetable_delay.y,
                                            settings.hud_timetable_delay.z, settings.hud_timetable_delay.w);
    GUIparams->hud_timetable_past = ImVec4(settings.hud_timetable_past.x, settings.hud_timetable_past.y,
                                           settings.hud_timetable_past.z, settings.hud_timetable_past.w);
    GUIparams->hud_timetable_current = ImVec4(settings.hud_timetable_current.x, settings.hud_timetable_current.y,
                                              settings.hud_timetable_current.z, settings.hud_timetable_current.w);
    GUIparams->hud_timetable_future = ImVec4(settings.hud_timetable_future.x, settings.hud_timetable_future.y,
                                              settings.hud_timetable_future.z, settings.hud_timetable_future.w);

    GUIparams->hud_train_profile_grid = ImVec4(settings.hud_train_profile_grid.x, settings.hud_train_profile_grid.y,
                                               settings.hud_train_profile_grid.z, settings.hud_train_profile_grid.w);
    GUIparams->hud_train_profile_grid_label = ImVec4(settings.hud_train_profile_grid_label.x, settings.hud_train_profile_grid_label.y,
                                                     settings.hud_train_profile_grid_label.z, settings.hud_train_profile_grid_label.w);
    GUIparams->hud_train_profile_baseline = ImVec4(settings.hud_train_profile_baseline.x, settings.hud_train_profile_baseline.y,
                                                   settings.hud_train_profile_baseline.z, settings.hud_train_profile_baseline.w);
    GUIparams->hud_train_profile_curve = ImVec4(settings.hud_train_profile_curve.x, settings.hud_train_profile_curve.y,
                                                settings.hud_train_profile_curve.z, settings.hud_train_profile_curve.w);
    GUIparams->hud_train_profile_uncontrolled = ImVec4(settings.hud_train_profile_uncontrolled.x, settings.hud_train_profile_uncontrolled.y,
                                                        settings.hud_train_profile_uncontrolled.z, settings.hud_train_profile_uncontrolled.w);
    GUIparams->hud_train_profile_current = ImVec4(settings.hud_train_profile_current.x, settings.hud_train_profile_current.y,
                                                  settings.hud_train_profile_current.z, settings.hud_train_profile_current.w);
    GUIparams->hud_train_profile_controlled = ImVec4(settings.hud_train_profile_controlled.x, settings.hud_train_profile_controlled.y,
                                                      settings.hud_train_profile_controlled.z, settings.hud_train_profile_controlled.w);
    GUIparams->hud_train_profile_station_text = ImVec4(settings.hud_train_profile_station_text.x, settings.hud_train_profile_station_text.y,
                                                       settings.hud_train_profile_station_text.z, settings.hud_train_profile_station_text.w);
    GUIparams->hud_train_profile_signal_body = ImVec4(settings.hud_train_profile_signal_body.x, settings.hud_train_profile_signal_body.y,
                                                      settings.hud_train_profile_signal_body.z, settings.hud_train_profile_signal_body.w);
    GUIparams->hud_train_profile_signal_letter = ImVec4(settings.hud_train_profile_signal_letter.x, settings.hud_train_profile_signal_letter.y,
                                                        settings.hud_train_profile_signal_letter.z, settings.hud_train_profile_signal_letter.w);
    GUIparams->hud_train_profile_speed_limit_border = ImVec4(settings.hud_train_profile_speed_limit_border.x, settings.hud_train_profile_speed_limit_border.y,
                                                             settings.hud_train_profile_speed_limit_border.z, settings.hud_train_profile_speed_limit_border.w);
    GUIparams->hud_train_profile_speed_limit_fill = ImVec4(settings.hud_train_profile_speed_limit_fill.x, settings.hud_train_profile_speed_limit_fill.y,
                                                           settings.hud_train_profile_speed_limit_fill.z, settings.hud_train_profile_speed_limit_fill.w);
    GUIparams->hud_train_profile_speed_limit_text = ImVec4(settings.hud_train_profile_speed_limit_text.x, settings.hud_train_profile_speed_limit_text.y,
                                                           settings.hud_train_profile_speed_limit_text.z, settings.hud_train_profile_speed_limit_text.w);
    GUIparams->hud_train_profile_speed_limit_bg = ImVec4(settings.hud_train_profile_speed_limit_bg.x, settings.hud_train_profile_speed_limit_bg.y,
                                                         settings.hud_train_profile_speed_limit_bg.z, settings.hud_train_profile_speed_limit_bg.w);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
VkFormat getDepthFormat(int idx)
{
    switch (idx)
    {
    case 0:
        return VK_FORMAT_D16_UNORM;
    case 1:
        return VK_FORMAT_D24_UNORM_S8_UINT;
    case 2:
        return VK_FORMAT_D32_SFLOAT;
    case 3:
        return VK_FORMAT_D32_SFLOAT_S8_UINT;
    }

    return VK_FORMAT_D16_UNORM;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initWindowTraits()
{
    auto samples_bit_flag = [](int s) -> VkSampleCountFlags
    {
        if (s > 7)
        {
            return VK_SAMPLE_COUNT_8_BIT;
        }
        else if (s > 3)
        {
            return VK_SAMPLE_COUNT_4_BIT;
        }
        else if (s > 1)
        {
            return VK_SAMPLE_COUNT_2_BIT;
        }
        else
        {
            return VK_SAMPLE_COUNT_1_BIT;
        }
    };

    // std::uint32_t vulkan_version;
    // vkEnumerateInstanceVersion(&vulkan_version);

    windowTraits = vsg::WindowTraits::create();
    windowTraits->x = settings.x;
    windowTraits->y = settings.y;
    windowTraits->width = settings.width;
    windowTraits->height = settings.height;
    // windowTraits->vulkanVersion = vulkan_version; // VSG и так берет самую новую версию
    // windowTraits->swapchainPreferences.imageCount = 3;
    windowTraits->screenNum = settings.screen_number;
    windowTraits->fullscreen = settings.fullscreen;
    windowTraits->windowTitle = settings.name;
    windowTraits->decoration = settings.window_decoration;
    // VSG interprets this field as a mask; choose the best supported sample count <= requested.
    VkSampleCountFlags desiredSamples = samples_bit_flag(settings.samples);
    windowTraits->samples = desiredSamples | (desiredSamples - 1);

    windowTraits->depthFormat = getDepthFormat(settings.depthFormat);

    windowTraits->debugLayer = settings.enableDebugLayer;
    windowTraits->debugUtils = settings.enableDebugUtils;

    // Настройка вертикальной синхронизации (упрощенно - вкл/выкл)
    // MAILBOX = triple-buffered, no tearing, no stall on missed vsync
    // FIFO = double-buffered, waits for next vsync on miss (causes hitching)
    // IMMEDIATE = no sync at all (tearing)
    if (settings.vsync)
    {
        if (settings.max_fps <= 0)
        {
            windowTraits->swapchainPreferences.presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
        }
        else
        {
            windowTraits->swapchainPreferences.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        }
    }
    else
    {
        windowTraits->swapchainPreferences.presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }

    // auto deviceFeatures = windowTraits->deviceFeatures = vsg::DeviceFeatures::create(); // VSG и так создает deviceFeatures по умолчанию
    // deviceFeatures->get().samplerAnisotropy = VK_TRUE;                                  // и выставляет samplerAnisotropy в true

    auto deviceFeatures = windowTraits->deviceFeatures;
    deviceFeatures->get().depthClamp = VK_TRUE;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initWindow(bool try_screenNum_exception)
{
    try
    {
        window = vsg::Window::create(windowTraits);
        // Получаем инстанс Vulkan от созданного окна
        auto instance = window->getOrCreateInstance();
        // ОБЯЗАТЕЛЬНО создаем поверхность рендеринга!!!
        auto surface = window->getOrCreateSurface();
        // Поучаем список физических устройств
        auto physDevs = instance->getPhysicalDevices();

        // Пытаемся найти GPU по аппаратному ID (vendor + device)
        vsg::ref_ptr<vsg::PhysicalDevice> physDev;
        bool found_by_id = false;

        if (settings.physical_device_vendor_id != 0 && settings.physical_device_device_id != 0)
        {
            for (auto& dev : physDevs)
            {
                auto props = dev->getProperties();
                if (props.vendorID == settings.physical_device_vendor_id &&
                    props.deviceID == settings.physical_device_device_id)
                {
                    physDev = dev;
                    found_by_id = true;
                    break;
                }
            }
        }

        // Fallback на старый индекс, если не нашли по ID
        if (!found_by_id)
        {
            if (settings.physical_device < 0 || settings.physical_device > static_cast<int>(physDevs.size()) - 1)
            {
                settings.physical_device = 0;
            }
            physDev = physDevs[settings.physical_device];
        }

        auto props = physDev->getProperties();
        GUIparams->physicalDeviceName = QString(props.deviceName);

        // Устанавливаем устройство из настроек
        window->setPhysicalDevice(physDev);

        lockAltSound(window.get());
    }
    catch (const vsg::Exception& exception)
    {
        if ((exception.result == VK_ERROR_INVALID_EXTERNAL_HANDLE) && try_screenNum_exception)
        {
            LOG_WARN(exception.message.c_str());
            LOG_WARN("Try to use default display...");
            windowTraits->screenNum = -1;
            try
            {
                window = vsg::Window::create(windowTraits);
                lockAltSound(window.get());
            }
            catch (const vsg::Exception& e2)
            {
                LOG_FATAL(e2.message.c_str());
                LOG_FATAL("Fail to create window on fallback display");
                exit(1);
            }
        }
        else
        {
            LOG_FATAL(exception.message.c_str());
            LOG_FATAL("Fail to create window");
            exit(1);
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initCamera()
{
    const double windowWidth = static_cast<double>(window->extent2D().width);
    const double windowHeight = static_cast<double>(window->extent2D().height);
    const double aspectRatio = windowWidth / windowHeight;

    auto perspective = NgSpeedPerspective::create(
        settings.fovy,
        aspectRatio,
        settings.zNear,
        (ngMemoryPolicy.sceneryLimit>0.?std::min(settings.view_distance,ngMemoryPolicy.sceneryLimit):settings.view_distance)
    );

    const vsg::dvec3 route_start_point(0.0, 750.0, 0.0);
    const vsg::dvec3 eye = route_start_point + settings.free_cam_start;
    const vsg::dvec3 center = eye + vsg::dvec3(0.0, 1.0, 0.0);

    lookAt = vsg::LookAt::create(eye, center, vsg::dvec3(0.0, 0.0, 1.0));

    camera = vsg::Camera::create(perspective, lookAt, vsg::ViewportState::create(window->extent2D()));
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initScenegraph()
{
    root = vsg::Group::create();

    world_culling = WorldCulling::create(settings.culling_tiles_size_0, settings.culling_tiles_size_1);
    root->addChild(world_culling->world_root);
    if(!std::getenv("RRS_NG_DIAG_DISABLE_WORLD_WEATHER")) ngWorldRain=std::make_unique<NgWorldRain>(settings.ng_weather_quality);
    auto mainWeatherOnly=[&](vsg::ref_ptr<vsg::Node> n){auto gate=vsg::Switch::create();gate->addChild(vsg::Mask(ngmirror::originalMirrorMask),n);root->addChild(gate);};
    if(ngWorldRain) mainWeatherOnly(ngWorldRain->node());
    if(!std::getenv("RRS_NG_DIAG_DISABLE_SIGNAL_BEAMS")){ngSignalBeams=std::make_unique<NgSignalBeams>(settings.ng_weather_quality);root->addChild(ngSignalBeams->node());}
    ngWorldLeaves=std::make_unique<NgWorldRain>(settings.ng_weather_quality,true);mainWeatherOnly(ngWorldLeaves->node());
    ngArc=std::make_unique<ngarc::ArcEffect>(settings.ng_weather_quality);root->addChild(ngArc->node());
    ngDieselExhaust=std::make_unique<NgDieselExhaust>(settings.ng_weather_quality);root->addChild(ngDieselExhaust->node());
    if(!(std::getenv("RRS_NG_DYNAMIC_SOAK")&&std::getenv("RRS_NG_DIAG_DISABLE_WHEEL_SNOW"))){ngWheelSnow=std::make_unique<NgWheelSnow>(settings.ng_weather_quality);mainWeatherOnly(ngWheelSnow->node());}
    LOG_INFO("NG world-space precipitation layer initialized");

    // Модель неба - создаём в первую очередь,
    // до всего остального в сцене и до компиляции вьювера
    FileSystem& fs = FileSystem::getInstance();
    const std::string cfg_path = fs.getConfigDir() + fs.separator() + "skybox.xml";

    // Skybox* skybox = new Skybox(cfg_path, options);
    // GUIparams->skybox = skybox;
    // GUIparams->skybox_texture_data = skybox->getDefaultTexture();
    // GUIparams->skybox_textures = skybox->getTextures();

    // if (skybox->getNode())
    // {
    //     // root->addChild(skybox->getNode());
    // }

    skybox = std::make_unique<NewSkybox>(cfg_path, options, true,settings.ng_weather_quality,ngEnvironment);
    GUIparams->new_skybox = skybox.get();

    if (auto node = skybox->getNode())
    {
        root->addChild(node);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initLights()
{
    configureShaders();

    // Если тени включены, создаём настройки с количеством каскадов
    if (settings.shadow)
    {
        shadowSettings = vsg::HardShadows::create(settings.shadow_cascade);

        // Округляем разрешение карт теней до степени двойки
        // в разумных пределах от 2^8 (256x256) до 2^16 (65536x65536)
        int power_of_two = 8;
        while ((power_of_two < 16)
               && (settings.shadow_resolution > std::pow(2, power_of_two)))
        {
            ++power_of_two;
        }
        settings.shadow_resolution = std::pow(2, power_of_two);
    }

    // Настраиваем область отрисовки теней
    shadow_region = vsg::RegionOfInterest::create();
    shadow_region->points.resize(5);

    root->addChild(shadow_region);

    // Освещение
    sun = Sun::create(lookAt->eye, settings.ambient_intensity, settings.sun_intensity);
    root->addChild(sun);
    GUIparams->sun = sun;

    // Настраиваем общее освещение
    sun->ambient->color = vsg::vec3(settings.ambient_color);

    // Настраиваем солнечное освещение
    sun->sun->color = vsg::vec3(settings.sun_color);
    sun->sun->shadowSettings = shadowSettings;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
// RRS 1.9.4 shaders assume the VSG 1.1.13 shadow-map matrices already contain
// a 0.005 depth bias. VSG 1.1.17 moved it into its own shader interface.
// Restore the exact legacy directional/spot transforms in our in-memory
// shader copies only. Never rewrite the stock game's shared shader files.
static vsg::ref_ptr<vsg::ShaderStage> ngLegacyShadowFragment(
    const char* dir, const char* name, vsg::ref_ptr<const vsg::Options> options, int filter)
{
    auto stage = read_shader(dir, name, options);
    if (!stage || !stage->module) return stage;
    auto& source = stage->module->source;
    if (source.find("calculateShadowCoverageForDirectionalLightHard(") == std::string::npos ||
        source.find("RRSG_NG_LEGACY_SHADOW_BIAS") != std::string::npos ||
        source.find("uniform ShadowMapBias") != std::string::npos)
        return stage;

    std::string patched = source;
    unsigned forwardCount = 0, inverseCount = 0, filterCount = 0;
    for (const std::string light : {"Directional", "Spot"})
    {
        const bool spot = light == "Spot";
        for (const std::string method : {"Hard", "Soft", "PCSS"})
        {
            const std::string signature = "float calculateShadowCoverageFor" + light + "Light" + method + "(";
            auto begin = patched.find(signature);
            if (begin == std::string::npos) continue;
            auto end = patched.find("\n}", begin);
            if (end == std::string::npos) continue;
            auto addAfter = [&](const std::string& declaration, const std::string& suffix, unsigned& count) {
                auto pos = begin;
                while ((pos = patched.find(declaration, pos)) != std::string::npos && pos < end)
                {
                    auto semicolon = patched.find(");", pos);
                    if (semicolon == std::string::npos || semicolon >= end) break;
                    pos = semicolon + 2;
                    patched.insert(pos, suffix);
                    end += suffix.size();
                    pos += suffix.size();
                    ++count;
                }
            };
            // Left-multiply by the previous library's translate/scale in Z.
            addAfter("mat4 sm_matrix = mat4(", spot
                ? "\n        for (int ngc=0; ngc<4; ++ngc) sm_matrix[ngc].z *= 1.005; // RRSG_NG_LEGACY_SHADOW_BIAS"
                : "\n        for (int ngc=0; ngc<4; ++ngc) sm_matrix[ngc].z += 0.005 * sm_matrix[ngc].w; // RRSG_NG_LEGACY_SHADOW_BIAS", forwardCount);
            // PCSS also reconstructs blocker positions using the inverse matrix.
            addAfter("mat4 sm_matrix_inv = mat4(", spot
                ? "\n        sm_matrix_inv[2] /= 1.005;"
                : "\n        sm_matrix_inv[3] -= 0.005 * sm_matrix_inv[2];", inverseCount);
            // Sample the shadow map around the projected point. Four bilinear taps
            // cover neighbouring texels without noisy, rotating per-pixel patterns.
            if (method == "Hard" && filter > 0)
            {
                const std::string original = "overallCoverage = texture(sampler2DArrayShadow(shadowMaps, shadowMapShadowSampler), vec4(sm_tc.st, shadowMapIndex, sm_tc.z)).r;";
                auto pos = patched.find(original, begin);
                if (pos != std::string::npos && pos < end)
                {
                    const std::string common =
                        "vec2 ngtexel = 1.0 / vec2(textureSize(sampler2DArrayShadow(shadowMaps, shadowMapShadowSampler), 0).xy);\n"
                        "            overallCoverage = 0.0;\n";
                    const std::string balanced =
                        "            for (int ngy = -1; ngy <= 1; ngy += 2)\n"
                        "                for (int ngx = -1; ngx <= 1; ngx += 2)\n"
                        "                    overallCoverage += texture(sampler2DArrayShadow(shadowMaps, shadowMapShadowSampler), vec4(sm_tc.st + vec2(ngx, ngy) * ngtexel * 0.75, shadowMapIndex, sm_tc.z)).r * 0.25;";
                    const std::string high =
                        "            for (int ngy = -1; ngy <= 1; ++ngy)\n"
                        "                for (int ngx = -1; ngx <= 1; ++ngx)\n"
                        "                    overallCoverage += texture(sampler2DArrayShadow(shadowMaps, shadowMapShadowSampler), vec4(sm_tc.st + vec2(ngx, ngy) * ngtexel * 1.5, shadowMapIndex, sm_tc.z)).r * float((2-abs(ngx))*(2-abs(ngy))) / 16.0;";
                    // Wide 5x5 tent kernel, but do detailed sampling only near a shadow edge.
                    // Nine coarse samples are reused in the full 25-tap sum; uniformly lit
                    // or shadowed fragments avoid all 16 additional comparisons.
                    const std::string verySoft =
                        "            float ngMin=1.0, ngMax=0.0, ngSum=0.0;\n"
                        "            for (int ngy = -2; ngy <= 2; ngy += 2)\n"
                        "                for (int ngx = -2; ngx <= 2; ngx += 2) {\n"
                        "                    float ngSample = texture(sampler2DArrayShadow(shadowMaps, shadowMapShadowSampler), vec4(sm_tc.st + vec2(ngx, ngy) * ngtexel * 2.25, shadowMapIndex, sm_tc.z)).r;\n"
                        "                    ngMin=min(ngMin,ngSample); ngMax=max(ngMax,ngSample);\n"
                        "                    ngSum += ngSample * float((3-abs(ngx))*(3-abs(ngy)));\n"
                        "                }\n"
                        "            if (ngMax <= 0.00001 || ngMin >= 0.99999) { overallCoverage=ngMax; }\n"
                        "            else {\n"
                        "                for (int ngy = -2; ngy <= 2; ++ngy)\n"
                        "                    for (int ngx = -2; ngx <= 2; ++ngx) {\n"
                        "                        if ((abs(ngx)%2)==0 && (abs(ngy)%2)==0) continue;\n"
                        "                        ngSum += texture(sampler2DArrayShadow(shadowMaps, shadowMapShadowSampler), vec4(sm_tc.st + vec2(ngx, ngy) * ngtexel * 2.25, shadowMapIndex, sm_tc.z)).r * float((3-abs(ngx))*(3-abs(ngy)));\n"
                        "                    }\n"
                        "                overallCoverage=ngSum/81.0;\n"
                        "            }";
                    patched.replace(pos, original.size(), common + (filter == 1 ? balanced : (filter == 2 ? high : verySoft)));
                    ++filterCount;
                }
            }

        }
    }
    if (forwardCount == 8 && inverseCount == 2 && (filter == 0 || filterCount == 2))
    {
        source = std::move(patched);
        LOG_INFO("NG shadow edge filter %d active in %s (%u patched samples)", filter, name, filterCount);
        LOG_INFO("NG legacy shadow bias restored in %s (%u forward, %u inverse)", name, forwardCount, inverseCount);
    }
    else
    {
        LOG_WARN("NG legacy shadow compatibility skipped for %s: unexpected shader structure (%u/%u)", name, forwardCount, inverseCount);
    }
    return stage;
}


static vsg::ref_ptr<vsg::ShaderStage> ngAtmosphereFragment(vsg::ref_ptr<vsg::ShaderStage> stage,
     bool atmosphere, bool stableDetails, bool pbr,int quality=2)
{
    if (!stage || !stage->module || (!atmosphere && !stableDetails)) return stage;
    auto& original=stage->module->source;
    std::string code=original;
    if (stableDetails)
    {
        const std::string sample="texture(diffuseMap, texCoordDiffuse)";
        const std::string stable="texture(diffuseMap, texCoordDiffuse, 0.45 * smoothstep(12.0,100.0,length(eyePos)))";
        size_t pos=0; unsigned count=0;
        while((pos=code.find(sample,pos))!=std::string::npos){code.replace(pos,sample.size(),stable);pos+=stable.size();++count;}
        LOG_INFO("NG distant texture stability: %u diffuse samples adjusted",count);
    }
    if (atmosphere)
    {
        const std::string marker=pbr?"    color += emissive;":"    outColor.rgb = (color * ambientOcclusion) + emissiveColor.rgb;";
        const auto pos=code.find(marker);
        if(pos!=std::string::npos)
        {
            const std::string effect=R"glsl(
    // Work on reflected light only: emissive signals/instruments keep their original colour.
    float ngDay=0.0;
    if(numAmbientLights>0) ngDay=clamp(lightData.values[1].a*2.8,0.0,1.0);
    float ngDistance=length(eyePos);
    float ngHaze=mod(floor(ngEnvironment.value.x),2.0);
    float ngExposure=clamp(fract(ngEnvironment.value.x)*2.0,0.0,1.0);
    float ngFog=smoothstep(95.0,1700.0,ngDistance)*0.32*ngHaze;
    float ngRainAmount=abs(ngEnvironment.value.z);
    // Rain itself reduces distant visibility even when decorative haze is off.
    ngFog=clamp(ngFog+smoothstep(25.0,1150.0,ngDistance)*ngRainAmount*0.22,0.0,0.50);
    float ngStorm=smoothstep(0.45,0.90,ngRainAmount);
    float ngLoss=clamp(0.28*ngStorm+0.42*ngRainAmount+0.12*ngThunder(ngEnvironment.value.y),0.0,0.82);
    vec3 ngFogColor=mix(vec3(0.012,0.017,0.025),mix(vec3(0.52,0.63,0.72),vec3(0.20,0.23,0.27),ngLoss),ngDay);
    // Dry winter haze shares the same dark scattering floor as falling snow.
    if(int(floor(ngEnvironment.value.x/2.0))==4) ngFogColor=mix(vec3(.0036,.0051,.009),ngFogColor,smoothstep(.035,.18,ngDay));
    float ngLum=dot(color,vec3(0.2126,0.7152,0.0722));
    color=mix(vec3(ngLum),color,1.0+0.035*ngHaze);
    // Cloud cover reduces reflected daylight slightly; emissive lights remain untouched.
            color*=mix(1.0,0.87,step(2.5,ngEnvironment.value.y)*ngDay);
    color*=1.0-ngLoss*ngDay*0.22;
    float wetLum=dot(color,vec3(0.2126,0.7152,0.0722));
    color=mix(color,vec3(wetLum)*vec3(0.94,1.0,1.07),ngLoss*ngDay*0.24);
    // Atmospheric scattering applied to reflected light, not emissive signals.
    if(int(floor(ngEnvironment.value.y+.001))==13){
        float fogDistance=max(0.,ngDistance-5.);
        float veil=(1.-exp(-fogDistance*.020*clamp(ngEnvironment.value.w,0.,1.)))*smoothstep(5.,15.,ngDistance);
        vec3 denseFog=mix(vec3(.006,.009,.014),vec3(.55,.60,.64),smoothstep(.0,.85,ngDay));
        color=mix(max(color,vec3(0)),denseFog,clamp(veil,0.,1.));
    }else if(ngEnvironment.value.z < -0.001){
        // Snow in the air scatters ambient light, unlike a decorative haze.
        // Equal visibility on every graphics preset, with blizzards reducing it
        // much more than calm snow. Keep the driver's nearby cab surfaces clear.
        float preset=floor(ngEnvironment.value.y+0.001);
        float windy=max(1.0-step(.1,abs(preset-4.0)),step(9.5,preset));
        float blizzard=windy*smoothstep(.35,.95,ngRainAmount);
        float density=mix(.00025,.0036,ngRainAmount*ngRainAmount)+.0235*blizzard;
        // The airborne snow curtain must remain visible even in a station
        // packed with near geometry. It fades in outside the cab, not over
        // the driving desk, independently of the optional decorative haze.
        float veilStart=mix(8.0,4.0,blizzard);
        float range=max(0.0,ngDistance-veilStart);
        float snowFog=(1.0-exp(-range*density))*smoothstep(veilStart,mix(20.0,15.0,blizzard),ngDistance);
        vec3 ngOldSnowLight=mix(vec3(.016,.022,.035),vec3(.64,.69,.74),ngDay);
        // Dark sky scattering, not emission from snow. Near local lamps and actual
        // reflected lighting are unchanged; daytime/twilight above .18 is identical.
        vec3 snowLight=mix(vec3(.0036,.0051,.009),ngOldSnowLight,smoothstep(.035,.18,ngDay));
        color=mix(max(color,vec3(0)),snowLight,clamp(snowFog,0.0,.985));
    }else{
        color=mix(max(color,vec3(0)),ngFogColor,ngFog*(0.25+ngDay*0.75));
    }
    float rain=ngEnvironment.value.z;
    if(rain>0.001){
        float outdoors=smoothstep(3.0,10.0,ngDistance);
        float flash=ngFlash(ngEnvironment.value.y,ngEnvironment.value.w);
        color*=1.0+flash*0.34;
        if(outdoors>0.001){
#if NG_WEATHER_QUALITY >= 2
            color*=1.0-rain*outdoors*0.06;
#endif
            // Leave rain visible outside the shelter, but suppress nearby streaks under it.
            float nearExposure=mix(smoothstep(12.0,60.0,ngDistance),1.0,ngExposure);
            float streak=ngRainPattern(gl_FragCoord.xy,ngEnvironment.value.w,rain)*outdoors*nearExposure*smoothstep(30.0,80.0,ngDistance)*0.12;
            color=mix(color,color*0.75+vec3(0.28,0.29,0.30)*ngDay,streak);
        }
    }
)glsl";
            code.insert(pos,effect);
            auto mainPos=code.find("void main()");
            if(mainPos!=std::string::npos)code.insert(mainPos,ngweather::shaderHelpers(quality));
            const auto uniformPos=code.find("layout(location = 0) in vec3 eyePos;");
            if(uniformPos!=std::string::npos)
                code.insert(uniformPos,"layout(set = MATERIAL_DESCRIPTOR_SET, binding = 15) uniform NgEnvironment { vec4 value; } ngEnvironment;\n");
            else LOG_WARN("NG environment input declaration missing");
            LOG_INFO("NG atmosphere light and distance haze active");
        }
        else LOG_WARN("NG atmosphere: unexpected fragment shader; haze skipped");
    }
    original=std::move(code);
    stage->module->code.clear();
    return stage;
}

void RouteViewer::configureShaders()
{
    // За основу берём встроенные комплекты вершинного и фрагментного шейдера
    auto flat_shader = vsg::createFlatShadedShaderSet(options);
    auto pbr_shader = vsg::createPhysicsBasedRenderingShaderSet(options);
    auto phong_shader = vsg::createPhongShaderSet(options);

    // Загружаем свои варианты вершинного и фрагментного шейдера вместо встроенного
    FileSystem& fs = FileSystem::getInstance();
    const std::string shaders_dir_path = fs.getDataDir() + fs.separator() + "shaders";

    const auto vertex_shader = read_shader(shaders_dir_path.c_str(), "standard.vert", options);

    configure_shader_set(shaders_dir_path.c_str(), vertex_shader,
        "standard_flat_shaded.frag", options, "flat", flat_shader);
    configure_shader_set(vertex_shader, ngAtmosphereFragment(ngLegacyShadowFragment(shaders_dir_path.c_str(), "standard_pbr.frag", options, settings.ng_shadow_filter),true,false,true,settings.ng_weather_quality), "PBR", pbr_shader);
    configure_shader_set(vertex_shader, ngAtmosphereFragment(ngLegacyShadowFragment(shaders_dir_path.c_str(), "standard_phong.frag", options, settings.ng_shadow_filter),true,false,false,settings.ng_weather_quality), "Phong", phong_shader);

    for(auto shader:{pbr_shader,phong_shader})
        shader->addDescriptorBinding("ngEnvironment","",1,15,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,ngEnvironment);

    // Можем по своему настроить стадии графического конвейера
    auto vertexInputState = vsg::VertexInputState::create();
    auto inputAssemblyState = vsg::InputAssemblyState::create();
    auto rasterizationState = vsg::RasterizationState::create();
    auto colorBlendState = vsg::ColorBlendState::create();
    auto depthStencilState = vsg::DepthStencilState::create();
    auto multisampleState = vsg::MultisampleState::create();

    // Рисуем текстуры на обеих сторонах полигонов
    if (settings.draw_models_two_sided)
    {
        rasterizationState->cullMode = VK_CULL_MODE_NONE;
    }

    // Включаем отображение объектов за плоскостями отсечения
    // для корректной работы теней от объектов за пределами вида камеры
    if (settings.shadow)
    {
        rasterizationState->depthClampEnable = VK_TRUE;
    }

    colorBlendState->attachments = {
        {
            true,                               // blending enabled
            VK_BLEND_FACTOR_SRC_ALPHA,          // srcColorBlendFactor
            VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,// dstColorBlendFactor
            VK_BLEND_OP_ADD,                    // colorBlendOp
            VK_BLEND_FACTOR_ONE,                // srcAlphaBlendFactor
            VK_BLEND_FACTOR_ZERO,               // dstAlphaBlendFactor
            VK_BLEND_OP_ADD,                    // alphaBlendOp
            VK_COLOR_COMPONENT_R_BIT |
                VK_COLOR_COMPONENT_G_BIT |
                VK_COLOR_COMPONENT_B_BIT |
                VK_COLOR_COMPONENT_A_BIT
        }
    };

    vsg::GraphicsPipelineStates defaultGraphicsPipelineStates = {
        vertexInputState,
        inputAssemblyState,
        rasterizationState,
        colorBlendState,
        depthStencilState,
        multisampleState
    };

    flat_shader->defaultGraphicsPipelineStates = defaultGraphicsPipelineStates;
    pbr_shader->defaultGraphicsPipelineStates = defaultGraphicsPipelineStates;
    phong_shader->defaultGraphicsPipelineStates = defaultGraphicsPipelineStates;

#if 0
    // запись шейдеров в файл
        std::string file;

        file = shaders_dir_path + fs.separator() + "~custom_flat.vsgt";
        vsg::write(flat_shader, file, options);

        file = shaders_dir_path + fs.separator() + "~custom_pbr.vsgt";
        vsg::write(pbr_shader, file, options);

        file = shaders_dir_path + fs.separator() + "~custom_phong.vsgt";
        vsg::write(phong_shader, file, options);

        file = shaders_dir_path + fs.separator() + "~default_flat.vsgt";
        vsg::ref_ptr<vsg::ShaderSet> flat_default = vsg::createFlatShadedShaderSet();
        vsg::write(flat_default, file, options);

        file = shaders_dir_path + fs.separator() + "~default_pbr.vsgt";
        vsg::ref_ptr<vsg::ShaderSet> pbr_default = vsg::createPhysicsBasedRenderingShaderSet();
        vsg::write(pbr_default, file, options);

        file = shaders_dir_path + fs.separator() + "~default_phong.vsgt";
        vsg::ref_ptr<vsg::ShaderSet> phong_default = vsg::createPhongShaderSet();
        vsg::write(phong_default, file, options);

        exit(0);
#endif

    // Добавляем шейдеры в стандартные опции
    options->shaderSets.clear();
    options->shaderSets["flat"] = flat_shader;
    options->shaderSets["pbr"] = pbr_shader;
    options->shaderSets["phong"] = phong_shader;
    // The global weather state must not be cloned as an instance animation buffer.
    ngvsnow::protectUniforms(*options,{ngEnvironment});
    if(ngsignal::installAtmosphere(*options))LOG_INFO("NG direct signal atmospheric transmission enabled");
    ngcabatm::install(*options);
    if(settings.ng_stable_details)
    {
        ngTrackOptions=vsg::Options::create(*options);
        for(const auto& key:{std::string("pbr"),std::string("phong")})
        {
            auto base=options->shaderSets.at(key);
            auto track=vsg::ShaderSet::create(base->stages,base->defaultShaderHints);
            track->attributeBindings=base->attributeBindings;
            track->descriptorBindings=base->descriptorBindings;
            track->pushConstantRanges=base->pushConstantRanges;
            track->definesArrayStates=base->definesArrayStates;
            track->optionalDefines=base->optionalDefines;
            track->defaultGraphicsPipelineStates=base->defaultGraphicsPipelineStates;
            track->customDescriptorSetBindings=base->customDescriptorSetBindings;
            track->geometryHints=base->geometryHints;
            auto stage=base->stages.back();
            auto fragment=vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT,stage->entryPointName,stage->module->source,stage->module->hints);
            fragment->specializationConstants=stage->specializationConstants;
            track->stages.back()=ngAtmosphereFragment(fragment,false,true,key=="pbr");
            ngTrackOptions->shaderSets[key]=track;
        }
        LOG_INFO("NG detail filter scoped to route track models");
    }
    // Route KTX2 variants use the original glTF texture pipeline. Procedural seasonal snow uses no extra sampler.

    LOG_INFO("NG seasonal materials: procedural cover + authored KTX2 variants");
    for(int k=1;k<=11;k++){ngSeasonOptions[k]=ngseason::seasonalOptions((k==ngseason::Track||k==ngseason::TrackTbb)&&ngTrackOptions?ngTrackOptions:options,ngseason::Kind(k),ngSeasonState);if(ngSeasonOptions[k])ngvsnow::protectUniforms(*ngSeasonOptions[k],{ngSeasonState});}
    ngPuddleOptions[0]=ngpuddle::puddleOptions(options,false,ngSeasonState);
    ngPuddleOptions[1]=ngpuddle::puddleOptions(ngSeasonOptions[ngseason::Ground],true,ngSeasonState);
    ngPuddleOptions[2]=ngpuddle::puddleOptions(ngSeasonOptions[ngseason::Building],true,ngSeasonState);
    for(auto& puddleOptions:ngPuddleOptions)if(puddleOptions)ngvsnow::protectUniforms(*puddleOptions,{ngSeasonState});
    LOG_INFO("NG selective wet surface shaders: base %d ground %d building %d",int(bool(ngPuddleOptions[0])),int(bool(ngPuddleOptions[1])),int(bool(ngPuddleOptions[2])));
    ngvsnow::install(*options,ngvsnow::makeState());
    LOG_INFO("NG rolling stock snow profiles: exterior camera only");
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initView()
{
    constexpr double maxShadowDistance = 1e8;
    constexpr double lambda = 0.25;

    view = vsg::View::create();
    ngpipeline::configure(*view);
    if(ngpipeline::experimental()) LOG_INFO("NG test: graphics pipeline optimization disabled");
    view->camera = camera;
    view->viewDependentState->maxShadowDistance = maxShadowDistance;
    view->viewDependentState->shadowMapBias = vsg::ShadowMapBiasValue::create(); // VSG API compatibility (same as newer RRS source).
    view->viewDependentState->lambda = lambda;
    view->addChild(root);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initCommandGraph()
{
    auto renderGraph = vsg::RenderGraph::create(window, view);

    auto renderImGui = vsgImGui::RenderImGui::create(window, MyGui::create(GUIparams, options));
    renderGraph->addChild(renderImGui);

    commandGraph = vsg::CommandGraph::create(window, renderGraph);
    if(settings.ng_mirror_quality>0){
        try{
            ngMirrors=std::make_unique<ngmirror::Effect>(settings.ng_mirror_quality,window->getOrCreateDevice().get(),root);
            commandGraph->addChild(ngMirrors->prePasses());
            // Mirror surfaces only present in the main view, not the reflected scene.
            view->addChild(ngMirrors->surfaces());
        }catch(const std::exception& e){LOG_WARN("NG mirror allocation failed: %s",e.what());ngMirrors.reset();}
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initViewer()
{
    viewer = vsg::Viewer::create();

    viewer->addWindow(window);

    auto upd_server_control = UpdateControlToServerHandler::create(tcp_client.get(), [this](int idx){
        if(vehicles_handler)vehicles_handler->noteEvidenceControlInput(idx);
    });

    ngControlHandler = upd_server_control.get();
    upd_viewer_handler = UpdateViewerHandler::create(
        upd_server_control,
        camera,
        shadow_region,
        screenshot_writer.get(),
        traffic_lights_handler.get(),
        train_labels_handler.get(),
        vehicles_handler.get(),
        settings
    );

    auto upd_sound_manager_handler = UpdateSoundManagerHandler::create(lookAt, sound_manager.get());
    auto upd_statistis_handler = UpdateStatisticsHandler::create();

    auto close_viewer_handler = vsg::CloseHandler::create(viewer);
    close_viewer_handler->closeKey = vsg::KEY_Undefined;

    viewer->addEventHandler(vsgImGui::SendEventsToImGui::create());
    viewer->addEventHandler(NgWiperKeyHandler::create(GUIparams));
    viewer->addEventHandler(NgHudKeyHandler::create(GUIparams));
    viewer->addEventHandler(upd_server_control);
    viewer->addEventHandler(upd_viewer_handler);
    viewer->addEventHandler(upd_sound_manager_handler);
    viewer->addEventHandler(upd_statistis_handler);
    viewer->addEventHandler(close_viewer_handler);

    viewer->assignRecordAndSubmitTaskAndPresentation({commandGraph});

    // Перед компиляцией вьювера подсовываем ему наш кастомный DatabasePager
    vsg::ref_ptr<AnimatedDatabasePager> databasePager = AnimatedDatabasePager::create();
    databasePager->configureMemoryPolicy(ngMemoryPolicy,window->getOrCreateDevice().get(),settings.view_distance);
    databasePager->cullingScreenHeightRatio = settings.cullingScreenHeightRatio;
    for (auto& task : viewer->recordAndSubmitTasks)
    {
        task->databasePager = databasePager;
    }

    // Перед компиляцией вьювера применяем некоторые настройки
    auto resourceHints = vsg::ResourceHints::create();
    // Указываем количество потоков чтения 3d-моделей
    uint32_t numThreads = std::max(1u, std::thread::hardware_concurrency() / 2);
    uint32_t numReadThreads = std::min(ngMemoryPolicy.readThreads, numThreads);
    resourceHints->numDatabasePagerReadThreads = numReadThreads;
    // Указываем разрешение карты теней
    resourceHints->shadowMapSize = {static_cast<uint32_t>(settings.shadow_resolution),
                                    static_cast<uint32_t>(settings.shadow_resolution)};
    // Указываем допустимое количество источников света
    resourceHints->numLightsRange = {static_cast<uint32_t>(settings.num_lights),
                                     static_cast<uint32_t>(settings.num_lights + 1)};
    auto compileResult = viewer->compile(resourceHints);
    if(ngMirrors){ngMirrors->deactivate();auto passes=commandGraph->children.back();commandGraph->children.pop_back();commandGraph->children.insert(commandGraph->children.begin(),passes);}
    if (!compileResult)
    {
        LOG_WARN("Viewer compile returned empty result — some resources may not have been compiled");
    }

    // Задаем лимит выделение видеопамяти (для разработчиков! отладка работы на слабых системах!)
    auto device = window->getDevice();
    auto memPolls = device->deviceMemoryBufferPools.ref_ptr();

    if (memPolls)
    {
        memPolls->allocatedMemoryLimit = std::clamp(settings.allocatedMemoryLimit, 0.0, 1.0);
    }

    // Создаём вспомогательные потоки для чтения текстур 3d-моделей
    uint32_t numOpThreads = std::min(ngMemoryPolicy.operationThreads, numThreads);
    if (numOpThreads)
    {
        options->operationThreads = vsg::OperationThreads::create(numOpThreads, viewer->status);
    }

    GUIparams->viewer = viewer;
    GUIparams->vehicles_handler = vehicles_handler.get();
    GUIparams->viewer_handler = upd_viewer_handler.get();
    GUIparams->statistics_handler = upd_statistis_handler.get();
    GUIparams->controls_handler = upd_server_control.get();
    GUIparams->traffic_lights_handler = traffic_lights_handler.get();
    GUIparams->stations_handler = stations_handler.get();
    GUIparams->train_labels_handler = train_labels_handler.get();

    is_ready = true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initTcpClient()
{
    LOG_INFO("Starting init TCP-client");

    connect(tcp_client.get(), &TcpClient::connected, this, &RouteViewer::slotConnectedToSimulator);
    connect(tcp_client.get(), &TcpClient::disconnected, this, [this](){
        ngRecovering = true;
        ngRouteVerified = ngStationsVerified = ngSignalsVerified = ngVehiclesVerified = false;
        ngSubscriptionsSent = ngTopologyVerified = false;
        tcp_client->setCommandsEnabled(false);
        if (ngControlHandler) ngControlHandler->suspendManualControl();
        if (vehicles_handler) vehicles_handler->resetForReconnect();
        if (ngTurnouts) ngTurnouts->disconnect();
        GUIparams->status = QString::fromUtf8("\u041f\u043e\u0442\u0435\u0440\u044f\u043d\u0430 \u0441\u0432\u044f\u0437\u044c. \u041f\u0435\u0440\u0435\u043f\u043e\u0434\u043a\u043b\u044e\u0447\u0435\u043d\u0438\u0435...");
        LOG_INFO("NG reconnect: input suspended; old frames cleared");
    });
    connect(tcp_client.get(), &TcpClient::setRouteInfo, this, &RouteViewer::slotGetRouteInfoData);
    connect(tcp_client.get(), &TcpClient::setTopologyData, this, [this](QByteArray& data){
        if(!ngRouteVerified || ngFreshStartRequired)return;
        if(ngTurnouts && ngTurnouts->hasBindings()){
            std::map<QString,ngturnout::State> states;
            std::map<QString,ngturnout::Ends> ends;
            if(!ngturnout::readSnapshot(data,states,ends)){
                requireFreshStart("invalid topology snapshot");
                return;
            }
            ngTurnouts->snapshot(data);
        }
        ngTopologyVerified=true;
        beginSubscriptionsIfReady();
    });
    connect(tcp_client.get(), &TcpClient::setSwitchState, this, [this](QByteArray& data){if(ngRouteVerified && !ngFreshStartRequired && ngTurnouts)ngTurnouts->event(data);});
    connect(tcp_client.get(), &TcpClient::setSignalsData, this, &RouteViewer::slotGetSignalsData);
    connect(tcp_client.get(), &TcpClient::setStationsData, this, &RouteViewer::slotGetStationsData);
    connect(tcp_client.get(), &TcpClient::setVehiclesInfo, this, &RouteViewer::slotGetVehicleInfoData);
    connect(tcp_client.get(), &TcpClient::setVehicleControlled, this, [this](QByteArray& data){
        if(!ngSubscriptionsSent || !vehicles_handler->isUpdated() || !ngControlHandler)return;
        QDataStream ds(&data,QIODevice::ReadOnly);
        int current=-1,controlled=-1;
        QString currentMsg,controlledMsg;
        ds>>current>>currentMsg>>controlled>>controlledMsg;
        if(ds.status()==QDataStream::Ok)
            ngControlHandler->observeControlAck(controlled);
    });
    connect(tcp_client.get(), &TcpClient::sendLogMessage, this, &RouteViewer::slotRecvLogMessage);
    connect(tcp_client.get(), &TcpClient::connectionAbandoned, this, [this]() {
        LOG_ERROR("Connection to simulator abandoned — exiting viewer");
        is_connection_abandoned = true;
    });

    tcp_client->init(settings.tcp_config);

    GUIparams->tcp_client = tcp_client.get();

    LOG_INFO("TCP-client is initialized...OK");
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool RouteViewer::loadRoute()
{
    if (settings.route_dir_name.empty())
    {
        LOG_ERROR("Route directory name is empty");
        return false;
    }

    FileSystem& fs = FileSystem::getInstance();
    const std::string route_dir_path = fs.combinePath(fs.getRouteRootDir(), settings.route_dir_name);
    settings.route_dir_full_path = route_dir_path;

    // Загрузка информации о моделях в маршруте
    Route route;

    RouteLoader loader(settings.route_dir_full_path);
    loader.read_description();
    loader.parse_objects_ref(route);
    loader.parse_route_map(route);
    const auto turnoutBudget=ngmemory::sample(window->getOrCreateDevice().get());
    const auto& turnoutHardware=ngMemoryPolicy.hardware;
    const bool allowComposite=ngMemoryPolicy.tier==ngmemory::Tier::Normal&&!turnoutHardware.integrated&&turnoutHardware.localMb>=6144&&turnoutHardware.ramMb>=12288&&(!turnoutBudget.gpuKnown||turnoutBudget.gpuAvailableMb>=4096)&&qEnvironmentVariableIntValue("RRS_NG_DISABLE_COMPOSITE_TURNOUTS")==0;
    ngTurnouts=std::make_unique<ngturnout::Visuals>(route_dir_path,allowComposite);

    unsigned ngTrackCount=0,ngTbbCount=0,ngConiferAtlasCount=0,ngPuddleCount=0; size_t ngPuddlePlacementCount=0;
    ngRoofExposure=std::make_unique<ngroof::Index>();
    ngTrees=std::make_unique<ngseason::TreeIndex>();
    // Authored texture substitutions use launch season, not mutable per-frame IO. Online uses shared live seasonal shader.
    std::shared_ptr<ngseason::TextureFamilies> families;
    if(!settings.ng_online_weather&&settings.ng_season>0){families=std::make_shared<ngseason::TextureFamilies>(QString::fromUtf8(route_dir_path.c_str()),settings.ng_season);if(!families->available())families.reset();}
    GUIparams->ngSeasonTextures=bool(families);
    if(families){ngSeasonOptions[0]=vsg::Options::create(*options);for(int k=0;k<=11;k++)if(ngSeasonOptions[k])ngSeasonOptions[k]->findFileCallback=[families](const vsg::Path& path,const vsg::Options* opt){return families->resolve(path,opt);};for(auto& puddleOptions:ngPuddleOptions)if(puddleOptions)puddleOptions->findFileCallback=[families](const vsg::Path& path,const vsg::Options* opt){return families->resolve(path,opt);};}
    // Создание PagedLOD для моделей в маршруте
    for (auto& [label, transforms] : route.route_map)
    {
        auto found_it = route.object_ref.find(label);
        if (found_it == route.object_ref.end())
        {
            continue;
        }

        const std::string model_filename_path = route_dir_path + found_it->second;
        if (!vsg::fileExists(model_filename_path))
        {
            LOG_WARN("Fail to find file: %s", model_filename_path.c_str());
            continue;
        }

        {
            auto seasonKind=ngseason::classify(found_it->second);
            if(seasonKind==ngseason::Track){seasonKind=ngseason::classifyTrackAtlas(model_filename_path);if(seasonKind==ngseason::TrackTbb)++ngTbbCount;}else if(seasonKind==ngseason::None&&ngseason::lower(found_it->second).find("/tracks/")!=std::string::npos&&ngseason::classifyTrackAtlas(model_filename_path)==ngseason::TrackTbb){seasonKind=ngseason::TrackTbbCards;++ngTbbCount;}
            if(seasonKind==ngseason::Trees){seasonKind=ngseason::classifyTreeAtlas(model_filename_path);if(seasonKind==ngseason::Conifer)++ngConiferAtlasCount;}
            // Roads/platforms can be elevated: never treat them as infinite solid earth.
            const auto snowModelPath=ngseason::lower(found_it->second);const auto snowSlash=snowModelPath.find_last_of('/');
            const auto snowName=snowModelPath.substr(snowSlash==std::string::npos?0:snowSlash+1);
            const bool earthTerrain=(seasonKind==ngseason::Ground||seasonKind==ngseason::TrackBed)&&snowName.rfind("asfalt",0)!=0&&snowName.rfind("road_",0)!=0&&snowModelPath.find("/roads/")==std::string::npos&&snowModelPath.find("/bridges/")==std::string::npos;
            const auto treeProfiles=seasonKind==ngseason::Trees?ngseason::leafProfiles(model_filename_path):ngleaf::Profiles{};
            const double roofRadius=!earthTerrain&&ngroof::candidate(found_it->second)?ngroof::radiusHint(model_filename_path):0.0;
            const double weatherRadius=ngvisibility::staticRadius(model_filename_path);
            const double arcRadius=ngarc::wireCandidate(found_it->second)?ngroof::radiusHint(model_filename_path):0.;
            const double terrainRadius=earthTerrain?(weatherRadius>0.?weatherRadius:ngroof::radiusHint(model_filename_path)):0.;
            auto pagedLOD = vsg::PagedLOD::create();
            pagedLOD->bound = vsg::dsphere(vsg::dvec3(0.0, 0.0, 0.0), weatherRadius>0.0?weatherRadius:settings.view_distance);
            pagedLOD->children[0] = vsg::PagedLOD::Child{0.0, {}};
            pagedLOD->filename = model_filename_path;
            pagedLOD->options = options;
            if(ngTrackOptions)
            {
                std::string url=found_it->second;
                std::replace(url.begin(),url.end(),'\\','/');
                std::transform(url.begin(),url.end(),url.begin(),[](unsigned char c){return char(std::tolower(c));});
                const auto slash=url.find_last_of('/');
                const auto name=url.substr(slash==std::string::npos?0:slash+1);
                // Only real rail/track meshes; not nasip, overhead wires, poles, consoles or buildings.
                const bool trackDir=url.find("/tracks/")!=std::string::npos||url.find("/models/")!=std::string::npos;
                const bool trackName=name.rfind("1track",0)==0||name.rfind("2track",0)==0||name.rfind("tsm_track",0)==0||name.rfind("tbb_rails",0)==0||name.rfind("track_",0)==0;
                if(trackDir&&trackName){pagedLOD->options=ngTrackOptions;++ngTrackCount;}
            }

            if(ngSeasonOptions[seasonKind])pagedLOD->options=ngSeasonOptions[seasonKind]; if((seasonKind==ngseason::None||seasonKind==ngseason::Ground||seasonKind==ngseason::Building)&&ngpuddle::eligible(model_filename_path)){const size_t pi=seasonKind==ngseason::Ground?1:seasonKind==ngseason::Building?2:0;if(ngPuddleOptions[pi]){pagedLOD->options=ngPuddleOptions[pi];++ngPuddleCount;ngPuddlePlacementCount+=transforms.size();}}
            for (auto& transform : transforms)
            {
                auto turnoutNode=ngTurnouts->instance(label,transform,pagedLOD->options,pagedLOD);
                vsg::vec3& rotation_deg = transform.rotation_deg;

                auto matrix = vsg::MatrixTransform::create();
                rotation_deg.x = -vsg::radians(rotation_deg.x);
                rotation_deg.y = -vsg::radians(rotation_deg.y);
                rotation_deg.z = -vsg::radians(rotation_deg.z);

                auto rotate_x = vsg::rotate(rotation_deg.x, vsg::vec3(1.0f, 0.0f, 0.0f));
                auto rotate_y = vsg::rotate(rotation_deg.y, vsg::vec3(0.0f, 1.0f, 0.0f));
                auto rotate_z = vsg::rotate(rotation_deg.z, vsg::vec3(0.0f, 0.0f, 1.0f));
                auto translate = vsg::translate(transform.translation);

                matrix->matrix = translate * rotate_z * rotate_y * rotate_x;
                if(turnoutNode)matrix->addChild(turnoutNode);else matrix->addChild(pagedLOD);

                vsg::dvec3 position = vsg::dvec3(matrix->matrix[3][0], matrix->matrix[3][1], matrix->matrix[3][2]);
                world_culling->add(position, matrix,weatherRadius,seasonKind==ngseason::Ground||seasonKind==ngseason::TrackBed||seasonKind==ngseason::Grass||seasonKind==ngseason::Trees||seasonKind==ngseason::Building||seasonKind==ngseason::Conifer);
                if(roofRadius>0)ngRoofExposure->add(matrix,pagedLOD,roofRadius);
                if(ngArc&&arcRadius>0)ngArc->addWire(matrix,pagedLOD,arcRadius);
                if(terrainRadius>0)ngRoofExposure->addTerrain(matrix,pagedLOD,terrainRadius);
                if(treeProfiles)ngTrees->add(treeProfiles,matrix->matrix);
            }
        }
    }

    if(ngArc)LOG_INFO("NG pantograph wire index: %llu candidate placements",(unsigned long long)ngArc->wireCount());
    LOG_INFO("NG track-specific filtering: %u model definitions",ngTrackCount);
    LOG_INFO("NG selected puddle surfaces: %u models, %llu placements",ngPuddleCount,(unsigned long long)ngPuddlePlacementCount);
    LOG_INFO("NG verified seasonal atlases: %u TBB track models, %u conifer aliases",ngTbbCount,ngConiferAtlasCount);
    LOG_INFO("NG autumn leaf index: %llu verified tree placements, %llu shared canopy instances",(unsigned long long)ngTrees->placements(),(unsigned long long)ngTrees->crowns());
    LOG_INFO("NG rain shelter index: %llu candidate route placements",(unsigned long long)ngRoofExposure->stats().placements);
    LOG_INFO("NG snow terrain index: %llu verified ground placements",(unsigned long long)ngRoofExposure->terrainPlacements());
    route.object_ref.clear();
    route.route_map.clear();

    return true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotRecvLogMessage(QString msg)
{
    LOG_INFO("%s", msg.toStdString().c_str());
    if (!ngFreshStartRequired) GUIparams->status = msg;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotConnectedToSimulator()
{
    if(ngFreshStartRequired) return;
    ngRecovering = ngRecovering || ngEverConnected;
    ngEverConnected = true;
    ngRouteVerified = ngStationsVerified = ngSignalsVerified = ngVehiclesVerified = false;
    ngSubscriptionsSent = ngTopologyVerified = false;
    ngHandshakeStarted = std::chrono::steady_clock::now();
    tcp_client->setCommandsEnabled(false);
    LOG_INFO("Connected to server...OK");
    LOG_INFO("Send request for route info");
    tcp_client->sendRequest(STYPE_REQUEST_ROUTE_INFO);
    GUIparams->status = QString::fromUtf8("\u0421\u0432\u044f\u0437\u044c \u0435\u0441\u0442\u044c. \u041f\u0440\u043e\u0432\u0435\u0440\u043a\u0430 \u0441\u0435\u0430\u043d\u0441\u0430...");
}

void RouteViewer::requireFreshStart(const char* reason)
{
    if(ngFreshStartRequired)return;
    ngFreshStartRequired = true;
    ngRecovering = false;
    tcp_client->setCommandsEnabled(false);
    if(ngControlHandler)ngControlHandler->suspendManualControl();
    if(vehicles_handler)vehicles_handler->resetForReconnect();
    if(ngTurnouts)ngTurnouts->disconnect();
    tcp_client->stopReconnect();
    LOG_ERROR("NG reconnect: restart required: %s", reason);
    GUIparams->status = QString::fromUtf8("\u0421\u0435\u0430\u043d\u0441 \u0438\u0437\u043c\u0435\u043d\u0438\u043b\u0441\u044f. \u041f\u0435\u0440\u0435\u0437\u0430\u043f\u0443\u0441\u0442\u0438\u0442\u0435 \u0438\u0433\u0440\u0443.");
}

void RouteViewer::tickReconnect()
{
    if(ngFreshStartRequired)return;
    if(vehicles_handler && vehicles_handler->reconnectTimeRewound())
    {
        requireFreshStart("simulation time reset");
        return;
    }
    if(ngRecovering && tcp_client->isConnected() &&
        std::chrono::steady_clock::now() - ngHandshakeStarted > std::chrono::seconds(30))
    {
        requireFreshStart("timed out waiting for a complete fresh snapshot");
        return;
    }
    if(ngControlHandler && ngControlHandler->manualControlEnabled() &&
       !ngRecovering && ngSubscriptionsSent && tcp_client->isConnected() &&
       GUIparams->status.startsWith(QString::fromUtf8("\u0421\u0432\u044f\u0437\u044c \u0432\u043e\u0441\u0441\u0442\u0430\u043d\u043e\u0432\u043b\u0435\u043d\u0430")))
        GUIparams->status.clear();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetRouteInfoData(QByteArray &data)
{
    if (ngFreshStartRequired || ngRouteVerified) return;
    if (is_route)
    {
        if(data != ngRouteIdentity){requireFreshStart("route changed");return;}
    }
    else
    {
        simulator_route_info_t route_info;
        route_info.deserialize(data);
        settings.route_dir_name = route_info.route_dir_name.toStdString();
        LOG_INFO("Get route directory name: %s", settings.route_dir_name.c_str());
        if (!loadRoute()) { requireFreshStart("cannot load route"); return; }
        is_route=true;
        ngRouteIdentity=data;
        GUIparams->latitude=route_info.latitude;
        GUIparams->longitude=route_info.longitude;
    }
    ngRouteVerified=true;
    ngHandshakeStarted=std::chrono::steady_clock::now();
    if(ngTurnouts&&ngTurnouts->hasBindings())tcp_client->sendRequest(STYPE_REQUEST_TOPOLOGY_DATA);
    else ngTopologyVerified=true;
    LOG_INFO("Send request for stations data");
    tcp_client->sendRequest(STYPE_REQUEST_STATIONS_DATA);
    LOG_INFO("Send request for signals data");
    tcp_client->sendRequest(STYPE_REQUEST_SIGNALS_DATA);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetSignalsData(QByteArray &sig_data)
{
    if(ngFreshStartRequired || !ngRouteVerified || ngSignalsVerified)return;
    LOG_INFO("Got signals data from server");
    if (is_signals)
    {
        if(!traffic_lights_handler->refreshSnapshot(sig_data))
        { requireFreshStart("signal layout changed"); return; }
    }
    else
    {
        is_signals = traffic_lights_handler->load(sig_data, settings.route_dir_full_path, world_culling, options);
        if(!is_signals){ requireFreshStart("signal load failed");return; }
        connect(tcp_client.get(), &TcpClient::updateSignal, this, [this](QByteArray data){
            if(ngSignalsVerified && !ngFreshStartRequired) traffic_lights_handler->slotUpdateSignal(data);
        });
    }
    ngSignalsVerified=true;
    ngHandshakeStarted=std::chrono::steady_clock::now();
    LOG_INFO("Send request for vehicles info");
    tcp_client->sendRequest(STYPE_REQUEST_VEHICLES_INFO);
    beginSubscriptionsIfReady();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetStationsData(QByteArray &stations_data)
{
    LOG_INFO("Got stations data from server (%lld bytes)",
             static_cast<long long>(stations_data.size()));

    if(ngFreshStartRequired || !ngRouteVerified || ngStationsVerified)return;
    if (is_stations)
    {
        if(stations_data != ngStationsIdentity){requireFreshStart("stations changed"); return;}
        ngStationsVerified = true;
        beginSubscriptionsIfReady();
        return;
    }
    is_stations = true;
    ngStationsIdentity = stations_data;
    ngStationsVerified = true;
    beginSubscriptionsIfReady();

    if (!stations_handler->load(stations_data, options))
    {
        LOG_WARN("Fail to load stations data");
        return;
    }

    stations_handler->setVisible(GUIparams->hud_show_stations);

    auto stations_node = stations_handler->getRootNode();

    // Компилируем подграф до подключения его в сцену
    if (!viewer->compileManager)
    {
        LOG_ERROR("No compile manager in viewer");
        return;
    }

    auto compile_result = viewer->compileManager->compile(stations_node);
    if (!compile_result)
    {
        LOG_ERROR("Fail to compile stations scene graph (VkResult %d)",
                  compile_result.result);
        return;
    }

    // Подключаем подграф в сцену и обновляем viewer в фазе update
    viewer->addUpdateOperation(
        Merge::create(viewer, root, stations_node, compile_result),
        vsg::UpdateOperations::ONE_TIME);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetVehicleInfoData(QByteArray &data)
{
    if(ngFreshStartRequired || !ngRouteVerified || ngVehiclesVerified)return;
    if (is_vehicles)
    {
        if(data != ngVehiclesIdentity){requireFreshStart("rolling-stock list changed");return;}
        ngVehiclesVerified=true;
        beginSubscriptionsIfReady();
        return;
    }

    GUIparams->status = QString("Загрузка подвижного состава...");

    is_vehicles = vehicles_handler->load(data, settings, options);

    GUIparams->status = QString("");

    if (!is_vehicles)
    {
        return;
    }

    connect(tcp_client.get(), &TcpClient::setTrainInfo,
            vehicles_handler.get(), &VehiclesHandler::slotGetTrainsData);

    // Слот вызывается после slotGetTrainsData (порядок подключения сохраняется),
    // поэтому данные о поездах уже десериализованы в vehicles_handler
    connect(tcp_client.get(), &TcpClient::setTrainInfo,
            this, &RouteViewer::slotGetTrainsData);

    // Position and state data use DirectConnection — the SPSC ring buffer
    // and atomic flags make these safe without locks
    connect(tcp_client.get(), &TcpClient::setVehiclesPositions,
            vehicles_handler.get(), &VehiclesHandler::slotGetVehiclesPosData, Qt::DirectConnection);

    connect(tcp_client.get(), &TcpClient::setVehiclesData,
            vehicles_handler.get(), &VehiclesHandler::slotGetVehiclesStateData, Qt::DirectConnection);

    connect(tcp_client.get(), &TcpClient::setVehicleControlled,
            vehicles_handler.get(), &VehiclesHandler::slotGetVehicleControlled);

    connect(tcp_client.get(), &TcpClient::setTrainProfile,
            vehicles_handler.get(), &VehiclesHandler::slotGetTrainProfileData, Qt::DirectConnection);

    connect(vehicles_handler.get(), &VehiclesHandler::updated,
            this, &RouteViewer::slotUpdated);

    root->addChild(vehicles_handler->getExterior());
    ngVehiclesIdentity=data;
    ngVehiclesVerified=true;
    beginSubscriptionsIfReady();
}

void RouteViewer::beginSubscriptionsIfReady()
{
    if(ngFreshStartRequired || ngSubscriptionsSent || !ngRouteVerified || !ngStationsVerified ||
       !ngSignalsVerified || !ngVehiclesVerified || !ngTopologyVerified || !tcp_client->isConnected())return;
    ngSubscriptionsSent=true;
    ngHandshakeStarted=std::chrono::steady_clock::now();
    vehicles_handler->acceptFreshUpdates();
    LOG_INFO("Send request for continuous vehicles update");
    if(ngRecovering)LOG_INFO("NG reconnect: route, stations, signals and rolling-stock identity verified; resubscribing");
    tcp_client->sendRequest(STYPE_REQUEST_TRAINS_UPDATE);
    tcp_client->sendRequest(STYPE_REQUEST_VEHICLES_POS_UPDATE, static_cast<double>(settings.vehicles_pos_update_interval) * 0.001);
    tcp_client->sendRequest(STYPE_REQUEST_VEHICLES_STATE_UPDATE, static_cast<double>(settings.vehicles_state_update_interval) * 0.001);
    tcp_client->sendRequest(STYPE_REQUEST_VEHICLE_CONTROLLED_UPDATE, static_cast<double>(settings.vehicle_controled_update_interval) * 0.001);
    tcp_client->sendTrainProfileRequest(static_cast<double>(settings.train_profile_update_interval) * 0.001,
                                        settings.train_profile_backward,
                                        settings.train_profile_forward);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetTrainsData(QByteArray &data)
{
    if (!ngSubscriptionsSent || !is_vehicles || !train_labels_handler || !viewer || !root)
        return;

    // Данные о поездах уже десериализованы в vehicles_handler
    const auto& trains = vehicles_handler->getTrainsInfo();
    if (trains.empty())
        return;

    // Подписи уже созданы, список поездов не изменился — выходим
    if (train_labels_node && !train_labels_handler->needRebuild(trains))
        return;

    if (!train_labels_handler->setup(options, trains))
    {
        LOG_WARN("Fail to create train name labels");
        return;
    }

    auto new_node = train_labels_handler->getRootNode();

    // Удаляем старый подграф подписей из сцены
    if (train_labels_node)
    {
        viewer->addUpdateOperation(
            RemoveFromParent::create(root, train_labels_node),
            vsg::UpdateOperations::ONE_TIME);
    }

    if (!viewer->compileManager)
    {
        LOG_ERROR("No compile manager in viewer");
        return;
    }

    auto compile_result = viewer->compileManager->compile(new_node);
    if (!compile_result)
    {
        LOG_ERROR("Fail to compile train name labels (VkResult %d)",
                  compile_result.result);
        return;
    }

    // Подключаем подграф в сцену и обновляем viewer в фазе update
    viewer->addUpdateOperation(
        Merge::create(viewer, root, new_node, compile_result),
        vsg::UpdateOperations::ONE_TIME);

    train_labels_node = new_node;

    train_labels_handler->setVisible(GUIparams->hud_show_train_labels);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotUpdated()
{
    if(ngFreshStartRequired || !ngSubscriptionsSent || !tcp_client->isConnected())return;
    tcp_client->setCommandsEnabled(true);
    if(ngRecovering)
    {
        ngRecovering=false;
        LOG_INFO("NG reconnect: fresh train/state/position data received; press Enter to take control");
        GUIparams->status=QString::fromUtf8("\u0421\u0432\u044f\u0437\u044c \u0432\u043e\u0441\u0441\u0442\u0430\u043d\u043e\u0432\u043b\u0435\u043d\u0430. Enter - \u0432\u0437\u044f\u0442\u044c \u0443\u043f\u0440\u0430\u0432\u043b\u0435\u043d\u0438\u0435.");
        return;
    }
    GUIparams->status.clear();
    // Камера в кабину ПЕ через фиктивное нажатие F1
    vsg::KeyPressEvent keyPress(window, viewer->getFrameStamp()->time, vsg::KEY_F1, vsg::KEY_F1, vsg::MODKEY_OFF);
    upd_viewer_handler->apply(keyPress);
}
