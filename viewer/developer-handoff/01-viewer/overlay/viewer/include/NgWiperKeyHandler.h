#pragma once
#include <vsg/core/Inherit.h>
#include <vsg/core/Visitor.h>
#include <vsg/ui/KeyEvent.h>
#include <vsg/ui/WindowEvent.h>
#include <array>
#include "MyGui.h"
#include "Logger.h"
#include "NgWiperChord.h"
class NgWiperKeyHandler final : public vsg::Inherit<vsg::Visitor,NgWiperKeyHandler> {
    vsg::ref_ptr<GUIParams> params;
    std::array<bool,4> held{};
    NgWiperChord chord;
    static int command(vsg::KeySymbol k){return k==vsg::KEY_F13?0:k==vsg::KEY_F14?1:k==vsg::KEY_F15?2:k==vsg::KEY_F16?3:-1;}
public:
    explicit NgWiperKeyHandler(vsg::ref_ptr<GUIParams> p):params(std::move(p)){}
    void apply(vsg::KeyPressEvent& e) override {
        const int bank=chord.press(e);
        if(bank>=0&&params){
            if(params->ngTemWipersAvailable){
                auto& enabled=bank==0?params->ngTemWipersFront:params->ngTemWipersRear;
                enabled=!enabled;LOG_INFO("NG TEM15 %s wipers hotkey: %s",bank==0?"front":"rear",enabled?"on":"off");
            }else if(bank==0&&params->ngGlassWiperAvailable){
                params->ngGlassWipers=!params->ngGlassWipers;
                LOG_INFO("NG wipers hotkey: %s",params->ngGlassWipers?"on":"off");
            }
        }
        const int idx=command(e.keyBase);if(idx<0)return;
        if(!held[idx]&&params&&!e.handled){
            if(idx==3){
                if(params->ngTepHeatAvailable){
                    auto& heat=params->ngTepHeatCab==0?params->ngTepHeatFront:params->ngTepHeatRear;
                    heat=!heat;LOG_INFO("NG TEP70 defrost cab %d: %s",params->ngTepHeatCab+1,heat?"on":"off");
                }
            }else if(params->ngTemWipersAvailable){
                const int bank=idx==0?params->ngTemWiperCab:(idx-1);
                auto& enabled=bank==0?params->ngTemWipersFront:params->ngTemWipersRear;
                enabled=!enabled;LOG_INFO("NG TEM15 %s wipers hotkey: %s",bank==0?"front":"rear",enabled?"on":"off");
            }else if(idx==0&&params->ngGlassWiperAvailable){
                params->ngGlassWipers=!params->ngGlassWipers;
                LOG_INFO("NG wipers hotkey: %s",params->ngGlassWipers?"on":"off");
            }
        }
        held[idx]=true;e.handled=true;
    }
    void apply(vsg::KeyReleaseEvent& e) override {chord.release(e);const int idx=command(e.keyBase);if(idx>=0){held[idx]=false;e.handled=true;}}
    void apply(vsg::FocusOutEvent&) override {held.fill(false);chord.reset();}
    void apply(vsg::FocusInEvent&) override {held.fill(false);chord.reset();}
};


