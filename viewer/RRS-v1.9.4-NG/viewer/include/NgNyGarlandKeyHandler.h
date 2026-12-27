#pragma once
#include "NgNyCabGarland.h"
#include "NgNyGarlandChord.h"
#include "Logger.h"
#include <vsg/ui/WindowEvent.h>
class NgNyGarlandKeyHandler final:public vsg::Inherit<vsg::Visitor,NgNyGarlandKeyHandler>{
    ngny::Chord chord;
public:
    void apply(vsg::KeyPressEvent& e)override{if(chord.press(e)){auto m=ngny::cycle();LOG_INFO("NG NY cab garlands mode: %s (Ctrl+Shift+G)",ngny::modeName(m));}}
    void apply(vsg::KeyReleaseEvent& e)override{chord.release(e);}
    void apply(vsg::FocusInEvent&)override{chord.reset();}
    void apply(vsg::FocusOutEvent&)override{chord.reset();}
};