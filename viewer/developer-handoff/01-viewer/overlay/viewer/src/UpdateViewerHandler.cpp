#include "NgWiperChord.h"
#include "UpdateViewerHandler.h"

#include "UpdateControlToServerHandler.h"

#include "CameraCabineManipulator.h"
#include "CameraFollowManipulator.h"
#include "CameraFreeManipulator.h"
#include "CameraVehicleManipulator.h"
#include "ScreenshotWriter.h"
#include "TrafficLightsHandler.h"
#include "TrainLabelsHandler.h"
#include "VehiclesHandler.h"
#include "settings.h"
#include "NgSpeedPerspective.h"
#include "NgCabMotion.h"
#include "Logger.h"
#include "VehicleExterior.h"

#include <vsg/ui/KeyEvent.h>
#include <vsg/ui/ScrollWheelEvent.h>
#include <vsg/ui/TouchEvent.h>
#include <vsg/nodes/RegionOfInterest.h>

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
UpdateViewerHandler::UpdateViewerHandler(
    vsg::ref_ptr<UpdateControlToServerHandler> upd_server_control,
    vsg::ref_ptr<vsg::Camera> camera,
    vsg::ref_ptr<vsg::RegionOfInterest> shadow_region,
    ScreenshotWriter* screenshot_writer,
    TrafficLightsHandler* sig_handler,
    TrainLabelsHandler* train_labels_handler,
    VehiclesHandler* veh_handler,
    settings_t& settings
)
    : Inherit()
    , _settings(settings)
    , _keyboard(vsg::Keyboard::create())
    , _upd_server_control(upd_server_control)
    , _camera(camera)
    , _shadow_region(shadow_region)
    , _screenshot_writer(screenshot_writer)
    , _sig_handler(sig_handler)
    , _train_labels_handler(train_labels_handler)
    , _vehicles_handler(veh_handler)
{
    _free_manipulator = new CameraFreeManipulator(_keyboard, _camera, _settings);
    _vehicle_manipulator = new CameraVehicleManipulator(_keyboard, _camera, _settings);
    _cabine_manipulator = new CameraCabineManipulator(_keyboard, _camera, _settings);
    _follow_manipulator = new CameraFollowManipulator(_keyboard, _camera, _settings);

    _ngCabDiagnostics=qEnvironmentVariableIsSet("RRS_NG_CAB_MOTION_DIAGNOSTICS");
    _current_manipulator = _free_manipulator;
    _current_manipulator->resetView();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
UpdateViewerHandler::~UpdateViewerHandler() noexcept
{
    delete _follow_manipulator;
    delete _cabine_manipulator;
    delete _vehicle_manipulator;
    delete _free_manipulator;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::FrameEvent& frame)
{
    if (frame.frameStamp->frameCount)
    {
        const double t = frame.frameStamp->simulationTime;
        const double dt = t - _previousTime;
        _previousTime = t;

        _sig_handler->step(static_cast<float>(t), static_cast<float>(dt));

        _vehicles_handler->step(t, dt);

        // Обновляем позиции подписей поездов вслед за первыми вагонами
        if (_train_labels_handler)
        {
            _train_labels_handler->step(_vehicles_handler->getVehicles(),
                                        _vehicles_handler->getTrainsInfo());
        }

        _current_manipulator->frameEvent(dt);
        updateSpeedFocus(dt);
        updateCabMotion(dt);

        updateShadowRegion();
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::updateCabMotion(double dt)
{
    const bool cabin=_current_manipulator==_cabine_manipulator;
    if(!_settings.ng_cab_motion||!cabin){if(_ngCabMotion)_ngCabMotion->reset();return;}
    if(!_ngCabMotion)_ngCabMotion=std::make_unique<ngcab::Effect>();
    const auto now=std::chrono::steady_clock::now();
    const bool fresh=_ngLastPosition.time_since_epoch().count()!=0&&std::chrono::duration<double>(now-_ngLastPosition).count()<1.25;
    const auto* v=_vehicles_handler->getCurrentVehicle();auto look=_camera->viewMatrix.cast<vsg::LookAt>();
    if(!v||!look||v->current_cabine_idx>=v->driver_dir.size()){_ngCabMotion->reset();return;}
    const bool valid=fresh&&_vehicles_handler->isUpdated()&&_vehicles_handler->getSpeedFactor()>0;
    auto m=_ngCabMotion->update(*_vehicles_handler,dt,valid,_settings.route_dir_full_path,_settings.ng_cab_consist);
    if(_ngCabDiagnostics&&valid&&_ngCabMotion->ready()&&!_ngCabPreparedLog){_ngCabPreparedLog=true;LOG_INFO("NG cab motion: %llu physical turnouts, local payload match %d, reference mass %.1f t",(unsigned long long)_ngCabMotion->switchCount(),int(_ngCabMotion->knownLoads()),_ngCabMotion->totalMass()/1000.);}
        ngcab::Pose raw{v->position,v->orth,v->right,v->up};
    const auto smooth=_ngCabMotion->ridePose().step(raw,dt,valid);
    if(valid&&_ngCabMotion->ridePose().ready){
        // Transform eye and mouse-controlled direction together with the cabin model,
        // so the driver's desk does not jump relative to the camera. Simulation untouched.
        const auto dirRaw=look->center-look->eye;
        look->eye=smooth.position+ngcab::relative(raw,smooth,look->eye-raw.position);
        look->center=look->eye+ngcab::relative(raw,smooth,dirRaw);
        look->up=vsg::normalize(ngcab::relative(raw,smooth,look->up));
        const vsg::dmat4 visual{smooth.right.x,smooth.right.y,smooth.right.z,0.,smooth.forward.x,smooth.forward.y,smooth.forward.z,0.,smooth.up.x,smooth.up.y,smooth.up.z,0.,0.,0.,0.,1.};
        v->transform->matrix=vsg::translate(smooth.position)*visual;
    }
    const double yaw=v->driver_dir[v->current_cabine_idx];auto forward=smooth.forward*std::cos(yaw)-smooth.right*std::sin(yaw),right=smooth.right*std::cos(yaw)+smooth.forward*std::sin(yaw);
    auto dir=look->center-look->eye;auto rot=vsg::rotate(m.roll,forward)*vsg::rotate(m.pitch,right);
    look->eye+=right*m.x+forward*m.y+smooth.up*m.z;look->center=look->eye+rot*dir;look->up=vsg::normalize(rot*look->up);
    if(_ngCabDiagnostics&&valid&&(_ngCabMotion->lastHits||_ngLastCabLog.time_since_epoch().count()==0||std::chrono::duration<double>(now-_ngLastCabLog).count()>=2.0)){
        _ngLastCabLog=now; const auto& pf=_ngCabMotion->ridePose();LOG_INFO("NG cab pose: raw vertical %.3f m/s stabilized %.3f; raw angle %.2f deg/s stabilized %.2f",pf.rawZRate,pf.filteredZRate,pf.rawAngleRate*57.29578,pf.filteredAngleRate*57.29578); LOG_INFO("NG cab motion: %.2f m/s lat %.3f lon %.3f coupling %.3f roll %.3f pitch %.3f shift %.3f/%.3f/%.3f switches %llu",
        _ngCabMotion->speed,m.lat,m.lon,m.coupling,m.roll*57.29578,m.pitch*57.29578,m.x,m.y,m.z,(unsigned long long)_ngCabMotion->hitsTotal);
    }
}
bool UpdateViewerHandler::speedFocusEnabled() const noexcept
{
    return _settings.ng_speed_fov;
}
void UpdateViewerHandler::setSpeedFocusEnabled(bool enabled)
{
    _settings.ng_speed_fov=enabled;
}
void UpdateViewerHandler::updateSpeedFocus(double dt)
{
    auto projection=_camera->projectionMatrix.cast<NgSpeedPerspective>();
    if(!projection) return;
    const bool cabin=_current_manipulator==_cabine_manipulator;
    const bool enabled=_settings.ng_speed_fov;
    const auto now=std::chrono::steady_clock::now();
    const auto sequence=_vehicles_handler->evidencePositionSequence();
    if(sequence!=_ngPositionSequence)
    {
        _ngPositionSequence=sequence;
        _ngLastPosition=now;
    }
    const int idx=_vehicles_handler->getCurrentVehicleIndex();
    const auto& vehicles=_vehicles_handler->getVehicles();
    const bool fresh=_ngLastPosition.time_since_epoch().count()!=0 &&
        std::chrono::duration<double>(now-_ngLastPosition).count()<1.5;
    double kmh=0.0, forwardDot=0.0;
    bool validSpeed=false;
    if(cabin && fresh && _vehicles_handler->isUpdated() && _vehicles_handler->getSpeedFactor()>0 &&
       idx>=0 && static_cast<size_t>(idx)<vehicles.size())
    {
        const auto& vehicle=vehicles[idx];
        const size_t cab=vehicle.current_cabine_idx;
        auto look=_camera->viewMatrix.cast<vsg::LookAt>();
        if(look && cab<vehicle.driver_dir.size())
        {
            kmh=vsg::length(vehicle.velocity)*3.6;
            validSpeed=ngfocus::finite(kmh)&&kmh>=0.0&&kmh<=468.0;
            if(!validSpeed) kmh=0.0;
            // Match CameraCabineManipulator::calc_view: driver_dir is relative to vehicle orth.
            const double yaw=vehicle.driver_dir[cab];
            const auto nominalForward=vehicle.orth*std::cos(yaw)-vehicle.right*std::sin(yaw);
            const auto viewForward=look->center-look->eye;
            const double viewLength=vsg::length(viewForward), nominalLength=vsg::length(nominalForward);
            if(viewLength>1e-8 && nominalLength>1e-8)
                forwardDot=vsg::dot(viewForward,nominalForward)/(viewLength*nominalLength);
        }
    }
    if(!ngfocus::finite(forwardDot)) forwardDot=0.0;
    projection->update(dt,cabin,enabled,kmh,forwardDot);
    _ngSpeedInfo={enabled,cabin,validSpeed,kmh,projection->fieldOfViewY,
        ngfocus::renderedFov(projection->fieldOfViewY,projection->getReduction()),forwardDot};
    if(_settings.ng_speed_fov_diagnostics &&
       (_ngLastFocusLog.time_since_epoch().count()==0 ||
        std::chrono::duration<double>(now-_ngLastFocusLog).count()>=2.0))
    {
        _ngLastFocusLog=now;
        LOG_INFO("NG speed focus: cabin=%d enabled=%d valid=%d speed=%.2f km/h forward=%.3f base=%.2f effective=%.2f degrees",
            int(cabin),int(enabled),int(validSpeed),kmh,forwardDot,_ngSpeedInfo.baseFov,_ngSpeedInfo.effectiveFov);
    }
}

void UpdateViewerHandler::setPause()
{
    int current_sf = _vehicles_handler->getSpeedFactor();

    if (current_sf == 0)
    {
        _upd_server_control->setSpeedFactor(1);
    }
    else
    {
        _upd_server_control->setSpeedFactor(0);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::KeyPressEvent& keyPress)
{
    if (ngIsWiperChord(keyPress)) return;
    if (_keyboard)
    {
        keyPress.accept(*_keyboard);
    }    

    _current_manipulator->keyboardPressEvent(keyPress.keyBase, true);

    // Пока не загрузились и не подключились к серверу - только свободная камера
    if (!_vehicles_handler->isUpdated())
    {
        if (keyPress.keyBase == vsg::KEY_F4)
        {
            _current_manipulator->returnView();
        }
        return;
    }

    if (keyPress.keyBase == vsg::KEY_Pause)
    {
        setPause();
        return;
    }

    // Запрещаем управление выбором текущего вагона со свободной камеры
    if (_current_manipulator != _free_manipulator)
    {
        switch (keyPress.keyBase)
        {
            // Home - первый вагон следующего поезда на сервере
            case vsg::KEY_Home:
            {
                if (_vehicles_handler->selectNextTrain())
                {
                    changeCurrentVehicle();
                }

                return;
            }

            // End - первый вагон предыдущего поезда на сервере
            case vsg::KEY_End:
            {
                if (_vehicles_handler->selectPrevTrain())
                {
                    changeCurrentVehicle();
                }

                return;
            }

            // Page Up - следующий вагон поезда
            case vsg::KEY_Page_Up:
            {
                if (_vehicles_handler->selectNextVehicle())
                {
                    changeCurrentVehicle();
                }

                return;
            }

            // Page Down - предыдущий вагон поезда
            case vsg::KEY_Page_Down:
            {
                if (_vehicles_handler->selectPrevVehicle())
                {
                    changeCurrentVehicle();
                }

                return;
            }

            // Tab - сменить кабину
            case vsg::KEY_Tab:
            {
                changeCurrentCabine();
                _current_manipulator->resetView();
                return;
            }

            // Enter - взять управление текущим вагоном и кабиной
            case vsg::KEY_KP_Enter:
            case vsg::KEY_Return:
            {
                if (keyPress.repeatCount <= 1 && _vehicles_handler->selectControlVehicle())
                {
                    _upd_server_control->resumeManualControl();
                    _upd_server_control->changeCurrentVehicle(_vehicles_handler->getCurrentVehicleIndex(),
                                                              _vehicles_handler->getControlledVehicleIndex(),
                                                              _vehicles_handler->getCurrentVehicle()->controlled_cabine_idx);
                }
                return;
            }

            default:
            {
                break;
            }
        }
    }

    // Управление F-клавишами только без Shift и Ctrl
    if (!isCtrl() && !isShift())
    {
        switch (keyPress.keyBase)
        {
            // F1 - камера из кабины управляемой ПЕ
            case vsg::KEY_F1:
            {
                if (_vehicles_handler->returnToControlledVehicle() || (_current_manipulator != _cabine_manipulator))
                {
                    _current_manipulator = _cabine_manipulator;
                    changeCurrentVehicle();
                    _current_manipulator->resetView();
                    return;
                }

                _current_manipulator->returnView();
                return;
            }

            // F2 - камера из кабины текущей ПЕ
            case vsg::KEY_F2:
            {
                if (_current_manipulator == _cabine_manipulator)
                {
                    _current_manipulator->returnView();
                    return;
                }

                _current_manipulator = _cabine_manipulator;
                _current_manipulator->setCurrentVehicle(_vehicles_handler->getCurrentVehicle());
                _current_manipulator->resetView();
                return;
            }

            // F3 - внешняя камера текущей ПЕ
            case vsg::KEY_F3:
            {
                if (_current_manipulator == _vehicle_manipulator)
                {
                    _current_manipulator->returnView();
                    return;
                }

                _current_manipulator = _vehicle_manipulator;
                _current_manipulator->setCurrentVehicle(_vehicles_handler->getCurrentVehicle());
                _current_manipulator->resetView();
                return;
            }

            // F4 - свободная камера
            case vsg::KEY_F4:
            {
                if (_current_manipulator == _free_manipulator)
                {
                    _current_manipulator->returnView();
                    return;
                }

            
    _current_manipulator = _free_manipulator;
                _current_manipulator->setCurrentVehicle(_vehicles_handler->getCurrentVehicle());
                _current_manipulator->resetView();
                return;
            }

            // F5 - следящая камера справа по ходу поезда
            case vsg::KEY_F5:
            {
                _current_manipulator = _follow_manipulator;
                _current_manipulator->setCurrentVehicle(_vehicles_handler->getCurrentVehicle());
                _current_manipulator->resetView(); // Камера справа инициализируется в resetView
                return;
            }

            // F6 - следящая камера слева по ходу поезда
            case vsg::KEY_F6:
            {
                _current_manipulator = _follow_manipulator;
                _current_manipulator->setCurrentVehicle(_vehicles_handler->getCurrentVehicle());
                _current_manipulator->returnView(); // Камера слева инициализируется в returnView
                return;
            }

            // F12 - скриншот
            case vsg::KEY_F12:
            {
                _screenshot_writer->setScreenshot();
                return;
            }

            default:
            {
                break;
            }
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::KeyReleaseEvent& keyRelease)
{
    if (ngIsWiperChord(keyRelease)) return;
    if (_keyboard)
    {
        keyRelease.accept(*_keyboard);
    }

    _current_manipulator->keyboardPressEvent(keyRelease.keyBase, false);   
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::FocusInEvent& focusIn)
{
    if (_keyboard)
    {
        focusIn.accept(*_keyboard);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::FocusOutEvent& focusOut)
{
    if (_keyboard)
    {
        focusOut.accept(*_keyboard);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::ButtonPressEvent& buttonPress)
{
    if (buttonPress.handled)
    {
        _hasKeyboardFocus = false;
        return;
    }

    _hasPointerFocus = _hasKeyboardFocus = withinRenderArea(buttonPress);
    _lastPointerEventWithinRenderArea = _hasPointerFocus;

    if (_hasPointerFocus)
    {
        buttonPress.handled = true;
    }

    _current_manipulator->mouseButtonPressEvent(buttonPress.button, buttonPress.mask, true);

    _previousPointerEvent = &buttonPress;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::ButtonReleaseEvent& buttonRelease)
{
    if (buttonRelease.handled)
    {
        return;
    }

    _lastPointerEventWithinRenderArea = withinRenderArea(buttonRelease);
    _hasPointerFocus = false;

    _current_manipulator->mouseButtonPressEvent(buttonRelease.button, buttonRelease.mask, false);

    _previousPointerEvent = &buttonRelease;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::MoveEvent& moveEvent)
{
    _lastPointerEventWithinRenderArea = withinRenderArea(moveEvent);

    if (moveEvent.handled || !_hasPointerFocus)
    {
        return;
    }

    if (_previousPointerEvent)
    {
        const vsg::dvec2 new_ndc = ndc(moveEvent);
        const vsg::dvec2 prev_ndc = ndc(*_previousPointerEvent);
        _current_manipulator->mouseMoveEvent(moveEvent.mask, (new_ndc - prev_ndc));
    }

    _previousPointerEvent = &moveEvent;
    moveEvent.handled = true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::ScrollWheelEvent& scrollWheel)
{
    if (scrollWheel.handled || !_lastPointerEventWithinRenderArea)
    {
        return;
    }

    _current_manipulator->mouseWheelEvent(scrollWheel.delta);

    scrollWheel.handled = true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::TouchDownEvent& touchDown)
{
    _previousTouches[touchDown.id] = &touchDown;
    switch (touchDown.id)
    {
    case 0: {
        if (_previousTouches.size() == 1)
        {
            const vsg::ref_ptr<vsg::Window> window = touchDown.window;
            const vsg::ref_ptr<vsg::ButtonPressEvent> event = vsg::ButtonPressEvent::create(
                window,
                touchDown.time,
                touchDown.x,
                touchDown.y,
                _current_manipulator->getTouchToButtonMask(),
                touchDown.id
            );
            apply(*event);
        }
        return;
    }
    case 1: {
        _prevZoomTouchDistance = 0.0;
        if (touchDown.id == 0 && _previousTouches.count(1))
        {
            const auto& prevTouch1 = _previousTouches[1];
            const double x = std::abs(static_cast<double>(prevTouch1->x) - touchDown.x);
            const double y = std::abs(static_cast<double>(prevTouch1->y) - touchDown.y);
            if (x > 0 || y > 0)
            {
                _prevZoomTouchDistance = std::sqrt(x * x + y * y);
            }
        }
        return;
    }
    default: return;
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::TouchUpEvent& touchUp)
{
    if (touchUp.id == 0 && _previousTouches.size() == 1)
    {
        const vsg::ref_ptr<vsg::Window> window = touchUp.window;
        const vsg::ref_ptr<vsg::ButtonReleaseEvent> event = vsg::ButtonReleaseEvent::create(
            window,
            touchUp.time,
            touchUp.x,
            touchUp.y,
            _current_manipulator->getTouchToButtonMask(),
            touchUp.id
        );
        apply(*event);
    }
    _previousTouches.erase(touchUp.id);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::apply(vsg::TouchMoveEvent& touchMove)
{
    vsg::ref_ptr<vsg::Window> window = touchMove.window;
    switch (_previousTouches.size())
    {
    case 1: {
        // Rotate
        const vsg::ref_ptr<vsg::MoveEvent> event = vsg::MoveEvent::create(
            window,
            touchMove.time,
            touchMove.x,
            touchMove.y,
            _current_manipulator->getTouchToButtonMask()
        );
        apply(*event);
        break;
    }
    case 2: {
        if (touchMove.id == 0 && _previousTouches.count(0))
        {
            // Zoom
            const auto& prevTouch1 = _previousTouches[1];
            const double x = std::abs(static_cast<double>(prevTouch1->x) - touchMove.x);
            const double y = std::abs(static_cast<double>(prevTouch1->y) - touchMove.y);
            if (x > 0 || y > 0)
            {
                const double touchZoomDistance = std::sqrt(x * x + y * y);
                if (_prevZoomTouchDistance && touchZoomDistance > 0)
                {
                    double zoomLevel = touchZoomDistance / _prevZoomTouchDistance;
                    if (zoomLevel < 1.0)
                    {
                        zoomLevel = -(1.0 / zoomLevel);
                    }
                    zoomLevel *= 0.1;
                    _current_manipulator->touchZoomEvent(zoomLevel);
                }
                _prevZoomTouchDistance = touchZoomDistance;
            }
        }
        break;
    }
    }
    _previousTouches[touchMove.id] = &touchMove;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
vsg::dvec2 UpdateViewerHandler::ndc(const vsg::PointerEvent& event) const
{
    auto renderArea = _camera->getRenderArea();
    auto [x, y] = cameraRenderAreaCoordinates(event);

    double aspectRatio = static_cast<double>(renderArea.extent.width) / static_cast<double>(renderArea.extent.height);
    vsg::dvec2 v(
        (renderArea.extent.width > 0) ? (static_cast<double>(x - renderArea.offset.x) / static_cast<double>(renderArea.extent.width) * 2.0 - 1.0) * aspectRatio : 0.0,
        (renderArea.extent.height > 0) ? static_cast<double>(y - renderArea.offset.y) / static_cast<double>(renderArea.extent.height) * 2.0 - 1.0 : 0.0);
    return v;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
std::pair<int32_t, int32_t> UpdateViewerHandler::cameraRenderAreaCoordinates(const vsg::PointerEvent& pointerEvent) const
{
    return {pointerEvent.x, pointerEvent.y};
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool UpdateViewerHandler::withinRenderArea(const vsg::PointerEvent& pointerEvent) const
{
    auto renderArea = _camera->getRenderArea();
    auto [x, y] = cameraRenderAreaCoordinates(pointerEvent);

    return (x >= renderArea.offset.x && x < static_cast<int32_t>(renderArea.offset.x + renderArea.extent.width)) &&
           (y >= renderArea.offset.y && y < static_cast<int32_t>(renderArea.offset.y + renderArea.extent.height));
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool UpdateViewerHandler::isAlt() const
{
    return (_keyboard->pressed(vsg::KEY_Alt_L) || _keyboard->pressed(vsg::KEY_Alt_R));
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool UpdateViewerHandler::isCtrl() const
{
    return (_keyboard->pressed(vsg::KEY_Control_L) || _keyboard->pressed(vsg::KEY_Control_R));
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool UpdateViewerHandler::isShift() const
{
    return (_keyboard->pressed(vsg::KEY_Shift_L) || _keyboard->pressed(vsg::KEY_Shift_R));
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
// Authorized offline soak only: select actual moving traffic without taking control.
bool UpdateViewerHandler::ngSoakCycleMovingCamera(unsigned mode,int targetTrain)
{
    if(!_vehicles_handler||!_vehicles_handler->isUpdated())return false;
    auto* before=_vehicles_handler->getCurrentVehicle();if(!before)return false;
    const int firstTrain=before->train_id;
    const auto count=_vehicles_handler->getVehicles().size();
    bool moving=false;
    for(size_t i=0;i<count;++i){
        _vehicles_handler->selectPrevTrain();
        auto* v=_vehicles_handler->getCurrentVehicle();if(!v)break;
        if((targetTrain<0||v->train_id==targetTrain)&&vsg::length2(v->velocity)>0.30*0.30){moving=true;break;}
        if(v->train_id==firstTrain)break;
    }
    if(!moving)return false;
    auto* v=_vehicles_handler->getCurrentVehicle();
    _current_manipulator=mode%3==0?_cabine_manipulator:mode%3==1?_vehicle_manipulator:_follow_manipulator;
    changeCurrentVehicle();_current_manipulator->resetView();
    LOG_INFO("NG dynamic soak camera: train=%d vehicle=%d mode=%u speed=%.1f km/h",v->train_id,_vehicles_handler->getCurrentVehicleIndex(),mode%3,std::sqrt(vsg::length2(v->velocity))*3.6);
    return true;
}
bool UpdateViewerHandler::ngSoakTakeMirrorOwner(bool preferMoving)
{
    if(!_vehicles_handler||!_vehicles_handler->isUpdated())return false;
    auto* before=_vehicles_handler->getCurrentVehicle();if(!before)return false;
    const int first=before->train_id;
    const auto& infos=_vehicles_handler->getVehiclesInfo().vehicles;
    for(size_t i=0;i<infos.size();++i){
        _vehicles_handler->selectPrevTrain();
        auto* v=_vehicles_handler->getCurrentVehicle();const int idx=_vehicles_handler->getCurrentVehicleIndex();
        if(!v||idx<0||size_t(idx)>=infos.size())return false;
        auto dir=infos[size_t(idx)].vehicle_config_dir.toLower();
        const bool mirror=dir.contains("vl60")||dir.contains("ep1m")||dir.contains("tep70")||dir.contains("chs2t");
        const bool moving=vsg::length2(v->velocity)>0.3*0.3;
        if(mirror&&moving==preferMoving){
            _current_manipulator=_cabine_manipulator;changeCurrentVehicle();_current_manipulator->resetView();
            if(_vehicles_handler->selectControlVehicle())_upd_server_control->changeCurrentVehicle(idx,_vehicles_handler->getControlledVehicleIndex(),v->controlled_cabine_idx);
            LOG_INFO("NG mirror exercise requested native control: train=%d vehicle=%d speed=%.1f km/h",v->train_id,idx,std::sqrt(vsg::length2(v->velocity))*3.6);
            return true;
        }
        if(v->train_id==first)break;
    }
    return false;
}
void UpdateViewerHandler::changeCurrentVehicle()
{
    _current_manipulator->setCurrentVehicle(_vehicles_handler->getCurrentVehicle());

    _upd_server_control->changeCurrentVehicle(_vehicles_handler->getCurrentVehicleIndex(),
                                              _vehicles_handler->getControlledVehicleIndex(),
                                              _vehicles_handler->getCurrentVehicle()->controlled_cabine_idx);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::changeCurrentCabine()
{
    VehicleExterior* vehicle = _vehicles_handler->getCurrentVehicle();

    size_t cabs_num = vehicle->driver_pos.size();

    if (cabs_num < 2)
    {
        vehicle->current_cabine_idx = 0;
        return;
    }

    vehicle->current_cabine_idx++;

    if (vehicle->current_cabine_idx == cabs_num)
    {
        vehicle->current_cabine_idx = 0;
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateViewerHandler::updateShadowRegion()
{
    // Текущий вид из камеры
    vsg::ref_ptr<vsg::LookAt> lookAt = _camera->viewMatrix.cast<vsg::LookAt>();

    // Единичные векторы вперёд, вверх, вправо
    vsg::dvec3 orth = vsg::normalize(lookAt->center - lookAt->eye);
    vsg::dvec3 up = vsg::normalize(lookAt->up);
    vsg::dvec3 right = vsg::cross(orth, up);

    // Пересчитываем векторы, чтобы из них легко составить
    // квадрат, расположенный впереди на дистанции отрисовки теней
    orth = lookAt->eye +
           orth * _settings.shadow_distance;
    up = up * (_settings.shadow_distance / 2.0);
    right = right * (_settings.shadow_distance / 2.0);

    // Создаём пирамиду вида из камеры, в пределах которой будут рисоваться тени
    _shadow_region->points[0] = lookAt->eye;
    _shadow_region->points[1] = orth + up + right;
    _shadow_region->points[2] = orth + up - right;
    _shadow_region->points[3] = orth - up + right;
    _shadow_region->points[4] = orth - up - right;
}
