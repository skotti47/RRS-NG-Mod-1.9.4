#include "NgWiperChord.h"
#include "UpdateControlToServerHandler.h"
//#include "Logger.h"
#include "tcp-client.h"
#include "key-symbols.h"
#include "controlled-struct.h"
#include "EvidenceControlIntent.h"
#include <algorithm>
#include <utility>
#include <cstddef>

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
UpdateControlToServerHandler::UpdateControlToServerHandler(TcpClient* tc, std::function<void(int)> onEvidenceInput)
    : _tcp_client(tc), evidenceInput(std::move(onEvidenceInput))
{

}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::apply(vsg::KeyPressEvent& keyPress)
{
    if (!_manual_enabled || _awaiting_ack || keyPress.repeatCount>1 || ngIsWiperChord(keyPress)) return;
//    LOG_INFO("press %u", keyPress.keyBase);
    // Массив нажатых клавиш для сервера
    if (KeySymbolsRRS.count(keyPress.keyBase))
    {
        auto result = _pressed_keys.insert(keyPress.keyBase);
        if (result.second)
        {
            sendControlToServer(keyPress.keyBase);
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::apply(vsg::KeyReleaseEvent& keyRelease)
{
    if (!_manual_enabled || _awaiting_ack || ngIsWiperChord(keyRelease)) return;
//    LOG_INFO("release %u", keyRelease.keyBase);
    if (_pressed_keys.erase(keyRelease.keyBase))
    {
        sendControlToServer();
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::changeCurrentVehicle(int current_idx, int controlled_idx, int cabine_idx)
{
    if (!_manual_enabled || (current_idx < 0) || (controlled_idx < 0))
    {
        return;
    }

    _current_idx = current_idx;
    _controlled_idx = controlled_idx;
    _controlled_cabine_idx = cabine_idx;
    if (_awaiting_ack) { _pressed_keys.clear(); sendEmptyControlToServer(); return; }
    sendControlToServer();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::setNeedDebugMsg(bool is_needed)
{
    _is_needed_debug_msg = is_needed;
    sendControlToServer();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::setSpeedFactor(int speed_factor)
{
    _tcp_client->sendSimSpeedCommand(speed_factor);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::apply([[maybe_unused]] vsg::FocusInEvent& focusIn)
{
    sendControlToServer();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::apply([[maybe_unused]] vsg::FocusOutEvent& focusOut)
{
    sendEmptyControlToServer();
    _pressed_keys.clear();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::sendControlToServer(std::uint16_t initiatedBy)
{
    if (!_manual_enabled || _awaiting_ack) return;
    // Если массив нажатых клавиш пустой
    // отправляем пустое управление
    if (_pressed_keys.empty())
    {
        sendEmptyControlToServer();
        return;
    }

    // Если массив нажатых клавиш содержит только Shift, Ctrl, Alt
    // отправляем пустое управление
    constexpr KeySymbol modifier_keys[] = {KEY_Shift_L, KEY_Shift_R, KEY_Control_L, KEY_Control_R, KEY_Alt_L, KEY_Alt_R};
    std::size_t modifiers_size = 0;
    for (std::uint16_t key : modifier_keys)
    {
        if (_pressed_keys.count(key))
        {
            ++modifiers_size;
        }
    }

    if (_pressed_keys.size() == modifiers_size)
    {
        sendEmptyControlToServer();
        return;
    }

    controlled_t controlled;
    controlled.current_vehicle = _current_idx;
    controlled.controlled_vehicle = _controlled_idx;
    controlled.controlled_cabine_idx = _controlled_cabine_idx;
    controlled.need_debug_msg = _is_needed_debug_msg;

    // Отправляем массив управляющих клавиш
    for (auto key : _pressed_keys)
    {
        // F-клавиши не отправляем без модификаторов Shift, Ctrl или Alt
        if ((key >= KEY_F1) && (key <= KEY_F12) && (modifiers_size == 0))
        {
            continue;
        }
        controlled.pressed_keys.push_back(key);
    }

    const bool submitted=evidenceInput&&initiatedBy!=0&&_tcp_client->isConnected()&&
        std::find(controlled.pressed_keys.begin(),controlled.pressed_keys.end(),initiatedBy)!=controlled.pressed_keys.end()&&
        evidenceControlIntent(initiatedBy,_pressed_keys.count(KEY_Alt_L)||_pressed_keys.count(KEY_Alt_R),
            _pressed_keys.count(KEY_Control_L)||_pressed_keys.count(KEY_Control_R),
            _pressed_keys.count(KEY_Shift_L)||_pressed_keys.count(KEY_Shift_R));
    _tcp_client->sendVehicleControl(controlled.serialize());
    if(submitted)evidenceInput(_controlled_idx);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void UpdateControlToServerHandler::sendEmptyControlToServer()
{
    if (!_manual_enabled) return;
    // Отправляем пустой пустой массив управляющих клавиш
    controlled_t controlled;
    controlled.current_vehicle = _current_idx;
    controlled.controlled_vehicle = _controlled_idx;
    controlled.controlled_cabine_idx = _controlled_cabine_idx;
    controlled.need_debug_msg = _is_needed_debug_msg;
    controlled.pressed_keys.clear();

    _tcp_client->sendVehicleControl(controlled.serialize());
}
