#include "TrafficLightsHandler.h"

#include "CfgReader.h"
#include "filesystem.h"
#include "Logger.h"
#include "TrafficLight.h"
#include "AnimatedPagedLOD.h"
#include "WorldCulling.h"

#include <QDataStream>
#include <QSet>
#include <vector>
#include <utility>

#include <vsg/io/Options.h>

TrafficLightsHandler::TrafficLightsHandler(QObject* parent)
    : QObject(parent)
{
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void TrafficLightsHandler::step(float t, float dt)
{
    for (auto* traffic_light : traffic_lights_fwd)
    {
        traffic_light->step(t, dt);
    }

    for (auto* traffic_light : traffic_lights_bwd)
    {
        traffic_light->step(t, dt);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool TrafficLightsHandler::load(QByteArray& data, const std::string& route_dir_full_path,
                                vsg::ref_ptr<WorldCulling> world_culling, vsg::ref_ptr<vsg::Options> options)
{
    deserialize(data);
    beam_grid.clear();

    FileSystem& fs = FileSystem::getInstance();
    std::string path = fs.combinePath(route_dir_full_path, "topology");
    path = fs.combinePath(path, "models-config.xml");

    QString tmp_qstr = path.c_str();
    CfgReader cfg;
    if (cfg.load(tmp_qstr))
    {
        const QString sec_name = "Models";

        tmp_qstr = "";
        if (cfg.getString(sec_name, "SignalModelsDir", tmp_qstr))
        {
            models_dir = tmp_qstr.toStdString();
        }

        tmp_qstr = "";
        if (cfg.getString(sec_name, "SignalAnimationsDir", tmp_qstr))
        {
            animations_dir = tmp_qstr.toStdString();
        }
    }

    models_dir = fs.toNativeSeparators(models_dir);
    animations_dir = fs.toNativeSeparators(animations_dir);

    std::string models_dir_path = fs.getDataDir();
    models_dir_path = fs.combinePath(models_dir_path, "models");
    models_dir_path = fs.combinePath(models_dir_path, models_dir);

    LOG_INFO("Signals directory: %s ", models_dir_path.c_str());
    LOG_INFO("Start adding signal models");

    auto load_and_add_signal = [&](TrafficLight* traffic_light) -> void {
        const bool loaded=traffic_light->loadSignal(models_dir_path, animations_dir, options);
        if(loaded&&!traffic_light->beamLenses().empty()){
            const auto& p=traffic_light->position;
            beam_grid[{int(std::floor(p.x/128.)),int(std::floor(p.y/128.))}].push_back(traffic_light);
        }
        auto matrix_transform = traffic_light->transform;
        vsg::dvec3 position = {
            matrix_transform->matrix[3][0],
            matrix_transform->matrix[3][1],
            matrix_transform->matrix[3][2]
        };
        world_culling->add(position, matrix_transform);
    };

    for (TrafficLight* traffic_light : traffic_lights_fwd)
    {
        load_and_add_signal(traffic_light);
    }

    for (TrafficLight* traffic_light : traffic_lights_bwd)
    {
        load_and_add_signal(traffic_light);
    }

    LOG_INFO("Finished adding signal models");

    return true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool TrafficLightsHandler::refreshSnapshot(QByteArray& data)
{
    QDataStream stream(&data, QIODevice::ReadOnly);
    QSet<TrafficLight*> seen;
    std::vector<std::pair<TrafficLight*, QByteArray>> updates;
    for (int section = 0; section < 5; ++section)
    {
        quint32 count = 0;
        stream >> count;
        if (stream.status() != QDataStream::Ok || count > 100000u) return false;
        for (quint32 i = 0; i < count; ++i)
        {
            QByteArray item;
            stream >> item;
            if (stream.status() != QDataStream::Ok || item.isEmpty()) return false;
            TrafficLight probe;
            probe.deserialize(item);
            const auto& connector = probe.getConnectorName();
            if (connector.isEmpty()) continue;
            auto* old = findSignal(connector, probe.getSignalDirection());
            if (!old || seen.contains(old) ||
                old->getLetter() != probe.getLetter() ||
                old->getModelName() != probe.getModelName() ||
                vsg::length2(old->position - probe.position) > 1.e-10 ||
                vsg::length2(old->orth - probe.orth) > 1.e-10 ||
                vsg::length2(old->up - probe.up) > 1.e-10 ||
                vsg::length2(old->right - probe.right) > 1.e-10)
                return false;
            seen.insert(old);
            updates.emplace_back(old, std::move(item));
        }
    }
    if (!stream.atEnd() || seen.size() != traffic_lights_fwd.size() + traffic_lights_bwd.size())
        return false;
    for (auto& update : updates) update.first->deserialize(update.second);
    return true;
}

void TrafficLightsHandler::deserialize(QByteArray& data)
{
    // Очищаем список сигналов
    traffic_lights_fwd.clear();
    traffic_lights_bwd.clear();

    QDataStream stream(&data, QIODevice::ReadOnly);

    deserialize_signals("Line", stream);
    deserialize_signals("Enter", stream);
    deserialize_signals("Route", stream);
    deserialize_signals("Exit", stream);
    deserialize_signals("Shunt", stream);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void TrafficLightsHandler::deserialize_signals(const char* signals_type, QDataStream& data_stream)
{
    std::uint32_t signal_count;
    data_stream >> signal_count;

    LOG_INFO("%s signals: %u", signals_type, signal_count);

    for (std::uint32_t i = 0; i < signal_count; ++i)
    {
        QByteArray data;
        data_stream >> data;

        TrafficLight* traffic_light = new TrafficLight;
        traffic_light->deserialize(data);

        if (traffic_light->getConnectorName().isEmpty())
        {
            continue;
        }

        //printSignalInfo(traffic_light);

        if (traffic_light->getSignalDirection() == -1)
        {
            traffic_lights_bwd.insert(traffic_light->getConnectorName(), traffic_light);
        }
        else
        {
            traffic_lights_fwd.insert(traffic_light->getConnectorName(), traffic_light);
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void TrafficLightsHandler::printSignalInfo(const TrafficLight* tl) const
{
    LOG_INFO(
        "Signal %s at connector %s is initialized. Letter: %s | position: {%8.1f, %8.1f, %8.1f} | direction: %s {%6.3f %6.3f %6.3f}",
        tl->getModelName().toStdString().c_str(),
        tl->getConnectorName().toStdString().c_str(),
        tl->getLetter().toStdString().c_str(),
        tl->position.x,
        tl->position.y,
        tl->position.z,
        (tl->getSignalDirection() == -1) ? "BWD" : "FWD",
        tl->orth.x,
        tl->orth.y,
        tl->orth.z
    );
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
TrafficLight* TrafficLightsHandler::findSignal(const QString& connector_name,
                                               std::int8_t signal_dir) const
{
    return (signal_dir == -1)
        ? traffic_lights_bwd.value(connector_name, nullptr)
        : traffic_lights_fwd.value(connector_name, nullptr);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void TrafficLightsHandler::slotUpdateSignal(QByteArray data)
{
    QDataStream stream(&data, QIODevice::ReadOnly);

    QString connector_name = "";
    int8_t signal_dir = 0;

    stream >> connector_name;
    stream >> signal_dir;

    if (connector_name.isEmpty())
    {
        return;
    }

    TrafficLight* traffic_light = (signal_dir == -1) ?
        traffic_lights_bwd.value(connector_name, nullptr) :
        traffic_lights_fwd.value(connector_name, nullptr);

    if (traffic_light)
    {
        traffic_light->deserialize(data);
    }
}

ngsignal::Beams TrafficLightsHandler::visibleBeams(vsg::dvec3 eye,vsg::dvec3 forward,double range,size_t max) const
{
    ngsignal::Beams out;
    auto scan=[&](const auto& lights){
        for(const auto* tl:lights){
            if(!tl||!tl->beamGeometryReady()||tl->beamLenses().empty())continue;
            const auto delta=tl->position-eye;
            if(vsg::length2(delta)>(range+20.)*(range+20.))continue;
            const auto& m=tl->transform->matrix;
            const auto& state=tl->getLensState();
            for(const auto& lens:tl->beamLenses()){
                if(lens.id<0||size_t(lens.id)>=state.size()||!state[size_t(lens.id)])continue;
                const auto p=m*lens.local,dir=m*(lens.local+lens.axis)-p;
                const auto d=p-eye;const double d2=vsg::length2(d);
                if(d2<.09||d2>range*range||vsg::dot(forward,d)<-25.)continue;
                if(vsg::dot(dir,-d)<-.20*std::sqrt(d2))continue; // no glowing back
                if(lens.hoodDepth>0.f)ngsignal::insert(out,{p,dir,lens.color,lens.radius,d2,lens.hoodDepth},max);
            }
        }
    };
    const double r=range+20.;
    const int minX=int(std::floor((eye.x-r)/128.)),maxX=int(std::floor((eye.x+r)/128.));
    const int minY=int(std::floor((eye.y-r)/128.)),maxY=int(std::floor((eye.y+r)/128.));
    for(int y=minY;y<=maxY;++y)for(int x=minX;x<=maxX;++x){
        auto it=beam_grid.find({x,y});if(it!=beam_grid.end())scan(it->second);
    }
    return out;
}
