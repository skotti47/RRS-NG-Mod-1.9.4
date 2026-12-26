#pragma once
#include <vsg/core/Value.h>
#include <vsg/ui/KeyEvent.h>
#include <array>

// Mark only our reserved physical digit events, not unrelated handled GUI events.
inline void ngMarkWiperChord(vsg::KeyEvent& e) {
    e.setValue("ng_wiper_chord", true);
    e.handled = true;
}
inline bool ngIsWiperChord(const vsg::KeyEvent& e) {
    if(e.keyBase != vsg::KEY_8 && e.keyBase != vsg::KEY_9) return false;
    bool reserved = false;
    return e.getValue("ng_wiper_chord", reserved) && reserved;
}

class NgWiperChord {
    std::array<bool,8> mods{};
    std::array<bool,2> held{}, captured{};
    static int modIndex(vsg::KeySymbol k) {
        switch(k) {
            case vsg::KEY_Shift_L: return 0; case vsg::KEY_Shift_R: return 1;
            case vsg::KEY_Control_L: return 2; case vsg::KEY_Control_R: return 3;
            case vsg::KEY_Alt_L: return 4; case vsg::KEY_Alt_R: return 5;
            case vsg::KEY_Super_L: return 6; case vsg::KEY_Super_R: return 7;
            default: return -1;
        }
    }
    static int digitIndex(vsg::KeySymbol k) { return k==vsg::KEY_8?0:k==vsg::KEY_9?1:-1; }
public:
    void reset() { mods.fill(false); held.fill(false); captured.fill(false); }
    // Return 0=front/generic, 1=rear. Preserve base digit even when modified to */(.
    int press(vsg::KeyPressEvent& e) {
        const int m=modIndex(e.keyBase);
        if(m>=0) {mods[m]=true; return -1;}
        const int d=digitIndex(e.keyBase);
        if(d<0) return -1;
        if(held[d]) {
            if(captured[d]) ngMarkWiperChord(e);
            return -1;
        }
        held[d]=true;
        const bool shift=(e.keyModifier&vsg::MODKEY_Shift)||mods[0]||mods[1];
        const bool ctrl=(e.keyModifier&vsg::MODKEY_Control)||mods[2]||mods[3];
        const bool other=(e.keyModifier&(vsg::MODKEY_Alt|vsg::MODKEY_Meta))||mods[4]||mods[5]||mods[6]||mods[7];
        if(!shift||!ctrl||other) return -1;
        captured[d]=true;
        ngMarkWiperChord(e);
        return e.repeatCount>1?-1:d;
    }
    void release(vsg::KeyReleaseEvent& e) {
        const int m=modIndex(e.keyBase);
        if(m>=0) mods[m]=false;
        const int d=digitIndex(e.keyBase);
        if(d<0) return;
        if(captured[d]) ngMarkWiperChord(e);
        if(e.repeatCount<=1) {held[d]=false; captured[d]=false;}
    }
};

