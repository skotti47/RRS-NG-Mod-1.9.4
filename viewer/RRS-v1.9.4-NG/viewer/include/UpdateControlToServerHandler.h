#pragma once
#ifndef UPDATE_CONTROL_TO_SERVER_HANDLER_H
#define UPDATE_CONTROL_TO_SERVER_HANDLER_H

#include <vsg/ui/KeyEvent.h>
#include <cstdint>
#include <functional>
#include <set>

class TcpClient;

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
class UpdateControlToServerHandler final : public vsg::Inherit<vsg::Visitor, UpdateControlToServerHandler>
{
public:
    explicit UpdateControlToServerHandler(TcpClient *tc, std::function<void(int)> evidenceInput = {});

    void apply(vsg::KeyPressEvent& keyPress) override;
    void apply(vsg::KeyReleaseEvent& keyRelease) override;
    void apply(vsg::FocusInEvent& focusIn) override;
    void apply(vsg::FocusOutEvent& focusOut) override;
    void changeCurrentVehicle(int current_idx, int controlled_idx, int cabine_idx);
    void setNeedDebugMsg(bool is_needed);
    void suspendManualControl() noexcept { _manual_enabled=false; _awaiting_ack=false; _pressed_keys.clear(); }
    void resumeManualControl() noexcept {
        if (!_manual_enabled){_manual_enabled=true;_awaiting_ack=true;}
        _pressed_keys.clear();
    }
    void observeControlAck(int controlled) noexcept {
        if (_manual_enabled && _awaiting_ack && controlled == _controlled_idx) _awaiting_ack=false;
    }
    bool manualControlEnabled() const noexcept { return _manual_enabled && !_awaiting_ack; }

    void setSpeedFactor(int speed_factor);

private:

    void sendControlToServer(std::uint16_t initiatedBy = 0);
    void sendEmptyControlToServer();

    TcpClient *_tcp_client = nullptr;
    std::function<void(int)> evidenceInput;

    std::uint16_t _current_idx = 0;
    std::uint16_t _controlled_idx = 0;
    std::uint16_t _controlled_cabine_idx = 0;
    bool _is_needed_debug_msg = false;
    bool _manual_enabled=true;
    bool _awaiting_ack=false;
    std::set<std::uint16_t> _pressed_keys = {};
};

#endif // UPDATE_CONTROL_TO_SERVER_HANDLER_H
