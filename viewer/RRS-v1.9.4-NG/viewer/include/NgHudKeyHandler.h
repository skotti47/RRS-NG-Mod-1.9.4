#pragma once
#include <vsg/core/Inherit.h>
#include <vsg/core/Visitor.h>
#include <vsg/ui/KeyEvent.h>
#include <vsg/ui/WindowEvent.h>
#include <array>
#include "MyGui.h"
#include "StationsHandler.h"
#include "TrainLabelsHandler.h"
#include "UpdateControlToServerHandler.h"
#include "Logger.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
// Hotkeys are handled on native key events, not by GUI-frame polling.
class NgHudKeyHandler final : public vsg::Inherit<vsg::Visitor,NgHudKeyHandler> {
    vsg::ref_ptr<GUIParams> params;
    std::array<bool,5> held{};
    std::array<bool,8> mods{};
    static int modIndex(vsg::KeySymbol k){switch(k){case vsg::KEY_Shift_L:return 0;case vsg::KEY_Shift_R:return 1;case vsg::KEY_Control_L:return 2;case vsg::KEY_Control_R:return 3;case vsg::KEY_Alt_L:return 4;case vsg::KEY_Alt_R:return 5;case vsg::KEY_Super_L:return 6;case vsg::KEY_Super_R:return 7;default:return -1;}}
    static int keyIndex(vsg::KeySymbol k){return k>=vsg::KEY_F7&&k<=vsg::KEY_F11?int(k-vsg::KEY_F7):-1;}
public:
    explicit NgHudKeyHandler(vsg::ref_ptr<GUIParams> p):params(std::move(p)){}
    void apply(vsg::FocusOutEvent&) override{held.fill(false);mods.fill(false);}
    void apply(vsg::FocusInEvent&) override{held.fill(false);mods.fill(false);}
    void apply(vsg::KeyReleaseEvent& e) override{const int m=modIndex(e.keyBase);if(m>=0)mods[m]=false;const int k=keyIndex(e.keyBase);if(k>=0){held[k]=false;e.handled=true;}}
    void apply(vsg::KeyPressEvent& e) override{
        const int m=modIndex(e.keyBase);if(m>=0){mods[m]=true;return;}
        const int k=keyIndex(e.keyBase);if(k<0)return;
        e.handled=true;if(held[k]||!params)return;held[k]=true;
        bool hshift=(e.keyModifier&vsg::MODKEY_Shift)||mods[0]||mods[1];
        bool hctrl=(e.keyModifier&vsg::MODKEY_Control)||mods[2]||mods[3];
        bool other=(e.keyModifier&(vsg::MODKEY_Alt|vsg::MODKEY_Meta))||mods[4]||mods[5]||mods[6]||mods[7];
#ifdef _WIN32
        // The current foreground window's actual modifier keys override stale
        // ImGui/keyboard state after Alt-Tab or intercepted macro key releases.
        DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
        if(pid==GetCurrentProcessId()){
            auto down=[](int vk){return (GetAsyncKeyState(vk)&0x8000)!=0;};
            hshift=down(VK_SHIFT);hctrl=down(VK_CONTROL);other=down(VK_MENU)||down(VK_LWIN)||down(VK_RWIN);
        }
#endif
        const bool plain=!hctrl&&!hshift&&!other,shift=hshift&&!hctrl&&!other,ctrl=hctrl&&!hshift&&!other;
        auto& p=*params;
        switch(k){
        case 0:if(plain)p.hud_show_profile=!p.hud_show_profile;else if(shift){p.hud_show_stations=!p.hud_show_stations;if(p.stations_handler)p.stations_handler->setVisible(p.hud_show_stations);}else if(ctrl){p.hud_show_train_labels=!p.hud_show_train_labels;if(p.train_labels_handler)p.train_labels_handler->setVisible(p.hud_show_train_labels);}break;
        case 1:if(plain){p.hud_show_timetable=!p.hud_show_timetable;p.hud_timetable_full=false;}else if(shift){p.hud_timetable_full=!(p.hud_show_timetable&&p.hud_timetable_full);p.hud_show_timetable=true;}else if(ctrl)p.is_show_trane_rename_dialog=!p.is_show_trane_rename_dialog;break;
        case 2:if(plain){p.hud_show_trains_list=!p.hud_show_trains_list;if(p.hud_show_trains_list)p.hud_show_weather=false;}else if(ctrl&&p.vehicles_handler&&p.controls_handler){p.is_show_debug_msg=!p.is_show_debug_msg;p.controls_handler->setNeedDebugMsg(p.is_show_debug_msg);}break;
        case 3:if(plain){p.hud_show_weather=!p.hud_show_weather;if(p.hud_show_weather){p.hud_show_trains_list=false;p.is_show_settings=false;}}else if(shift){p.is_show_settings=!p.is_show_settings;if(p.is_show_settings)p.hud_show_weather=false;}break;
        case 4:if(plain)p.is_show_statistics=!p.is_show_statistics;break;
        }
        LOG_INFO("NG HUD key F%d mods shift=%d ctrl=%d other=%d panel=%d%d%d%d stats=%d full=%d",k+7,int(hshift),int(hctrl),int(other),int(p.hud_show_profile),int(p.hud_show_timetable),int(p.hud_show_trains_list),int(p.hud_show_weather),int(p.is_show_statistics),int(p.hud_timetable_full));
    }
};