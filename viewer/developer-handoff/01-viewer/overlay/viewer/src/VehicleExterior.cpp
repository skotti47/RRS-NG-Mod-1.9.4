#include "VehicleExterior.h"
#include "NgVehicleSnow.h"
#include "NgCabVisibility.h"
#include "NgCabAtmosphere.h"
#include "NgVehicleInitialBounds.h"

#include "AnimatedPagedLOD.h"
#include "CfgReader.h"
#include "filesystem.h"
#include "Logger.h"
#include "ProcAnimation.h"
#include "sound-manager.h"
#include "NgWeatherAudioMix.h"
#include <algorithm>

#include <vsg/core/Array.h>
#include <vsg/maths/vec2.h>

#include <QDomNode>

#include <iostream>
#include <sstream>
#include <string>
#include <vector>

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void VehicleExterior::step(float t,float dt,std::vector<float>* server_signals,bool localDetail)
{
    for(const auto& plod:animated_nodes){
        if(!plod||!plod->children[0].node||!plod->animations_map)continue;
        auto& map=*plod->animations_map;
        std::lock_guard lock(map.mutex);
        for(const auto& entry:map.animations){
            auto& animation=entry.second;if(!animation)continue;
            // Always point at the current front buffer, even after skipped visual frames.
            animation->setSignals(server_signals);
            animation->setLocalDisplayDetail(localDetail);
            animation->step(t,dt);
        }
    }
}
bool VehicleExterior::loadVehicle(const std::string& cfg_dir, const std::string& cfg_file, SoundManager* sm, vsg::ref_ptr<vsg::Options> options)
{
    // Open vehicle config file
    FileSystem& fs = FileSystem::getInstance();
    const std::string relative_config_path = cfg_dir + fs.separator() + cfg_file + ".xml";
    const std::string cfg_path = fs.combinePath(fs.getVehiclesDir(), relative_config_path);

    CfgReader cfg;
    if (!cfg.load(cfg_path.c_str()))
    {
        LOG_WARN("Fail to open config file: %s", cfg_path.c_str());
        return false;
    }

    // Camera positions in vehicle cabines
    load_cabine_positions(cfg_path, cfg);

    // Vehicle sounds
    load_sounds(cfg_path, cfg, sm);

    // Vehicle 3d-models
    load_models(cfg_path, cfg, options);

    // Check old config format
    if (transform->children.size() == 0)
    {
        load_body_model(cfg_path, cfg, options);
        load_cabine_model(cfg_path, cfg, options);
    }

    // Fail open if a malformed/modded config has no separately loaded exterior.
    if(ngSeparateCabGate&&transform->children.size()==1){
        ngSeparateCabGate->setAllChildren(true);ngSeparateCabGate={};
    }
    transform->setValue("name", cfg_file);
    return (transform->children.size() > 0);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool VehicleExterior::load_cabine_positions(const std::string &cfg_path, CfgReader &cfg)
{
    QDomNode secNode = cfg.getFirstSection("Cabine");
    if (secNode.isNull())
    {
        LOG_WARN("Fail to find section <Cabine> in config file: %s", cfg_path.c_str());
        return false;
    }

    driver_pos.clear();
    driver_dir.clear();

    while (true)
    {
        vsg::dvec3 dp = {0.0, 0.0, 0.0};
        QString DriverPos = "";
        if (cfg.getString(secNode, "DriverPos", DriverPos))
        {
            std::istringstream ss(DriverPos.toStdString());
            ss >> dp.x >> dp.y >> dp.z;
        }
        driver_pos.push_back(dp);

        double dd = 0.0;
        cfg.getDouble(secNode, "DriverDir", dd);
        driver_dir.push_back(vsg::radians(dd));

        secNode = cfg.getNextSection();
        if (secNode.isNull())
            return true;
    }
    return true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool VehicleExterior::load_sounds(const std::string &cfg_path, CfgReader &cfg, SoundManager* sm)
{
    QString soundsDir = "";
    cfg.getString("Vehicle", "SoundDir", soundsDir);
    if (soundsDir.isEmpty())
    {
        LOG_WARN("Fail to read parameter <SoundDir> in config file: %s", cfg_path.c_str());
        return false;
    }

    const std::string sounds_dir = soundsDir.toStdString();
    sounds_id = sm->loadVehicleSounds(sounds_dir);
    // Match filenames to the SignalID in the same model's sounds.xml. Only keep IDs
    // actually loaded by SoundManager; no hardcoded signal numbers or keyboard guesses.
    ngPrioritySoundSignals.clear();
    ngPriorityOneShots.clear();
    ngPriorityEpkMapped=false;
    const auto& fs=FileSystem::getInstance();
    CfgReader soundCfg;
    const std::string soundCfgPath=fs.getSoundsDir()+fs.separator()+sounds_dir+fs.separator()+"sounds.xml";
    if(soundCfg.load(QString(soundCfgPath.c_str()))) {
        for(auto section=soundCfg.getFirstSection("Sound");!section.isNull();section=soundCfg.getNextSection()) {
            int id=-1;QString filename;bool loop=false;
            soundCfg.getInt(section,"SignalID",id);
            soundCfg.getString(section,"Filename",filename);
            soundCfg.getBool(section,"Loop",loop);
            if(id<0||!ngweather::criticalSoundName(filename.toStdString()))continue;
            const auto idx=static_cast<std::size_t>(id);
            const bool loaded=std::any_of(sounds_id.begin(),sounds_id.end(),[&](std::size_t sid){return sm->getSignalID(sid)==idx;});
            if(!loaded)continue;
            if(loop) {
                if(std::find(ngPrioritySoundSignals.begin(),ngPrioritySoundSignals.end(),idx)==ngPrioritySoundSignals.end())
                    ngPrioritySoundSignals.push_back(idx);
                if(ngweather::epkSoundName(filename.toStdString()))ngPriorityEpkMapped=true;
            } else if(std::none_of(ngPriorityOneShots.begin(),ngPriorityOneShots.end(),[&](const auto& shot){return shot.id==idx;})) {
                ngPriorityOneShots.push_back({idx,0});
            }
        }
    }
    //LOG_INFO("Loaded %u sounds from %s", sounds_id.size(), sounds_dir.c_str());
    return true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool VehicleExterior::load_models(const std::string &cfg_path, CfgReader &cfg, vsg::ref_ptr<vsg::Options> options)
{
    QDomNode section_node = cfg.getFirstSection("Model");
    if (section_node.isNull())
    {
        LOG_WARN("Fail to find section <Model> in config file: %s", cfg_path.c_str());
        return false;
    }

    transform->children.clear();

    auto next_model_section = [&]() -> bool {
        section_node = cfg.getNextSection();
        return !section_node.isNull();
    };

    while (true)
    {
        QString tmp_qstring = "";
        cfg.getString(section_node, "ModelName", tmp_qstring);

        if (tmp_qstring.isEmpty())
        {
            LOG_WARN("Fail to read parameter <ModelName> in config file: %s", cfg_path.c_str());
            if (next_model_section())
                continue;
            break;
        }

        FileSystem& fs = FileSystem::getInstance();
        const std::string model_filename = tmp_qstring.toStdString();
        const std::string model_filename_path = fs.combinePath(fs.getVehicleModelsDir(), model_filename);
        if (!vsg::fileExists(model_filename_path))
        {
            LOG_WARN("Fail to find file: %s", model_filename_path.c_str());
            if (next_model_section())
                continue;
            break;
        }

        tmp_qstring = "";
        cfg.getString(section_node, "AnimationsConfigDir", tmp_qstring);
        const std::string animations_dir = tmp_qstring.toStdString();

        vsg::ref_ptr<AnimatedPagedLOD> model_pagedLOD = AnimatedPagedLOD::create();
        model_pagedLOD->animations_dir = animations_dir;
        model_pagedLOD->filename = model_filename_path;
        model_pagedLOD->bound = vsg::dsphere(vsg::dvec3(0.0, 0.0, 0.0), 200.0);
        model_pagedLOD->children[0] = vsg::PagedLOD::Child{0.0, {}};
        model_pagedLOD->options = ngcabatm::optionsFor(ngvsnow::optionsFor(options,model_filename),model_filename);
        animated_nodes.push_back(model_pagedLOD);

        tmp_qstring = "";
        vsg::dvec3 rotate(0.0, 0.0, 0.0);
        if (cfg.getString(section_node, "ModelRotate", tmp_qstring))
        {
            std::istringstream ss(tmp_qstring.toStdString());
            ss >> rotate.x >> rotate.y >> rotate.z;
        }

        tmp_qstring = "";
        vsg::dvec3 shift(0.0, 0.0, 0.0);
        if (cfg.getString(section_node, "ModelShift", tmp_qstring))
        {
            std::istringstream ss(tmp_qstring.toStdString());
            ss >> shift.x >> shift.y >> shift.z;
        }

        if (shift || rotate)
        {
            vsg::ref_ptr<vsg::MatrixTransform> model_node = vsg::MatrixTransform::create();
            model_node->matrix = vsg::translate(shift) *
                                 vsg::rotate(vsg::radians(rotate.x), vsg::dvec3(1.0, 0.0, 0.0)) *
                                 vsg::rotate(vsg::radians(rotate.y), vsg::dvec3(0.0, 1.0, 0.0)) *
                                 vsg::rotate(vsg::radians(rotate.z), vsg::dvec3(0.0, 0.0, 1.0));
            model_node->setValue("name", model_filename);
            model_node->addChild(model_pagedLOD);
            attachVehicleModel(model_node,model_filename,true);
        }
        else
        {
            vsg::ref_ptr<vsg::Group> model_node = vsg::Group::create();
            model_node->setValue("name", model_filename);
            model_node->addChild(model_pagedLOD);
            attachVehicleModel(model_node,model_filename,true);
        }

        if (next_model_section())
            continue;
        break;
    }

    return (transform->children.size() > 0);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool VehicleExterior::load_body_model(const std::string &cfg_path, CfgReader &cfg, vsg::ref_ptr<vsg::Options> options)
{
    const QString section_name = "Vehicle";
    QString modelName = "";

    cfg.getString(section_name, "ExtModelName", modelName);
    if (modelName.isEmpty())
    {
        LOG_WARN("Fail to read parameter <ExtModelName> in config file: %s", cfg_path.c_str());
        return false;
    }

    FileSystem& fs = FileSystem::getInstance();
    std::string model_filename_path = fs.combinePath(fs.getVehicleModelsDir(), modelName.toStdString());
    if (!vsg::fileExists(model_filename_path))
    {
        LOG_WARN("Fail to find file: %s", model_filename_path.c_str());
        return false;
    }

    QString animationsDir = "";
    cfg.getString(section_name, "AnimationsConfigDir", animationsDir);
    const std::string animations_dir = animationsDir.toStdString();

    QString modelShift = "";
    vsg::dvec3 shift(0.0, 0.0, 0.0);
    if (cfg.getString(section_name, "ModelShift", modelShift))
    {
        std::istringstream ss(modelShift.toStdString());
        ss >> shift.x >> shift.y >> shift.z;
    }

    vsg::ref_ptr<vsg::MatrixTransform> vehicle_node = vsg::MatrixTransform::create();
    vehicle_node->matrix = vsg::translate(shift);
    vehicle_node->setValue("name", "vehicle");
    transform->addChild(vehicle_node);

    vsg::ref_ptr<AnimatedPagedLOD> vehicle_pagedLOD = AnimatedPagedLOD::create();
    vehicle_pagedLOD->animations_dir = animations_dir;
    vehicle_pagedLOD->filename = model_filename_path;
    vehicle_pagedLOD->bound = vsg::dsphere(vsg::dvec3(0.0, 0.0, 0.0), 200.0);
    vehicle_pagedLOD->children[0] = vsg::PagedLOD::Child{0.0, {}};
    vehicle_pagedLOD->options = ngvsnow::optionsFor(options,modelName.toStdString());
    vehicle_node->addChild(vehicle_pagedLOD);
    animated_nodes.push_back(vehicle_pagedLOD);

    return true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool VehicleExterior::load_cabine_model(const std::string &cfg_path, CfgReader &cfg, vsg::ref_ptr<vsg::Options> options)
{
    const QString section_name = "Vehicle";
    QString modelName = "";

    cfg.getString(section_name, "CabineModel", modelName);
    if (modelName.isEmpty())
    {
        //LOG_WARN("Fail to read parameter <CabineModel> in config file: %s", cfg_path.c_str());
        return false;
    }

    FileSystem& fs = FileSystem::getInstance();
    std::string model_filename_path = fs.combinePath(fs.getVehicleModelsDir(), modelName.toStdString());
    if (!vsg::fileExists(model_filename_path))
    {
        LOG_WARN("Fail to find file: %s", model_filename_path.c_str());
        return false;
    }

    QString animationsDir = "";
    cfg.getString(section_name, "AnimationsConfigDir", animationsDir);
    const std::string animations_dir = animationsDir.toStdString();

    QString modelShift = "";
    vsg::dvec3 shift(0.0, 0.0, 0.0);
    if (cfg.getString(section_name, "CabineShift", modelShift))
    {
        std::istringstream ss(modelShift.toStdString());
        ss >> shift.x >> shift.y >> shift.z;
    }

    vsg::ref_ptr<vsg::MatrixTransform> cabine_node = vsg::MatrixTransform::create();
    cabine_node->matrix = vsg::translate(shift);
    cabine_node->setValue("name", "cabine");
    attachVehicleModel(cabine_node,modelName.toStdString(),!transform->children.empty());

    vsg::ref_ptr<AnimatedPagedLOD> cabine_pagedLOD = AnimatedPagedLOD::create();
    cabine_pagedLOD->animations_dir = animations_dir;
    cabine_pagedLOD->filename = model_filename_path;
    cabine_pagedLOD->bound = vsg::dsphere(vsg::dvec3(0.0, 0.0, 0.0), 200.0);
    cabine_pagedLOD->children[0] = vsg::PagedLOD::Child{0.0, {}};
    cabine_pagedLOD->options = ngcabatm::optionsFor(options,modelName.toStdString());
    cabine_node->addChild(cabine_pagedLOD);
    animated_nodes.push_back(cabine_pagedLOD);

    return true;
}

void VehicleExterior::attachVehicleModel(vsg::ref_ptr<vsg::Node> model,const std::string& path,bool eligibleInterior)
{
    if(!eligibleInterior||!ngcab::knownSeparateInterior(path)){
        transform->addChild(model);return;
    }
    if(!ngSeparateCabGate){
        ngSeparateCabGate=vsg::Switch::create();
        transform->addChild(ngSeparateCabGate);
    }
    // Initially off: selected vehicle will be enabled before the first render
    // by the handler. This prevents speculative paging of every cab at startup.
    ngSeparateCabGate->addChild(false,model);
}

bool VehicleExterior::updateWeakCabVisibility(const vsg::dvec3& eye,bool forceVisible)
{
    if(!ngSeparateCabGate||ngSeparateCabGate->children.empty())return false;
    const bool was=ngSeparateCabGate->children.front().mask!=vsg::MASK_OFF;
    const bool visible=ngcab::visible(was,forceVisible,eye,position,cullnode->bound.radius,ngWeakCabCulling);
    if(visible!=was)ngSeparateCabGate->setAllChildren(visible);
    return visible;
}
std::size_t VehicleExterior::applyWeakInitialBounds(double vehicleLength)
{
    if(!ngWeakCabCulling)return 0;
    const auto& fs=FileSystem::getInstance();
    const auto directory=fs.getDataDir()+fs.separator()+"animations"+fs.separator();
    std::size_t count=0;
    for(auto& plod:animated_nodes){
        if(!plod||plod->children[0].node||plod->pending||plod->children[0].minimumScreenHeightRatio>0.0)continue;
        const auto radius=ngvehiclebounds::initialRadius(plod->filename.string(),plod->animations_dir,directory,vehicleLength);
        if(radius>0.0&&radius<plod->bound.radius){plod->bound.radius=radius;++count;}
    }
    return count;
}