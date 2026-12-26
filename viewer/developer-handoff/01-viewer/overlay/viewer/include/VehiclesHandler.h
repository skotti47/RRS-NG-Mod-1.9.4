#pragma once
#ifndef VEHICLES_HANDLER_H
#define VEHICLES_HANDLER_H

#include <simulator-info-struct.h>
#include <simulator-update-struct.h>
#include <autopilot-timetable.h>
#include <VehicleExterior.h>
#include <EvidenceControlIntent.h>
#include "NgWeatherAudioMix.h"

#include <vsg/core/ref_ptr.h>
#include <vsg/nodes/Group.h>

#include <QObject>
#include <QString>
#include <QMap>
#include <QMutex>

#include <array>
#include <atomic>
#include <chrono>
#include <vector>

struct settings_t;
class SoundManager;

class QByteArray;

namespace vsg
{
    class Options;
    class Viewer;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
class VehiclesHandler final : public QObject
{
    Q_OBJECT

public:
    VehiclesHandler(const settings_t& settings, SoundManager* sound_manager, QObject* parent = nullptr);

    /// Get scene group
    vsg::ref_ptr<vsg::Group> getExterior() const noexcept;

    /// Info about current vehicle exterior
    VehicleExterior* getCurrentVehicle();
    int getCurrentVehicleIndex() const noexcept;
    int getControlledVehicleIndex() const noexcept;
    ngweather::CabSound ngCriticalCabSound() noexcept {
        if(!isUpdated())return ngweather::CabSound::Unknown;
        auto inspect=[&](int idx){
            if(idx<0||std::size_t(idx)>=vehicles.size()||std::size_t(idx)>=state_front.vehicles.size())
                return ngweather::CabSound::Unknown;
            auto& v=vehicles[idx];
            const auto& analog=state_front.vehicles[idx].analogSignal;
            auto status=ngweather::signalState(v.ngPrioritySoundSignals,v.ngPriorityEpkMapped,analog);
            for(auto& shot:v.ngPriorityOneShots)if(shot.step(analog))status=ngweather::CabSound::Active;
            return status;
        };
        // Include both the currently viewed locomotive and the controlled locomotive.
        const auto active=inspect(cur_vehicle);
        if(controlled_vehicle==cur_vehicle)return active;
        return ngweather::mergeCabSound(active,inspect(controlled_vehicle));
    }
    int evidenceControl() const noexcept;
    void noteEvidenceControlInput(int controlled) noexcept;
    quint64 evidencePositionSequence() const noexcept { return pos_write.load(std::memory_order_acquire); }
    QString evidenceTrainName(int controlled) const;
    int evidenceEpkState(int controlled,int& cab) const noexcept;
    EvidenceDrivingMode evidenceDrivingMode(int controlled) const noexcept;
    QString evidenceModel(int controlled) const;
    autopilot_timetable_t evidenceTimetable(int controlled) const;
    void resetEvidenceControl() noexcept { evidenceControlTimestamp={};evidenceRequestedVehicle=-1; }
    int getCurrentTrainIndex() const noexcept;

    bool isUpdated() const noexcept;
    void resetForReconnect() noexcept;
    void acceptFreshUpdates() noexcept { accept_updates=true; }
    bool reconnectTimeRewound() const noexcept { return reconnect_time_rewound; }

    int getSpeedFactor() const noexcept;

    simulator_time_t* getDateTime();

    QString getDebugMessage() const noexcept;

    void step(double t, double dt);

    bool selectNextTrain() noexcept;
    bool selectPrevTrain() noexcept;
    bool selectNextVehicle() noexcept;
    bool selectPrevVehicle() noexcept;

    bool selectControlVehicle() noexcept;
    bool returnToControlledVehicle() noexcept;

    bool load(
        QByteArray& data,
        const settings_t& settings,
        vsg::ref_ptr<vsg::Options> options
    );

    void setWeakCabCulling(bool active) noexcept { ngWeakCabCulling=active; }
    void updateWeakCabCulling(const vsg::dvec3& eye);
    bool weakCabCullingEnabled() const noexcept { return ngWeakCabCulling; }
    const std::vector<float>* ngVehicleAnalog(std::size_t i) const noexcept {
        return isUpdated()&&i<vehicles.size()&&i<state_front.vehicles.size()?&state_front.vehicles[i].analogSignal:nullptr;
    }
    void set_camera_pos(const vsg::dvec3* camera_pos) noexcept { this->camera_pos = camera_pos; }

    /// Получить данные о графике движения, если таковые имеются в текущей ПЕ
    autopilot_timetable_t getTimetable()
    {
        autopilot_timetable_t timetable;

        if (cur_vehicle >= 0
            && static_cast<size_t>(cur_vehicle) < state_front.vehicles.size()
            && !state_front.vehicles[cur_vehicle].timetableData.isEmpty())
        {
            timetable.deserialize(state_front.vehicles[cur_vehicle].timetableData);
        }

        return timetable;
    }

    const std::vector<simulator_train_update_t>& getTrainsInfo() const
    {
        return update_trains.trains;
    }

    const simulator_vehicles_info_t& getVehiclesInfo() const
    {
        return vehicles_info;
    }

    void setCurrentVehicle(int vehicle_idx);

    const std::vector<VehicleExterior>& getVehicles() const
    {
        return vehicles;
    }

    /// Получить профиль пути поезда по его индексу (train_id)
    bool getTrainProfile(int train_id, simulator_train_profile_update_t& out) const;

public slots:
    void slotGetTrainsData(QByteArray& data);
    void slotGetVehiclesPosData(QByteArray& data);
    void slotGetVehiclesStateData(QByteArray& data);
    void slotGetVehicleControlled(QByteArray& data);
    void slotGetTrainProfileData(QByteArray& data);

signals:
    void updated();

private:
    void updateDebugString();

    /// Advance interpolation read head when client_time catches up
    void advanceInterpolation(double client_time);

private:
    SoundManager* sound_manager;
    const vsg::dvec3* camera_pos = nullptr;
    bool ngWeakCabCulling=false;
    struct NgSoundPose {vsg::dvec3 position{},orth{},up{};bool ready=false;};
    std::vector<NgSoundPose> ngSoundPoses;
    std::vector<std::size_t> ngCabGateVehicles;
    std::size_t ngLastVisibleCabGates=static_cast<std::size_t>(-1);
    std::chrono::steady_clock::time_point ngLastCabGateLog{};

    /// Position data SPSC ring buffer (network thread writes, render thread reads)
    /// Writer and reader always access different slots — no lock needed,
    /// only pos_write/pos_count are atomic so the reader sees new data.
    static constexpr size_t POS_BUF_SIZE = 8;
    std::array<simulator_update_pos_t, POS_BUF_SIZE> pos_buf;
    std::atomic<size_t> pos_write{0};  ///< Next write slot
    std::atomic<size_t> pos_count{0};  ///< Frames received (saturates at POS_BUF_SIZE)
    size_t pos_read = 0;               ///< Current interpolation target (render thread only)
    size_t pos_read_prev = 0;          ///< Previous frame for interpolation (render thread only)

    std::atomic<double> ref_time{0.0};
    std::atomic<double> time_difference{0.0};
    double settings_delay = 0.17;

    /// Data about trains, received from server
    simulator_trains_update_t update_trains;

    /// Path profiles of trains, received from server (key = train_id)
    mutable QMutex profiles_mutex;
    QMap<int, simulator_train_profile_update_t> train_profiles;

    /// Vehicle state double buffer
    simulator_vehicles_update_t state_front;
    simulator_vehicles_update_t state_back;
    std::atomic<bool> is_new_state{false};
    bool accept_updates = false;
    bool fresh_state_received = false;
    bool fresh_trains_received = false;
    bool reconnect_time_rewound = false;
    double last_simulation_time = -1.0;

    /// Data about vehicles, received from server
    simulator_vehicles_info_t vehicles_info;

    /// Debug strings for controlled and current vehicles
    simulator_vehicle_controlled_update_t vehicle_controlled;
    std::chrono::steady_clock::time_point evidenceControlTimestamp{};
    int evidenceRequestedVehicle=-1;

    /// Updated status
    bool is_updated = false;

    /// Vehicle number which is a referenced for camera
    int cur_vehicle = 0;

    /// Vehicle number which is contorolled by user
    int controlled_vehicle = 0;

    /// Debug message for current and controlled vehicles from server
    QString debug_message;

    /// Train exterior scene group
    vsg::ref_ptr<vsg::Group> vehicles_node = vsg::Group::create();

    /// Info about vehicles exterior
    std::vector<VehicleExterior> vehicles;
};

#endif // VEHICLES_HANDLER_H
