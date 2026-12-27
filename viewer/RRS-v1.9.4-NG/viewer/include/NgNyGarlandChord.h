#pragma once
#include <vsg/core/Value.h>
#include <vsg/ui/KeyEvent.h>
#include <array>
namespace ngny{
inline bool isG(vsg::KeySymbol k){return k==vsg::KEY_g||k==vsg::KEY_G;}
inline void markChord(vsg::KeyEvent& e){e.setValue("ng_ny_cab_garland_chord",true);e.handled=true;}
inline bool isChord(const vsg::KeyEvent& e){bool tag=false;return isG(e.keyBase)&&e.getValue("ng_ny_cab_garland_chord",tag)&&tag;}
class Chord{
    std::array<bool,8> mods{};bool held=false,captured=false;
    static int index(vsg::KeySymbol k){
        switch(k){
        case vsg::KEY_Shift_L:return 0;case vsg::KEY_Shift_R:return 1;
        case vsg::KEY_Control_L:return 2;case vsg::KEY_Control_R:return 3;
        case vsg::KEY_Alt_L:return 4;case vsg::KEY_Alt_R:return 5;
        case vsg::KEY_Super_L:return 6;case vsg::KEY_Super_R:return 7;
        default:return -1;}
    }
public:
    void reset(){mods.fill(false);held=captured=false;}
    bool press(vsg::KeyPressEvent& e){
        const int m=index(e.keyBase);if(m>=0){mods[m]=true;return false;}
        if(!isG(e.keyBase))return false;
        if(held){if(captured)markChord(e);return false;}
        held=true;
        const bool shift=(e.keyModifier&vsg::MODKEY_Shift)||mods[0]||mods[1];
        const bool ctrl=(e.keyModifier&vsg::MODKEY_Control)||mods[2]||mods[3];
        const bool other=(e.keyModifier&(vsg::MODKEY_Alt|vsg::MODKEY_Meta))||mods[4]||mods[5]||mods[6]||mods[7];
        if(!shift||!ctrl||other)return false;
        // Don't commandeer a text field in ImGui. Captured releases still
        // stay consumed after modifier release and focus transitions.
        const bool guiHandled=e.handled;
        captured=true;markChord(e);return !guiHandled&&e.repeatCount<=1;
    }
    void release(vsg::KeyReleaseEvent& e){
        const int m=index(e.keyBase);if(m>=0)mods[m]=false;
        if(!isG(e.keyBase))return;
        if(captured)markChord(e);
        if(e.repeatCount<=1){held=captured=false;}
    }
};
}